#pragma once
// What goes into the memory of the graphics card when there is little of it.
#include <cstdint>

// The corners and triangles of meshes may lie in system memory. That is slower,
// but the Gaussians of a land cannot, and Ray stops when they find no room. The
// meshes come first, so they have to leave enough, also for a window that grows
// to the whole screen later. On 24 December 2026 a planet without its meshes
// took 4.98 GB in a window of 640 x 360 and 5.67 GB in one of 3840 x 2160, on
// the graphics of a Ryzen 9 9950X3D. That is 86 bytes for each pixel, and a lake
// takes 42 more. The fixed part has .1 GB to spare. A scene without a land needs
// much less, and 1 GB is a guess.
constexpr uint64_t roomBesideMeshes(bool land, uint64_t pixels) { return (land ? 5100000000 : 1000000000) + 130 * pixels; }

// used and budget are what the driver tells of the memory of the card, for this
// process and what it could have. A budget of 0 stands for not known. Then the
// allocation itself tells. Meshes of a few megabytes, such as the shapes that one
// can throw in any scene, make no difference to the room.
constexpr bool meshesFitOnCard(uint64_t size, uint64_t used, uint64_t budget, bool land, uint64_t pixels) {
    return !budget || size < 16000000 || used + size + roomBesideMeshes(land, pixels) <= budget;
}
