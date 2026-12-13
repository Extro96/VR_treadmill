/**
 * \file            bench_sensor_diag_frame.c
 * \brief           Versioned ASCII framing for frozen sensor diagnostic records.
 */

/******************************************************************************/
/*                                  INCLUDES                                  */
/******************************************************************************/

#include "bench_sensor_diag_frame.h"

#include <stddef.h>
#include <string.h>

#include "bench_types.h"

/******************************************************************************/
/*                              PRIVATE DEFINES                               */
/******************************************************************************/

/* ---------------------------- WIRE FORMAT DEFINES -------------------------- */

#define FRAME_PREFIX_LENGTH ((uint32_t)5) /* Width of the SDF1 marker and trailing space. */
#define FRAME_SEQUENCE_WIDTH ((uint32_t)8) /* Hex digits in a record sequence. */
#define FRAME_FIELD_WIDTH ((uint32_t)2) /* Hex digits in each fragment field. */
#define FRAME_PAYLOAD_OFFSET ((uint32_t)23) /* Header length including final separator. */
#define FRAME_EMPTY ((uint32_t)0) /* Empty record or initial index. */
#define FRAME_BYTE ((uint32_t)1) /* Width of a separator or line feed. */
#define FRAME_HEX_BITS ((uint32_t)4) /* Bits represented by one hex digit. */
#define FRAME_HEX_MASK ((uint32_t)0xF) /* Low hex digit value. */
#define FRAME_ASCII_MIN ((uint8_t)0x20) /* First printable ASCII character. */
#define FRAME_ASCII_MAX ((uint8_t)0x7E) /* Last printable ASCII character. */

/******************************************************************************/
/*                             PRIVATE VARIABLES                              */
/******************************************************************************/

/** \brief ASCII protocol marker and version. */
static const uint8_t frame_prefix[] = "SDF1 ";
/** \brief Uppercase protocol digits. */
static const uint8_t frame_hex[] = "0123456789ABCDEF";

/******************************************************************************/
/*                        PRIVATE FUNCTION DEFINITIONS                        */
/******************************************************************************/

/**
 * \brief           Count the fragments of a nonempty record within the length bound.
 * \param[in]       length: Record length.
 * \return          Fragment count.
 */
static uint32_t prv_fragment_count(uint32_t length)
{
    uint32_t count = ((length - FRAME_BYTE) / BENCH_SENSOR_FRAME_PAYLOAD) + FRAME_BYTE;

    return count;
}

/**
 * \brief           Write a fixed-width natural hexadecimal value and trailing space.
 * \param[out]      output: Field destination with space for width plus separator.
 * \param[in]       value: Field value.
 * \param[in]       width: Number of hex digits.
 */
static void prv_hex(uint8_t* output, uint32_t value, uint32_t width)
{
    uint32_t index = FRAME_EMPTY;

    /* Encode the least significant digit at the right edge of the fixed-width field. */
    for (index = width; index > FRAME_EMPTY; --index)
    {
        output[index - FRAME_BYTE] = frame_hex[value & FRAME_HEX_MASK];
        value >>= FRAME_HEX_BITS;
    }

    /* Keep payload and fields separated regardless of leading zeroes. */
    output[width] = (uint8_t)' ';
}

/******************************************************************************/
/*                        PUBLIC FUNCTION DEFINITIONS                         */
/******************************************************************************/

/**
 * \brief           Build one fragment of an immutable record without a terminator after LF.
 * \param[in]       record: Source byte buffer containing the entire record.
 * \param[in]       length: Length of the record without a newline.
 * \param[in]       sequence: Wrapping uint32 record sequence.
 * \param[in]       index: Zero-based fragment index.
 * \param[out]      destination: Frame buffer, distinct from the record and encoded length.
 * \param[in]       capacity: Available bytes in the frame buffer.
 * \param[out]      encoded_length: Frame size including LF.
 * \return          \c 0 on success, otherwise an error leaving output unchanged.
 */
int32_t bench_sensor_frame_encode(const void* record, uint32_t length, uint32_t sequence, uint32_t index,
                                   void* destination, uint32_t capacity, uint32_t* encoded_length)
{
    const uint8_t* source = (const uint8_t*)record;
    uint8_t* output = (uint8_t*)destination;
    uint32_t fragments = FRAME_EMPTY;
    uint32_t offset = FRAME_EMPTY;
    uint32_t payload = FRAME_EMPTY;
    uint32_t write_length = FRAME_EMPTY;
    uint32_t field = FRAME_PREFIX_LENGTH;
    uint32_t byte = FRAME_EMPTY;
    int32_t ret = 0;

    /* Validate storage and record length before inspecting the fragment. */
    if ((source == NULL) || (output == NULL) || (encoded_length == NULL) || (length == FRAME_EMPTY) ||
        (length > BENCH_SENSOR_RECORD_BYTES))
    {
        ret = BENCH_ERROR_ARGUMENT;
    }

    /* Admit only existing fragments before multiplying the index. */
    if (ret == 0)
    {
        fragments = prv_fragment_count(length);

        /* The supplied index is in wire order and zero-based. */
        if (index >= fragments)
        {
            ret = BENCH_ERROR_ARGUMENT;
        }
    }

    /* Calculate exact payload and output sizes within the defined bounds. */
    if (ret == 0)
    {
        offset = index * BENCH_SENSOR_FRAME_PAYLOAD;
        payload = length - offset;
        payload = (payload > BENCH_SENSOR_FRAME_PAYLOAD) ? BENCH_SENSOR_FRAME_PAYLOAD : payload;
        write_length = FRAME_PAYLOAD_OFFSET + payload + FRAME_BYTE;

        /* Detect undersized destinations before writing the header. */
        if (capacity < write_length)
        {
            ret = BENCH_ERROR_RANGE;
        }
    }

    /* Each emitted payload must be printable ASCII and cannot contain a frame delimiter. */
    for (byte = FRAME_EMPTY; (ret == 0) && (byte < payload); ++byte)
    {
        if ((source[offset + byte] < FRAME_ASCII_MIN) || (source[offset + byte] > FRAME_ASCII_MAX))
        {
            ret = BENCH_ERROR_ARGUMENT;
        }
    }

    /* Commit header, payload and LF only after all frame checks pass. */
    if (ret == 0)
    {
        (void)memcpy(output, frame_prefix, FRAME_PREFIX_LENGTH);
        prv_hex(&output[field], sequence, FRAME_SEQUENCE_WIDTH);
        field += FRAME_SEQUENCE_WIDTH + FRAME_BYTE;
        prv_hex(&output[field], index, FRAME_FIELD_WIDTH);
        field += FRAME_FIELD_WIDTH + FRAME_BYTE;
        prv_hex(&output[field], fragments, FRAME_FIELD_WIDTH);
        field += FRAME_FIELD_WIDTH + FRAME_BYTE;
        prv_hex(&output[field], payload, FRAME_FIELD_WIDTH);
        (void)memcpy(&output[FRAME_PAYLOAD_OFFSET], &source[offset], payload);
        output[write_length - FRAME_BYTE] = (uint8_t)'\n';
        *encoded_length = write_length;
    }

    return ret;
}

/**
 * \brief           Attempt the next frame once and update progress on a complete write.
 * \param[in,out]   state: Active snapshot metadata.
 * \param[in]       record: Immutable record matching the active snapshot metadata.
 * \param[out]      frame: Distinct scratch buffer of at least BENCH_SENSOR_FRAME_BYTES.
 * \param[in]       writer: Single console write operation.
 * \return          \c 0 on full write, otherwise an error with an active record abandoned.
 */
int32_t bench_sensor_frame_emit(bench_sensor_frame_state_t* state, const void* record, void* frame,
                                 bench_sensor_frame_write_fn writer)
{
    uint32_t length = FRAME_EMPTY;
    int32_t written = 0;
    int32_t ret = 0;

    /* Check that an active record and all required storage are present. */
    if ((state == NULL) || (record == NULL) || (frame == NULL) || (writer == NULL) ||
        (state->length == FRAME_EMPTY))
    {
        ret = BENCH_ERROR_ARGUMENT;
    }

    /* Compose one complete frame before calling the console. */
    if (ret == 0)
    {
        ret = bench_sensor_frame_encode(record, state->length, state->sequence, state->index, frame,
                                        BENCH_SENSOR_FRAME_BYTES, &length);

        /* An unencodable record cannot resume on a later slot. */
        if (ret != 0)
        {
            bench_sensor_frame_abandon(state);
        }
    }

    /* A short or failed write consumes the record and is never resumed. */
    if (ret == 0)
    {
        written = writer(frame, length);

        /* Require exactly the byte count passed to the writer. */
        if (written == (int32_t)length)
        {
            ++state->index;

            /* Release the frozen record after its final fragment. */
            if (state->index == prv_fragment_count(state->length))
            {
                state->length = FRAME_EMPTY;
                state->index = FRAME_EMPTY;
            }
        }
        else
        {
            bench_sensor_frame_abandon(state);
            ret = BENCH_ERROR_IO;
        }
    }

    return ret;
}

/**
 * \brief           Drop an active record, preserving its identity for the next owner action.
 * \param[in,out]   state: Snapshot metadata, or NULL.
 */
void bench_sensor_frame_abandon(bench_sensor_frame_state_t* state)
{
    /* Ensure the active record can only be counted once. */
    if ((state != NULL) && (state->length > FRAME_EMPTY))
    {
        state->length = FRAME_EMPTY;
        state->index = FRAME_EMPTY;

        /* Saturate the observation rather than wrapping it. */
        if (state->dropped < UINT32_MAX)
        {
            ++state->dropped;
        }
    }
}

