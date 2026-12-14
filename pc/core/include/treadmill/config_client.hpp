// TC01 client logic (SWR049): reconnection schedule and stream reassembly, socket-free so
// it is host-testable. The driver opens the connection after the first valid UD01 frame
// and retries after 1 s, 2 s, then every 5 s. A lost TCP link never stops UD01 or motion.
#pragma once

#include <cstddef>
#include <cstdint>

#include "treadmill/config_channel.hpp"

namespace treadmill::config {

class ReconnectSchedule {
public:
    // Called when the first valid UD01 frame of a session is seen: connect now.
    void arm(std::uint64_t now_us) noexcept { armed_ = true; failures_ = 0; next_us_ = now_us; }
    void disarm() noexcept { armed_ = false; }
    bool due(std::uint64_t now_us) const noexcept { return armed_ && now_us >= next_us_; }
    // A connect attempt failed or an established link dropped.
    void on_failure(std::uint64_t now_us) noexcept {
        const std::uint64_t delay = failures_ == 0 ? 1'000'000u : failures_ == 1 ? 2'000'000u : 5'000'000u;
        if (failures_ < 2) ++failures_;
        next_us_ = now_us + delay;
    }
    void on_connected() noexcept { failures_ = 0; }
    std::uint64_t next_us() const noexcept { return next_us_; }

private:
    bool armed_ = false;
    unsigned failures_ = 0;
    std::uint64_t next_us_ = 0;
};

// Accumulates TCP bytes and yields complete PROF messages. Any malformed frame is fatal
// for the connection (the caller closes and reconnects).
class StreamAssembler {
public:
    enum class Result : std::uint8_t { NeedMore, Profile, Fatal };

    // Appends bytes; returns false (fatal) when they would overflow the static buffer.
    bool feed(const std::uint8_t* data, std::size_t size) noexcept;
    // Extracts the next PROF when one is complete.
    Result next(std::uint64_t& session, GameProfile& out) noexcept;
    void clear() noexcept { len_ = 0; }

private:
    std::uint8_t buf_[kMaxMessageBytes]{};
    std::size_t len_ = 0;
};

} // namespace treadmill::config
