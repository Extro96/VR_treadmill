#include "treadmill/clock.hpp"

#include <chrono>

#if defined(_WIN32)
#include <windows.h>
#else
#include <time.h>
#endif

namespace treadmill {

std::uint64_t monotonic_now_us() noexcept {
    const auto now = std::chrono::steady_clock::now().time_since_epoch();
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(now).count());
}

void sleep_us(std::uint32_t duration_us) noexcept {
#if defined(_WIN32)
    // Sleep() granularity is the system timer resolution (often 1 to 15.6 ms).
    ::Sleep(static_cast<DWORD>((duration_us + 999u) / 1000u));
#else
    timespec request{};
    request.tv_sec = static_cast<time_t>(duration_us / 1000000u);
    request.tv_nsec = static_cast<long>((duration_us % 1000000u) * 1000u);
    (void)::nanosleep(&request, nullptr);
#endif
}

} // namespace treadmill
