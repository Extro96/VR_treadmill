/**
 * \file            bench_http.c
 * \brief           Fixed HTTP request classification and response preparation.
 *
 * Encoding requires ASCII digits and uses fixed-width integers without packed or
 * native-endian wire copies. HTTP storage has one task owner; admission is one
 * aligned lock-free 32-bit CAS, never a wait. Only reader-local copied snapshots
 * are formatted. No SDK, peripheral, clock, heap or DMA operation is performed.
 * Destination storage remains borrowed for the synchronous call only.
 */

/******************************************************************************/
/*                                  INCLUDES                                  */
/******************************************************************************/

#include "bench_http.h"

#include <string.h>

/******************************************************************************/
/*                              PRIVATE DEFINES                               */
/******************************************************************************/

/* ----------------------------- VALUE DEFINES ------------------------------ */

#define HTTP_ZERO UINT32_C(0)                               /* Initial count or empty value. */
#define HTTP_ONE UINT32_C(1)                                /* One request, terminator or increment. */
#define HTTP_GET UINT32_C(1)                                /* Adapter-normalized GET method. */
#define HTTP_HEADER_LIMIT UINT32_C(512)                     /* Maximum accepted cumulative header bytes. */
#define HTTP_JSON_SCHEMA UINT32_C(1)                        /* Contract schema version. */
#define HTTP_DECIMAL_BASE UINT64_C(10)                      /* Decimal wire representation radix. */
#define HTTP_DECIMAL_LEADING UINT64_C(10000000000000000000) /* Highest decimal place in a uint64 value. */
#define HTTP_DECIMAL_DIGITS UINT32_C(20)                    /* Maximum digits of a uint64 value. */
#define HTTP_DIGIT_ZERO UINT8_C(48)                         /* ASCII decimal zero. */
#define HTTP_DIGIT_NINE UINT8_C(57)                         /* ASCII decimal nine. */
#define HTTP_DOT UINT8_C(46)                                /* ASCII IPv4 separator. */
#define HTTP_RAW_MAX UINT16_C(4095)                         /* Largest AS5600 raw angle. */
#define HTTP_LITERAL_BYTES UINT32_C(768)                    /* Conservative bound for fixed keys and punctuation. */
#define HTTP_NUMBER_BYTES UINT32_C(416) /* Bound for six uint64 and twenty-six 32-bit tokens (394 bytes). */
#define HTTP_OTHER_BYTES UINT32_C(96)   /* Four booleans, source, phase, Wi-Fi and IPv4 strings. */
#define HTTP_BODY_BOUND (HTTP_LITERAL_BYTES + HTTP_NUMBER_BYTES + HTTP_OTHER_BYTES) /* Schema body bound. */
#define HTTP_TEXT(writer, text)                                                                                        \
    (prv_text((writer), (text), ((uint32_t)sizeof(text) - HTTP_ONE))) /* Append a literal. */

/* ----------------------------- TEXT DEFINES ------------------------------- */

#define HTTP_ROOT_LENGTH UINT32_C(1)      /* Length of the root route. */
#define HTTP_SNAPSHOT_LENGTH UINT32_C(13) /* Length of the snapshot route. */

/*
 * Current fixed literal calls total 649 bytes even counting mutually exclusive branches.
 * Six quoted uint64 values require at most 132 bytes; twenty-four unsigned 32-bit
 * values and two signed values require at most 262 bytes, including both signed minima.
 * Four booleans require 20 bytes, phase and station strings 26 bytes, and IPv4 15 bytes.
 * Null tokens fit the corresponding numeric bound except raw byte fields, whose
 * ten-byte allowance already exceeds null. Source literals are included in 649.
 * The conservative 1280-byte bound therefore covers the 1104-byte sum and terminator.
 */
_Static_assert(HTTP_BODY_BOUND < BENCH_HTTP_JSON_BYTES, "Schema body must fit its static buffer");

/******************************************************************************/
/*                               PRIVATE TYPES                                */
/******************************************************************************/

/**
 * \brief           Bounded byte writer with a sticky capacity failure.
 */
typedef struct http_writer
{
    uint8_t* bytes;    /*!< Caller-owned body storage. */
    uint32_t capacity; /*!< Capacity including one local terminator. */
    uint32_t length;   /*!< Bytes successfully appended. */
    bool overflow;     /*!< Further writes are refused after the first failure. */
} http_writer_t;

/******************************************************************************/
/*                        PRIVATE FUNCTION DEFINITIONS                        */
/******************************************************************************/

/**
 * \brief           Append fixed text without inspecting memory beyond its bound.
 * \param[in,out]   writer: Destination and sticky status.
 * \param[in]       text: Literal or previously bounded text.
 * \param[in]       length: Exact number of source bytes.
 */
static void prv_text(http_writer_t* writer, const void* text, uint32_t length)
{
    /* Reserve the terminator before copying any part of this field. */
    if (writer->overflow == FALSE)
    {
        if (length >= (writer->capacity - writer->length))
        {
            writer->overflow = TRUE;
        }
        else
        {
            (void)memcpy(&writer->bytes[writer->length], text, length);
            writer->length += length;
        }
    }
}

/**
 * \brief           Append a decimal unsigned integer with optional JSON quotes.
 * \param[in,out]   writer: Destination and sticky status.
 * \param[in]       value: Exact unsigned value.
 * \param[in]       present: Emit `null` when unavailable.
 * \param[in]       quoted: Quote 64-bit dates and identity.
 */
static void prv_unsigned(http_writer_t* writer, uint64_t value, bool present, bool quoted)
{
    uint64_t divisor = HTTP_DECIMAL_LEADING;
    uint32_t count = HTTP_ZERO;
    uint8_t digit = HTTP_ZERO;
    bool started = FALSE;

    /* Represent missing values explicitly without inventing numerical zero. */
    if (present == FALSE)
    {
        HTTP_TEXT(writer, "null");
    }
    else
    {
        /* Dates use exact decimal strings; ordinary integer tokens remain unquoted. */
        if (quoted == TRUE)
        {
            HTTP_TEXT(writer, "\"");
        }

        /* Visit exactly twenty decimal places without automatic or dynamic scratch buffers. */
        for (count = HTTP_ZERO; count < HTTP_DECIMAL_DIGITS; ++count)
        {
            digit = (uint8_t)(value / divisor);
            value %= divisor;
            if ((digit > HTTP_ZERO) || (started == TRUE) || (divisor == HTTP_ONE))
            {
                started = TRUE;
                digit += HTTP_DIGIT_ZERO;
                prv_text(writer, &digit, HTTP_ONE);
            }
            divisor /= HTTP_DECIMAL_BASE;
        }

        /* Close only the JSON string representation requested by the caller. */
        if (quoted == TRUE)
        {
            HTTP_TEXT(writer, "\"");
        }
    }
}

/**
 * \brief           Append a signed 32-bit measurement safely including `INT32_MIN`.
 * \param[in,out]   writer: Destination and sticky status.
 * \param[in]       value: Signed measurement.
 * \param[in]       present: Whether the measurement is valid.
 */
static void prv_signed(http_writer_t* writer, int32_t value, bool present)
{
    int64_t wide = value;

    /* Widen before negation so the minimum signed 32-bit value is representable. */
    if ((present == TRUE) && (wide < (int64_t)HTTP_ZERO))
    {
        HTTP_TEXT(writer, "-");
        wide = -wide;
    }
    prv_unsigned(writer, (uint64_t)wide, present, FALSE);
}

/**
 * \brief           Append one JSON boolean.
 * \param[in,out]   writer: Destination and sticky status.
 * \param[in]       value: Boolean to append.
 */
static void prv_boolean(http_writer_t* writer, bool value)
{
    /* JSON boolean tokens are fixed and never obtained from external strings. */
    if (value == TRUE)
    {
        HTTP_TEXT(writer, "true");
    }
    else
    {
        HTTP_TEXT(writer, "false");
    }
}

/**
 * \brief           Append a checked movement phase as its contract enumeration.
 * \param[in,out]   writer: Destination and sticky status.
 * \param[in]       phase: Validated phase code.
 */
static void prv_phase(http_writer_t* writer, uint32_t phase)
{
    /* Every possible phase maps to a fixed string, never a numeric code. */
    switch (phase)
    {
        case BENCH_PHASE_WARMUP:
            HTTP_TEXT(writer, "\"WARMUP\"");
            break;
        case BENCH_PHASE_STOPPED:
            HTTP_TEXT(writer, "\"STOPPED\"");
            break;
        case BENCH_PHASE_STEADY:
            HTTP_TEXT(writer, "\"STEADY\"");
            break;
        case BENCH_PHASE_ACCELERATING:
            HTTP_TEXT(writer, "\"ACCELERATING\"");
            break;
        case BENCH_PHASE_DECELERATING:
            HTTP_TEXT(writer, "\"DECELERATING\"");
            break;
        case BENCH_PHASE_REVERSING:
            HTTP_TEXT(writer, "\"REVERSING\"");
            break;
        default:
            HTTP_TEXT(writer, "\"INVALID\"");
            break;
    }
}

/**
 * \brief           Append a checked station state as its contract enumeration.
 * \param[in,out]   writer: Destination and sticky status.
 * \param[in]       state: Validated station state.
 */
static void prv_state(http_writer_t* writer, uint32_t state)
{
    /* Keep platform numeric states out of the public JSON schema. */
    switch (state)
    {
        case BENCH_NETWORK_CONNECTING:
            HTTP_TEXT(writer, "\"CONNECTING\"");
            break;
        case BENCH_NETWORK_WAIT_IP:
            HTTP_TEXT(writer, "\"WAIT_IP\"");
            break;
        case BENCH_NETWORK_READY:
            HTTP_TEXT(writer, "\"READY\"");
            break;
        default:
            HTTP_TEXT(writer, "\"DOWN\"");
            break;
    }
}

/**
 * \brief           Increment a counter without wrapping.
 * \param[in,out]   value: Counter to increment.
 */
static void prv_saturate(uint32_t* value)
{
    /* Preserve a terminal saturated count. */
    if (*value < UINT32_MAX)
    {
        ++(*value);
    }
}

/******************************************************************************/
/*                       PUBLIC FUNCTION DEFINITIONS                          */
/******************************************************************************/

/**
 * \brief           Initialize one static HTTP response context.
 * \param[out]      http: Caller-owned static HTTP storage.
 * \return          `0` on success, an error code otherwise.
 */
int32_t bench_http_init(bench_http_t* http)
{
    int32_t ret = 0;

    /* Validate caller-owned storage. */
    if (http == NULL)
    {
        ret = BENCH_ERROR_ARGUMENT;
    }

    /* Clear every application-owned byte and initialize copy admission. */
    if (ret == 0)
    {
        (void)memset(http, HTTP_ZERO, sizeof(*http));
        atomic_init(&http->admission, BENCH_PUBLICATION_FREE);
    }

    return ret;
}

/**
 * \brief           Classify one normalized request without retaining SDK pointers.
 * \param[in]       request: Adapter-copied request fields.
 * \param[out]      route: Accepted route or BENCH_HTTP_ROUTE_NONE.
 * \param[out]      status: Fixed response status.
 * \return          `0` on an accepted route, an error code otherwise.
 */
int32_t bench_http_validate_request(const bench_http_request_t* request, uint32_t* route, uint32_t* status)
{
    int32_t ret = 0;

    /* Validate fixed output storage before inspecting request fields. */
    if ((request == NULL) || (route == NULL) || (status == NULL))
    {
        ret = BENCH_ERROR_ARGUMENT;
    }

    /* Initialize every valid output to a bounded rejection. */
    if (ret == 0)
    {
        *route = BENCH_HTTP_ROUTE_NONE;
        *status = BENCH_HTTP_STATUS_BAD_REQUEST;
    }

    /* Reject missing normalized parser fields as a malformed request. */
    if ((ret == 0) && (request->complete == FALSE))
    {
        ret = BENCH_ERROR_RANGE;
    }

    /* Reject only URI capacity violations with the dedicated URI status. */
    if ((ret == 0) && (request->uri_length >= BENCH_HTTP_URI_BYTES))
    {
        *status = BENCH_HTTP_STATUS_URI_TOO_LONG;
        ret = BENCH_ERROR_RANGE;
    }

    /* Reject unsupported parser-level header totals. */
    if ((ret == 0) && (request->header_bytes > HTTP_HEADER_LIMIT))
    {
        *status = BENCH_HTTP_STATUS_HEADERS_TOO_LONG;
        ret = BENCH_ERROR_RANGE;
    }

    /* Reject all methods other than the single supported GET method. */
    if ((ret == 0) && (request->method != HTTP_GET))
    {
        *status = BENCH_HTTP_STATUS_METHOD;
        ret = BENCH_ERROR_RANGE;
    }

    /* Reject bodies and transfer coding before selecting the route. */
    if ((ret == 0) && ((request->transfer_encoding_present == TRUE) ||
                       ((request->content_length_present == TRUE) && (request->content_length > HTTP_ZERO))))
    {
        *status = BENCH_HTTP_STATUS_BAD_REQUEST;
        ret = BENCH_ERROR_RANGE;
    }

    /* Select exactly one literal route from the copied NUL-terminated URI. */
    if ((ret == 0) && (request->uri[request->uri_length] != HTTP_ZERO))
    {
        *status = BENCH_HTTP_STATUS_BAD_REQUEST;
        ret = BENCH_ERROR_RANGE;
    }
    if ((ret == 0) && (request->uri_length == HTTP_ROOT_LENGTH) && (memcmp(request->uri, "/", HTTP_ROOT_LENGTH) == 0))
    {
        *route = BENCH_HTTP_ROUTE_ASSET;
        *status = BENCH_HTTP_STATUS_OK;
    }
    if ((ret == 0) && (request->uri_length == HTTP_SNAPSHOT_LENGTH) &&
        (memcmp(request->uri, "/api/snapshot", HTTP_SNAPSHOT_LENGTH) == 0))
    {
        *route = BENCH_HTTP_ROUTE_SNAPSHOT;
        *status = BENCH_HTTP_STATUS_OK;
    }
    if ((ret == 0) && (*route == BENCH_HTTP_ROUTE_NONE))
    {
        *status = BENCH_HTTP_STATUS_NOT_FOUND;
        ret = BENCH_ERROR_RANGE;
    }

    return ret;
}

/**
 * \brief           Encode one snapshot into the fixed JSON contract buffer.
 * \param[in]       snapshot: Coherently copied measurement snapshot.
 * \param[in]       response: Immutable public network and HTTP data.
 * \param[out]      destination: Fixed destination storage.
 * \param[in]       capacity: Destination byte capacity including terminator.
 * \param[out]      length: JSON byte count excluding terminator.
 * \return          `0` on success, an error code otherwise.
 */
int32_t bench_encode_snapshot(const bench_snapshot_t* snapshot, const bench_response_context_t* response,
                              void* destination, uint32_t capacity, uint32_t* length)
{
    http_writer_t writer = {
        .bytes = (uint8_t*)destination, .capacity = capacity, .length = HTTP_ZERO, .overflow = FALSE};
    uint32_t ipv4_length = HTTP_ZERO;
    uint32_t index = HTTP_ZERO;
    int32_t ret = 0;

    /* Initialize every available length output before validating dependent inputs. */
    if (length != NULL)
    {
        *length = HTTP_ZERO;
    }

    /* Clear a writable destination so argument failures never expose an old response. */
    if ((ret == 0) && (destination != NULL) && (capacity > HTTP_ZERO))
    {
        writer.bytes[HTTP_ZERO] = HTTP_ZERO;
    }

    /* Reject absent owners before dereferencing any snapshot or response field. */
    if ((ret == 0) && ((snapshot == NULL) || (response == NULL) || (destination == NULL) || (length == NULL) ||
                       (capacity < HTTP_ONE)))
    {
        ret = BENCH_ERROR_ARGUMENT;
    }

    /* Validate finite enums, raw range and derivative validity dependencies. */
    if ((ret == 0) &&
        ((snapshot->rotation.phase > BENCH_PHASE_INVALID) || (response->network.state > BENCH_NETWORK_READY) ||
         ((snapshot->sample.valid == TRUE) && (snapshot->sample.raw_angle > HTTP_RAW_MAX)) ||
         ((snapshot->rotation.speed_valid == TRUE) &&
          ((snapshot->rotation.angle_valid == FALSE) || (snapshot->diagnostic.status_present == FALSE) ||
           (snapshot->diagnostic.magnet_ok == FALSE))) ||
         ((snapshot->rotation.acceleration_valid == TRUE) && (snapshot->rotation.speed_valid == FALSE))))
    {
        ret = BENCH_ERROR_RANGE;
    }

    /* Bound address reads and forbid JSON metacharacters in the sole variable string. */
    if ((ret == 0) && (response->network.ipv4_present == TRUE))
    {
        for (index = HTTP_ZERO; (index < BENCH_NETWORK_IPV4_TEXT_BYTES) && (response->network.ipv4[index] != HTTP_ZERO);
             ++index)
        {
            if (((response->network.ipv4[index] < HTTP_DIGIT_ZERO) ||
                 (response->network.ipv4[index] > HTTP_DIGIT_NINE)) &&
                (response->network.ipv4[index] != HTTP_DOT))
            {
                ret = BENCH_ERROR_RANGE;
            }
        }
        ipv4_length = index;
        if ((ret == 0) && ((ipv4_length >= BENCH_NETWORK_IPV4_TEXT_BYTES) ||
                           (response->network.state != BENCH_NETWORK_READY) || (ipv4_length == HTTP_ZERO)))
        {
            ret = BENCH_ERROR_RANGE;
        }
    }

    /* Serialize only immutable copied values; every optional value has an explicit null condition. */
    if (ret == 0)
    {
        HTTP_TEXT(&writer, "{\"schema\":");
        prv_unsigned(&writer, HTTP_JSON_SCHEMA, TRUE, FALSE);
        HTTP_TEXT(&writer, ",\"source\":");
        if (response->simulated == TRUE)
        {
            HTTP_TEXT(&writer, "\"SIMULATED\"");
        }
        else
        {
            HTTP_TEXT(&writer, "\"REAL\"");
        }
        HTTP_TEXT(&writer, ",\"boot_id\":");
        prv_unsigned(&writer, snapshot->boot_id, TRUE, TRUE);
        HTTP_TEXT(&writer, ",\"sequence\":");
        prv_unsigned(&writer, snapshot->sequence, TRUE, FALSE);
        HTTP_TEXT(&writer, ",\"sample_us\":");
        prv_unsigned(&writer, snapshot->sample.sample_us, TRUE, TRUE);
        HTTP_TEXT(&writer, ",\"published_us\":");
        prv_unsigned(&writer, snapshot->published_us, TRUE, TRUE);
        HTTP_TEXT(&writer, ",\"speed_center_us\":");
        prv_unsigned(&writer, snapshot->rotation.speed_center_us, snapshot->rotation.speed_valid, TRUE);
        HTTP_TEXT(&writer, ",\"acceleration_center_us\":");
        prv_unsigned(&writer, snapshot->rotation.acceleration_center_us, snapshot->rotation.acceleration_valid, TRUE);
        HTTP_TEXT(&writer, ",\"sample_age_us\":");
        prv_unsigned(&writer, snapshot->sample_age_us, snapshot->sample_age_present, FALSE);
        HTTP_TEXT(&writer, ",\"sample_dt_us\":");
        prv_unsigned(&writer, snapshot->sample_interval_us, snapshot->sample_interval_us > HTTP_ZERO, FALSE);
        HTTP_TEXT(&writer, ",\"i2c_duration_us\":");
        prv_unsigned(&writer, snapshot->raw_attempt.duration_us, snapshot->raw_attempt.duration_present, FALSE);
        HTTP_TEXT(&writer, ",\"diagnostic_age_us\":");
        prv_unsigned(&writer, snapshot->diagnostic_age_us, snapshot->diagnostic_age_present, FALSE);
        HTTP_TEXT(&writer, ",\"raw\":{\"angle\":");
        prv_unsigned(&writer, snapshot->sample.raw_angle, snapshot->sample.valid, FALSE);
        HTTP_TEXT(&writer, ",\"status\":");
        prv_unsigned(&writer, snapshot->diagnostic.status, snapshot->diagnostic.status_present, FALSE);
        HTTP_TEXT(&writer, ",\"agc\":");
        prv_unsigned(&writer, snapshot->diagnostic.automatic_gain, snapshot->diagnostic.quality_present, FALSE);
        HTTP_TEXT(&writer, ",\"magnitude\":");
        prv_unsigned(&writer, snapshot->diagnostic.magnitude, snapshot->diagnostic.quality_present, FALSE);
        HTTP_TEXT(&writer, "},\"angle_mdeg\":");
        prv_unsigned(&writer, snapshot->rotation.angle_mdeg, snapshot->rotation.angle_valid, FALSE);
        HTTP_TEXT(&writer, ",\"speed_mdeg_s\":");
        prv_signed(&writer, snapshot->rotation.speed_mdeg_per_second, snapshot->rotation.speed_valid);
        HTTP_TEXT(&writer, ",\"acceleration_mdeg_s2\":");
        prv_signed(&writer, snapshot->rotation.acceleration_mdeg_per_second_squared,
                   snapshot->rotation.acceleration_valid);
        HTTP_TEXT(&writer, ",\"valid\":{\"angle\":");
        prv_boolean(&writer, snapshot->rotation.angle_valid);
        HTTP_TEXT(&writer, ",\"speed\":");
        prv_boolean(&writer, snapshot->rotation.speed_valid);
        HTTP_TEXT(&writer, ",\"acceleration\":");
        prv_boolean(&writer, snapshot->rotation.acceleration_valid);
        HTTP_TEXT(&writer, "},\"magnet_ok\":");
        if (snapshot->diagnostic.status_present == TRUE)
        {
            prv_boolean(&writer, snapshot->diagnostic.magnet_ok);
        }
        else
        {
            HTTP_TEXT(&writer, "null");
        }
        HTTP_TEXT(&writer, ",\"phase\":");
        prv_phase(&writer, snapshot->rotation.phase);
        HTTP_TEXT(&writer, ",\"phase_counts\":{");
        HTTP_TEXT(&writer, "\"stopped\":");
        prv_unsigned(&writer, snapshot->phase_counts.stopped, TRUE, FALSE);
        HTTP_TEXT(&writer, ",\"steady\":");
        prv_unsigned(&writer, snapshot->phase_counts.steady, TRUE, FALSE);
        HTTP_TEXT(&writer, ",\"accelerating\":");
        prv_unsigned(&writer, snapshot->phase_counts.accelerating, TRUE, FALSE);
        HTTP_TEXT(&writer, ",\"decelerating\":");
        prv_unsigned(&writer, snapshot->phase_counts.decelerating, TRUE, FALSE);
        HTTP_TEXT(&writer, ",\"reversing\":");
        prv_unsigned(&writer, snapshot->phase_counts.reversing, TRUE, FALSE);
        HTTP_TEXT(&writer, ",\"invalid\":");
        prv_unsigned(&writer, snapshot->phase_counts.invalid, TRUE, FALSE);
        HTTP_TEXT(&writer, "},\"last_phase_us\":");
        prv_unsigned(&writer, snapshot->phase_counts.last_phase_us, TRUE, TRUE);
        HTTP_TEXT(&writer, ",\"counters\":{");
        HTTP_TEXT(&writer, "\"i2c_error\":");
        prv_unsigned(&writer, snapshot->counters.bus_error, TRUE, FALSE);
        HTTP_TEXT(&writer, ",\"diagnostic_error\":");
        prv_unsigned(&writer, snapshot->counters.diagnostic_error, TRUE, FALSE);
        HTTP_TEXT(&writer, ",\"missed_deadline\":");
        prv_unsigned(&writer, snapshot->counters.missed_deadline, TRUE, FALSE);
        HTTP_TEXT(&writer, ",\"publish_drop\":");
        prv_unsigned(&writer, snapshot->counters.publish_drop, TRUE, FALSE);
        HTTP_TEXT(&writer, ",\"http_reject\":");
        prv_unsigned(&writer, response->counters.reject, TRUE, FALSE);
        HTTP_TEXT(&writer, ",\"json_overflow\":");
        prv_unsigned(&writer, response->counters.json_overflow, TRUE, FALSE);
        HTTP_TEXT(&writer, ",\"wifi_reconnect\":");
        prv_unsigned(&writer, response->network.reconnect_count, TRUE, FALSE);
        HTTP_TEXT(&writer, "},\"wifi\":{\"state\":");
        prv_state(&writer, response->network.state);
        HTTP_TEXT(&writer, ",\"ipv4\":\"");
        prv_text(&writer, response->network.ipv4, ipv4_length);
        HTTP_TEXT(&writer, "\"}}");
    }

    /* Discard every partial byte sequence when any append exceeded the caller capacity. */
    if ((ret == 0) && (writer.overflow == TRUE))
    {
        writer.bytes[HTTP_ZERO] = HTTP_ZERO;
        ret = BENCH_ERROR_RANGE;
    }

    /* Publish a complete body and its private terminator only after all fields succeeded. */
    if (ret == 0)
    {
        writer.bytes[writer.length] = HTTP_ZERO;
        *length = writer.length;
    }

    return ret;
}

/**
 * \brief           Take one snapshot and network copy for a future HTTP response.
 * \param[in,out]   http: HTTP task-owned response storage.
 * \param[in,out]   app: Acquisition application whose snapshot is copied once.
 * \param[in,out]   network: Service state whose view is copied once.
 * \param[in]       simulated: Selected source profile identity.
 * \param[out]      status: Fixed HTTP response status.
 * \return          `0` when a complete JSON body is available, an error code otherwise.
 */
int32_t bench_http_prepare_snapshot(bench_http_t* http, bench_app_t* app, bench_network_t* network, bool simulated,
                                    uint32_t* status)
{
    uint32_t expected = BENCH_PUBLICATION_FREE;
    uint32_t result_status = BENCH_HTTP_STATUS_UNAVAILABLE;
    int32_t ret = 0;
    bool claimed = FALSE;
    bool encoding = FALSE;

    /* Validate all owners before attempting one non-blocking formatter claim. */
    if ((http == NULL) || (app == NULL) || (network == NULL) || (status == NULL))
    {
        ret = BENCH_ERROR_ARGUMENT;
    }

    /* A refused admission must never modify or release another handler's storage. */
    if (ret == 0)
    {
        claimed = atomic_compare_exchange_strong_explicit(&http->admission, &expected, BENCH_PUBLICATION_BUSY,
                                                          memory_order_acquire, memory_order_relaxed);
        if (claimed == FALSE)
        {
            ret = BENCH_ERROR_BUSY;
        }
    }

    /* Copy acquisition once; a failed copy produces the fixed unavailable response. */
    if (ret == 0)
    {
        http->json_length = HTTP_ZERO;
        http->json_bytes[HTTP_ZERO] = HTTP_ZERO;
        ret = bench_snapshot_copy(app, &http->response_snapshot);
    }

    /* Join one network view after releasing acquisition storage. */
    if (ret == 0)
    {
        ret = bench_network_copy_view(network, &http->response_context.network);
    }

    /* Format immutable copies only after both non-blocking claims succeeded. */
    if (ret == 0)
    {
        http->response_context.counters = http->counters;
        http->response_context.simulated = simulated;
        encoding = TRUE;
        ret = bench_encode_snapshot(&http->response_snapshot, &http->response_context, http->json_bytes,
                                    BENCH_HTTP_JSON_BYTES, &http->json_length);
    }

    /* Translate encoding failure separately from unavailable snapshot/network copies. */
    if (claimed == TRUE)
    {
        if (ret == 0)
        {
            result_status = BENCH_HTTP_STATUS_OK;
        }
        else if (encoding == TRUE)
        {
            prv_saturate(&http->counters.json_overflow);
            result_status = BENCH_HTTP_STATUS_INTERNAL;
        }
        else
        {
            prv_saturate(&http->counters.reject);
        }
        http->status = result_status;
        atomic_store_explicit(&http->admission, BENCH_PUBLICATION_FREE, memory_order_release);
    }

    /* The caller receives a status even when another handler owns all HTTP storage. */
    if (status != NULL)
    {
        *status = result_status;
    }

    return ret;
}

