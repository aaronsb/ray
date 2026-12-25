// Smooth edges in landscapes. shaders/smooth.comp tells how.
#include "live_land.h"
#include "ray_renderer.h"
#include "show.h"
#include "world_tree.h"
#include <QCoreApplication>
#include <QVulkanDeviceFunctions>

struct RayRenderer::SmoothPass {
    RayRenderer& r;
    QVulkanDeviceFunctions* vk = r.m_devFuncs;
    const VkDevice device = r.m_window->device();
    const QSize size = r.m_window->swapChainImageSize();
    VkImage image[2]{};
    VkDeviceMemory memory[2]{};
    VkImageView view[2]{};
    VkSampler sampler{};
    VkDescriptorSetLayout bindings{};
    VkDescriptorPool pool{};
    VkDescriptorSet set[2]{}; // reads image k and writes the other
    VkPipelineLayout layout{};
    VkPipeline pipeline{};
    int latest = 0;
    bool fresh = true;

    static void check(VkResult result) {
        if (result != VK_SUCCESS) qFatal("The pass that smooths edges failed: %d", int(result));
    }

    explicit SmoothPass(RayRenderer& renderer) : r(renderer) {
        for (int k = 0; k < 2; ++k) {
            r.createImage(size.width(), size.height(), VK_FORMAT_R16G16B16A16_SFLOAT, VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, image[k], memory[k]);
            view[k] = r.createImageView(image[k], VK_FORMAT_R16G16B16A16_SFLOAT);
        }
        VkSamplerCreateInfo si{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        si.magFilter = si.minFilter = VK_FILTER_LINEAR;
        si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        check(vk->vkCreateSampler(device, &si, nullptr, &sampler));
        const VkDescriptorType types[] = {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE};
        VkDescriptorSetLayoutBinding binds[4]{};
        binds[3] = {3, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
        for (uint32_t i = 0; i < 3; ++i) binds[i] = {i, types[i], 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
        VkDescriptorSetLayoutCreateInfo li{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        li.bindingCount = 4;
        li.pBindings = binds;
        check(vk->vkCreateDescriptorSetLayout(device, &li, nullptr, &bindings));
        const VkDescriptorPoolSize counts[] = {{types[0], 4}, {types[1], 2}, {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2}};
        VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        pi.maxSets = 2;
        pi.poolSizeCount = 3;
        pi.pPoolSizes = counts;
        check(vk->vkCreateDescriptorPool(device, &pi, nullptr, &pool));
        const VkDescriptorSetLayout both[] = {bindings, bindings};
        VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        ai.descriptorPool = pool;
        ai.descriptorSetCount = 2;
        ai.pSetLayouts = both;
        check(vk->vkAllocateDescriptorSets(device, &ai, set));
        for (int k = 0; k < 2; ++k) {
            const VkDescriptorImageInfo images[] = {{{}, r.m_storageImageView, VK_IMAGE_LAYOUT_GENERAL}, {sampler, view[k], VK_IMAGE_LAYOUT_GENERAL}, {{}, view[1 - k], VK_IMAGE_LAYOUT_GENERAL}};
            const VkDescriptorBufferInfo canopy{r.m_worldTree->canopy, 0, VK_WHOLE_SIZE};
            VkWriteDescriptorSet light{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            light.dstSet = set[k], light.dstBinding = 3, light.descriptorCount = 1, light.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, light.pBufferInfo = &canopy;
            vk->vkUpdateDescriptorSets(device, 1, &light, 0, nullptr);
            for (uint32_t i = 0; i < 3; ++i) {
                VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
                write.dstSet = set[k];
                write.dstBinding = i;
                write.descriptorCount = 1;
                write.descriptorType = types[i];
                write.pImageInfo = &images[i];
                vk->vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);
            }
        }
        const VkPushConstantRange range{VK_SHADER_STAGE_COMPUTE_BIT, 0, 48};
        VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        pl.setLayoutCount = 1;
        pl.pSetLayouts = &bindings;
        pl.pushConstantRangeCount = 1;
        pl.pPushConstantRanges = &range;
        check(vk->vkCreatePipelineLayout(device, &pl, nullptr, &layout));
        VkComputePipelineCreateInfo ci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        ci.layout = layout;
        ci.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        ci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
        ci.stage.pName = "main";
        ci.stage.module = r.createShaderModule(QCoreApplication::applicationDirPath() + "/shaders/smooth.spv");
        const uint32_t show = uint32_t(showing());
        const VkSpecializationMapEntry entry{20, 0, sizeof(show)};
        const VkSpecializationInfo spec{1, &entry, sizeof(show), &show};
        ci.stage.pSpecializationInfo = &spec;
        check(vk->vkCreateComputePipelines(device, VK_NULL_HANDLE, 1, &ci, nullptr, &pipeline));
        vk->vkDestroyShaderModule(device, ci.stage.module, nullptr);
    }
    ~SmoothPass() {
        vk->vkDestroyPipeline(device, pipeline, nullptr);
        vk->vkDestroyPipelineLayout(device, layout, nullptr);
        vk->vkDestroyDescriptorPool(device, pool, nullptr);
        vk->vkDestroyDescriptorSetLayout(device, bindings, nullptr);
        vk->vkDestroySampler(device, sampler, nullptr);
        for (int k = 0; k < 2; ++k) {
            vk->vkDestroyImageView(device, view[k], nullptr);
            vk->vkDestroyImage(device, image[k], nullptr);
            vk->vkFreeMemory(device, memory[k], nullptr);
        }
    }

    void record(VkCommandBuffer cmd, float share) {
        if (std::exchange(fresh, false)) {
            share = 1;
            VkImageMemoryBarrier b[2]{};
            for (int k = 0; k < 2; ++k) {
                b[k].sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
                b[k].dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
                b[k].newLayout = VK_IMAGE_LAYOUT_GENERAL;
                b[k].srcQueueFamilyIndex = b[k].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                b[k].image = image[k];
                b[k].subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            }
            vk->vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 2, b);
        }
        vk->vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
        // Where the focus of the tiles is, in pixels. Only a view of the insides shows it.
        const Focus focus = r.focus();
        float x, y, z;
        r.m_lights.sun.getDirection(x, y, z);
        const QVector3D sun(x, y, z);
        const QVector3D to = r.m_land ? r.m_land->heading() : focus.forward;
        const float focal = .5f * std::hypot(float(size.width()), float(size.height())) / focus.corner / std::max(.1f, QVector3D::dotProduct(to, focus.forward));
        const QPointF ahead(.5 * size.width() + focal * QVector3D::dotProduct(to, focus.right), .5 * size.height() + focal * QVector3D::dotProduct(to, focus.down));
        for (uint32_t pass = 0; pass < 2; ++pass) {
            VkMemoryBarrier b{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT};
            vk->vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &b, 0, nullptr, 0, nullptr);
            if (pass) latest = 1 - latest;
            vk->vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0, 1, &set[latest], 0, nullptr);
            const struct { int32_t width, height; float share; uint32_t pass; float aheadX, aheadY, edge, none, sun[4]; } push{size.width(), size.height(), share, pass, float(ahead.x()), float(ahead.y()), focus.edge, 0, {QVector3D::dotProduct(sun, focus.right), QVector3D::dotProduct(sun, focus.down), QVector3D::dotProduct(sun, focus.forward), .5f * std::hypot(float(size.width()), float(size.height())) / focus.corner}};
            vk->vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(push), &push);
            vk->vkCmdDispatch(cmd, (size.width() + 15) / 16, (size.height() + 15) / 16, 1);
        }
    }
};

void RayRenderer::smoothEdges(VkCommandBuffer cmd) {
    if (!m_smooth) m_smooth = std::make_shared<SmoothPass>(*this);
    m_smooth->record(cmd, 1.f / float(m_restFrames));
}

// A view that rests looks through another part of each pixel in every frame.
// Returns the camera as it was.
RayCamera RayRenderer::shiftView() {
    const RayCamera view = m_camera;
    static const bool off = qEnvironmentVariable("RAY_SMOOTH") == "0";
    const bool rests = view == m_restView && !m_landMoved && m_frameIndex; // which starts anew with every change
    m_restView = view;
    m_restFrames = rests ? std::min(m_restFrames + 1, 16) : 1;
    if (off || !m_levelPass) m_restFrames = 1;
    m_landMoved = false;
    if (m_restFrames == 1) return view;
    ++m_shift;
    // Halton's points, spread like a tent over the pixel and its neighbors.
    auto part = [&](int base) {
        double x = 0, f = 1;
        for (uint32_t i = m_shift % 64 + 1; i; i /= base) f /= base, x += f * (i % base);
        return float(x < .5 ? std::sqrt(2 * x) - 1 : 1 - std::sqrt(2 - 2 * x)) * .75f;
    };
    const float pixel = view.filmScale / float(m_window->swapChainImageSize().height());
    float x, y, z;
    view.getPosition(x, y, z);
    m_camera.azimuth += pixel * part(2) / std::max(.05f, std::cos(view.elevation));
    m_camera.elevation += pixel * part(3);
    const auto ahead = m_camera.forward() * view.distance;
    m_camera.targetX = x + ahead.x(), m_camera.targetY = y + ahead.y(), m_camera.targetZ = z + ahead.z();
    return view;
}
