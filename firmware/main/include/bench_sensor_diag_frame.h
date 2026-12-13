/**
 * \file            bench_sensor_diag_frame.h
 * \brief           Bounded serial diagnostic framing.
 */

#ifndef BENCH_SENSOR_DIAG_FRAME_H
#define BENCH_SENSOR_DIAG_FRAME_H /* Diagnostic framing header guard. */

/******************************************************************************/
/*                                  INCLUDES                                  */
/******************************************************************************/

#include <stdint.h>

/******************************************************************************/
/*                               PUBLIC DEFINES                               */
/******************************************************************************/

/* ---------------------------- WIRE FORMAT DEFINES -------------------------- */

#define BENCH_SENSOR_FRAME_BYTES ((uint32_t)64) /* Maximum encoded frame size including LF. */
#define BENCH_SENSOR_FRAME_PAYLOAD ((uint32_t)40) /* Payload bytes per nonfinal frame. */
#define BENCH_SENSOR_RECORD_BYTES ((uint32_t)767) /* Maximum immutable snapshot length. */

/******************************************************************************/
/*                                PUBLIC TYPES                                */
/******************************************************************************/

/**
 * \brief           State of one immutable snapshot while its frames are sent.
 */
typedef struct bench_sensor_frame_state
{
    uint32_t sequence; /*!< Wrapping record ID chosen by the snapshot owner. */
    uint32_t length;   /*!< Current record length or zero when idle. */
    uint32_t index;    /*!< Zero-based next frame number. */
    uint32_t dropped;  /*!< Saturating count of abandoned records. */
} bench_sensor_frame_state_t;

/**
 * \brief           Write one frame without retry.
 * \param[in]       bytes: Complete frame, including LF.
 * \param[in]       length: Exact frame size.
 * \return          Bytes accepted or a negative write failure.
 */
typedef int32_t (*bench_sensor_frame_write_fn)(const void* bytes, uint32_t length);

/******************************************************************************/
/*                         PUBLIC FUNCTION PROTOTYPES                         */
/******************************************************************************/

#if defined(__cplusplus) /* Establish C linkage for C++ consumers. */
extern "C"
{
#endif /* defined(__cplusplus) */

int32_t bench_sensor_frame_encode(const void* record, uint32_t length, uint32_t sequence, uint32_t index,
                                   void* destination, uint32_t capacity, uint32_t* encoded_length);
int32_t bench_sensor_frame_emit(bench_sensor_frame_state_t* state, const void* record, void* frame,
                                 bench_sensor_frame_write_fn writer);
void bench_sensor_frame_abandon(bench_sensor_frame_state_t* state);

#if defined(__cplusplus) /* Close C linkage for C++ consumers. */
}
#endif /* defined(__cplusplus) */

#endif /* BENCH_SENSOR_DIAG_FRAME_H */

