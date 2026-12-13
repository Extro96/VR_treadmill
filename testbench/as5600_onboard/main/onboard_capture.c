/* SPDX-License-Identifier: MIT */
/**
 * \file            onboard_capture.c
 * \brief           Static single-writer capture ring and CAP1 binary export.
 */

/******************************************************************************/
/*                                  INCLUDES                                  */
/******************************************************************************/

#include "onboard_capture.h"

#include <stddef.h>

/******************************************************************************/
/*                              PRIVATE DEFINES                               */
/******************************************************************************/

/* ---------------------------- CAPTURE DEFINES ---------------------------- */

#define CAPTURE_EMPTY_SEQUENCE ONBOARD_ZERO       /* No capture has been committed. */
#define CAPTURE_FIRST_SEQUENCE ONBOARD_ONE        /* First committed capture sequence. */
#define CAPTURE_U64_ZERO UINT64_C(0)              /* Empty 64-bit timestamp or session value. */
#define CAPTURE_STATUS_SHIFT UINT32_C(16)         /* STATUS byte position in packed word. */
#define CAPTURE_U32_BITS UINT32_C(32)             /* Width of one binary scalar word. */
#define CAPTURE_U32_BYTES UINT32_C(4)             /* Encoded width of one unsigned scalar. */
#define CAPTURE_U64_BYTES UINT32_C(8)             /* Encoded width of one unsigned 64-bit scalar. */
#define CAPTURE_BYTE_BITS UINT32_C(8)              /* Bits in a wire octet. */
#define CAPTURE_MAGIC_0 UINT8_C('C')              /* First CAP1 magic byte. */
#define CAPTURE_MAGIC_1 UINT8_C('A')              /* Second CAP1 magic byte. */
#define CAPTURE_MAGIC_2 UINT8_C('P')              /* Third CAP1 magic byte. */
#define CAPTURE_MAGIC_3 UINT8_C('1')              /* Fourth CAP1 magic byte. */
#define CAPTURE_HEADER_SESSION_OFFSET UINT32_C(4) /* CAP1 session field offset. */
#define CAPTURE_HEADER_OLDEST_OFFSET UINT32_C(12) /* CAP1 oldest sequence field offset. */
#define CAPTURE_HEADER_NEWEST_OFFSET UINT32_C(16) /* CAP1 newest sequence field offset. */
#define CAPTURE_HEADER_FIRST_OFFSET UINT32_C(20)  /* CAP1 first exported sequence field offset. */
#define CAPTURE_HEADER_COUNT_OFFSET UINT32_C(24)  /* CAP1 exported row count field offset. */
#define CAPTURE_ROW_SEQUENCE_OFFSET ONBOARD_ZERO  /* CAP1 row sequence field offset. */
#define CAPTURE_ROW_SCHEDULED_OFFSET UINT32_C(4)  /* CAP1 row scheduled time field offset. */
#define CAPTURE_ROW_DELAY_OFFSET UINT32_C(12)     /* CAP1 row start delay field offset. */
#define CAPTURE_ROW_DURATION_OFFSET UINT32_C(16)  /* CAP1 row duration field offset. */
#define CAPTURE_ROW_MAGNETIC_OFFSET UINT32_C(20)  /* CAP1 row raw angle and STATUS field offset. */
#define CAPTURE_ROW_NATIVE_OFFSET UINT32_C(24)    /* CAP1 row native error field offset. */
#define CAPTURE_ROW_ADMISSION_OFFSET UINT32_C(28) /* CAP1 row admission error field offset. */
#define CAPTURE_ROW_SKIPPED_OFFSET UINT32_C(32)   /* CAP1 row skipped slot field offset. */

/* ------------------------- UDP CAPTURE DEFINES ---------------------------- */

#define CAPTURE_UDP_MAGIC "UD01"                   /* UDP capture format signature. */
#define CAPTURE_UDP_MAGIC_BYTES UINT32_C(4)        /* Encoded signature width without its terminator. */
#define CAPTURE_UDP_RESERVED_OFFSET UINT32_C(4)    /* Reserved UDP header field offset. */
#define CAPTURE_UDP_SESSION_OFFSET UINT32_C(8)     /* UDP session field offset. */

/******************************************************************************/
/*                               PRIVATE TYPES                                */
/******************************************************************************/

/** \brief Static storage entirely owned by the capture module. */
typedef struct
{
    onboard_atomic_t stamps[ONBOARD_CAPTURE_CAPACITY];          /*!< Per-slot invalidation and commit sequence. */
    onboard_atomic_t scheduled_low[ONBOARD_CAPTURE_CAPACITY];   /*!< Scheduled timestamp low words. */
    onboard_atomic_t scheduled_high[ONBOARD_CAPTURE_CAPACITY];  /*!< Scheduled timestamp high words. */
    onboard_atomic_t start_delay[ONBOARD_CAPTURE_CAPACITY];     /*!< Saturated schedule-to-call delays. */
    onboard_atomic_t duration[ONBOARD_CAPTURE_CAPACITY];        /*!< Saturated native-call durations. */
    onboard_atomic_t magnetic[ONBOARD_CAPTURE_CAPACITY];        /*!< Raw angle and STATUS byte. */
    onboard_atomic_t native_error[ONBOARD_CAPTURE_CAPACITY];    /*!< Native error bit containers. */
    onboard_atomic_t admission_error[ONBOARD_CAPTURE_CAPACITY]; /*!< Admission error bit containers. */
    onboard_atomic_t skipped[ONBOARD_CAPTURE_CAPACITY];         /*!< Omitted acquisition grid slots. */
    onboard_atomic_t newest;                                    /*!< Last committed sequence or zero. */
    uint64_t session;                                           /*!< Immutable session identifier. */
    bool initialized;                                           /*!< Initialization contract has completed. */
} onboard_capture_state_t;

/******************************************************************************/
/*                        PRIVATE FUNCTION PROTOTYPES                         */
/******************************************************************************/

static uint32_t prv_slot(uint32_t sequence);
static uint32_t prv_delta(uint64_t end_us, uint64_t start_us);
static void prv_write_u32(uint8_t* output, uint32_t offset, uint32_t value);
static void prv_write_u64(uint8_t* output, uint32_t offset, uint64_t value);
static void prv_write_header(uint8_t* output, uint32_t oldest, uint32_t newest, uint32_t first, uint32_t count);

/******************************************************************************/
/*                            PRIVATE VARIABLES                               */
/******************************************************************************/

/** \brief One application-owned single-writer capture ring. */
static onboard_capture_state_t capture = {
    .session = CAPTURE_U64_ZERO,
    .initialized = FALSE,
};

_Static_assert(ONBOARD_CAPTURE_EXPORT_BYTES ==
                   (ONBOARD_CAPTURE_HEADER_BYTES + (ONBOARD_CAPTURE_MAX_ROWS * ONBOARD_CAPTURE_ROW_BYTES)),
               "CAP1 maximum export size changed");
_Static_assert(sizeof(capture) <= ONBOARD_CAPTURE_STATIC_BYTES, "Capture static storage budget exceeded");

/******************************************************************************/
/*                       PRIVATE FUNCTION DEFINITIONS                         */
/******************************************************************************/

/**
 * \brief           Convert a committed sequence to its bounded storage slot.
 * \param[in]       sequence: Nonzero committed capture sequence.
 * \return          Static ring slot for the sequence.
 */
static uint32_t prv_slot(uint32_t sequence)
{
    uint32_t slot = sequence % ONBOARD_CAPTURE_CAPACITY;

    return slot;
}

/**
 * \brief           Calculate a nonnegative microsecond interval without truncation.
 * \param[in]       end_us: Later timestamp when the interval is valid.
 * \param[in]       start_us: Earlier timestamp when the interval is valid.
 * \return          Interval saturated at `UINT32_MAX`.
 */
static uint32_t prv_delta(uint64_t end_us, uint64_t start_us)
{
    uint64_t delta = CAPTURE_U64_ZERO;
    uint32_t result = UINT32_MAX;

    /* Preserve invalid time order as an explicit saturated observation. */
    if (end_us >= start_us)
    {
        delta = end_us - start_us;
        if (delta <= UINT32_MAX)
        {
            result = (uint32_t)delta;
        }
    }

    return result;
}

/**
 * \brief           Encode one unsigned scalar in little-endian order.
 * \param[out]      output: Writable complete binary response.
 * \param[in]       offset: First output byte for the scalar.
 * \param[in]       value: Scalar to encode.
 */
static void prv_write_u32(uint8_t* output, uint32_t offset, uint32_t value)
{
    uint32_t index = ONBOARD_ZERO;

    /* Serialize the fixed-width value without host-endian assumptions. */
    for (index = ONBOARD_ZERO; index < CAPTURE_U32_BYTES; ++index)
    {
        output[offset + index] = (uint8_t)(value >> (index * CAPTURE_BYTE_BITS));
    }
}

/**
 * \brief           Encode one unsigned 64-bit scalar in little-endian order.
 * \param[out]      output: Writable complete binary response.
 * \param[in]       offset: First output byte for the scalar.
 * \param[in]       value: Scalar to encode.
 */
static void prv_write_u64(uint8_t* output, uint32_t offset, uint64_t value)
{
    uint32_t index = ONBOARD_ZERO;

    /* Serialize the fixed-width value without host-endian assumptions. */
    for (index = ONBOARD_ZERO; index < CAPTURE_U64_BYTES; ++index)
    {
        output[offset + index] = (uint8_t)(value >> (index * CAPTURE_BYTE_BITS));
    }
}

/**
 * \brief           Encode the fixed CAP1 response header.
 * \param[out]      output: Writable complete binary response.
 * \param[in]       oldest: Oldest retained committed sequence.
 * \param[in]       newest: Newest committed sequence at export admission.
 * \param[in]       first: First encoded row sequence or zero.
 * \param[in]       count: Number of encoded rows.
 */
static void prv_write_header(uint8_t* output, uint32_t oldest, uint32_t newest, uint32_t first, uint32_t count)
{
    /* Encode the stable CAP1 identity before the scalar fields. */
    output[ONBOARD_ZERO] = CAPTURE_MAGIC_0;
    output[UINT32_C(1)] = CAPTURE_MAGIC_1;
    output[UINT32_C(2)] = CAPTURE_MAGIC_2;
    output[UINT32_C(3)] = CAPTURE_MAGIC_3;
    prv_write_u64(output, CAPTURE_HEADER_SESSION_OFFSET, capture.session);
    prv_write_u32(output, CAPTURE_HEADER_OLDEST_OFFSET, oldest);
    prv_write_u32(output, CAPTURE_HEADER_NEWEST_OFFSET, newest);
    prv_write_u32(output, CAPTURE_HEADER_FIRST_OFFSET, first);
    prv_write_u32(output, CAPTURE_HEADER_COUNT_OFFSET, count);
}

/**
 * \brief           Serialize one capture into a fixed wire row.
 * \param[out]      row: Writable row of `ONBOARD_CAPTURE_ROW_BYTES` octets.
 * \param[in]       sequence: Expected nonzero committed sequence.
 * \param[out]      sensor_end_us: Optional reconstructed I2C completion time, or `0` if unavailable.
 * \return          `TRUE` when the entire row matches the expected sequence.
 */
static bool prv_copy_row(uint8_t* row, uint32_t sequence, uint64_t* sensor_end_us)
{
    uint64_t scheduled = CAPTURE_U64_ZERO;
    uint32_t slot = prv_slot(sequence);
    uint32_t before = atomic_load_explicit(&capture.stamps[slot], memory_order_seq_cst);
    uint32_t after = CAPTURE_EMPTY_SEQUENCE;
    uint32_t start_delay = ONBOARD_ZERO;
    uint32_t duration = ONBOARD_ZERO;
    bool copied = FALSE;

    /* Serialize the slot only while it can still contain the requested capture. */
    if (before == sequence)
    {
        scheduled = (uint64_t)atomic_load_explicit(&capture.scheduled_high[slot], memory_order_seq_cst)
                    << CAPTURE_U32_BITS;
        scheduled |= (uint64_t)atomic_load_explicit(&capture.scheduled_low[slot], memory_order_seq_cst);
        start_delay = atomic_load_explicit(&capture.start_delay[slot], memory_order_seq_cst);
        duration = atomic_load_explicit(&capture.duration[slot], memory_order_seq_cst);
        prv_write_u32(row, CAPTURE_ROW_SEQUENCE_OFFSET, sequence);
        prv_write_u64(row, CAPTURE_ROW_SCHEDULED_OFFSET, scheduled);
        prv_write_u32(row, CAPTURE_ROW_DELAY_OFFSET, start_delay);
        prv_write_u32(row, CAPTURE_ROW_DURATION_OFFSET, duration);
        prv_write_u32(row, CAPTURE_ROW_MAGNETIC_OFFSET,
                      atomic_load_explicit(&capture.magnetic[slot], memory_order_seq_cst));
        prv_write_u32(row, CAPTURE_ROW_NATIVE_OFFSET,
                      atomic_load_explicit(&capture.native_error[slot], memory_order_seq_cst));
        prv_write_u32(row, CAPTURE_ROW_ADMISSION_OFFSET,
                      atomic_load_explicit(&capture.admission_error[slot], memory_order_seq_cst));
        prv_write_u32(row, CAPTURE_ROW_SKIPPED_OFFSET,
                      atomic_load_explicit(&capture.skipped[slot], memory_order_seq_cst));

        /* Discard the row if the writer started replacing it during serialization. */
        after = atomic_load_explicit(&capture.stamps[slot], memory_order_seq_cst);
        copied = (after == sequence);
    }

    /* Reconstruct I2C completion only from coherent and nonsaturated fields. */
    if ((copied == TRUE) && (sensor_end_us != NULL) && (start_delay < UINT32_MAX) && (duration < UINT32_MAX) &&
        (scheduled <= (UINT64_MAX - start_delay - duration)))
    {
        *sensor_end_us = scheduled + start_delay + duration;
    }

    return copied;
}

/******************************************************************************/
/*                       PUBLIC FUNCTION DEFINITIONS                          */
/******************************************************************************/

/**
 * \brief           Initialize the static capture ring before concurrent tasks begin.
 * \param[in]       session: Immutable session identifier exported in every body.
 */
void onboard_capture_init(uint64_t session)
{
    uint32_t index = ONBOARD_ZERO;

    /* Invalidate every retained slot before either concurrent task can observe it. */
    for (index = ONBOARD_ZERO; index < ONBOARD_CAPTURE_CAPACITY; ++index)
    {
        atomic_store_explicit(&capture.stamps[index], CAPTURE_EMPTY_SEQUENCE, memory_order_seq_cst);
    }

    /* Publish the new empty session only after the slot invalidations are complete. */
    capture.session = session;
    atomic_store_explicit(&capture.newest, CAPTURE_EMPTY_SEQUENCE, memory_order_seq_cst);
    capture.initialized = TRUE;
}

/**
 * \brief           Commit one completed acquisition into the static capture ring.
 * \param[in]       input: Completed native acquisition transaction.
 * \param[in]       admission_error: Result from the estimator admission path.
 */
void onboard_capture_record(const onboard_input_t* input, int32_t admission_error)
{
    uint32_t newest = CAPTURE_EMPTY_SEQUENCE;
    uint32_t sequence = CAPTURE_EMPTY_SEQUENCE;
    uint32_t slot = ONBOARD_ZERO;
    uint32_t packed_magnetic = ONBOARD_ZERO;

    /* Ignore absent input and retain the frozen terminal sequence forever. */
    if ((input != NULL) && (capture.initialized == TRUE))
    {
        newest = atomic_load_explicit(&capture.newest, memory_order_seq_cst);
        if (newest < UINT32_MAX)
        {
            sequence = newest + ONBOARD_ONE;
            slot = prv_slot(sequence);
            packed_magnetic = (uint32_t)input->raw | ((uint32_t)input->status << CAPTURE_STATUS_SHIFT);

            /* Invalidate the reused slot before replacing any of its atomic fields. */
            atomic_store_explicit(&capture.stamps[slot], CAPTURE_EMPTY_SEQUENCE, memory_order_seq_cst);
            atomic_store_explicit(&capture.scheduled_low[slot], (uint32_t)input->scheduled_us, memory_order_seq_cst);
            atomic_store_explicit(&capture.scheduled_high[slot], (uint32_t)(input->scheduled_us >> CAPTURE_U32_BITS),
                                  memory_order_seq_cst);
            atomic_store_explicit(&capture.start_delay[slot], prv_delta(input->start_us, input->scheduled_us),
                                  memory_order_seq_cst);
            atomic_store_explicit(&capture.duration[slot], prv_delta(input->end_us, input->start_us),
                                  memory_order_seq_cst);
            atomic_store_explicit(&capture.magnetic[slot], packed_magnetic, memory_order_seq_cst);
            atomic_store_explicit(&capture.native_error[slot], (uint32_t)input->native_error, memory_order_seq_cst);
            atomic_store_explicit(&capture.admission_error[slot], (uint32_t)admission_error, memory_order_seq_cst);
            atomic_store_explicit(&capture.skipped[slot], input->skipped, memory_order_seq_cst);

            /* Commit the fully populated slot before advancing the public newest cursor. */
            atomic_store_explicit(&capture.stamps[slot], sequence, memory_order_seq_cst);
            atomic_store_explicit(&capture.newest, sequence, memory_order_seq_cst);
        }
    }
}

/**
 * \brief           Export a bounded immutable CAP1 response from retained captures.
 * \param[in]       after: Last client-confirmed sequence for incremental export.
 * \param[in]       initial: `TRUE` to export from the oldest retained sequence.
 * \param[out]      output: Writable buffer of at least `ONBOARD_CAPTURE_EXPORT_BYTES` bytes.
 * \param[in]       capacity: Writable output buffer capacity in bytes.
 * \param[out]      length: Encoded response length on success, zero on copy collision.
 * \return          `0` on success, `BENCH_ERROR_BUSY` on concurrent overwrite, another error otherwise.
 */
int32_t onboard_capture_export(uint32_t after, bool initial, void* output, uint32_t capacity, uint32_t* length)
{
    uint8_t* bytes = (uint8_t*)output;
    uint32_t newest = CAPTURE_EMPTY_SEQUENCE;
    uint32_t oldest = CAPTURE_EMPTY_SEQUENCE;
    uint32_t first = CAPTURE_EMPTY_SEQUENCE;
    uint32_t count = CAPTURE_EMPTY_SEQUENCE;
    uint32_t index = ONBOARD_ZERO;
    uint32_t sequence = CAPTURE_EMPTY_SEQUENCE;
    uint32_t row_offset = ONBOARD_ZERO;
    int32_t ret = 0;

    /* Validate the complete fixed-size response storage and capture initialization. */
    if ((output == NULL) || (length == NULL) || (capacity < ONBOARD_CAPTURE_EXPORT_BYTES))
    {
        ret = BENCH_ERROR_ARGUMENT;
    }
    if ((ret == 0) && (capture.initialized == FALSE))
    {
        ret = BENCH_ERROR_STATE;
    }

    /* Admit one immutable newest cursor and calculate its retained sequence range. */
    if (ret == 0)
    {
        *length = ONBOARD_ZERO;
        newest = atomic_load_explicit(&capture.newest, memory_order_seq_cst);
        if (newest > CAPTURE_EMPTY_SEQUENCE)
        {
            oldest = (newest >= ONBOARD_CAPTURE_CAPACITY) ? (newest - ONBOARD_CAPTURE_CAPACITY + ONBOARD_ONE)
                                                          : CAPTURE_FIRST_SEQUENCE;
        }
    }

    /* Select either the oldest retained range or a gap-safe incremental range. */
    if ((ret == 0) && (newest > CAPTURE_EMPTY_SEQUENCE))
    {
        if (initial == TRUE)
        {
            first = oldest;
        }
        else if ((after < (oldest - ONBOARD_ONE)) || (after > newest))
        {
            first = CAPTURE_EMPTY_SEQUENCE;
        }
        else if (after < newest)
        {
            first = after + ONBOARD_ONE;
        }

        if (first > CAPTURE_EMPTY_SEQUENCE)
        {
            count = newest - first + ONBOARD_ONE;
            if (count > ONBOARD_CAPTURE_MAX_ROWS)
            {
                count = ONBOARD_CAPTURE_MAX_ROWS;
            }
        }
    }

    /* Encode the header even when the caller must observe an empty or gap response. */
    if (ret == 0)
    {
        prv_write_header(bytes, oldest, newest, first, count);
    }

    /* Copy only slots whose sequence remains stable before and after all atomic field reads. */
    if ((ret == 0) && (count > CAPTURE_EMPTY_SEQUENCE))
    {
        for (index = ONBOARD_ZERO; (index < count) && (ret == 0); ++index)
        {
            sequence = first + index;
            row_offset = ONBOARD_CAPTURE_HEADER_BYTES + (index * ONBOARD_CAPTURE_ROW_BYTES);

            /* Reject the entire transient body instead of exposing a mixed capture. */
            if (prv_copy_row(bytes + row_offset, sequence, NULL) == FALSE)
            {
                ret = BENCH_ERROR_BUSY;
            }
        }
    }

    /* Publish a body only after every selected slot has passed the double-stamp check. */
    if (ret == 0)
    {
        *length = ONBOARD_CAPTURE_HEADER_BYTES + (count * ONBOARD_CAPTURE_ROW_BYTES);
    }

    return ret;
}

/**
 * \brief           Serialize the newest capture strictly after the caller's cursor.
 * \param[in]       after: Last selected UDP sequence, or `0`.
 * \param[out]      output: Writable fixed UDP datagram.
 * \param[in]       capacity: Output buffer capacity in octets.
 * \param[out]      sequence: New encoded sequence or `0` when no row was selected.
 * \param[out]      sensor_end_us: Optional I2C completion time or `0` when unavailable.
 * \return          `0` on success, `BENCH_ERROR_BUSY` on concurrent overwrite, another error otherwise.
 */
int32_t onboard_capture_latest_udp(uint32_t after, void* output, uint32_t capacity, uint32_t* sequence,
                                   uint64_t* sensor_end_us)
{
    uint8_t* bytes = (uint8_t*)output;
    uint32_t newest = CAPTURE_EMPTY_SEQUENCE;
    uint32_t index = ONBOARD_ZERO;
    int32_t ret = 0;

    /* Validate the caller's storage before exposing any output. */
    if ((output == NULL) || (sequence == NULL) || (capacity < ONBOARD_CAPTURE_UDP_BYTES))
    {
        ret = BENCH_ERROR_ARGUMENT;
    }

    /* Validate the active capture session before reading its newest cursor. */
    if ((ret == 0) && ((capture.initialized == FALSE) || (capture.session == CAPTURE_U64_ZERO)))
    {
        ret = BENCH_ERROR_STATE;
    }

    /* Copy at most one coherent row, leaving no cursor on an overwrite race. */
    if (ret == 0)
    {
        *sequence = CAPTURE_EMPTY_SEQUENCE;
        if (sensor_end_us != NULL)
        {
            *sensor_end_us = CAPTURE_U64_ZERO;
        }

        newest = atomic_load_explicit(&capture.newest, memory_order_seq_cst);
        if ((newest > after) &&
            (prv_copy_row(bytes + ONBOARD_CAPTURE_UDP_HEADER_BYTES, newest, sensor_end_us) == FALSE))
        {
            ret = BENCH_ERROR_BUSY;
        }
    }

    /* Add the immutable session envelope before publishing the datagram sequence. */
    if ((ret == 0) && (newest > after))
    {
        for (index = ONBOARD_ZERO; index < CAPTURE_UDP_MAGIC_BYTES; ++index)
        {
            bytes[index] = (uint8_t)CAPTURE_UDP_MAGIC[index];
        }
        prv_write_u32(bytes, CAPTURE_UDP_RESERVED_OFFSET, ONBOARD_ZERO);
        prv_write_u64(bytes, CAPTURE_UDP_SESSION_OFFSET, capture.session);
        *sequence = newest;
    }

    return ret;
}

