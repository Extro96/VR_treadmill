// Minimal header-only test harness: CHECK records failures, RUN executes a test function.
#pragma once

#include <cstdio>
#include <cstdint>

namespace test {

inline int& failures() {
    static int count = 0;
    return count;
}

inline int& checks() {
    static int count = 0;
    return count;
}

inline void report(bool ok, const char* expr, const char* file, int line) {
    ++checks();
    if (!ok) {
        ++failures();
        std::printf("FAIL %s:%d: %s\n", file, line, expr);
    }
}

inline void report_eq(long long actual, long long expected, const char* expr, const char* file, int line) {
    ++checks();
    if (actual != expected) {
        ++failures();
        std::printf("FAIL %s:%d: %s (actual %lld, expected %lld)\n", file, line, expr, actual, expected);
    }
}

inline int finish(const char* suite) {
    std::printf("%s: %d checks, %d failures\n", suite, checks(), failures());
    return failures() == 0 ? 0 : 1;
}

} // namespace test

#define CHECK(expr) ::test::report(static_cast<bool>(expr), #expr, __FILE__, __LINE__)
#define CHECK_EQ(actual, expected)                                                                          \
    ::test::report_eq(static_cast<long long>(actual), static_cast<long long>(expected), #actual " == " #expected, \
                      __FILE__, __LINE__)
#define RUN(fn)                                                                                             \
    do {                                                                                                    \
        const int before_ = ::test::failures();                                                             \
        fn();                                                                                               \
        std::printf("%s %s\n", ::test::failures() == before_ ? "ok  " : "FAIL", #fn);                       \
    } while (0)
