#pragma once

// Scene loader: S-expression -> CSGScene + MaterialLibrary + Patches
// Uses the same public API you'd use programmatically

#include "sexp.h"
#include "physics_scene.h"
#include "../csg/csg.h"
#include "../materials/material.h"
#include "../bezier/patch_group.h"
#include "../lights/lights.h"
#include "../mesh/mesh.h"
#include <fstream>
#include <sstream>
#include <unordered_map>
#include <unordered_set>
#include <map>

namespace parametric {

// Instance of a patch group with transform
struct PatchInstance {
    std::string patchGroupName;
    float x = 0, y = 0, z = 0;
    float scale = 1.0f;
    float rotX = 0, rotY = 0, rotZ = 0;
    std::string materialName;
    bool castsCaustics = true;  // (caustics off) keeps the object out of the caustic passes
};

// Rendering directives: how the renderer trades accuracy for stability.
// (render (temporal on) (history-cap 8) (caustics on) (caustic-grid adaptive)
//         (caustic-decay 0.7) (mesh-caustics on))
struct RenderSettings {
    bool temporal = true;          // Reproject last frame's image while things move
    uint32_t historyCap = 8;       // Frames of history kept per pixel during motion
    bool caustics = true;          // Caustic passes at all
    uint32_t causticGrid = 0;      // Light grid per pass; 0 = adapt to frame time
    float causticDecay = 0.7f;     // Caustic history kept per moving frame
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
struct SceneVariable {
    double value, minimum, maximum;
};
struct SceneData {
    std::map<std::string, SceneVariable> variables;
    std::map<std::string, double> overrides;
    std::vector<SExp> definitions;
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

    BezierInstance toGPUInstance(const PatchInstance& inst) const {
        BezierInstance bi;
        bi.posX = inst.x;
        bi.posY = inst.y;
        bi.posZ = inst.z;
        bi.scale = inst.scale;
        bi.rotX = inst.rotX;
        bi.rotY = inst.rotY;
        bi.rotZ = inst.rotZ;
        bi.materialId = materials.find(inst.materialName);
        return bi;
    }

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
    // Load scene from file
    static bool loadFile(const std::string& path, SceneData& data) {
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
    static bool loadString(const std::string& source, SceneData& data, const std::string& basePath = "", std::string* diagnostic = nullptr) {
        try {
            SceneLoader loader(data, basePath);
            auto expressions = parseSExp(source);
            for (const auto& expr : expressions) {
                loader.processTopLevel(expr);
            }
            data.physics.validate();
            for (const auto& [name,value]:data.overrides)
                if (!data.variables.count(name)) throw std::runtime_error("Unknown variable "+name);
            return true;
        } catch (const std::exception& e) {
            if (diagnostic) *diagnostic = e.what();
            fprintf(stderr, "Scene load error: %s\n", e.what());
            return false;
        }
    }

private:
    SceneLoader(SceneData& data, const std::string& basePath)
        : data_(data), basePath_(basePath) {}

    bool hasNativeForms_ = false;

    void substitute(SExp& value) {
        if (value.isList()) {
            for (auto& child:value.asList()) substitute(child);
        } else if (value.isSymbol() && value.asSymbol().rfind("$",0)==0) {
            const auto name=value.asSymbol().substr(1);
            auto it=data_.variables.find(name);
            if (it==data_.variables.end()) throw std::runtime_error("Undefined variable $"+name);
            value=SExp(it->second.value);
        }
    }

    void processTopLevel(const SExp& source) {
        if (!source.isList() || source.size()==0) return;
        const auto& cmd=source.head();
        if (cmd=="include") {
            processInclude(source);
            return;
        }
        data_.definitions.push_back(source);
        if (cmd=="var") {
            if (source.size()!=5 || !source[1].isSymbol() || !source[2].isNumber() ||
                !source[3].isNumber() || !source[4].isNumber())
                throw std::runtime_error("Expected (var name default min max)");
            auto name=source[1].asSymbol();
            const double lo=source[3].asNumber(), hi=source[4].asNumber();
            const double initial=source[2].asNumber();
            const double value=data_.overrides.count(name)?data_.overrides.at(name):initial;
            if (name.empty() || name[0]=='$' || !std::isfinite(lo) || !std::isfinite(hi) ||
                !(lo<=initial && initial<=hi && lo<=value && value<=hi))
                throw std::runtime_error("Invalid range or value for "+name);
            if (!data_.variables.emplace(name,SceneVariable{value,lo,hi}).second)
                throw std::runtime_error("Duplicate variable "+name);
            return;
        }
        SExp expr=source;
        substitute(expr);
        if (PhysicsScene::handles(cmd)) {
            if (hasNativeForms_) throw std::runtime_error("Cannot mix physics and Vulkan scene forms");
            data_.physics.parse(expr);
            return;
        }
        if (data_.physics.active()) throw std::runtime_error("Unsupported physics scene form "+cmd);
        hasNativeForms_ = true;
        if (cmd == "material") {
            processMaterial(expr);
        } else if (cmd == "shape") {
            processShape(expr);
        } else if (cmd == "newell-patch" || cmd == "patches") {
            processPatches(expr);
        } else if (cmd == "obj-mesh") {
            processObjMesh(expr);
        } else if (cmd == "instance") {
            processInstance(expr);
        } else if (cmd == "sun") {
            processSun(expr);
        } else if (cmd == "light") {
            processPointLight(expr);
        } else if (cmd == "spot") {
            processSpotLight(expr);
        } else if (cmd == "floor") {
            processFloor(expr);
        } else if (cmd == "background") {
            processBackground(expr);
        } else if (cmd == "render") {
            processRender(expr);
        }
    }

    static bool symbolOn(const SExp& v) {
        return v.isSymbol() && (v.asSymbol() == "on" || v.asSymbol() == "true" || v.asSymbol() == "yes");
    }

    // (render (temporal on) (history-cap 8) (caustics on) (caustic-grid adaptive|512)
    //         (caustic-decay 0.7) (mesh-caustics on))
    void processRender(const SExp& expr) {
        RenderSettings& r = data_.render;
        for (size_t i = 1; i < expr.size(); i++) {
            const auto& prop = expr[i];
            if (!prop.isList() || prop.size() < 2) continue;
            const std::string& key = prop.head();
            const SExp& v = prop[1];
            if (key == "temporal") {
                r.temporal = symbolOn(v);
            } else if (key == "history-cap") {
                r.historyCap = static_cast<uint32_t>(v.asNumber());
            } else if (key == "caustics") {
                r.caustics = symbolOn(v);
            } else if (key == "caustic-grid") {
                r.causticGrid = v.isSymbol() ? 0 : static_cast<uint32_t>(v.asNumber());
            } else if (key == "caustic-decay") {
                r.causticDecay = static_cast<float>(v.asNumber());
            } else if (key == "mesh-caustics") {
                r.meshCaustics = symbolOn(v);
            }
        }
    }

    // (sun (azimuth 45) (elevation 30) (color 1 0.98 0.9) (intensity 1.2))
    // or (sun (direction x y z) (color r g b) (intensity i))
    void processSun(const SExp& expr) {
        SunLight& sun = data_.lights.sun;

        for (size_t i = 1; i < expr.size(); i++) {
            const auto& prop = expr[i];
            if (!prop.isList() || prop.size() == 0) continue;

            const std::string& key = prop.head();

            if (key == "azimuth" && prop.size() >= 2) {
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

    // (floor material-name) or (floor (y -1) material-name)
    void processFloor(const SExp& expr) {
        FloorSettings& floor = data_.floor;
        floor.enabled = true;  // Presence of floor element enables it

        // Last element is material name
        if (expr.size() >= 2) {
            floor.materialName = expr[expr.size() - 1].asSymbol();
        }

        for (size_t i = 1; i < expr.size() - 1; i++) {
            const auto& prop = expr[i];
            if (!prop.isList() || prop.size() == 0) continue;

            const std::string& key = prop.head();

            if (key == "y" && prop.size() >= 2) {
                floor.y = static_cast<float>(prop[1].asNumber());
            }
        }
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
        if (expr.size() < 2) {
            throw std::runtime_error("include requires a filename");
        }

        std::string filename = expr[1].asSymbol();
        std::string fullPath = basePath_ + filename;

        // Prevent infinite loops
        if (includedFiles_.count(fullPath)) {
            return; // Already included
        }
        includedFiles_.insert(fullPath);

        std::ifstream file(fullPath);
        if (!file) {
            throw std::runtime_error("Cannot open include file: " + fullPath);
        }

        std::stringstream buffer;
        buffer << file.rdbuf();

        // Get directory for nested includes
        std::string nestedBase = fullPath;
        size_t lastSlash = nestedBase.find_last_of("/\\");
        if (lastSlash != std::string::npos) {
            nestedBase = nestedBase.substr(0, lastSlash + 1);
        } else {
            nestedBase = basePath_;
        }

        // Parse and process included file
        auto expressions = parseSExp(buffer.str());
        std::string savedBase = basePath_;
        basePath_ = nestedBase;
        for (const auto& e : expressions) {
            processTopLevel(e);
        }
        basePath_ = savedBase;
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

    // (instance name (at x y z) (scale s) (rotate rx ry rz) material)
    // (obj-mesh name "file.obj") - path relative to the scene file.
    // Placed with the same (instance name ...) form as patch groups.
    void processObjMesh(const SExp& expr) {
        if (expr.size() < 3) {
            throw std::runtime_error("obj-mesh requires a name and a file path");
        }
        std::string name = expr[1].asSymbol();
        std::string path = basePath_ + expr[2].asSymbol();

        Mesh mesh = Mesh::loadOBJ(path);
        if (mesh.triangles.empty()) {
            throw std::runtime_error("obj-mesh could not load " + path);
        }
        printf("  OBJ mesh:   %s - %zu verts, %zu tris\n",
               name.c_str(), mesh.vertices.size(), mesh.triangles.size());
        data_.objMeshes[name] = std::move(mesh);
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
                inst.scale = static_cast<float>(prop[1].asNumber());
            } else if (key == "rotate" && prop.size() >= 4) {
                // Degrees to radians
                const float DEG2RAD = 3.14159265f / 180.0f;
                inst.rotX = static_cast<float>(prop[1].asNumber()) * DEG2RAD;
                inst.rotY = static_cast<float>(prop[2].asNumber()) * DEG2RAD;
                inst.rotZ = static_cast<float>(prop[3].asNumber()) * DEG2RAD;
            } else if (key == "caustics" && prop.size() >= 2) {
                inst.castsCaustics = symbolOn(prop[1]);
            }
        }

        data_.patchInstances.push_back(inst);
    }

    // (material name (type ...) (albedo r g b) ...)
    void processMaterial(const SExp& expr) {
        if (expr.size() < 2) {
            throw std::runtime_error("material requires a name");
        }

        std::string name = expr[1].asSymbol();
        // Default IOR=1.0 means no refraction; only glass/dielectric sets real IOR
        Material mat = {0.8f, 0.8f, 0.8f, 0, 0.5f, 0.0f, 1.0f, 0.0f};

        for (size_t i = 2; i < expr.size(); i++) {
            const auto& prop = expr[i];
            if (!prop.isList() || prop.size() == 0) continue;

            const std::string& key = prop.head();

            if (key == "type") {
                std::string typeName = prop[1].asSymbol();
                if (typeName == "diffuse") mat.type = static_cast<uint32_t>(MaterialType::Diffuse);
                else if (typeName == "metal") mat.type = static_cast<uint32_t>(MaterialType::Metal);
                else if (typeName == "glass") mat.type = static_cast<uint32_t>(MaterialType::Glass);
                else if (typeName == "emissive") mat.type = static_cast<uint32_t>(MaterialType::Emissive);
                else if (typeName == "checker") mat.type = static_cast<uint32_t>(MaterialType::Checker);
            } else if (key == "color2" || key == "rgb2") {
                // For checker: second color stored in roughness/metallic/ior
                mat.roughness = static_cast<float>(prop[1].asNumber());
                mat.metallic = static_cast<float>(prop[2].asNumber());
                mat.ior = static_cast<float>(prop[3].asNumber());
            } else if (key == "scale") {
                // For checker: pattern scale stored in emissive
                mat.emissive = static_cast<float>(prop[1].asNumber());
            } else if (key == "albedo" || key == "rgb") {
                mat.r = static_cast<float>(prop[1].asNumber());
                mat.g = static_cast<float>(prop[2].asNumber());
                mat.b = static_cast<float>(prop[3].asNumber());
            } else if (key == "roughness") {
                mat.roughness = static_cast<float>(prop[1].asNumber());
            } else if (key == "metallic") {
                mat.metallic = static_cast<float>(prop[1].asNumber());
            } else if (key == "ior") {
                mat.ior = static_cast<float>(prop[1].asNumber());
            } else if (key == "emissive") {
                mat.emissive = static_cast<float>(prop[1].asNumber());
            }
        }

        data_.materials.add(name, mat);
    }

    // (shape geometry material-name)
    void processShape(const SExp& expr) {
        if (expr.size() < 3) {
            throw std::runtime_error("shape requires geometry and material");
        }

        const SExp& geom = expr[1];
        std::string matName = expr[2].asSymbol();
        uint32_t matId = data_.materials.find(matName);

        uint32_t nodeIdx = processGeometry(geom, matId);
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
                scale = static_cast<float>(expr[i][1].asNumber());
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
    std::string basePath_;
    std::unordered_set<std::string> includedFiles_;
};

} // namespace parametric
