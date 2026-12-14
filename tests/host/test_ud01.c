/* UD01 encoder and latest-row slot. The golden bytes come from the PC codec
 * (pc/core/src/datagram.cpp encode_datagram) for the same values. */
#include <stdio.h>
#include <string.h>

#include "ud01.h"

static int failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL %d: %s\n", __LINE__, #c); failures++; } } while (0)

static const uint8_t golden[UD01_DATAGRAM_BYTES] = {
    0x55, 0x44, 0x30, 0x31, 0x00, 0x00, 0x00, 0x00, 0x08, 0x07, 0x06, 0x05,
    0x04, 0x03, 0x02, 0x01, 0x44, 0x33, 0x22, 0x11, 0x11, 0x10, 0x0F, 0x0E,
    0x0D, 0x0C, 0x0B, 0x0A, 0x7B, 0x00, 0x00, 0x00, 0xC8, 0x01, 0x00, 0x00,
    0xFF, 0x0F, 0x20, 0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xF9, 0xFF, 0xFF, 0xFF,
    0x02, 0x00, 0x00, 0x00,
};

int main(void)
{
    ud01_row_t row = {
        .sequence = 0x11223344u, .scheduled_us = 0x0A0B0C0D0E0F1011ull, .start_delay_us = 123u,
        .duration_us = 456u, .raw_status = 0x00200FFFu, .native_error = -1, .admission_error = -7, .skipped = 2u,
    };
    uint8_t out[UD01_DATAGRAM_BYTES + 4];
    static ud01_ring_t ring;
    ud01_row_t got;

    CHECK(ud01_encode(0x0102030405060708ull, &row, out, sizeof(out)) == UD01_DATAGRAM_BYTES);
    CHECK(memcmp(out, golden, sizeof(golden)) == 0);
    CHECK(ud01_encode(0u, &row, out, sizeof(out)) == 0u);
    CHECK(ud01_encode(1u, &row, out, UD01_DATAGRAM_BYTES - 1u) == 0u);
    row.raw_status = 0xFF000001u; /* reserved byte never leaks */
    CHECK(ud01_encode(1u, &row, out, sizeof(out)) == UD01_DATAGRAM_BYTES && out[16 + 23] == 0u);

    CHECK(!ud01_ring_next(&ring, 0u, &got)); /* empty */
    for (uint32_t q = 1u; q <= 3u; ++q) {
        row.sequence = q;
        ud01_ring_publish(&ring, &row);
    }
    /* Every unsent row comes out, oldest first. */
    CHECK(ud01_ring_next(&ring, 0u, &got) && got.sequence == 1u);
    CHECK(ud01_ring_next(&ring, 1u, &got) && got.sequence == 2u);
    CHECK(ud01_ring_next(&ring, 2u, &got) && got.sequence == 3u);
    CHECK(!ud01_ring_next(&ring, 3u, &got));
    /* A late reader lapped by the writer restarts at the oldest row still held. */
    for (uint32_t q = 4u; q <= 3u + 2u * UD01_RING_ROWS; ++q) {
        row.sequence = q;
        ud01_ring_publish(&ring, &row);
    }
    CHECK(ud01_ring_next(&ring, 3u, &got) && got.sequence == 3u + UD01_RING_ROWS + 1u);
    CHECK(ud01_ring_next(&ring, 3u + 2u * UD01_RING_ROWS - 1u, &got) && got.sequence == 3u + 2u * UD01_RING_ROWS);

    /* The sender takes the newest row only. */
    CHECK(ud01_ring_latest(&ring, 0u, &got) && got.sequence == 3u + 2u * UD01_RING_ROWS);
    CHECK(!ud01_ring_latest(&ring, 3u + 2u * UD01_RING_ROWS, &got));

    if (failures == 0) {
        puts("ud01: OK");
    }
    return failures != 0;
}
