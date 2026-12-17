#pragma once

#include "scene/scene_loader.h"
#include <cstddef>

// Binding 13, std430. Both layouts start with VkDispatchIndirectCommand,
// demand, four tier counts and the work lists
// (shaders/includes/field/cache.glsl).
struct LightField {
    static constexpr size_t budget = 192;
    static constexpr size_t queue = (8 + 4 * budget) * 4;
    static constexpr size_t capacity = 65536;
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
    static constexpr size_t surfaceBytes = pathOffset + glossCapacity * 64;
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

    bool room = false;
    bool clear = true, relight = false;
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
