#pragma once

#include <chrono>
#include <cstdint>
#include <thread>

#if defined(__x86_64__) || defined(_M_X64)
#include <x86intrin.h>
#endif

namespace femto {

// Free-running cycle counter: cheap, no syscall.
inline std::uint64_t read_cycles() noexcept {
#if defined(__x86_64__) || defined(_M_X64)
    return __rdtsc();
#elif defined(__aarch64__)
    std::uint64_t v;
    asm volatile("mrs %0, cntvct_el0" : "=r"(v));
    return v;
#else
    return static_cast<std::uint64_t>(
        std::chrono::steady_clock::now().time_since_epoch().count());
#endif
}

// Cycles-per-nanosecond for this machine.
inline double calibrate_cycles_per_ns() {
#if defined(__aarch64__)
    std::uint64_t freq;
    asm volatile("mrs %0, cntfrq_el0" : "=r"(freq));
    return static_cast<double>(freq) / 1e9;  // counter Hz -> per ns
#else
    const std::uint64_t c0 = read_cycles();
    const auto          t0 = std::chrono::steady_clock::now();
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    const std::uint64_t c1 = read_cycles();
    const auto          t1 = std::chrono::steady_clock::now();
    const double ns =
        std::chrono::duration<double, std::nano>(t1 - t0).count();
    return static_cast<double>(c1 - c0) / ns;
#endif
}

// Converts raw cycle deltas to nanoseconds using a calibrated rate.
struct TscClock {
    double cycles_per_ns = 1.0;

    std::uint64_t to_ns(std::uint64_t cycles) const noexcept {
        return static_cast<std::uint64_t>(
            static_cast<double>(cycles) / cycles_per_ns);
    }

    static TscClock calibrate() { return TscClock{calibrate_cycles_per_ns()}; }
};

}  // namespace femto
