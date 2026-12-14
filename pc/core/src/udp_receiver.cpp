#include "treadmill/udp_receiver.hpp"

#include <cstring>

#if defined(_WIN32)
#include <winsock2.h>
#include <ws2tcpip.h>
#ifndef SIO_UDP_CONNRESET
#define SIO_UDP_CONNRESET _WSAIOW(IOC_VENDOR, 12)
#endif
#else
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace treadmill {
namespace {

#if defined(_WIN32)
using NativeSocket = SOCKET;
const NativeSocket kInvalidSocket = INVALID_SOCKET;
using AddressLength = int;
#else
using NativeSocket = int;
const NativeSocket kInvalidSocket = -1;
using AddressLength = socklen_t;
#endif

NativeSocket to_native(std::uintptr_t s) noexcept {
    return static_cast<NativeSocket>(s);
}

std::uintptr_t from_native(NativeSocket s) noexcept {
    return static_cast<std::uintptr_t>(s);
}

void close_native(NativeSocket s) noexcept {
#if defined(_WIN32)
    (void)::closesocket(s);
#else
    (void)::close(s);
#endif
}

enum class ReceiveOutcome { Datagram, WouldBlock, Reset, Oversize, Error };

ReceiveOutcome classify_last_error() noexcept {
#if defined(_WIN32)
    const int error = ::WSAGetLastError();
    if (error == WSAEWOULDBLOCK) {
        return ReceiveOutcome::WouldBlock;
    }
    if (error == WSAECONNRESET) {
        return ReceiveOutcome::Reset;
    }
    if (error == WSAEMSGSIZE) {
        return ReceiveOutcome::Oversize;
    }
#else
    if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) {
        return ReceiveOutcome::WouldBlock;
    }
    if (errno == ECONNREFUSED) {
        return ReceiveOutcome::Reset;
    }
#endif
    return ReceiveOutcome::Error;
}

} // namespace

const char* to_string(UdpError error) noexcept {
    switch (error) {
    case UdpError::None:
        return "none";
    case UdpError::Startup:
        return "socket_startup";
    case UdpError::Socket:
        return "socket";
    case UdpError::NonBlocking:
        return "nonblocking";
    case UdpError::Bind:
        return "bind";
    case UdpError::NotOpen:
        return "not_open";
    }
    return "unknown";
}

bool parse_ipv4(const char* text, std::uint32_t& out_network_order) noexcept {
    if (text == nullptr) {
        return false;
    }
    in_addr address{};
    if (::inet_pton(AF_INET, text, &address) != 1) {
        return false;
    }
    std::uint32_t value = 0;
    static_assert(sizeof(value) == sizeof(address), "IPv4 address size");
    std::memcpy(&value, &address, sizeof(value)); // opaque network-order value, not a struct decode
    out_network_order = value;
    return true;
}

UdpReceiver::~UdpReceiver() {
    close();
}

UdpError UdpReceiver::open(const UdpReceiverConfig& config, ClockFn clock) noexcept {
    close();
    if (clock == nullptr) {
        return UdpError::NotOpen;
    }
    config_ = config;
    clock_ = clock;
    stats_ = UdpStats{};
#if defined(_WIN32)
    WSADATA data{};
    if (::WSAStartup(MAKEWORD(2, 2), &data) != 0) {
        return UdpError::Startup;
    }
    wsa_started_ = true;
#endif
    const NativeSocket s = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == kInvalidSocket) {
        close();
        return UdpError::Socket;
    }
    socket_ = from_native(s);
    open_ = true;

#if defined(_WIN32)
    u_long nonblocking = 1;
    if (::ioctlsocket(s, FIONBIO, &nonblocking) != 0) {
        close();
        return UdpError::NonBlocking;
    }
    // Do not turn ICMP "port unreachable" (ESP32 not listening yet) into recvfrom errors.
    BOOL report_reset = FALSE;
    DWORD returned = 0;
    (void)::WSAIoctl(s, SIO_UDP_CONNRESET, &report_reset, sizeof(report_reset), nullptr, 0, &returned, nullptr,
                     nullptr);
#else
    const int flags = ::fcntl(s, F_GETFL, 0);
    if (flags < 0 || ::fcntl(s, F_SETFL, flags | O_NONBLOCK) != 0) {
        close();
        return UdpError::NonBlocking;
    }
#endif

    sockaddr_in local{};
    local.sin_family = AF_INET;
    local.sin_addr.s_addr = htonl(INADDR_ANY);
    local.sin_port = htons(config_.local_port);
    if (::bind(s, reinterpret_cast<const sockaddr*>(&local), sizeof(local)) != 0) {
        close();
        return UdpError::Bind;
    }
    renew_pending_ = true;
    next_renew_us_ = 0;
    return UdpError::None;
}

void UdpReceiver::close() noexcept {
    if (open_) {
        close_native(to_native(socket_));
        open_ = false;
        socket_ = 0;
    }
#if defined(_WIN32)
    if (wsa_started_) {
        (void)::WSACleanup();
        wsa_started_ = false;
    }
#endif
}

void UdpReceiver::renew_if_due(std::uint64_t now_us) noexcept {
    if (!renew_pending_ && now_us < next_renew_us_) {
        return;
    }
    sockaddr_in device{};
    device.sin_family = AF_INET;
    device.sin_addr.s_addr = config_.host_ipv4;
    device.sin_port = htons(config_.device_port);
    const auto sent = ::sendto(to_native(socket_), reinterpret_cast<const char*>(kSubscription),
                               static_cast<int>(kSubscriptionBytes), 0, reinterpret_cast<const sockaddr*>(&device),
                               sizeof(device));
    if (static_cast<long long>(sent) == static_cast<long long>(kSubscriptionBytes)) {
        ++stats_.subscriptions_sent;
    } else {
        ++stats_.subscription_errors;
    }
    // A failed send is retried at the next period, never in a tight loop.
    renew_pending_ = false;
    next_renew_us_ = now_us + config_.renew_us;
}

bool UdpReceiver::wait_readable(std::uint32_t timeout_us) noexcept {
    if (!open_) {
        return false;
    }
    const NativeSocket s = to_native(socket_);
    fd_set readable;
    FD_ZERO(&readable);
    FD_SET(s, &readable);
    timeval timeout{};
    timeout.tv_sec = static_cast<long>(timeout_us / 1000000u);
    timeout.tv_usec = static_cast<long>(timeout_us % 1000000u);
#if defined(_WIN32)
    const int ready = ::select(0, &readable, nullptr, nullptr, &timeout);
#else
    const int ready = ::select(s + 1, &readable, nullptr, nullptr, &timeout);
#endif
    return ready > 0;
}

std::uint32_t UdpReceiver::poll(DatagramSink sink, void* context) noexcept {
    if (!open_ || sink == nullptr) {
        return 0;
    }
    renew_if_due(clock_());

    std::uint32_t delivered = 0;
    for (std::uint32_t i = 0; i < config_.max_datagrams_per_poll; ++i) {
        sockaddr_in source{};
        AddressLength source_length = sizeof(source);
        const auto received = ::recvfrom(to_native(socket_), reinterpret_cast<char*>(buffer_),
                                         static_cast<int>(kBufferBytes), 0, reinterpret_cast<sockaddr*>(&source),
                                         &source_length);
        const std::uint64_t arrival_us = clock_();
        if (received < 0) {
            const ReceiveOutcome outcome = classify_last_error();
            if (outcome == ReceiveOutcome::WouldBlock) {
                break;
            }
            if (outcome == ReceiveOutcome::Reset) {
                ++stats_.connection_resets;
            } else if (outcome == ReceiveOutcome::Oversize) {
                ++stats_.oversize;
            } else {
                ++stats_.receive_errors;
                break;
            }
            continue;
        }
        if (source.sin_family != AF_INET || source.sin_addr.s_addr != config_.host_ipv4 ||
            source.sin_port != htons(config_.device_port)) {
            ++stats_.foreign_source;
            continue;
        }
        if (static_cast<std::size_t>(received) >= kBufferBytes) {
            ++stats_.oversize;
        }
        ++stats_.received;
        ++delivered;
        sink(context, buffer_, static_cast<std::size_t>(received), arrival_us);
    }
    return delivered;
}

} // namespace treadmill
