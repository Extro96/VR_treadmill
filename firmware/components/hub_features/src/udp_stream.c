/* UD01 stream on UDP 8082 for the hub profile, ported from the proven
 * testbench/as5600_onboard/main/onboard_udp.c: one nonblocking socket, one
 * US01 subscriber with a 3 s lease, newest row only (no backlog). */
#include "ud01.h"

#include <errno.h>
#include <fcntl.h>
#include <string.h>

#include "lwip/sockets.h"

#define UDP_INVALID (-1)
#define UDP_RETRY_US 1000000u
#define UDP_MAX_LAG 2u          /* rows of delay tolerated after the newest */
#define UDP_MAX_AGE_US 50000u  /* older rows are skipped, not sent */

static int s_fd = UDP_INVALID;
static uint64_t s_session;
static uint64_t s_retry_at_us;
static uint64_t s_lease_until_us;
static uint32_t s_cursor;
static struct sockaddr_in s_peer;
static uint8_t s_frame[UD01_DATAGRAM_BYTES];
static udp_stream_stats_t s_stats;
/* Read by the service task (TC01): single words, published after the lease changes. */
static atomic_bool s_sub_active;
static atomic_uint s_sub_ipv4;


static int prv_open(void)
{
    struct sockaddr_in addr = {
        .sin_family = AF_INET,
        .sin_port = htons(UD01_PORT),
        .sin_addr = {.s_addr = htonl(INADDR_ANY)},
    };
    s_fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s_fd < 0) {
        s_fd = UDP_INVALID;
        return -1;
    }
    if (fcntl(s_fd, F_SETFL, O_NONBLOCK) != 0 || bind(s_fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        (void)close(s_fd);
        s_fd = UDP_INVALID;
        return -1;
    }
    return 0;
}

int udp_stream_start(uint64_t session)
{
    s_session = session;
    s_retry_at_us = 0u;
    return 0; /* the socket opens on the first poll, once lwIP is up */
}

static void prv_receive(uint64_t now_us)
{
    struct sockaddr_in peer;
    socklen_t len = sizeof(peer);
    uint8_t cmd[5];
    int n;

    if (s_lease_until_us != 0u && now_us >= s_lease_until_us) {
        s_lease_until_us = 0u;
        s_cursor = 0u;
        atomic_store(&s_sub_active, false);
    }
    /* Drain a few requests per poll; a foreign peer never displaces the active one. */
    for (int i = 0; i < 4; ++i) {
        len = sizeof(peer);
        n = (int)recvfrom(s_fd, cmd, sizeof(cmd), MSG_DONTWAIT, (struct sockaddr *)&peer, &len);
        if (n < 0) {
            break;
        }
        if (n == 4 && len == sizeof(peer) && peer.sin_family == AF_INET && memcmp(cmd, "US01", 4u) == 0 &&
            (s_lease_until_us == 0u ||
             (peer.sin_addr.s_addr == s_peer.sin_addr.s_addr && peer.sin_port == s_peer.sin_port))) {
            s_peer = peer;
            s_lease_until_us = now_us + UD01_LEASE_US;
            atomic_store(&s_sub_ipv4, (unsigned)peer.sin_addr.s_addr);
            atomic_store(&s_sub_active, true);
        }
    }
}

void udp_stream_poll(uint64_t now_us, ud01_ring_t *ring)
{
    ud01_row_t row;
    uint32_t newest;
    uint64_t end_us;
    if (s_session == 0u) {
        return;
    }
    if (s_fd == UDP_INVALID) {
        if (now_us < s_retry_at_us) {
            return;
        }
        if (prv_open() != 0) {
            s_retry_at_us = now_us + UDP_RETRY_US;
            return;
        }
    }
    prv_receive(now_us);
    if (s_lease_until_us == 0u) {
        return;
    }
    newest = atomic_load_explicit(&ring->newest, memory_order_acquire);
    if (newest == 0u || newest == s_cursor) {
        return;
    }
    /* A new lease starts at the newest row. Otherwise tolerate at most
     * UDP_MAX_LAG rows of delay (gap-free speed on the PC); anything older
     * is skipped and counted, never sent as a backlog. */
    if (s_cursor == 0u) {
        s_cursor = newest - 1u; /* may be 0: then row 1 is next */
    } else if (newest - s_cursor > UDP_MAX_LAG + 1u) {
        s_stats.skipped += newest - s_cursor - 1u - UDP_MAX_LAG;
        s_cursor = newest - UDP_MAX_LAG - 1u;
    }
    while (ud01_ring_next(ring, s_cursor, &row)) {
        if (row.sequence - s_cursor > 1u) {
            s_stats.skipped += row.sequence - s_cursor - 1u; /* lapped entries */
        }
        s_cursor = row.sequence;
        end_us = row.scheduled_us + row.start_delay_us + row.duration_us;
        if (now_us > end_us && now_us - end_us > UDP_MAX_AGE_US) {
            s_stats.skipped++; /* too old to be useful: the driver drops > 100 ms */
            continue;
        }
        if (ud01_encode(s_session, &row, s_frame, sizeof(s_frame)) == UD01_DATAGRAM_BYTES) {
            if (sendto(s_fd, s_frame, sizeof(s_frame), MSG_DONTWAIT, (struct sockaddr *)&s_peer, sizeof(s_peer)) ==
                (int)sizeof(s_frame)) {
                s_stats.sent++;
            } else {
                s_stats.send_failures++;
            }
        }
    }
}

void udp_stream_stats(udp_stream_stats_t *out)
{
    if (out != NULL) {
        *out = s_stats; /* service-task counters, read for display only */
    }
}

void udp_stream_stop(void)
{
    if (s_fd != UDP_INVALID) {
        (void)close(s_fd);
        s_fd = UDP_INVALID;
    }
    s_lease_until_us = 0u;
    s_cursor = 0u;
    atomic_store(&s_sub_active, false);
}

bool udp_stream_subscriber(uint32_t *ipv4)
{
    if (!atomic_load(&s_sub_active)) {
        return false;
    }
    if (ipv4 != NULL) {
        *ipv4 = (uint32_t)atomic_load(&s_sub_ipv4);
    }
    return true;
}
