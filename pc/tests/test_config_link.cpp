// TST038/TST039: TC01 link end to end on loopback sockets. A fake ESP32 (BSD sockets) sends
// PROF frames encoded by the firmware C codec; ConfigLink answers with PACK frames that the
// firmware decoder reads back.
#include <array>
#include <cstdint>
#include <cstring>

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include "test_harness.hpp"
#include "treadmill/config_link.hpp"

extern "C" {
#include "config_tcp_proto.h"
}

using namespace treadmill::config;

namespace {

constexpr std::uint64_t kSession = 0x1122334455667788ull;

struct FakeEsp {
    int listen_fd = -1;
    int client = -1;
    std::uint16_t port = 0;

    bool open() {
        listen_fd = ::socket(AF_INET, SOCK_STREAM, 0);
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        a.sin_port = 0;
        if (::bind(listen_fd, reinterpret_cast<sockaddr*>(&a), sizeof a) != 0) return false;
        if (::listen(listen_fd, 1) != 0) return false;
        socklen_t len = sizeof a;
        ::getsockname(listen_fd, reinterpret_cast<sockaddr*>(&a), &len);
        port = ntohs(a.sin_port);
        ::fcntl(listen_fd, F_SETFL, ::fcntl(listen_fd, F_GETFL, 0) | O_NONBLOCK);
        return true;
    }
    bool accept_client() {
        if (client >= 0) return true;
        client = ::accept(listen_fd, nullptr, nullptr);
        if (client >= 0) ::fcntl(client, F_SETFL, ::fcntl(client, F_GETFL, 0) | O_NONBLOCK);
        return client >= 0;
    }
    bool send_prof(std::uint64_t session, std::uint32_t gen, const hub_treadmill_profile_t& p) {
        std::array<std::uint8_t, CONFIG_TCP_BUFFER_BYTES> b{};
        const std::size_t n = config_tcp_encode_prof(session, gen, &p, b.data(), b.size());
        return n != 0 && ::send(client, b.data(), n, 0) == static_cast<ssize_t>(n);
    }
    // Reads one PACK if available: returns true and fills gen/verdict.
    bool read_pack(std::uint32_t& gen, config_tcp_verdict_t& verdict) {
        std::array<std::uint8_t, CONFIG_TCP_PACK_BYTES> b{};
        const ssize_t r = ::recv(client, b.data(), b.size(), MSG_WAITALL);
        if (r != static_cast<ssize_t>(b.size())) return false;
        return config_tcp_decode_pack(b.data(), b.size(), kSession, &gen, &verdict) == CONFIG_TCP_DECODE_OK;
    }
    void close_client() {
        if (client >= 0) ::close(client);
        client = -1;
    }
    ~FakeEsp() {
        close_client();
        if (listen_fd >= 0) ::close(listen_fd);
    }
};

hub_treadmill_profile_t bench_profile() {
    hub_settings_t s;
    hub_settings_defaults(&s);
    s.treadmill.sprint_enabled = true;
    return s.treadmill;
}

// Steps the link until `pred` holds or the step budget runs out (each step sleeps 1 ms).
template <typename Pred>
bool run_until(ConfigLink& link, LinkInputs& in, LinkReport& rep, FakeEsp* esp, Pred pred, int steps = 500) {
    for (int i = 0; i < steps; ++i) {
        in.now_us += 1000;
        link.step(in, rep);
        if (esp != nullptr) esp->accept_client();
        if (pred()) return true;
        ::usleep(1000);
    }
    return false;
}

bool has_event(const LinkReport& r, LinkEvent e, Ack* ack = nullptr) {
    for (std::size_t i = 0; i < r.count; ++i)
        if (r.events[i] == e) {
            if (ack != nullptr) *ack = r.acks[i];
            return true;
        }
    return false;
}

void test_no_session_no_connection() {
    FakeEsp esp;
    CHECK(esp.open());
    ConfigLink link;
    link.configure(htonl(INADDR_LOOPBACK), esp.port);
    LinkInputs in;
    LinkReport rep;
    CHECK(!run_until(link, in, rep, &esp, [&] { return esp.client >= 0; }, 50));
    CHECK(!link.connected() && !link.has_active());
}

void test_profile_applied_when_stopped_and_deferred_in_motion() {
    FakeEsp esp;
    CHECK(esp.open());
    ConfigLink link;
    link.configure(htonl(INADDR_LOOPBACK), esp.port);
    LinkInputs in;
    in.session_known = true;
    in.session = kSession;
    LinkReport rep;
    CHECK(run_until(link, in, rep, &esp, [&] { return link.connected() && esp.client >= 0; }));

    // Stopped: applied at once, PACK APPLIQUE.
    hub_treadmill_profile_t p = bench_profile();
    CHECK(esp.send_prof(kSession, 1, p));
    Ack ack{};
    CHECK(run_until(link, in, rep, nullptr, [&] { return has_event(rep, LinkEvent::ProfileAcked, &ack); }));
    CHECK(ack.verdict == Verdict::Applied && ack.generation == 1);
    std::uint32_t gen = 0;
    config_tcp_verdict_t verdict = CONFIG_TCP_VERDICT_REJECTED_BOUNDS;
    CHECK(esp.read_pack(gen, verdict));
    CHECK(gen == 1 && verdict == CONFIG_TCP_VERDICT_APPLIED);
    CHECK(link.has_active());
    CHECK_EQ(link.active().stick_full_scale_mdeg_per_s, 120'000);
    CHECK_EQ(link.active().sprint_threshold_mdeg_per_s, 110'000);

    // Moving: deferred, the active profile does not change until the stop.
    in.in_motion = true;
    p.walk_speed_dps = 90;
    CHECK(esp.send_prof(kSession, 2, p));
    CHECK(run_until(link, in, rep, nullptr, [&] { return has_event(rep, LinkEvent::ProfileAcked, &ack); }));
    CHECK(ack.verdict == Verdict::DeferredInMotion && ack.generation == 2);
    CHECK(esp.read_pack(gen, verdict));
    CHECK(gen == 2 && verdict == CONFIG_TCP_VERDICT_DEFERRED);
    CHECK_EQ(link.active().generation, 1);
    CHECK(link.has_pending());
    in.in_motion = false;
    CHECK(run_until(link, in, rep, nullptr, [&] { return has_event(rep, LinkEvent::DeferredApplied, &ack); }));
    CHECK(ack.generation == 2 && ack.verdict == Verdict::Applied);
    CHECK(esp.read_pack(gen, verdict));
    CHECK(gen == 2 && verdict == CONFIG_TCP_VERDICT_APPLIED);
    CHECK_EQ(link.active().stick_full_scale_mdeg_per_s, 108'000);
}

void test_reconnects_and_session_reset() {
    FakeEsp esp;
    CHECK(esp.open());
    ConfigLink link;
    link.configure(htonl(INADDR_LOOPBACK), esp.port);
    LinkInputs in;
    in.session_known = true;
    in.session = kSession;
    LinkReport rep;
    CHECK(run_until(link, in, rep, &esp, [&] { return link.connected() && esp.client >= 0; }));
    CHECK(esp.send_prof(kSession, 1, bench_profile()));
    CHECK(run_until(link, in, rep, nullptr, [&] { return link.has_active(); }));

    // The ESP32 closes (subscription expired): dropped, the profile stays for the session.
    esp.close_client();
    CHECK(run_until(link, in, rep, nullptr, [&] { return has_event(rep, LinkEvent::Disconnected); }));
    CHECK(link.has_active());
    CHECK_EQ(link.stats().drops, 1);
    // No new attempt before 1 s, then a reconnection.
    const std::uint64_t dropped_at = in.now_us;
    CHECK(run_until(link, in, rep, &esp, [&] { return link.connected(); }, 2000));
    CHECK(in.now_us - dropped_at >= 1'000'000);

    // A PROF of another session drops the link without applying anything.
    hub_treadmill_profile_t other = bench_profile();
    other.walk_speed_dps = 50;
    CHECK(esp.send_prof(kSession + 1, 9, other));
    CHECK(run_until(link, in, rep, nullptr, [&] { return has_event(rep, LinkEvent::Disconnected); }));
    CHECK_EQ(link.active().generation, 1);

    // New ESP32 boot (session change): the profile is forgotten, vrsettings values apply.
    in.session = kSession + 2;
    link.step(in, rep);
    CHECK(has_event(rep, LinkEvent::SessionReset));
    CHECK(!link.has_active());
}

void test_out_of_bounds_refused_keeps_previous() {
    FakeEsp esp;
    CHECK(esp.open());
    ConfigLink link;
    link.configure(htonl(INADDR_LOOPBACK), esp.port);
    LinkInputs in;
    in.session_known = true;
    in.session = kSession;
    LinkReport rep;
    CHECK(run_until(link, in, rep, &esp, [&] { return link.connected() && esp.client >= 0; }));
    CHECK(esp.send_prof(kSession, 1, bench_profile()));
    CHECK(run_until(link, in, rep, nullptr, [&] { return link.has_active(); }));
    std::uint32_t gen = 0;
    config_tcp_verdict_t verdict{};
    CHECK(esp.read_pack(gen, verdict));
    // A hand-made PROF beyond the driver bounds (full scale above 2000 deg/s).
    GameProfile g = link.active();
    g.generation = 2;
    g.stick_full_scale_mdeg_per_s = kStickFullScaleMax + 1;
    std::array<std::uint8_t, kProfBytes> b{};
    encode_prof(kSession, g, b.data(), b.size());
    CHECK(::send(esp.client, b.data(), b.size(), 0) == static_cast<ssize_t>(b.size()));
    Ack ack{};
    CHECK(run_until(link, in, rep, nullptr, [&] { return has_event(rep, LinkEvent::ProfileAcked, &ack); }));
    CHECK(ack.verdict == Verdict::RejectedBounds);
    CHECK(esp.read_pack(gen, verdict));
    CHECK(gen == 2 && verdict == CONFIG_TCP_VERDICT_REJECTED_BOUNDS);
    CHECK_EQ(link.active().generation, 1);
}

} // namespace

int main() {
    RUN(test_no_session_no_connection);
    RUN(test_profile_applied_when_stopped_and_deferred_in_motion);
    RUN(test_reconnects_and_session_reset);
    RUN(test_out_of_bounds_refused_keeps_previous);
    return test::finish("test_config_link");
}
