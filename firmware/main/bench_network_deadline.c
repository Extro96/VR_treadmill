/**
 * \file            bench_network_deadline.c
 * \brief           Overflow-safe fixed session deadline arithmetic.
 */

/******************************************************************************/
/*                                  INCLUDES                                  */
/******************************************************************************/

#include "bench_network_deadline.h"

#include <stddef.h>

#include "bench_types.h"

/******************************************************************************/
/*                              PRIVATE DEFINES                               */
/******************************************************************************/

/* ------------------------------ CLOCK DEFINES ----------------------------- */

#define DEADLINE_ZERO INT64_C(0) /* Initial clock or empty remaining budget. */

/******************************************************************************/
/*                       PUBLIC FUNCTION DEFINITIONS                          */
/******************************************************************************/

/**
 * \brief           Establish one deadline without extending it on partial I/O.
 * \param[in]       now_us: Nonnegative monotonic microseconds.
 * \param[out]      deadline_us: Caller-owned absolute deadline.
 * \return          `0` on success, a clock or argument error otherwise.
 */
int32_t bench_network_deadline_start(int64_t now_us, int64_t* deadline_us)
{
    int32_t ret = 0;

    /* Reject invalid storage and clocks before computing the sum. */
    if ((deadline_us == NULL) || (now_us < DEADLINE_ZERO))
    {
        ret = BENCH_ERROR_ARGUMENT;
    }

    /* Keep the absolute lifetime exactly representable in the SDK clock domain. */
    if ((ret == 0) && (now_us > (INT64_MAX - BENCH_NETWORK_SESSION_US)))
    {
        ret = BENCH_ERROR_OVERFLOW;
    }

    /* Publish a single immutable deadline for this socket lifetime. */
    if (ret == 0)
    {
        *deadline_us = now_us + BENCH_NETWORK_SESSION_US;
    }

    return ret;
}

/**
 * \brief           Compute the remaining lifetime before each partial operation.
 * \param[in]       deadline_us: Absolute deadline established at socket open.
 * \param[in]       now_us: Current monotonic microseconds.
 * \param[out]      remaining_us: Positive budget, or `0` after expiry.
 * \return          `0` while admitted, a timing or argument error otherwise.
 */
int32_t bench_network_deadline_remaining(int64_t deadline_us, int64_t now_us, uint32_t* remaining_us)
{
    int32_t ret = 0;

    /* Validate the caller's fixed output and signed monotonic clock. */
    if ((remaining_us == NULL) || (deadline_us < DEADLINE_ZERO) || (now_us < DEADLINE_ZERO))
    {
        ret = BENCH_ERROR_ARGUMENT;
    }

    /* Fail closed on expiry, negative clocks or a clock reset before socket open. */
    if (ret == 0)
    {
        *remaining_us = (uint32_t)DEADLINE_ZERO;
        if ((deadline_us <= now_us) || ((deadline_us - now_us) > BENCH_NETWORK_SESSION_US))
        {
            ret = BENCH_ERROR_TIMING;
        }
    }

    /* Narrow only a positive difference bounded by the fixed session lifetime. */
    if (ret == 0)
    {
        *remaining_us = (uint32_t)(deadline_us - now_us);
    }

    return ret;
}

