/**
 * \file            test_network_component.c
 * \brief           Component checks for bounded serialization, HTTP admission and station recovery.
 */

/******************************************************************************/
/*                                  INCLUDES                                  */
/******************************************************************************/

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "bench_http.h"

/******************************************************************************/
/*                              PRIVATE DEFINES                               */
/******************************************************************************/

/* ----------------------------- HARNESS DEFINES ---------------------------- */

#define TEST_ZERO UINT32_C(0)                                       /* Initial count, index or timestamp. */
#define TEST_ONE UINT32_C(1)                                        /* One byte or increment. */
#define TEST_FAIL INT32_C(1)                                        /* Process failure result. */
#define TEST_RAW_MAX UINT16_C(4095)                                 /* Largest AS5600 raw angle. */
#define TEST_NOW INT64_C(1000000)                                   /* Stable host clock in microseconds. */
#define TEST_HEADER_MAX UINT32_C(512)                               /* Accepted header limit. */
#define TEST_URI_MAX UINT32_C(64)                                   /* Accepted URI limit. */
#define TEST_METHOD_OTHER UINT32_C(2)                               /* Non-GET normalized method. */
#define TEST_GUARD UINT8_C(165)                                     /* Buffer guard byte. */
#define TEST_GUARD_BYTES UINT32_C(2)                                /* Leading and trailing guard slots. */
#define TEST_ALL_PHASES (BENCH_PHASE_INVALID + TEST_ONE)            /* Finite phase test count. */
#define CHECK(condition) prv_check((condition), (uint32_t)__LINE__) /* Always-active check. */
#define HAS(bytes, literal)                                                                                            \
    prv_contains((bytes), (literal), (uint32_t)sizeof(literal) - TEST_ONE) /* Exact token lookup. */

/******************************************************************************/
/*                             PRIVATE VARIABLES                              */
/******************************************************************************/

/** \brief Static owners and buffers mirror application storage policy. */
static bench_snapshot_t snapshot = {.rotation = {.phase = BENCH_PHASE_INVALID}};
/** \brief Immutable joined fields for direct encoder tests. */
static bench_response_context_t response = {.network = {.state = BENCH_NETWORK_DOWN}};
/** \brief Static destination with guard bytes outside the admitted capacity. */
static uint8_t bytes[BENCH_HTTP_JSON_BYTES + TEST_GUARD_BYTES] = {TEST_ZERO};
/** \brief Static network state owned by the test service. */
static bench_network_t network = {.state = BENCH_NETWORK_DOWN};
/** \brief Static HTTP owner. */
static bench_http_t http = {.status = BENCH_HTTP_STATUS_UNAVAILABLE};
/** \brief Static acquisition owner used only for copy admission tests. */
static bench_app_t app = {.state = BENCH_STATE_INITIAL};
/** \brief Read-only bounds required by the real snapshot age calculation. */
static const bench_config_t config = {.sample_max_interval_us = UINT32_MAX, .diagnostic_max_age_us = UINT32_MAX};
/** \brief Number of observed assertions. */
static uint32_t checks = TEST_ZERO;
/** \brief Number of failed assertions. */
static uint32_t failures = TEST_ZERO;

/******************************************************************************/
/*                        PRIVATE FUNCTION DEFINITIONS                        */
/******************************************************************************/

/**
 * \brief           Record one component assertion without disabling release checks.
 * \param[in]       condition: Expected invariant.
 * \param[in]       line: Assertion source line.
 */
static void prv_check(bool condition, uint32_t line)
{
    /* Record failures while allowing subsequent independent boundaries to execute. */
    ++checks;
    if (condition == FALSE)
    {
        ++failures;
        (void)printf("component failure at %" PRIu32 "\n", line);
    }
}

/**
 * \brief           Search a terminated test body for a fixed token without unbounded input.
 * \param[in]       data: Terminated bounded body.
 * \param[in]       token: Constant expected token.
 * \param[in]       length: Constant token length.
 * \return          `TRUE` when the token occurs.
 */
static bool prv_contains(const void* data, const void* token, uint32_t length)
{
    const uint8_t* body = (const uint8_t*)data;
    uint32_t index = TEST_ZERO;
    uint32_t body_length = (uint32_t)strlen((const char*)data);
    bool found = FALSE;

    /* The encoder test body is always bounded by its static JSON capacity. */
    for (index = TEST_ZERO; (index + length) <= body_length; ++index)
    {
        if (memcmp(&body[index], token, length) == TEST_ZERO)
        {
            found = TRUE;
        }
    }

    return found;
}

/**
 * \brief           Supply the independent pure clock used by snapshot copies.
 * \param[in]       context: Unused immutable clock context.
 * \return          Stable monotonic time.
 */
static int64_t prv_clock(const void* context)
{
    /* No acquisition or network state is accessed by the bound clock. */
    (void)context;

    return TEST_NOW;
}

/**
 * \brief           Exercise every finite schema branch, exact capacity and signed extreme.
 */
static void prv_test_encoding(void)
{
    uint32_t length = TEST_ZERO;
    uint32_t full_length = TEST_ZERO;
    uint32_t capacity = TEST_ZERO;
    uint32_t phase = TEST_ZERO;
    uint32_t state = TEST_ZERO;
    int32_t ret = 0;

    /* The virgin snapshot encodes missing measurements as null and keeps zero timestamps. */
    ret = bench_encode_snapshot(&snapshot, &response, &bytes[TEST_ONE], BENCH_HTTP_JSON_BYTES, &length);
    CHECK(ret == 0);
    CHECK(HAS(&bytes[TEST_ONE], "\"source\":\"REAL\""));
    CHECK(HAS(&bytes[TEST_ONE], "\"sample_us\":\"0\""));
    CHECK(HAS(&bytes[TEST_ONE], "\"speed_center_us\":null"));
    CHECK(HAS(&bytes[TEST_ONE], "\"sample_dt_us\":null"));
    CHECK(HAS(&bytes[TEST_ONE], "\"raw\":{\"angle\":null,\"status\":null,\"agc\":null,\"magnitude\":null}"));
    CHECK(HAS(&bytes[TEST_ONE], "\"angle_mdeg\":null,\"speed_mdeg_s\":null,\"acceleration_mdeg_s2\":null"));
    CHECK(HAS(&bytes[TEST_ONE], "\"magnet_ok\":null"));
    CHECK(HAS(&bytes[TEST_ONE], "\"wifi\":{\"state\":\"DOWN\",\"ipv4\":\"\"}"));

    /* Cover all integer maxima and signed minima, including every phase counter. */
    snapshot = (bench_snapshot_t){
        .sample = {.sample_us = UINT64_MAX, .raw_angle = TEST_RAW_MAX, .valid = TRUE},
        .raw_attempt = {.duration_us = UINT32_MAX, .duration_present = TRUE},
        .diagnostic = {.status = UINT8_MAX,
                       .automatic_gain = UINT8_MAX,
                       .magnitude = UINT16_MAX,
                       .status_present = TRUE,
                       .quality_present = TRUE,
                       .magnet_ok = TRUE},
        .rotation = {.speed_center_us = UINT64_MAX,
                     .acceleration_center_us = UINT64_MAX,
                     .angle_mdeg = UINT32_MAX,
                     .phase = BENCH_PHASE_ACCELERATING,
                     .speed_mdeg_per_second = INT32_MIN,
                     .acceleration_mdeg_per_second_squared = INT32_MIN,
                     .angle_valid = TRUE,
                     .speed_valid = TRUE,
                     .acceleration_valid = TRUE},
        .phase_counts = {.last_phase_us = UINT64_MAX,
                         .stopped = UINT32_MAX,
                         .steady = UINT32_MAX,
                         .accelerating = UINT32_MAX,
                         .decelerating = UINT32_MAX,
                         .reversing = UINT32_MAX,
                         .invalid = UINT32_MAX},
        .counters = {.bus_error = UINT32_MAX,
                     .diagnostic_error = UINT32_MAX,
                     .missed_deadline = UINT32_MAX,
                     .publish_drop = UINT32_MAX},
        .boot_id = UINT64_MAX,
        .published_us = UINT64_MAX,
        .sequence = UINT32_MAX,
        .sample_interval_us = UINT32_MAX,
        .sample_age_us = UINT32_MAX,
        .diagnostic_age_us = UINT32_MAX,
        .sample_age_present = TRUE,
        .diagnostic_age_present = TRUE,
    };
    response = (bench_response_context_t){
        .network = {.state = BENCH_NETWORK_READY,
                    .reconnect_count = UINT32_MAX,
                    .ipv4 = "255.255.255.255",
                    .ipv4_present = TRUE},
        .counters = {.reject = UINT32_MAX, .json_overflow = UINT32_MAX},
        .simulated = TRUE,
    };
    ret = bench_encode_snapshot(&snapshot, &response, &bytes[TEST_ONE], BENCH_HTTP_JSON_BYTES, &length);
    CHECK(ret == 0);
    CHECK(length < BENCH_HTTP_JSON_BYTES);
    CHECK(length == (uint32_t)strlen((const char*)&bytes[TEST_ONE]));
    CHECK(HAS(&bytes[TEST_ONE], "\"speed_mdeg_s\":-2147483648"));
    CHECK(HAS(&bytes[TEST_ONE], "\"acceleration_mdeg_s2\":-2147483648"));
    CHECK(HAS(&bytes[TEST_ONE], "\"boot_id\":\"18446744073709551615\""));
    CHECK(HAS(&bytes[TEST_ONE], "\"source\":\"SIMULATED\""));
    CHECK(HAS(&bytes[TEST_ONE], "\"raw\":{\"angle\":4095,\"status\":255,\"agc\":255,\"magnitude\":65535}"));
    CHECK(HAS(&bytes[TEST_ONE], "\"last_phase_us\":\"18446744073709551615\""));
    (void)printf("worst numeric fixture bytes=%" PRIu32 "\nJSON:%s\n", length, (const char*)&bytes[TEST_ONE]);
    full_length = length;

    /* Every smaller capacity must clear the body and leave guard bytes untouched. */
    for (capacity = TEST_ZERO; capacity <= full_length; ++capacity)
    {
        (void)memset(bytes, TEST_GUARD, sizeof(bytes));
        length = UINT32_MAX;
        ret = bench_encode_snapshot(&snapshot, &response, &bytes[TEST_ONE], capacity, &length);
        CHECK(ret != TEST_ZERO);
        CHECK(length == TEST_ZERO);
        CHECK(bytes[TEST_ZERO] == TEST_GUARD);
        CHECK(bytes[capacity + TEST_ONE] == TEST_GUARD);
        if (capacity > TEST_ZERO)
        {
            CHECK(bytes[TEST_ONE] == TEST_ZERO);
        }
    }
    ret = bench_encode_snapshot(&snapshot, &response, &bytes[TEST_ONE], full_length + TEST_ONE, &length);
    CHECK(ret == 0);
    CHECK(length == full_length);
    CHECK(bytes[length + TEST_ONE] == TEST_ZERO);

    /* Every finite phase and station enum is emitted as a string and stays within the proof. */
    response.network.ipv4_present = FALSE;
    for (phase = TEST_ZERO; phase < TEST_ALL_PHASES; ++phase)
    {
        snapshot.rotation.phase = phase;
        for (state = BENCH_NETWORK_DOWN; state <= BENCH_NETWORK_READY; ++state)
        {
            response.network.state = state;
            ret = bench_encode_snapshot(&snapshot, &response, &bytes[TEST_ONE], BENCH_HTTP_JSON_BYTES, &length);
            CHECK(ret == 0);
            CHECK(length < BENCH_HTTP_JSON_BYTES);
        }
    }

    /* Reject corrupt enums, inconsistent derivative validity and unsafe address strings. */
    snapshot.rotation.phase = TEST_ALL_PHASES;
    CHECK(bench_encode_snapshot(&snapshot, &response, &bytes[TEST_ONE], BENCH_HTTP_JSON_BYTES, &length) ==
          BENCH_ERROR_RANGE);
    snapshot.rotation.phase = BENCH_PHASE_INVALID;
    snapshot.rotation.angle_valid = FALSE;
    CHECK(bench_encode_snapshot(&snapshot, &response, &bytes[TEST_ONE], BENCH_HTTP_JSON_BYTES, &length) ==
          BENCH_ERROR_RANGE);
    snapshot.rotation.angle_valid = TRUE;
    response.network.ipv4_present = TRUE;
    response.network.ipv4[TEST_ZERO] = UINT8_MAX;
    CHECK(bench_encode_snapshot(&snapshot, &response, &bytes[TEST_ONE], BENCH_HTTP_JSON_BYTES, &length) ==
          BENCH_ERROR_RANGE);
    CHECK(bytes[TEST_ONE] == TEST_ZERO);
    CHECK(length == TEST_ZERO);

    /* Null inputs must be rejected before their dependent fields are read. */
    CHECK(bench_encode_snapshot(NULL, &response, &bytes[TEST_ONE], BENCH_HTTP_JSON_BYTES, &length) ==
          BENCH_ERROR_ARGUMENT);
    CHECK(bench_encode_snapshot(&snapshot, NULL, &bytes[TEST_ONE], BENCH_HTTP_JSON_BYTES, &length) ==
          BENCH_ERROR_ARGUMENT);
    CHECK(bench_encode_snapshot(&snapshot, &response, NULL, BENCH_HTTP_JSON_BYTES, &length) == BENCH_ERROR_ARGUMENT);
    CHECK(bench_encode_snapshot(&snapshot, &response, &bytes[TEST_ONE], BENCH_HTTP_JSON_BYTES, NULL) ==
          BENCH_ERROR_ARGUMENT);
}

/**
 * \brief           Exercise exact route, parser-adapter and bounded request policies.
 */
static void prv_test_requests(void)
{
    bench_http_request_t request = {.method = TEST_ONE, .uri_length = TEST_ONE, .uri = "/", .complete = TRUE};
    uint32_t route = TEST_ZERO;
    uint32_t status = TEST_ZERO;

    /* Accept only exact GET routes, with inclusive header and URI boundaries. */
    CHECK(bench_http_validate_request(&request, &route, &status) == TEST_ZERO);
    CHECK(route == BENCH_HTTP_ROUTE_ASSET);
    request.uri_length = (uint32_t)sizeof("/api/snapshot") - TEST_ONE;
    (void)memcpy(request.uri, "/api/snapshot", sizeof("/api/snapshot"));
    request.header_bytes = TEST_HEADER_MAX;
    CHECK(bench_http_validate_request(&request, &route, &status) == TEST_ZERO);
    CHECK(route == BENCH_HTTP_ROUTE_SNAPSHOT);
    request.header_bytes = TEST_HEADER_MAX + TEST_ONE;
    CHECK(bench_http_validate_request(&request, &route, &status) != TEST_ZERO);
    CHECK(status == BENCH_HTTP_STATUS_HEADERS_TOO_LONG);
    request.header_bytes = TEST_ZERO;
    request.uri_length = TEST_URI_MAX;
    (void)memset(request.uri, TEST_GUARD, TEST_URI_MAX);
    request.uri[TEST_URI_MAX] = TEST_ZERO;
    CHECK(bench_http_validate_request(&request, &route, &status) != TEST_ZERO);
    CHECK(status == BENCH_HTTP_STATUS_NOT_FOUND);
    request.uri_length = BENCH_HTTP_URI_BYTES;
    CHECK(bench_http_validate_request(&request, &route, &status) != TEST_ZERO);
    CHECK(status == BENCH_HTTP_STATUS_URI_TOO_LONG);

    /* Reject bodies, transfer coding, unsupported methods and unterminated URIs. */
    request = (bench_http_request_t){.method = TEST_METHOD_OTHER, .uri_length = TEST_ONE, .uri = "/", .complete = TRUE};
    CHECK(bench_http_validate_request(&request, &route, &status) != TEST_ZERO);
    CHECK(status == BENCH_HTTP_STATUS_METHOD);
    request.method = TEST_ONE;
    request.content_length_present = TRUE;
    request.content_length = TEST_ONE;
    CHECK(bench_http_validate_request(&request, &route, &status) != TEST_ZERO);
    CHECK(status == BENCH_HTTP_STATUS_BAD_REQUEST);
    request.content_length = TEST_ZERO;
    CHECK(bench_http_validate_request(&request, &route, &status) == TEST_ZERO);
    request.transfer_encoding_present = TRUE;
    CHECK(bench_http_validate_request(&request, &route, &status) != TEST_ZERO);
    CHECK(status == BENCH_HTTP_STATUS_BAD_REQUEST);
    request.transfer_encoding_present = FALSE;
    request.uri[TEST_ONE] = TEST_GUARD;
    CHECK(bench_http_validate_request(&request, &route, &status) != TEST_ZERO);
    CHECK(status == BENCH_HTTP_STATUS_BAD_REQUEST);
    request.complete = FALSE;
    CHECK(bench_http_validate_request(&request, &route, &status) == BENCH_ERROR_RANGE);
    CHECK(status == BENCH_HTTP_STATUS_BAD_REQUEST);
    CHECK(bench_http_validate_request(NULL, &route, &status) == BENCH_ERROR_ARGUMENT);
}

/**
 * \brief           Exercise mailbox ownership, overflow, deadlines and late notifications.
 */
static void prv_test_network(void)
{
    bench_network_event_t event = {.type = BENCH_NETWORK_EVENT_START};
    bench_network_view_t view = {.state = BENCH_NETWORK_DOWN};
    uint32_t index = TEST_ZERO;
    uint32_t consumer = TEST_ZERO;
    uint32_t count = TEST_ZERO;

    /* All four static slots are usable; the fifth event is refused deterministically. */
    CHECK(bench_network_init(&network, TEST_NOW) == TEST_ZERO);
    for (index = TEST_ZERO; index < BENCH_NETWORK_MAILBOX_CAPACITY; ++index)
    {
        CHECK(bench_network_post_event(&network.mailbox, &event) == TEST_ZERO);
    }
    CHECK(bench_network_post_event(&network.mailbox, &event) == BENCH_ERROR_BUSY);
    CHECK(bench_network_step(&network, TEST_NOW) == TEST_ZERO);
    CHECK(network.state == BENCH_NETWORK_DOWN);
    CHECK(network.connect_requested == FALSE);
    CHECK(bench_network_step(&network, TEST_NOW + BENCH_NETWORK_RETRY_US) == TEST_ZERO);
    CHECK(network.state == BENCH_NETWORK_CONNECTING);
    CHECK(network.connect_requested == TRUE);

    /* A busy public reader leaves the mailbox event unconsumed for the next service call. */
    event.type = BENCH_NETWORK_EVENT_CONNECTED;
    CHECK(bench_network_post_event(&network.mailbox, &event) == TEST_ZERO);
    consumer = atomic_load(&network.mailbox.consumer);
    atomic_store(&network.view_lock, BENCH_PUBLICATION_BUSY);
    CHECK(bench_network_step(&network, TEST_NOW + BENCH_NETWORK_RETRY_US) == BENCH_ERROR_BUSY);
    CHECK(atomic_load(&network.mailbox.consumer) == consumer);
    CHECK(bench_network_on_event(&network, &event, TEST_NOW) == BENCH_ERROR_BUSY);
    CHECK(bench_network_copy_view(&network, &view) == BENCH_ERROR_BUSY);
    CHECK(atomic_load(&network.view_lock) == BENCH_PUBLICATION_BUSY);
    atomic_store(&network.view_lock, BENCH_PUBLICATION_FREE);
    CHECK(bench_network_step(&network, TEST_NOW + BENCH_NETWORK_RETRY_US) == TEST_ZERO);
    CHECK(network.state == BENCH_NETWORK_WAIT_IP);

    /* An admitted IPv4 makes READY; a late START cannot reset its association. */
    event = (bench_network_event_t){.type = BENCH_NETWORK_EVENT_GOT_IPV4, .ipv4 = "192.168.1.20"};
    CHECK(bench_network_on_event(&network, &event, TEST_NOW + BENCH_NETWORK_RETRY_US) == TEST_ZERO);
    CHECK(network.state == BENCH_NETWORK_READY);
    event.type = BENCH_NETWORK_EVENT_START;
    CHECK(bench_network_on_event(&network, &event, TEST_NOW + BENCH_NETWORK_RETRY_US) == TEST_ZERO);
    CHECK(network.state == BENCH_NETWORK_READY);

    /* Retry overflow cannot partially change state, address or saturating counters. */
    count = network.published.reconnect_count;
    event.type = BENCH_NETWORK_EVENT_DISCONNECTED;
    CHECK(bench_network_on_event(&network, &event, UINT64_MAX) == BENCH_ERROR_OVERFLOW);
    CHECK(network.state == BENCH_NETWORK_READY);
    CHECK(network.published.reconnect_count == count);
    network.published.reconnect_count = UINT32_MAX;
    CHECK(bench_network_on_event(&network, &event, TEST_NOW) == TEST_ZERO);
    CHECK(network.published.reconnect_count == UINT32_MAX);
    CHECK(network.published.ipv4_present == FALSE);
    event.type = BENCH_NETWORK_EVENT_GOT_IPV4;
    CHECK(bench_network_on_event(&network, &event, TEST_NOW) == TEST_ZERO);
    CHECK(network.state == BENCH_NETWORK_DOWN);
    CHECK(network.published.ipv4_present == FALSE);

    /* A fresh service attempt also rejects deadline overflow before its first mutation. */
    CHECK(bench_network_init(&network, UINT64_MAX) == TEST_ZERO);
    CHECK(bench_network_step(&network, UINT64_MAX) == BENCH_ERROR_OVERFLOW);
    CHECK(network.state == BENCH_NETWORK_DOWN);
    CHECK(network.connect_requested == FALSE);

    /* Monotonic ring counters preserve all four slots across uint32 wrap. */
    CHECK(bench_network_init(&network, TEST_NOW) == TEST_ZERO);
    atomic_store(&network.mailbox.producer, UINT32_MAX);
    atomic_store(&network.mailbox.consumer, UINT32_MAX);
    event.type = BENCH_NETWORK_EVENT_START;
    for (index = TEST_ZERO; index < BENCH_NETWORK_MAILBOX_CAPACITY; ++index)
    {
        CHECK(bench_network_post_event(&network.mailbox, &event) == TEST_ZERO);
    }
    CHECK(bench_network_step(&network, TEST_NOW) == TEST_ZERO);
    CHECK(atomic_load(&network.mailbox.consumer) == atomic_load(&network.mailbox.producer));
}

/**
 * \brief           Exercise failed admission, failed copies and exact owned cleanup.
 */
static void prv_test_preparation(void)
{
    uint32_t status = TEST_ZERO;

    /* A rejected second handler must neither overwrite nor unlock the first handler's storage. */
    CHECK(bench_http_init(&http) == TEST_ZERO);
    CHECK(bench_network_init(&network, TEST_NOW) == TEST_ZERO);
    atomic_store(&http.admission, BENCH_PUBLICATION_BUSY);
    http.json_length = TEST_ONE;
    http.status = BENCH_HTTP_STATUS_OK;
    CHECK(bench_http_prepare_snapshot(&http, &app, &network, TRUE, &status) == BENCH_ERROR_BUSY);
    CHECK(status == BENCH_HTTP_STATUS_UNAVAILABLE);
    CHECK(atomic_load(&http.admission) == BENCH_PUBLICATION_BUSY);
    CHECK(http.json_length == TEST_ONE);
    CHECK(http.status == BENCH_HTTP_STATUS_OK);
    atomic_store(&http.admission, BENCH_PUBLICATION_FREE);

    /* Unavailable acquisition state maps to 503 and releases only this handler's admission. */
    CHECK(bench_http_prepare_snapshot(&http, &app, &network, TRUE, &status) == BENCH_ERROR_STATE);
    CHECK(status == BENCH_HTTP_STATUS_UNAVAILABLE);
    CHECK(http.json_length == TEST_ZERO);
    CHECK(http.counters.reject == TEST_ONE);
    CHECK(atomic_load(&http.admission) == BENCH_PUBLICATION_FREE);
    app.clock = prv_clock;
    app.config = &config;
    atomic_init(&app.copy_admission, TEST_ONE);
    atomic_init(&app.publication_lock_state, BENCH_PUBLICATION_FREE);
    CHECK(bench_snapshot_init(&app.published, TEST_ONE) == TEST_ZERO);

    /* A busy acquisition view or network view returns the same short unavailable status. */
    atomic_store(&app.publication_lock_state, BENCH_PUBLICATION_BUSY);
    CHECK(bench_http_prepare_snapshot(&http, &app, &network, TRUE, &status) == BENCH_ERROR_BUSY);
    CHECK(status == BENCH_HTTP_STATUS_UNAVAILABLE);
    atomic_store(&app.publication_lock_state, BENCH_PUBLICATION_FREE);
    atomic_store(&network.view_lock, BENCH_PUBLICATION_BUSY);
    CHECK(bench_http_prepare_snapshot(&http, &app, &network, TRUE, &status) == BENCH_ERROR_BUSY);
    CHECK(status == BENCH_HTTP_STATUS_UNAVAILABLE);
    atomic_store(&network.view_lock, BENCH_PUBLICATION_FREE);

    /* A complete response keeps the publication sequence and source identity. */
    CHECK(bench_http_prepare_snapshot(&http, &app, &network, TRUE, &status) == TEST_ZERO);
    CHECK(status == BENCH_HTTP_STATUS_OK);
    CHECK(http.json_length > TEST_ZERO);
    CHECK(HAS(http.json_bytes, "\"source\":\"SIMULATED\""));
    CHECK(HAS(http.json_bytes, "\"sequence\":0"));
    CHECK(atomic_load(&http.admission) == BENCH_PUBLICATION_FREE);
    http.counters.json_overflow = UINT32_MAX;
    network.published.state = BENCH_NETWORK_READY + TEST_ONE;
    CHECK(bench_http_prepare_snapshot(&http, &app, &network, TRUE, &status) == BENCH_ERROR_RANGE);
    CHECK(status == BENCH_HTTP_STATUS_INTERNAL);
    CHECK(http.json_length == TEST_ZERO);
    CHECK(http.counters.json_overflow == UINT32_MAX);
    CHECK(atomic_load(&http.admission) == BENCH_PUBLICATION_FREE);
    CHECK(bench_http_prepare_snapshot(NULL, &app, &network, TRUE, &status) == BENCH_ERROR_ARGUMENT);
}

/******************************************************************************/
/*                        PUBLIC FUNCTION DEFINITIONS                         */
/******************************************************************************/

/**
 * \brief           Execute component boundaries without hardware, SDK or allocation.
 * \return          `0` when every assertion passes, otherwise a nonzero process code.
 */
int32_t main(void)
{
    int32_t ret = 0;

    /* Exercise each independent responsibility using only its public interface. */
    prv_test_encoding();
    prv_test_requests();
    prv_test_network();
    prv_test_preparation();

    /* Report the complete evidence count and preserve a failing process result. */
    (void)printf("network component: %" PRIu32 " checks, %" PRIu32 " failed\n", checks, failures);
    if (failures > TEST_ZERO)
    {
        ret = TEST_FAIL;
    }

    return ret;
}

