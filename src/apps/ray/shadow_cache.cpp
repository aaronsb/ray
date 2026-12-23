// Vulkan side of the shadow cache: which lamps small pieces of surface see.
// See shaders/includes/field/shadows.glsl.
#include "ray_renderer.h"
#include <QVulkanFunctions>

namespace {
constexpr uint32_t cells = 262144, lampCount = 32;
struct Header {
    uint32_t groups = 0, y = 1, z = 1, count = 0;
    uint32_t frame = 0;
    float pixels = 8;
    uint32_t rays = 1, near = 0;
    uint32_t moved[lampCount]{};
};
static_assert(sizeof(Header) == 160);
constexpr VkDeviceSize bytes = sizeof(Header) + cells * (4 + 64);
} // namespace

struct RayRenderer::ShadowPass {
    struct Lamp {
        uint32_t id = UINT32_MAX;
        parametric::Vec3 at;
        float radius = 0;
        bool operator==(const Lamp& o) const {
            return id == o.id && at.x == o.at.x && at.y == o.at.y && at.z == o.at.z && radius == o.radius;
        }
    };
    RayRenderer& r;
    VkBuffer buffer{};
    VkDeviceMemory memory{};
    Header head;
    std::array<Lamp, lampCount> lamps;
    bool fresh = true;

    explicit ShadowPass(RayRenderer& renderer) : r(renderer) {
        r.createBuffer(bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT |
                                  VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT,
                       VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, buffer, memory);
        if (qEnvironmentVariableIsSet("RAY_SHADOW_PIXELS")) head.pixels = qEnvironmentVariable("RAY_SHADOW_PIXELS").toFloat();
        if (qEnvironmentVariableIsSet("RAY_SHADOW_RAYS")) head.rays = std::clamp(qEnvironmentVariable("RAY_SHADOW_RAYS").toUInt(), 1u, 4u);
    }
    ~ShadowPass() {
        r.m_devFuncs->vkDestroyBuffer(r.m_window->device(), buffer, nullptr);
        r.m_devFuncs->vkFreeMemory(r.m_window->device(), memory, nullptr);
    }
};

bool RayRenderer::cacheShadows(bool on) {
    if (m_field.room) return !on;
    m_cacheShadows = on;
    m_devFuncs->vkDeviceWaitIdle(m_window->device());
    bindShadowCache();
    emit static_cast<RayWindow*>(m_window)->shadowCacheChanged(on);
    markCameraMotion();
    return true;
}

// Create or drop the cache as asked, and bind it as number 23 of ray.comp.
// Nothing reads that binding without the cache.
void RayRenderer::bindShadowCache() {
    if (m_field.room) return;
    if (m_cacheShadows != bool(m_shadowPass)) m_shadowPass = m_cacheShadows ? std::make_shared<ShadowPass>(*this) : nullptr;
    const VkDescriptorBufferInfo info{m_shadowPass ? m_shadowPass->buffer : m_gaussianBuffer, 0, VK_WHOLE_SIZE};
    VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    write.dstSet = m_descriptorSet;
    write.dstBinding = 23;
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    write.pBufferInfo = &info;
    m_devFuncs->vkUpdateDescriptorSets(m_window->device(), 1, &write, 0, nullptr);
}

// The cells in use, for the window title and the tests.
void RayRenderer::copyShadowCount(VkCommandBuffer cmd, VkDeviceSize at) {
    const VkBufferCopy count{offsetof(Header, count), at, 4};
    m_devFuncs->vkCmdCopyBuffer(cmd, m_shadowPass->buffer, m_feedbackBuffer, 1, &count);
}

// Look again at the cells the last frame used, before this frame shades.
void RayRenderer::recordShadowCache(VkCommandBuffer cmd, RayPushConstants pc, bool shapesMoved) {
    auto& p = *m_shadowPass;
    auto* vk = m_devFuncs;
    constexpr auto compute = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
    constexpr auto transfer = VK_PIPELINE_STAGE_TRANSFER_BIT;
    constexpr auto access = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
    auto sync = [&](VkPipelineStageFlags from, VkAccessFlags src, VkPipelineStageFlags to, VkAccessFlags dst) {
        VkMemoryBarrier b{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        b.srcAccessMask = src;
        b.dstAccessMask = dst;
        vk->vkCmdPipelineBarrier(cmd, from, to, 0, 1, &b, 0, nullptr, 0, nullptr);
    };
    ++p.head.frame;
    p.head.near = 0;
    for (uint32_t i = 0; i < lampCount; ++i) {
        ShadowPass::Lamp now;
        if (i < m_lights.emissiveLights.size()) {
            const uint32_t id = m_lights.emissiveLights[i].primitiveIndex;
            const auto& sphere = m_csgScene.primitives()[id];
            now = {id, {sphere.x, sphere.y, sphere.z}, sphere.param0 * m_csgScene.transforms()[id].scale};
        } else if (const size_t k = i - m_lights.emissiveLights.size(); k < m_lights.pointLights.size()) {
            const auto& light = m_lights.pointLights[k]; // direction holds the position
            now = {0x80000000u | uint32_t(k), {light.dirX, light.dirY, light.dirZ}, 0};
        }
        if (shapesMoved || !(now == p.lamps[i])) p.head.moved[i] = p.head.frame;
        if (!shapesMoved && now.id == p.lamps[i].id && (now.at - p.lamps[i].at).length() < .5f) p.head.near |= 1u << i;
        p.lamps[i] = now;
    }
    sync(compute, access, transfer, VK_ACCESS_TRANSFER_WRITE_BIT);
    if (p.fresh) {
        vk->vkCmdFillBuffer(cmd, p.buffer, 0, VK_WHOLE_SIZE, 0);
        sync(transfer, VK_ACCESS_TRANSFER_WRITE_BIT, transfer, VK_ACCESS_TRANSFER_WRITE_BIT);
        p.fresh = false;
    }
    vk->vkCmdUpdateBuffer(cmd, p.buffer, 0, sizeof(p.head), &p.head);
    sync(transfer, VK_ACCESS_TRANSFER_WRITE_BIT, compute, access);
    for (uint32_t pass : {22u, 23u, 24u}) {
        pc.updateGI = pass;
        vk->vkCmdPushConstants(cmd, m_pipelineLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pc), &pc);
        if (pass == 22) vk->vkCmdDispatch(cmd, cells / 256, 1, 1);
        else vk->vkCmdDispatchIndirect(cmd, p.buffer, 0);
        sync(compute, access, compute | VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT, access | VK_ACCESS_INDIRECT_COMMAND_READ_BIT);
    }
}
