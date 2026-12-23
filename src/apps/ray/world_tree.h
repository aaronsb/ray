#pragma once
#include "ray_renderer.h"

struct RayRenderer::WorldTree {
    RayRenderer& r;
    AccelerationStructure tree;
    VkBuffer input{}, scratch{}, canopy{};
    VkDeviceMemory inputMemory{}, scratchMemory{}, canopyMemory{};
    VkAccelerationStructureInstanceKHR* mapped = nullptr;
    VkDeviceAddress inputAddress = 0, scratchAddress = 0;
    std::vector<VkDeviceAddress> levels; // of m_bottomLevels
    std::vector<char> asSplats;          // instances that camera rays pass through
    uint32_t count = 0;

    explicit WorldTree(RayRenderer& renderer) : r(renderer) {}
    ~WorldTree();
    void createCanopy();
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
