/* TC01 server on TCP 8083 (SWR049). lwIP non-blocking sockets, polled from the existing
 * network service on core 1: no task, no timer, two static 128-byte buffers, no periodic
 * traffic. Uses 2 sockets (listener + client): CONFIG_LWIP_MAX_SOCKETS 8 -> 10. */
#include "config_tcp.h"
#include "config_tcp_server.h"
#include "config_tcp_proto.h"
#include "hub_event.h"
#include "hub_state.h"

#include <errno.h>
#include <fcntl.h>
#include <string.h>

#include "lwip/sockets.h"

static int s_listen = -1;
static int s_client = -1;
static uint64_t s_client_session;
static uint32_t s_generation;   /* nonzero once a profile exists; +1 per write */
static uint32_t s_sent_generation;
static hub_treadmill_profile_t s_profile;
static bool s_has_profile;
static uint8_t s_tx[CONFIG_TCP_BUFFER_BYTES];
static uint8_t s_rx[CONFIG_TCP_BUFFER_BYTES];
static size_t s_rx_len;
static uint32_t s_ack_generation;
static int s_ack_verdict;

static void prv_close_client(void)
{
    if (s_client >= 0) {
        close(s_client);
        s_client = -1;
        s_rx_len = 0u;
        s_sent_generation = 0u;
        hub_state_set_flag(HUB_FLAG_DRIVER, false);
        hub_event_publish(HUB_EVT_DRIVER_DISCONNECTED, 0, 0);
    }
}

int config_tcp_start(void)
{
    if (s_listen >= 0) {
        return 0;
    }
    s_listen = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s_listen < 0) {
        return -1;
    }
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof addr);
    addr.sin_family = AF_INET;
    addr.sin_port = htons(CONFIG_TCP_PORT);
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(s_listen, (struct sockaddr *)&addr, sizeof addr) != 0 || listen(s_listen, 1) != 0) {
        close(s_listen);
        s_listen = -1;
        return -1;
    }
    (void)fcntl(s_listen, F_SETFL, fcntl(s_listen, F_GETFL, 0) | O_NONBLOCK);
    return 0;
}

void config_tcp_stop(void)
{
    prv_close_client();
    if (s_listen >= 0) {
        close(s_listen);
        s_listen = -1;
    }
}

void config_tcp_profile_changed(const hub_treadmill_profile_t *profile)
{
    if (profile == NULL) {
        return;
    }
    s_profile = *profile;
    s_has_profile = true;
    ++s_generation;
    if (s_generation == 0u) {
        s_generation = 1u; /* generation is never zero on the wire */
    }
}

uint32_t config_tcp_generation(void) { return s_has_profile ? s_generation : 0u; }
uint32_t config_tcp_last_ack_generation(void) { return s_ack_generation; }
int config_tcp_last_ack_verdict(void) { return s_ack_verdict; }

static void prv_accept(const config_tcp_inputs_t *in)
{
    struct sockaddr_in peer;
    socklen_t len = sizeof peer;
    const int fd = accept(s_listen, (struct sockaddr *)&peer, &len);
    if (fd < 0) {
        return;
    }
    if (s_client >= 0 || !in->subscribed || peer.sin_addr.s_addr != in->subscriber_ipv4) {
        close(fd); /* one client only, from the US01 subscriber */
        return;
    }
    (void)fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK);
    s_client = fd;
    s_client_session = in->session;
    s_rx_len = 0u;
    s_sent_generation = 0u;
    hub_state_set_flag(HUB_FLAG_DRIVER, true);
    hub_event_publish(HUB_EVT_DRIVER_CONNECTED, 0, 0);
}

static void prv_send_prof_if_needed(void)
{
    if (!s_has_profile || s_sent_generation == s_generation) {
        return;
    }
    const size_t n = config_tcp_encode_prof(s_client_session, s_generation, &s_profile, s_tx, sizeof s_tx);
    if (n == 0u) {
        return;
    }
    /* 48 bytes on an idle socket: a short write means a broken link, never a partial retry. */
    const ssize_t w = send(s_client, s_tx, n, 0);
    if (w == (ssize_t)n) {
        s_sent_generation = s_generation;
    } else if (w >= 0 || (errno != EAGAIN && errno != EWOULDBLOCK)) {
        prv_close_client();
    }
}

static void prv_receive(void)
{
    const ssize_t r = recv(s_client, s_rx + s_rx_len, sizeof s_rx - s_rx_len, 0);
    if (r == 0 || (r < 0 && errno != EAGAIN && errno != EWOULDBLOCK)) {
        prv_close_client();
        return;
    }
    if (r > 0) {
        s_rx_len += (size_t)r;
    }
    while (s_rx_len >= CONFIG_TCP_PACK_BYTES) {
        uint32_t gen = 0u;
        config_tcp_verdict_t verdict = CONFIG_TCP_VERDICT_APPLIED;
        if (config_tcp_decode_pack(s_rx, s_rx_len, s_client_session, &gen, &verdict) != CONFIG_TCP_DECODE_OK) {
            prv_close_client(); /* stream desynchronised: the driver reconnects */
            return;
        }
        s_ack_generation = gen;
        s_ack_verdict = (int)verdict;
        memmove(s_rx, s_rx + CONFIG_TCP_PACK_BYTES, s_rx_len - CONFIG_TCP_PACK_BYTES);
        s_rx_len -= CONFIG_TCP_PACK_BYTES;
    }
}

void config_tcp_poll(const config_tcp_inputs_t *in)
{
    if (in == NULL) {
        return;
    }
    if (!in->station_up) {
        config_tcp_stop();
        return;
    }
    if (s_listen < 0 && config_tcp_start() != 0) {
        return;
    }
    if (s_client >= 0 && (!in->subscribed || in->session != s_client_session)) {
        prv_close_client(); /* subscription expired (3 s) or new boot_id/session */
    }
    prv_accept(in);
    if (s_client >= 0) {
        prv_send_prof_if_needed();
    }
    if (s_client >= 0) {
        prv_receive();
    }
}
