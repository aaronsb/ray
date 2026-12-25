#pragma once

#include "scene/scene_loader.h"
#include <cstddef>

// Binding 13, std430. Both layouts start with VkDispatchIndirectCommand,
// demand, four tier counts and the work lists
// (shaders/includes/field/cache.glsl).
struct LightField {
    static constexpr size_t budget = 768; // of patches in a frame, 192 in the projection room
    static constexpr size_t queue = (8 + 4 * budget) * 4;
    static constexpr size_t capacity = 262144;
    static constexpr size_t record = 32;
    static constexpr size_t glossOffset = queue + capacity * (record + 2 * 32);
    static constexpr size_t glossBudget = 2048;
    static constexpr size_t glossCapacity = 131072;
    static constexpr size_t glossTiers = 3;
    static constexpr size_t glossCounters = (1 + glossTiers) * 4;
    static constexpr size_t glossSlots = glossTiers * glossBudget;
    // Align the first Gloss record to a std430 vec3 boundary after the counters.
    static constexpr size_t glossData = glossOffset + glossCounters + (glossSlots + glossCapacity) * 4;
    static_assert(glossData % 16 == 0);
    static constexpr size_t pathOffset = glossData + (glossCapacity + glossSlots) * 64;
    static constexpr size_t opticalOffset = pathOffset + glossCapacity * 64;
    // Dump the four per-frame counters, leaving the large GPU cache resident.
    static constexpr size_t surfaceBytes = opticalOffset + 16;
    static constexpr size_t opticalCapacity = 524288;
    static constexpr size_t opticalBudget = 65536;
    // A probe job shares the field's frame clock and pose changes. Its
    // work unit is a rasterized cube face, not an individual ray.
    struct ProbeSchedule {
        static constexpr uint32_t side = 128, faceWords = 2 * side * side;
        using Point = parametric::Vec3;
        struct Target {
            Point center, sampled;
            float diameter = 0;
            uint32_t slot = 0, waiting = 0;
        };
        struct Entry { uint32_t offset = 0, pose = 0; };
        std::vector<Target> targets;
        std::vector<Entry> table;
        uint32_t active = UINT32_MAX, scratch = 0, face = 0;
        Point origin;
        bool pending = false, dirty = false;
        void init(size_t count, uint32_t base) {
            table.resize(count);
            targets.resize(count);
            scratch = base + 2 * count;
            for (auto& t : targets) {
                t.slot = scratch;
                scratch += 6 * faceWords;
            }
            dirty = true;
        }
        void request(uint32_t index, Point center, float diameter) {
            auto& t = targets[index];
            t.center = center;
            t.diameter = std::max(.001f, diameter);
        }
        // Keep the same origin for an entire cube, even during a fast drop.
        // A pure rotation needs no capture since directions are world-space.
        bool schedule(Point eye, Point forward, float pixelsPerRadian) {
            float best = -1;
            uint32_t next = UINT32_MAX;
            for (uint32_t i = 0; i < targets.size(); ++i) {
                auto& t = targets[i];
                if (!t.diameter) {
                    if (active == i) { active = UINT32_MAX; face = 0; }
                    if (table[i].offset) { table[i] = {}; dirty = true; }
                    t.waiting = 0;
                    continue;
                }
                auto delta = t.center-eye;
                float distance = std::max(.001f, delta.length());
                float travel = (t.center-t.sampled).length();
                float shift = (delta.normalized()-(t.sampled-eye).normalized()).length();
                // Include radial travel, which can leave the bearing unchanged.
                float motion = std::max(shift, travel/distance);
                bool hole = !table[i].offset;
                if (!hole && (travel < .02f*t.diameter || motion*pixelsPerRadian < 1.f)) {
                    t.waiting = 0;
                    continue;
                }
                // Match the angular diameter tiers in glossPriority. Aging
                // keeps a continuously moving foreground from starving a small object.
                float apparent = t.diameter/distance;
                float tier = apparent >= .16f ? 3.f : apparent >= .04f ? 2.f : 1.f;
                float score = tier + (hole ? 3.f : std::min(2.f, motion*12.f));
                if (parametric::dot(delta,forward) < 0) score *= .25f;
                score += ++t.waiting / 24.f;
                if (score > best) { best = score; next = i; }
            }
            if (active == UINT32_MAX && next != UINT32_MAX) {
                active = next;
                origin = targets[active].center;
            }
            pending = active != UINT32_MAX;
            return pending;
        }
        void finishFace(uint32_t pose) {
            if (++face < 6) return;
            auto& t = targets[active];
            std::swap(t.slot,scratch);
            table[active] = {t.slot,pose};
            t.sampled = origin;
            t.waiting = 0;
            dirty = true;
            active = UINT32_MAX;
            face = 0;
        }
    } probes;
    static constexpr size_t opticalBytes = (opticalCapacity + opticalBudget) * (64 + 4);
    // Last-frame changes and per-collector paths share this 8 x 8 x 8 grid.
    struct Changes {
        float origin[4]{}, scale[4]{};
        uint32_t words[16]{};
    } changes;
    static_assert(sizeof(Changes) == 96);
    static constexpr size_t stats = 1024 * 8 * 4;
    static constexpr size_t direct = 5 * 256 * 256 * 4;
    static constexpr size_t layer = 5 * 512 * 512 * 4;
    static constexpr size_t patches = 5 * 32 * 32 * record;
    static constexpr size_t glassOffset = queue + stats + direct + layer;
    static constexpr size_t glassBytes = 4 * layer + patches;
    static constexpr size_t roomBytes = glassOffset + glassBytes + 2 * direct + 336 * 32;

    bool room = false, optics = false;
    bool clear = true, relight = false;
    bool follow = false; // lights moved this frame and nothing else
    bool remembered = false; // and only lamps that the light memory covers
    uint32_t lightFrame = 0; // the frame they last did, plus one, or 0 for never
    bool coverage = false, bounce = false, flux = false, shifted = false, polished = false;
    uint32_t frame = 0, glassFrame = 0, pose = 0;

    size_t bytes() const { return room ? roomBytes : surfaceBytes; }
    uint32_t flags(bool statsEnabled) const {
        return uint32_t(coverage) | (flux ? 2u : 0u) | (shifted ? 4u : 0u) | (statsEnabled ? 8u : 0u) |
               (polished ? 16u : 0u) | (bounce ? 32u : 0u);
    }

    // The closed-form room projection has a strict chart contract. Never
    // infer this from a file name or object count alone. An edit outside
    // that contract uses general visibility and the world-space cache.
    static bool supportsRoom(const parametric::SceneData& scene) {
        using namespace parametric;
        const auto& csg = scene.csg;
        if (csg.nodeCount() != 8 || csg.primitiveCount() != 8 || csg.rootCount() != 8 || scene.physics.active() ||
            !scene.render.caustics || !scene.patchInstances.empty() || scene.floor.enabled ||
            !scene.animated.empty() || scene.render.aperture != 0 || scene.lights.sun.intensity != 0 ||
            scene.lights.sun.ambient != 0 || scene.lights.pointLightCount() || scene.lights.spotLightCount() ||
            scene.background.r || scene.background.g || scene.background.b)
            return false;
        constexpr float chart[8][6] = {{0, -.05f, 0, 2.5f, .05f, 2.5f},     {0, 5.05f, 0, 2.5f, .05f, 2.5f},
                                       {0, 2.5f, -2.55f, 2.5f, 2.5f, .05f}, {-2.55f, 2.5f, 0, .05f, 2.5f, 2.5f},
                                       {2.55f, 2.5f, 0, .05f, 2.5f, 2.5f},  {0, 4.99f, 0, .65f, .01f, .65f},
                                       {-1, .8f, .5f, .8f, 0, 0},           {1, .8f, -.5f, .8f, 0, 0}};
        for (unsigned i = 0; i < 8; ++i) {
            const auto& node = csg.nodes()[i];
            if (csg.roots()[i] != i || node.type != uint32_t(CSGNodeType::Primitive) || node.left >= 8 ||
                node.materialId >= scene.materials.count())
                return false;
            const auto& p = csg.primitives()[node.left];
            const auto& t = csg.transforms()[node.left];
            const auto& m = scene.materials.materials()[node.materialId];
            const auto type = i < 5    ? MaterialType::Diffuse
                              : i == 5 ? MaterialType::Emissive
                              : i == 6 ? MaterialType::Metal
                                       : MaterialType::Glass;
            const auto& v = chart[i];
            if (m.type != uint32_t(type) || (i == 7 && m.ior < 1) ||
                p.type != uint32_t(i < 6 ? CSGPrimType::Box : CSGPrimType::Sphere) || t.rotX || t.rotY || t.rotZ ||
                t.scale != 1 || p.x != v[0] || p.y != v[1] || p.z != v[2] || p.param0 != v[3] ||
                p.param1 != v[4] || p.param2 != v[5])
                return false;
        }
        return true;
    }
};
