/**
 * \file            bench_network_deadline.h
 * \brief           Fixed lifetime budget shared by partial socket operations.
 */

#ifndef BENCH_NETWORK_DEADLINE_H
#define BENCH_NETWORK_DEADLINE_H /* Network deadline header guard. */

/******************************************************************************/
/*                                  INCLUDES                                  */
/******************************************************************************/

#include <stdint.h>

/******************************************************************************/
/*                               PUBLIC DEFINES                               */
/******************************************************************************/

/* ---------------------------- DEADLINE DEFINES ---------------------------- */

#define BENCH_NETWORK_SESSION_US UINT32_C(250000) /* Maximum admitted session lifetime in microseconds. */

/******************************************************************************/
/*                         PUBLIC FUNCTION PROTOTYPES                         */
/******************************************************************************/

#if defined(__cplusplus) /* Establish C linkage for C++ consumers. */
extern "C"
{
#endif /* defined(__cplusplus) */

int32_t bench_network_deadline_start(int64_t now_us, int64_t* deadline_us);
int32_t bench_network_deadline_remaining(int64_t deadline_us, int64_t now_us, uint32_t* remaining_us);

#if defined(__cplusplus) /* Close C linkage for C++ consumers. */
}
#endif /* defined(__cplusplus) */

#endif /* BENCH_NETWORK_DEADLINE_H */

