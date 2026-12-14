/* SPDX-License-Identifier: MIT */
/**
 * \file            onboard_json.h
 * \brief           Bounded JSON1 immutable snapshot encoder.
 */

#ifndef ONBOARD_JSON_H
#define ONBOARD_JSON_H /* JSON encoder header guard. */

/******************************************************************************/
/*                                  INCLUDES                                  */
/******************************************************************************/

#include "onboard.h"

/******************************************************************************/
/*                               PUBLIC DEFINES                               */
/******************************************************************************/

/* ------------------------------ SOCKET DEFINES ---------------------------- */
#define ONBOARD_SOCKET_RESERVE_US UINT32_C(30000) /* Closure reserve inside the original deadline. */
#define ONBOARD_SOCKET_MS_US UINT32_C(1000)       /* Smallest representable positive lwIP timeout in microseconds. */

/* ----------------------------- SESSION DEFINES ---------------------------- */
#define ONBOARD_HTTP_SESSIONS UINT32_C(3) /* Page poller plus a second tab or browser preconnect and one spare. */

/* ------------------------------ BUFFER DEFINES ---------------------------- */
#define ONBOARD_JSON_BYTES UINT32_C(2048) /* Complete JSON response capacity. */

/******************************************************************************/
/*                                PUBLIC TYPES                                */
/******************************************************************************/

/** \brief HTTP-task SDK-only observations. */
typedef struct
{
    uint32_t heap_free_bytes;       /*!< INTERNAL 8BIT free bytes. */
    uint32_t heap_minimum_bytes;    /*!< Same-mask boot minimum. */
    uint32_t heap_largest_bytes;    /*!< Same-mask largest free block. */
    uint32_t http_stack_free_bytes; /*!< SDK HTTP stack minimum free bytes. */
} onboard_http_metrics_t;

/** \brief Independent atomic HTTP close observations; only the HTTP task writes. */
typedef struct
{
    onboard_atomic_t last_us;    /*!< Last successful close-return age, saturated to uint32. */
    onboard_atomic_t maximum_us; /*!< Maximum successful close-return age, saturated to uint32. */
    onboard_atomic_t errors;     /*!< Saturating failed close count; failures do not update ages. */
} onboard_close_metrics_t;

/** \brief One HTTP session slot; only the HTTP task reads or writes it. */
typedef struct
{
    int64_t deadline_us; /*!< Immutable absolute session expiry, fixed at admission. */
    int32_t fd;          /*!< Admitted native socket while active. */
    bool active;         /*!< Slot holds an admitted session; zero initialization is empty. */
} onboard_session_t;

/** \brief Static HTTP session table, sized by ONBOARD_HTTP_SESSIONS. */
typedef struct
{
    onboard_session_t slots[ONBOARD_HTTP_SESSIONS]; /*!< Independent per-session descriptors and deadlines. */
} onboard_sessions_t;

/******************************************************************************/
/*                         PUBLIC FUNCTION PROTOTYPES                         */
/******************************************************************************/

#if defined(__cplusplus) /* Public C linkage. */
extern "C"
{
#endif /* defined(__cplusplus) */
int32_t onboard_socket_budget(uint32_t remaining_us, uint32_t* timeout_ms);
int32_t onboard_session_admit(onboard_sessions_t* sessions, int32_t socket_fd, int64_t now_us);
int32_t onboard_session_deadline(const onboard_sessions_t* sessions, int32_t socket_fd, int64_t* deadline_us);
bool onboard_session_release(onboard_sessions_t* sessions, int32_t socket_fd, int64_t* deadline_us);
bool onboard_session_expiring(const onboard_sessions_t* sessions, uint32_t index, int64_t now_us, int32_t* socket_fd);
void onboard_close_record(onboard_close_metrics_t* metrics, int64_t deadline_us, int64_t after_close_us,
                          int32_t close_error);
void onboard_close_read(const onboard_close_metrics_t* source, onboard_metrics_t* destination);
int32_t onboard_json_encode(const onboard_value_t* value, const onboard_http_metrics_t* metrics, void* output,
                            uint32_t capacity, uint32_t* length);
#if defined(__cplusplus) /* Close public C linkage. */
}
#endif /* defined(__cplusplus) */
#endif /* ONBOARD_JSON_H */

