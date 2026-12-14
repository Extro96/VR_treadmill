// treadmill_monitor: console view of the PC treadmill driver core.
//
//   treadmill_monitor --host <ipv4> [--diameter-mm N] [--duration-s N] [--local-port N]
//   treadmill_monitor --simulate   [--diameter-mm N]
//
// Prints a status line at ~10 Hz and one line per D-21 state transition.
#include <atomic>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "simulator.hpp"
#include "treadmill/clock.hpp"
#include "treadmill/pipeline.hpp"
#include "treadmill/udp_receiver.hpp"

namespace {

std::atomic<bool> g_interrupted{false};

extern "C" void on_signal(int) {
    g_interrupted.store(true);
}

struct Options {
    const char* host = nullptr;
    double diameter_mm = 0.0;
    double duration_s = 0.0; // 0 = until Ctrl+C (5 s in simulation)
    unsigned local_port = 0;
    bool simulate = false;
};

void usage() {
    std::printf("Usage:\n"
                "  treadmill_monitor --host <ipv4> [--diameter-mm N] [--duration-s N] [--local-port N]\n"
                "  treadmill_monitor --simulate [--diameter-mm N] [--duration-s N]\n"
                "Sans --diameter-mm, la vitesse lineaire est affichee \"non calibre\".\n");
}

bool parse_number(const char* text, double& out) {
    char* end = nullptr;
    const double v = std::strtod(text, &end);
    if (end == text || *end != '\0' || !(v >= 0.0)) {
        return false;
    }
    out = v;
    return true;
}

bool parse_args(int argc, char** argv, Options& o) {
    for (int i = 1; i < argc; ++i) {
        const char* a = argv[i];
        const bool has_value = i + 1 < argc;
        if (std::strcmp(a, "--simulate") == 0) {
            o.simulate = true;
        } else if (std::strcmp(a, "--host") == 0 && has_value) {
            o.host = argv[++i];
        } else if (std::strcmp(a, "--diameter-mm") == 0 && has_value) {
            if (!parse_number(argv[++i], o.diameter_mm) || o.diameter_mm <= 0.0) {
                return false;
            }
        } else if (std::strcmp(a, "--duration-s") == 0 && has_value) {
            if (!parse_number(argv[++i], o.duration_s)) {
                return false;
            }
        } else if (std::strcmp(a, "--local-port") == 0 && has_value) {
            double port = 0.0;
            if (!parse_number(argv[++i], port) || port > 65535.0) {
                return false;
            }
            o.local_port = static_cast<unsigned>(port);
        } else {
            return false;
        }
    }
    return o.simulate != (o.host != nullptr);
}

double seconds(std::uint64_t us) {
    return static_cast<double>(us) / 1e6;
}

double ms(std::int64_t us) {
    return static_cast<double>(us) / 1e3;
}

void print_status(treadmill::Pipeline& p, std::uint64_t now, std::uint64_t start, const char* phase,
                  std::uint64_t interruptions) {
    const treadmill::PipelineOutput o = p.output(now);
    const treadmill::AgeSummary ages = p.age_summary();
    const treadmill::SequenceStats& seq = p.sequence_stats();
    const treadmill::PipelineStats& st = p.stats();
    const std::uint64_t expected = seq.accepted + seq.sequence_gaps;
    const double loss = expected > 0u ? 100.0 * static_cast<double>(seq.sequence_gaps) / static_cast<double>(expected)
                                      : 0.0;
    std::uint64_t invalid = 0;
    for (std::size_t i = 1; i < st.quality.size(); ++i) {
        invalid += st.quality[i];
    }
    std::uint64_t decode_errors = 0;
    for (std::size_t i = 1; i < st.decode.size(); ++i) {
        decode_errors += st.decode[i];
    }

    char linear[48];
    if (o.linear_calibrated) {
        std::snprintf(linear, sizeof(linear), "%6.3f m/s", o.linear_m_per_s);
    } else {
        std::snprintf(linear, sizeof(linear), "non calibre");
    }
    std::printf("t=%6.2fs %-9s %8.2f deg/s lin=%s | age rel. est. med=%5.1f p99=%5.1f max=%5.1f ms (n=%zu) | "
                "rx=%llu perte=%.2f%% dup=%llu anc=%llu inval=%llu err=%llu coupures>250ms=%llu | session=%016llx%s%s\n",
                seconds(now - start), treadmill::to_string(o.state),
                static_cast<double>(o.angular_mdeg_per_s) / 1000.0, linear, ms(ages.median_us), ms(ages.p99_us),
                ms(ages.max_us), ages.count, static_cast<unsigned long long>(st.datagrams), loss,
                static_cast<unsigned long long>(seq.duplicates), static_cast<unsigned long long>(seq.older),
                static_cast<unsigned long long>(invalid), static_cast<unsigned long long>(decode_errors),
                static_cast<unsigned long long>(interruptions),
                static_cast<unsigned long long>(p.session()), phase != nullptr ? " | " : "",
                phase != nullptr ? phase : "");
}

void sink(void* context, const std::uint8_t* data, std::size_t size, std::uint64_t arrival_us) {
    static_cast<treadmill::Pipeline*>(context)->ingest(data, size, arrival_us);
}

// Pipeline is large (fixed buffers): static storage, no heap.
treadmill::Pipeline g_pipeline;
treadmill_tools::Simulator g_simulator;
treadmill::UdpReceiver g_receiver;

} // namespace

int main(int argc, char** argv) {
    Options opt;
    if (!parse_args(argc, argv, opt)) {
        usage();
        return 2;
    }
    std::signal(SIGINT, on_signal);

    treadmill::PipelineConfig config;
    config.roller_diameter_mm = opt.diameter_mm;
    if (!g_pipeline.init(config)) {
        std::printf("Profil d'estimation refuse par rotation_core\n");
        return 1;
    }

    const std::uint64_t start = treadmill::monotonic_now_us();
    std::uint64_t duration_us = static_cast<std::uint64_t>(opt.duration_s * 1e6);

    if (opt.simulate) {
        g_simulator.start(start);
        if (duration_us == 0u) {
            duration_us = g_simulator.duration_us();
        }
        std::printf("Simulation interne (aucun ESP32), %.1f s. Les ages sont relatifs au minimum observe.\n",
                    seconds(duration_us));
    } else {
        treadmill::UdpReceiverConfig rc;
        if (!treadmill::parse_ipv4(opt.host, rc.host_ipv4)) {
            std::printf("Adresse IPv4 invalide: %s\n", opt.host);
            return 2;
        }
        rc.local_port = static_cast<std::uint16_t>(opt.local_port);
        const treadmill::UdpError e = g_receiver.open(rc, &treadmill::monotonic_now_us);
        if (e != treadmill::UdpError::None) {
            std::printf("Socket UDP: echec %s\n", treadmill::to_string(e));
            return 1;
        }
        std::printf("Abonnement US01 vers %s:%u, renouvele chaque seconde. Ctrl+C pour quitter.\n", opt.host,
                    static_cast<unsigned>(treadmill::kDeviceUdpPort));
    }
    if (opt.diameter_mm <= 0.0) {
        std::printf("Diametre de rouleau non fourni: vitesse lineaire non calibree.\n");
    }

    treadmill::DriverState last_state = g_pipeline.output(start).state;
    treadmill::LinkLossCounter interruptions;
    std::uint64_t next_print = start;
    for (;;) {
        const std::uint64_t now = treadmill::monotonic_now_us();
        if (g_interrupted.load() || (duration_us > 0u && now - start >= duration_us)) {
            break;
        }
        if (opt.simulate) {
            g_simulator.pump(now, g_pipeline);
        } else {
            (void)g_receiver.poll(&sink, &g_pipeline);
        }

        const treadmill::PipelineOutput o = g_pipeline.output(now);
        interruptions.observe(o.state);
        if (o.state != last_state) {
            std::printf("t=%6.3fs transition %s -> %s (vitesse %.2f deg/s, depuis mesure fraiche %.1f ms, -1 = aucune)\n",
                        seconds(now - start), treadmill::to_string(last_state), treadmill::to_string(o.state),
                        static_cast<double>(o.angular_mdeg_per_s) / 1000.0,
                        o.has_fresh ? ms(static_cast<std::int64_t>(o.since_fresh_us)) : -1.0);
            last_state = o.state;
        }
        if (now >= next_print) {
            print_status(g_pipeline, now, start, opt.simulate ? g_simulator.phase(now) : nullptr,
                         interruptions.count());
            next_print += 100000u;
        }
        std::fflush(stdout);

        if (opt.simulate) {
            treadmill::sleep_us(1000u);
        } else {
            (void)g_receiver.wait_readable(2000u);
        }
    }

    if (!opt.simulate) {
        const treadmill::UdpStats& u = g_receiver.stats();
        std::printf("UDP: abonnements=%llu echecs_envoi=%llu recus=%llu source_etrangere=%llu erreurs=%llu "
                    "icmp_reset=%llu surdimension=%llu\n",
                    static_cast<unsigned long long>(u.subscriptions_sent),
                    static_cast<unsigned long long>(u.subscription_errors),
                    static_cast<unsigned long long>(u.received), static_cast<unsigned long long>(u.foreign_source),
                    static_cast<unsigned long long>(u.receive_errors),
                    static_cast<unsigned long long>(u.connection_resets),
                    static_cast<unsigned long long>(u.oversize));
        g_receiver.close();
    }
    const treadmill::PipelineStats& st = g_pipeline.stats();
    std::printf("Bilan: mesures=%llu prechauffe=%llu perimees=%llu ignorees_arret=%llu erreurs_estimateur=%llu "
                "changements_session=%llu coupures_sup_250ms=%llu\n",
                static_cast<unsigned long long>(st.measurements), static_cast<unsigned long long>(st.warmup),
                static_cast<unsigned long long>(st.stale), static_cast<unsigned long long>(st.ignored_stopped),
                static_cast<unsigned long long>(st.estimator_errors),
                static_cast<unsigned long long>(st.session_resets),
                static_cast<unsigned long long>(interruptions.count()));
    return 0;
}
