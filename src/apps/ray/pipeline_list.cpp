#include "pipeline_list.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <iterator>
#include <set>

namespace pipelines {
namespace {
// Passes of ray.comp that get a pipeline of their own, one line for each. All
// other passes go through the one for all.
enum When { Matte, Shares, ForBodies }; // where Kind::passes, there with shapes or meshes of the scene, or only with bodies
struct Pass {
    uint32_t number;
    When when;
    bool photons; // it lights with them, and does not just find out where things are
};
constexpr Pass passes[] = {
    {0, Matte, true},    // the picture. With shapes on a land these are two others
    {25, Matte, true},   // light on splats
    {26, Matte, false},  // which splats show
    {29, Matte, false},  // open sky
    {30, Matte, false},  // air
    {31, Matte, false},  // shadow rays
    {35, Matte, false},  // shafts of light
    {33, Shares, false}, // which pipeline draws which block
    {5, ForBodies, false},
    {7, ForBodies, false},
    {11, ForBodies, false},
};
constexpr uint32_t bodyPasses[] = {RAY_BODY_PASSES}; // from CMakeLists.txt
bool lightsFromPhotons(uint32_t pass) {
    const auto found = std::find_if(std::begin(passes), std::end(passes), [&](const Pass& p) { return p.number == pass; });
    return found == std::end(passes) || found->photons;
}
} // namespace

uint32_t pictureSteps(size_t images) {
    if (images <= 1) return 1;
    uint32_t steps = 256;
    while (steps < images) steps *= 2;
    return steps;
}

std::vector<Pipeline> of(const Kind& kind) {
    std::vector<Pipeline> all;
    const auto photons = [&] {
        if (kind.photons == Photons::None) return;
        // Photon deposits and camera gathers must use identical world-space cells.
        Pipeline forward{Shader::Photons, Role::Whole, {}, 1, 0};
        forward.constants.cell = kind.cell;
        all.push_back(forward);
        if (kind.photons != Photons::Forward) forward.mode = kind.photons == Photons::Solar ? 2 : 1, all.push_back(forward);
    };
    if (kind.room) {
        all.push_back({Shader::Room, Role::Whole, {}, 1, 0});
        photons();
        return all;
    }
    Constants whole;
    if (kind.photons != Photons::None) whole.cell = kind.cell;
    whole.booleanSolids = kind.booleanSolids;
    whole.meshAssets = kind.meshes;
    whole.probeSide = kind.probeSide;
    whole.imageTextures = kind.pictures > 1;
    whole.manyInstances = kind.many;
    whole.bringsMeshes = kind.land && kind.bringsMeshes;
    whole.hasLand = kind.land;
    whole.shapesMove = kind.land && kind.shapesMove; // others do not ask
    whole.show = kind.show;
    const auto add = [&](Role role, Constants c) {
        if (!lightsFromPhotons(c.onlyPass)) c.cell = Constants().cell;
        all.push_back({Shader::Ray, role, c, kind.pictures, 0});
    };
    // Bodies on a land only matter to some passes, which light and show the
    // picture. Those get a second version, each of its own, which is quicker to
    // make than all in one.
    std::set<uint32_t> withBodies;
    const auto forBodies = [&](Role role, Constants c) {
        c.bodies = 1;
        withBodies.insert(c.onlyPass);
        add(role, c);
    };
    const auto isForBodies = [](uint32_t pass) { return std::find(std::begin(bodyPasses), std::end(bodyPasses), pass) != std::end(bodyPasses); };
    add(Role::Whole, whole);
    if (kind.passes) {
        const bool shares = kind.land && (kind.shapes || kind.bringsMeshes);
        const auto make = [&](uint32_t pass, bool bare, bool matteShapes) {
            auto c = whole;
            c.onlyPass = pass, c.bare = bare, c.shares = shares, c.matteShapes = matteShapes;
            const bool shape = pass == 0 && !bare;
            add(shape ? Role::Shape : Role::Pass, c);
            if (kind.land && isForBodies(pass)) forBodies(shape ? Role::BodyShape : Role::BodyPass, c);
        };
        // The other passes ask for the shadows of shapes everywhere.
        for (const auto& pass : passes)
            if (pass.when == Matte ? !shares || !pass.number : pass.when == Shares && shares) make(pass.number, pass.when == Matte, false);
        if (shares)
            for (bool matteShapes : {true, false}) make(0, false, matteShapes);
    }
    if (kind.land)
        for (uint32_t pass : bodyPasses)
            if (!withBodies.count(pass)) {
                auto c = whole;
                c.onlyPass = pass;
                forBodies(Role::BodyPass, c);
            }
    photons();
    return all;
}

std::string Pipeline::name() const {
    char out[200];
    if (shader == Shader::Room) return "room";
    if (shader == Shader::Photons) return std::snprintf(out, sizeof(out), "photons %g mode %u", double(constants.cell), mode), out;
    int at = std::snprintf(out, sizeof(out), "ray %g", double(constants.cell));
    const auto* value = reinterpret_cast<const uint32_t*>(&constants);
    for (size_t i = 1; i < std::size(Constants::numbers); ++i) at += std::snprintf(out + at, sizeof(out) - size_t(at), " %d", int(value[i]));
    std::snprintf(out + at, sizeof(out) - size_t(at), " pictures %u", pictures);
    return out;
}

std::string text(const Kind& k) {
    if (k.room) return "room";
    char out[200];
    std::snprintf(out, sizeof(out), "land %d brings-meshes %d shapes %d shapes-move %d passes %d boolean %d meshes %d many %d pictures %u probe %u photons %u cell %g show %u", k.land, k.bringsMeshes, k.shapes, k.shapesMove,
                  k.passes, k.booleanSolids, k.meshes, k.many, k.pictures, k.probeSide, uint32_t(k.photons), double(k.cell), k.show);
    return out;
}

const std::vector<Kind>& shipped() {
    static const auto all = [] {
        std::vector<Kind> kinds;
        const auto land = [&](bool passes, bool bringsMeshes, bool shapes, Photons photons = Photons::None, float cell = Kind().cell) {
            Kind k;
            k.land = k.many = k.meshes = true;
            k.passes = passes, k.bringsMeshes = bringsMeshes, k.shapes = shapes, k.photons = photons, k.cell = cell;
            kinds.push_back(k);
        };
        land(true, false, false);                       // a land or a planet alone
        land(true, true, false);                        // with a town
        land(false, false, true);                       // with glowing shapes
        land(true, true, true, Photons::Solar, .02f);   // with glass and meshes: cornell-meadow
        const auto scene = [&](bool meshes, Photons photons, float cell = Kind().cell, bool booleanSolids = false) {
            Kind k;
            k.meshes = meshes, k.photons = photons, k.cell = cell, k.booleanSolids = booleanSolids;
            kinds.push_back(k);
        };
        scene(false, Photons::None);                    // solids
        scene(false, Photons::Forward);                 // with glass among them
        scene(false, Photons::Forward, .02f);
        scene(true, Photons::Forward);                  // physics, or glass beside meshes
        scene(true, Photons::Forward, .02f);
        for (float cell : {.016f, .02f, .025f}) scene(true, Photons::Guided, cell); // a lamp through a gem
        for (float cell : {.02f, .08f}) scene(true, Photons::Solar, cell);          // the sun through a mesh of glass
        scene(true, Photons::Solar, .08f, true);        // and boolean solids
        Kind room;
        room.room = true;
        kinds.push_back(room);
        return kinds;
    }();
    return all;
}

std::set<float> cells() {
    std::set<float> all{Kind().cell};
    for (const auto& kind : shipped())
        if (kind.photons != Photons::None) all.insert(kind.cell);
    return all;
}

std::vector<Pipeline> prepared() {
    std::vector<Pipeline> all;
    std::set<std::string> names;
    for (const auto& kind : shipped())
        for (auto& p : of(kind))
            if (names.insert(p.name()).second) all.push_back(std::move(p));
    return all;
}

} // namespace pipelines
