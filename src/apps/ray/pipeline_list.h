#pragma once
#include <cstdint>
#include <set>
#include <string>
#include <vector>

// Every pipeline that Ray builds for a kind of scene, in one place. The viewer
// asks this list for what its scene needs, and ray --prepare-shaders builds all
// of it ahead of time. So nothing may go into a shader or its layout but what
// stands here: a value of a scene would make one more pipeline for that scene.
namespace pipelines {

// The constants of shaders/ray.comp, in the order of their numbers there.
struct Constants {
    float cell = .08f;          // 0
    uint32_t booleanSolids = 0; // 1
    uint32_t meshAssets = 0;    // 2
    uint32_t probeSide = 0;     // 3
    uint32_t imageTextures = 0; // 4
    uint32_t manyInstances = 0; // 5
    uint32_t onlyPass = UINT32_MAX;
    uint32_t bare = 0;        // 7
    uint32_t shares = 0;      // 8
    uint32_t matteShapes = 0; // 9
    uint32_t bringsMeshes = 0; // 10
    uint32_t hasLand = 0;      // 11
    uint32_t shapesMove = 0;   // 12
    uint32_t bodies = 0;       // 13
    uint32_t show = 0;         // 20
    static constexpr uint32_t numbers[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 20};
};
static_assert(sizeof(Constants) == sizeof(Constants::numbers));

enum class Photons : uint32_t { None, Forward, Guided, Solar }; // the last two have a second pipeline

struct Kind {
    bool room = false; // drawn by room.comp
    bool booleanSolids = false, meshes = false, many = false;
    uint32_t pictures = 1;  // of images, in steps, see pictureSteps()
    uint32_t probeSide = 0; // of a picture of the surroundings
    bool land = false;
    bool bringsMeshes = false; // on a land, beside its own
    bool shapes = false;       // solids on a land
    bool shapesMove = false;   // there
    bool passes = false;       // matte and without lamps, so that small pipelines do for most passes
    Photons photons = Photons::None;
    float cell = .08f; // of the photons, in scene units
    uint32_t show = 0; // a view of the insides
};

enum class Role { Whole, Pass, Shape, BodyPass, BodyShape };
enum class Shader { Ray, Room, Photons };

struct Pipeline {
    Shader shader = Shader::Ray;
    Role role = Role::Whole;
    Constants constants;
    uint32_t pictures = 1; // in the layout
    uint32_t mode = 0;     // of the photons, 0 for the forward pass
    std::string name() const; // the same for the same pipeline, and for no other
};

std::vector<Pipeline> of(const Kind& kind);
// The array of images in the layout has one of few sizes.
uint32_t pictureSteps(size_t images);
// The kinds of all scenes that come with Ray. tests/pipeline_list.cpp says when one is missing.
const std::vector<Kind>& shipped();
// What --prepare-shaders builds: those of all these kinds, each once, for a land first.
std::vector<Pipeline> prepared();
std::string text(const Kind& kind);
std::set<float> cells(); // of the photons, in those kinds

} // namespace pipelines
