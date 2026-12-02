#include "clock.h"

#include <windows.h>

namespace micpick {

uint64_t NowNs() {
    static const uint64_t freq = [] {
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        return static_cast<uint64_t>(f.QuadPart);
    }();
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    const uint64_t ticks = static_cast<uint64_t>(c.QuadPart);
    // Split to avoid overflow of ticks * 1e9.
    return (ticks / freq) * 1'000'000'000ull + (ticks % freq) * 1'000'000'000ull / freq;
}

}  // namespace micpick
