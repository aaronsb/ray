#pragma once
#include "ray_renderer.h"
#include <array>

struct RayRenderer::WorldTree {
    RayRenderer& r;
    AccelerationStructure tree;
    VkBuffer input{}, scratch{}, canopy{}, sun{}, shade{};
    VkDeviceMemory inputMemory{}, scratchMemory{}, canopyMemory{}, sunMemory{}, shadeMemory{};
    VkAccelerationStructureInstanceKHR* mapped = nullptr;
    VkDeviceAddress inputAddress = 0, scratchAddress = 0;
    std::vector<VkDeviceAddress> levels; // of m_bottomLevels
    // Which places see the sun, as SunSeen in field/levels.glsl. Forgotten
    // when a mesh moves, since its shadow moves along.
    static constexpr VkDeviceSize sunBytes = 16 + (1 << 23) * 4ull + (1 << 18) * 20ull;
    bool sunStale = true;
    std::vector<VkAccelerationStructureInstanceKHR> instances; // as last written
    std::vector<char> asSplats;          // instances that camera rays pass through
    std::vector<char> left;              // instances that no ray needs now, or empty
    uint32_t count = 0, traced = 0;      // all, and those in the tree now

    explicit WorldTree(RayRenderer& renderer) : r(renderer) {}
    ~WorldTree();
    void createCanopy();
    static constexpr int shadeSide = 4096; // as in field/landscape.glsl
    void createShade();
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
