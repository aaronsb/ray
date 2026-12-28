#pragma once
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>

// One monotonic timeline for the process. Read the switch once before
// launching the catalog worker. Diagnostics never wait on the GPU.
namespace shaderTiming {
inline bool enabled() {
    static const bool trace = [] {
        auto* value = std::getenv("RAY_LOG_SHADER_TIMING");
        return value && !std::strcmp(value, "1");
    }();
    return trace;
}
using Us = long long;
inline Us now() {
    if (!enabled()) return 0;
    using namespace std::chrono;
    static const auto origin = steady_clock::now();
    return duration_cast<microseconds>(steady_clock::now() - origin).count();
}
inline void event(const char* name, Us start) {
    if (!enabled()) return;
    const auto end = now();
    std::printf("Shaders: timing %s atUs=%lld durationUs=%lld\n", name, end, end - start);
    std::fflush(stdout);
}

struct Pass {
    const char* variant; // static name, safe to keep on a worker
    int number = -1; // -1 for unspecialized or non-field pipelines
};

struct Job {
    Pass pass;
    Us queued = now();

    void report(Us acquired, Us begin, Us end, int result) const {
        if (!enabled()) return;
        std::printf("Shaders: timing pipeline atUs=%lld variant=%s pass=%d queueUs=%lld setupUs=%lld compileUs=%lld result=%d\n",
                    end, pass.variant, pass.number, acquired - queued, begin - acquired, end - begin, result);
        std::fflush(stdout);
    }
};
}
