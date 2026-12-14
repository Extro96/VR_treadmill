// Minimal OS thread wrapper with static storage (no std::thread, no allocation by our code).
#pragma once

#include <cstdint>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <pthread.h>
#include <time.h>
#endif

namespace treadmill_driver {

using ThreadEntry = void (*)(void* context) noexcept;

class PlatformThread {
public:
    PlatformThread() noexcept = default;
    PlatformThread(const PlatformThread&) = delete;
    PlatformThread& operator=(const PlatformThread&) = delete;

    bool start(ThreadEntry entry, void* context) noexcept {
        if (running_) {
            return false;
        }
        entry_ = entry;
        context_ = context;
#if defined(_WIN32)
        handle_ = CreateThread(nullptr, 0, &PlatformThread::trampoline, this, 0, nullptr);
        running_ = handle_ != nullptr;
#else
        running_ = pthread_create(&thread_, nullptr, &PlatformThread::trampoline, this) == 0;
#endif
        return running_;
    }

    void join() noexcept {
        if (!running_) {
            return;
        }
#if defined(_WIN32)
        (void)WaitForSingleObject(handle_, INFINITE);
        (void)CloseHandle(handle_);
        handle_ = nullptr;
#else
        (void)pthread_join(thread_, nullptr);
#endif
        running_ = false;
    }

    bool running() const noexcept { return running_; }

private:
#if defined(_WIN32)
    static DWORD WINAPI trampoline(LPVOID self) {
        auto* t = static_cast<PlatformThread*>(self);
        t->entry_(t->context_);
        return 0;
    }
    HANDLE handle_ = nullptr;
#else
    static void* trampoline(void* self) {
        auto* t = static_cast<PlatformThread*>(self);
        t->entry_(t->context_);
        return nullptr;
    }
    pthread_t thread_{};
#endif
    ThreadEntry entry_ = nullptr;
    void* context_ = nullptr;
    bool running_ = false;
};

// Sleeps until a deadline with sub-millisecond resolution where the OS allows it. On Windows,
// Sleep() follows the system timer (often 15.6 ms), far too coarse for a 250 Hz cadence: a
// high-resolution waitable timer (Windows 10 1803+) is used, with Sleep() as fallback.
class PrecisionSleeper {
public:
    PrecisionSleeper() noexcept = default;
    PrecisionSleeper(const PrecisionSleeper&) = delete;
    PrecisionSleeper& operator=(const PrecisionSleeper&) = delete;
    ~PrecisionSleeper() { close(); }

    void open() noexcept {
#if defined(_WIN32)
#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif
        if (timer_ == nullptr) {
            timer_ = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                            TIMER_ALL_ACCESS);
        }
#endif
    }

    void close() noexcept {
#if defined(_WIN32)
        if (timer_ != nullptr) {
            (void)CloseHandle(timer_);
            timer_ = nullptr;
        }
#endif
    }

    bool high_resolution() const noexcept {
#if defined(_WIN32)
        return timer_ != nullptr;
#else
        return true;
#endif
    }

    void sleep_us(std::uint32_t duration_us) noexcept {
        if (duration_us == 0) {
            return;
        }
#if defined(_WIN32)
        if (timer_ != nullptr) {
            LARGE_INTEGER due{};
            due.QuadPart = -static_cast<LONGLONG>(duration_us) * 10; // relative, 100 ns units
            if (SetWaitableTimer(timer_, &due, 0, nullptr, nullptr, FALSE) != 0) {
                (void)WaitForSingleObject(timer_, INFINITE);
                return;
            }
        }
        Sleep(static_cast<DWORD>((duration_us + 999u) / 1000u));
#else
        timespec request{};
        request.tv_sec = static_cast<time_t>(duration_us / 1000000u);
        request.tv_nsec = static_cast<long>((duration_us % 1000000u) * 1000u);
        (void)nanosleep(&request, nullptr);
#endif
    }

private:
#if defined(_WIN32)
    HANDLE timer_ = nullptr;
#endif
};

} // namespace treadmill_driver
