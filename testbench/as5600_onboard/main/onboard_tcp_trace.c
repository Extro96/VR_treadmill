/* SPDX-License-Identifier: MIT */
/**
 * \file            onboard_tcp_trace.c
 * \brief           Bounded tracing at the pinned station driver boundary.
 */

/******************************************************************************/
/*                                  INCLUDES                                  */
/******************************************************************************/

#include "onboard_tcp_trace.h"
#include <inttypes.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "onboard.h"
#include "sdkconfig.h"
#if defined(CONFIG_ONBOARD_LWIP_TRACE) /* Diagnostic listener records use the same fixed queue. */
#include "lwip/priv/tcp_priv.h"
#include "onboard_lwip_trace.h"
#endif /* defined(CONFIG_ONBOARD_LWIP_TRACE) */

/******************************************************************************/
/*                              PRIVATE DEFINES                               */
/******************************************************************************/

/* ---------------------------- RESOURCE DEFINES ---------------------------- */
#define TRACE_CAPACITY UINT32_C(16)   /* Maximum queued handshake records. */
#define TRACE_DRAIN_LIMIT UINT32_C(2) /* Records emitted per service tick. */
#define TRACE_QUEUE_SNAPSHOTS UINT32_C(3) /* Pending lwIP snapshots. */
#define TRACE_ACK_PERIOD_US UINT64_C(125000) /* Minimum interval between processed ACK snapshots. */

/* ---------------------------- PROTOCOL DEFINES ---------------------------- */
#define TRACE_ETH_HEADER UINT32_C(14)        /* Ethernet II header length. */
#define TRACE_ETH_TYPE UINT32_C(12)          /* Offset of the Ethernet type. */
#define TRACE_ETH_IPV4 UINT32_C(0x0800)      /* IPv4 Ethernet type. */
#define TRACE_IP_MIN UINT32_C(20)            /* Minimum IPv4 header length. */
#define TRACE_IP_VERSION UINT32_C(0x40)      /* IPv4 version in the high nibble. */
#define TRACE_IP_VERSION_MASK UINT32_C(0xF0) /* High nibble of the first IPv4 octet. */
#define TRACE_IP_IHL_MASK UINT32_C(0x0F)     /* Header length in four-octet words. */
#define TRACE_IP_WORD_BYTES UINT32_C(4)      /* Width of an IPv4 header word. */
#define TRACE_IP_PROTOCOL UINT32_C(9)        /* Offset of the IP protocol field. */
#define TRACE_IP_TOTAL_LENGTH UINT32_C(2)    /* Offset of the IPv4 total length. */
#define TRACE_IP_TCP UINT32_C(6)             /* TCP IP protocol number. */
#define TRACE_IP_SOURCE UINT32_C(12)         /* Offset of the IPv4 source address. */
#define TRACE_IP_DESTINATION UINT32_C(16)    /* Offset of the IPv4 destination address. */
#define TRACE_TCP_SOURCE UINT32_C(0)         /* Offset of the TCP source port. */
#define TRACE_TCP_DESTINATION UINT32_C(2)    /* Offset of the TCP destination port. */
#define TRACE_TCP_SEQUENCE UINT32_C(4)       /* Offset of the TCP sequence number. */
#define TRACE_TCP_ACK UINT32_C(8)            /* Offset of the TCP acknowledgement number. */
#define TRACE_TCP_FLAGS UINT32_C(13)         /* Offset of the TCP flags byte. */
#define TRACE_TCP_HEADER_LENGTH UINT32_C(12) /* Offset of the TCP data-offset field. */
#define TRACE_TCP_DATA_SHIFT UINT32_C(4)     /* TCP header length is in the upper nibble. */
#define TRACE_TCP_MIN UINT32_C(20)           /* Minimum TCP header bytes. */
#define TRACE_TCP_FLAG_MASK UINT32_C(0x16)   /* Restrict the comparison to SYN, ACK and RST. */
#define TRACE_TCP_SYN UINT32_C(0x02)         /* Initial handshake segment. */
#define TRACE_TCP_SYN_ACK UINT32_C(0x12)     /* Reply to an initial handshake segment. */
#define TRACE_HTTP_PORT UINT32_C(80)         /* Bench HTTP listener. */
#define TRACE_STREAM_PORT UINT32_C(8081)     /* Persistent capture listener. */
#define TRACE_BYTE_SHIFT UINT32_C(8)         /* Bits per network octet. */
#define TRACE_WORD_SHIFT UINT32_C(16)        /* Bits per network halfword. */
#define TRACE_HALFWORD_BYTES UINT32_C(2)     /* Octets in a network halfword. */

/* ---------------------------- BENCH PEER DEFINES -------------------------- */
#define TRACE_PC_ADDR UINT32_C(0xC0A8010E)  /* Test workstation, 192.168.1.14. */
#define TRACE_ESP_ADDR UINT32_C(0xC0A80116) /* Test station, 192.168.1.22. */

_Static_assert(sizeof(size_t) == sizeof(uint32_t), "Linker shims require the classic ESP32 SDK size ABI.");

/******************************************************************************/
/*                               PRIVATE TYPES                                */
/******************************************************************************/

/** \brief A selected header and the SDK hand-off result. */
typedef struct
{
    uint64_t time_us;                  /*!< Monotonic time at the driver boundary. */
    uint32_t seq;                      /*!< Raw TCP sequence number. */
    uint32_t ack;                      /*!< Raw TCP acknowledgement number. */
    int32_t result;                    /*!< Return value from the wrapped SDK call. */
    uint16_t port;                     /*!< Workstation TCP port for correlation. */
    uint16_t payload;                  /*!< TCP payload length, excluding headers. */
    uint8_t flags;                     /*!< Original TCP flag byte. */
    bool outgoing;                     /*!< Direction relative to the station. */
    bool capture_stream;               /*!< Capture stream header flag. */
#if defined(CONFIG_ONBOARD_LWIP_TRACE) /* Present only in the listener study. */
    uint8_t stage;                     /*!< lwIP decision point or the driver record sentinel. */
    uint8_t pending;                   /*!< Current listener backlog occupancy. */
    uint8_t backlog;                   /*!< Configured listener backlog capacity. */
#endif                                 /* defined(CONFIG_ONBOARD_LWIP_TRACE) */
} trace_event_t;

#if defined(CONFIG_ONBOARD_LWIP_TRACE) /* Diagnostic snapshots from TCP/IP context. */
/** \brief Copy of send-side lwIP state taken before the PCB can change. */
typedef struct
{
    uint64_t time_us;     /*!< ESP32 observation timestamp. */
    uint32_t ack;         /*!< ACK field for an input event. */
    uint32_t last_ack;    /*!< Highest ACK accepted by lwIP. */
    uint32_t next;        /*!< Next new sequence to send. */
    uint32_t unsent;      /*!< First unsent sequence, or zero. */
    uint32_t unacked;     /*!< First sent but unacknowledged sequence, or zero. */
    uint32_t window;      /*!< Peer advertised send window in bytes. */
    uint32_t congestion;  /*!< Congestion window in bytes. */
    uint32_t space;       /*!< Available socket send space in bytes. */
    uint16_t port;        /*!< TCP peer port. */
    uint16_t queued;      /*!< Queued pbuf count, not a byte count. */
    int16_t elapsed;      /*!< Elapsed retransmission timer ticks. */
    int16_t timeout;      /*!< Current retransmission timeout in ticks. */
    uint8_t kind;         /*!< Observation point. */
    uint8_t state;        /*!< Native TCP state. */
    uint8_t retries;      /*!< Current retransmission count. */
} trace_queue_t;
#endif /* defined(CONFIG_ONBOARD_LWIP_TRACE) */

/******************************************************************************/
/*                         PRIVATE FUNCTION PROTOTYPES                        */
/******************************************************************************/

/* These aliases satisfy the GNU linker wrapper ABI without changing SDK source. */
int32_t onboard_tcp_trace_driver_rx(void* handle, void* frame, uint32_t length,
                                    void* buffer) __asm__("__real_wlanif_input");
int32_t onboard_tcp_trace_driver_tx(esp_netif_t* netif, void* frame, uint32_t length,
                                    void* buffer) __asm__("__real_esp_netif_transmit_wrap");
int32_t onboard_tcp_trace_rx(void* handle, void* frame, uint32_t length, void* buffer) __asm__("__wrap_wlanif_input");
int32_t onboard_tcp_trace_tx(esp_netif_t* netif, void* frame, uint32_t length,
                             void* buffer) __asm__("__wrap_esp_netif_transmit_wrap");

/******************************************************************************/
/*                              PRIVATE VARIABLES                             */
/******************************************************************************/

/** \brief Protects the fixed queue shared by Wi-Fi RX, lwIP TX and the service. */
static portMUX_TYPE trace_guard = portMUX_INITIALIZER_UNLOCKED;
/** \brief Stores selected headers only. */
static trace_event_t trace_events[TRACE_CAPACITY] = {{.time_us = ONBOARD_ZERO}};
/** \brief Total inserted records. */
static uint32_t trace_head = ONBOARD_ZERO;
/** \brief Total drained records. */
static uint32_t trace_tail = ONBOARD_ZERO;
/** \brief Records lost to a full queue. */
static uint32_t trace_dropped = ONBOARD_ZERO;

#if defined(CONFIG_ONBOARD_LWIP_TRACE) /* Keep queue observations out of the packet trace ring. */
/** \brief Fixed storage for send-queue observations and its protected cursors. */
static trace_queue_t trace_queue[TRACE_QUEUE_SNAPSHOTS] = {{.time_us = ONBOARD_ZERO}};
static uint64_t trace_next_ack = ONBOARD_ZERO;
static uint32_t trace_queue_head = ONBOARD_ZERO;
static uint32_t trace_queue_tail = ONBOARD_ZERO;
static uint32_t trace_queue_drops = ONBOARD_ZERO;

_Static_assert(sizeof(trace_events) + sizeof(trace_guard) + sizeof(trace_head) + sizeof(trace_tail) +
                       sizeof(trace_dropped) + sizeof(trace_queue) + sizeof(trace_next_ack) +
                       sizeof(trace_queue_head) + sizeof(trace_queue_tail) + sizeof(trace_queue_drops) <=
                   ONBOARD_TCP_TRACE_STATIC_LIMIT,
               "Combined trace state exceeds its static budget");
#else /* Driver-only tracing uses one queue. */
_Static_assert(sizeof(trace_events) + sizeof(trace_guard) + sizeof(trace_head) + sizeof(trace_tail) +
                       sizeof(trace_dropped) <=
                   ONBOARD_TCP_TRACE_STATIC_LIMIT,
               "Trace state exceeds its static budget");
#endif /* defined(CONFIG_ONBOARD_LWIP_TRACE) */

/******************************************************************************/
/*                       PRIVATE FUNCTION DEFINITIONS                         */
/******************************************************************************/

/**
 * \brief           Decode a big-endian halfword.
 * \param[in]       bytes: Address of two readable network octets.
 * \return          Decoded halfword.
 */
static uint32_t prv_read_halfword(const uint8_t* bytes)
{
    return ((uint32_t)bytes[ONBOARD_ZERO] << TRACE_BYTE_SHIFT) | bytes[ONBOARD_ONE];
}

/**
 * \brief           Decode a big-endian word.
 * \param[in]       bytes: Address of four readable network octets.
 * \return          Decoded word.
 */
static uint32_t prv_read_word(const uint8_t* bytes)
{
    return (prv_read_halfword(bytes) << TRACE_WORD_SHIFT) | prv_read_halfword(bytes + TRACE_HALFWORD_BYTES);
}

/**
 * \brief           Select a capture segment or HTTP handshake and copy its metadata.
 * \param[in]       frame: Ethernet frame presented at the driver boundary.
 * \param[in]       length: Readable frame length.
 * \param[in]       outgoing: Transmission direction.
 * \param[out]      event: Header fields copied when the frame matches.
 * \return          `TRUE` for the selected peer, port and flags.
 */
static bool prv_match_frame(const void* frame, uint32_t length, bool outgoing, trace_event_t* event)
{
    const uint8_t* bytes = (const uint8_t*)frame;
    const uint8_t* ip = NULL;
    const uint8_t* tcp = NULL;
    uint32_t ip_length = ONBOARD_ZERO;
    uint32_t ip_total = ONBOARD_ZERO;
    uint32_t tcp_length = ONBOARD_ZERO;
    uint32_t local_port = ONBOARD_ZERO;
    uint32_t source = (outgoing == TRUE) ? TRACE_ESP_ADDR : TRACE_PC_ADDR;
    uint32_t destination = (outgoing == TRUE) ? TRACE_PC_ADDR : TRACE_ESP_ADDR;
    uint32_t service_port = (outgoing == TRUE) ? TRACE_TCP_SOURCE : TRACE_TCP_DESTINATION;
    uint32_t peer_port = (outgoing == TRUE) ? TRACE_TCP_DESTINATION : TRACE_TCP_SOURCE;
    uint32_t flag_pattern = (outgoing == TRUE) ? TRACE_TCP_SYN_ACK : TRACE_TCP_SYN;
    bool matched = FALSE;

    /* Reject short or non-IPv4 frames before inspecting the network header. */
    if ((bytes != NULL) && (length >= (TRACE_ETH_HEADER + TRACE_IP_MIN)) &&
        (prv_read_halfword(bytes + TRACE_ETH_TYPE) == TRACE_ETH_IPV4))
    {
        ip = bytes + TRACE_ETH_HEADER;
        ip_length = (ip[ONBOARD_ZERO] & TRACE_IP_IHL_MASK) * TRACE_IP_WORD_BYTES;
    }

    /* Check the addresses and header bounds before inspecting any transport byte. */
    if ((ip != NULL) && ((ip[ONBOARD_ZERO] & TRACE_IP_VERSION_MASK) == TRACE_IP_VERSION) &&
        (ip[TRACE_IP_PROTOCOL] == TRACE_IP_TCP) && (ip_length >= TRACE_IP_MIN) &&
        (length >= (TRACE_ETH_HEADER + ip_length + TRACE_TCP_MIN)))
    {
        tcp = ip + ip_length;
        local_port = prv_read_halfword(tcp + service_port);
        ip_total = prv_read_halfword(ip + TRACE_IP_TOTAL_LENGTH);
        tcp_length = (tcp[TRACE_TCP_HEADER_LENGTH] >> TRACE_TCP_DATA_SHIFT) * TRACE_IP_WORD_BYTES;
    }

    /* Copy only the sequence metadata and sample the time before SDK ownership changes. */
    if ((tcp != NULL) && (ip_total >= (ip_length + tcp_length)) && (tcp_length >= TRACE_TCP_MIN) &&
        ((local_port == TRACE_STREAM_PORT) ||
         ((local_port == TRACE_HTTP_PORT) && ((tcp[TRACE_TCP_FLAGS] & TRACE_TCP_FLAG_MASK) == flag_pattern) &&
          (prv_read_word(ip + TRACE_IP_SOURCE) == source) && (prv_read_word(ip + TRACE_IP_DESTINATION) == destination))))
    {
        event->time_us = (uint64_t)esp_timer_get_time();
        event->seq = prv_read_word(tcp + TRACE_TCP_SEQUENCE);
        event->ack = prv_read_word(tcp + TRACE_TCP_ACK);
        event->port = (uint16_t)prv_read_halfword(tcp + peer_port);
        event->flags = tcp[TRACE_TCP_FLAGS];
        event->outgoing = outgoing;
        event->capture_stream = (local_port == TRACE_STREAM_PORT) ? TRUE : FALSE;
        event->payload = (uint16_t)(ip_total - ip_length - tcp_length);
        matched = TRUE;
    }

    return matched;
}

/**
 * \brief           Publish one completed driver observation.
 * \param[in]       event: Header metadata and SDK return value.
 */
static void prv_push(const trace_event_t* event)
{
    /* The critical section covers fixed-size memory operations only. */
    portENTER_CRITICAL(&trace_guard);
    if ((trace_head - trace_tail) < TRACE_CAPACITY)
    {
        trace_events[trace_head % TRACE_CAPACITY] = *event;
        ++trace_head;
    }
    else
    {
        ++trace_dropped;
    }
    portEXIT_CRITICAL(&trace_guard);
}

/**
 * \brief           Pop one record in service context.
 * \param[out]      event: Record copied when the queue is nonempty.
 * \return          `TRUE` when a record was copied.
 */
static bool prv_pop(trace_event_t* event)
{
    bool present = FALSE;

    /* Free the queue slot before the caller writes to the console. */
    portENTER_CRITICAL(&trace_guard);
    if (trace_head != trace_tail)
    {
        *event = trace_events[trace_tail % TRACE_CAPACITY];
        ++trace_tail;
        present = TRUE;
    }
    portEXIT_CRITICAL(&trace_guard);

    return present;
}

#if defined(CONFIG_ONBOARD_LWIP_TRACE) /* Drain from the service task only. */
/** \brief Emit at most one send-queue snapshot outside the producer lock. */
static void prv_emit_queue(void)
{
    trace_queue_t item = {.time_us = ONBOARD_ZERO};
    bool present = FALSE;

    /* Release fixed queue storage before using the console. */
    portENTER_CRITICAL(&trace_guard);
    if (trace_queue_tail != trace_queue_head)
    {
        item = trace_queue[trace_queue_tail % TRACE_QUEUE_SNAPSHOTS];
        ++trace_queue_tail;
        present = TRUE;
    }
    portEXIT_CRITICAL(&trace_guard);

    /* Use the same raw TCP sequence numbers as the driver and Ethernet traces. */
    if (present == TRUE)
    {
        (void)printf("L8 %" PRIu64 " %" PRIu32 " %" PRIu32 " %" PRIu32 " %" PRIu32 " %" PRIu32
                     " %" PRIu32 " %" PRIu32 " %" PRIu32 " %" PRIu32 " %" PRIu32 " %" PRIu32
                     " %" PRId32 " %" PRId32 " %" PRIu32 " %" PRIu32 "\n",
                     item.time_us, (uint32_t)item.kind, (uint32_t)item.port, (uint32_t)item.state,
                     item.ack, item.last_ack, item.next, item.unsent, item.unacked, item.space,
                     item.window, item.congestion, (int32_t)item.elapsed, (int32_t)item.timeout,
                     (uint32_t)item.queued, (uint32_t)item.retries);
    }
}
#endif /* defined(CONFIG_ONBOARD_LWIP_TRACE) */

/******************************************************************************/
/*                       PUBLIC FUNCTION DEFINITIONS                          */
/******************************************************************************/

/**
 * \brief           Observe the station driver receive hand-off.
 * \param[in,out]   handle: Opaque SDK interface handle.
 * \param[in,out]   frame: SDK-owned Ethernet data passed through unchanged.
 * \param[in]       length: Readable byte count.
 * \param[in,out]   buffer: Opaque SDK buffer ownership token.
 * \return          Unchanged SDK receive status.
 */
int32_t onboard_tcp_trace_rx(void* handle, void* frame, uint32_t length, void* buffer)
{
    trace_event_t event = {.time_us = ONBOARD_ZERO};
    int32_t ret = 0;
    bool matched = prv_match_frame(frame, length, FALSE, &event);

    /* Forward the receive hand-off and preserve its result, including errors in the trace. */
    if (matched == TRUE)
    {
        ret = onboard_tcp_trace_driver_rx(handle, frame, length, buffer);
        event.result = ret;
        prv_push(&event);
    }
    else
    {
        ret = onboard_tcp_trace_driver_rx(handle, frame, length, buffer);
    }

    return ret;
}

/**
 * \brief           Observe a selected segment submitted to the station driver.
 * \param[in,out]   netif: SDK interface handle.
 * \param[in,out]   frame: SDK-owned Ethernet data passed through unchanged.
 * \param[in]       length: Readable byte count.
 * \param[in,out]   buffer: Opaque SDK buffer ownership token.
 * \return          Unchanged SDK transmit status.
 */
int32_t onboard_tcp_trace_tx(esp_netif_t* netif, void* frame, uint32_t length, void* buffer)
{
    trace_event_t event = {.time_us = ONBOARD_ZERO};
    int32_t ret = 0;
    bool matched = prv_match_frame(frame, length, TRUE, &event);

    /* Forward the transmit submission and preserve its result, including errors in the trace. */
    if (matched == TRUE)
    {
        ret = onboard_tcp_trace_driver_tx(netif, frame, length, buffer);
        event.result = ret;
        prv_push(&event);
    }
    else
    {
        ret = onboard_tcp_trace_driver_tx(netif, frame, length, buffer);
    }

    return ret;
}

#if defined(CONFIG_ONBOARD_LWIP_TRACE) /* Record only the selected listener and client. */
/**
 * \brief           Observe the capture send queue synchronously on the lwIP core.
 * \param[in]       kind: ACK, periodic timer or retransmission event.
 * \param[in]       pcb: Live capture connection exclusively owned by lwIP.
 * \param[in]       ack: Raw peer ACK for an input event, otherwise zero.
 */
void onboard_tcp_trace_send_queue(uint8_t kind, const struct tcp_pcb* pcb, uint32_t ack)
{
    trace_queue_t item = {.time_us = (uint64_t)esp_timer_get_time()};

    /* Only the lwIP core updates the ACK sampling clock. */
    if ((kind != ONBOARD_TRACE_STREAM_ACK) || (item.time_us >= trace_next_ack))
    {
        if (kind == ONBOARD_TRACE_STREAM_ACK)
        {
            trace_next_ack = item.time_us + TRACE_ACK_PERIOD_US;
        }

        /* Copy queue heads while their owning TCP/IP context is still active. */
        item.kind = kind;
        item.port = pcb->remote_port;
        item.state = (uint8_t)pcb->state;
        item.ack = ack;
        item.last_ack = pcb->lastack;
        item.next = pcb->snd_nxt;
        item.unsent = (pcb->unsent != NULL) ? lwip_ntohl(pcb->unsent->tcphdr->seqno) : ONBOARD_ZERO;
        item.unacked = (pcb->unacked != NULL) ? lwip_ntohl(pcb->unacked->tcphdr->seqno) : ONBOARD_ZERO;
        item.space = pcb->snd_buf;
        item.window = pcb->snd_wnd;
        item.congestion = pcb->cwnd;
        item.elapsed = pcb->rtime;
        item.timeout = pcb->rto;
        item.queued = pcb->snd_queuelen;
        item.retries = pcb->nrtx;

        /* Keep formatting and serial writes off the TCP/IP core. */
        portENTER_CRITICAL(&trace_guard);
        if ((trace_queue_head - trace_queue_tail) < TRACE_QUEUE_SNAPSHOTS)
        {
            trace_queue[trace_queue_head % TRACE_QUEUE_SNAPSHOTS] = item;
            ++trace_queue_head;
        }
        else
        {
            ++trace_queue_drops;
        }
        portEXIT_CRITICAL(&trace_guard);
    }
}

/**
 * \brief           Store an observation without writing to the UART in lwIP context.
 * \param[in]       stage: Decision point in the instrumented SDK source.
 * \param[in]       peer: Client IPv4 address in host byte order.
 * \param[in]       local: Station IPv4 address in host byte order.
 * \param[in]       seq: Initial client TCP sequence number.
 * \param[in]       result: SDK outcome at the decision point.
 * \param[in]       port: Client TCP port.
 * \param[in]       pending: Current listener backlog occupancy.
 * \param[in]       backlog: Configured listener backlog capacity.
 */
void onboard_tcp_trace_lwip(onboard_lwip_trace_stage_t stage, uint32_t peer, uint32_t local, uint32_t seq,
                            int32_t result, uint16_t port, uint8_t pending, uint8_t backlog)
{
    trace_event_t event = {
        .seq = seq,
        .result = result,
        .port = port,
        .stage = (uint8_t)stage,
        .pending = pending,
        .backlog = backlog,
    };

    /* Track only the same endpoints as the Ethernet and driver captures. */
    if ((peer == TRACE_PC_ADDR) && (local == TRACE_ESP_ADDR))
    {
        event.time_us = (uint64_t)esp_timer_get_time();
        prv_push(&event);
    }
}
#endif /* defined(CONFIG_ONBOARD_LWIP_TRACE) */

/** \brief Emit a bounded number of selected frames from service context. */
void onboard_tcp_trace_drain(void)
{
    trace_event_t event = {.time_us = ONBOARD_ZERO};
    uint32_t count = ONBOARD_ZERO;

#if defined(CONFIG_ONBOARD_LWIP_TRACE) /* Keep the queue trace drain bounded separately. */
    prv_emit_queue();
#endif /* defined(CONFIG_ONBOARD_LWIP_TRACE) */
    /* Bound console work and keep the UART outside the queue lock. */
    for (count = ONBOARD_ZERO; (count < TRACE_DRAIN_LIMIT) && (prv_pop(&event) == TRUE); ++count)
    {
#if defined(CONFIG_ONBOARD_LWIP_TRACE) /* Format listener observations separately. */
        if (event.stage != ONBOARD_LWIP_TRACE_NONE)
        {
            ESP_LOGW("lwip_trace",
                     "us=%" PRIu64 " port=%" PRIu32 " seq=%" PRIu32 " stage=%" PRIu32 " pending=%" PRIu32
                     " backlog=%" PRIu32 " ret=%" PRId32,
                     event.time_us, (uint32_t)event.port, event.seq, (uint32_t)event.stage, (uint32_t)event.pending,
                     (uint32_t)event.backlog, event.result);
            continue;
        }
#endif /* defined(CONFIG_ONBOARD_LWIP_TRACE) */
        /* Bound serial bandwidth while retaining raw sequence and acknowledgment keys. */
        if (event.capture_stream == TRUE)
        {
            (void)printf("T8%" PRIu32 " %" PRIx64 " %" PRIx32 " %" PRIx32 " %" PRIx32 " %" PRIx32
                         " %" PRIx32 " %" PRId32 "\n",
                         (event.outgoing == TRUE) ? ONBOARD_ONE : ONBOARD_ZERO, event.time_us, (uint32_t)event.port,
                         event.seq, event.ack, (uint32_t)event.flags, (uint32_t)event.payload, event.result);
        }
        else
        {
            ESP_LOGW("tcp_trace",
                     "us=%" PRIu64 " tx=%" PRIu32 " port=%" PRIu32 " seq=%" PRIu32 " ack=%" PRIu32 " flags=%" PRIu32
                     " ret=%" PRId32,
                     event.time_us, (event.outgoing == TRUE) ? ONBOARD_ONE : ONBOARD_ZERO, (uint32_t)event.port,
                     event.seq, event.ack, (uint32_t)event.flags, event.result);
        }
    }
}

/** \brief Report queue drops and totals beside the station diagnostic. */
void onboard_tcp_trace_health(void)
{
    uint32_t head = ONBOARD_ZERO;
    uint32_t tail = ONBOARD_ZERO;
    uint32_t dropped = ONBOARD_ZERO;
#if defined(CONFIG_ONBOARD_LWIP_TRACE) /* Report gaps in internal queue observations. */
    uint32_t queue_drops = ONBOARD_ZERO;
#endif /* defined(CONFIG_ONBOARD_LWIP_TRACE) */

    /* Snapshot the counters together, then report outside the critical section. */
    portENTER_CRITICAL(&trace_guard);
    head = trace_head;
    tail = trace_tail;
    dropped = trace_dropped;
#if defined(CONFIG_ONBOARD_LWIP_TRACE) /* Read the drop count under the same queue lock. */
    queue_drops = trace_queue_drops;
#endif /* defined(CONFIG_ONBOARD_LWIP_TRACE) */
    portEXIT_CRITICAL(&trace_guard);
    ESP_LOGW("tcp_trace", "queued=%" PRIu32 " drained=%" PRIu32 " dropped=%" PRIu32, head, tail, dropped);
#if defined(CONFIG_ONBOARD_LWIP_TRACE) /* Distinguish the lwIP queue from the driver trace. */
    ESP_LOGW("lwip_queue", "dropped=%" PRIu32, queue_drops);
#endif /* defined(CONFIG_ONBOARD_LWIP_TRACE) */
}

