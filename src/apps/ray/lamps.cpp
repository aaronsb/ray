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
};
static_assert(sizeof(GPULamp) == 48);
constexpr uint32_t most = 1024;

// So that the beam is half as bright this far from its middle, in radians.
float focusOf(float half) { return half <= 0 || half >= 3.1415f ? 0 : std::log(2.f) / (1 - std::cos(half)); }
// The middle of a beam against the mean over all directions, as in beamShare.
float peak(float focus) { return focus > 0 ? .98f * 2 * focus / (1 - std::exp(-2 * focus)) + .02f : 1; }
} // namespace

void RayRenderer::WorldTree::createLamps() {
    r.createBuffer(16 + most * sizeof(GPULamp), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, lamps, lampMemory);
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
        all.push_back({{at.x(), at.y(), at.z()}, radius, {light.x(), light.y(), light.z()}, focus, {aim.x(), aim.y(), aim.z()}, own});
    };
    // A color keeps its share of the light that an eye sees.
    for (const auto& l : r.m_lights.lamps) {
        const QVector3D rgb(l.rgb[0], l.rgb[1], l.rgb[2]);
        const float seen = QVector3D::dotProduct(rgb, {.2126f, .7152f, .0722f});
        add({l.at[0], l.at[1], l.at[2]}, l.radius, rgb * (l.lumens * lux / (4 * 3.14159265f) / std::max(1e-3f, seen)), focusOf(l.beam * 3.14159265f / 360), {l.aim[0], l.aim[1], l.aim[2]});
    }
    for (const auto& l : r.m_lights.pointLights)
        if (l.type == 1) add({l.dirX, l.dirY, l.dirZ}, .05f, QVector3D(l.r, l.g, l.b) * l.intensity, 0, {});
    for (const auto& l : r.m_lights.spotLights) {
        const float focus = focusOf(std::acos(std::clamp((l.cosInner + l.cosOuter) / 2, -1.f, 1.f)));
        add({l.posX, l.posY, l.posZ}, .05f, QVector3D(l.r, l.g, l.b) * (l.intensity / peak(focus)), focus, {l.dirX, l.dirY, l.dirZ});
    }
    for (const auto& e : r.m_lights.emissiveLights) {
        const auto& p = r.m_csgScene.primitives()[e.primitiveIndex];
        if (p.type != uint32_t(parametric::CSGPrimType::Sphere)) continue;
        const auto& m = r.m_materials.materials()[r.m_csgScene.nodes()[e.nodeIndex].materialId];
        const float radius = p.param0 * r.m_csgScene.transforms()[e.primitiveIndex].scale;
        add({p.x, p.y, p.z}, radius, QVector3D(m.r, m.g, m.b) * (m.emissive * radius * radius), 0, {});
    }
    lampCount = uint32_t(all.size());
    std::vector<char> bytes(16 + all.size() * sizeof(GPULamp));
    std::memcpy(bytes.data(), &lampCount, 4);
    if (lampCount) std::memcpy(bytes.data() + 16, all.data(), all.size() * sizeof(GPULamp));
    if (bytes == lampBytes) return;
    lampBytes = bytes;
    updateStorage(r.m_devFuncs, cmd, lamps, bytes.size(), bytes.data());
}
