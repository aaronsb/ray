#pragma once

#include <cstdint>

namespace parametric {
// Contiguous, single-material range in a mesh's original triangle order.
// This is a grouping hint for optical approximations, never replacement geometry.
struct OpticalPiece {
    uint32_t first, count;
};
} // namespace parametric
