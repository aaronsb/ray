#pragma once
#include "surface.h"
#include <array>

namespace parametric {
// Binary little-endian 3DGS PLY. Keep the large arrays on disk until the
// renderer has its device. A scene check reads only the header and optional cache.
struct SplatSet {
    std::filesystem::path path, cache;
    std::streamoff offset = 0;
    uint32_t count = 0, coefficients = 0, probeSide = 0;
    std::array<Vec3, 3> axes{{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}};
    Vec3 at;
    float scale = 1.f;
    std::shared_ptr<const Mesh> surface;
    size_t stride() const { return (14 + 3 * coefficients) * sizeof(float); }

    void read() {
        if (!std::filesystem::exists(path)) {
            fprintf(stderr, "Optional splat set missing, skipping %s\n", path.string().c_str());
            return;
        }
        std::ifstream in(path, std::ios::binary);
        auto invalid = [&] {
            throw std::runtime_error("Invalid or unsupported Gaussian PLY " + path.string());
        };
        auto line = [&]() -> std::string {
            char buf[512];
            while (in.getline(buf, sizeof(buf)) && in.tellg() <= 65536) {
                std::string s(buf);
                if (!s.empty() && s.back() == '\r')
                    s.pop_back();
                if (s.rfind("comment ", 0) && s.rfind("obj_info ", 0))
                    return s;
            }
            invalid();
            return {};
        };
        if (line() != "ply" || line() != "format binary_little_endian 1.0")
            invalid();
        std::istringstream elem(line());
        std::string a, b;
        if (!(elem >> a >> b >> count) || a != "element" || b != "vertex" || !count || count > 65535 * 256 ||
            elem >> a)
            invalid();
        auto prop = [&](std::string name) {
            if (line() != "property float " + name)
                invalid();
        };
        for (auto k : {"x", "y", "z", "nx", "ny", "nz", "f_dc_0", "f_dc_1", "f_dc_2"})
            prop(k);
        uint32_t rest = 0;
        for (auto s = line(); s != "property float opacity"; s = line()) {
            if (rest >= 45 || s != "property float f_rest_" + std::to_string(rest))
                invalid();
            ++rest;
        }
        if (rest != 0 && rest != 9 && rest != 24 && rest != 45)
            invalid();
        coefficients = 1 + rest / 3;
        for (int i = 0; i < 3; i++)
            prop("scale_" + std::to_string(i));
        for (int i = 0; i < 4; i++)
            prop("rot_" + std::to_string(i));
        if (line() != "end_header")
            invalid();
        offset = in.tellg();
        if (std::filesystem::file_size(path) != uint64_t(offset) + count * stride())
            invalid();

        if (cache.empty() || !std::filesystem::exists(cache))
            return;
        std::ifstream linked(cache, std::ios::binary);
        uint32_t h[3]{};
        if (!linked.read(reinterpret_cast<char *>(h), sizeof(h)) || h[0] != 0x31435352 || h[1] != count ||
            h[2] == 0 || h[2] > 1024)
            throw std::runtime_error("Invalid splat cache " + cache.string());
        probeSide = h[2];
        auto start = 12ull + 24ull * probeSide * probeSide + 8ull * count;
        surface = loadSurface(cache, start);
    }
};
} // namespace parametric
