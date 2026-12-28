#pragma once
#include "../../parametric/land/fragments.h"
#include "../../parametric/land/planet.h"
#include "../../parametric/mesh/mesh.h"
#include <functional>

namespace fragments {

// Split off a whole-metre world origin so adjacent terrain tiles use
// identical coordinates even for millimetre-scale material detail.
struct FineFrame {
    parametric::Planet::Vec origin;
    std::array<float, 4> east, north, fraction;
};
FineFrame fineFrame(const parametric::Planet& planet, const parametric::FragmentPatch::Fines& f);

// Coordinates relative to the same L0 tile origin as the rendered support.
// Combining a tile's pieces lets each have its own dimensions and material
// without creating an acceleration structure per pebble.
// World-space bounds in double precision stay fixed across scene rebases.
// Compare the largest piece to a pixel at the nearest part of the group.
struct Projection {
    parametric::Planet::Vec lo, hi;
    double spanM = 0;
    bool resolves(const parametric::Planet::Vec& eye, double pixel, bool held) const;
};
struct Group {
    parametric::Mesh mesh;
    Projection projection;
    uint32_t count = 0;
};
struct Batch {
    std::map<int, Group> groups; // one per octave of the longest axis
    uint32_t accepted = 0;
};
using MaterialFor = std::function<uint32_t(const parametric::FragmentPatch::Color&)>;
Batch build(const parametric::Planet& planet, const parametric::FragmentPatch::Home& home,
            const parametric::FragmentPatch& patch, const MaterialFor& material);

} // namespace fragments
