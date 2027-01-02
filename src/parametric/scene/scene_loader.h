#pragma once

// Scene loader: S-expression -> CSGScene + MaterialLibrary + Patches
// Uses the same public API you'd use programmatically

#include "distant.h"
#include "local_solid.h"
#include "suspension.h"
#include "sexp.h"
#include "scene_controls.h"
#include "scene_math.h"
#include "scene_track.h"
#include "../csg/csg.h"
#include "../land/clearing.h"
#include "../materials/material.h"
#include "../bezier/patch_group.h"
#include "../lights/lights.h"
#include "../mesh/mesh.h"
#include "../mesh/splat_set.h"
#include "../land/landforms.h"
#include "../land/fragments.h"
#include "../land/planet.h"
#include <algorithm>
#include "../land/waves.h"
#include <array>
#include <atomic>
#include <exception>
#include <fstream>
#include <filesystem>
#include <sstream>
#include <unordered_map>
#include <unordered_set>
#include <map>
#include <mutex>
#include <optional>
#include <thread>
#include <utility>

namespace parametric {

// Instance of a patch group with transform
struct PatchInstance {
    std::string patchGroupName;
    float x = 0, y = 0, z = 0;
    float scale = 1.0f;
    float rotX = 0, rotY = 0, rotZ = 0;
    std::string materialName;
    bool castsCaustics = true;  // (caustics off) keeps the object out of the caustic passes
    bool updateProbe = false;
};

// Lens sampling and photon transport settings.
enum class LensSampling : uint32_t { Full, Meshes, Objects };

struct RenderSettings {
    LensSampling lensSampling = LensSampling::Full;
    uint32_t lensSamples = 4;
    float focusDistance = 6, aperture = 0; // axial distance and lens diameter in world units
    float focalLength = 30; // mm on a 24 mm tall film gate
    bool caustics = true;          // Caustic passes at all
    uint32_t causticGrid = 0;      // Light grid per pass; 0 uses the renderer default
    float causticCellSize = 0.08f; // World-space spacing of photon deposits
    bool meshCaustics = true;      // Trace mesh casters through their own triangles
};

// Floor settings (scene-defined ground plane)
struct FloorSettings {
    bool enabled = false;
    float y = -1.0f;           // Y position
    std::string materialName;  // Material to use (any type)
};

// Background/universe color for rays that miss everything
struct BackgroundSettings {
    float r = 0.0f, g = 0.0f, b = 0.0f;  // Default black
};

// Complete scene data

struct SceneData {
    // Editor overlays, keyed by canonical include path. Disk loads leave this empty.
    std::map<std::string, std::string> includeSources;
    SceneControls controls;
    std::map<std::string, SceneVariable> variables;
    std::map<std::string, double> overrides;
    std::vector<SExp> definitions;
    // Those to evaluate again for each frame of the tracks, unless an instance
    // moves. A forest has far too many trees for that. Trees at random places
    // stay, since each draw changes the numbers after it.
    std::vector<SExp> live;
    std::map<std::string, SceneTrack> tracks;
    std::optional<SceneCamera> camera;
    struct Viewpoint {
        SceneCamera camera;
        double focalLength;
        char key;
    };
    std::map<std::string, Viewpoint> viewpoints;
    std::optional<double> epochSeconds; // a fixed scene instant, independent of animation time
    std::optional<LocalSolid> localSolid;
    std::optional<double> surfaceGravity; // local downward acceleration in m/s^2 for walking, drops and waves
    float walkHeight = 1.6f; // eye height of the first-person camera
    float bounce = -1;       // of the ground, the share of its speed that a fall leaves over. Below 0 it is as soft as usual
    std::set<std::string> animated;
    bool playing(double time) const {
        for (const auto& [name, track] : tracks)
            if (track.loop || time < track.keys.back().time + track.delay)
                return true;
        return false;
    }
    CSGScene csg;
    MaterialLibrary materials;
    LightList lights;
    FloorSettings floor;
    BackgroundSettings background;
    std::map<std::string, std::vector<Patch>> patchGroups;
    std::vector<PatchInstance> patchInstances;
    std::map<std::string, Mesh> objMeshes;   // (obj-mesh name "file.obj")
    RenderSettings render;
    PhysicsScene physics;
    std::optional<SplatSet> splats;
    std::string gaussians; // file with clouds and distant forest, for landscapes
    std::optional<int64_t> land; // seed of a landscape that grows around the camera
    bool planet = false;         // and the terrain is spherical
    std::vector<Clearing::Box> clearing; // where its plants keep off, with the margins
    PlanetSpec planetSpec;       // then this is what the scene says of its ground, sea and lakes, and the sky is below
    std::array<float, 2> wind{}; // moves clouds, units per second along x and z
    std::map<std::string, Liquid> liquids; // materials with (type liquid), which are glass otherwise
    bool windSpeedSet = false; // explicit calm differs from the open-sea default
    double windBlown = 0;        // seconds before the scene starts
    std::string weather;         // explicit standalone preset name
    std::optional<double> cloudCover; // absent keeps the sounding or file geometry
    bool ground = true;          // or the planet is not there, and the scene holds nothing but what lies beyond it
    double air = 1;              // of a planet, its density against that of the Earth. Without any there are no clouds
    std::string cloudsOf;        // one substance for all its clouds, in place of drops and ice
    std::map<std::string, Suspension> suspensions; // from (substance name ...)
    std::vector<Distant> distant;                  // balls far beyond the planet
    std::optional<FarLights> farLights;            // points of light behind everything
    static constexpr const char* landCovers = "covers"; // mesh with a triangle for each kind of ground
    std::vector<uint32_t> probeRoots;

    BezierInstance toGPUInstance(const PatchInstance& inst) const {
        BezierInstance bi;
        bi.posX = inst.x;
        bi.posY = inst.y;
        bi.posZ = inst.z;
        bi.scale = inst.scale;
        bi.rotX = inst.rotX;
        bi.rotY = inst.rotY;
        bi.rotZ = inst.rotZ;
        bi.materialId = inst.materialName == fileMaterials ? UINT32_MAX : materials.find(inst.materialName);
        return bi;
    }

    static constexpr const char* fileMaterials = "file-materials";

    // Patch-group instances for GPU upload (obj-mesh instances excluded)
    std::vector<BezierInstance> buildInstances() const {
        std::vector<BezierInstance> result;
        for (const auto& inst : patchInstances) {
            if (objMeshes.count(inst.patchGroupName)) continue;
            result.push_back(toGPUInstance(inst));
        }
        return result;
    }

    // castsCaustics per instance, aligned with buildInstances()
    std::vector<bool> buildInstanceCaustics() const {
        std::vector<bool> result;
        for (const auto& inst : patchInstances) {
            if (objMeshes.count(inst.patchGroupName)) continue;
            result.push_back(inst.castsCaustics);
        }
        return result;
    }

    // castsCaustics per OBJ instance, aligned with buildObjInstances()
    std::map<std::string, std::vector<bool>> buildObjInstanceCaustics() const {
        std::map<std::string, std::vector<bool>> result;
        for (const auto& inst : patchInstances) {
            if (!objMeshes.count(inst.patchGroupName)) continue;
            result[inst.patchGroupName].push_back(inst.castsCaustics);
        }
        return result;
    }

    // Instances referring to loaded OBJ meshes, keyed by mesh name
    std::map<std::string, std::vector<BezierInstance>> buildObjInstances() const {
        std::map<std::string, std::vector<BezierInstance>> result;
        for (const auto& inst : patchInstances) {
            if (!objMeshes.count(inst.patchGroupName)) continue;
            result[inst.patchGroupName].push_back(toGPUInstance(inst));
        }
        return result;
    }

    // Build combined patch list from all groups (for now, single group support)
    std::vector<Patch> allPatches() const {
        std::vector<Patch> result;
        for (const auto& [name, patches] : patchGroups) {
            result.insert(result.end(), patches.begin(), patches.end());
        }
        return result;
    }
};

class SceneLoader {
public:
    // Resolve legacy flat example paths only when a unique grouped example exists.
    static std::string resolvePath(const std::string& requested) {
        namespace fs = std::filesystem;
        fs::path file(requested), match;
        std::error_code ec;
        if (file.extension() != ".scene" || file.parent_path().filename() != "scenes" || fs::exists(file, ec))
            return requested;
        fs::directory_iterator end;
        for (fs::directory_iterator it(file.parent_path(), ec); !ec && it != end; it.increment(ec)) {
            const auto& dir = it->path();
            if (dir.filename() == "assets" || dir.filename() == "lib" || it->is_symlink(ec))
                continue;
            auto candidate = dir / file.filename();
            if (fs::is_regular_file(candidate, ec)) {
                if (!match.empty()) return requested;
                match = candidate;
            }
            ec.clear();
        }
        return match.empty() || ec ? requested : match.string();
    }

    static bool loadFile(const std::string& requested, SceneData& data) {
        const auto path = resolvePath(requested);
        std::ifstream file(path);
        if (!file) return false;

        std::stringstream buffer;
        buffer << file.rdbuf();

        // Get directory for relative includes
        std::string basePath = path;
        size_t lastSlash = basePath.find_last_of("/\\");
        if (lastSlash != std::string::npos) {
            basePath = basePath.substr(0, lastSlash + 1);
        } else {
            basePath = "";
        }

        return loadString(buffer.str(), data, basePath);
    }

    // Load scene from string
    static bool loadString(const std::string& source, SceneData& data, const std::string& basePath = "",
                           std::string* diagnostic = nullptr) {
        try {
            return verify(parseSExp(source), data, basePath, diagnostic);
        } catch (const std::exception& e) {
            if (diagnostic)
                *diagnostic = e.what();
            fprintf(stderr, "Scene parse error: %s\n", e.what());
            return false;
        }
    }

    // Replay the expanded numeric declarations only. Asset loading, physics,
    // controls and source parsing never run on the animation clock.
    static SceneData sample(const SceneData& source, double seconds) {
        if (!std::isfinite(seconds) || seconds < 0)
            throw std::runtime_error("Invalid track time");
        SceneData frame;
        frame.variables = source.variables;
        frame.epochSeconds = source.epochSeconds;
        SceneLoader loader(frame, "");
        loader.sampling_ = true;
        for (const auto& [name, track] : source.tracks)
            loader.bind(name, track, seconds);
        for (const auto& form : source.animated.count("instance") ? source.definitions : source.live) {
            const auto& op = form.head();
            if (op == "let" || op == "seed" || op == "material" || op == "materials" ||
                op == "instance" || op == "shape" || op == "collider" || op == "render" || op == "camera" ||
                op == "sun" || op == "light" || op == "background")
                loader.processTopLevel(form);
        }
        return frame;
    }

    // Check each alternative independently with the other controls at their defaults.
    // This catches misspelled choices even if the initial selection is valid.
    static bool lint(const SExpList& tree, SceneData& data, const std::string& basePath = "",
                     std::string* diagnostic = nullptr) {
        if (!verify(tree, data, basePath, diagnostic))
            return false;
        try {
            std::set<double> times;
            for (const auto& [name, track] : data.tracks)
                for (size_t k = 0; k < track.keys.size(); ++k) {
                    const double at = track.keys[k].time + track.delay;
                    times.insert(at);
                    // A spline can swing past its keys in between.
                    if (track.spline && k + 1 < track.keys.size())
                        for (double part : {.2, .5, .8})
                            times.insert(at + part * (track.keys[k + 1].time - track.keys[k].time));
                }
            for (double time : times)
                sample(data, time);
        } catch (const std::exception& e) {
            if (diagnostic) *diagnostic = e.what();
            return false;
        }
        for (const auto& [name, variable] : data.variables) {
            for (size_t i = 0; i < variable.options.size(); ++i) {
                if (i == variable.value)
                    continue;
                SceneData candidate;
                candidate.includeSources = data.includeSources;
                candidate.overrides[name] = i;
                if (!verify(tree, candidate, basePath, diagnostic)) {
                    if (diagnostic)
                        *diagnostic = name + " option " + std::to_string(i) + ": " + *diagnostic;
                    return false;
                }
            }
        }
        return true;
    }

    static bool verify(const SExpList& expressions, SceneData& data, const std::string& basePath = "",
                       std::string* diagnostic = nullptr) {
        try {
            SceneLoader loader(data, basePath);
            loader.readMeshes(expressions);
            for (const auto& expr : expressions) {
                loader.processTopLevel(expr);
            }
            data.physics.seed = loader.math_.seed();
            if (!data.camera && data.splats && data.splats->view) {
                const auto& view = *data.splats->view;
                data.camera = SceneCamera{view.eye, view.target};
                if (!loader.hasFocalLength_) data.render.focalLength = float(view.focalLength);
            }
            if (data.splats && data.splats->surface && data.physics.active()) {
                if (data.physics.surface) throw std::runtime_error("Multiple collision surfaces");
                data.physics.surface = data.splats->surface;
                data.physics.surfacePhotons = true;
            }
            data.physics.validate();
            for (const auto& [name, settings] : loader.smoothing_) {
                if (auto it = data.objMeshes.find(name); it != data.objMeshes.end())
                    it->second.smooth(settings);
                else if (data.physics.active() && (name == "dragon" || name == "teapot"))
                    data.physics.smoothing.emplace(name, settings);
                else
                    throw std::runtime_error("Unknown smooth-mesh target " + name);
            }
            if (!data.physics.source.empty()) loader.resolveProjector();
            if (data.physics.pendulum) loader.requireMaterial(data.physics.pendulum->chain);
            if (data.floor.enabled)
                loader.requireMaterial(data.floor.materialName);
            if (!data.land && !data.clearing.empty()) throw std::runtime_error("clear needs a land or a planet");
            if (!data.land && !data.lights.lamps.empty()) throw std::runtime_error("lamp needs a land or a planet");
            if (!data.planet && !data.distant.empty()) throw std::runtime_error("distant needs a planet");
            if (!data.planet && data.lights.sun.ofPlanet) throw std::runtime_error("sun toward needs a planet, whose axes it counts along");
            auto& spec = data.planetSpec;
            if (spec.surfaceMix && !data.ground) throw std::runtime_error("surface-mix needs ground on");
            if (spec.fragments) {
                if (!spec.bare || !data.ground) throw std::runtime_error("fragments need bare ground");
                if (spec.fragments->frozen && (!spec.ice || !(spec.sea > 0)))
                    throw std::runtime_error("frozen-sea fragments need ice and a positive sea share");
            }
            if (spec.scatter) {
                if (!spec.scatter->stream.empty() && spec.scatter->heightRevision != spec.heightRevision)
                    throw std::runtime_error("scatter stream and height-source must identify the same terrain");
                if (spec.scatter->bareStream) {
                    if (!spec.bare || !data.ground || spec.fragments)
                        throw std::runtime_error("solid scatter needs bare ground without explicit fragments");
                    if (spec.scatter->frozenStream) {
                        if (!spec.ice || spec.sea != 1)
                            throw std::runtime_error("frozen-sea scatter needs a fully frozen sea");
                    } else if (spec.sea == 1) throw std::runtime_error("ground scatter needs exposed ground");
                } else if (spec.bare || !data.ground) throw std::runtime_error("scatter needs planted ground");
                const auto& palette = spec.scatter->palette();
                for (size_t i = 0; i < palette.size(); ++i) {
                    const auto& model = palette[i];
                    const auto name = model.name + std::to_string(model.variant);
                    if (spec.scatter->prototypeCount && loader.duplicateMeshes_.count(name))
                        throw std::runtime_error("duplicate scatter obj-mesh " + name);
                    const auto mesh = data.objMeshes.find(name);
                    if (mesh == data.objMeshes.end()) {
                        if (spec.scatter->prototypeCount) throw std::runtime_error("scatter missing obj-mesh " + name);
                        throw std::runtime_error("scatter needs plants.inc, missing " + name);
                    }
                    if (i >= spec.scatter->prototypeCount) continue;
                    for (const auto& vertex : mesh->second.vertices) {
                        const auto& p = vertex.position;
                        constexpr double limit = ScatterPatch::maxHeightM;
                        if (!(std::abs(p.x) <= limit && std::abs(p.z) <= limit && p.y >= -limit && p.y <= model.height + .001))
                            throw std::runtime_error("scatter mesh outside prototype bounds " + name);
                    }
                }
            }
            if (data.localSolid && (!data.planet || !data.ground || (spec.radiusM && spec.sea != 1)))
                throw std::runtime_error("local-solid needs a planet with ground on and a supported local frame");
            if (spec.placementOrigin && (!data.ground || data.floor.enabled || data.csg.rootCount() ||
                data.lights.pointLightCount() || data.lights.spotLightCount() || data.localSolid))
                throw std::runtime_error("placement-origin needs ground and supports meshes, lamps and clearings only");
            if (spec.placementOrigin) {
                // Convert local lengths once. Directions and luminous flux are independent of scale.
                const float scale = spec.placementOrigin->scale;
                for (auto& mesh : data.patchInstances) {
                    mesh.x *= scale;
                    mesh.y *= scale;
                    mesh.z *= scale;
                    mesh.scale *= scale;
                }
                for (auto& lamp : data.lights.lamps) {
                    for (int k = 0; k < 3; ++k) lamp.at[k] *= scale;
                    lamp.radius *= scale;
                }
                for (auto& box : data.clearing) {
                    box.x0 *= scale;
                    box.z0 *= scale;
                    box.x1 *= scale;
                    box.z1 *= scale;
                }
            }
            if (spec.cloudField && (!data.ground || data.air <= 0 || spec.gas || spec.weatherGrid ||
                    loader.planetKeys_.count("weather") || loader.planetKeys_.count("cover")))
                throw std::runtime_error("cloud-field needs air, ground and no competing cloud source");
            if (data.planet && data.ground && data.air > 0 && data.cloudCover != 0 && !spec.gas && !spec.weatherGrid &&
                (data.cloudCover || !data.weather.empty()))
                spec.cloudField = loadSkyPreset(data.weather, data.cloudCover);
            if (spec.cloudField && !spec.cloudField->storms.empty()) {
                const int radius = spec.radiusM.value_or(int(Planet::radius));
                if (spec.cloudField->stormRadiusM != radius)
                    throw std::runtime_error("storm radius differs from planet");
                for (const auto& s : spec.cloudField->storms) {
                    const double chord = std::hypot(s.up[0]-s.next[0],s.up[1]-s.next[1],s.up[2]-s.next[2]);
                    if (radius * chord > 60000)
                        throw std::runtime_error("storm link exceeds 60 km");
                }
            }
            if (spec.weatherGrid && (!data.ground || data.air <= 0 || spec.gas || spec.ice || spec.seaWind ||
                    !spec.sea || loader.planetKeys_.count("weather") || loader.planetKeys_.count("cover")))
                throw std::runtime_error("weather-grid needs air, ground, liquid sea and no competing weather, cover or sea wind");
            if (spec.weatherGrid && !spec.weatherGrid->currents.empty() &&
                spec.weatherGrid->currentHeight != spec.heightRevision)
                throw std::runtime_error("current strips require their matching height-source");
            if (!spec.heightRevision.empty()) {
                if (!data.ground || spec.canonicalFrame || spec.heightMap || !spec.lakes.empty() ||
                    loader.planetKeys_.count("landforms") || !loader.planetKeys_.count("sea") || !(spec.sea > 0 && spec.sea < 1))
                    throw std::runtime_error("height-source needs ground, an explicit partial sea and no other terrain or lakes");
                spec.clearHeightSource = data.cloudCover == 0 && data.weather.empty() && !spec.weatherGrid && !spec.cloudField;
                spec.heights = loadHeights(spec.heightPath, spec.heightRevision, spec.radiusM.value_or(int(Planet::radius)), spec.sea, spec.weatherGrid.get());
            }
            if (spec.canonicalFrame && data.ground)
                throw std::runtime_error("frame canonical needs (ground off)");
            if (data.lights.directional && (!data.planet || !data.ground || !spec.bare || !spec.heightMap ||
                                            data.cloudCover != 0 || data.air != 0 || spec.gas || spec.sea || spec.ice ||
                                            !spec.lakes.empty() || spec.seaWind || !data.gaussians.empty() || data.splats))
                throw std::runtime_error("directional needs a dry bare height-map, ground on, air 0 and cover 0");
            if (spec.radiusM && (!data.ground || !spec.scalableSurface() ||
                                 (!spec.heights && (data.cloudCover != 0 || (data.air != 0 && !spec.gas))) ||
                                 !data.clearing.empty() || !data.gaussians.empty() || data.splats || data.floor.enabled ||
                                 data.csg.rootCount() || !data.patchInstances.empty() || !data.lights.lamps.empty() ||
                                 data.lights.pointLightCount() || data.lights.spotLightCount()))
                throw std::runtime_error("radius requires bare or streamed ground with a scaled height-source and layered weather or zero cover, an airless height-map or continuous sea, and no fixed scenery");
            // Distant forms may precede the planet declaration.
            for (const auto& d : data.distant)
                if (std::hypot(d.at[0], d.at[1], d.at[2]) <= d.reach() + spec.radiusM.value_or(int(Planet::radius)))
                    throw std::runtime_error("distant " + d.name + " would touch the planet. Its place counts in meters from the center of the planet");
            if (spec.solidFacets && (!data.ground || !spec.ice || !(spec.sea > 0) || spec.seaWind))
                throw std::runtime_error("solid-facets needs ground on, ice, a positive sea share and no sea-wind");
            if (data.planetSpec.gas && (loader.planetKeys_.count("air") || !data.ground || data.cloudCover != 0))
                throw std::runtime_error("gas needs ground and (cover 0) and replaces the air field");
            if (data.planetSpec.thermal && (!data.ground || data.air != 0 || data.planetSpec.sea != 0 || !data.planetSpec.lakes.empty()))
                throw std::runtime_error("thermal needs dry ground in a vacuum (ground on, air 0, sea 0, no lakes)");
            if (!data.planet && data.planetSpec.seaWind) throw std::runtime_error("sea-wind needs a planet");
            if (!data.planet && data.farLights) throw std::runtime_error("far-lights needs a planet");
            if (!data.lights.lamps.empty() && data.lights.haze() <= 0) throw std::runtime_error("lamp needs haze. Add it to the sun, for example (sun (haze 0.000025))");
            for (const auto& lake : data.planetSpec.lakes) {
                if (!data.planet) throw std::runtime_error("lake needs a planet");
                if (data.planetSpec.sea == 1) throw std::runtime_error("A continuous sea has no land for a lake");
                if (!data.liquids.count(lake.liquid)) throw std::runtime_error("A lake needs a material of the type liquid, not " + lake.liquid);
            }
            if (data.land) {
                if (data.physics.active()) throw std::runtime_error("land does not work with physics");
                if (data.animated.count("instance") && (spec.placementOrigin || data.localSolid))
                    throw std::runtime_error("Instance tracks need the scene frame without placement-origin or local-solid");
                if (data.ground) loader.useFileMaterials(SceneData::landCovers);
                for (const auto& [name, mesh] : data.objMeshes)
                    if (!mesh.fileMaterials.empty()) loader.useFileMaterials(name);
            }
            for (const auto& instance : data.patchInstances)
                if (instance.materialName != SceneData::fileMaterials) loader.requireMaterial(instance.materialName);
                else loader.useFileMaterials(instance.patchGroupName);
            sideBySide(loader.rough_.size(), [&](size_t i) { loader.rough_[i]->computeCreaseNormals(40); });
            auto builtin = [](const std::string& m) {
                return m == "glass" || m == "gold" || m == "steel" || m == "copper";
            };
            for (auto& [name, palette] : data.physics.palettes) {
                if (palette.family) {
                    palette.pick = data.materials.members(*palette.family);
                    if (palette.pick.empty())
                        throw std::runtime_error("No materials in family for palette " + name);
                }
                if (builtin(name) || name == "mixed" || data.materials.contains(name))
                    throw std::runtime_error("Ambiguous palette name " + name);
                for (auto group : {&palette.glass, &palette.metal, &palette.pick})
                    for (const auto& m : *group)
                        if (!builtin(m))
                            loader.requireMaterial(m);
            }
            for (const auto& [name, body] : data.physics.bodies) {
                const auto& m = body.material;
                if (!builtin(m) && m != "mixed" && !data.physics.palettes.count(m))
                    loader.requireMaterial(m);
            }
            data.controls.validate(data.physics);
            for (const auto& [name, view] : data.viewpoints)
                for (const auto& hook : data.physics.hooks)
                    if (hook.key == std::string(1, view.key))
                        throw std::runtime_error("Viewpoint conflicts with physics key for " + name);
            for (const auto& [name, value] : data.overrides)
                if (!data.variables.count(name))
                    throw std::runtime_error("Unknown variable " + name);
            return true;
        } catch (const std::exception& e) {
            if (diagnostic)
                *diagnostic = e.what();
            fprintf(stderr, "Scene load error: %s\n", e.what());
            return false;
        }
    }

  private:
    SceneLoader(SceneData& data, const std::string& basePath) : data_(data), basePath_(basePath) {}

    std::map<std::string, Mesh::Smoothing> smoothing_;
    std::map<std::string, Mesh> read_; // files read ahead of their forms
    std::vector<Mesh*> rough_;         // still need the normals of their creases
    bool hasStaticOnlyForms_ = false;
    bool sampling_ = false;
    std::set<std::string> dynamicNames_, planetKeys_, duplicateMeshes_;

    void bind(const std::string& name, const SceneTrack& track, double seconds) {
        auto value = track.sample(seconds);
        for (size_t j = 0; j < track.width; ++j) {
            auto id = track.width == 1 ? name : name + "." + "xyz"[j];
            if (data_.variables.count(id) || !constants_.emplace(id, value[j]).second)
                throw std::runtime_error("Duplicate track binding " + id);
            dynamicNames_.insert(id);
        }
    }

    static bool drawsRandom(const SExp& form) {
        if (form.isSymbol()) return form.asSymbol() == "random";
        return form.isList() && std::any_of(form.asList().begin(), form.asList().end(), drawsRandom);
    }

    bool animated(const SExp& form) const {
        if (form.isSymbol()) {
            const auto& id = form.asSymbol();
            return !id.empty() && id.front() == '$' && dynamicNames_.count(id.substr(1));
        }
        if (form.isList())
            for (const auto& part : form.asList())
                if (animated(part)) return true;
        return false;
    }

    SceneMath math_;
    bool hasFocalLength_ = false, hasWalk_ = false;
    std::map<std::string, double> constants_;

    uint32_t requireMaterial(const std::string& name) const {
        if (!data_.materials.contains(name))
            throw std::runtime_error("Unknown material " + name);
        return data_.materials.find(name);
    }

    void substitute(SExp& value, std::optional<size_t> index = {}) {
        // What takes the place of a name or a sum stands in its line.
        const int line = value.line;
        replace(value, index);
        value.line = line;
    }

    void replace(SExp& value, std::optional<size_t> index) {
        if (value.isList()) {
            const bool box = value.size() && value[0].isSymbol() && value.head() == "box";
            for (auto& child : value.asList()) {
                if (box && child.size() && child[0].isSymbol() &&
                    (child.head() == "min" || child.head() == "max")) {
                    for (auto& coordinate : child.asList()) substitute(coordinate, index);
                } else substitute(child, index);
            }
            math_.fold(value, index);
        } else if (value.isSymbol() && value.asSymbol().rfind("$", 0) == 0) {
            const auto name = value.asSymbol().substr(1);
            if (auto it = constants_.find(name); it != constants_.end()) {
                value = SExp(it->second);
                return;
            }
            auto it = data_.variables.find(name);
            if (it == data_.variables.end())
                throw std::runtime_error("Undefined variable $" + name);
            value = it->second.resolve();
        }
    }

    void processTopLevel(const SExp& source) {
        try {
            readTopLevel(source);
        } catch (const Misplaced& e) {
            // What a loop has made has no line of its own.
            refuse(e, source.line);
        }
    }

    void readTopLevel(const SExp& source) {
        if (!source.isList() || source.size() == 0)
            throw std::runtime_error("Expected a scene form");
        const auto& cmd = source.head();
        if (cmd == "include") {
            processInclude(source);
            return;
        }
        if (!sampling_) {
            data_.definitions.push_back(source);
            if (cmd != "instance" || drawsRandom(source)) data_.live.push_back(source);
        }
        if (!sampling_ && !dynamicNames_.empty() && animated(source)) {
            if (cmd == "let")
                dynamicNames_.insert(PhysicsScene::symbol(source[1]));
            else if (cmd == "render") {
                for (size_t i = 1; i < source.size(); ++i) {
                    if (!animated(source[i])) continue;
                    const auto& field = source[i].head();
                    if (field != "aperture" && field != "focal-length" && field != "focus-distance")
                        throw std::runtime_error("Cannot animate render property " + field);
                    data_.animated.insert(field);
                }
            } else if (cmd == "shape" || cmd == "camera" || cmd == "instance" ||
                       cmd == "material" || cmd == "materials" || cmd == "sun" ||
                       cmd == "light" || cmd == "background") {
                if (cmd == "materials" && animated(source[2]))
                    throw std::runtime_error("Tracks cannot change material count");
                data_.animated.insert(cmd);
            } else
                throw std::runtime_error("Cannot animate " + cmd);
        }
        if (cmd == "track") {
            auto name = PhysicsScene::symbol(source[1]);
            if (name.front() == '$' || data_.tracks.count(name) || data_.variables.count(name) ||
                constants_.count(name))
                throw std::runtime_error("Invalid or duplicate track " + name);
            auto form = source;
            for (size_t i = 2; i < source.size(); ++i)
                substitute(form.asList()[i]);
            auto it = data_.tracks.emplace(name, SceneTrack(form, data_.tracks)).first;
            bind(name, it->second, 0);
            return;
        }
        if (cmd == "control") {
            data_.controls.add(source);
            return;
        }
        if (cmd == "seed" || cmd == "let") {
            PhysicsScene::arity(source, cmd == "seed" ? 1 : 2);
            SExp value = source[source.size() - 1];
            substitute(value);
            const double number = value.asNumber();
            if (cmd == "seed")
                math_.seed(number);
            else {
                auto name = PhysicsScene::symbol(source[1]);
                if (name.front() == '$' || data_.variables.count(name) ||
                    !constants_.emplace(name, number).second)
                    throw std::runtime_error("Invalid or duplicate constant " + name);
            }
            return;
        }
        if (cmd == "materials") {
            if (source.size() < 4)
                throw std::runtime_error("Expected (materials prefix count properties...)");
            const auto prefix = PhysicsScene::symbol(source[1]);
            SExp count = source[2];
            substitute(count);
            double n = PhysicsScene::number(count, 1, 4096, "materials count");
            if (n != std::floor(n))
                throw std::runtime_error("Material count must be an integer");
            for (size_t i = 0; i < size_t(n); ++i) {
                SExpList material{SExp("material"), SExp(prefix + "-" + std::to_string(i + 1))};
                material.insert(material.end(), source.asList().begin() + 3, source.asList().end());
                for (size_t j = 2; j < material.size(); ++j)
                    substitute(material[j], i);
                processMaterial(SExp(std::move(material)));
            }
            return;
        }
        if (cmd == "choice") {
            auto name = PhysicsScene::symbol(source[1]);
            auto v = SceneVariable::choice(source, data_.overrides);
            if (constants_.count(name) || !data_.variables.emplace(name, v).second)
                throw std::runtime_error("Duplicate variable " + name);
            return;
        }
        if (cmd == "var") {
            if (source.size() != 5)
                throw std::runtime_error("Expected (var name default min max)");
            auto name = PhysicsScene::symbol(source[1]);
            auto fields = source.asList();
            for (size_t i = 2; i < 5; ++i) {
                substitute(fields[i]);
                if (!fields[i].isNumber())
                    throw std::runtime_error("Expected numeric bounds for " + name);
            }
            const double lo = fields[3].asNumber(), hi = fields[4].asNumber();
            const double initial = fields[2].asNumber();
            const double value = data_.overrides.count(name) ? data_.overrides.at(name) : initial;
            if (name.empty() || name[0] == '$' || !std::isfinite(lo) || !std::isfinite(hi) ||
                !(lo <= initial && initial <= hi && lo <= value && value <= hi))
                throw std::runtime_error("Invalid range or value for " + name);
            if (constants_.count(name) || !data_.variables.emplace(name, SceneVariable{value, lo, hi}).second)
                throw std::runtime_error("Duplicate variable " + name);
            return;
        }
        SExp expr = source;
        // Top-level names such as floor are declarations, not math calls.
        for (size_t i = 1; i < expr.size(); ++i)
            substitute(expr.asList()[i]);
        if (cmd == "epoch") {
            PhysicsScene::arity(expr, 1);
            if (data_.epochSeconds) throw std::runtime_error("Duplicate epoch");
            data_.epochSeconds = PhysicsScene::number(expr[1], -1.e12, 1.e12, "epoch");
            return;
        }
        if (cmd == "walk") {
            PhysicsScene::arity(expr, 1);
            PhysicsScene::arity(expr[1], 1);
            if (expr[1].head() != "height" || hasWalk_)
                throw std::runtime_error("Expected one (walk (height units))");
            hasWalk_ = true;
            data_.walkHeight = float(PhysicsScene::number(expr[1][1], 1e-3, 1e5, "walk height"));
            return;
        }
        if (cmd == "camera" || cmd == "viewpoint") {
            bool preset = cmd == "viewpoint";
            PhysicsScene::arity(expr, preset ? 5 : 2);
            int i = preset ? 2 : 1;
            if (expr[i].head() != "at" || expr[i+1].head() != "target")
                throw std::runtime_error("Expected (at x y z) (target x y z)");
            SceneCamera camera{PhysicsScene::vector3(expr[i], 1e13), PhysicsScene::vector3(expr[i+1], 1e13)};
            if (std::hypot(camera.eye[0] - camera.target[0], camera.eye[2] - camera.target[2]) < 1e-6)
                throw std::runtime_error("Camera needs a nonvertical viewing direction");
            if (!preset) {
                if (data_.camera) throw std::runtime_error("Duplicate camera");
                data_.camera = camera;
                return;
            }
            const auto name = PhysicsScene::symbol(expr[1]);
            if (name == "home" || data_.viewpoints.count(name))
                throw std::runtime_error("Duplicate or reserved viewpoint " + name);
            if (expr[4].head() != "focal-length" || expr[5].head() != "key")
                throw std::runtime_error("Viewpoint needs (focal-length mm) (key letter)");
            PhysicsScene::arity(expr[4], 1);
            PhysicsScene::arity(expr[5], 1);
            auto key = PhysicsScene::symbol(expr[5][1]);
            if (key.size() != 1 || key[0] < 'a' || key[0] > 'z' || key.find_first_of("grv") != std::string::npos)
                throw std::runtime_error("Expected a lowercase viewpoint key other than g, r or v");
            for (const auto& entry : data_.viewpoints)
                if (entry.second.key == key[0]) throw std::runtime_error("Duplicate viewpoint key " + key);
            data_.viewpoints[name] = {camera, PhysicsScene::number(expr[4][1], 5, 500, "focal-length"), key[0]};
            return;
        }
        if (cmd == "smooth-mesh") {
            if (expr.size() < 2) throw std::runtime_error("smooth-mesh requires a mesh name");
            const auto name = PhysicsScene::symbol(expr[1]);
            auto [it, inserted] = smoothing_.try_emplace(name);
            if (!inserted) throw std::runtime_error("Duplicate smooth-mesh for " + name);
            std::set<std::string> seen;
            for (size_t i = 2; i < expr.size(); ++i) {
                const auto& prop = expr[i];
                PhysicsScene::arity(prop, 1);
                const auto& key = prop.head();
                if (!seen.insert(key).second) throw std::runtime_error("Duplicate smooth-mesh " + key);
                if (key == "passes") {
                    double n = PhysicsScene::number(prop[1], 0, 128, key);
                    if (n != std::floor(n)) throw std::runtime_error("Smoothing passes must be an integer");
                    it->second.passes = unsigned(n);
                } else if (key == "limit")
                    it->second.limit = float(PhysicsScene::number(prop[1], 0, 1, key));
                else
                    throw std::runtime_error("Unknown smooth-mesh property " + key);
            }
            return;
        }
        if (cmd == "splat-set") {
            if (expr.size() < 2 || data_.splats)
                throw std::runtime_error("Expected one (splat-set file [properties])");
            auto& set = data_.splats.emplace();
            set.path = std::filesystem::path(basePath_) / PhysicsScene::symbol(expr[1]);
            std::set<std::string> seen;
            std::optional<PhysicsScene::Box> fallback;
            for (size_t i = 2; i < expr.size(); ++i) {
                const auto& p = expr[i];
                const auto key = p.head();
                if (!seen.insert(key).second) throw std::runtime_error("Duplicate splat-set " + key);
                if (key == "cache") {
                    PhysicsScene::arity(p, 1);
                    set.cache = std::filesystem::path(basePath_) / PhysicsScene::symbol(p[1]);
                } else if (key == "scale") {
                    PhysicsScene::arity(p, 1);
                    set.scale = PhysicsScene::number(p[1], 1e-6, 1e6, key);
                } else if (key == "at") {
                    auto v = PhysicsScene::vector3(p, 1e6);
                    set.at = {float(v[0]),float(v[1]),float(v[2])};
                } else if (key == "basis") {
                    PhysicsScene::arity(p, 9);
                    auto n = [&](int k) {return float(PhysicsScene::number(p[k], -1, 1, key));};
                    for (int j=0; j<3; ++j) set.axes[j] = {n(3*j+1),n(3*j+2),n(3*j+3)};
                    for (int j=0; j<3; ++j) {
                        auto a=set.axes[j], b=set.axes[(j+1)%3];
                        if (std::abs(a.length()-1)>.001 || std::abs(a.x*b.x+a.y*b.y+a.z*b.z)>.001)
                            throw std::runtime_error("Splat basis must be orthonormal");
                    }
                } else if (key == "fallback" && p.size()==2 && p[1].head()=="box") {
                    fallback=PhysicsScene::parseBox(p[1]);
                } else throw std::runtime_error("Unknown splat-set property " + key);
            }
            set.read();
            if (fallback && !set.count) data_.physics.colliders.push_back(fallback->collider());
            return;
        }
        if (cmd == "collider") {
            if (expr.size() >= 2 && expr[1].head() == "surface") {
                if (sampling_) return; // Static geometry never changes on track playback.
                if (data_.physics.surface || expr.size() > 3 || expr[1].size() != 2 ||
                    (expr.size() == 3 && expr[2].head() != "photons"))
                    throw std::runtime_error("Expected one (collider (surface file) [(photons on|off)])");
                auto path = std::filesystem::path(basePath_) / PhysicsScene::symbol(expr[1][1]);
                data_.physics.surfacePhotons = expr.size() == 3 && PhysicsScene::choice(expr[2], {"on", "off"}) == "on";
                data_.physics.surface = loadSurface(path);
                return;
            }
            if (expr.size() < 2 || expr.size() > 3)
                throw std::runtime_error("Expected (collider (box (at x y z) (size x y z)) [material])");
            const auto [c, h] = PhysicsScene::parseBox(expr[1]).collider();
            data_.physics.colliders.push_back({c, h});
            if (expr.size() == 3) {
                auto id = data_.csg.addBox(c[0], c[1], c[2], h[0], h[1], h[2]);
                data_.physics.photonMaterials.emplace(id, requireMaterial(PhysicsScene::symbol(expr[2])));
            }
            return;
        }
        if (PhysicsScene::handles(cmd)) {
            data_.physics.parse(expr);
            if (hasStaticOnlyForms_ && data_.physics.active())
                throw std::runtime_error("Unsupported combination with physics");
            return;
        }
        // A physics scene can use static CSG scenery and fill lights. Bullet
        // owns the moving mesh slots and the projector owns the photon pass.
        if (cmd != "material" && cmd != "shape" && cmd != "background" && cmd != "light" &&
            cmd != "floor" && cmd != "sun" && cmd != "render") {
            if (data_.physics.active())
                throw std::runtime_error("Unsupported physics scene form " + cmd);
            hasStaticOnlyForms_ = true;
        }
        if (cmd == "material") {
            processMaterial(expr);
        } else if (cmd == "substance") {
            processSubstance(expr);
        } else if (cmd == "shape") {
            processShape(expr);
        } else if (cmd == "newell-patch" || cmd == "patches") {
            processPatches(expr);
        } else if (cmd == "land") {
            PhysicsScene::arity(expr, 1);
            PhysicsScene::arity(expr[1], 1);
            if (expr[1].head() != "seed" || data_.land) throw std::runtime_error("Expected one (land (seed n)) or one (planet (seed n))");
            data_.land = int64_t(PhysicsScene::number(expr[1][1], 0, 1e9, "land seed"));
        } else if (cmd == "bounce") {
            PhysicsScene::arity(expr, 1);
            data_.bounce = float(PhysicsScene::number(expr[1], 0, 1, "bounce"));
        } else if (cmd == "lake") {
            PlanetSpec::Lake lake{0, 0, 0, 10, -1, {}};
            for (size_t i = 1; i + 1 < expr.size(); ++i) {
                const auto& p = expr[i];
                const auto& key = p.head();
                PhysicsScene::arity(p, key == "at" ? 2 : 1);
                const auto value = [&](size_t j, double lo, double hi) { return PhysicsScene::number(p[j], lo, hi, "lake " + key); };
                if (key == "at") lake.x = value(1, -20000, 20000), lake.z = value(2, -20000, 20000);
                else if (key == "r") lake.radius = value(1, 20, 5000);
                else if (key == "depth") lake.depth = value(1, .2, 500);
                else if (key == "level") lake.level = value(1, 0, 9000);
                else throw std::runtime_error("Unknown lake property " + key);
            }
            if (expr.size() < 3 || lake.radius <= 0) throw std::runtime_error("Expected (lake (at x z) (r meters) [(depth meters)] [(level meters)] liquid)");
            lake.liquid = PhysicsScene::symbol(expr[expr.size() - 1]);
            if (data_.planetSpec.lakes.size() == 8) throw std::runtime_error("A planet has room for 8 lakes");
            data_.planetSpec.lakes.push_back(lake);
        } else if (cmd == "planet") {
            processPlanet(expr);
        } else if (cmd == "clear") {
            processClear(expr);
        } else if (cmd == "distant") {
            processDistant(expr);
        } else if (cmd == "far-lights") {
            processFarLights(expr);
        } else if (cmd == "local-solid") {
            if (data_.localSolid) throw std::runtime_error("Duplicate local-solid");
            PhysicsScene::arity(expr, 5);
            LocalSolid s;
            s.id = PhysicsScene::symbol(expr[1]);
            if (s.id.size() > 64 || s.id.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._:-") != std::string::npos)
                throw std::runtime_error("Invalid local-solid ID");
            if (expr[2].head() != "box" || expr[2].size() != 2 || expr[2][1].head() != "half" ||
                expr[3].head() != "density" || expr[4].head() != "at")
                throw std::runtime_error("Expected (local-solid ID (box (half x y z)) (density kg/m3) (at x y z) MAT)");
            s.box.half = PhysicsScene::vector3(expr[2][1], 1);
            PhysicsScene::arity(expr[3], 1);
            s.box.density = PhysicsScene::number(expr[3][1], 0, 1e6, "local-solid density");
            if (!s.box.valid()) throw std::runtime_error("local-solid needs half extents 0.03 to 0.30 m and density 10 to 30000 kg/m3");
            s.at = PhysicsScene::vector3(expr[4], 1e5);
            s.material = PhysicsScene::symbol(expr[5]);
            if (data_.materials.materials().at(requireMaterial(s.material)).type != uint32_t(MaterialType::Diffuse))
                throw std::runtime_error("local-solid needs a diffuse material");
            data_.localSolid = std::move(s);
        } else if (cmd == "surface-gravity") {
            PhysicsScene::arity(expr, 1);
            if (data_.surfaceGravity) throw std::runtime_error("Duplicate surface-gravity");
            data_.surfaceGravity = PhysicsScene::number(expr[1], 0.001, 100, "surface-gravity");
        } else if (cmd == "sea-wind") {
            if (data_.planetSpec.seaWind) throw std::runtime_error("Duplicate sea-wind");
            PlanetSpec::SeaWind w;
            std::unordered_set<std::string> keys;
            for (size_t i = 1; i < expr.size(); ++i) {
                const auto& p = expr[i];
                const auto key = p.head();
                if (!keys.insert(key).second) throw std::runtime_error("Duplicate sea-wind " + key);
                PhysicsScene::arity(p, key == "at" || key == "offset" ? 2 : 1);
                if (key == "at") {
                    w.latitude = PhysicsScene::number(p[1], -90, 90, "sea-wind latitude");
                    w.longitude = PhysicsScene::number(p[2], -180, 180, "sea-wind longitude");
                } else if (key == "offset") {
                    w.east = PhysicsScene::number(p[1], -1e6, 1e6, "sea-wind east");
                    w.north = PhysicsScene::number(p[2], -1e6, 1e6, "sea-wind north");
                } else if (key == "toward") {
                    w.toward = PhysicsScene::number(p[1], 0, 360, "sea-wind toward");
                    if (w.toward == 360) throw std::runtime_error("sea-wind toward must be less than 360 degrees");
                } else if (key == "speed") w.speed = PhysicsScene::number(p[1], 0, 60, "sea-wind speed");
                else throw std::runtime_error("Unknown sea-wind property " + key);
            }
            if (!keys.count("at") || !keys.count("toward") || !keys.count("speed"))
                throw std::runtime_error("sea-wind needs at, toward and speed");
            data_.planetSpec.seaWind = w;
        } else if (cmd == "wind") {
            if (expr.size() != 3 && expr.size() != 4) throw std::runtime_error("wind takes a speed, an azimuth and the seconds it has blown");
            double speed = 0, azimuth = 0, blown = 0;
            data_.windSpeedSet = false;
            for (size_t i = 1; i < expr.size(); ++i) {
                PhysicsScene::arity(expr[i], 1);
                const auto& key = expr[i].head();
                if (key == "speed") {
                    speed = PhysicsScene::number(expr[i][1], 0, 1000, "wind speed");
                    data_.windSpeedSet = true;
                }
                else if (key == "azimuth") azimuth = PhysicsScene::number(expr[i][1], -360, 360, "wind azimuth") * M_PI / 180;
                else if (key == "blown") blown = PhysicsScene::number(expr[i][1], 0, 1e6, "wind blown");
                else throw std::runtime_error("Unknown wind property " + key);
            }
            data_.wind = {float(speed * std::sin(azimuth)), float(speed * std::cos(azimuth))};
            data_.windBlown = blown;
        } else if (cmd == "gaussians") {
            if (expr.size() != 2) throw std::runtime_error("gaussians requires a file path");
            data_.gaussians = basePath_ + expr[1].asSymbol();
        } else if (cmd == "obj-mesh") {
            processObjMesh(expr);
        } else if (cmd == "instance") {
            processInstance(expr);
        } else if (cmd == "sun") {
            processSun(expr);
        } else if (cmd == "directional") {
            processDirectional(expr);
        } else if (cmd == "light") {
            processPointLight(expr);
        } else if (cmd == "spot") {
            processSpotLight(expr);
        } else if (cmd == "lamp") {
            processLamp(expr);
        } else if (cmd == "floor") {
            processFloor(expr);
        } else if (cmd == "background") {
            processBackground(expr);
        } else if (cmd == "render") {
            processRender(expr);
        } else
            throw std::runtime_error("Unknown scene form " + cmd);
    }

    [[noreturn]] void refuse(const Misplaced& e, int around) const {
        if (!e.line && !around) throw e;
        SExp at;
        at.line = e.line ? e.line : around;
        refuse(at, e.text);
    }
    [[noreturn]] void refuse(const SExp& at, const std::string& what) const {
        throw std::runtime_error((file_.empty() ? "Line " : std::filesystem::path(file_).filename().string() + ", line ") + std::to_string(at.line) + ": " + what);
    }

    // (planet (seed 1) (landforms plates (count 12) (seed 4)) (sea 0.71 water) (weather storm) (cover 0.5) (substance rust))
    // A second one adds what the first left open, so that scenes can share one.
    void processPlanet(const SExp& expr) {
        if (data_.land && !data_.planet) refuse(expr, "a scene has one land or one planet");
        PlanetSpec& spec = data_.planetSpec;
        const auto text = [](double v) {
            std::ostringstream out;
            out << v;
            return out.str();
        };
        const auto number = [&](const SExp& p, const std::string& name, double low, double high, bool whole) {
            const std::string range = name + " takes a " + (whole ? "whole " : "") + "number from " + text(low) + " to " + (high == 1e9 ? "1000000000" : text(high));
            if (p.size() != 2 || !p[1].isNumber()) refuse(p, range);
            const double v = p[1].asNumber();
            if (!(v >= low && v <= high) || (whole && v != std::floor(v))) refuse(p, range + ", not " + text(v));
            return v;
        };
        const auto named = [&](const SExp& p, const char* expected) {
            if (!p.isList() || !p.size() || !p[0].isSymbol()) refuse(p.line ? p : expr, expected);
            return p.head();
        };
        for (size_t i = 1; i < expr.size(); ++i) {
            const auto& p = expr[i];
            const auto key = named(p, "planet takes (seed n), (radius metres), (landforms name), (sea share water), (weather name), (cover share), (substance name), (snow file), (surface-mix file), (ground-finish material), (bare r g b), (ice r g b), (solid-facets index rms-slope), (thermal base normal), (air density), (gas ...) (frame canonical), (placement-origin latitude longitude height yaw scale) and (ground on or off)");
            if (!planetKeys_.insert(key).second) refuse(p, "planet has two of " + key);
            if (key == "seed") spec.seed = int64_t(number(p, "the seed of a planet", 0, 1e9, true));
            else if (key == "radius") spec.radiusM = int(number(p, "planet radius in metres", 100000, 20000000, true));
            else if (key == "sea") {
                // The name of the liquid comes last, as in a lake.
                auto share = p;
                if (p.size() == 3) {
                    // Water needs no material. Another liquid has to come before the planet.
                    if (!p[2].isSymbol() || (p[2].asSymbol() != "water" && !data_.liquids.count(p[2].asSymbol()))) refuse(p, "a sea is of water" + (p[2].isSymbol() ? ", and " + p[2].asSymbol() + " is not known yet" : ""));
                    spec.seaOf = p[2].asSymbol();
                    share.asList().pop_back();
                }
                spec.sea = number(share, "sea, the share of the surface under water,", 0, 1, false);
                if (!PlanetSpec::validSea(spec.sea))
                    refuse(p, "sea takes a share from 0 to " + text(PlanetSpec::mostSea) + " or 1 for a continuous sea");
            }
            else if (key == "landforms") {
                std::string known;
                const LandformsKind* kind = nullptr;
                for (const auto& k : landformsKinds()) {
                    known += (known.empty() ? "" : " or ") + std::string(k.name);
                    if (p.size() > 1 && p[1].isSymbol() && p[1].asSymbol() == k.name) kind = &k;
                }
                if (!kind) refuse(p, "landforms are " + known + (p.size() > 1 && p[1].isSymbol() ? ", not " + p[1].asSymbol() : ""));
                spec.landforms = kind->name;
                for (size_t j = 2; j < p.size(); ++j) {
                    const std::string all = spec.landforms + " takes ";
                    const auto own = named(p[j], (all + "parameters such as (seed n)").c_str());
                    const auto it = std::find_if(kind->parameters.begin(), kind->parameters.end(), [&](const auto& k) { return own == k.name; });
                    if (it == kind->parameters.end()) {
                        std::string list;
                        for (const auto& k : kind->parameters) list += (list.empty() ? "" : " and ") + std::string(k.name);
                        refuse(p[j], all + (list.empty() ? "no parameters" : list) + ", not " + own);
                    }
                    if (spec.values.count(own)) refuse(p[j], spec.landforms + " has two of " + own);
                    spec.values[own] = number(p[j], own + " of " + spec.landforms, it->low, it->high, true);
                }
            } else if (key == "weather-grid" || key == "cloud-field") {
                if (p.size() != 3 || !p[1].isSymbol() || !p[2].isSymbol())
                    refuse(p, "expected (" + key + " file sha256)");
                const bool cloudsOnly = key == "cloud-field";
                auto& field = cloudsOnly ? spec.cloudField : spec.weatherGrid;
                field = loadWeatherGrid((std::filesystem::path(basePath_) / p[1].asSymbol()).lexically_normal().string(),
                                        p[2].asSymbol(), cloudsOnly);
            } else if (key == "height-source") {
                if (p.size() != 3 || !p[1].isSymbol() || !p[2].isSymbol())
                    refuse(p, "expected (height-source file sha256)");
                spec.heightRevision = p[2].asSymbol();
                if (spec.heightRevision.size() != 64 || spec.heightRevision.find_first_not_of("0123456789abcdef") != std::string::npos)
                    refuse(p, "height-source requires lowercase SHA-256");
                spec.heightPath = (std::filesystem::path(basePath_) / p[1].asSymbol()).lexically_normal().string();
            } else if (key == "height-map") {
                if ((p.size() != 3 && p.size() != 4) || !p[1].isSymbol() || !p[2].isSymbol() ||
                    (p.size() == 4 && !p[3].isNumber()))
                    refuse(p, "expected (height-map file revision [scale])");
                const auto& id = p[2].asSymbol();
                const double scale = p.size() == 4 ? p[3].asNumber() : 1.;
                if (id.empty() || id.size() > 128 ||
                    id.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_") != std::string::npos)
                    refuse(p, "height-map revision needs a short identifier of letters, digits, dashes or underscores");
                if (!(scale > 0 && scale <= 1)) refuse(p, "height-map scale must be positive and at most one");
                const auto path = (std::filesystem::path(basePath_) / p[1].asSymbol()).lexically_normal();
                if (!std::filesystem::is_regular_file(path)) refuse(p, "missing height-map file " + path.string());
                spec.heightMap = PlanetSpec::HeightMap{path.string(), id, scale};
            } else if (key == "ground-finish") {
                if (p.size() != 2 || !p[1].isSymbol()) refuse(p, "expected (ground-finish material)");
                const auto id = requireMaterial(p[1].asSymbol());
                const auto& mat = data_.materials.materials().at(id);
                if (!mat.baseMap || data_.materials.images().at(mat.baseMap-1).relief < 0)
                    refuse(p, "ground-finish requires a dielectric finish");
                if (mat.frequency != 1) refuse(p, "ground-finish uses a one metre tile");
                spec.groundFinish = id;
            } else if (key == "scatter" || key == "fragments" || key == "surface-mix") {
                if (p.size() != 2 || !p[1].isSymbol()) refuse(p, key + " takes a JSON file name");
                const auto path = (std::filesystem::path(basePath_) / p[1].asSymbol()).lexically_normal().string();
                try {
                    if (key == "scatter") spec.scatter = readScatter(path);
                    else if (key == "surface-mix") spec.surfaceMix = readSurfaceMix(path);
                    else spec.fragments = readFragments(path);
                } catch (const std::exception& e) {
                    refuse(p, path + ": " + e.what());
                }
            } else if (key == "snow") {
                if (p.size() != 2 || !p[1].isSymbol()) refuse(p, "snow of a planet takes the name of a file");
                const auto path = std::filesystem::weakly_canonical(std::filesystem::path(basePath_) / p[1].asSymbol()).string();
                std::ifstream file(path);
                if (!file) refuse(p, "there is no table of snow " + path);
                try {
                    spec.snow = std::make_shared<const Snow>(file);
                } catch (const std::exception& e) {
                    refuse(p, path + ": " + e.what());
                }
            } else if (key == "solid-facets") {
                PhysicsScene::arity(p, 2);
                spec.solidFacets = PlanetSpec::SolidFacets{
                    float(PhysicsScene::number(p[1], 1, 3, "solid-facets index")),
                    float(PhysicsScene::number(p[2], .001, .5, "solid-facets RMS slope"))};
            } else if (key == "bare" || key == "ice") {
                const std::string what = (key == "bare" ? "bare, the color of ground without plants," : "ice, the color of a frozen sea,") + std::string(" takes red, green and blue from 0 to 1");
                if (p.size() != 4) refuse(p, what);
                auto& color = (key == "bare" ? spec.bare : spec.ice).emplace();
                for (size_t k = 0; k < 3; ++k) {
                    if (!p[k + 1].isNumber() || !(p[k + 1].asNumber() >= 0 && p[k + 1].asNumber() <= 1)) refuse(p, what);
                    color[k] = float(p[k + 1].asNumber());
                }
            } else if (key == "gas") {
                auto& gas = spec.gas.emplace();
                std::set<std::string> seen;
                for (size_t j = 1; j < p.size(); ++j) {
                    const auto part = named(p[j], "gas takes height, scatter and absorb");
                    if (!seen.insert(part).second) refuse(p[j], "duplicate gas " + part);
                    if (part == "height") {
                        gas.height = number(p[j], "gas height", GasColumn::minHeight, GasColumn::maxHeight, false);
                    } else if (part == "scatter" || part == "absorb") {
                        PhysicsScene::arity(p[j], 3);
                        auto& depth = part == "scatter" ? gas.scatter : gas.absorb;
                        for (int k = 0; k < 3; ++k)
                            depth[k] = PhysicsScene::number(p[j][k + 1], 0, GasColumn::maxDepth, "gas " + part);
                    } else refuse(p[j], "unknown gas property " + part);
                }
                if (seen.size() != 3) refuse(p, "gas needs height, scatter and absorb");
                for (int k = 0; k < 3; ++k)
                    if (gas.depth(k) > GasColumn::maxDepth) refuse(p, "combined gas depth exceeds 8");
            } else if (key == "thermal") {
                PhysicsScene::arity(p, 2);
                spec.thermal = PlanetSpec::Thermal{
                    float(PhysicsScene::number(p[1], 0, 1.e12, "thermal base")),
                    float(PhysicsScene::number(p[2], 0, 1.e12, "thermal normal"))};
            } else if (key == "placement-origin") {
                PhysicsScene::arity(p, 5);
                spec.placementOrigin = PlanetSpec::Placement{
                    PhysicsScene::number(p[1], -90, 90, "placement latitude"),
                    PhysicsScene::number(p[2], -180, 180, "placement longitude"),
                    PhysicsScene::number(p[3], -1e7, 1e8, "placement height"),
                    PhysicsScene::number(p[4], -360, 360, "placement yaw"),
                    float(PhysicsScene::number(p[5], 1e-4, 1e4, "placement scale"))};
            } else if (key == "frame") {
                if (p.size() != 2 || !p[1].isSymbol() || p[1].asSymbol() != "canonical")
                    refuse(p, "expected (frame canonical)");
                spec.canonicalFrame = true;
            } else if (key == "ground") {
                if (p.size() != 2 || !p[1].isSymbol() || (p[1].asSymbol() != "on" && p[1].asSymbol() != "off")) refuse(p, "ground of a planet is on or off");
                data_.ground = p[1].asSymbol() == "on";
            } else if (key == "air") data_.air = number(p, "air, its density against that of the Earth,", 0, 1, false);
            else if (key == "cover") {
                if (p.size() != 2 || !p[1].isNumber() ||
                    !(p[1].asNumber() == 0 || (p[1].asNumber() >= .05 && p[1].asNumber() <= .95)))
                    refuse(p, "cover takes 0 for no clouds or a share from 0.05 to 0.95");
                data_.cloudCover = p[1].asNumber();
            } else if (key == "weather" || key == "substance") {
                if (p.size() != 2 || !p[1].isSymbol()) refuse(p, key + " of a planet takes a name");
                (key == "weather" ? data_.weather : data_.cloudsOf) = p[1].asSymbol();
                if (key == "substance" && !data_.suspensions.count(data_.cloudsOf)) refuse(p, "the planet needs a (substance " + data_.cloudsOf + " ...) before it");
            } else refuse(p, "planet takes seed, radius, landforms, height-map, height-source, weather-grid, cloud-field, sea, weather, cover, substance, snow, scatter, fragments, surface-mix, ground-finish, bare, ice, solid-facets, thermal, air, gas, frame, placement-origin and ground, not " + key);
        }
        if (spec.heightMap && (planetKeys_.count("landforms") || spec.sea != 0))
            refuse(expr, "height-map supplies the landforms of a dry surface");
        if (spec.groundFinish && !data_.ground) refuse(expr, "ground-finish requires ground");
        if (!data_.ground) data_.air = 0; // there is nothing to hold it
        if (!planetKeys_.count("seed") && !spec.canonicalFrame) refuse(expr, "planet needs a seed, for example (planet (seed 1))");
        // Without a word on the sea there is as much as goes with the landforms.
        if (!planetKeys_.count("sea"))
            for (const auto& k : landformsKinds()) if (spec.landforms == k.name) spec.sea = k.sea;
        data_.planet = true, data_.land = spec.seed;
    }

    // (clear (box x0 z0 x1 z1) (margin m)) - no plant has its foot there
    void processClear(const SExp& expr) {
        static const std::string form = "Expected (clear (box x0 z0 x1 z1) (margin m)), with the lowest x and z first. The margin may be left out";
        std::optional<Clearing::Box> box;
        std::optional<double> margin;
        for (size_t i = 1; i < expr.size(); ++i) {
            const auto& p = expr[i];
            if (!p.isList() || !p.size() || !p[0].isSymbol()) throw std::runtime_error(form);
            const auto& key = p.head();
            if (key == "box" && !box && p.size() == 5) {
                double v[4];
                for (int k = 0; k < 4; ++k) v[k] = PhysicsScene::number(p[size_t(k) + 1], -1e7, 1e7, "clear box");
                box = Clearing::Box{v[0], v[1], v[2], v[3]};
            } else if (key == "margin" && !margin && p.size() == 2)
                margin = PhysicsScene::number(p[1], 0, 1e5, "clear margin");
            else
                throw std::runtime_error(form + ". Found " + key + " with " + std::to_string(p.size() - 1) + " values" + ((key == "box" && box) || (key == "margin" && margin) ? ", for the second time" : ""));
        }
        if (!box || box->x0 >= box->x1 || box->z0 >= box->z1) throw std::runtime_error(form);
        const double m = margin.value_or(0);
        data_.clearing.push_back({box->x0 - m, box->z0 - m, box->x1 + m, box->z1 + m});
    }

    // (toward x y z), as a direction of length 1.
    std::array<double, 3> wayOf(const SExp& p) const {
        if (p.size() != 4 || !p[1].isNumber() || !p[2].isNumber() || !p[3].isNumber()) refuse(p, p.head() + " takes a direction of three numbers");
        std::array<double, 3> v{p[1].asNumber(), p[2].asNumber(), p[3].asNumber()};
        const double n = std::hypot(v[0], v[1], v[2]);
        if (!(n > 0 && std::isfinite(n))) refuse(p, p.head() + " needs a direction, not 0 0 0");
        for (double& x : v) x /= n;
        return v;
    }

    // A file named in a scene, which has to be there.
    std::string fileBeside(const SExp& p, const std::string& what) const {
        const auto path = std::filesystem::weakly_canonical(std::filesystem::path(basePath_) / p.asSymbol()).string();
        if (!std::filesystem::is_regular_file(path)) refuse(p, "there is no " + what + " " + path);
        return path;
    }

    // (distant NAME (at x y z) (r m) (axis x y z) (turn degrees) (color r g b) (picture "a.png")
    //   (rings (inner m) (outer m) (picture "b.png")))
    void processDistant(const SExp& expr) {
        static const std::string form = "distant takes a name, then (at x y z), (r meters) and, if wanted, (axis x y z), (turn degrees), (color r g b), (picture file), (veil (inner ratio) (outer ratio) (depth n) (albedo r g b)), (sheet file [(precision 16)] (radius ratio) [(thickness ratio) [(profile f0 f1 f2 f3) [(upper-drift radians-per-second) [(flow drift amplitudeA rateA amplitudeB rateB)]]] [(detail file repeats) [(taper K)]]] (depth n) (drift radians-per-second) (albedo r g b)), (light (toward x y z) (strength n)) (rings (inner meters) (outer meters) (picture file)), (track (center x y z) (u x y z) (v x y z)) and (focus metres-per-unit)";
        if (expr.size() < 2 || !expr[1].isSymbol()) refuse(expr, form);
        Distant d;
        d.name = expr[1].asSymbol();
        for (const auto& other : data_.distant) if (other.name == d.name) refuse(expr, "there are two distant " + d.name);
        if (data_.distant.size() == 1024) refuse(expr, "a scene has at most 1024 distant bodies");
        // Reads what the form p says, once each.
        const auto read = [&](const SExp& p, std::set<std::string>& seen, const std::string& of) {
            if (!p.isList() || !p.size() || !p[0].isSymbol()) refuse(p.line ? p : expr, form);
            if (!seen.insert(p.head()).second) refuse(p, of + " has two of " + p.head());
            return p.head();
        };
        const auto readNumbers = [&](const SExp& p, size_t count, double low, double high, auto& v) {
            if (count > v.size() || p.size() != count + 1) refuse(p, p.head() + " takes " + std::to_string(count) + (count == 1 ? " number" : " numbers"));
            for (size_t k = 0; k < count; ++k) {
                if (!p[k + 1].isNumber()) refuse(p, p.head() + " takes numbers");
                v[k] = p[k + 1].asNumber();
                if (!(v[k] >= low && v[k] <= high)) refuse(p, "a number of " + p.head() + " is out of its range");
            }
        };
        const auto numbers = [&](const SExp& p, size_t count, double low, double high) {
            std::array<double,3> v{};
            readNumbers(p,count,low,high,v);
            return v;
        };
        const auto picture = [&](const SExp& p) {
            if (p.size() != 2 || !p[1].isSymbol()) refuse(p, "picture takes the name of a file");
            return fileBeside(p[1], "picture");
        };
        std::set<std::string> seen, ofRings;
        for (size_t i = 2; i < expr.size(); ++i) {
            const auto& p = expr[i];
            const auto key = read(p, seen, "distant " + d.name);
            if (key == "at") d.at = numbers(p, 3, -1e16, 1e16);
            else if (key == "r") d.radius = numbers(p, 1, 1, 1e13)[0];
            else if (key == "axis") d.axis = wayOf(p);
            else if (key == "focus") {
                if (std::any_of(data_.distant.begin(), data_.distant.end(), [](const auto& b) { return b.focus > 0; }))
                    refuse(p, "only one distant body may have focus");
                d.focus = numbers(p, 1, 1e-12, 1e12)[0];
            } else if (key == "track") {
                auto& path = d.track.emplace();
                std::set<std::string> fields;
                for (size_t j = 1; j < p.size(); ++j) {
                    const auto part = read(p[j], fields, "track");
                    const auto v = numbers(p[j], 3, -1e18, 1e18);
                    if (part == "center") path.center = v;
                    else if (part == "u") path.u = v;
                    else if (part == "v") path.v = v;
                    else refuse(p[j], "track takes center, u and v");
                }
                const auto& a = path.u;
                const auto& b = path.v;
                if (fields.size() != 3 || !(std::hypot(a[1]*b[2]-a[2]*b[1], a[2]*b[0]-a[0]*b[2], a[0]*b[1]-a[1]*b[0]) > 0))
                    refuse(p, "track needs a center and two independent vectors u and v");
            }
            else if (key == "turn") d.turn = numbers(p, 1, -1e6, 1e6)[0] * M_PI / 180;
            else if (key == "color") {
                const auto c = numbers(p, 3, 0, 1);
                d.color = {float(c[0]), float(c[1]), float(c[2])};
            } else if (key == "veil") {
                auto& veil = d.veil.emplace();
                std::set<std::string> fields;
                for (size_t j = 1; j < p.size(); ++j) {
                    const auto part = read(p[j], fields, "veil");
                    if (part == "inner") veil.inner = numbers(p[j], 1, 1, 2)[0];
                    else if (part == "outer") veil.outer = numbers(p[j], 1, 1, 2)[0];
                    else if (part == "depth") veil.depth = numbers(p[j], 1, 0, 100)[0];
                    else if (part == "albedo") veil.albedo = numbers(p[j], 3, 0, 1);
                    else refuse(p[j], "veil takes inner, outer, depth and albedo");
                }
                if (fields.size() != 4) refuse(p, "veil needs inner, outer, depth and albedo");
                if (float(veil.inner) >= float(veil.outer)) refuse(p, "veil edges must be distinct in single precision, inner before outer");
                if (float(veil.depth) <= 0) refuse(p, "veil depth must be positive in single precision");
            } else if (key == "sheet") {
                auto& sheet = d.sheet.emplace();
                if (p.size() < 2 || !p[1].isSymbol()) refuse(p, "sheet needs a picture file");
                sheet.picture = fileBeside(p[1], "sheet picture");
                std::set<std::string> fields;
                for (size_t j = 2; j < p.size(); ++j) {
                    const auto part = read(p[j], fields, "sheet");
                    if (part == "radius") sheet.ratio = numbers(p[j], 1, 1, 2)[0];
                    else if (part == "precision") {
                        if (p[j].size() != 2 || !p[j][1].isNumber() || p[j][1].asNumber() != 16)
                            refuse(p[j], "sheet precision takes 16");
                        sheet.depth16 = true;
                    }
                    else if (part == "thickness") sheet.thickness = numbers(p[j], 1, 0, 1)[0];
                    else if (part == "profile") {
                        auto& f = sheet.fractions.emplace();
                        readNumbers(p[j], f.size(), 0, 1, f);
                        const double total = f[0]+f[1]+f[2]+f[3];
                        if (std::abs(total-1) > 1.e-6) refuse(p[j], "sheet profile must sum to one");
                        for (auto& x : f) x /= total;
                    }
                    else if (part == "detail") {
                        const auto& tile = p[j];
                        if (tile.size() != 3 || !tile[1].isSymbol() || !tile[2].isNumber())
                            refuse(tile, "sheet detail takes a picture file and repeat count");
                        const double n = tile[2].asNumber();
                        if (!(n >= 2 && n <= 16384 && std::fmod(n, 2.) == 0))
                            refuse(tile, "sheet detail needs an even repeat count from 2 to 16384");
                        sheet.detail = fileBeside(tile[1], "sheet detail picture");
                        sheet.repeats = int(n);
                    }
                    else if (part == "taper") sheet.taper = numbers(p[j], 1, 0, .75)[0];
                    else if (part == "depth") sheet.depth = numbers(p[j], 1, 0, 100)[0];
                    else if (part == "drift") sheet.drift = numbers(p[j], 1, -1, 1)[0];
                    else if (part == "upper-drift") sheet.upperDrift = numbers(p[j], 1, -1, 1)[0];
                    else if (part == "flow") {
                        auto& f = sheet.flow.emplace();
                        readNumbers(p[j], f.size(), -40, 40, f);
                        if (std::abs(f[0]) > 1 || std::abs(f[1]) > .1 || std::abs(f[3]) > .1)
                            refuse(p[j], "flow drift or amplitude out of its range");
                    }
                    else if (part == "albedo") sheet.albedo = numbers(p[j], 3, 0, 1);
                    else refuse(p[j], "sheet takes radius, depth, drift, albedo and optional precision, thickness, profile, upper-drift, flow, detail and taper");
                }
                if (!fields.count("radius") || !fields.count("depth") || !fields.count("drift") || !fields.count("albedo"))
                    refuse(p, "sheet needs radius, depth, drift and albedo");
                if (const auto error = sheet.invalidGeometry()) refuse(p, error);
            } else if (key == "picture") d.picture = picture(p);
            else if (key == "light") {
                auto& light = d.light.emplace();
                std::set<std::string> ofLight;
                for (size_t j = 1; j < p.size(); ++j) {
                    const auto own = read(p[j], ofLight, "light");
                    if (own == "toward") light.toward = wayOf(p[j]);
                    else if (own == "strength") light.strength = numbers(p[j], 1, 0, 1e9)[0];
                    else refuse(p[j], "the light of a distant body takes toward and strength, not " + own);
                }
                if (ofLight.size() != 2) refuse(p, "the light of a distant body needs toward and strength");
            }
            else if (key == "rings") {
                auto& rings = d.rings.emplace();
                for (size_t j = 1; j < p.size(); ++j) {
                    const auto own = read(p[j], ofRings, "rings");
                    if (own == "inner") rings.inner = numbers(p[j], 1, 1, 1e14)[0];
                    else if (own == "outer") rings.outer = numbers(p[j], 1, 1, 1e14)[0];
                    else if (own == "picture") rings.picture = picture(p[j]);
                    else refuse(p[j], "rings take inner, outer and picture, not " + own);
                }
                if (ofRings.size() != 3) refuse(p, "rings need inner, outer and picture");
            } else refuse(p, form + ", not " + key);
        }
        if (!seen.count("at") || !seen.count("r")) refuse(expr, "distant " + d.name + " needs a place and a radius, such as (at 384400000 0 0) (r 1737400)");
        if (d.rings && !(d.rings->inner >= d.radius && d.rings->outer > d.rings->inner)) refuse(expr, "rings begin outside of the ball, and their outer edge is further out than the inner one");
        if (d.veil && d.sheet) {
            const double half = .5 * d.sheet->thickness;
            if (d.veil->inner < d.sheet->ratio + half || float(d.veil->inner) < float(d.sheet->ratio) + float(half))
                refuse(expr, "veil must lie outside the sheet");
        }
        data_.distant.push_back(std::move(d));
    }

    // (far-lights "file")
    void processFarLights(const SExp& expr) {
        if (data_.farLights) refuse(expr, "a scene has one far-lights");
        if (expr.size() != 2 || !expr[1].isSymbol()) refuse(expr, "far-lights takes the name of a file and nothing else");
        FarLights far;
        const auto path = fileBeside(expr[1], "file of far lights");
        std::ifstream file(path);
        try {
            far.lights = FarLights::read(file);
        } catch (const std::exception& e) {
            refuse(expr, path + ", " + e.what());
        }
        data_.farLights = std::move(far);
    }

    static bool symbolOn(const SExp& v) {
        auto name = PhysicsScene::symbol(v);
        if (name == "on" || name == "true" || name == "yes")
            return true;
        if (name=="off" || name=="false" || name=="no") return false;
        throw std::runtime_error("Expected on or off");
    }

    void processRender(const SExp& expr) {
        RenderSettings& r = data_.render;
        for (size_t i = 1; i < expr.size(); i++) {
            const auto& prop = expr[i];
            PhysicsScene::arity(prop, 1);
            const std::string& key = prop.head();
            const SExp& v = prop[1];
            if (key == "lens-sampling") {
                const auto sampling = PhysicsScene::choice(prop, {"full", "meshes", "objects"});
                r.lensSampling = sampling == "objects" ? LensSampling::Objects :
                                 sampling == "meshes" ? LensSampling::Meshes : LensSampling::Full;
            } else if (key == "lens-samples") {
                const double count = PhysicsScene::number(v, 2, 8, key);
                if (count != std::floor(count))
                    throw std::runtime_error("lens-samples requires an integer");
                r.lensSamples = uint32_t(count);
            } else if (key == "focus-distance") {
                r.focusDistance = float(PhysicsScene::number(v, .001, 1e6, key));
            } else if (key == "aperture") {
                r.aperture = float(PhysicsScene::number(v, 0, 100, key));
            } else if (key == "focal-length") {
                hasFocalLength_ = true;
                r.focalLength = float(PhysicsScene::number(v, 5, 500, key));
            } else if (key == "caustics") {
                r.caustics = symbolOn(v);
            } else if (key == "caustic-grid") {
                r.causticGrid = static_cast<uint32_t>(PhysicsScene::number(v, 1, 512, key));
            } else if (key == "caustic-cell-size") {
                r.causticCellSize = float(PhysicsScene::number(v, .005, 1, key));
            } else if (key == "mesh-caustics") {
                r.meshCaustics = symbolOn(v);
            } else throw std::runtime_error("Unknown render property " + key);
        }
    }

    void processDirectional(const SExp& expr) {
        auto& source = data_.lights.directional;
        if (source) refuse(expr, "only one additional directional light is supported");
        auto& light = source.emplace();
        std::set<std::string> seen;
        for (size_t i = 1; i < expr.size(); ++i) {
            const auto& p = expr[i];
            if (!p.isList() || p.size() < 2 || !p[0].isSymbol()) refuse(p, "expected a directional property");
            const auto& key = p.head();
            if (!seen.insert(key).second) refuse(p, "duplicate directional " + key);
            auto scalar = [&](int index, double upper) {
                const double v = PhysicsScene::number(p[index], 0, upper, "directional " + key);
                if (v > 0 && !std::isnormal(float(v))) refuse(p, "directional " + key + " is too small to represent");
                return float(v);
            };
            if (key == "toward") {
                light.toward = wayOf(p);
            } else if (key == "color") {
                PhysicsScene::arity(p, 3);
                light.local.r = scalar(1,1);
                light.local.g = scalar(2,1);
                light.local.b = scalar(3,1);
            } else if (key == "intensity") {
                PhysicsScene::arity(p, 1);
                light.local.intensity = scalar(1,1000);
            } else if (key == "shadow") {
                light.shadow = PhysicsScene::choice(p, {"on","off"}) == "on";
            } else refuse(p, "unknown directional property " + key);
        }
        if (seen.size() != 4) refuse(expr, "directional requires toward, color, intensity and shadow");
    }

    // (sun (azimuth 45) (elevation 30) (color 1 0.98 0.9) (intensity 1.2))
    // or (sun (direction x y z) (color r g b) (intensity i))
    void processSun(const SExp& expr) {
        SunLight& sun = data_.lights.sun;

        for (size_t i = 1; i < expr.size(); i++) {
            const auto& prop = expr[i];
            if (!prop.isList() || prop.size() == 0) continue;

            const std::string& key = prop.head();

            if (key == "azimuth" || key == "elevation" || key == "direction") sun.ofPlanet = false;
            if (key == "toward") {
                // From the planet to the sun, along the axes of the planet
                for (size_t k = 1; k < expr.size(); ++k)
                    if (const auto& other = expr[k]; other.isList() && other.size() && (other.head() == "azimuth" || other.head() == "elevation" || other.head() == "direction")) refuse(prop, "sun takes toward or " + other.head() + ", not both");
                const auto way = wayOf(prop);
                std::copy(way.begin(), way.end(), sun.toward), sun.ofPlanet = true;
            } else if (key == "azimuth" && prop.size() >= 2) {
                sun.azimuth = static_cast<float>(prop[1].asNumber());
            } else if (key == "elevation" && prop.size() >= 2) {
                sun.elevation = static_cast<float>(prop[1].asNumber());
            } else if (key == "direction" && prop.size() >= 4) {
                // Convert direction to azimuth/elevation
                float x = static_cast<float>(prop[1].asNumber());
                float y = static_cast<float>(prop[2].asNumber());
                float z = static_cast<float>(prop[3].asNumber());
                float len = std::sqrt(x*x + y*y + z*z);
                if (len > 0.001f) {
                    x /= len; y /= len; z /= len;
                    sun.elevation = std::asin(y) * 180.0f / 3.14159265f;
                    sun.azimuth = std::atan2(x, z) * 180.0f / 3.14159265f;
                }
            } else if ((key == "color" || key == "rgb") && prop.size() >= 4) {
                sun.r = static_cast<float>(prop[1].asNumber());
                sun.g = static_cast<float>(prop[2].asNumber());
                sun.b = static_cast<float>(prop[3].asNumber());
            } else if (key == "intensity" && prop.size() >= 2) {
                sun.intensity = static_cast<float>(prop[1].asNumber());
            } else if (key == "radius" && prop.size() >= 2) {
                sun.angularRadius = static_cast<float>(prop[1].asNumber());
            } else if (key == "ambient" && prop.size() >= 2) {
                sun.ambient = static_cast<float>(prop[1].asNumber());
            } else if (key == "haze" && prop.size() >= 2) {
                sun.haze = static_cast<float>(prop[1].asNumber());
            }
        }
    }

    // (light (at x y z) (color r g b) (intensity i))
    void processPointLight(const SExp& expr) {
        Light light;
        light.type = static_cast<uint32_t>(LightType::Point);
        light.dirX = 0; light.dirY = 5; light.dirZ = 0;  // Default position
        light.r = 1; light.g = 1; light.b = 1;           // Default white
        light.intensity = 1.0f;

        for (size_t i = 1; i < expr.size(); i++) {
            const auto& prop = expr[i];
            if (!prop.isList() || prop.size() == 0) continue;

            const std::string& key = prop.head();

            if ((key == "at" || key == "position") && prop.size() >= 4) {
                light.dirX = static_cast<float>(prop[1].asNumber());
                light.dirY = static_cast<float>(prop[2].asNumber());
                light.dirZ = static_cast<float>(prop[3].asNumber());
            } else if ((key == "color" || key == "rgb") && prop.size() >= 4) {
                light.r = static_cast<float>(prop[1].asNumber());
                light.g = static_cast<float>(prop[2].asNumber());
                light.b = static_cast<float>(prop[3].asNumber());
            } else if (key == "intensity" && prop.size() >= 2) {
                light.intensity = static_cast<float>(prop[1].asNumber());
            }
        }

        data_.lights.pointLights.push_back(light);
    }

    // (spot (at x y z) (aim x y z) (color r g b) (intensity i) (angle outer inner) (gobo pattern scale))
    void processSpotLight(const SExp& expr) {
        SpotLight spot;
        spot.posX = 0; spot.posY = 5; spot.posZ = 0;   // Default position
        spot.dirX = 0; spot.dirY = -1; spot.dirZ = 0;  // Default pointing down
        spot.r = 1; spot.g = 1; spot.b = 1;            // Default white
        spot.intensity = 10.0f;
        spot.cosInner = std::cos(15.0f * 3.14159265f / 180.0f);  // 15 degree inner
        spot.cosOuter = std::cos(30.0f * 3.14159265f / 180.0f);  // 30 degree outer
        spot.goboPattern = 0;  // No gobo
        spot.goboScale = 1.0f;

        // Track aim point separately so we can compute direction after position is known
        float aimX = 0, aimY = 0, aimZ = 0;
        bool hasAim = false;

        for (size_t i = 1; i < expr.size(); i++) {
            const auto& prop = expr[i];
            if (!prop.isList() || prop.size() == 0) continue;

            const std::string& key = prop.head();

            if ((key == "at" || key == "position") && prop.size() >= 4) {
                spot.posX = static_cast<float>(prop[1].asNumber());
                spot.posY = static_cast<float>(prop[2].asNumber());
                spot.posZ = static_cast<float>(prop[3].asNumber());
            } else if ((key == "aim" || key == "target") && prop.size() >= 4) {
                // Aim point - direction will be computed after position is parsed
                aimX = static_cast<float>(prop[1].asNumber());
                aimY = static_cast<float>(prop[2].asNumber());
                aimZ = static_cast<float>(prop[3].asNumber());
                hasAim = true;
            } else if (key == "direction" && prop.size() >= 4) {
                // Explicit direction vector - normalize it
                float dx = static_cast<float>(prop[1].asNumber());
                float dy = static_cast<float>(prop[2].asNumber());
                float dz = static_cast<float>(prop[3].asNumber());
                float mag = std::sqrt(dx*dx + dy*dy + dz*dz);
                if (mag > 0.001f) {
                    spot.dirX = dx / mag;
                    spot.dirY = dy / mag;
                    spot.dirZ = dz / mag;
                }
            } else if ((key == "color" || key == "rgb") && prop.size() >= 4) {
                spot.r = static_cast<float>(prop[1].asNumber());
                spot.g = static_cast<float>(prop[2].asNumber());
                spot.b = static_cast<float>(prop[3].asNumber());
            } else if (key == "intensity" && prop.size() >= 2) {
                spot.intensity = static_cast<float>(prop[1].asNumber());
            } else if (key == "angle" && prop.size() >= 2) {
                // (angle outer) or (angle outer inner)
                float outer = static_cast<float>(prop[1].asNumber());
                float inner = (prop.size() >= 3) ? static_cast<float>(prop[2].asNumber()) : outer * 0.8f;
                spot.cosOuter = std::cos(outer * 3.14159265f / 180.0f);
                spot.cosInner = std::cos(inner * 3.14159265f / 180.0f);
            } else if (key == "gobo" && prop.size() >= 2) {
                // (gobo pattern) or (gobo pattern scale)
                const std::string& pattern = prop[1].asSymbol();
                if (pattern == "bars") spot.goboPattern = static_cast<uint32_t>(GoboPattern::Bars);
                else if (pattern == "grid") spot.goboPattern = static_cast<uint32_t>(GoboPattern::Grid);
                else if (pattern == "dots") spot.goboPattern = static_cast<uint32_t>(GoboPattern::Dots);
                else if (pattern == "radial") spot.goboPattern = static_cast<uint32_t>(GoboPattern::Radial);
                else if (pattern == "noise") spot.goboPattern = static_cast<uint32_t>(GoboPattern::Noise);
                if (prop.size() >= 3) {
                    spot.goboScale = static_cast<float>(prop[2].asNumber());
                }
            }
        }

        // Compute direction from aim point if specified
        if (hasAim) {
            float dx = aimX - spot.posX;
            float dy = aimY - spot.posY;
            float dz = aimZ - spot.posZ;
            float mag = std::sqrt(dx*dx + dy*dy + dz*dz);
            if (mag > 0.001f) {
                spot.dirX = dx / mag;
                spot.dirY = dy / mag;
                spot.dirZ = dz / mag;
            }
        }

        data_.lights.spotLights.push_back(spot);
    }

    // (lamp (at x y z) (lumens l) (rgb r g b) (r radius) (beam degrees) (aim x y z))
    // aim is a point. Without it a beam shines down.
    void processLamp(const SExp& expr) {
        Lamp lamp;
        std::optional<std::array<float, 3>> aim;
        for (size_t i = 1; i < expr.size(); ++i) {
            const auto& prop = expr[i];
            const std::string key = prop.head();
            const auto one = [&](double lo, double hi) {
                PhysicsScene::arity(prop, 1);
                return float(PhysicsScene::number(prop[1], lo, hi, key));
            };
            const auto three = [&](double lo, double hi) {
                PhysicsScene::arity(prop, 3);
                std::array<float, 3> v;
                for (int k = 0; k < 3; ++k) v[k] = float(PhysicsScene::number(prop[k + 1], lo, hi, key));
                return v;
            };
            const auto put = [](const std::array<float, 3>& v, float (&to)[3]) { std::copy(v.begin(), v.end(), to); };
            if (key == "at") put(three(-1e8, 1e8), lamp.at);
            else if (key == "aim") aim = three(-1e8, 1e8);
            else if (key == "rgb") put(three(0, 1e6), lamp.rgb);
            else if (key == "lumens") lamp.lumens = one(0, 1e12);
            else if (key == "beam") lamp.beam = one(0, 180);
            else if (key == "r") lamp.radius = one(0.0001, 1e4);
            else throw std::runtime_error("Unknown lamp property " + key);
        }
        if (lamp.beam > 0 && lamp.beam < 1) throw std::runtime_error("The beam of a lamp is 1 to 180 degrees wide, or 0 for all around");
        if (aim) {
            const float d[3] = {(*aim)[0] - lamp.at[0], (*aim)[1] - lamp.at[1], (*aim)[2] - lamp.at[2]};
            const float far = std::hypot(d[0], d[1], d[2]);
            if (far <= 0) throw std::runtime_error("lamp cannot aim at itself");
            for (int k = 0; k < 3; ++k) lamp.aim[k] = d[k] / far;
        }
        data_.lights.lamps.push_back(lamp);
    }

    // A source names a unique emitting primitive by its scene material.
    void resolveProjector() {
        auto& lamp = data_.physics;
        lamp.sourceMaterial = requireMaterial(lamp.source);
        const auto& material = data_.materials.materials().at(lamp.sourceMaterial);
        if (material.type != uint32_t(MaterialType::Emissive))
            throw std::runtime_error("Projector source requires an emissive material");
        for (auto root : data_.csg.roots()) {
            const auto& node = data_.csg.nodes().at(root);
            if (node.type != uint32_t(CSGNodeType::Primitive) || node.materialId != lamp.sourceMaterial)
                continue;
            const auto& p = data_.csg.primitives().at(node.left);
            const auto& transform = data_.csg.transforms().at(node.left);
            const bool cylinder = p.type == uint32_t(CSGPrimType::Cylinder);
            if (lamp.sourcePrimitive != UINT32_MAX || (!cylinder && p.type != uint32_t(CSGPrimType::Sphere)))
                throw std::runtime_error("Projector source must identify one sphere or cylinder");
            if (cylinder && (transform.rotX || transform.rotZ || p.param1 <= 0))
                throw std::runtime_error("Projector filaments require an upright cylinder with positive length");
            lamp.sourcePrimitive = node.left;
            lamp.lightX = p.x;
            lamp.lightY = p.y;
            lamp.lightZ = p.z;
            lamp.sourceRadius = p.param0 * transform.scale;
            lamp.sourceLength = cylinder ? p.param1 * transform.scale : 0;
            lamp.lightY += lamp.sourceLength * .5; // CSG cylinders start at their base.
            // Reference intensity is broadside. The shader weights the curved
            // side and visible cap separately for each outgoing direction.
            lamp.intensity = material.emissive * lamp.sourceRadius *
                (cylinder ? 2 * lamp.sourceLength : 3.14159265359 * lamp.sourceRadius);
        }
        if (lamp.sourceRadius <= 0)
            throw std::runtime_error("Missing or invalid projector source " + lamp.source);
    }

    void processFloor(const SExp& expr) {
        auto& floor = data_.floor;
        if (floor.enabled) throw std::runtime_error("Duplicate floor");
        floor.enabled = true;
        std::set<std::string> seen;
        bool collision = false;
        for (size_t i = 1; i < expr.size(); ++i) {
            const auto& p = expr[i];
            if (p.isSymbol() && floor.materialName.empty()) {
                floor.materialName = PhysicsScene::symbol(p);
                continue;
            }
            const auto& key = p.head();
            PhysicsScene::arity(p, 1);
            if (!seen.insert(key).second) throw std::runtime_error("Duplicate floor property " + key);
            if (key == "y")
                floor.y = float(PhysicsScene::number(p[1], -PhysicsScene::coordinateLimit,
                                                     PhysicsScene::coordinateLimit, "floor y"));
            else if (key == "collision")
                collision = PhysicsScene::choice(p, {"on", "off"}) == "on";
            else
                throw std::runtime_error("Unknown floor property " + key);
        }
        if (collision) data_.physics.floorY = floor.y;
    }

    // (background r g b) - universe color for rays that miss everything
    void processBackground(const SExp& expr) {
        if (expr.size() >= 4) {
            data_.background.r = static_cast<float>(expr[1].asNumber());
            data_.background.g = static_cast<float>(expr[2].asNumber());
            data_.background.b = static_cast<float>(expr[3].asNumber());
        }
    }

    // (include "file.scene")
    void processInclude(const SExp& expr) {
        if (expr.size() != 2) {
            throw std::runtime_error("include requires a filename");
        }

        std::string filename = expr[1].asSymbol();
        auto fullPath = std::filesystem::weakly_canonical(std::filesystem::path(basePath_) / filename).string();
        if (activeIncludes_.count(fullPath)) throw std::runtime_error("Recursive include " + fullPath);

        // Prevent infinite loops
        if (includedFiles_.count(fullPath)) {
            return; // Already included
        }
        if (activeIncludes_.size() >= 64)
            throw std::runtime_error("Include nesting exceeds 64 levels");
        includedFiles_.insert(fullPath);
        activeIncludes_.insert(fullPath);

        std::string text;
        if (auto draft = data_.includeSources.find(fullPath); draft != data_.includeSources.end()) {
            text = draft->second;
        } else {
            std::ifstream file(fullPath);
            if (!file) throw std::runtime_error("Cannot open include file: " + fullPath);
            std::stringstream buffer;
            buffer << file.rdbuf();
            text = buffer.str();
        }

        // Get directory for nested includes
        std::string nestedBase = fullPath;
        size_t lastSlash = nestedBase.find_last_of("/\\");
        if (lastSlash != std::string::npos) {
            nestedBase = nestedBase.substr(0, lastSlash + 1);
        } else {
            nestedBase = basePath_;
        }

        // Parse and process included file
        std::string savedBase = basePath_, savedFile = std::exchange(file_, fullPath);
        basePath_ = nestedBase;
        SExpList expressions;
        try {
            expressions = parseSExp(text);
        } catch (const Misplaced& e) {
            refuse(e, 0); // with the name of this file
        }
        for (const auto& e : expressions) {
            processTopLevel(e);
        }
        basePath_ = savedBase, file_ = savedFile;
        activeIncludes_.erase(fullPath);
    }

    // (newell-patch name
    //   (vertices (x y z) (x y z) ...)
    //   (patch i0 i1 ... i15)
    //   ...)
    // Named after Martin Newell, creator of the Utah teapot.
    // Format: shared vertices + 16-index patches (4x4 bicubic Bezier)
    void processPatches(const SExp& expr) {
        if (expr.size() < 2) {
            throw std::runtime_error("patches requires a name");
        }

        std::string name = expr[1].asSymbol();
        std::vector<Vec3> vertices;
        std::vector<std::array<int, 16>> patchIndices;

        for (size_t i = 2; i < expr.size(); i++) {
            const auto& item = expr[i];
            if (!item.isList() || item.size() == 0) continue;

            const std::string& key = item.head();

            if (key == "vertices") {
                // (vertices (x y z) (x y z) ...)
                for (size_t j = 1; j < item.size(); j++) {
                    const auto& v = item[j];
                    if (v.isList() && v.size() >= 3) {
                        vertices.push_back(Vec3(
                            static_cast<float>(v[0].asNumber()),
                            static_cast<float>(v[1].asNumber()),
                            static_cast<float>(v[2].asNumber())
                        ));
                    }
                }
            } else if (key == "patch") {
                // (patch i0 i1 i2 ... i15)
                if (item.size() >= 17) {
                    std::array<int, 16> indices;
                    for (int j = 0; j < 16; j++) {
                        indices[j] = static_cast<int>(item[j + 1].asNumber());
                    }
                    patchIndices.push_back(indices);
                }
            }
        }

        // Build patches from vertices and indices
        std::vector<Patch> patches;
        for (const auto& indices : patchIndices) {
            Patch p;
            for (int j = 0; j < 16; j++) {
                if (indices[j] >= 0 && indices[j] < static_cast<int>(vertices.size())) {
                    p.cp[j] = vertices[indices[j]];
                }
            }
            patches.push_back(p);
        }

        data_.patchGroups[name] = std::move(patches);
    }

    // Give an OBJ's own materials scene IDs, once per mesh.
    void useFileMaterials(const std::string& name) {
        const auto found = data_.objMeshes.find(name);
        if (found == data_.objMeshes.end()) throw std::runtime_error("file-materials needs an OBJ mesh");
        auto& mesh = found->second;
        if (mesh.fileMaterials.empty()) throw std::runtime_error("No materials in the file for " + name);
        if (data_.materials.contains(name + "/" + mesh.fileMaterials[0].name)) return;
        for (const auto& library : mesh.missingLibraries)
            std::fprintf(stderr, "Cannot read material library %s, using plain gray\n", library.c_str());
        std::vector<uint32_t> ids;
        for (const auto& m : mesh.fileMaterials) {
            Material out;
            const float glow = std::max({m.emission.x, m.emission.y, m.emission.z});
            const Vec3 c = glow > 0 ? m.emission * (1 / glow) : m.diffuse;
            out.type = uint32_t(glow > 0 ? MaterialType::Emissive : MaterialType::Diffuse);
            out.r = c.x; out.g = c.y; out.b = c.z;
            out.emissive = glow;
            out.through = m.through;
            if (glow <= 0 && !(m.image.empty() && m.mask.empty()))
                out.baseMap = data_.materials.addImage(m.image, m.mask);
            ids.push_back(data_.materials.add(name + "/" + m.name, out, MaterialFamily::Unspecified));
        }
        for (auto& t : mesh.triangles) t.materialId = ids.at(t.materialId);
        rough_.push_back(&mesh);
    }

    // Calls work(0) to work(count - 1) from several threads.
    template <class Work> static void sideBySide(size_t count, const Work& work) {
        std::atomic<size_t> next = 0;
        std::exception_ptr failure;
        std::mutex lock;
        auto run = [&] {
            for (size_t i; (i = next++) < count;) try {
                work(i);
            } catch (...) {
                std::lock_guard hold(lock);
                failure = std::current_exception();
            }
        };
        std::vector<std::thread> others;
        for (size_t i = 1; i < std::min<size_t>({count, std::thread::hardware_concurrency(), 16}); ++i) others.emplace_back(run);
        run();
        for (auto& t : others) t.join();
        if (failure) std::rethrow_exception(failure);
    }

    // Read the files of a scene with many meshes together, ahead of their forms.
    void readMeshes(const std::vector<SExp>& expressions) {
        std::vector<std::pair<const std::string, Mesh>*> files;
        for (const auto& e : expressions)
            if (e.isList() && e.size() == 3 && e[0].isSymbol() && e[0].asSymbol() == "obj-mesh" && e[2].isSymbol())
                if (const auto [it, fresh] = read_.try_emplace(basePath_ + e[2].asSymbol()); fresh) files.push_back(&*it);
        sideBySide(files.size(), [&](size_t i) { files[i]->second = Mesh::loadOBJ(files[i]->first); });
    }

    // (instance name (at x y z) (scale s) (rotate rx ry rz) material)
    // For an OBJ, the material file-materials keeps the file's own colors.
    // (obj-mesh name "file.obj") - path relative to the scene file.
    // Placed with the same (instance name ...) form as patch groups.
    void processObjMesh(const SExp& expr) {
        if (expr.size() < 3) {
            throw std::runtime_error("obj-mesh requires a name and a file path");
        }
        std::string name = expr[1].asSymbol();
        std::string path = basePath_ + expr[2].asSymbol();

        Mesh mesh;
        if (const auto ready = read_.find(path); ready != read_.end()) {
            mesh = std::move(ready->second);
            read_.erase(ready);
        } else
            mesh = Mesh::loadOBJ(path);
        if (mesh.triangles.empty()) {
            throw std::runtime_error("obj-mesh could not load " + path);
        }
        printf("  OBJ mesh:   %s - %zu verts, %zu tris\n",
               name.c_str(), mesh.vertices.size(), mesh.triangles.size());
        if (!data_.objMeshes.insert_or_assign(name, std::move(mesh)).second) duplicateMeshes_.insert(name);
    }

    void processInstance(const SExp& expr) {
        if (expr.size() < 3) {
            throw std::runtime_error("instance requires name and material");
        }

        PatchInstance inst;
        inst.patchGroupName = expr[1].asSymbol();
        inst.materialName = expr[expr.size() - 1].asSymbol(); // Last element is material

        for (size_t i = 2; i < expr.size() - 1; i++) {
            const auto& prop = expr[i];
            if (!prop.isList() || prop.size() == 0) continue;

            const std::string& key = prop.head();

            if (key == "at" && prop.size() >= 4) {
                inst.x = static_cast<float>(prop[1].asNumber());
                inst.y = static_cast<float>(prop[2].asNumber());
                inst.z = static_cast<float>(prop[3].asNumber());
            } else if (key == "scale" && prop.size() >= 2) {
                inst.scale = float(PhysicsScene::number(prop[1], 1e-6, 1e6, "instance scale"));
            } else if (key == "rotate" && prop.size() >= 4) {
                // Degrees to radians
                const float DEG2RAD = 3.14159265f / 180.0f;
                inst.rotX = static_cast<float>(prop[1].asNumber()) * DEG2RAD;
                inst.rotY = static_cast<float>(prop[2].asNumber()) * DEG2RAD;
                inst.rotZ = static_cast<float>(prop[3].asNumber()) * DEG2RAD;
            } else if (key == "caustics" && prop.size() >= 2) {
                inst.castsCaustics = symbolOn(prop[1]);
            } else if (key == "update-probe") {
                inst.updateProbe = PhysicsScene::choice(prop, {"on", "off"}) == "on";
            }
        }

        data_.patchInstances.push_back(inst);
    }

    // (substance name (scatter r g b) (absorb r g b) (glow r g b) (ahead g) (back g) (share s))
    // What a thing is made of, here as small particles in suspension.
    void processSubstance(const SExp& expr) {
        if (expr.size() < 2) throw std::runtime_error("substance requires a name");
        const auto name = PhysicsScene::symbol(expr[1]);
        if (data_.suspensions.count(name) || std::any_of(waterInAir.begin(), waterInAir.end(), [&](const auto& w) { return w.first == name; })) throw std::runtime_error("Duplicate substance " + name);
        Suspension of;
        std::set<std::string> seen;
        for (size_t i = 2; i < expr.size(); ++i) {
            const auto& p = expr[i];
            const auto& key = p.head();
            if (!seen.insert(key).second) throw std::runtime_error("Duplicate " + key + " in " + name);
            const auto number = [&](size_t j, double lo, double hi) { return float(PhysicsScene::number(p[j], lo, hi, name + " " + key)); };
            if (key == "scatter" || key == "absorb" || key == "glow") {
                PhysicsScene::arity(p, 3);
                for (size_t k = 0; k < 3; ++k) (key == "scatter" ? of.scatter : key == "absorb" ? of.absorb : of.glow)[k] = number(k + 1, 0, 100);
            } else if (key == "ahead" || key == "back" || key == "share") {
                PhysicsScene::arity(p, 1);
                (key == "ahead" ? of.ahead : key == "back" ? of.back : of.share) = key == "share" ? number(1, 0, 1) : number(1, -.95, .95);
            } else throw std::runtime_error("Unknown property " + key + " of substance " + name);
        }
        data_.suspensions[name] = of;
    }

    // (material name (type ...) (albedo r g b) ...)
    void processMaterial(const SExp& expr) {
        if (expr.size() < 2) {
            throw std::runtime_error("material requires a name");
        }

        const auto name = PhysicsScene::symbol(expr[1]);
        if (data_.materials.contains(name))
            throw std::runtime_error("Duplicate material " + name);
        Material mat = {0.8f, 0.8f, 0.8f, 0, 0.5f, 0.0f, 1.0f, 0.0f};
        mat.seed = math_.seed();
        auto family = MaterialFamily::Unspecified;
        std::set<std::string> seen;
        std::optional<Liquid> liquid;
        MaterialLibrary::Image maps;
        bool dielectric = false;
        for (size_t i = 2; i < expr.size(); ++i) {
            const auto& p = expr[i];
            const auto& key = p.head();
            if (!seen.insert(key).second)
                throw std::runtime_error("Duplicate " + key + " in " + name);
            bool triple =
                key == "rgb" || key == "albedo" || key == "rgb2" || key == "color2" || key == "offset" || key == "absorb" || key == "scatter" || key == "deep";
            PhysicsScene::arity(p, triple ? 3 : 1);
            auto scalar = [&](size_t j = 1, double lo = 0, double hi = 1) {
                return float(PhysicsScene::number(p[j], lo, hi, name + " " + key));
            };
            if (key == "base") {
                if (i != 2)
                    throw std::runtime_error("base must be the first property of " + name);
                const auto base = requireMaterial(PhysicsScene::symbol(p[1]));
                mat = data_.materials.materials().at(base);
                if (mat.baseMap) {
                    maps = data_.materials.images().at(mat.baseMap - 1);
                    dielectric = maps.relief >= 0;
                }
                family = data_.materials.family(base);
                if (auto it = data_.liquids.find(PhysicsScene::symbol(p[1])); it != data_.liquids.end()) liquid = it->second;
            } else if (key == "finish") {
                if (p[1].asSymbol() != "dielectric") throw std::runtime_error("Unknown finish in " + name);
                dielectric = true;
                maps.relief = std::max(maps.relief, 0.f);
            } else if (key == "albedo-map" || key == "normal-map" || key == "roughness-map" ||
                       key == "height-map" || key == "occlusion-map") {
                const auto& path = p[1].asSymbol();
                if (path.empty()) throw std::runtime_error("Empty " + key + " in " + name);
                auto& file = key == "albedo-map" ? maps.color : key == "normal-map" ? maps.normal :
                             key == "roughness-map" ? maps.roughness : key == "height-map" ? maps.height : maps.occlusion;
                file = basePath_ + path;
            } else if (key == "tile-blend") {
                const double seed = PhysicsScene::number(p[1], 0, UINT32_MAX, key);
                if (seed != std::floor(seed)) throw std::runtime_error("tile-blend requires an integer seed");
                mat.seed = uint32_t(seed);
                mat.tileBlend = 1;
            } else if (key == "relief") {
                maps.relief = scalar(1, 0, .1);
            } else if (key == "family") {
                family = parseMaterialFamily(PhysicsScene::symbol(p[1]));
            } else if (key == "type") {
                auto type = PhysicsScene::symbol(p[1]);
                liquid.reset();
                if (type == "liquid") liquid.emplace(), type = "glass", mat.ior = 1.333f;
                auto it = std::find(materialTypeNames.begin(), materialTypeNames.end(), type);
                if (it == materialTypeNames.end())
                    throw std::runtime_error("Unknown material type " + type);
                mat.type = uint32_t(it - materialTypeNames.begin());
                if (mat.type != uint32_t(MaterialType::Glass))
                    mat.ior = 1;
            } else if (key == "rgb" || key == "albedo") {
                mat.r = scalar();
                mat.g = scalar(2);
                mat.b = scalar(3);
            } else if (key == "rgb2" || key == "color2") {
                mat.r2 = scalar();
                mat.g2 = scalar(2);
                mat.b2 = scalar(3);
            } else if (key == "offset") {
                mat.offsetX = scalar(1, -1e6, 1e6);
                mat.offsetY = scalar(2, -1e6, 1e6);
                mat.offsetZ = scalar(3, -1e6, 1e6);
            } else if (key == "scale")
                mat.frequency = scalar(1, 1e-6, 1e6);
            else if (key == "roughness")
                mat.roughness = scalar();
            else if (key == "metallic")
                mat.metallic = scalar();
            else if (key == "ior")
                mat.ior = scalar(1, 1, 100);
            else if (key == "dispersion")
                mat.dispersion = scalar(1, 0, .1);
            else if (liquid && (key == "absorb" || key == "scatter" || key == "deep")) {
                std::array<float, 3> of;
                for (size_t k = 0; k < 3; ++k) of[k] = scalar(k + 1, 0, key == "deep" ? 1 : 1000);
                if (key == "deep") liquid->deep = of;
                else (key == "absorb" ? liquid->absorb : liquid->scatter) = of;
            } else if (liquid && key == "ahead")
                liquid->ahead = scalar(1, -.95, .99);
            else if (liquid && key == "density")
                liquid->density = scalar(1, 10, 30000); // of a lighter one even long waves would be ripples, see waves.h
            else if (liquid && key == "tension")
                liquid->tension = scalar(1, 1e-4, 1);
            else if (key == "emissive")
                mat.emissive = scalar(1, 0, 1e9);
            else
                throw std::runtime_error("Unknown material property " + key);
        }

        if (dielectric || mat.tileBlend || seen.count("relief") || seen.count("normal-map") || seen.count("albedo-map") ||
            seen.count("roughness-map") || seen.count("occlusion-map") || seen.count("height-map")) {
            if (!dielectric || mat.type != uint32_t(MaterialType::Diffuse))
                throw std::runtime_error("Surface maps require diffuse with (finish dielectric) in " + name);
            if ((maps.relief > 0) != !maps.height.empty())
                throw std::runtime_error("height-map and positive relief must be given together in " + name);
            mat.baseMap = data_.materials.addImage(maps);
        }
        if (liquid) {
            // In a shape it is a glass that takes as much light per meter.
            mat.r = std::exp(-liquid->absorb[0]), mat.g = std::exp(-liquid->absorb[1]), mat.b = std::exp(-liquid->absorb[2]);
            data_.liquids[name] = *liquid;
        }
        data_.materials.add(name, mat, family);
    }

    // (shape geometry material-name)
    void processShape(const SExp& expr) {
        if (expr.size() < 3) {
            throw std::runtime_error("shape requires geometry and material");
        }

        const SExp& geom = expr[1];
        const bool probe = expr.size() == 4 && expr[2].head() == "update-probe";
        if (expr.size() != 3 && !probe)
            throw std::runtime_error("Expected (shape geometry [(update-probe on|off)] material)");
        std::string matName = expr[expr.size()-1].asSymbol();
        uint32_t matId = requireMaterial(matName);
        const auto map = data_.materials.materials().at(matId).baseMap;
        if (map && data_.materials.images().at(map-1).relief >= 0)
            throw std::runtime_error("A dielectric finish requires a floor or a UV mesh");

        uint32_t nodeIdx = processGeometry(geom, matId);
        if (probe && PhysicsScene::choice(expr[2], {"on", "off"}) == "on")
            data_.probeRoots.push_back(data_.csg.rootCount());
        data_.csg.addRoot(nodeIdx);
    }

    // Process geometry expression, returns node index
    uint32_t processGeometry(const SExp& expr, uint32_t matId) {
        if (!expr.isList() || expr.size() == 0) {
            throw std::runtime_error("Invalid geometry expression");
        }

        const std::string& type = expr.head();

        // Primitives
        if (type == "sphere") {
            auto [x, y, z] = getCenter(expr);
            float r = getFloat(expr, "r", "radius");
            uint32_t prim = data_.csg.addSphere(x, y, z, r);
            applyTransform(expr, prim);
            return data_.csg.addPrimitiveNode(prim, matId);
        }
        if (type == "box") {
            auto [x, y, z] = getCenter(expr);
            auto [hx, hy, hz] = getVec3(expr, "half", "size");
            uint32_t prim = data_.csg.addBox(x, y, z, hx, hy, hz);
            applyTransform(expr, prim);
            return data_.csg.addPrimitiveNode(prim, matId);
        }
        if (type == "cylinder") {
            auto [x, y, z] = getCenter(expr);
            float r = getFloat(expr, "r", "radius");
            float h = getFloat(expr, "h", "height");
            uint32_t prim = data_.csg.addCylinder(x, y, z, r, h);
            applyTransform(expr, prim);
            return data_.csg.addPrimitiveNode(prim, matId);
        }
        if (type == "cone") {
            auto [x, y, z] = getCenter(expr);
            float r = getFloat(expr, "r", "radius");
            float h = getFloat(expr, "h", "height");
            uint32_t prim = data_.csg.addCone(x, y, z, r, h);
            applyTransform(expr, prim);
            return data_.csg.addPrimitiveNode(prim, matId);
        }
        if (type == "torus") {
            auto [x, y, z] = getCenter(expr);
            float major = getFloat(expr, "major", "R");
            float minor = getFloat(expr, "minor", "r");
            uint32_t prim = data_.csg.addTorus(x, y, z, major, minor);
            applyTransform(expr, prim);
            return data_.csg.addPrimitiveNode(prim, matId);
        }

        // CSG operations
        if (type == "union") {
            return processCSGOp(expr, matId, [this](uint32_t l, uint32_t r, uint32_t m) {
                return data_.csg.addUnion(l, r, m);
            });
        }
        if (type == "subtract" || type == "difference") {
            return processCSGOp(expr, matId, [this](uint32_t l, uint32_t r, uint32_t m) {
                return data_.csg.addSubtract(l, r, m);
            });
        }
        if (type == "intersect" || type == "intersection") {
            return processCSGOp(expr, matId, [this](uint32_t l, uint32_t r, uint32_t m) {
                return data_.csg.addIntersect(l, r, m);
            });
        }

        throw std::runtime_error("Unknown geometry type: " + type);
    }

    template<typename OpFunc>
    uint32_t processCSGOp(const SExp& expr, uint32_t matId, OpFunc opFunc) {
        if (expr.size() < 3) {
            throw std::runtime_error("CSG operation requires at least 2 children");
        }

        uint32_t result = processGeometry(expr[1], matId);
        for (size_t i = 2; i < expr.size(); i++) {
            uint32_t right = processGeometry(expr[i], matId);
            result = opFunc(result, right, matId);
        }
        return result;
    }

    std::tuple<float, float, float> getCenter(const SExp& expr) {
        for (size_t i = 1; i < expr.size(); i++) {
            if (expr[i].isList() && expr[i].size() >= 4) {
                const std::string& key = expr[i].head();
                if (key == "at" || key == "center") {
                    return {
                        static_cast<float>(expr[i][1].asNumber()),
                        static_cast<float>(expr[i][2].asNumber()),
                        static_cast<float>(expr[i][3].asNumber())
                    };
                }
            }
        }
        return {0, 0, 0};
    }

    float getFloat(const SExp& expr, const std::string& key, const std::string& altKey = "") {
        for (size_t i = 1; i < expr.size(); i++) {
            if (expr[i].isList() && expr[i].size() >= 2) {
                const std::string& k = expr[i].head();
                if (k == key || k == altKey) {
                    return static_cast<float>(expr[i][1].asNumber());
                }
            }
        }
        throw std::runtime_error("Missing required property: " + key);
    }

    // Apply optional (rotate X Y Z) and (scale S) to a primitive
    void applyTransform(const SExp& expr, uint32_t primIndex) {
        float rotX = 0, rotY = 0, rotZ = 0;
        float scale = 1.0f;
        const float DEG2RAD = 3.14159265f / 180.0f;

        for (size_t i = 1; i < expr.size(); i++) {
            if (!expr[i].isList() || expr[i].size() == 0) continue;
            const std::string& key = expr[i].head();

            if (key == "rotate" && expr[i].size() >= 4) {
                rotX = static_cast<float>(expr[i][1].asNumber()) * DEG2RAD;
                rotY = static_cast<float>(expr[i][2].asNumber()) * DEG2RAD;
                rotZ = static_cast<float>(expr[i][3].asNumber()) * DEG2RAD;
            } else if (key == "scale" && expr[i].size() >= 2) {
                scale = float(PhysicsScene::number(expr[i][1], 1e-6, 1e6, "shape scale"));
            }
        }

        // Only set if non-identity
        if (rotX != 0 || rotY != 0 || rotZ != 0 || scale != 1.0f) {
            data_.csg.setTransform(primIndex, rotX, rotY, rotZ, scale);
        }
    }

    std::tuple<float, float, float> getVec3(const SExp& expr, const std::string& key, const std::string& altKey = "") {
        for (size_t i = 1; i < expr.size(); i++) {
            if (expr[i].isList() && expr[i].size() >= 4) {
                const std::string& k = expr[i].head();
                if (k == key || k == altKey) {
                    return {
                        static_cast<float>(expr[i][1].asNumber()),
                        static_cast<float>(expr[i][2].asNumber()),
                        static_cast<float>(expr[i][3].asNumber())
                    };
                }
            }
        }
        throw std::runtime_error("Missing required property: " + key);
    }

    SceneData& data_;
    std::string basePath_, file_; // the folder, and the file included right now
    std::unordered_set<std::string> includedFiles_, activeIncludes_;
};

} // namespace parametric
