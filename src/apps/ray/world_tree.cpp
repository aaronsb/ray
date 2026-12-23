// One hardware tree over all mesh instances, for scenes with many copies.
// hitWorldTree in shaders/includes/mesh.glsl follows it.
#include "world_tree.h"
#include <QVulkanFunctions>
#include <cstring>

RayRenderer::WorldTree::~WorldTree() {
    auto* vk = r.m_devFuncs;
    const VkDevice dev = r.m_window->device();
    if (tree.handle) r.m_vkDestroyAccelerationStructureKHR(dev, tree.handle, nullptr);
    vk->vkDestroyBuffer(dev, tree.buffer, nullptr);
    vk->vkFreeMemory(dev, tree.memory, nullptr);
    vk->vkDestroyBuffer(dev, scratch, nullptr);
    vk->vkFreeMemory(dev, scratchMemory, nullptr);
    vk->vkDestroyBuffer(dev, input, nullptr);
    vk->vkFreeMemory(dev, inputMemory, nullptr);
}

void RayRenderer::createWorldTree() {
    if (!manyInstances()) return;
    m_worldTree = std::make_shared<WorldTree>(*this);
    auto& t = *m_worldTree;
    const VkDevice dev = m_window->device();
    t.count = uint32_t(m_meshInstances.size());
    t.asSplats.assign(t.count, 0);
    auto address = [&](VkBuffer buffer) {
        VkBufferDeviceAddressInfo info{VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO};
        info.buffer = buffer;
        return m_vkGetBufferDeviceAddressKHR(dev, &info);
    };
    for (const auto& level : m_bottomLevels) {
        VkAccelerationStructureDeviceAddressInfoKHR info{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR};
        info.accelerationStructure = level.handle;
        t.levels.push_back(m_vkGetAccelerationStructureDeviceAddressKHR(dev, &info));
    }
    // One copy of the input per frame in flight, written by the CPU.
    const int frames = m_window->concurrentFrameCount();
    const VkDeviceSize bytes = t.count * sizeof(VkAccelerationStructureInstanceKHR);
    createBuffer(bytes * frames, VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, t.input, t.inputMemory);
    void* mapped = nullptr;
    if (m_devFuncs->vkMapMemory(dev, t.inputMemory, 0, VK_WHOLE_SIZE, 0, &mapped) != VK_SUCCESS) qFatal("Cannot map mesh instances");
    t.mapped = static_cast<VkAccelerationStructureInstanceKHR*>(mapped);
    t.inputAddress = address(t.input);

    VkAccelerationStructureGeometryKHR geometry = t.geometry(t.inputAddress);
    VkAccelerationStructureBuildGeometryInfoKHR build = t.buildInfo(geometry);
    VkAccelerationStructureBuildSizesInfoKHR sizes{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR};
    m_vkGetAccelerationStructureBuildSizesKHR(dev, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &build, &t.count, &sizes);
    createBuffer(sizes.accelerationStructureSize, VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
                 VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, t.tree.buffer, t.tree.memory);
    VkAccelerationStructureCreateInfoKHR create{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR};
    create.buffer = t.tree.buffer;
    create.size = sizes.accelerationStructureSize;
    create.type = VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR;
    if (m_vkCreateAccelerationStructureKHR(dev, &create, nullptr, &t.tree.handle) != VK_SUCCESS) qFatal("Failed to create the instance tree");
    constexpr VkDeviceSize alignment = 256; // no device asks for more
    createBuffer(sizes.buildScratchSize + alignment, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
                 VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, t.scratch, t.scratchMemory);
    t.scratchAddress = (address(t.scratch) + alignment - 1) & ~(alignment - 1);
    printf("  Instance tree over %u meshes\n", t.count);
}

void RayRenderer::recordWorldTree(VkCommandBuffer cmd) {
    auto& t = *m_worldTree;
    const int frame = m_window->currentFrame();
    auto* out = t.mapped + size_t(frame) * t.count;
    for (uint32_t i = 0; i < t.count; ++i) {
        const auto& rec = m_meshInstances[i];
        VkAccelerationStructureInstanceKHR inst{};
        rec.xform.worldFromLocal(&inst.transform.matrix[0][0]);
        inst.instanceCustomIndex = i;
        inst.mask = (rec.moves ? 2u : 1u) | (t.asSplats[i] ? 0u : 4u);
        inst.accelerationStructureReference = t.levels[m_meshLevels[rec.meshId]];
        out[i] = inst;
    }
    auto geometry = t.geometry(t.inputAddress + frame * VkDeviceSize(t.count) * sizeof(*out));
    auto build = t.buildInfo(geometry);
    build.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
    build.dstAccelerationStructure = t.tree.handle;
    build.scratchData.deviceAddress = t.scratchAddress;
    VkAccelerationStructureBuildRangeInfoKHR range{t.count, 0, 0, 0};
    const auto* ranges = &range;
    VkMemoryBarrier b{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    b.srcAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR | VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
    b.dstAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR | VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
    constexpr auto compute = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
    constexpr auto building = VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR;
    m_devFuncs->vkCmdPipelineBarrier(cmd, compute | building, building, 0, 1, &b, 0, nullptr, 0, nullptr);
    m_vkCmdBuildAccelerationStructuresKHR(cmd, 1, &build, &ranges);
    b.srcAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
    b.dstAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR;
    m_devFuncs->vkCmdPipelineBarrier(cmd, building, compute, 0, 1, &b, 0, nullptr, 0, nullptr);
}
