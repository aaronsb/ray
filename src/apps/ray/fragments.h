#pragma once
#include "../../parametric/land/fragments.h"
#include "../../parametric/land/planet.h"
#include "../../parametric/mesh/mesh.h"
#include <functional>

namespace fragments {

// Coordinates relative to the same L0 tile origin as the rendered support.
// Combining a tile's pieces lets each have its own dimensions and material
// without creating an acceleration structure per pebble.
struct Batch {
    parametric::Mesh mesh;
    uint32_t accepted = 0;
};
using MaterialFor = std::function<uint32_t(const parametric::FragmentPatch::Color&)>;
Batch build(const parametric::Planet& planet, const parametric::FragmentPatch::Home& home,
            const parametric::FragmentPatch& patch, const MaterialFor& material);

} // namespace fragments
