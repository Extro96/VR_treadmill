// Nonblocking UDP receiver for the UD01 stream (Winsock on Windows, BSD sockets elsewhere).
//
// The same socket sends the "US01" subscription to <host>:8082 and receives the datagrams.
// The ESP32 forgets a subscriber after 3 s of silence, so the subscription is renewed every
// renew_us (1 s). Only datagrams whose source is exactly <host>:<device_port> are delivered.
// Each poll() drains at most max_datagrams_per_poll datagrams (bounded work per call).
#pragma once

#include <cstddef>
#include <cstdint>

#include "treadmill/clock.hpp"
#include "treadmill/datagram.hpp"

namespace treadmill {

struct UdpReceiverConfig {
    std::uint32_t host_ipv4 = 0;             // network byte order, from parse_ipv4()
    std::uint16_t device_port = kDeviceUdpPort;
    std::uint16_t local_port = 0;            // 0 = ephemeral
    std::uint64_t renew_us = 1000000;        // D-21: renew every second
    std::uint32_t max_datagrams_per_poll = 64;
};

enum class UdpError : std::uint8_t {
    None = 0,
    Startup,     // WSAStartup failed
    Socket,
    NonBlocking,
    Bind,
    NotOpen,
};

const char* to_string(UdpError error) noexcept;

struct UdpStats {
    std::uint64_t subscriptions_sent = 0;
    std::uint64_t subscription_errors = 0;
    std::uint64_t received = 0;            // delivered to the sink
    std::uint64_t foreign_source = 0;      // dropped: not from host:device_port
    std::uint64_t receive_errors = 0;      // other than "would block"
    std::uint64_t connection_resets = 0;   // ICMP port unreachable reported by the stack
    std::uint64_t oversize = 0;            // truncated datagrams (delivered with their size)
};

// Called once per datagram with the PC arrival time taken right after recvfrom returned.
using DatagramSink = void (*)(void* context, const std::uint8_t* data, std::size_t size,
                              std::uint64_t arrival_us);

// Parses a dotted IPv4 literal ("192.168.1.20"). No DNS lookup is performed.
bool parse_ipv4(const char* text, std::uint32_t& out_network_order) noexcept;

class UdpReceiver {
public:
    UdpReceiver() noexcept = default;
    ~UdpReceiver();
    UdpReceiver(const UdpReceiver&) = delete;
    UdpReceiver& operator=(const UdpReceiver&) = delete;

    UdpError open(const UdpReceiverConfig& config, ClockFn clock) noexcept;
    void close() noexcept;
    bool is_open() const noexcept { return open_; }

    // Blocks at most timeout_us waiting for a datagram (select). Returns true if readable.
    bool wait_readable(std::uint32_t timeout_us) noexcept;

    // Sends the subscription if due, then drains up to max_datagrams_per_poll datagrams.
    // Returns the number of datagrams delivered to the sink.
    std::uint32_t poll(DatagramSink sink, void* context) noexcept;

    const UdpStats& stats() const noexcept { return stats_; }

private:
    void renew_if_due(std::uint64_t now_us) noexcept;

    static constexpr std::size_t kBufferBytes = 512; // > kDatagramBytes: oversize is detected
    UdpReceiverConfig config_{};
    UdpStats stats_{};
    ClockFn clock_ = nullptr;
    std::uint64_t next_renew_us_ = 0;
    std::uintptr_t socket_ = 0;
    bool open_ = false;
    [[maybe_unused]] bool wsa_started_ = false; // used on Windows only
    bool renew_pending_ = true;
    std::uint8_t buffer_[kBufferBytes] = {};
};

} // namespace treadmill
