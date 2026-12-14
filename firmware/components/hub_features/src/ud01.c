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

void ud01_slot_publish(ud01_slot_t *slot, const ud01_row_t *row)
{
    unsigned v;
    if (slot == NULL || row == NULL) {
        return;
    }
    v = atomic_load_explicit(&slot->version, memory_order_relaxed);
    atomic_store_explicit(&slot->version, v + 1u, memory_order_relaxed);
    atomic_thread_fence(memory_order_release);
    slot->row = *row;
    atomic_store_explicit(&slot->version, v + 2u, memory_order_release);
}

bool ud01_slot_latest(ud01_slot_t *slot, uint32_t after, ud01_row_t *out)
{
    unsigned before;
    unsigned again;
    ud01_row_t copy;
    if (slot == NULL || out == NULL) {
        return false;
    }
    before = atomic_load_explicit(&slot->version, memory_order_acquire);
    if ((before & 1u) != 0u) {
        return false;
    }
    copy = slot->row;
    atomic_thread_fence(memory_order_acquire);
    again = atomic_load_explicit(&slot->version, memory_order_relaxed);
    if (again != before || copy.sequence == 0u || copy.sequence <= after) {
        return false;
    }
    *out = copy;
    return true;
}
