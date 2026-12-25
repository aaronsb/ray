#pragma once
#include <QtGlobal>
#include <array>
#include <cstdint>
#include <ctime>
// Scratch only: two ways to do a thing, in turns within one run.
namespace ab {
inline const uint32_t every = uint32_t(qEnvironmentVariableIntValue("RAY_AB"));
inline uint32_t frame = 0;
inline double now() { timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + 1e-9 * t.tv_nsec; }
inline std::array<uint32_t, 16> recorded{};
// The value for this moment from a variable such as "0,1,2,0", each for `every` frames, or the other one.
inline int choose(const char* name, int other) {
    static const auto parts = qgetenv(name).split(',');
    return parts.size() > 1 ? parts[every ? int(frame / every) % parts.size() : 0].toInt() : other;
}
}
