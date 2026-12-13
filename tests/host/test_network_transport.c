/**
 * \file            test_network_transport.c
 * \brief           Component checks for deadline reuse across injected partial socket operations.
 */

/******************************************************************************/
/*                                  INCLUDES                                  */
/******************************************************************************/

#include <inttypes.h>
#include <stdio.h>

#include "bench_network_deadline.h"
#include "bench_types.h"

/******************************************************************************/
/*                              PRIVATE DEFINES                               */
/******************************************************************************/

/* ----------------------------- HARNESS DEFINES ---------------------------- */

#define TEST_ZERO UINT32_C(0)            /* Empty counter or offset. */
#define TEST_ONE UINT32_C(1)             /* Single count increment or failure exit. */
#define TEST_START_US INT64_C(1000000)   /* Injected socket acceptance clock. */
#define TEST_PARTIAL_COUNT UINT32_C(5)   /* Fixed partial-I/O trace length. */
#define TEST_PARTIAL_US INT64_C(50000)   /* Time consumed by each injected partial operation. */
#define TEST_LAST_BUDGET UINT32_C(50000) /* Final positive budget in the trace. */
#define TEST_ONE_US INT64_C(1)           /* Smallest representable monotonic clock step. */
#define TEST_FAILURE INT32_C(1)          /* Process failure exit result. */

/******************************************************************************/
/*                             PRIVATE VARIABLES                              */
/******************************************************************************/

/** \brief Always-active component assertion count. */
static uint32_t checks = TEST_ZERO;
/** \brief Failed component assertion count. */
static uint32_t failures = TEST_ZERO;

/******************************************************************************/
/*                       PRIVATE FUNCTION DEFINITIONS                         */
/******************************************************************************/

/**
 * \brief           Record one condition independently of release assertion settings.
 * \param[in]       condition: Expected component behavior.
 */
static void prv_check(bool condition)
{
    /* Preserve every failure while allowing all bounded scenarios to run. */
    ++checks;
    if (condition == FALSE)
    {
        ++failures;
    }
}

/** \brief Inject alternating receive/send progress without resetting the acceptance clock. */
static void prv_partial_trace(void)
{
    int64_t deadline_us = TEST_ZERO;
    int64_t now_us = TEST_START_US;
    uint32_t remaining_us = TEST_ZERO;
    uint32_t operation = TEST_ZERO;

    /* Every partial receive or send shares the same deadline established at open. */
    prv_check(bench_network_deadline_start(now_us, &deadline_us) == (int32_t)TEST_ZERO);
    for (operation = TEST_ZERO; operation < TEST_PARTIAL_COUNT; ++operation)
    {
        prv_check(bench_network_deadline_remaining(deadline_us, now_us, &remaining_us) == (int32_t)TEST_ZERO);
        prv_check(remaining_us == (BENCH_NETWORK_SESSION_US - (uint32_t)(operation * TEST_PARTIAL_US)));
        now_us += TEST_PARTIAL_US;
    }

    /* Progress at exactly 250 ms cannot extend the connection by another fragment. */
    prv_check(remaining_us == TEST_LAST_BUDGET);
    prv_check(bench_network_deadline_remaining(deadline_us, now_us, &remaining_us) == BENCH_ERROR_TIMING);
    prv_check(remaining_us == TEST_ZERO);
    prv_check(bench_network_deadline_remaining(deadline_us, now_us + TEST_ONE_US, &remaining_us) == BENCH_ERROR_TIMING);
}

/** \brief Exercise signed clock boundaries before any deadline difference is formed. */
static void prv_clock_boundaries(void)
{
    int64_t deadline_us = TEST_ZERO;
    uint32_t remaining_us = TEST_ZERO;

    /* Reject invalid storage, negative clocks and an overflowing absolute expiry. */
    prv_check(bench_network_deadline_start(TEST_START_US, NULL) == BENCH_ERROR_ARGUMENT);
    prv_check(bench_network_deadline_start(INT64_MIN, &deadline_us) == BENCH_ERROR_ARGUMENT);
    prv_check(bench_network_deadline_start(INT64_MAX, &deadline_us) == BENCH_ERROR_OVERFLOW);
    prv_check(bench_network_deadline_remaining(INT64_MIN, INT64_MIN, &remaining_us) == BENCH_ERROR_ARGUMENT);
    prv_check(bench_network_deadline_remaining(INT64_MAX, INT64_MIN, &remaining_us) == BENCH_ERROR_ARGUMENT);
    prv_check(bench_network_deadline_remaining(INT64_MIN, INT64_MAX, &remaining_us) == BENCH_ERROR_ARGUMENT);
    prv_check(bench_network_deadline_remaining(INT64_MAX, TEST_ZERO, &remaining_us) == BENCH_ERROR_TIMING);
    prv_check(bench_network_deadline_remaining(INT64_MAX, INT64_MAX - TEST_ONE_US, &remaining_us) ==
              (int32_t)TEST_ZERO);
    prv_check(remaining_us == TEST_ONE);

    /* A monotonic reset before acceptance fails closed rather than granting an extended lifetime. */
    prv_check(bench_network_deadline_start(TEST_START_US, &deadline_us) == (int32_t)TEST_ZERO);
    prv_check(bench_network_deadline_remaining(deadline_us, TEST_START_US - TEST_ONE_US, &remaining_us) ==
              BENCH_ERROR_TIMING);
    prv_check(bench_network_deadline_remaining(deadline_us, TEST_START_US, NULL) == BENCH_ERROR_ARGUMENT);
}

/******************************************************************************/
/*                       PUBLIC FUNCTION DEFINITIONS                          */
/******************************************************************************/

/**
 * \brief           Run component deadline scenarios using the native C process entry ABI.
 * \return          `0` on success, otherwise a nonzero process failure.
 */
int main(void)
{
    int32_t ret = 0;

    /* Inject bounded partial progress and arithmetic boundary scenarios. */
    prv_partial_trace();
    prv_clock_boundaries();

    /* Emit one concise evidence line and a conventional process result. */
    if (ret == 0)
    {
        (void)printf("network transport component: %" PRIu32 " checks, %" PRIu32 " failed\n", checks, failures);
        if (failures != TEST_ZERO)
        {
            ret = TEST_FAILURE;
        }
    }

    return ret;
}

