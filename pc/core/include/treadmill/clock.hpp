// PC monotonic clock. The core logic never reads it directly: callers inject the time.
#pragma once

#include <cstdint>

namespace treadmill {

using ClockFn = std::uint64_t (*)();

// Microseconds from std::chrono::steady_clock (monotonic, arbitrary epoch).
std::uint64_t monotonic_now_us() noexcept;

// Coarse sleep for console tools (not used by the core logic).
void sleep_us(std::uint32_t duration_us) noexcept;

} // namespace treadmill
