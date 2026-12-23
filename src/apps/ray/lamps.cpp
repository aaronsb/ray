// The lamps of a landscape in one list, as in field/lamps.glsl: lamps, glowing
// spheres, point lights and spotlights.
#include "live_land.h"
#include "world_tree.h"
#include <QVulkanFunctions>
#include <cmath>
#include <cstring>

namespace {
// Full sunlight is about 100,000 lux and 3.3 in a scene with a sun of 3.6.
constexpr float lux = 1 / 30000.f;

struct GPULamp {
    float at[3], radius, light[3], focus, aim[3];
    uint32_t own;
    float reach;
    uint32_t next, soft;
    float peak;
};
static_assert(sizeof(GPULamp) == 64);
constexpr uint32_t most = 4096; // with one patch of lit ground for each, and the groups above them
constexpr float pi = 3.14159265f;

// So that the beam is half as bright this far from its middle, in radians.
float focusOf(float half) { return half <= 0 || half >= 3.1415f ? 0 : std::log(2.f) / (1 - std::cos(half)); }
// The middle of a beam against the mean over all directions, as in beamShare.
float peakOf(float focus) { return focus > 0 ? .98f * 2 * focus / (1 - std::exp(-2 * focus)) + .02f : 1; }
// How long the mean of all directions of a beam is, and back. Beams merge by
// their means, so a ring of floodlights becomes a lamp for all sides.
float lengthOf(float focus) { return focus < 1e-3f ? focus / 3 : 1 / std::tanh(focus) - 1 / focus; }
float focusFrom(float length) { return length < 1e-3f ? 0 : length * (3 - length * length) / std::max(1e-4f, 1 - length * length); }

float bright(const GPULamp& l) { return .2126f * l.light[0] + .7152f * l.light[1] + .0722f * l.light[2]; }

// Splits lamps along the widest side of their box until each stands alone, and
// writes the group before its parts.
void grow(std::vector<GPULamp>& in, size_t from, size_t to, std::vector<GPULamp>& out) {
    if (to - from == 1) {
        out.push_back(in[from]);
        out.back().next = uint32_t(out.size());
        return;
    }
    float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f}, total = 0;
    GPULamp group{};
    float mean[3]{};
    for (size_t i = from; i < to; ++i) {
        const auto& l = in[i];
        const float w = bright(l), length = lengthOf(l.focus);
        total += w;
        group.own = (group.own ^ l.own) * 0x01000193u;
        for (int k = 0; k < 3; ++k) {
            lo[k] = std::min(lo[k], l.at[k]), hi[k] = std::max(hi[k], l.at[k]);
            group.at[k] += w * l.at[k], group.light[k] += l.light[k], mean[k] += w * length * l.aim[k];
        }
    }
    for (int k = 0; k < 3; ++k) group.at[k] /= total, mean[k] /= total;
    const float length = std::hypot(mean[0], mean[1], mean[2]);
    group.focus = focusFrom(length);
    for (int k = 0; k < 3 && length > 0; ++k) group.aim[k] = mean[k] / length;
    group.soft = 1;
    for (size_t i = from; i < to; ++i) {
        const auto& l = in[i];
        group.reach = std::max(group.reach, std::hypot(l.at[0] - group.at[0], l.at[1] - group.at[1], l.at[2] - group.at[2]) + l.radius);
        group.radius = std::max(group.radius, l.radius);
        group.peak = std::max(group.peak, l.peak);
        group.soft &= l.soft;
    }
    group.radius = std::max(group.radius, .5f * group.reach);
    group.reach = std::max(group.reach, 1e-3f);
    const size_t at = out.size();
    out.push_back(group);
    int side = 0;
    for (int k = 1; k < 3; ++k)
        if (hi[k] - lo[k] > hi[side] - lo[side]) side = k;
    const size_t half = (from + to) / 2;
    std::nth_element(in.begin() + long(from), in.begin() + long(half), in.begin() + long(to), [&](const auto& a, const auto& b) { return a.at[side] < b.at[side]; });
    grow(in, from, half, out);
    grow(in, half, to, out);
    out[at].next = uint32_t(out.size());
}
} // namespace

void RayRenderer::WorldTree::createLamps() {
    r.createBuffer(16 + 4 * most * sizeof(GPULamp), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, lamps, lampMemory);
    lampBytes.clear();
}

void RayRenderer::WorldTree::recordLamps(VkCommandBuffer cmd) {
    std::vector<GPULamp> all;
    const bool ball = r.m_land && r.m_land->planet;
    const auto place = [&](QVector3D p) { return ball ? r.m_land->frame.toScene(r.m_land->start.toWorld(p)) : p; };
    const auto turned = [&](QVector3D d) { return ball ? r.m_land->frame.fromScene(r.m_land->start, d) : d; };
    // light is over the square of the distance, averaged over all directions
    const auto add = [&](QVector3D at, float radius, QVector3D light, float focus, QVector3D aim) {
        // Other scenes with many copies keep their own way to light.
        if (r.m_lights.haze() <= 0 || all.size() >= most || light.isNull()) return;
        uint32_t own = uint32_t(all.size() + 1) * 0x9e3779b9u, bits[3];
        std::memcpy(bits, &at, 12);
        for (auto b : bits) own = (own ^ b) * 0x01000193u, own ^= own >> 15;
        at = place(at), aim = turned(aim);
        all.push_back({{at.x(), at.y(), at.z()}, radius, {light.x(), light.y(), light.z()}, focus, {aim.x(), aim.y(), aim.z()}, own, 0, 0, 0, peakOf(focus)});
    };
    // A color keeps its share of the light that an eye sees.
    for (const auto& l : r.m_lights.lamps) {
        const QVector3D rgb(l.rgb[0], l.rgb[1], l.rgb[2]);
        const float seen = QVector3D::dotProduct(rgb, {.2126f, .7152f, .0722f});
        add({l.at[0], l.at[1], l.at[2]}, l.radius, rgb * (l.lumens * lux / (4 * pi) / std::max(1e-3f, seen)), focusOf(l.beam * pi / 360), {l.aim[0], l.aim[1], l.aim[2]});
    }
    for (const auto& l : r.m_lights.pointLights)
        if (l.type == 1) add({l.dirX, l.dirY, l.dirZ}, .05f, QVector3D(l.r, l.g, l.b) * l.intensity, 0, {});
    for (const auto& l : r.m_lights.spotLights) {
        const float focus = focusOf(std::acos(std::clamp((l.cosInner + l.cosOuter) / 2, -1.f, 1.f)));
        add({l.posX, l.posY, l.posZ}, .05f, QVector3D(l.r, l.g, l.b) * (l.intensity / peakOf(focus)), focus, {l.dirX, l.dirY, l.dirZ});
    }
    for (const auto& e : r.m_lights.emissiveLights) {
        const auto& p = r.m_csgScene.primitives()[e.primitiveIndex];
        if (p.type != uint32_t(parametric::CSGPrimType::Sphere)) continue;
        const auto& m = r.m_materials.materials()[r.m_csgScene.nodes()[e.nodeIndex].materialId];
        const float radius = p.param0 * r.m_csgScene.transforms()[e.primitiveIndex].scale;
        add({p.x, p.y, p.z}, radius, QVector3D(m.r, m.g, m.b) * (m.emissive * radius * radius), 0, {});
    }
    // The ground gives back a part of what falls on it, as a soft lamp that
    // shines up. A lamp for all sides sends half of its light down.
    if (r.m_land)
        for (size_t i = 0, count = all.size(); i < count; ++i) {
            const auto l = all[i];
            const bool beam = l.focus > .5f;
            const float down = beam ? l.aim[1] : -1;
            if (down > -.15f) continue;
            auto& high = lampHeights[l.own];
            if (high == 0) high = std::max(.05f, l.at[1] - r.m_land->height(l.at[0], l.at[2]));
            const float far = high / -down, half = beam ? std::acos(std::max(-1.f, 1 - std::log(2.f) / l.focus)) : 1.1f;
            if (far > 500) continue;
            GPULamp soft{};
            soft.at[0] = l.at[0] + (beam ? far * l.aim[0] : 0), soft.at[1] = l.at[1] - high + .3f, soft.at[2] = l.at[2] + (beam ? far * l.aim[2] : 0);
            soft.radius = far * std::tan(std::min(half, 1.1f));
            const float back[3] = {.24f, .21f, .10f}, share = beam ? .9f : .5f;
            for (int k = 0; k < 3; ++k) soft.light[k] = l.light[k] * back[k] * share;
            soft.focus = 2.3f, soft.aim[1] = 1; // about as a white sheet of paper does
            soft.own = l.own * 0x9e3779b9u + 1, soft.soft = 1, soft.peak = peakOf(soft.focus);
            all.push_back(soft);
        }
    if (!all.empty()) {
        std::vector<GPULamp> tree;
        tree.reserve(2 * all.size());
        grow(all, 0, all.size(), tree);
        all = std::move(tree);
    }
    lampCount = uint32_t(all.size());
    std::vector<char> bytes(16 + all.size() * sizeof(GPULamp));
    std::memcpy(bytes.data(), &lampCount, 4);
    if (lampCount) std::memcpy(bytes.data() + 16, all.data(), all.size() * sizeof(GPULamp));
    if (bytes == lampBytes) return;
    lampBytes = bytes;
    updateStorage(r.m_devFuncs, cmd, lamps, bytes.size(), bytes.data());
}
