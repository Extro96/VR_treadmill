// TC01 link, driver side (SWR049, SWR050, D-24, D-27): nonblocking TCP client towards the
// ESP32 (port 8083), reconnection schedule, stream reassembly, apply policy and PACK replies.
//
// The owner calls step() from its own loop (the driver's receiver thread) with the UD01
// session seen by the pipeline and whether the player is moving. step() never blocks:
// connect, send and receive are nonblocking, and each call does bounded work.
//
//   * no UD01 session yet: no connection, no active profile (steamvr.vrsettings applies);
//   * a session appears or changes: the applier forgets the old profile, the link closes and
//     reconnects at once, then after 1 s, 2 s and every 5 s on failure;
//   * each PROF is acknowledged with a PACK (APPLIQUE, DIFFERE_EN_MOUVEMENT, REFUSE_BORNES,
//     SCHEMA_INCONNU); a deferred profile gets its second PACK when it is applied at a stop;
//   * a malformed frame, a PROF of another session or a peer close drops the connection;
//     the last applied profile is kept for the session (a lost TCP link never stops motion).
// This class only carries values: it never enables injection.
#pragma once

#include <cstddef>
#include <cstdint>

#include "treadmill/config_channel.hpp"
#include "treadmill/config_client.hpp"

namespace treadmill::config {

struct LinkInputs {
    std::uint64_t now_us = 0;
    bool session_known = false; // the pipeline holds a confirmed UD01 session
    std::uint64_t session = 0;
    bool in_motion = false;     // D-21 output speed is not zero
};

enum class LinkEvent : std::uint8_t {
    None = 0,
    Connected,
    Disconnected,
    ProfileAcked,   // `ack` holds the verdict sent for a received PROF
    DeferredApplied, // a deferred profile became active at a stop (second PACK sent)
    SessionReset,   // new session: active profile dropped, vrsettings values apply again
};

struct LinkReport {
    // Events of one step, in order (bounded: one step yields at most a few).
    static constexpr std::size_t kMaxEvents = 8;
    LinkEvent events[kMaxEvents]{};
    Ack acks[kMaxEvents]{};
    std::size_t count = 0;
    void add(LinkEvent e, const Ack& a = Ack{}) noexcept {
        if (count < kMaxEvents) {
            events[count] = e;
            acks[count] = a;
            ++count;
        }
    }
};

struct LinkStats {
    std::uint64_t connects = 0;
    std::uint64_t connect_failures = 0;
    std::uint64_t drops = 0;          // established connections lost or closed on error
    std::uint64_t profiles = 0;       // PROF received
    std::uint64_t pack_send_errors = 0;
};

class ConfigLink {
public:
    ConfigLink() noexcept = default;
    ~ConfigLink();
    ConfigLink(const ConfigLink&) = delete;
    ConfigLink& operator=(const ConfigLink&) = delete;

    // host_ipv4 in network byte order (parse_ipv4); port 8083 except in tests.
    void configure(std::uint32_t host_ipv4, std::uint16_t port = kConfigTcpPort) noexcept;

    void step(const LinkInputs& in, LinkReport& report) noexcept;
    void close() noexcept;

    bool connected() const noexcept { return state_ == State::Connected; }
    // Profile in force for the current session (only changes while stopped).
    bool has_active() const noexcept { return applier_.has_active(); }
    const GameProfile& active() const noexcept { return applier_.active(); }
    bool has_pending() const noexcept { return applier_.has_pending(); }
    const LinkStats& stats() const noexcept { return stats_; }

private:
    enum class State : std::uint8_t { Idle, Connecting, Connected };

    void start_connect(std::uint64_t now_us) noexcept;
    void check_connecting(const LinkInputs& in, LinkReport& report) noexcept;
    void receive(const LinkInputs& in, LinkReport& report) noexcept;
    bool send_pack(const Ack& ack) noexcept;
    void drop(std::uint64_t now_us, LinkReport& report) noexcept;
    void close_socket() noexcept;

    std::uint32_t host_ipv4_ = 0;
    std::uint16_t port_ = kConfigTcpPort;
    State state_ = State::Idle;
    std::uintptr_t socket_ = ~static_cast<std::uintptr_t>(0);
    bool wsa_started_ = false;
    bool have_session_ = false;
    std::uint64_t session_ = 0;
    ReconnectSchedule schedule_{};
    StreamAssembler assembler_{};
    ProfileApplier applier_{};
    LinkStats stats_{};
};

} // namespace treadmill::config
