// The lamps of a landscape in one list, as in field/lamps.glsl: lamps, point
// lights, spotlights, glowing shapes, and the surfaces that they light.
#include "lamp_ground.h"
#include "live_fall.h"
#include "live_land.h"
#include "world_tree.h"
#include <QVulkanFunctions>
#include <cstring>
#include <future>

using lamp_tree::Lamp, lamp_tree::Kind, lamp_tree::Vec, lamp_tree::pi;

namespace {
using lamp_tree::lux;
constexpr float moonlight = .1f * lux; // the least light that a place has at night
constexpr uint32_t room = 2 * (lamp_tree::mostLamps + lamp_tree::mostSoft + Fall::mostLamps); // with the groups
QVector3D wide(const Vec& v) { return {v[0], v[1], v[2]}; }
Vec narrow(const QVector3D& v) { return {v.x(), v.y(), v.z()}; }
bool same(const std::vector<Lamp>& x, const std::vector<Lamp>& y) { return x.size() == y.size() && (x.empty() || !std::memcmp(x.data(), y.data(), x.size() * sizeof(Lamp))); }
} // namespace

struct RayRenderer::WorldTree::Bounces {
    std::vector<Lamp> of;               // the lamps that soft belongs to
    std::vector<Lamp> soft;             // lit ground, in the scene as it was at the start
    std::vector<Lamp> next;
    std::optional<LampGround> ground;   // only for the thread
    std::future<lamp_tree::Bounced> job;
};

// The lamps of the scene before this frame, without and with the times when
// they moved.
struct RayRenderer::WorldTree::Known {
    std::vector<Lamp> asked, lamps;
    uint32_t time = 0;
};

void RayRenderer::WorldTree::createLamps() {
    r.createBuffer(16 + room * sizeof(Lamp), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, lamps, lampMemory);
    lampsWritten = false;
    known = std::make_shared<Known>();
    if (!r.m_land) return;
    bounces = std::make_shared<Bounces>();
    bounces->ground.emplace(r.m_land->land, r.m_land->planet, r.m_land->placement);
}

void RayRenderer::WorldTree::recordLamps(VkCommandBuffer cmd) {
    std::vector<Lamp> all;
    bool lit = false;
    // light is over the square of the distance, averaged over all directions.
    // Dark lamps stay in the list, so that nothing changes for the others.
    const auto add = [&](Kind kind, size_t index, QVector3D at, float radius, QVector3D light, float focus, QVector3D aim) {
        // Other scenes with many copies keep their own way to light.
        if (r.m_lights.haze() <= 0 || all.size() >= size_t(lamp_tree::mostLamps)) return;
        Lamp l{};
        l.at = narrow(at), l.radius = radius, l.light = narrow(light), l.focus = focus, l.aim = narrow(aim);
        l.own = lamp_tree::ownOf(kind, index), l.peak = lamp_tree::peakOf(focus);
        all.push_back(l);
        lit |= !light.isNull();
    };
    // A color keeps its share of the light that an eye sees.
    for (size_t i = 0; i < r.m_lights.lamps.size(); ++i) {
        const auto& l = r.m_lights.lamps[i];
        const QVector3D rgb(l.rgb[0], l.rgb[1], l.rgb[2]);
        add(Kind::Lamp, i, {l.at[0], l.at[1], l.at[2]}, l.radius, rgb * (l.lumens * lux / (4 * pi) / std::max(1e-3f, lamp_tree::bright(narrow(rgb)))),
            lamp_tree::focusOf(l.beam * pi / 360), {l.aim[0], l.aim[1], l.aim[2]});
    }
    for (size_t i = 0; i < r.m_lights.pointLights.size(); ++i) {
        const auto& l = r.m_lights.pointLights[i];
        if (l.type == 1) add(Kind::Point, i, {l.dirX, l.dirY, l.dirZ}, .05f, QVector3D(l.r, l.g, l.b) * l.intensity, 0, {});
    }
    for (size_t i = 0; i < r.m_lights.spotLights.size(); ++i) {
        const auto& l = r.m_lights.spotLights[i];
        const float focus = lamp_tree::focusOf(std::max(lamp_tree::narrowest, std::acos(std::clamp((l.cosInner + l.cosOuter) / 2, -1.f, 1.f))));
        add(Kind::Spot, i, {l.posX, l.posY, l.posZ}, .05f, QVector3D(l.r, l.g, l.b) * (l.intensity / lamp_tree::peakOf(focus)), focus, {l.dirX, l.dirY, l.dirZ});
    }
    for (const auto& e : r.m_lights.emissiveLights) {
        using Type = parametric::CSGPrimType;
        const auto& p = r.m_csgScene.primitives()[e.primitiveIndex];
        const auto& t = r.m_csgScene.transforms()[e.primitiveIndex];
        const auto& m = r.m_materials.materials()[r.m_csgScene.nodes()[e.nodeIndex].materialId];
        // Other shapes light like a sphere with as much surface.
        const auto type = Type(p.type);
        const float radius = t.scale * (type == Type::Sphere ? p.param0 : std::sqrt(e.area / (4 * pi)));
        // Cylinders and cones stand on their place. The way up turns as in transforms.glsl.
        const float up = t.scale * (type == Type::Cylinder ? p.param1 / 2 : type == Type::Cone ? p.param1 / 3 : 0);
        const float sx = std::sin(t.rotX), cx = std::cos(t.rotX), sy = std::sin(t.rotY), cy = std::cos(t.rotY), sz = std::sin(t.rotZ), cz = std::cos(t.rotZ);
        const auto count = all.size();
        add(Kind::Shape, e.primitiveIndex, QVector3D(p.x, p.y, p.z) + up * QVector3D(-cy * sz, cx * cz - sx * sy * sz, cx * sy * sz + sx * cz), radius,
            QVector3D(m.r, m.g, m.b) * (m.emissive * radius * radius), 0, {});
        if (all.size() > count) all.back().shape = type != Type::Sphere;
    }
    if (!lit) all.clear();
    // Frames count anew when the light field starts anew.
    const uint32_t time = (r.m_field.clear ? 0 : r.m_field.frame) + 1;
    const auto recount = [&](std::vector<Lamp>& list) {
        for (auto& l : list) l.moved = std::min<uint32_t>(l.moved, time);
    };
    if (time < known->time) {
        recount(known->lamps);
        if (bounces) recount(bounces->soft);
    }
    known->time = time;
    const auto asked = all;
    if (!all.empty()) {
        if (same(asked, known->asked)) all = known->lamps;
        else lamp_tree::noteMoves(all, known->lamps, time);
        known->asked = asked, known->lamps = all;
    }
    // A thread follows the light from surface to surface. Until it is done, or
    // when lamps move, what it found last stays.
    if (bounces) {
        auto& b = *bounces;
        if (b.job.valid() && (r.m_capturePending || b.job.wait_for(std::chrono::seconds(0)) == std::future_status::ready)) {
            auto found = b.job.get();
            lamp_tree::noteMoves(found.soft, b.soft, time);
            b.soft = std::move(found.soft), b.of = std::move(b.next);
            if (qEnvironmentVariableIsSet("RAY_LOG_LAND")) printf("lamps %zu, lit ground %zu, %d bounces, %d rays\n", b.of.size(), b.soft.size(), found.deepest, found.casts);
        }
        if (!all.empty()) {
            if (!b.job.valid() && !same(asked, b.of)) {
                b.next = asked;
                b.job = std::async(std::launch::async, [&b, list = asked] { return lamp_tree::follow(list, [&b](const Vec& from, const Vec& d) { return b.ground->cast(from, d); }, moonlight); });
                if (r.m_capturePending) b.job.wait();
            }
            all.insert(all.end(), b.soft.begin(), b.soft.end());
        }
    }
    if (r.m_land && r.m_land->planet)
        for (auto& l : all) {
            l.at = narrow(r.m_land->frame.toScene(r.m_land->placement.toWorld(wide(l.at))));
            l.aim = narrow(r.m_land->frame.fromScene(r.m_land->placement, wide(l.aim)));
        }
    // Lamps that were thrown are already in the scene as it stands now. In the
    // one of the start they would jump by meters, thousands of kilometers away.
    if (r.m_falls && r.m_lights.haze() > 0) r.m_falls->lamps(time, all);
    // A new view has places without cached rays.
    if (lampSettling) --lampSettling;
    if (!r.m_frameIndex && !all.empty()) lampSettling = std::max(lampSettling, 60);
    // Most of the time nothing has changed.
    const auto* raw = reinterpret_cast<const char*>(all.data());
    if (lampsWritten && lampBytes.size() == all.size() * sizeof(Lamp) && std::equal(lampBytes.begin(), lampBytes.end(), raw)) return;
    lampsWritten = true;
    lampBytes.assign(raw, raw + all.size() * sizeof(Lamp));
    // Shadows need about 50 frames, and after a move the shader gives its
    // stored rays less weight for up to 128 more.
    const bool moving = std::any_of(all.begin(), all.end(), [&](const Lamp& l) { return l.moved && time - l.moved < 128; });
    if (!all.empty() || lampCount) lampSettling = std::max(lampSettling, moving ? 180 : 60);
    groundLit = std::count_if(all.begin(), all.end(), [](const Lamp& l) { return l.soft; });
    lampsLit = std::count_if(all.begin(), all.end(), [](const Lamp& l) { return !l.soft && lamp_tree::bright(l.light) > 0; });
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
