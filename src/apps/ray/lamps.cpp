// The lamps of a landscape in one list, as in field/lamps.glsl: lamps, glowing
// spheres, point lights, spotlights, and the surfaces that they light.
#include "lamp_ground.h"
#include "live_land.h"
#include "world_tree.h"
#include <QVulkanFunctions>
#include <cstring>
#include <future>

using lamp_tree::Lamp, lamp_tree::Vec, lamp_tree::pi;

namespace {
// Full sunlight is about 100,000 lux and 3.3 in a scene with a sun of 3.6.
constexpr float lux = 1 / 30000.f;
constexpr float moonlight = .1f * lux; // the least light that a place has at night
constexpr uint32_t most = 4096, mostSoft = 8192, room = 2 * (most + mostSoft);
QVector3D wide(const Vec& v) { return {v[0], v[1], v[2]}; }
Vec narrow(const QVector3D& v) { return {v.x(), v.y(), v.z()}; }
} // namespace

struct RayRenderer::WorldTree::Bounces {
    std::vector<Lamp> of;               // the lamps that soft belongs to
    std::vector<Lamp> soft;             // lit ground, in the scene as it was at the start
    std::vector<Lamp> next;
    std::optional<LampGround> ground;   // only for the thread
    std::future<lamp_tree::Bounced> job;
};

void RayRenderer::WorldTree::createLamps() {
    r.createBuffer(16 + room * sizeof(Lamp), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, lamps, lampMemory);
    lampsWritten = false;
    if (!r.m_land) return;
    bounces = std::make_shared<Bounces>();
    bounces->ground.emplace(r.m_land->land, r.m_land->planet, r.m_land->start);
}

void RayRenderer::WorldTree::recordLamps(VkCommandBuffer cmd) {
    std::vector<Lamp> all;
    // light is over the square of the distance, averaged over all directions
    const auto add = [&](QVector3D at, float radius, QVector3D light, float focus, QVector3D aim) {
        // Other scenes with many copies keep their own way to light.
        if (r.m_lights.haze() <= 0 || all.size() >= most || light.isNull()) return;
        uint32_t own = uint32_t(all.size() + 1) * 0x9e3779b9u, bits[3];
        std::memcpy(bits, &at, 12);
        for (auto b : bits) own = (own ^ b) * 0x01000193u, own ^= own >> 15;
        all.push_back({narrow(at), radius, narrow(light), focus, narrow(aim), own, 0, 0, 0, lamp_tree::peakOf(focus)});
    };
    // A color keeps its share of the light that an eye sees.
    for (const auto& l : r.m_lights.lamps) {
        const QVector3D rgb(l.rgb[0], l.rgb[1], l.rgb[2]);
        add({l.at[0], l.at[1], l.at[2]}, l.radius, rgb * (l.lumens * lux / (4 * pi) / std::max(1e-3f, lamp_tree::bright(narrow(rgb)))),
            lamp_tree::focusOf(l.beam * pi / 360), {l.aim[0], l.aim[1], l.aim[2]});
    }
    for (const auto& l : r.m_lights.pointLights)
        if (l.type == 1) add({l.dirX, l.dirY, l.dirZ}, .05f, QVector3D(l.r, l.g, l.b) * l.intensity, 0, {});
    for (const auto& l : r.m_lights.spotLights) {
        const float focus = lamp_tree::focusOf(std::acos(std::clamp((l.cosInner + l.cosOuter) / 2, -1.f, 1.f)));
        add({l.posX, l.posY, l.posZ}, .05f, QVector3D(l.r, l.g, l.b) * (l.intensity / lamp_tree::peakOf(focus)), focus, {l.dirX, l.dirY, l.dirZ});
    }
    for (const auto& e : r.m_lights.emissiveLights) {
        const auto& p = r.m_csgScene.primitives()[e.primitiveIndex];
        if (p.type != uint32_t(parametric::CSGPrimType::Sphere)) continue;
        const auto& m = r.m_materials.materials()[r.m_csgScene.nodes()[e.nodeIndex].materialId];
        const float radius = p.param0 * r.m_csgScene.transforms()[e.primitiveIndex].scale;
        add({p.x, p.y, p.z}, radius, QVector3D(m.r, m.g, m.b) * (m.emissive * radius * radius), 0, {});
    }
    // A thread follows the light from surface to surface. Until it is done, or
    // when lamps move, what it found last stays.
    if (bounces) {
        auto& b = *bounces;
        const auto same = [](const std::vector<Lamp>& x, const std::vector<Lamp>& y) { return x.size() == y.size() && (x.empty() || !std::memcmp(x.data(), y.data(), x.size() * sizeof(Lamp))); };
        if (b.job.valid() && (r.m_capturePending || b.job.wait_for(std::chrono::seconds(0)) == std::future_status::ready)) {
            auto found = b.job.get();
            b.soft = std::move(found.soft), b.of = std::move(b.next);
            if (b.soft.size() > mostSoft) b.soft.resize(mostSoft);
            if (qEnvironmentVariableIsSet("RAY_LOG_LAND")) printf("lamps %zu, lit ground %zu, %d bounces, %d rays\n", b.of.size(), b.soft.size(), found.deepest, found.casts);
        }
        if (all.empty()) b.soft.clear(), b.of.clear();
        else if (!b.job.valid() && !same(all, b.of)) {
            b.next = all;
            b.job = std::async(std::launch::async, [&b, list = all] { return lamp_tree::follow(list, [&b](const Vec& from, const Vec& d) { return b.ground->cast(from, d); }, moonlight); });
            if (r.m_capturePending) b.job.wait();
        }
        all.insert(all.end(), b.soft.begin(), b.soft.end());
    }
    if (r.m_land && r.m_land->planet)
        for (auto& l : all) {
            l.at = narrow(r.m_land->frame.toScene(r.m_land->start.toWorld(wide(l.at))));
            l.aim = narrow(r.m_land->frame.fromScene(r.m_land->start, wide(l.aim)));
        }
    // A new view has places without answers.
    if (lampSettling) --lampSettling;
    if (!r.m_frameIndex && !all.empty()) lampSettling = std::max(lampSettling, 60);
    // Most of the time nothing has changed.
    const auto* raw = reinterpret_cast<const char*>(all.data());
    if (lampsWritten && lampBytes.size() == all.size() * sizeof(Lamp) && std::equal(lampBytes.begin(), lampBytes.end(), raw)) return;
    lampsWritten = true;
    lampBytes.assign(raw, raw + all.size() * sizeof(Lamp));
    if (!all.empty() || lampCount) lampSettling = std::max(lampSettling, 60); // shadows need about 50 frames
    groundLit = std::count_if(all.begin(), all.end(), [](const Lamp& l) { return l.soft; });
    lampsLit = all.size() - groundLit;
    const auto tree = lamp_tree::trees(all);
    lampCount = uint32_t(tree.size());
    std::vector<char> bytes(16 + tree.size() * sizeof(Lamp));
    std::memcpy(bytes.data(), &lampCount, 4);
    if (lampCount) std::memcpy(bytes.data() + 16, tree.data(), tree.size() * sizeof(Lamp));
    updateStorage(r.m_devFuncs, cmd, lamps, bytes.size(), bytes.data());
    // What is still in the queue counts lamps by their places in the old list.
    clearAsked(cmd);
}

bool RayRenderer::lampsSettling() const {
    return m_worldTree && (m_worldTree->lampSettling || (m_worldTree->bounces && m_worldTree->bounces->job.valid()));
}
