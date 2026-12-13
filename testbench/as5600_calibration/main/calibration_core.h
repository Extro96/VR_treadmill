/* SPDX-License-Identifier: MIT */

/**
 * \file            calibration_core.h
 * \brief           Bounded command parser and absolute-grid arithmetic.
 */
#ifndef CALIBRATION_CORE_H
#define CALIBRATION_CORE_H /* Calibration core header guard. */

/******************************************************************************/
/*                                  INCLUDES                                  */
/******************************************************************************/

#include <stdbool.h>
#include <stdint.h>

/******************************************************************************/
/*                               PUBLIC DEFINES                               */
/******************************************************************************/

/* ----------------------------- BOOLEAN DEFINES ---------------------------- */
#define TRUE true   /* Logical true. */
#define FALSE false /* Logical false. */

/* ----------------------------- PROTOCOL DEFINES --------------------------- */
#define CAL_CAPACITY UINT32_C(2048)  /* Protocol-two maximum retained sample count. */
#define CAL_LINE_BYTES UINT32_C(80)  /* Maximum command bytes including LF. */
#define CAL_EMPTY UINT32_C(0)        /* Empty length or initial count. */
#define CAL_ONE UINT32_C(1)          /* One byte, field or slot. */
#define CAL_US_PER_MS UINT32_C(1000) /* Microseconds per millisecond. */

/******************************************************************************/
/*                                PUBLIC TYPES                                */
/******************************************************************************/

/** \brief Parsed command with no references to mutable input. */
typedef struct
{
    uint32_t run_id;    /*!< Host run identifier. */
    uint32_t period_ms; /*!< Requested interval in milliseconds. */
    uint32_t count;     /*!< Requested retained sample count. */
    bool at_rest;       /*!< Host stationary declaration. */
    bool export_run;    /*!< Export retained data without acquisition. */
} cal_command_t;

/******************************************************************************/
/*                         PUBLIC FUNCTION PROTOTYPES                         */
/******************************************************************************/

#if defined(__cplusplus) /* Public C linkage for C++ consumers. */
extern "C"
{
#endif /* defined(__cplusplus) */
int32_t cal_parse(const void* data, uint32_t length, cal_command_t* command);
uint64_t cal_due_slot(uint64_t next_us, uint64_t now_us, uint32_t period_us, uint32_t* skipped);
#if defined(__cplusplus) /* End public C linkage. */
}
#endif /* defined(__cplusplus) */

#endif /* CALIBRATION_CORE_H */

