#pragma once
#include <algorithm>
#include <cstdint>
#include <cmath>

namespace stand_transition {
// Fraction of the projected area supplied by the parent. Finish the
// handoff before the children can be released in either direction.
inline uint8_t coarse(float distance, float range) {
    if (range <= 0) return 255;
    const float t = std::clamp((distance / range - .78f) / .22f, 0.f, 1.f);
    return uint8_t(255.f * t*t*(3.f - 2.f*t) + .5f);
}

// Quantize down so the parent has taken over before children leave.
// Zero means open-ended.
inline uint8_t rangeCode(float metres) {
    return uint8_t(std::clamp(int(std::floor(16 * std::log2(std::max(1.f,metres)))),1,254));
}

// cullLevels moves this bit to bit 7 of Run.count. Each group has
// at most 64 splats. Keep the remaining bits for the two fade boundaries.
constexpr uint32_t detailBit = 1u << 31;

// Picked.alone becomes Run.count in cullLevels. The level already fits
// in a byte in lastLevel. A band has 7 level bits, a marker and two
// logarithmic ranges. Keep the legacy area fade for comparison.
constexpr uint32_t band(bool alone, uint32_t level, uint16_t ranges) {
    return uint32_t(alone) | ((level & 127u) << 1) | 256u | (uint32_t(ranges) << 9);
}
constexpr uint32_t pack(bool alone, uint32_t level, uint8_t fade) {
    return uint32_t(alone) | ((level & 65535u) << 1) | (uint32_t(fade) << 17);
}
constexpr uint32_t level(uint32_t packed) { return (packed >> 1) & 127u; }
}
