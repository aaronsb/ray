#pragma once
#include "body_groups.h"
#include "ray_renderer.h"
#include "splat_levels.h"
#include "scatter_shadow.h"
#include <array>
#include <map>
#include <optional>

struct RayRenderer::WorldTree {
    RayRenderer& r;
    AccelerationStructure tree;
    static constexpr VkDeviceSize eyeGainOffset = 32 + 3 * sizeof(float); // standColor[0].w
    VkBuffer input{}, scratch{}, canopy{}, sun{}, shade{}, lamps{};
    VkDeviceMemory inputMemory{}, scratchMemory{}, canopyMemory{}, sunMemory{}, shadeMemory{}, lampMemory{};
    VkAccelerationStructureInstanceKHR* mapped = nullptr;
    VkDeviceAddress inputAddress = 0, scratchAddress = 0;
    std::vector<VkDeviceAddress> levels; // of m_bottomLevels
    // Which places see the sun, as SunSeen in field/levels.glsl. Forgotten
    // when a mesh moves, since its shadow moves along.
    static constexpr uint32_t sunBudget = 1 << 19; // rays at once
    static constexpr VkDeviceSize sunBytes = 16 + (1 << 24) * 4ull + sunBudget * 32ull;
    bool sunStale = true;
    uint32_t shapeRevision = 0; // tracked solids can move without rebuilding the meshes
    std::vector<VkAccelerationStructureInstanceKHR> instances; // as last written
    std::vector<char> asSplats;          // instances that camera rays pass through
    std::vector<char> left;              // instances that no ray needs now, or empty
    std::vector<uint32_t> near;          // in a land of tiles, the plants that rays need
    uint32_t count = 0, traced = 0;      // all, and those in the tree now
    void write(uint32_t instance);       // where it stands, for the tree

    explicit WorldTree(RayRenderer& renderer) : r(renderer) {}
    ~WorldTree();
    // Up for the maps seen from the sun, a little off so that a sun straight
    // above has a side too. As in field/landscape.glsl and field/clouds.glsl.
    static constexpr QVector3D above{1e-4f, 1, 0};
    struct Placed { uint32_t mesh; parametric::Transform at; bool low = false; };
    std::vector<Placed> standing() const;
    struct Crown { double area = 0, x[3]{}, xx[3]{}; uint8_t spectrum = 0; };
    std::vector<Crown> crowns;                       // of each mesh
    std::vector<std::vector<SplatLevels::Splat>> plants;
    std::vector<std::array<std::vector<SplatLevels::Splat>, 2>> sketches; // about 10 Gaussians, and about 4
    void learnPlants();
    static constexpr int canopySide = 512, shadeSide = 4096; // as in field/landscape.glsl
    static constexpr VkDeviceSize bodiesStart = 8 * 4 + 9 * 16 + parametric::suspensionRows * sizeof(parametric::Suspension);
    // Fixed geometry for diagnostics, independent of the current sun.
    struct OpticalSample {
        std::array<double,3> transmission, diffuse;
    };
    std::optional<OpticalSample> zenith;
    // Atmosphere in the Canopy header in field/landscape.glsl. Scene
    // values can change without invalidating a compatible compute pipeline.
    struct Atmosphere {
        float density = 1, skyShare = 1;
        uint32_t groundless = 0;
        float referenceRadius = 0;
        float referenceSun[4] = {1, 1, 1, 0};
        float gasScatter[4]{}, gasAbsorb[4]{}, referenceDay[4]{};
    };
    static_assert(sizeof(Atmosphere) == 80 && offsetof(Atmosphere, referenceRadius) == 12 && offsetof(Atmosphere, referenceSun) == 16 &&
                  offsetof(Atmosphere, gasScatter) == 32 && offsetof(Atmosphere, referenceDay) == 64);
    struct Ground {
        float base = 0, normal = 0; // absorbed flux in W/m²
        // Matches landscape.glsl. Bare ground can have the same albedo as forest soil.
        enum Cover : uint32_t { Legacy, Planted, Bare };
        Cover cover = Legacy;
        uint32_t fineSupport = 0;
        std::array<float, 4> mixEast{}, mixNorth{}, mixFraction{}, mixOrigin{};
        std::array<float, 4> fineEast{}, fineNorth{}, fineFraction{}, fineOrigin{};
    };
    static_assert(sizeof(Ground) == 144 && offsetof(Ground, fineOrigin) == 128);
    std::optional<std::array<double, 3>> fineOrigin, mixOrigin;
    static constexpr VkDeviceSize canopyHead = bodiesStart + sizeof(BodyGroups) + sizeof(Atmosphere) + sizeof(Ground); // what comes before the cells of the canopy
    static constexpr int hillSide = 256, hillGrids = 4; // as in field/air.glsl
    static constexpr VkDeviceSize hillBytes = 16 + hillSide * hillSide * hillGrids * 16;
    static constexpr uint32_t shaftLines = 1024; // as in field/shafts.glsl
    VkDeviceSize hillStart = 0; // in the buffer of the canopy
    // A finer map of clouds around the eye, after the large one: its corner and
    // the size of a cell, then the cells.
    static constexpr int farSide = 512, nearSide = 1024;
    static constexpr VkDeviceSize farBytes = 16 + VkDeviceSize(farSide) * farSide * 16;
    static constexpr VkDeviceSize nearBytes = 16 + VkDeviceSize(nearSide) * nearSide * 16;
    VkDeviceSize nearStart = 0;
    static constexpr VkDeviceSize shadeBytes = 64 + shadeSide * shadeSide * 8ull;
    static constexpr VkDeviceSize wideShadeBytes = scatter_shadow::side * scatter_shadow::side * 8ull;
    bool wideShade = false, reflectedCover = false, canopySurface = false;
    float reflectionReach = 0; // set only after the corresponding map has been copied
    // Besides the plants, Gaussians of trees that are already in their places.
    // valid is how far from its middle the map knows all trees, 0 for all over.
    struct Sketch { const SplatLevels* splats; parametric::Transform at; };
    using Sketched = std::vector<Sketch>;
    std::array<float, 3> fillCanopy(const std::vector<Placed>& standing, const Sketched& sketched, std::vector<std::array<float, 4>>& cells) const;
    void fillSurface(const std::vector<Placed>& standing, const Sketched& pages, QVector3D eye, char* to) const;
    void fillReflection(const std::vector<Placed>& standing, const Sketched& pages, QVector3D eye, char* to) const;
    void fillShade(const std::vector<Placed>& standing, const Sketched& sketched, QVector3D sun, float valid, QVector3D middle, QVector3D cloudSun, void* to, float lowRange = 0, float outer = 0, bool wide = false) const;
    void createCanopy();
    void createShade();
    // see lamps.cpp
    uint32_t lampCount = 0;
    std::vector<char> lampBytes; // the list of the last tree
    bool lampsWritten = false;
    int lampSettling = 0;                // frames that shadows of lamps still need in a still view
    size_t lampsLit = 0, groundLit = 0;  // in that list
    struct Bounces;
    std::shared_ptr<Bounces> bounces;
    struct Known;
    std::shared_ptr<Known> known;
    void createLamps();
    void recordLamps(VkCommandBuffer cmd);
    void clearAsked(VkCommandBuffer cmd); // the queue of rays, see field/levels.glsl
    // Clouds and distant forest, already in place, in groups: place, six
    // numbers of the shape, the area it would hide, and 0 for cloud or 1 up
    // for one of the colors.
    struct Puff { float at[3], cov[6], area, kind; };
    std::vector<std::vector<Puff>> far;
    std::array<std::array<float, 3>, 8> colors{};
    void loadGaussians(const std::string& path);
    static VkAccelerationStructureGeometryKHR geometry(VkDeviceAddress input) {
        VkAccelerationStructureGeometryKHR g{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR};
        g.geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR;
        g.geometry.instances.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR;
        g.geometry.instances.data.deviceAddress = input;
        return g;
    }
    static VkAccelerationStructureBuildGeometryInfoKHR buildInfo(const VkAccelerationStructureGeometryKHR& g) {
        VkAccelerationStructureBuildGeometryInfoKHR b{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR};
        b.type = VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR;
        b.flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR;
        b.geometryCount = 1;
        b.pGeometries = &g;
        return b;
    }
};
