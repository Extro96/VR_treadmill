#include "treadmill/config_link.hpp"

#include <cstring>

#if defined(_WIN32)
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace treadmill::config {
namespace {

#if defined(_WIN32)
using NativeSocket = SOCKET;
const NativeSocket kInvalid = INVALID_SOCKET;
#else
using NativeSocket = int;
const NativeSocket kInvalid = -1;
#endif

NativeSocket native(std::uintptr_t s) noexcept { return static_cast<NativeSocket>(s); }
std::uintptr_t stored(NativeSocket s) noexcept { return static_cast<std::uintptr_t>(s); }
const std::uintptr_t kNoSocket = ~static_cast<std::uintptr_t>(0);

void close_native(NativeSocket s) noexcept {
#if defined(_WIN32)
    (void)::closesocket(s);
#else
    (void)::close(s);
#endif
}

bool would_block() noexcept {
#if defined(_WIN32)
    const int e = ::WSAGetLastError();
    return e == WSAEWOULDBLOCK || e == WSAEINPROGRESS;
#else
    return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINPROGRESS || errno == EINTR;
#endif
}

bool set_nonblocking(NativeSocket s) noexcept {
#if defined(_WIN32)
    u_long on = 1;
    return ::ioctlsocket(s, FIONBIO, &on) == 0;
#else
    const int flags = ::fcntl(s, F_GETFL, 0);
    return flags >= 0 && ::fcntl(s, F_SETFL, flags | O_NONBLOCK) == 0;
#endif
}

// 0: still connecting, 1: connected, -1: failed. Zero-timeout select, never blocks.
int poll_connect(NativeSocket s) noexcept {
    fd_set writable;
    fd_set failed;
    FD_ZERO(&writable);
    FD_ZERO(&failed);
    FD_SET(s, &writable);
    FD_SET(s, &failed);
    timeval zero{};
#if defined(_WIN32)
    const int ready = ::select(0, nullptr, &writable, &failed, &zero);
#else
    const int ready = ::select(s + 1, nullptr, &writable, &failed, &zero);
#endif
    if (ready < 0) return -1;
    if (ready == 0) return 0;
    if (FD_ISSET(s, &failed)) return -1;
    int error = 0;
#if defined(_WIN32)
    int len = sizeof(error);
    if (::getsockopt(s, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&error), &len) != 0) return -1;
#else
    socklen_t len = sizeof(error);
    if (::getsockopt(s, SOL_SOCKET, SO_ERROR, &error, &len) != 0) return -1;
#endif
    return error == 0 ? 1 : -1;
}

} // namespace

ConfigLink::~ConfigLink() {
    close();
}

void ConfigLink::configure(std::uint32_t host_ipv4, std::uint16_t port) noexcept {
    close();
    host_ipv4_ = host_ipv4;
    port_ = port;
}

void ConfigLink::close_socket() noexcept {
    if (socket_ != kNoSocket) {
        close_native(native(socket_));
        socket_ = kNoSocket;
    }
    state_ = State::Idle;
    assembler_.clear();
}

void ConfigLink::close() noexcept {
    close_socket();
    schedule_.disarm();
    have_session_ = false;
#if defined(_WIN32)
    if (wsa_started_) {
        (void)::WSACleanup();
        wsa_started_ = false;
    }
#endif
}

void ConfigLink::drop(std::uint64_t now_us, LinkReport& report) noexcept {
    const bool was_connected = state_ == State::Connected;
    close_socket();
    schedule_.on_failure(now_us);
    if (was_connected) {
        ++stats_.drops;
        report.add(LinkEvent::Disconnected);
    } else {
        ++stats_.connect_failures;
    }
}

void ConfigLink::start_connect(std::uint64_t now_us) noexcept {
#if defined(_WIN32)
    if (!wsa_started_) {
        WSADATA data;
        if (::WSAStartup(MAKEWORD(2, 2), &data) != 0) {
            schedule_.on_failure(now_us);
            ++stats_.connect_failures;
            return;
        }
        wsa_started_ = true;
    }
#endif
    const NativeSocket s = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == kInvalid) {
        schedule_.on_failure(now_us);
        ++stats_.connect_failures;
        return;
    }
    if (!set_nonblocking(s)) {
        close_native(s);
        schedule_.on_failure(now_us);
        ++stats_.connect_failures;
        return;
    }
    int one = 1;
    (void)::setsockopt(s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&one), sizeof(one));
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port_);
    addr.sin_addr.s_addr = host_ipv4_;
    socket_ = stored(s);
    state_ = State::Connecting;
    if (::connect(s, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) != 0 && !would_block()) {
        close_socket();
        schedule_.on_failure(now_us);
        ++stats_.connect_failures;
    }
}

void ConfigLink::check_connecting(const LinkInputs& in, LinkReport& report) noexcept {
    const int r = poll_connect(native(socket_));
    if (r < 0) {
        drop(in.now_us, report);
    } else if (r > 0) {
        state_ = State::Connected;
        schedule_.on_connected();
        ++stats_.connects;
        report.add(LinkEvent::Connected);
    }
}

bool ConfigLink::send_pack(const Ack& ack) noexcept {
    std::uint8_t buf[kPackBytes];
    const std::size_t n = encode_pack(session_, ack, buf, sizeof(buf));
#if defined(_WIN32)
    const long long w = ::send(native(socket_), reinterpret_cast<const char*>(buf), static_cast<int>(n), 0);
#elif defined(MSG_NOSIGNAL)
    const long long w = ::send(native(socket_), buf, n, MSG_NOSIGNAL);
#else
    const long long w = ::send(native(socket_), buf, n, 0);
#endif
    // 24 bytes on an idle socket: a short write means a broken link, never a partial retry.
    if (w != static_cast<long long>(n)) {
        ++stats_.pack_send_errors;
        return false;
    }
    return true;
}

void ConfigLink::receive(const LinkInputs& in, LinkReport& report) noexcept {
    std::uint8_t buf[kMaxMessageBytes];
    for (int round = 0; round < 4 && state_ == State::Connected; ++round) {
#if defined(_WIN32)
        const int r = ::recv(native(socket_), reinterpret_cast<char*>(buf), static_cast<int>(sizeof(buf)), 0);
#else
        const ssize_t r = ::recv(native(socket_), buf, sizeof(buf), 0);
#endif
        if (r == 0 || (r < 0 && !would_block())) {
            drop(in.now_us, report); // peer closed (subscription expired, ESP32 reboot) or error
            return;
        }
        if (r < 0) {
            return; // nothing more for now
        }
        if (!assembler_.feed(buf, static_cast<std::size_t>(r))) {
            drop(in.now_us, report);
            return;
        }
        for (;;) {
            std::uint64_t session = 0;
            GameProfile profile;
            const StreamAssembler::Result res = assembler_.next(session, profile);
            if (res == StreamAssembler::Result::NeedMore) break;
            if (res == StreamAssembler::Result::Fatal || session != session_) {
                drop(in.now_us, report); // desynchronised, or a PROF of another boot
                return;
            }
            ++stats_.profiles;
            const Ack ack = applier_.on_profile(session_, profile, in.in_motion);
            report.add(LinkEvent::ProfileAcked, ack);
            if (!send_pack(ack)) {
                drop(in.now_us, report);
                return;
            }
        }
    }
}

void ConfigLink::step(const LinkInputs& in, LinkReport& report) noexcept {
    report.count = 0;
    if (host_ipv4_ == 0) {
        return;
    }
    if (!in.session_known || in.session == 0) {
        if (have_session_) {
            close_socket();
            schedule_.disarm();
            have_session_ = false;
            applier_.reset(0);
            report.add(LinkEvent::SessionReset);
        }
        return;
    }
    if (!have_session_ || in.session != session_) {
        const bool had = have_session_;
        if (state_ == State::Connected) report.add(LinkEvent::Disconnected);
        close_socket();
        have_session_ = true;
        session_ = in.session;
        applier_.reset(session_);
        schedule_.arm(in.now_us); // first valid UD01 of the session: connect now
        if (had) report.add(LinkEvent::SessionReset);
    }
    if (state_ == State::Idle && schedule_.due(in.now_us)) {
        start_connect(in.now_us);
    }
    if (state_ == State::Connecting) {
        check_connecting(in, report);
    }
    if (state_ == State::Connected) {
        receive(in, report);
    }
    // A deferred profile is applied at the first stop, even while disconnected; its second
    // PACK is sent only if the link is up (the ESP32 resends PROF after a reconnection).
    Ack applied{};
    if (applier_.on_motion_state(in.in_motion, applied)) {
        report.add(LinkEvent::DeferredApplied, applied);
        if (state_ == State::Connected && !send_pack(applied)) {
            drop(in.now_us, report);
        }
    }
}

} // namespace treadmill::config
