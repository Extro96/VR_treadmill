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

/* Single-writer, single-reader latest row (seqlock): the acquisition task
 * publishes, the service task copies the newest row without blocking. */
typedef struct {
    atomic_uint version; /* odd while writing */
    ud01_row_t row;
} ud01_slot_t;

void ud01_slot_publish(ud01_slot_t *slot, const ud01_row_t *row);
/* Copies the newest row if its sequence is > after; false if none or torn. */
bool ud01_slot_latest(ud01_slot_t *slot, uint32_t after, ud01_row_t *out);

/* Target service (udp_stream.c), polled from the service task. */
int udp_stream_start(uint64_t session);
void udp_stream_poll(uint64_t now_us, ud01_slot_t *slot);
void udp_stream_stop(void);
/* Current US01 subscriber (network order) for the TC01 channel. */
bool udp_stream_subscriber(uint32_t *ipv4);

#ifdef __cplusplus
}
#endif

#endif
