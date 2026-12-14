/* UD01 live stream (D-21): one 52-byte datagram per acquisition slot on UDP
 * 8082, sent to the single US01 subscriber (lease 3 s). Byte layout mirrors
 * pc/core/src/datagram.cpp, little-endian:
 *   header  [0..3] "UD01"  [4..7] 0  [8..15] session
 *   row     [16] sequence  [20] scheduled_us (u64)  [28] start_delay_us
 *           [32] duration_us  [36] raw_status = angle | STATUS << 16
 *           [40] native_error  [44] admission_error  [48] skipped
 * The encoder and the latest-row slot are pure C11 (host-testable). */
#ifndef UD01_H
#define UD01_H

#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define UD01_PORT 8082u
#define UD01_HEADER_BYTES 16u
#define UD01_ROW_BYTES 36u
#define UD01_DATAGRAM_BYTES (UD01_HEADER_BYTES + UD01_ROW_BYTES)
#define UD01_LEASE_US 3000000u

typedef struct {
    uint32_t sequence;        /* starts at 1, never 0 */
    uint64_t scheduled_us;    /* slot due time */
    uint32_t start_delay_us;  /* read start - scheduled */
    uint32_t duration_us;     /* bus transaction duration */
    uint32_t raw_status;      /* angle (bits 0..15) | STATUS (bits 16..23) */
    int32_t native_error;
    int32_t admission_error;
    uint32_t skipped;         /* slots skipped before this one */
} ud01_row_t;

/* Returns UD01_DATAGRAM_BYTES, or 0 on bad arguments / zero session or sequence. */
size_t ud01_encode(uint64_t session, const ud01_row_t *row, uint8_t *out, size_t capacity);

/* Single-writer, single-reader ring of the last rows: the acquisition task
 * publishes every slot, the service task sends every row it has not sent
 * yet. A late service (serial console, HTTP) no longer loses rows as long
 * as it catches up within UD01_RING_ROWS periods (160 ms at 100 Hz). Each
 * entry is a seqlock keyed by the row sequence, so a lapped entry is
 * detected and counted instead of being sent torn. */
#define UD01_RING_ROWS 16u

typedef struct {
    atomic_uint sequence; /* 0 while written, row.sequence once complete */
    ud01_row_t row;
} ud01_entry_t;

typedef struct {
    ud01_entry_t entries[UD01_RING_ROWS];
    atomic_uint newest; /* last complete sequence, 0 before the first row */
} ud01_ring_t;

void ud01_ring_publish(ud01_ring_t *ring, const ud01_row_t *row);
/* Copies the oldest complete row with sequence > after. false when none. */
bool ud01_ring_next(ud01_ring_t *ring, uint32_t after, ud01_row_t *out);

/* Sender counters for GET /api/live. */
typedef struct {
    uint32_t sent;          /* datagrams accepted by sendto */
    uint32_t skipped;       /* sequences never sent while subscribed (ring lapped) */
    uint32_t send_failures; /* sendto errors (no buffer, ...) */
} udp_stream_stats_t;

/* Target service (udp_stream.c), polled from the service task. */
int udp_stream_start(uint64_t session);
void udp_stream_poll(uint64_t now_us, ud01_ring_t *ring);
void udp_stream_stats(udp_stream_stats_t *out);
void udp_stream_stop(void);
/* Current US01 subscriber (network order) for the TC01 channel. */
bool udp_stream_subscriber(uint32_t *ipv4);

#ifdef __cplusplus
}
#endif

#endif
