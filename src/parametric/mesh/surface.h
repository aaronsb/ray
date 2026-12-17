#pragma once

#include "mesh.h"
#include <filesystem>
#include <memory>
#include <stdexcept>

namespace parametric {

// RSM1 is the little-endian triangle cache produced by experiments/splats/surface.py.
// The same immutable geometry supplies Bullet and the photon intersection hierarchy.
inline std::shared_ptr<const Mesh> loadSurface(const std::filesystem::path& path, std::streamoff start = 0) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    auto size = file.tellg() - start;
    file.seekg(start);
    uint32_t header[3]{};
    file.read(reinterpret_cast<char*>(header), sizeof(header));
    const auto nv = header[1], nf = header[2];
    auto invalid = [&] { throw std::runtime_error("Invalid collision surface " + path.string()); };
    if (!file || header[0] != 0x314d5352 || !nv || !nf || nv > 4000000 || nf > 8000000 ||
        size != std::streamoff(12ULL * (1ULL + nv + nf)))
        invalid();
    auto mesh = std::make_shared<Mesh>();
    mesh->vertices.resize(nv);
    mesh->triangles.resize(nf);
    for (auto& v : mesh->vertices) {
        float p[3];
        if (!file.read(reinterpret_cast<char*>(p), sizeof(p))) invalid();
        for (float x : p)
            if (!std::isfinite(x) || std::abs(x) > 1.e6f) invalid();
        v.position = {p[0], p[1], p[2]};
    }
    for (auto& t : mesh->triangles) {
        uint32_t i[3];
        if (!file.read(reinterpret_cast<char*>(i), sizeof(i)) || i[0] >= nv || i[1] >= nv || i[2] >= nv ||
            i[0] == i[1] || i[0] == i[2] || i[1] == i[2]) invalid();
        const auto& a = mesh->vertices[i[0]].position;
        if (cross(mesh->vertices[i[1]].position - a, mesh->vertices[i[2]].position - a).length() <= 1.e-12f)
            invalid();
        t = {i[0], i[1], i[2], 0};
    }
    mesh->computeNormals();
    return mesh;
}
} // namespace parametric
