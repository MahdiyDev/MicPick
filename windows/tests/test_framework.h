// Tiny dependency-free test harness (keeps the build fully offline).
#pragma once
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

namespace mt {

struct TestCase {
    const char* name;
    std::function<void()> fn;
};
inline std::vector<TestCase>& Registry() {
    static std::vector<TestCase> r;
    return r;
}
inline int& Failures() {
    static int f = 0;
    return f;
}
struct Registrar {
    Registrar(const char* n, std::function<void()> f) { Registry().push_back({n, std::move(f)}); }
};

inline int RunAll() {
    int failedTests = 0;
    for (auto& t : Registry()) {
        int before = Failures();
        t.fn();
        bool ok = Failures() == before;
        if (!ok) ++failedTests;
        std::printf("[%s] %s\n", ok ? " OK " : "FAIL", t.name);
    }
    std::printf("%zu tests, %d failed\n", Registry().size(), failedTests);
    return failedTests == 0 ? 0 : 1;
}

}  // namespace mt

#define MT_CAT2(a, b) a##b
#define MT_CAT(a, b) MT_CAT2(a, b)
#define TEST(name)                                                       \
    static void name();                                                  \
    static mt::Registrar MT_CAT(reg_, name)(#name, name);                \
    static void name()

#define CHECK(cond)                                                                    \
    do {                                                                               \
        if (!(cond)) {                                                                 \
            ++mt::Failures();                                                          \
            std::printf("  %s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond);     \
        }                                                                              \
    } while (0)

#define REQUIRE(cond)                                                                  \
    do {                                                                               \
        if (!(cond)) {                                                                 \
            ++mt::Failures();                                                          \
            std::printf("  %s:%d: REQUIRE failed: %s\n", __FILE__, __LINE__, #cond);   \
            return;                                                                    \
        }                                                                              \
    } while (0)
