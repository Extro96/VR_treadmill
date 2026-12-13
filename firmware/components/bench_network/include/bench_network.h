/**
 * \file            bench_network.h
 * \brief           Static station state and event mailbox interface.
 */

#ifndef BENCH_NETWORK_H
#define BENCH_NETWORK_H /* Bench network header guard. */

/******************************************************************************/
/*                                  INCLUDES                                  */
/******************************************************************************/

#include "bench_snapshot.h"

/******************************************************************************/
/*                               PUBLIC DEFINES                               */
/******************************************************************************/

/* ----------------------------- NETWORK DEFINES ---------------------------- */

#define BENCH_NETWORK_MAILBOX_CAPACITY UINT32_C(4)          /* Number of static callback event slots. */
#define BENCH_NETWORK_IPV4_TEXT_BYTES UINT32_C(16)          /* IPv4 decimal text capacity including NUL. */
#define BENCH_NETWORK_RETRY_US UINT64_C(5000000)            /* Minimum spacing between connection attempts. */
#define BENCH_NETWORK_CONNECT_TIMEOUT_US UINT64_C(15000000) /* Maximum association or address wait. */

/* ------------------------------ STATE DEFINES ----------------------------- */

#define BENCH_NETWORK_DOWN UINT32_C(0)       /* No usable IPv4 address is available. */
#define BENCH_NETWORK_CONNECTING UINT32_C(1) /* Station association was requested. */
#define BENCH_NETWORK_WAIT_IP UINT32_C(2)    /* Association is complete and DHCP is pending. */
#define BENCH_NETWORK_READY UINT32_C(3)      /* A valid IPv4 address is available. */

/* ------------------------------ EVENT DEFINES ----------------------------- */

#define BENCH_NETWORK_EVENT_START UINT32_C(0)        /* SDK station start notification. */
#define BENCH_NETWORK_EVENT_CONNECTED UINT32_C(1)    /* SDK association notification. */
#define BENCH_NETWORK_EVENT_DISCONNECTED UINT32_C(2) /* SDK link loss notification. */
#define BENCH_NETWORK_EVENT_GOT_IPV4 UINT32_C(3)     /* SDK DHCP success notification. */
#define BENCH_NETWORK_EVENT_LOST_IPV4 UINT32_C(4)    /* SDK IPv4 loss notification. */

/******************************************************************************/
/*                                PUBLIC TYPES                                */
/******************************************************************************/

/**
 * \brief           One normalized station callback event.
 */
typedef struct bench_network_event
{
    uint32_t type;                               /*!< One BENCH_NETWORK_EVENT value. */
    uint8_t ipv4[BENCH_NETWORK_IPV4_TEXT_BYTES]; /*!< NUL-terminated IPv4 text for GOT_IPV4 only. */
} bench_network_event_t;

/**
 * \brief           Network values safe to include in one HTTP response.
 */
typedef struct bench_network_view
{
    uint64_t changed_us;                         /*!< Service time of the latest state transition. */
    uint32_t reconnect_count;                    /*!< Saturating service-owned reconnect count. */
    uint32_t state;                              /*!< One BENCH_NETWORK state value. */
    uint8_t ipv4[BENCH_NETWORK_IPV4_TEXT_BYTES]; /*!< NUL-terminated current IPv4 or an empty string. */
    bool ipv4_present;                           /*!< `TRUE` only for a valid READY address. */
} bench_network_view_t;

/**
 * \brief           Static single-producer/single-consumer callback mailbox.
 */
typedef struct bench_network_mailbox
{
    bench_network_event_t events[BENCH_NETWORK_MAILBOX_CAPACITY]; /*!< Fixed event slots. */
    bench_atomic_word_t producer; /*!< Monotonic wrapping producer count; all four slots are usable. */
    bench_atomic_word_t consumer; /*!< Monotonic wrapping consumer count; at most four behind producer. */
    bench_atomic_word_t overflow; /*!< Callback overflow indication. */
} bench_network_mailbox_t;

/**
 * \brief           Service-owned network state and immutable mailbox binding.
 */
typedef struct bench_network
{
    bench_network_mailbox_t mailbox; /*!< Callback-to-service communication only. */
    bench_network_view_t published;  /*!< Service view copied by HTTP. */
    bench_atomic_word_t view_lock;   /*!< Single-attempt HTTP view copy admission word. */
    uint64_t retry_due_us;           /*!< Next permitted connection attempt. */
    uint64_t state_deadline_us;      /*!< Current association or DHCP deadline. */
    uint32_t state;                  /*!< Service-owned station state. */
    bool connect_requested;          /*!< Platform connect request is due. */
    bool state_uncertain;            /*!< Mailbox loss requires a controlled DOWN reset. */
} bench_network_t;

/******************************************************************************/
/*                         PUBLIC FUNCTION PROTOTYPES                         */
/******************************************************************************/

#if defined(__cplusplus) /* Establish C linkage for C++ consumers. */
extern "C"
{
#endif /* defined(__cplusplus) */

int32_t bench_network_init(bench_network_t* network, uint64_t now_us);
int32_t bench_network_post_event(bench_network_mailbox_t* mailbox, const bench_network_event_t* event);
int32_t bench_network_on_event(bench_network_t* network, const bench_network_event_t* event, uint64_t now_us);
int32_t bench_network_step(bench_network_t* network, uint64_t now_us);
int32_t bench_network_copy_view(bench_network_t* network, bench_network_view_t* destination);

#if defined(__cplusplus) /* Close C linkage for C++ consumers. */
}
#endif /* defined(__cplusplus) */

#endif /* BENCH_NETWORK_H */

