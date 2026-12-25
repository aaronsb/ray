// Every scene that comes with Ray belongs to a kind whose pipelines
// --prepare-shaders builds ahead of time. This says which kind is missing.
#include "../src/apps/ray/light_field.h"
#include "../src/apps/ray/pipeline_list.h"
#include "../src/parametric/scene/scene_loader.h"
#include <cstdio>
#include <map>
#include <set>

using namespace parametric;

namespace {
int wrong = 0;
void check(bool good, const std::string& what) {
    if (!good) ++wrong, printf("WRONG: %s\n", what.c_str());
}

// As RayRenderer::pipelineKind() finds it, from the scene as it was read.
// tests/first_start.py compares the two on a graphics card.
pipelines::Kind kindOf(SceneData& scene) {
    pipelines::Kind kind;
    kind.room = !(scene.splats && scene.splats->count) && LightField::supportsRoom(scene);
    for (const auto& node : scene.csg.nodes()) kind.booleanSolids |= node.type != uint32_t(CSGNodeType::Primitive);
    const auto& materials = scene.materials.materials();
    struct Instance { uint32_t material; bool casts; const Mesh* mesh; };
    std::vector<Instance> own;
    const auto casts = scene.buildInstanceCaustics();
    size_t k = 0;
    if (!scene.allPatches().empty())
        for (const auto& i : scene.buildInstances()) own.push_back({i.materialId, k < casts.size() ? bool(casts[k]) : true, nullptr}), ++k;
    const auto objectCasts = scene.buildObjInstanceCaustics();
    for (const auto& [name, instances] : scene.buildObjInstances())
        for (size_t i = 0; i < instances.size(); ++i) {
            const auto found = objectCasts.find(name);
            own.push_back({instances[i].materialId, found == objectCasts.end() || i >= found->second.size() || found->second[i], &scene.objMeshes.at(name)});
        }
    const bool physics = scene.physics.active();
    kind.land = bool(scene.land);
    kind.meshes = !own.empty() || !scene.allPatches().empty() || kind.land || physics;
    kind.pictures = pipelines::pictureSteps(scene.materials.images().size());
    kind.bringsMeshes = kind.land && !own.empty();
    kind.shapes = scene.csg.rootCount();
    kind.shapesMove = scene.animated.count("shape");
    kind.cell = scene.render.causticCellSize;

    const auto refracts = [&](uint32_t id) { return id < materials.size() && materials[id].type == uint32_t(MaterialType::Glass) && materials[id].ior > 1.001f; };
    bool solids = false, meshes = false, lamps = false;
    for (const auto root : scene.csg.roots()) {
        const auto& node = scene.csg.nodes()[root];
        if (node.type != uint32_t(CSGNodeType::Primitive)) continue;
        solids |= refracts(node.materialId);
        lamps |= node.materialId < materials.size() && materials[node.materialId].type == uint32_t(MaterialType::Emissive);
    }
    for (const auto& i : own) meshes |= i.casts && scene.render.meshCaustics && refracts(i.material);
    if (scene.render.caustics && (physics || solids || meshes))
        kind.photons = !physics && meshes ? pipelines::Photons::Solar : physics && scene.physics.bounds && scene.physics.sourceRadius > 0 ? pipelines::Photons::Guided : pipelines::Photons::Forward;
    kind.many = kind.land || (!physics && kind.photons == pipelines::Photons::None && own.size() >= 32);

    const auto matte = [&](uint32_t id) { return id >= materials.size() || materials[id].type == uint32_t(MaterialType::Diffuse); };
    kind.passes = kind.many && !scene.floor.enabled && !lamps && !scene.lights.pointLightCount() && !scene.lights.spotLightCount() && (kind.land || !kind.shapes);
    for (const auto& i : own) {
        if (!kind.land) kind.passes &= matte(i.material);
        if (i.material == UINT32_MAX && i.mesh)
            for (const auto& t : i.mesh->triangles) kind.passes &= matte(t.materialId);
    }
    return kind;
}
} // namespace

int main(int count, char** files) {
    std::set<std::string> prepared, texts;
    for (const auto& p : pipelines::prepared()) prepared.insert(p.name());
    for (const auto& k : pipelines::shipped()) check(texts.insert(pipelines::text(k)).second, "twice in the list: " + pipelines::text(k));
    check(pipelines::prepared().size() == prepared.size(), "a pipeline is prepared twice");

    std::map<std::string, std::string> missing;
    std::set<std::string> used;
    for (int i = 1; i < count; ++i) {
        SceneData scene;
        if (!SceneLoader::loadFile(files[i], scene)) {
            check(false, std::string("cannot read ") + files[i]);
            continue;
        }
        const auto kind = kindOf(scene);
        for (const auto& p : pipelines::of(kind)) {
            used.insert(p.name());
            if (!prepared.count(p.name())) missing[pipelines::text(kind)] = files[i];
        }
    }
    for (const auto& [kind, file] : missing) check(false, "no pipelines are prepared for " + kind + ", as in " + file);
    for (const auto& name : prepared) check(count < 2 || used.count(name), "no scene needs " + name);

    // The same pipeline has the same name, and another one another.
    pipelines::Kind a, b;
    b.meshes = true;
    check(pipelines::of(a).front().name() != pipelines::of(b).front().name(), "two kinds share a name");
    b = a, b.cell = .02f;
    check(pipelines::of(a).front().name() == pipelines::of(b).front().name(), "without photons their cells do not matter");
    b.photons = a.photons = pipelines::Photons::Forward;
    check(pipelines::of(a).front().name() != pipelines::of(b).front().name(), "with photons their cells matter");
    check(pipelines::pictureSteps(0) == 1 && pipelines::pictureSteps(1) == 1 && pipelines::pictureSteps(2) == 256 && pipelines::pictureSteps(257) == 512, "steps of pictures");
    printf("%d scenes, %zu kinds, %zu pipelines prepared, %d wrong\n", count - 1, pipelines::shipped().size(), prepared.size(), wrong);
    return wrong ? 1 : 0;
}
