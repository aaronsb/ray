#pragma once
// What goes into the memory of the graphics card when there is little of it.
#include <cstdint>

// The corners and triangles of meshes may lie in system memory. That is slower,
// but the Gaussians of a land cannot, and Ray stops when they find no room. The
// meshes come first, so they have to leave enough. A planet needed 5.25 GB
// besides them on 24 December 2026. A scene without a land needs much less, and
// 1 GB is a guess.
constexpr uint64_t roomBesideMeshes(bool land) { return land ? 5500000000 : 1000000000; }

// used and budget are what the driver tells of the memory of the card, for this
// process and what it could have. A budget of 0 stands for not known. Then the
// allocation itself tells.
constexpr bool meshesFitOnCard(uint64_t size, uint64_t used, uint64_t budget, bool land) {
    return !budget || used + size + roomBesideMeshes(land) <= budget;
}
