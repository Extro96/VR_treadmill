#include "ud01.h"

#include <string.h>

static void put_u32(uint8_t *b, uint32_t v)
{
    b[0] = (uint8_t)v;
    b[1] = (uint8_t)(v >> 8);
    b[2] = (uint8_t)(v >> 16);
    b[3] = (uint8_t)(v >> 24);
}

static void put_u64(uint8_t *b, uint64_t v)
{
    put_u32(b, (uint32_t)v);
    put_u32(b + 4, (uint32_t)(v >> 32));
}

size_t ud01_encode(uint64_t session, const ud01_row_t *row, uint8_t *out, size_t capacity)
{
    uint8_t *r;
    if (row == NULL || out == NULL || capacity < UD01_DATAGRAM_BYTES || session == 0u || row->sequence == 0u) {
        return 0u;
    }
    memcpy(out, "UD01", 4u);
    put_u32(out + 4, 0u);
    put_u64(out + 8, session);
    r = out + UD01_HEADER_BYTES;
    put_u32(r + 0, row->sequence);
    put_u64(r + 4, row->scheduled_us);
    put_u32(r + 12, row->start_delay_us);
    put_u32(r + 16, row->duration_us);
    put_u32(r + 20, row->raw_status & 0x00FFFFFFu); /* reserved byte stays 0 */
    put_u32(r + 24, (uint32_t)row->native_error);
    put_u32(r + 28, (uint32_t)row->admission_error);
    put_u32(r + 32, row->skipped);
    return UD01_DATAGRAM_BYTES;
}

void ud01_ring_publish(ud01_ring_t *ring, const ud01_row_t *row)
{
    ud01_entry_t *e;
    if (ring == NULL || row == NULL || row->sequence == 0u) {
        return;
    }
    e = &ring->entries[row->sequence % UD01_RING_ROWS];
    atomic_store_explicit(&e->sequence, 0u, memory_order_relaxed);
    atomic_thread_fence(memory_order_release);
    e->row = *row;
    atomic_store_explicit(&e->sequence, row->sequence, memory_order_release);
    atomic_store_explicit(&ring->newest, row->sequence, memory_order_release);
}

bool ud01_ring_next(ud01_ring_t *ring, uint32_t after, ud01_row_t *out)
{
    uint32_t newest;
    uint32_t want;
    if (ring == NULL || out == NULL) {
        return false;
    }
    newest = atomic_load_explicit(&ring->newest, memory_order_acquire);
    if (newest == 0u || newest == after) {
        return false;
    }
    want = after + 1u;
    /* Older rows are already overwritten: start at the oldest one still held. */
    if ((uint32_t)(newest - want) >= UD01_RING_ROWS) {
        want = newest - UD01_RING_ROWS + 1u;
    }
    for (; (uint32_t)(newest - want) < UD01_RING_ROWS; ++want) {
        ud01_entry_t *e = &ring->entries[want % UD01_RING_ROWS];
        ud01_row_t copy;
        if (atomic_load_explicit(&e->sequence, memory_order_acquire) != want) {
            continue; /* lapped while we looked: the next one is newer */
        }
        copy = e->row;
        atomic_thread_fence(memory_order_acquire);
        if (atomic_load_explicit(&e->sequence, memory_order_relaxed) == want) {
            *out = copy;
            return true;
        }
        if (want == newest) {
            break;
        }
    }
    return false;
}

bool ud01_ring_latest(ud01_ring_t *ring, uint32_t after, ud01_row_t *out)
{
    uint32_t newest;
    if (ring == NULL || out == NULL) {
        return false;
    }
    newest = atomic_load_explicit(&ring->newest, memory_order_acquire);
    if (newest == 0u || newest == after) {
        return false;
    }
    /* The newest entry, or the one before it if the writer is mid-update. */
    return ud01_ring_next(ring, (newest > 1u) ? newest - 1u : 0u, out) ||
           ud01_ring_next(ring, (newest > 2u) ? newest - 2u : 0u, out);
}
