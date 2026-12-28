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
    static constexpr float wide = 8; // meters across, as long as there are groups left

    uint32_t first = 0, count = 0, groups = 0, none = 0; // the first of their instances
    float ball[most][4]{};                               // around each group: middle and radius
    uint32_t end[most]{};                                // of each group in order
    uint32_t order[bodies]{};                            // which bodies, counted from the first

    // One continuous patch. The unit normal and signed distance from
    // ball[0] to the support plane, in the current scene. Zero disables it.
    float contact[4]{};
    void support(const std::array<float, 3>& normal, float offset, double height) {
        if (count != 1 || !(std::abs(offset) <= ball[0][3] && std::abs(height) <= ball[0][3])) return;
        const auto [x,y,z] = normal;
        if (!(y > .95f && std::abs(x*x+y*y+z*z-1.f) < 1e-4f)) return;
        contact[0] = x, contact[1] = y, contact[2] = z, contact[3] = offset;
    }

    BodyGroups() = default;
    // Of bodies at these places, none of which is larger than radius. They are
    // numbered as they come, or as `number` says.
    BodyGroups(const std::vector<std::array<float, 3>>& at, uint32_t first, float radius, const std::vector<uint32_t>& number = {}) : first(first), count(std::min(uint32_t(at.size()), bodies)) {
        using Place = std::array<float, 3>;
        std::array<Place, most> low, high;
        std::array<uint32_t, bodies> group;
        const auto across = [](const Place& a, const Place& b) { return std::hypot(b[0] - a[0], b[1] - a[1], b[2] - a[2]); };
        for (uint32_t i = 0; i < count; ++i) {
            uint32_t best = 0;
            float grows = 1e30f, size = 1e30f;
            for (uint32_t k = 0; k < groups; ++k) {
                Place a, b;
                for (int j = 0; j < 3; ++j) a[j] = std::min(low[k][j], at[i][j]), b[j] = std::max(high[k][j], at[i][j]);
                const float now = across(a, b), more = now - across(low[k], high[k]);
                if (more < grows) best = k, grows = more, size = now;
            }
            if (size > wide && groups == most) {
                // The two groups that together stay the smallest become one.
                uint32_t x = 0, y = 1;
                float least = 1e30f;
                for (uint32_t k = 1; k < groups; ++k)
                    for (uint32_t m = 0; m < k; ++m) {
                        Place a, b;
                        for (int j = 0; j < 3; ++j) a[j] = std::min(low[k][j], low[m][j]), b[j] = std::max(high[k][j], high[m][j]);
                        if (const float now = across(a, b); now < least) least = now, x = m, y = k;
                    }
                if (least < size) { // or else the body joins the group it found
                    for (int j = 0; j < 3; ++j) low[x][j] = std::min(low[x][j], low[y][j]), high[x][j] = std::max(high[x][j], high[y][j]);
                    --groups;
                    for (uint32_t k = 0; k < i; ++k) group[k] = group[k] == y ? x : group[k] == groups ? y : group[k];
                    low[y] = low[groups], high[y] = high[groups];
                }
            }
            if (size > wide && groups < most) best = groups++, low[best] = high[best] = at[i];
            for (int j = 0; j < 3; ++j) low[best][j] = std::min(low[best][j], at[i][j]), high[best][j] = std::max(high[best][j], at[i][j]);
            group[i] = best;
        }
        for (uint32_t k = 0, n = 0; k < groups; ++k) {
            for (uint32_t i = 0; i < count; ++i)
                if (group[i] == k) order[n++] = number.empty() ? i : number[i];
            end[k] = n;
            for (int j = 0; j < 3; ++j) ball[k][j] = (low[k][j] + high[k][j]) / 2;
            ball[k][3] = across(low[k], high[k]) / 2 + radius;
        }
    }
};
static_assert(sizeof(BodyGroups) == 16*(2 + BodyGroups::most) + 4*(BodyGroups::most + BodyGroups::bodies));
