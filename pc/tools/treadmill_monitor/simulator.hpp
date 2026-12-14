// In-process synthetic ESP32 for `treadmill_monitor --simulate`.
// Produces UD01 datagrams on a scripted 5 s timeline (outages, invalid rows, duplicates,
// reordering, reboot/session change, explicit stop) and delivers them through the same
// Pipeline::ingest() path as the real UDP receiver. Fixed-capacity storage only.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "treadmill/datagram.hpp"
#include "treadmill/pipeline.hpp"

namespace treadmill_tools {

class Simulator {
public:
    // start_pc_us: PC monotonic time of the scenario origin.
    void start(std::uint64_t start_pc_us) noexcept;
    // Generates rows due by now_pc_us, delivers datagrams whose network latency elapsed,
    // and applies scripted stop/release events.
    void pump(std::uint64_t now_pc_us, treadmill::Pipeline& pipeline) noexcept;

    // Scenario label for the current time (for display).
    const char* phase(std::uint64_t now_pc_us) const noexcept;
    std::uint64_t duration_us() const noexcept { return kDurationUs; }

private:
    static constexpr std::uint64_t kDurationUs = 5000000;
    static constexpr std::size_t kQueue = 64;

    struct Pending {
        std::uint64_t deliver_at = 0;
        std::array<std::uint8_t, treadmill::kDatagramBytes> bytes{};
        bool used = false;
    };

    void generate_row(std::uint64_t slot_pc_us) noexcept;
    void enqueue(std::uint64_t deliver_at, const std::uint8_t* bytes) noexcept;
    std::uint32_t next_random() noexcept;

    std::array<Pending, kQueue> queue_{};
    std::uint64_t start_us_ = 0;
    std::uint64_t next_slot_us_ = 0; // scenario-relative time of the next row
    std::uint64_t session_ = 0;
    std::uint32_t sequence_ = 0;
    std::uint32_t rows_ = 0;
    std::uint32_t random_ = 0x12345678u;
    double angle_counts_ = 0.0;
    bool rebooted_ = false;
    bool stop_applied_ = false;
    bool release_applied_ = false;
};

} // namespace treadmill_tools
