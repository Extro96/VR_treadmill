"""Generate diagnostic copies of the pinned SDK files without editing the SDK."""

import hashlib
from pathlib import Path
import sys


def insert_once(source, anchor, replacement):
    if source.count(anchor) != 1:
        raise ValueError(f"Expected one SDK instrumentation anchor: {anchor!r}")
    return source.replace(anchor, replacement)


def instrument_tcp_input(source):
    include = '#include "lwip/priv/tcp_priv.h"'
    source = insert_once(source, include, include + r'''
#include "onboard_lwip_trace.h"

#if !TCP_LISTEN_BACKLOG /* The bench measures the existing listener backlog. */
#error "Listener backlog instrumentation requires TCP_LISTEN_BACKLOG"
#endif /* !TCP_LISTEN_BACKLOG */

#define ONBOARD_OBSERVE_SYN(stage, src_port, dst_port, seq, result, pending, limit) \
  do { \
    if (((dst_port) == ONBOARD_TRACE_HTTP_PORT) && IP_IS_V4(ip_current_src_addr()) && \
        IP_IS_V4(ip_current_dest_addr())) { \
      onboard_tcp_trace_lwip((stage), lwip_ntohl(ip4_addr_get_u32(ip_2_ip4(ip_current_src_addr()))), \
                            lwip_ntohl(ip4_addr_get_u32(ip_2_ip4(ip_current_dest_addr()))), \
                            (seq), (result), (src_port), (pending), (limit)); \
    } \
  } while (0)

#define ONBOARD_OBSERVE_LISTENER(stage, result) \
  ONBOARD_OBSERVE_SYN((stage), tcphdr->src, tcphdr->dest, seqno, (result), pcb->accepts_pending, pcb->backlog)
''')
    start = source.index("\nstatic void\ntcp_listen_input(")
    end = source.index("\nstatic void\ntcp_timewait_input(", start)
    listener = source[start:end]
    rules = (
        ("if (pcb->accepts_pending >= pcb->backlog) {",
         "if (pcb->accepts_pending >= pcb->backlog) {\n"
         "      ONBOARD_OBSERVE_LISTENER(ONBOARD_LWIP_TRACE_BACKLOG_FULL, ERR_OK);"),
        ("if (npcb == NULL) {\n      err_t err;",
         "if (npcb == NULL) {\n      err_t err;\n"
         "      ONBOARD_OBSERVE_LISTENER(ONBOARD_LWIP_TRACE_PCB_ALLOC_FAILED, ERR_MEM);"),
        ("if (tcp_ext_arg_invoke_callbacks_passive_open(pcb, npcb) != ERR_OK) {",
         "if (tcp_ext_arg_invoke_callbacks_passive_open(pcb, npcb) != ERR_OK) {\n"
         "      ONBOARD_OBSERVE_LISTENER(ONBOARD_LWIP_TRACE_PASSIVE_REJECTED, ERR_ABRT);"),
        ("if (rc != ERR_OK) {\n      tcp_abandon",
         "if (rc != ERR_OK) {\n"
         "      ONBOARD_OBSERVE_LISTENER(ONBOARD_LWIP_TRACE_ENQUEUE_FAILED, rc);\n"
         "      tcp_abandon"),
        ("    tcp_output(npcb);",
         "    rc = tcp_output(npcb);\n"
         "    ONBOARD_OBSERVE_LISTENER(ONBOARD_LWIP_TRACE_OUTPUT, rc);"),
    )
    for anchor, replacement in rules:
        listener = insert_once(listener, anchor, replacement)
    source = source[:start] + listener + source[end:]
    source = insert_once(
        source, "    /* The incoming segment belongs to a connection. */",
        "    if ((flags & (TCP_SYN | TCP_ACK | TCP_RST)) == TCP_SYN) {\n"
        "      ONBOARD_OBSERVE_SYN(ONBOARD_LWIP_TRACE_ACTIVE_MATCH, tcphdr->src, tcphdr->dest,\n"
        "                          seqno, ERR_OK, ONBOARD_TRACE_UNKNOWN, ONBOARD_TRACE_UNKNOWN);\n"
        "    }\n"
        "    /* The incoming segment belongs to a connection. */",
    )
    source = insert_once(
        source, "        err = ERR_OK;\n        /* If the application",
        "        /* Read the surviving PCB only after lwIP has processed the ACK. */\n"
        "        if ((pcb->local_port == ONBOARD_TRACE_STREAM_PORT) && ((flags & TCP_ACK) != 0)) {\n"
        "          onboard_tcp_trace_send_queue(ONBOARD_TRACE_STREAM_ACK, pcb, ackno);\n"
        "        }\n"
        "        err = ERR_OK;\n        /* If the application",
    )
    return insert_once(
        source, "    if (chksum != 0) {",
        "    if (chksum != 0) {\n"
        "      if ((TCPH_FLAGS(tcphdr) & (TCP_SYN | TCP_ACK | TCP_RST)) == TCP_SYN) {\n"
        "        ONBOARD_OBSERVE_SYN(ONBOARD_LWIP_TRACE_CHECKSUM_REJECTED, lwip_ntohs(tcphdr->src),\n"
        "                            lwip_ntohs(tcphdr->dest), lwip_ntohl(tcphdr->seqno), ERR_VAL,\n"
        "                            ONBOARD_TRACE_UNKNOWN, ONBOARD_TRACE_UNKNOWN);\n"
        "      }",
    )


def instrument_accept(source):
    include = '#include "lwip/priv/api_msg.h"'
    source = insert_once(source, include, include + r'''
#include "onboard_lwip_trace.h"

#define ONBOARD_OBSERVE_ACCEPT(stage, result) \
  do { \
    if ((newpcb->local_port == ONBOARD_TRACE_HTTP_PORT) && IP_IS_V4(&newpcb->remote_ip) && \
        IP_IS_V4(&newpcb->local_ip)) { \
      onboard_tcp_trace_lwip((stage), lwip_ntohl(ip4_addr_get_u32(ip_2_ip4(&newpcb->remote_ip))), \
                            lwip_ntohl(ip4_addr_get_u32(ip_2_ip4(&newpcb->local_ip))), \
                            newpcb->rcv_nxt - ONBOARD_TRACE_SYN_SPACE, (result), newpcb->remote_port, \
                            ONBOARD_TRACE_UNKNOWN, ONBOARD_TRACE_UNKNOWN); \
    } \
  } while (0)
''')
    start = source.index("\nstatic err_t\naccept_function(")
    end = source.index("\n}\n#endif /* LWIP_TCP */", start)
    accept = source[start:end]
    for anchor, line in (
        ("  if (newconn == NULL) {", "    ONBOARD_OBSERVE_ACCEPT(ONBOARD_LWIP_TRACE_NETCONN_FAILED, ERR_MEM);"),
        ("  if (sys_mbox_trypost(&conn->acceptmbox, newconn) != ERR_OK) {",
         "    ONBOARD_OBSERVE_ACCEPT(ONBOARD_LWIP_TRACE_ACCEPT_MBOX_FULL, ERR_MEM);"),
        ("  } else {\n    /* Register event with callback */",
         "    ONBOARD_OBSERVE_ACCEPT(ONBOARD_LWIP_TRACE_ACCEPT_POSTED, ERR_OK);"),
    ):
        prefix, separator, suffix = anchor.partition("\n")
        accept = insert_once(accept, anchor, prefix + "\n" + line + separator + suffix)
    return source[:start] + accept + source[end:]


def instrument_tcp_timer(source):
    include = '#include "lwip/priv/tcp_priv.h"'
    source = insert_once(source, include, include + r'''
#include "onboard_lwip_trace.h"
#include "sdkconfig.h"

/* Restrict the lifetime override to this generated bench translation unit. */
#undef TCP_SYN_RCVD_TIMEOUT
#define TCP_SYN_RCVD_TIMEOUT CONFIG_ONBOARD_LWIP_SYN_RCVD_TIMEOUT_MS /* Passive handshake lifetime in milliseconds. */
''')
    start = source.index("\nvoid\ntcp_slowtmr(")
    end = source.index("  /* Steps through all of the TIME-WAIT PCBs.", start)
    timer = source[start:end]
    timer = insert_once(
        timer, "    pcb->last_timer = tcp_timer_ctr;",
        "    pcb->last_timer = tcp_timer_ctr;\n"
        "    if (pcb->local_port == ONBOARD_TRACE_STREAM_PORT) {\n"
        "      onboard_tcp_trace_send_queue(ONBOARD_TRACE_STREAM_TIMER, pcb, 0);\n"
        "    }",
    )
    timer = insert_once(
        timer, "        if (pcb->rtime >= pcb->rto) {",
        "        if (pcb->rtime >= pcb->rto) {\n"
        "          if (pcb->local_port == ONBOARD_TRACE_STREAM_PORT) {\n"
        "            onboard_tcp_trace_send_queue(ONBOARD_TRACE_STREAM_RTO, pcb, 0);\n"
        "          }",
    )
    timer = insert_once(timer,
        "      enum tcp_state last_state;\n      tcp_pcb_purge(pcb);",
        """      enum tcp_state last_state;
      /* Keep the listener identity while the SDK releases its pending slot. */
      const struct tcp_pcb_listen* onboard_listener =
          ((pcb->state == SYN_RCVD) && ((pcb->flags & TF_BACKLOGPEND) == TF_BACKLOGPEND))
              ? pcb->listener : NULL;
      tcp_pcb_purge(pcb);

      /* The purge above releases backlog capacity before the PCB is freed. */
      if ((onboard_listener != NULL) && (pcb->local_port == ONBOARD_TRACE_HTTP_PORT) &&
          IP_IS_V4(&pcb->remote_ip) && IP_IS_V4(&pcb->local_ip)) {
        onboard_tcp_trace_lwip(ONBOARD_LWIP_TRACE_SYN_RCVD_RELEASED,
                              lwip_ntohl(ip4_addr_get_u32(ip_2_ip4(&pcb->remote_ip))),
                              lwip_ntohl(ip4_addr_get_u32(ip_2_ip4(&pcb->local_ip))),
                              pcb->rcv_nxt - ONBOARD_TRACE_SYN_SPACE,
                              ((u32_t)(tcp_ticks - pcb->tmr) > TCP_SYN_RCVD_TIMEOUT / TCP_SLOW_INTERVAL)
                                  ? ERR_TIMEOUT : ERR_ABRT,
                              pcb->remote_port, onboard_listener->accepts_pending, onboard_listener->backlog);
      }""",
    )
    return source[:start] + timer + source[end:]


def main():
    sdk, output = map(Path, sys.argv[1:])
    items = (
        ("core/tcp_in.c", "a6169a86b5cbc244fbc8029333b99bfb7bb81d9644d2f235114c7f2cb0bc3bf5", instrument_tcp_input),
        ("api/api_msg.c", "ac3c486b362318ea265e8b8c07cf74fe571fe4197415fbd7de5b74390f9019ff", instrument_accept),
        ("core/tcp.c", "add731715c74fbcb50f85ce504e32168f93dd66c0d4f8aa42d355227f53fe59d", instrument_tcp_timer),
    )
    output.mkdir(parents=True, exist_ok=True)
    for relative, expected, instrument in items:
        original = (sdk / relative).read_bytes()
        observed = hashlib.sha256(original).hexdigest()
        if observed != expected:
            raise ValueError(f"Unexpected ESP-IDF 6.1.1 source digest for {relative}: {observed}")
        source = original.decode("utf-8").replace("\r\n", "\n")
        result = instrument(source).encode("utf-8")
        target = output / Path(relative).name
        if not target.exists() or target.read_bytes() != result:
            target.write_bytes(result)


if __name__ == "__main__":
    main()
