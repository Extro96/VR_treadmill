/**
 * \file            test_network_independent.c
 * \brief           Independent state and mailbox fault scenarios for the network contract.
 */

/******************************************************************************/
/*                                  INCLUDES                                  */
/******************************************************************************/

#include <stdio.h>
#include <string.h>

#include "bench_network.h"
#include "bench_network_deadline.h"

/******************************************************************************/
/*                              PRIVATE DEFINES                               */
/******************************************************************************/

/* ----------------------------- HARNESS DEFINES ---------------------------- */

#define TEST_ZERO UINT32_C(0)                    /* Initial scalar value. */
#define TEST_ONE UINT32_C(1)                     /* One expected operation. */
#define TEST_EVENT_COUNT UINT32_C(4)             /* Four events fit in the static mailbox. */
#define TEST_FAILURE ((int32_t)1)                /* Process failure result. */
#define TEST_TIME_US UINT64_C(1000000)           /* Stable monotonic test epoch. */
#define TEST_IP_FIRST UINT8_C(192)               /* First IPv4 octet of the test address. */
#define TEST_IP_SECOND UINT8_C(168)              /* Second IPv4 octet of the test address. */
#define TEST_IP_THIRD UINT8_C(1)                 /* Third IPv4 octet of the test address. */
#define TEST_IP_FOURTH UINT8_C(20)               /* Fourth IPv4 octet of the test address. */
#define TEST_DEADLINE_US INT64_C(1250000)        /* Known absolute socket deadline. */
#define TEST_DEADLINE_REMAINING UINT32_C(250000) /* Full initial HTTP session budget. */
#define CHECK(condition) (prv_check((condition), #condition, (uint32_t)__LINE__)) /* Always-active assertion. */

/******************************************************************************/
/*                            PRIVATE VARIABLES                               */
/******************************************************************************/

/** \brief Number of independent checks performed. */
static uint32_t checks = TEST_ZERO;
/** \brief Number of independent check failures. */
static uint32_t failures = TEST_ZERO;

/******************************************************************************/
/*                       PRIVATE FUNCTION DEFINITIONS                         */
/******************************************************************************/

/**
 * \brief           Record one independently derived assertion.
 * \param[in]       condition: Result under test.
 * \param[in]       expression: Source expression text.
 * \param[in]       line: Source line of the assertion.
 * \return          `TRUE` when the assertion holds, otherwise `FALSE`.
 */
static bool prv_check(bool condition, const char* expression, uint32_t line)
{
    bool result = FALSE;

    /* Count every scenario before exposing a diagnostic. */
    ++checks;
    if (condition == TRUE)
    {
        result = TRUE;
    }
    else
    {
        ++failures;
        (void)fprintf(stderr, "network independent failure at %u: %s\n", line, expression);
    }

    return result;
}

/**
 * \brief           Create a bounded normalized IPv4 notification.
 * \return          Fully initialized test event.
 */
static bench_network_event_t prv_ipv4_event(void)
{
    bench_network_event_t event = {0};

    /* Populate the public address without relying on a platform callback. */
    event.type = BENCH_NETWORK_EVENT_GOT_IPV4;
    event.ipv4[TEST_ZERO] = TEST_IP_FIRST;
    event.ipv4[TEST_ONE] = TEST_IP_SECOND;
    event.ipv4[UINT32_C(2)] = TEST_IP_THIRD;
    event.ipv4[UINT32_C(3)] = TEST_IP_FOURTH;

    return event;
}

/******************************************************************************/
/*                       PUBLIC FUNCTION DEFINITIONS                          */
/******************************************************************************/

/**
 * \brief           Run independent network state and fault-injection tests.
 * \return          `0` when every check passes, otherwise `1`.
 */
int32_t main(void)
{
    bench_network_t network = {0};
    bench_network_view_t view = {0};
    bench_network_event_t event = {0};
    uint32_t index = TEST_ZERO;
    uint32_t remaining_us = TEST_ZERO;
    int64_t deadline_us = TEST_DEADLINE_US;
    int32_t ret = 0;

    /* Reject missing static state without dereferencing it. */
    ret = bench_network_init(NULL, TEST_TIME_US);
    (void)CHECK(ret == BENCH_ERROR_ARGUMENT);

    /* Initialize one deterministic service state. */
    ret = bench_network_init(&network, TEST_TIME_US);
    (void)CHECK(ret == 0);
    (void)CHECK(network.state == BENCH_NETWORK_DOWN);
    (void)CHECK(network.published.ipv4_present == FALSE);

    /* Apply the normal START, CONNECTED and IPv4 transition sequence. */
    event.type = BENCH_NETWORK_EVENT_START;
    ret = bench_network_on_event(&network, &event, TEST_TIME_US);
    (void)CHECK(ret == 0);
    (void)CHECK(network.state == BENCH_NETWORK_CONNECTING);
    event.type = BENCH_NETWORK_EVENT_CONNECTED;
    ret = bench_network_on_event(&network, &event, TEST_TIME_US);
    (void)CHECK(ret == 0);
    (void)CHECK(network.state == BENCH_NETWORK_WAIT_IP);
    event = prv_ipv4_event();
    ret = bench_network_on_event(&network, &event, TEST_TIME_US);
    (void)CHECK(ret == 0);
    (void)CHECK(network.state == BENCH_NETWORK_READY);
    ret = bench_network_copy_view(&network, &view);
    (void)CHECK(ret == 0);
    (void)CHECK(view.ipv4_present == TRUE);
    (void)CHECK(view.ipv4[TEST_ZERO] == TEST_IP_FIRST);

    /* Refuse arithmetic deadlines which cannot be represented. */
    event.type = BENCH_NETWORK_EVENT_DISCONNECTED;
    ret = bench_network_on_event(&network, &event, UINT64_MAX);
    (void)CHECK(ret == BENCH_ERROR_OVERFLOW);
    (void)CHECK(network.state == BENCH_NETWORK_READY);

    /* Overflow the callback ring with an untrusted stale IPv4 notification. */
    ret = bench_network_init(&network, TEST_TIME_US);
    (void)CHECK(ret == 0);
    event.type = BENCH_NETWORK_EVENT_START;
    for (index = TEST_ZERO; index < TEST_EVENT_COUNT; ++index)
    {
        ret = bench_network_post_event(&network.mailbox, &event);
        (void)CHECK(ret == 0);
    }
    event = prv_ipv4_event();
    ret = bench_network_post_event(&network.mailbox, &event);
    (void)CHECK(ret == BENCH_ERROR_BUSY);
    ret = bench_network_step(&network, TEST_TIME_US);
    (void)CHECK(ret == 0);
    (void)CHECK(network.state == BENCH_NETWORK_DOWN);
    (void)CHECK(network.published.ipv4_present == FALSE);
    (void)CHECK(network.connect_requested == FALSE);

    /* Keep one fixed socket budget across partial reads and reject invalid signed clocks. */
    ret = bench_network_deadline_start((int64_t)TEST_TIME_US, &deadline_us);
    (void)CHECK(ret == 0);
    (void)CHECK(deadline_us == ((int64_t)TEST_TIME_US + (int64_t)TEST_DEADLINE_REMAINING));
    ret = bench_network_deadline_remaining(deadline_us, (int64_t)TEST_TIME_US, &remaining_us);
    (void)CHECK(ret == 0);
    (void)CHECK(remaining_us == TEST_DEADLINE_REMAINING);
    ret = bench_network_deadline_remaining(deadline_us, deadline_us, &remaining_us);
    (void)CHECK(ret == BENCH_ERROR_TIMING);
    ret = bench_network_deadline_remaining(INT64_C(-1), INT64_MIN, &remaining_us);
    (void)CHECK(ret == BENCH_ERROR_ARGUMENT);

    /* The expected fault was observed; preserve a successful harness exit. */
    ret = 0;

    /* Report an independent pass/fail result after all fault paths. */
    (void)printf("network independent: %u checks, %u failed\n", checks, failures);
    if (failures > TEST_ZERO)
    {
        ret = TEST_FAILURE;
    }

    return ret;
}
