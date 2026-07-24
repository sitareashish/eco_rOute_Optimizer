#pragma once

#include <cstddef>

#if defined(__linux__)
#include <pthread.h>
#include <sched.h>
#include <sys/mman.h>
#endif

namespace femto {

// Lock all current + future pages into RAM (no swapping, no lazy faults).
inline bool lock_all_memory() {
#if defined(__linux__)
    return mlockall(MCL_CURRENT | MCL_FUTURE) == 0;
#else
    return false;
#endif
}

// Touch every page so the one-time fault happens now, not in the hot path.
inline void prefault(void* p, std::size_t bytes) {
    volatile char* c = static_cast<volatile char*>(p);
    for (std::size_t i = 0; i < bytes; i += 4096) c[i] = c[i];
}

// Ask the kernel to back this region with transparent hugepages.
inline void request_hugepages(void* p, std::size_t bytes) {
#if defined(__linux__) && defined(MADV_HUGEPAGE)
    madvise(p, bytes, MADV_HUGEPAGE);
#else
    (void)p;
    (void)bytes;
#endif
}

// Promote the calling thread to real-time (SCHED_FIFO). Needs privileges.
inline bool set_realtime_priority(int prio = 80) {
#if defined(__linux__)
    sched_param sp{};
    sp.sched_priority = prio;
    return pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp) == 0;
#else
    (void)prio;
    return false;
#endif
}

}  // namespace femto
