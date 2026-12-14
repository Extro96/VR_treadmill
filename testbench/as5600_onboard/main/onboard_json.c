/* SPDX-License-Identifier: MIT */
/**
 * \file            onboard_json.c
 * \brief           Allocation-free JSON1 encoding of a projected snapshot.
 */

/******************************************************************************/
/*                                  INCLUDES                                  */
/******************************************************************************/

#include "onboard_json.h"
#include <stddef.h>
#include "bench_network_deadline.h"

/******************************************************************************/
/*                              PRIVATE DEFINES                               */
/******************************************************************************/

/* ------------------------------ DECIMAL DEFINES --------------------------- */
#define JSON_ZERO UINT32_C(0)       /* Empty output or decimal remainder. */
#define JSON_ONE UINT32_C(1)        /* One byte or digit. */
#define JSON_BASE UINT32_C(10)      /* Decimal radix. */
#define JSON_DIGITS UINT32_C(20)    /* Maximum uint64 decimal width. */
#define JSON_ASCII_ZERO UINT8_C(48) /* Decimal zero byte. */
#define JSON_QUOTE UINT8_C(34)      /* JSON quote byte. */
#define JSON_MINUS UINT8_C(45)      /* Negative integer sign. */

/******************************************************************************/
/*                               PRIVATE TYPES                                */
/******************************************************************************/

/** \brief Caller-owned bounded writer state. */
typedef struct
{
    uint8_t* bytes;    /*!< Caller-owned response. */
    uint32_t capacity; /*!< Complete response capacity. */
    uint32_t used;     /*!< Accepted bytes. */
    int32_t error;     /*!< Sticky overflow error. */
} json_writer_t;

/******************************************************************************/
/*                        PRIVATE FUNCTION DEFINITIONS                        */
/******************************************************************************/

/**
 * \brief Append one byte without overflowing the caller buffer.
 * \param[in,out] writer: Bounded output state.
 * \param[in] byte: Byte to append.
 */
static void prv_byte(json_writer_t* writer, uint8_t byte)
{
    /* Preserve the first error and reserve no implicit terminator. */
    if (writer->error == (int32_t)JSON_ZERO)
    {
        if (writer->used < writer->capacity)
        {
            writer->bytes[writer->used] = byte;
            ++writer->used;
        }
        else
        {
            writer->error = BENCH_ERROR_OVERFLOW;
        }
    }
}

/**
 * \brief Append a compile-time literal with a known bounded length.
 * \param[in,out] writer: Bounded output state.
 * \param[in] literal: Immutable literal bytes.
 * \param[in] length: Literal width excluding terminator.
 */
static void prv_literal(json_writer_t* writer, const void* literal, uint32_t length)
{
    const uint8_t* bytes = (const uint8_t*)literal;
    uint32_t index = JSON_ZERO;

    /* Each call is bounded by the fixed literal width. */
    for (index = JSON_ZERO; index < length; ++index)
    {
        prv_byte(writer, bytes[index]);
    }
}

/**
 * \brief Encode an optional integer with exact decimal arithmetic.
 * \param[in,out] writer: Bounded output state.
 * \param[in] magnitude: Nonnegative magnitude.
 * \param[in] present: Whether the value is available.
 * \param[in] quoted: Whether JSON requires a timestamp string.
 * \param[in] negative: Whether a signed value is below zero.
 */
static void prv_number(json_writer_t* writer, uint64_t magnitude, bool present, bool quoted, bool negative)
{
    uint32_t count = JSON_ZERO;
    uint8_t digits[JSON_DIGITS] = {JSON_ZERO};

    /* Invalid fields are represented only by null. */
    if (present == FALSE)
    {
        prv_literal(writer, "null", sizeof("null") - JSON_ONE);
    }
    else
    {
        /* Decimal conversion is at most twenty digits even at UINT64_MAX. */
        do
        {
            digits[count] = (uint8_t)(JSON_ASCII_ZERO + (magnitude % JSON_BASE));
            ++count;
            magnitude /= JSON_BASE;
        } while (magnitude > JSON_ZERO);
        if (quoted == TRUE)
        {
            prv_byte(writer, JSON_QUOTE);
        }
        if (negative == TRUE)
        {
            prv_byte(writer, JSON_MINUS);
        }
        for (; count > JSON_ZERO; --count)
        {
            prv_byte(writer, digits[count - JSON_ONE]);
        }
        if (quoted == TRUE)
        {
            prv_byte(writer, JSON_QUOTE);
        }
    }
}

/**
 * \brief Encode an explicitly typed boolean.
 * \param[in,out] writer: Bounded output state.
 * \param[in] present: Boolean field value.
 */
static void prv_boolean(json_writer_t* writer, bool present)
{
    /* JSON booleans are literal words, never integer values. */
    if (present == TRUE)
    {
        prv_literal(writer, "true", sizeof("true") - JSON_ONE);
    }
    else
    {
        prv_literal(writer, "false", sizeof("false") - JSON_ONE);
    }
}

/******************************************************************************/
/*                        PUBLIC FUNCTION DEFINITIONS                         */
/******************************************************************************/

/**
 * \brief Reserve termination time and reject activity budgets which lwIP would truncate to zero.
 * \param[in] remaining_us: Remaining original absolute session budget, including the termination reserve.
 * \param[out] timeout_ms: Floor conversion, zero when rejected.
 * \return `0` for a nonzero representable timeout, argument or timing error otherwise.
 */
int32_t onboard_socket_budget(uint32_t remaining_us, uint32_t* timeout_ms)
{
    uint32_t activity_us = JSON_ZERO;
    int32_t ret = 0;

    /* Validate output before publishing a conversion result. */
    if (timeout_ms == NULL)
    {
        ret = BENCH_ERROR_ARGUMENT;
    }
    /* Reserve the accepted termination interval inside the original absolute lifetime. */
    if (ret == 0)
    {
        *timeout_ms = JSON_ZERO;
        if (remaining_us <= ONBOARD_SOCKET_RESERVE_US)
        {
            ret = BENCH_ERROR_TIMING;
        }
    }
    /* Refuse a residual activity interval which lwIP would truncate into an infinite timeout. */
    if (ret == 0)
    {
        activity_us = remaining_us - ONBOARD_SOCKET_RESERVE_US;
        if (activity_us < ONBOARD_SOCKET_MS_US)
        {
            ret = BENCH_ERROR_TIMING;
        }
    }
    /* Round down only; neither the original deadline nor remaining budget is extended. */
    if (ret == 0)
    {
        *timeout_ms = activity_us / ONBOARD_SOCKET_MS_US;
    }
    return ret;
}

/**
 * \brief Admit one accepted socket into a free static slot with its own immutable deadline.
 * \param[in,out] sessions: HTTP-task-owned session table.
 * \param[in] socket_fd: Newly accepted nonnegative native socket.
 * \param[in] now_us: Monotonic admission time.
 * \return `0` when admitted, an argument, state, busy or timing error otherwise; no slot changes on error.
 */
int32_t onboard_session_admit(onboard_sessions_t* sessions, int32_t socket_fd, int64_t now_us)
{
    int64_t deadline_us = (int64_t)JSON_ZERO;
    uint32_t index = JSON_ZERO;
    uint32_t free_index = ONBOARD_HTTP_SESSIONS;
    int32_t ret = 0;

    /* Validate the table and descriptor before inspecting any slot. */
    if ((sessions == NULL) || (socket_fd < (int32_t)JSON_ZERO))
    {
        ret = BENCH_ERROR_ARGUMENT;
    }
    /* Refuse a descriptor already admitted and remember the first free slot. */
    for (index = JSON_ZERO; (ret == 0) && (index < ONBOARD_HTTP_SESSIONS); ++index)
    {
        if (sessions->slots[index].active == TRUE)
        {
            if (sessions->slots[index].fd == socket_fd)
            {
                ret = BENCH_ERROR_STATE;
            }
        }
        else if (free_index == ONBOARD_HTTP_SESSIONS)
        {
            free_index = index;
        }
        else
        {
            /* Later free slots are not needed. */
        }
    }
    /* The (N+1)th concurrent session is refused. */
    if ((ret == 0) && (free_index == ONBOARD_HTTP_SESSIONS))
    {
        ret = BENCH_ERROR_BUSY;
    }
    /* Fix the deadline before publishing the slot. */
    if (ret == 0)
    {
        ret = bench_network_deadline_start(now_us, &deadline_us);
    }
    if (ret == 0)
    {
        sessions->slots[free_index].deadline_us = deadline_us;
        sessions->slots[free_index].fd = socket_fd;
        sessions->slots[free_index].active = TRUE;
    }
    return ret;
}

/**
 * \brief Look up the immutable deadline of one admitted socket.
 * \param[in] sessions: HTTP-task-owned session table.
 * \param[in] socket_fd: Native socket to find.
 * \param[out] deadline_us: Original admission deadline, zero when not admitted.
 * \return `0` for an admitted socket, an argument or state error otherwise.
 */
int32_t onboard_session_deadline(const onboard_sessions_t* sessions, int32_t socket_fd, int64_t* deadline_us)
{
    uint32_t index = JSON_ZERO;
    int32_t ret = 0;

    /* Validate both pointers before publishing any output. */
    if ((sessions == NULL) || (deadline_us == NULL))
    {
        ret = BENCH_ERROR_ARGUMENT;
    }
    if (ret == 0)
    {
        *deadline_us = (int64_t)JSON_ZERO;
        ret = BENCH_ERROR_STATE;
    }
    /* Only an active slot owns its descriptor; an inactive slot's stale fields are ignored. */
    for (index = JSON_ZERO; (ret == BENCH_ERROR_STATE) && (index < ONBOARD_HTTP_SESSIONS); ++index)
    {
        if ((sessions->slots[index].active == TRUE) && (sessions->slots[index].fd == socket_fd))
        {
            *deadline_us = sessions->slots[index].deadline_us;
            ret = 0;
        }
    }
    return ret;
}

/**
 * \brief Release the slot owning one socket and return its original deadline.
 * \param[in,out] sessions: HTTP-task-owned session table.
 * \param[in] socket_fd: Native socket being closed.
 * \param[out] deadline_us: Original admission deadline, zero when not admitted; may be NULL.
 * \return \c TRUE when the socket held a slot, otherwise \c FALSE.
 */
bool onboard_session_release(onboard_sessions_t* sessions, int32_t socket_fd, int64_t* deadline_us)
{
    int64_t original_us = (int64_t)JSON_ZERO;
    uint32_t index = JSON_ZERO;
    bool admitted = FALSE;

    /* Clear exactly the owning slot; others keep their own deadlines. */
    if (sessions != NULL)
    {
        for (index = JSON_ZERO; (admitted == FALSE) && (index < ONBOARD_HTTP_SESSIONS); ++index)
        {
            if ((sessions->slots[index].active == TRUE) && (sessions->slots[index].fd == socket_fd))
            {
                original_us = sessions->slots[index].deadline_us;
                sessions->slots[index].active = FALSE;
                sessions->slots[index].deadline_us = (int64_t)JSON_ZERO;
                admitted = TRUE;
            }
        }
    }
    if (deadline_us != NULL)
    {
        *deadline_us = original_us;
    }
    return admitted;
}

/**
 * \brief Report whether one slot reached its deadline or termination reserve.
 * \param[in] sessions: HTTP-task-owned session table.
 * \param[in] index: Slot index below ONBOARD_HTTP_SESSIONS.
 * \param[in] now_us: Monotonic inspection time.
 * \param[out] socket_fd: Descriptor to shut down when expiring, unchanged otherwise.
 * \return \c TRUE for an active slot at or past its reserve, otherwise \c FALSE.
 */
bool onboard_session_expiring(const onboard_sessions_t* sessions, uint32_t index, int64_t now_us, int32_t* socket_fd)
{
    uint32_t remaining_us = JSON_ZERO;
    bool expiring = FALSE;

    /* An inactive or out-of-range slot never expires. */
    if ((sessions != NULL) && (socket_fd != NULL) && (index < ONBOARD_HTTP_SESSIONS) &&
        (sessions->slots[index].active == TRUE))
    {
        if ((bench_network_deadline_remaining(sessions->slots[index].deadline_us, now_us, &remaining_us) !=
             (int32_t)JSON_ZERO) ||
            (remaining_us <= ONBOARD_SOCKET_RESERVE_US))
        {
            *socket_fd = sessions->slots[index].fd;
            expiring = TRUE;
        }
    }
    return expiring;
}

/**
 * \brief Publish the result of one HTTP-owned close without retry or allocation.
 * \param[in,out] metrics: Static single-writer atomic observations.
 * \param[in] deadline_us: Original saved admission deadline, never refreshed.
 * \param[in] after_close_us: Clock sampled after native close returns.
 * \param[in] close_error: Native close return; only `0` qualifies a successful close.
 */
void onboard_close_record(onboard_close_metrics_t* metrics, int64_t deadline_us, int64_t after_close_us,
                          int32_t close_error)
{
    uint64_t elapsed_us = UINT64_MAX;
    int64_t admitted_us = (int64_t)JSON_ZERO;
    uint32_t age_us = UINT32_MAX;
    uint32_t previous = JSON_ZERO;

    /* Failed closes never manufacture successful last or maximum ages. */
    if (metrics != NULL)
    {
        if (close_error != (int32_t)JSON_ZERO)
        {
            previous = atomic_load_explicit(&metrics->errors, memory_order_relaxed);
            if (previous < UINT32_MAX)
            {
                ++previous;
            }
            atomic_store_explicit(&metrics->errors, previous, memory_order_release);
        }
        else
        {
            /* Recover admission only from its original deadline, rejecting invalid clock arithmetic. */
            if (deadline_us >= (int64_t)BENCH_NETWORK_SESSION_US)
            {
                admitted_us = deadline_us - BENCH_NETWORK_SESSION_US;
                if (after_close_us >= admitted_us)
                {
                    elapsed_us = (uint64_t)(after_close_us - admitted_us);
                }
            }
            age_us = (elapsed_us <= UINT32_MAX) ? (uint32_t)elapsed_us : UINT32_MAX;
            previous = atomic_load_explicit(&metrics->maximum_us, memory_order_relaxed);
            if (age_us > previous)
            {
                atomic_store_explicit(&metrics->maximum_us, age_us, memory_order_release);
            }
            atomic_store_explicit(&metrics->last_us, age_us, memory_order_release);
        }
    }
}

/**
 * \brief Read independent single-word observations without borrowing HTTP state.
 * \param[in] source: Static atomic close observations.
 * \param[out] destination: Service-owned sequential observations, not a transactional tuple.
 */
void onboard_close_read(const onboard_close_metrics_t* source, onboard_metrics_t* destination)
{
    /* Independent acquire loads are bounded and cannot delay the acquisition owner. */
    if ((source != NULL) && (destination != NULL))
    {
        destination->close_last_us = atomic_load_explicit(&source->last_us, memory_order_acquire);
        destination->close_maximum_us = atomic_load_explicit(&source->maximum_us, memory_order_acquire);
        destination->close_errors = atomic_load_explicit(&source->errors, memory_order_acquire);
    }
}

/**
 * \brief Encode every field of the frozen JSON1 contract without allocation.
 * \param[in] value: Freshly projected immutable snapshot.
 * \param[in] metrics: HTTP-task-owned SDK resource observations.
 * \param[out] output: Caller-owned response bytes, no terminator required.
 * \param[in] capacity: Available response bytes, at most ONBOARD_JSON_BYTES.
 * \param[out] length: Encoded bytes, zero on error.
 * \return `0` on success, argument or overflow error otherwise.
 */
int32_t onboard_json_encode(const onboard_value_t* value, const onboard_http_metrics_t* metrics, void* output,
                            uint32_t capacity, uint32_t* length)
{
    json_writer_t writer = {
        .bytes = (uint8_t*)output, .capacity = capacity, .used = JSON_ZERO, .error = (int32_t)JSON_ZERO};
    uint32_t index = JSON_ZERO;
    int32_t ret = 0;
    bool measured = FALSE;

    /* Validate the complete caller-owned output contract before dereferencing data. */
    if ((value == NULL) || (metrics == NULL) || (output == NULL) || (length == NULL) || (capacity > ONBOARD_JSON_BYTES))
    {
        ret = BENCH_ERROR_ARGUMENT;
        /* An available output length still reports no completed body on invalid input. */
        if (length != NULL)
        {
            *length = JSON_ZERO;
        }
    }
    /* Encode only copied values; no estimator or service cache is accessible here. */
    if (ret == 0)
    {
        *length = JSON_ZERO;
        measured = (value->counts.cycles > JSON_ZERO) ? TRUE : FALSE;
        prv_literal(&writer, "{\"schema\":1,\"source\":\"REAL\",\"now_us\":",
                    sizeof("{\"schema\":1,\"source\":\"REAL\",\"now_us\":") - JSON_ONE);
        prv_number(&writer, value->copy_us, TRUE, TRUE, FALSE);
        prv_literal(&writer, ",\"sample_us\":", sizeof(",\"sample_us\":") - JSON_ONE);
        prv_number(&writer, value->sample.sample_us, measured, TRUE, FALSE);
        prv_literal(&writer, ",\"speed_center_us\":", sizeof(",\"speed_center_us\":") - JSON_ONE);
        prv_number(&writer, value->rotation.speed_center_us, value->rotation.speed_valid, TRUE, FALSE);
        prv_literal(&writer, ",\"acceleration_center_us\":", sizeof(",\"acceleration_center_us\":") - JSON_ONE);
        prv_number(&writer, value->rotation.acceleration_center_us, value->rotation.acceleration_valid, TRUE, FALSE);
        prv_literal(&writer, ",\"age_us\":", sizeof(",\"age_us\":") - JSON_ONE);
        prv_number(&writer, value->age_us, measured, FALSE, FALSE);
        prv_literal(&writer, ",\"raw\":", sizeof(",\"raw\":") - JSON_ONE);
        prv_number(&writer, value->sample.raw_angle, value->sample.valid, FALSE, FALSE);
        prv_literal(&writer, ",\"status\":", sizeof(",\"status\":") - JSON_ONE);
        prv_number(&writer, value->diagnostic.status, value->diagnostic.status_present, FALSE, FALSE);
        prv_literal(&writer, ",\"angle_mdeg\":", sizeof(",\"angle_mdeg\":") - JSON_ONE);
        prv_number(&writer, value->rotation.angle_mdeg, value->rotation.angle_valid, FALSE, FALSE);
        prv_literal(&writer, ",\"speed_mdeg_s\":", sizeof(",\"speed_mdeg_s\":") - JSON_ONE);
        prv_number(&writer,
                   (uint64_t)(((int64_t)(value->rotation.speed_mdeg_per_second) < (int64_t)JSON_ZERO)
                                  ? -(int64_t)(value->rotation.speed_mdeg_per_second)
                                  : (int64_t)(value->rotation.speed_mdeg_per_second)),
                   value->rotation.speed_valid, FALSE,
                   ((value->rotation.speed_mdeg_per_second) < (int32_t)JSON_ZERO) ? TRUE : FALSE);
        prv_literal(&writer, ",\"acceleration_mdeg_s2\":", sizeof(",\"acceleration_mdeg_s2\":") - JSON_ONE);
        prv_number(&writer,
                   (uint64_t)(((int64_t)(value->rotation.acceleration_mdeg_per_second_squared) < (int64_t)JSON_ZERO)
                                  ? -(int64_t)(value->rotation.acceleration_mdeg_per_second_squared)
                                  : (int64_t)(value->rotation.acceleration_mdeg_per_second_squared)),
                   value->rotation.acceleration_valid, FALSE,
                   ((value->rotation.acceleration_mdeg_per_second_squared) < (int32_t)JSON_ZERO) ? TRUE : FALSE);
        prv_literal(&writer, ",\"phase\":", sizeof(",\"phase\":") - JSON_ONE);
        prv_number(&writer, value->rotation.phase, TRUE, FALSE, FALSE);
        prv_literal(&writer, ",\"valid\":{", sizeof(",\"valid\":{") - JSON_ONE);
        prv_literal(&writer, "\"raw\":", sizeof("\"raw\":") - JSON_ONE);
        prv_boolean(&writer, value->sample.valid);
        prv_literal(&writer, ",\"angle\":", sizeof(",\"angle\":") - JSON_ONE);
        prv_boolean(&writer, value->rotation.angle_valid);
        prv_literal(&writer, ",\"speed\":", sizeof(",\"speed\":") - JSON_ONE);
        prv_boolean(&writer, value->rotation.speed_valid);
        prv_literal(&writer, ",\"acceleration\":", sizeof(",\"acceleration\":") - JSON_ONE);
        prv_boolean(&writer, value->rotation.acceleration_valid);
        prv_literal(&writer, ",\"status\":", sizeof(",\"status\":") - JSON_ONE);
        prv_boolean(&writer, value->diagnostic.status_present);
        prv_literal(&writer, "},\"errors\":{\"native\":", sizeof("},\"errors\":{\"native\":") - JSON_ONE);
        prv_number(&writer,
                   (uint64_t)(((int64_t)(value->native_error) < (int64_t)JSON_ZERO) ? -(int64_t)(value->native_error)
                                                                                    : (int64_t)(value->native_error)),
                   TRUE, FALSE, ((value->native_error) < (int32_t)JSON_ZERO) ? TRUE : FALSE);
        prv_literal(&writer, ",\"admission\":", sizeof(",\"admission\":") - JSON_ONE);
        prv_number(&writer,
                   (uint64_t)(((int64_t)(value->admission_error) < (int64_t)JSON_ZERO)
                                  ? -(int64_t)(value->admission_error)
                                  : (int64_t)(value->admission_error)),
                   TRUE, FALSE, ((value->admission_error) < (int32_t)JSON_ZERO) ? TRUE : FALSE);
        prv_literal(&writer, "},\"counts\":{", sizeof("},\"counts\":{") - JSON_ONE);
        prv_literal(&writer, "\"cycles\":", sizeof("\"cycles\":") - JSON_ONE);
        prv_number(&writer, value->counts.cycles, TRUE, FALSE, FALSE);
        prv_literal(&writer, ",\"native_errors\":", sizeof(",\"native_errors\":") - JSON_ONE);
        prv_number(&writer, value->counts.native_errors, TRUE, FALSE, FALSE);
        prv_literal(&writer, ",\"slow_reads\":", sizeof(",\"slow_reads\":") - JSON_ONE);
        prv_number(&writer, value->counts.slow_reads, TRUE, FALSE, FALSE);
        prv_literal(&writer, ",\"magnet_errors\":", sizeof(",\"magnet_errors\":") - JSON_ONE);
        prv_number(&writer, value->counts.magnet_errors, TRUE, FALSE, FALSE);
        prv_literal(&writer, ",\"timing_errors\":", sizeof(",\"timing_errors\":") - JSON_ONE);
        prv_number(&writer, value->counts.timing_errors, TRUE, FALSE, FALSE);
        prv_literal(&writer, ",\"core_errors\":", sizeof(",\"core_errors\":") - JSON_ONE);
        prv_number(&writer, value->counts.core_errors, TRUE, FALSE, FALSE);
        prv_literal(&writer, ",\"publish_drops\":", sizeof(",\"publish_drops\":") - JSON_ONE);
        prv_number(&writer, value->counts.publish_drops, TRUE, FALSE, FALSE);
        prv_literal(&writer, ",\"skipped\":", sizeof(",\"skipped\":") - JSON_ONE);
        prv_number(&writer, value->counts.skipped, TRUE, FALSE, FALSE);
        prv_literal(&writer, ",\"phase_entries\":[", sizeof(",\"phase_entries\":[") - JSON_ONE);
        for (index = JSON_ZERO; index < ONBOARD_PHASE_COUNT; ++index)
        {
            if (index > JSON_ZERO)
            {
                prv_literal(&writer, ",", sizeof(",") - JSON_ONE);
            }
            prv_number(&writer, value->counts.phase_entries[index], TRUE, FALSE, FALSE);
        }
        prv_literal(&writer, "]},\"timing\":{\"bus_us\":", sizeof("]},\"timing\":{\"bus_us\":") - JSON_ONE);
        prv_number(&writer, value->sample.bus_duration_us, measured, FALSE, FALSE);
        prv_literal(&writer, ",\"core_us\":", sizeof(",\"core_us\":") - JSON_ONE);
        prv_number(&writer, value->core_us, measured, FALSE, FALSE);
        prv_literal(&writer, ",\"cycle_us\":", sizeof(",\"cycle_us\":") - JSON_ONE);
        prv_number(&writer, value->cycle_us, measured, FALSE, FALSE);
        prv_literal(&writer, "},\"resources\":{", sizeof("},\"resources\":{") - JSON_ONE);
        prv_literal(&writer, "\"heap_free_bytes\":", sizeof("\"heap_free_bytes\":") - JSON_ONE);
        prv_number(&writer, metrics->heap_free_bytes, TRUE, FALSE, FALSE);
        prv_literal(&writer, ",\"heap_minimum_bytes\":", sizeof(",\"heap_minimum_bytes\":") - JSON_ONE);
        prv_number(&writer, metrics->heap_minimum_bytes, TRUE, FALSE, FALSE);
        prv_literal(&writer, ",\"heap_largest_bytes\":", sizeof(",\"heap_largest_bytes\":") - JSON_ONE);
        prv_number(&writer, metrics->heap_largest_bytes, TRUE, FALSE, FALSE);
        prv_literal(&writer, ",\"http_stack_free_bytes\":", sizeof(",\"http_stack_free_bytes\":") - JSON_ONE);
        prv_number(&writer, metrics->http_stack_free_bytes, TRUE, FALSE, FALSE);
        prv_literal(&writer, "}}", sizeof("}}") - JSON_ONE);
        ret = writer.error;
    }
    /* Publish a complete length only after all bounded writes succeed. */
    if (ret == 0)
    {
        *length = writer.used;
    }
    return ret;
}

