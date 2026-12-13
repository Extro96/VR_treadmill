/* SPDX-License-Identifier: MIT */
/**
 * \file            onboard_lwip_trace.h
 * \brief           Diagnostic observations emitted by the generated lwIP sources.
 */

#ifndef ONBOARD_LWIP_TRACE_H
#define ONBOARD_LWIP_TRACE_H /* lwIP trace header guard. */

/******************************************************************************/
/*                                  INCLUDES                                  */
/******************************************************************************/

#include <stdint.h>

/******************************************************************************/
/*                               PUBLIC DEFINES                               */
/******************************************************************************/

/* ---------------------------- PROTOCOL DEFINES ---------------------------- */
#define ONBOARD_TRACE_HTTP_PORT UINT16_C(80) /* Bench HTTP listener. */
#define ONBOARD_TRACE_SYN_SPACE UINT32_C(1)  /* Sequence space consumed by the SYN. */
#define ONBOARD_TRACE_UNKNOWN UINT8_MAX      /* Listener metadata absent at this decision point. */
#define ONBOARD_TRACE_STREAM_PORT UINT16_C(8081) /* Capture stream listener. */
#define ONBOARD_TRACE_STREAM_ACK UINT8_C(1)      /* Snapshot after processing a peer ACK. */
#define ONBOARD_TRACE_STREAM_TIMER UINT8_C(2)    /* Periodic retransmission timer snapshot. */
#define ONBOARD_TRACE_STREAM_RTO UINT8_C(3)      /* Retransmission timer reached its deadline. */

/******************************************************************************/
/*                                PUBLIC TYPES                                */
/******************************************************************************/

/** \brief Decision points in the TCP listener and the netconn accept callback. */
typedef enum
{
    ONBOARD_LWIP_TRACE_NONE,              /*!< Original network interface record. */
    ONBOARD_LWIP_TRACE_BACKLOG_FULL,      /*!< Listener rejected the SYN at its backlog limit. */
    ONBOARD_LWIP_TRACE_PCB_ALLOC_FAILED,  /*!< TCP control block allocation returned NULL. */
    ONBOARD_LWIP_TRACE_ENQUEUE_FAILED,    /*!< Enqueueing the SYN-ACK segment failed. */
    ONBOARD_LWIP_TRACE_OUTPUT,            /*!< Listener reached tcp_output. */
    ONBOARD_LWIP_TRACE_NETCONN_FAILED,    /*!< Accept callback netconn allocation returned NULL. */
    ONBOARD_LWIP_TRACE_ACCEPT_MBOX_FULL,  /*!< Posting a completed connection to the accept mailbox failed. */
    ONBOARD_LWIP_TRACE_ACCEPT_POSTED,     /*!< A completed connection entered the accept mailbox. */
    ONBOARD_LWIP_TRACE_PASSIVE_REJECTED,  /*!< An lwIP passive-open callback rejected the new connection. */
    ONBOARD_LWIP_TRACE_ACTIVE_MATCH,      /*!< A SYN matched an existing active control block. */
    ONBOARD_LWIP_TRACE_CHECKSUM_REJECTED, /*!< TCP checksum validation discarded the SYN. */
    ONBOARD_LWIP_TRACE_SYN_RCVD_RELEASED, /*!< The TCP timer removed a half-open connection and released its slot. */
} onboard_lwip_trace_stage_t;

/******************************************************************************/
/*                         PUBLIC FUNCTION PROTOTYPES                         */
/******************************************************************************/

#if defined(__cplusplus) /* Public C linkage. */
extern "C"
{
#endif /* defined(__cplusplus) */

struct tcp_pcb;

void onboard_tcp_trace_send_queue(uint8_t kind, const struct tcp_pcb* pcb, uint32_t ack);
void onboard_tcp_trace_lwip(onboard_lwip_trace_stage_t stage, uint32_t peer, uint32_t local, uint32_t seq,
                            int32_t result, uint16_t port, uint8_t pending, uint8_t backlog);

#if defined(__cplusplus) /* Close public C linkage. */
}
#endif /* defined(__cplusplus) */

#endif /* ONBOARD_LWIP_TRACE_H */

