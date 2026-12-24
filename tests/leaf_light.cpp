// The light that a merged splat sends to a viewer, against the sum over the
// leaves that it stands for. The shader's own code runs here, on groups that
// the viewer's own code has merged.
#include "../src/apps/ray/splat_levels.h"
#include <cstdio>
#include <functional>
#include <random>

namespace glsl {
struct vec2 {
    float x, y;
    vec2(float v) : x(v), y(v) {}
    vec2(float x, float y) : x(x), y(y) {}
};
using vec3 = QVector3D;
static vec2 operator*(float a, vec2 b) { return {a * b.x, a * b.y}; }
static vec2 operator*(vec2 a, float b) { return {a.x * b, a.y * b}; }
static vec2 operator/(vec2 a, float b) { return {a.x / b, a.y / b}; }
static vec2 max(vec2 a, vec2 b) { return {std::max(a.x, b.x), std::max(a.y, b.y)}; }
static float dot(const vec3& a, const vec3& b) { return vec3::dotProduct(a, b); }
static float mix(float a, float b, float t) { return a + (b - a) * t; }
static float clamp(float x, float low, float high) { return std::clamp(x, low, high); }
static float max(float a, float b) { return std::max(a, b); }
static float min(float a, float b) { return std::min(a, b); }
using std::abs, std::asin, std::sqrt;
#include "../shaders/includes/leaf_light.glsl"
} // namespace glsl

int main() {
    std::mt19937 random(5);
    std::normal_distribution<float> any;
    std::uniform_real_distribution<float> part;
    const auto direction = [&] { return QVector3D(any(random), any(random), any(random)).normalized(); };
    const auto tilted = [&](const QVector3D& n, float by) { return (n + by * QVector3D(any(random), any(random), any(random))).normalized(); };
    const QVector3D up(0, 1, 0);
    const auto unpacked = [](uint32_t n) { // as primaryNormal in primary.glsl
        QVector3D v(float(int16_t(n)) / 32767, float(int16_t(n >> 16)) / 32767, 0);
        v.setZ(1 - std::abs(v.x()) - std::abs(v.y()));
        if (v.z() < 0) v = QVector3D((1 - std::abs(v.y())) * (v.x() < 0 ? -1 : 1), (1 - std::abs(v.x())) * (v.y() < 0 ? -1 : 1), v.z());
        return v.normalized();
    };
    const struct { const char* what; float most; std::function<QVector3D()> facing; } groups[]{
        {"flat", .001f, [&] { return up; }},
        {"nearly flat", .03f, [&] { return tilted(up, .15f); }},
        {"lying", .04f, [&] { return tilted(up, .4f); }},
        // One direction and a spread cannot tell these from others. That is a limit of
        // the splat, and the light is no better or worse than without this formula.
        {"hanging", .37f, [&] { return tilted(QVector3D(any(random), 0, any(random)).normalized(), .1f); }},
        {"any way", .02f, direction}};
    std::vector<QVector3D> ways;
    for (int i = 0; i < 40; ++i) ways.push_back(direction());
    int bad = 0;
    for (const auto& group : groups) {
        std::vector<SplatLevels::Triangle> leaves;
        for (int i = 0; i < 4096; ++i) {
            const QVector3D n = group.facing(), u = QVector3D::crossProduct(n, direction()).normalized(), v = QVector3D::crossProduct(n, u);
            const QVector3D at(part(random), part(random), part(random));
            leaves.push_back({at, at + .02f * u, at + .02f * v, uint32_t(i & 1)}); // two materials, so that no two halves of a quad come together
        }
        SplatLevels built;
        built.build(leaves, packNormal);
        const auto& last = built.levels.back();
        double off[2]{}, whole = 0, most = 0;
        for (uint32_t k = last.first; k < last.first + last.count; ++k) {
            const auto& s = built.splats[k];
            for (const auto& eye : ways) for (const auto& light : ways) {
                double sent[2]{};
                for (const auto& leaf : leaves) {
                    if (leaf.material != s.material) continue;
                    const QVector3D n = QVector3D::crossProduct(leaf.b - leaf.a, leaf.c - leaf.a);
                    const double area = .5 * n.length(), a = QVector3D::dotProduct(n.normalized(), eye), b = QVector3D::dotProduct(n.normalized(), light);
                    sent[a * b < 0] += area * std::abs(a * b);
                }
                QVector3D n = unpacked(s.normal);
                if (QVector3D::dotProduct(n, eye) < 0) n = -n; // as placeLevel does
                const float facing = glsl::mix(std::abs(QVector3D::dotProduct(n, eye)), .5f, s.spread);
                const auto share = glsl::leafShares(n, s.spread, eye, light);
                const double got[2]{s.area * facing * share.x, s.area * facing * share.y};
                for (int side : {0, 1}) off[side] += std::abs(got[side] - sent[side]);
                whole += sent[0] + sent[1];
                most = std::max(most, (got[0] + got[1]) / (s.area * std::min(facing, glsl::mix(std::abs(QVector3D::dotProduct(n, light)), .5f, s.spread))));
            }
        }
        const double error = (off[0] + off[1]) / whole;
        const bool ok = error <= group.most && most < 1.0001;
        printf("%s%s leaves: off by %.2f %% (sent back %.2f %%, passed on %.2f %%), at most %.4f of what they catch or show\n", ok ? "" : "wrong: ", group.what,
               100 * error, 100 * off[0] / whole, 100 * off[1] / whole, most);
        bad += !ok;
    }
    return bad != 0;
}
