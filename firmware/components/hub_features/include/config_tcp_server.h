/* TC01 server state, polled from the existing network service (no new task, SWR049).
 * One client only, from the current US01 subscriber, station mode only. */
#ifndef CONFIG_TCP_SERVER_H
#define CONFIG_TCP_SERVER_H

#include <stdbool.h>
#include <stdint.h>

#include "hub_profile.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    bool station_up;          /* station has an IPv4 address (never in AP_SETUP) */
    bool subscribed;          /* US01 subscription alive (expires after 3 s) */
    uint32_t subscriber_ipv4; /* network order, address of the current US01 subscriber */
    uint64_t session;         /* current UD01 session (changes with boot_id) */
} config_tcp_inputs_t;

/* Called from the network service loop; non-blocking. Accepts, sends PROF on accept and
 * on each new generation, reads PACK, and closes when the subscription expires, the
 * session changes, or the peer is not the subscriber. */
void config_tcp_poll(const config_tcp_inputs_t *in);

/* Takes the stored profile (at start and after each saved write): generation += 1, and the
 * new PROF is pushed to the connected driver at the next poll. */
void config_tcp_profile_changed(const hub_treadmill_profile_t *profile);

/* Generation offered to the driver (0 before the first profile), for the hub page. */
uint32_t config_tcp_generation(void);

/* Last PACK received (0 when none) for the hub page. */
uint32_t config_tcp_last_ack_generation(void);
int config_tcp_last_ack_verdict(void);

#ifdef __cplusplus
}
#endif

#endif
