#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

// Falling bodies as the shaders find them, see field/landscape.glsl. Bodies
// that lie close together are in one group with a ball around it. A pixel
// looks only at the bodies of groups near it, so what lies elsewhere costs it
// one test for each group.
struct BodyGroups {
    static constexpr uint32_t most = 8, bodies = 128;

    uint32_t first = 0, count = 0, groups = 0, none = 0; // the first of their instances
    float ball[most][4]{};                               // around each group: middle and radius
    uint32_t end[most]{};                                // of each group in order
    uint32_t order[bodies]{};                            // which bodies, counted from the first

    using Places = std::vector<std::array<float, 3>>;
    BodyGroups() = default;
    // Of bodies at these places, none of which is larger than radius. A group
    // is up to 8 m across. If that takes too many of them, all may be twice as
    // wide, and so on, so that no single group has to reach far.
    BodyGroups(const Places& at, uint32_t first, float radius) : first(first), count(std::min(uint32_t(at.size()), bodies)) {
        for (float wide = 8; !divide(at, radius, wide, wide > 1e8f); wide *= 2) {}
    }

  private:
    bool divide(const Places& at, float radius, float wide, bool always) {
        std::array<std::array<float, 3>, most> low, high;
        std::array<uint32_t, bodies> group;
        const auto across = [](const auto& a, const auto& b) { return std::hypot(b[0] - a[0], b[1] - a[1], b[2] - a[2]); };
        groups = 0;
        for (uint32_t i = 0; i < count; ++i) {
            // Into the one that grows the least.
            uint32_t best = most;
            float grows = 1e30f;
            for (uint32_t k = 0; k < groups; ++k) {
                auto a = low[k], b = high[k];
                for (int j = 0; j < 3; ++j) a[j] = std::min(a[j], at[i][j]), b[j] = std::max(b[j], at[i][j]);
                const float size = across(a, b), more = size - across(low[k], high[k]);
                if (more < grows && size <= wide) best = k, grows = more;
            }
            if (best == most) {
                if (groups < most) best = groups++, low[best] = high[best] = at[i];
                else if (always) best = 0;
                else return false;
            }
            for (int j = 0; j < 3; ++j) low[best][j] = std::min(low[best][j], at[i][j]), high[best][j] = std::max(high[best][j], at[i][j]);
            group[i] = best;
        }
        for (uint32_t k = 0, n = 0; k < groups; ++k) {
            for (uint32_t i = 0; i < count; ++i)
                if (group[i] == k) order[n++] = i;
            end[k] = n;
            for (int j = 0; j < 3; ++j) ball[k][j] = (low[k][j] + high[k][j]) / 2;
            ball[k][3] = across(low[k], high[k]) / 2 + radius;
        }
        return true;
    }
};
