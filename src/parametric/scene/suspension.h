#pragma once
// Matter in suspension: small particles held in a carrier, such as drops in
// air, dust, smoke or ash. These numbers are all that the light needs to know
// of it. Where it stands and why is a matter of whoever makes the scene.
#include <array>
#include <string>
#include <utility>

namespace parametric {

// As in shaders/includes/field/clouds.glsl. Colors are red, green and blue.
// A liquid has numbers of the same names, there per meter. Here they are for
// each unit of optical depth in green, since a cloud brings its own depth.
struct Suspension {
    std::array<float, 3> scatter{1, 1, 1}; // light sent another way
    float ahead = .82f;                    // mean cosine of the lobe forward
    std::array<float, 3> absorb{};         // light lost for good
    float back = -.3f;                     // and of the lobe back
    std::array<float, 3> glow{};           // light of its own
    float share = .7f;                     // of the light in the lobe forward
};
static_assert(sizeof(Suspension) == 48);

constexpr int suspensionRows = 8;

// What every sky knows. A scene adds others as materials of type suspension.
// Both rows are chosen by eye. Real drops have a mean cosine near .85, and most
// of what looks like light sent back comes from many bounces.
inline const std::array<std::pair<std::string, Suspension>, 2> waterInAir{{
    {"drops", {{1, 1, 1}, .82f, {}, -.3f, {}, .7f}},
    {"ice", {{1, 1, 1}, .80f, {}, -.25f, {}, .62f}},
}};

} // namespace parametric
