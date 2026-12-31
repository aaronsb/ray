#pragma once
#include <algorithm>
#include <cstdint>

namespace stand_transition {
// Fraction of the projected area supplied by the parent. Finish the
// handoff before the children can be released in either direction.
inline uint8_t coarse(float distance, float range) {
    if (range <= 0) return 255;
    const float t = std::clamp((distance / range - .78f) / .22f, 0.f, 1.f);
    return uint8_t(255.f * t*t*(3.f - 2.f*t) + .5f);
}

// Area withheld from a small instance when its coarse survey is also
// submitted. Match the ramp for the sheet in field/levels.glsl.
inline uint8_t sheet(float distance, float range) {
    if (range <= 0) return 0;
    const float t = std::clamp((distance / range - .6f) / .4f, 0.f, 1.f);
    return uint8_t(255.f * t*t*(3.f - 2.f*t) + .5f);
}

// Picked.alone becomes Run.count in cullLevels. Keep the low bit for
// individual splats, then 16 bits of level and 8 bits of suppressed area.
// Bit 25 selects the fine side of the ramp for cached ground cover.
// cullLevels moves it into bit 7 of the run (at most 64 pieces).
constexpr uint32_t pack(bool alone, uint32_t level, uint8_t fade, bool fineField = false) {
    return uint32_t(alone) | ((level & 65535u) << 1) | (uint32_t(fade) << 17) | (uint32_t(fineField) << 25);
}
constexpr uint32_t level(uint32_t packed) { return (packed >> 1) & 65535u; }
}
