#pragma once
#include "../../parametric/land/planet.h"
#include "../../parametric/mesh/mesh.h"
#include <algorithm>
#include <array>

// A tile owns its sampled terrain. Only the rim of its displayed mesh
// follows the coarser neighbour, and only while both are in view.
namespace ground_seam {
using Tile = parametric::Planet::Tile;
using Vertex = parametric::GPUVertex;
constexpr int cells = parametric::Planet::cells, side = cells + 1;
using Rim = std::array<Vertex, 4 * cells>;

// Keep the rim contiguous for a single command-buffer upload. Interior
// points follow in row order. The four foot rows of the skirts stay put.
constexpr int packed(int v) {
    if (v >= side * side) return v;
    const int i = v % side, j = v / side;
    if (j == 0) return i;
    if (j == cells) return side + i;
    if (i == 0 || i == cells) return 2 * side + (i ? cells - 1 : 0) + j - 1;
    return 4 * cells + (j - 1) * (cells - 1) + i - 1;
}
constexpr int at(int edge, int k) {
    return edge < 2 ? k * side + edge * cells : (edge - 2) * cells * side + k;
}
inline void original(Rim& rim, const Vertex* vertices) {
    for (int e = 0; e < 4; ++e)
        for (int i = 0; i <= cells; ++i)
            rim[packed(at(e,i))] = vertices[at(e,i)];
}

// Across a cube edge, x and z may swap and either may run backwards.
// The two face perimeters wind in opposite directions at a shared edge.
inline void join(Rim& rim, const Tile& tile, int edge, const Tile& across, const Tile& coarse,
                 const parametric::Planet::Vec& delta, const Vertex* source, const Rim* joined) {
    int other = edge ^ 1;
    if (across.face != tile.face)
        for (int e = 0; e < 4; ++e)
            if (across.neighbor(e) == tile) other = e;
    const auto positive = [](int e) { return e == 0 || e == 3; };
    const bool reverse = positive(edge) == positive(other);
    const int factor = 1 << (coarse.level - tile.level);
    const int offset = int((other < 2 ? across.z : across.x) % factor) * cells;
    const auto read = [&](int i) -> const Vertex& {
        const int index = at(other,i);
        return joined ? (*joined)[packed(index)] : source[index];
    };
    for (int i = 0; i <= cells; ++i) {
        const int k = offset + (reverse ? cells - i : i), j = k / factor;
        const double f = double(k % factor) / factor;
        const Vertex &a = read(j), &b = read(std::min(j+1,cells));
        auto& v = rim[packed(at(edge,i))];
        v.px = float(delta[0] + (1-f)*a.px + f*b.px);
        v.py = float(delta[1] + (1-f)*a.py + f*b.py);
        v.pz = float(delta[2] + (1-f)*a.pz + f*b.pz);
        v.nx = float((1-f)*a.nx + f*b.nx);
        v.ny = float((1-f)*a.ny + f*b.ny);
        v.nz = float((1-f)*a.nz + f*b.nz);
    }
}
} // namespace ground_seam
