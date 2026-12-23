#pragma once
#include "ray_renderer.h"
#include <array>

struct RayRenderer::WorldTree {
    RayRenderer& r;
    AccelerationStructure tree;
    VkBuffer input{}, scratch{}, canopy{};
    VkDeviceMemory inputMemory{}, scratchMemory{}, canopyMemory{};
    VkAccelerationStructureInstanceKHR* mapped = nullptr;
    VkDeviceAddress inputAddress = 0, scratchAddress = 0;
    std::vector<VkDeviceAddress> levels; // of m_bottomLevels
    std::vector<VkAccelerationStructureInstanceKHR> instances; // as last written
    std::vector<char> asSplats;          // instances that camera rays pass through
    uint32_t count = 0;

    explicit WorldTree(RayRenderer& renderer) : r(renderer) {}
    ~WorldTree();
    void createCanopy();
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
