// Vulkan side of the light memory: the pool of states in video memory, the
// rest of them in system memory, and the passes that blend and measure.
#include "light_memory.h"
#include "ray_renderer.h"
#include <QVulkanFunctions>

namespace {
constexpr VkDeviceSize stateBytes = LightMemory::stateBytes;
constexpr uint32_t statesPerBlock = 32; // of system memory, 64 MB
// Layout of LightWork in field/memory.glsl
constexpr VkDeviceSize lampsAt = 32, placesAt = lampsAt + LightMemory::maxLamps * sizeof(LightMemory::Mix);
constexpr VkDeviceSize jobsAt = placesAt + LightMemory::poolSlots * 16, lightAt = jobsAt + 1024 * 32;
constexpr VkDeviceSize workBytes = lightAt + LightField::capacity * 16;
static_assert(lightAt % 16 == 0);
constexpr auto compute = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
constexpr auto transfer = VK_PIPELINE_STAGE_TRANSFER_BIT;
constexpr auto shaderAccess = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
constexpr auto copyAccess = VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
} // namespace

struct RayRenderer::MemoryPass {
    struct Buffer {
        VkBuffer handle{};
        VkDeviceMemory memory{};
    };
    RayRenderer& r;
    LightMemory memory;
    Buffer pool, work;
    std::vector<Buffer> blocks;
    double time = 0;
    bool fresh = true, full = false;
    uint64_t moved = 0; // bytes between system and video memory

    explicit MemoryPass(RayRenderer& renderer)
        : r(renderer), memory(qEnvironmentVariableIsSet("RAY_LIGHT_SPACING")
                                  ? qEnvironmentVariable("RAY_LIGHT_SPACING").toFloat() : .5f, 1024,
                              qEnvironmentVariableIsSet("RAY_LIGHT_POOL")
                                  ? qEnvironmentVariable("RAY_LIGHT_POOL").toUInt() : LightMemory::poolSlots) {
        constexpr auto usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT |
                               VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        r.tryBuffer(LightMemory::poolSlots * stateBytes, usage, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, pool.handle, pool.memory);
        r.tryBuffer(workBytes, usage, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, work.handle, work.memory);
    }
    ~MemoryPass() {
        auto buffers = blocks;
        buffers.insert(buffers.end(), {pool, work});
        for (const auto& b : buffers) {
            r.m_devFuncs->vkDestroyBuffer(r.m_window->device(), b.handle, nullptr);
            r.m_devFuncs->vkFreeMemory(r.m_window->device(), b.memory, nullptr);
        }
    }
    bool usable() const { return pool.handle && work.handle; }
    // Have system memory ready before the pool overflows. One frame adds at
    // most four places per lamp. If memory runs out, old places are reused.
    void reserve(size_t lamps) {
        const size_t soon = memory.places() + 4 * std::min<size_t>(lamps, LightMemory::maxLamps);
        if (full || soon <= memory.poolSize()) return;
        while (blocks.size() * statesPerBlock < std::min(soon, memory.capacity())) {
            Buffer b;
            if (!r.tryBuffer(statesPerBlock * stateBytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                             VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, b.handle, b.memory)) {
                full = true;
                memory.limit(uint32_t(std::max(memory.poolSize(), blocks.size() * statesPerBlock)));
                return;
            }
            blocks.push_back(b);
        }
    }
    // The copy of a state in system memory.
    std::pair<VkBuffer, VkDeviceSize> kept(uint32_t state) const {
        return {blocks[state / statesPerBlock].handle, state % statesPerBlock * stateBytes};
    }
};

bool RayRenderer::canRememberLight() const {
    if (m_field.room || m_physics || m_lights.emissiveLights.empty()) return false;
    if (LightMemory::poolSlots * stateBytes > m_window->physicalDeviceProperties()->limits.maxStorageBufferRange) return false;
    return std::all_of(m_lights.emissiveLights.begin(), m_lights.emissiveLights.end(), [&](const auto& light) {
        return m_csgScene.primitives()[light.primitiveIndex].type == uint32_t(parametric::CSGPrimType::Sphere);
    });
}

bool RayRenderer::rememberLight(bool on) {
    if (on && !canRememberLight()) return false;
    if (on != bool(m_memoryPass)) {
        m_devFuncs->vkDeviceWaitIdle(m_window->device());
        m_memoryPass = on ? std::make_shared<MemoryPass>(*this) : nullptr;
        m_memoryRest = 0;
        if (on && !m_memoryPass->usable()) {
            m_memoryPass.reset();
            return false;
        }
        bindLightMemory();
        m_field.clear = true; // lamps move between the field and the memory
    }
    emit static_cast<RayWindow*>(m_window)->lightMemoryChanged(on);
    markCameraMotion();
    return true;
}

// Bindings 21 and 22 of ray.comp. Without the memory nothing reads them.
void RayRenderer::bindLightMemory() {
    if (m_field.room) return;
    const VkBuffer buffers[] = {m_memoryPass ? m_memoryPass->pool.handle : m_gaussianBuffer,
                                m_memoryPass ? m_memoryPass->work.handle : m_gaussianBuffer};
    for (uint32_t i = 0; i < 2; ++i) {
        const VkDescriptorBufferInfo info{buffers[i], 0, VK_WHOLE_SIZE};
        VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        write.dstSet = m_descriptorSet;
        write.dstBinding = 21 + i;
        write.descriptorCount = 1;
        write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        write.pBufferInfo = &info;
        m_devFuncs->vkUpdateDescriptorSets(m_window->device(), 1, &write, 0, nullptr);
    }
}

QString RayRenderer::lightMemoryStatus() const {
    if (!m_memoryPass) return {};
    const auto& p = *m_memoryPass;
    return QString(" · %1 lamp places, %2 MB in RAM, %3 MB moved").arg(p.memory.places())
        .arg(p.blocks.size() * statesPerBlock * stateBytes >> 20).arg(p.moved >> 20);
}

void RayRenderer::recordLightMemory(VkCommandBuffer cmd, RayPushConstants pc) {
    auto& p = *m_memoryPass;
    auto* vk = m_devFuncs;
    auto sync = [&](VkPipelineStageFlags from, VkAccessFlags src, VkPipelineStageFlags to, VkAccessFlags dst) {
        VkMemoryBarrier b{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        b.srcAccessMask = src;
        b.dstAccessMask = dst;
        vk->vkCmdPipelineBarrier(cmd, from, to, 0, 1, &b, 0, nullptr, 0, nullptr);
    };
    std::vector<LightMemory::Source> lamps;
    for (const auto& light : m_lights.emissiveLights) {
        const auto& sphere = m_csgScene.primitives()[light.primitiveIndex];
        const auto& glow = m_materials.materials()[m_csgScene.nodes()[light.nodeIndex].materialId];
        const float r = sphere.param0 * m_csgScene.transforms()[light.primitiveIndex].scale, s = glow.emissive * r * r;
        lamps.push_back({light.primitiveIndex, {sphere.x, sphere.y, sphere.z}, {glow.r * s, glow.g * s, glow.b * s}});
    }
    p.reserve(lamps.size());
    auto frame = p.memory.advance(lamps, m_trackTime - p.time);
    p.time = m_trackTime;

    p.moved += (frame.stores.size() + frame.loads.size()) * stateBytes;
    sync(compute, shaderAccess, transfer, copyAccess);
    if (p.fresh) {
        vk->vkCmdFillBuffer(cmd, p.work.handle, 0, VK_WHOLE_SIZE, 0);
        sync(transfer, VK_ACCESS_TRANSFER_WRITE_BIT, transfer, copyAccess);
        p.fresh = false;
    }
    for (const auto& move : frame.stores) {
        const auto [buffer, at] = p.kept(move.state);
        const VkBufferCopy region{move.slot * stateBytes, at, stateBytes};
        vk->vkCmdCopyBuffer(cmd, p.pool.handle, buffer, 1, &region);
    }
    sync(transfer, copyAccess, transfer, copyAccess);
    for (const auto& move : frame.loads) {
        const auto [buffer, at] = p.kept(move.state);
        const VkBufferCopy region{at, move.slot * stateBytes, stateBytes};
        vk->vkCmdCopyBuffer(cmd, buffer, p.pool.handle, 1, &region);
    }
    for (uint32_t slot : frame.clears) vk->vkCmdFillBuffer(cmd, p.pool.handle, slot * stateBytes, stateBytes, 0);
    // The demand of the last frame rations this one.
    const VkBufferCopy demand{16, 8, 8};
    vk->vkCmdCopyBuffer(cmd, p.work.handle, p.work.handle, 1, &demand);
    sync(transfer, copyAccess, transfer, copyAccess);
    vk->vkCmdFillBuffer(cmd, p.work.handle, 16, 16, 0);
    const auto count = uint32_t(frame.lamps.size());
    vk->vkCmdUpdateBuffer(cmd, p.work.handle, 0, 4, &count);
    if (count) vk->vkCmdUpdateBuffer(cmd, p.work.handle, lampsAt, count * sizeof(frame.lamps[0]), frame.lamps.data());
    std::array<std::array<float, 4>, LightMemory::poolSlots> places;
    for (uint32_t i = 0; i < places.size(); ++i) places[i] = p.memory.placeOf(i);
    vk->vkCmdUpdateBuffer(cmd, p.work.handle, placesAt, sizeof(places), places.data());
    sync(transfer, VK_ACCESS_TRANSFER_WRITE_BIT, compute, shaderAccess);

    auto dispatch = [&](uint32_t pass, uint32_t groups) {
        pc.updateGI = pass;
        vk->vkCmdPushConstants(cmd, m_pipelineLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pc), &pc);
        vk->vkCmdDispatch(cmd, groups, 1, 1);
        sync(compute, shaderAccess, compute, shaderAccess);
    };
    dispatch(20, LightField::capacity / 256); // blend and queue
    if (!meshBounce()) pc.numMeshes = 0;
    dispatch(21, 1024 / 4); // measure
}

void RayRenderer::forgetLight() {
    if (!m_memoryPass) return;
    m_memoryPass->memory.forget();
    m_memoryPass->fresh = true;
}
