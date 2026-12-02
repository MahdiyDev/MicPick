#pragma once
#include <cstdint>

namespace micpick {

// Monotonic nanoseconds (QueryPerformanceCounter based). Epoch is arbitrary.
uint64_t NowNs();

}  // namespace micpick
