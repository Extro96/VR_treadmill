/* SPDX-License-Identifier: MIT */

/**
 * \file            calibration_core.c
 * \brief           Allocation-free protocol parsing and scheduling arithmetic.
 */

/******************************************************************************/
/*                                  INCLUDES                                  */
/******************************************************************************/

#include "calibration_core.h"
#include <stddef.h>

/******************************************************************************/
/*                              PRIVATE DEFINES                               */
/******************************************************************************/

/* ------------------------------ PARSER DEFINES ---------------------------- */
#define PARSE_INVALID INT32_C(-1)       /* Invalid complete command. */
#define PARSE_RUN_PREFIX UINT32_C(4)    /* Bytes in RUN followed by space. */
#define PARSE_EXPORT_BYTES UINT32_C(6)  /* Bytes in EXPORT. */
#define PARSE_FIELDS UINT32_C(4)        /* Numeric RUN fields. */
#define PARSE_BASE UINT32_C(10)         /* Decimal input radix. */
#define PARSE_DIGIT_ZERO UINT8_C(48)    /* ASCII decimal zero. */
#define PARSE_DIGIT_NINE UINT8_C(57)    /* ASCII decimal nine. */
#define PARSE_SPACE UINT8_C(32)         /* ASCII separator. */
#define PARSE_CR UINT8_C(13)            /* Optional CR before LF. */
#define PARSE_PERIOD_MIN UINT32_C(10)   /* Minimum accepted period in ms. */
#define PARSE_PERIOD_MAX UINT32_C(5000) /* Maximum accepted period in ms. */
#define PARSE_PERIOD_INDEX UINT32_C(1)  /* Period field index. */
#define PARSE_COUNT_INDEX UINT32_C(2)   /* Count field index. */
#define PARSE_REST_INDEX UINT32_C(3)    /* Stationary field index. */
#define PARSE_RUN_INDEX UINT32_C(0)     /* Identifier field index. */

/******************************************************************************/
/*                       PUBLIC FUNCTION DEFINITIONS                          */
/******************************************************************************/

/**
 * \brief Parse a complete line excluding LF; output changes only on success.
 * \param[in] data: ASCII input, optionally ending in CR.
 * \param[in] length: Byte count excluding LF, bounded below the line capacity.
 * \param[out] command: Validated command value.
 * \return `0` on success, `-1` on invalid input.
 */
int32_t cal_parse(const void* data, uint32_t length, cal_command_t* command)
{
    cal_command_t parsed = {
        .run_id = CAL_EMPTY,
        .period_ms = CAL_EMPTY,
        .count = CAL_EMPTY,
        .at_rest = FALSE,
        .export_run = FALSE,
    };
    const uint8_t* bytes = (const uint8_t*)data;
    uint32_t values[PARSE_FIELDS] = {CAL_EMPTY};
    uint32_t index = CAL_EMPTY;
    uint32_t field = CAL_EMPTY;
    uint32_t digits = CAL_EMPTY;
    uint32_t digit = CAL_EMPTY;
    int32_t ret = 0;
    bool is_export = FALSE;

    /* Reject invalid storage and line lengths before reading input. */
    if ((bytes == NULL) || (command == NULL) || (length == CAL_EMPTY) || (length >= CAL_LINE_BYTES))
    {
        ret = PARSE_INVALID;
    }

    /* Remove only a terminal CR and recognize the exact export command. */
    if (ret == 0)
    {
        if (bytes[length - CAL_ONE] == PARSE_CR)
        {
            --length;
        }
        if (length == PARSE_EXPORT_BYTES)
        {
            is_export = TRUE;
            for (index = CAL_EMPTY; index < PARSE_EXPORT_BYTES; ++index)
            {
                if (bytes[index] != ((const uint8_t*)"EXPORT")[index])
                {
                    is_export = FALSE;
                }
            }
        }
        parsed.export_run = is_export;
    }

    /* Require the exact RUN prefix for all non-export input. */
    if ((ret == 0) && (is_export == FALSE))
    {
        if (length <= PARSE_RUN_PREFIX)
        {
            ret = PARSE_INVALID;
        }
        for (index = CAL_EMPTY; (ret == 0) && (index < PARSE_RUN_PREFIX); ++index)
        {
            if (bytes[index] != ((const uint8_t*)"RUN ")[index])
            {
                ret = PARSE_INVALID;
            }
        }
    }

    /* Decode four unsigned decimal fields with checked multiplication. */
    if ((ret == 0) && (is_export == FALSE))
    {
        for (field = CAL_EMPTY; (ret == 0) && (field < PARSE_FIELDS); ++field)
        {
            digits = CAL_EMPTY;
            for (; (ret == 0) && (index < length) && (bytes[index] != PARSE_SPACE); ++index)
            {
                if ((bytes[index] < PARSE_DIGIT_ZERO) || (bytes[index] > PARSE_DIGIT_NINE))
                {
                    ret = PARSE_INVALID;
                }
                else
                {
                    digit = (uint32_t)(bytes[index] - PARSE_DIGIT_ZERO);
                    if (values[field] > ((UINT32_MAX - digit) / PARSE_BASE))
                    {
                        ret = PARSE_INVALID;
                    }
                    else
                    {
                        values[field] = (values[field] * PARSE_BASE) + digit;
                        ++digits;
                    }
                }
            }
            if ((ret == 0) && ((digits == CAL_EMPTY) || ((field < (PARSE_FIELDS - CAL_ONE)) && (index == length))))
            {
                ret = PARSE_INVALID;
            }
            if ((ret == 0) && (field < (PARSE_FIELDS - CAL_ONE)))
            {
                ++index;
            }
        }
        if ((ret == 0) &&
            ((index != length) || (values[PARSE_PERIOD_INDEX] < PARSE_PERIOD_MIN) ||
             (values[PARSE_PERIOD_INDEX] > PARSE_PERIOD_MAX) || (values[PARSE_COUNT_INDEX] == CAL_EMPTY) ||
             (values[PARSE_COUNT_INDEX] > CAL_CAPACITY) || (values[PARSE_REST_INDEX] > CAL_ONE)))
        {
            ret = PARSE_INVALID;
        }
    }

    /* Commit only a fully validated command. */
    if (ret == 0)
    {
        parsed.run_id = values[PARSE_RUN_INDEX];
        parsed.period_ms = values[PARSE_PERIOD_INDEX];
        parsed.count = values[PARSE_COUNT_INDEX];
        parsed.at_rest = (values[PARSE_REST_INDEX] == CAL_ONE) ? TRUE : FALSE;
        *command = parsed;
    }
    return ret;
}

/**
 * \brief Select the latest due grid slot, never a catch-up sequence.
 * \param[in] next_us: Earliest remaining grid timestamp.
 * \param[in] now_us: Monotonic current time; less than next_us is allowed.
 * \param[in] period_us: Nonzero period from a validated command.
 * \param[out] skipped: Slots skipped, saturating at `UINT32_MAX`; capture rejects saturation.
 * \return Selected timestamp; caller must wait if it remains in the future.
 */
uint64_t cal_due_slot(uint64_t next_us, uint64_t now_us, uint32_t period_us, uint32_t* skipped)
{
    uint64_t selected = next_us;
    uint64_t slots = CAL_EMPTY;

    /* Advance by complete periods only, preserving the original grid. */
    if ((skipped != NULL) && (period_us > CAL_EMPTY))
    {
        if (now_us > next_us)
        {
            slots = (now_us - next_us) / period_us;
            selected = next_us + (slots * period_us);
        }
        *skipped = (slots <= UINT32_MAX) ? (uint32_t)slots : UINT32_MAX;
    }
    return selected;
}

