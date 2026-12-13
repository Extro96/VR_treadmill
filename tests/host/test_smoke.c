/**
 * \file            test_smoke.c
 * \brief           C11 fixed-width integer smoke test.
 */

/******************************************************************************/
/*                                  INCLUDES                                  */
/******************************************************************************/

#include <stdint.h>

/******************************************************************************/
/*                             PRIVATE DEFINES                                */
/******************************************************************************/

/* ------------------------- INTEGER WIDTH DEFINES ------------------------- */

#define SMOKE_UINT8_MAXIMUM ((uint8_t)255)          /* Maximum unsigned 8-bit value. */
#define SMOKE_UINT16_MAXIMUM ((uint16_t)65535)      /* Maximum unsigned 16-bit value. */
#define SMOKE_UINT32_MAXIMUM ((uint32_t)4294967295) /* Maximum unsigned 32-bit value. */
#define SMOKE_UINT64_WORD_SHIFT ((uint32_t)32)      /* Bit count in a uint32_t word. */
#define SMOKE_UINT64_MAXIMUM                                                                                           \
    ((((uint64_t)UINT32_MAX << SMOKE_UINT64_WORD_SHIFT) | (uint64_t)UINT32_MAX)) /* Maximum unsigned 64-bit value. */

/* -------------------------- HOST EXIT DEFINES ---------------------------- */

#define SMOKE_SUCCESS_EXIT_CODE 0 /* Successful host test exit code. */

/******************************************************************************/
/*                         PRIVATE STATIC ASSERTIONS                          */
/******************************************************************************/

_Static_assert(UINT8_MAX == SMOKE_UINT8_MAXIMUM, "uint8_t must have 8 value bits");
_Static_assert(UINT16_MAX == SMOKE_UINT16_MAXIMUM, "uint16_t must have 16 value bits");
_Static_assert(UINT32_MAX == SMOKE_UINT32_MAXIMUM, "uint32_t must have 32 value bits");
_Static_assert(UINT64_MAX == SMOKE_UINT64_MAXIMUM, "uint64_t must have 64 value bits");

/******************************************************************************/
/*                       PUBLIC FUNCTION DEFINITIONS                          */
/******************************************************************************/

/**
 * \brief           Run the C11 fixed-width integer smoke test.
 * \return          `0` when compile-time assertions hold.
 *
 * The pinned host compiler accepts `int32_t` as its `int` ABI-compatible
 * spelling for the ISO C host entry point.
 */
int32_t main(void)
{
    int32_t ret = 0;

    /* Report success after the compiler verifies the fixed-width assertions. */
    ret = SMOKE_SUCCESS_EXIT_CODE;

    return ret;
}
