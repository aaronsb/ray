// Smooth edges in landscapes. shaders/smooth.comp tells how.
#include "live_land.h"
#include "ray_renderer.h"
#include "show.h"
#include "sonus/sonus.h"
#include "shader_files.h"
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

    // Integrate bounded screen flow with real elapsed time. Never let a
    // fast simulation clock or a camera cut fling beads across the image.
    struct DropLayer {
        float age = 0, x = 0, y = 0, spread = 1;
    } drops[2]{{}, {2}};
    float wetness = 0;
    qint64 lastContact = 0;
    RayCamera::Vec lastEye{};
    struct Push {
        int32_t width, height;
        float share;
        uint32_t pass;
        float aheadX, aheadY, edge;
        uint32_t profile;
        float centreX, centreY, pad[2];
        float flow[2][4];
    };
    static_assert(sizeof(Push) == 80);

    sonus::Observer audio;
    QVector3D velocity;

    void windscreen(Push& push) {
        const bool visual = r.m_wetLens && r.opticsSupported() && r.m_camera.frame();
        const bool audible = r.m_windscreen && r.windscreenSupported();
        if (!audible) audio.stop();
        if (!visual) wetness = 0;
        r.m_airSpeed = r.m_liquidContact = 0;
        if (!visual && !audible) {
            lastContact = 0;
            return;
        }
        const auto now = r.m_frameTimer.nsecsElapsed();
        const float elapsed = float(now-lastContact)*1e-9f;
        const float dt = std::clamp(elapsed,0.f,.1f);
        const auto& frame = *r.m_camera.frame();
        const auto here = r.m_camera.world();
        const RayCamera::Vec delta{here[0]-lastEye[0], here[1]-lastEye[1], here[2]-lastEye[2]};
        if (!lastContact || elapsed > .5f || std::hypot(delta[0],delta[1],delta[2]) > 250.) {
            velocity = {};
            wetness = 0;
            drops[0] = {};
            drops[1] = {2};
        } else if (elapsed > 0) {
            // Body-relative metres survive a terrain rebase. Changes in
            // gaze alone never accelerate the observer.
            QVector3D measured;
            for (int i = 0; i < 3; ++i) measured[i] = float(land_math::dot(frame.axis[i],delta)/elapsed);
            velocity += (measured-velocity)*(-std::expm1(-dt*18.f));
        }
        lastEye = here;
        lastContact = now;
        const float contact = r.m_liquidContact = r.m_land->lensContact();
        const QVector3D v = velocity-QVector3D(r.m_wind[0],0,r.m_wind[1]);
        r.m_airSpeed = v.length();
        if (audible) {
            const auto& gas = r.m_land->gas;
            const double h = std::max(0.,std::hypot(here[0],here[1],here[2])-frame.radius);
            const double scale = gas ? gas->gas->height : 8000.;
            const double air = h < AirTables::top && scale > 0 ? r.m_air*std::exp(-h/scale) : 0.;
            audio.update({QVector3D::dotProduct(v,r.m_camera.right()), QVector3D::dotProduct(v,r.m_camera.up()),
                          QVector3D::dotProduct(v,r.m_camera.forward()), float(std::clamp(air,0.,1.)), contact});
        }
        if (!visual) return;
        wetness += (contact-wetness)*(-std::expm1(-dt*(contact>wetness ? 5.f : .56f)));
        if (wetness < .001f) return;
        const QVector3D movement = v * (.48f / (6.f + v.length()));
        auto along = [&](QVector3D axis) { return QVector3D::dotProduct(movement,axis); };
        const float z = along(r.m_camera.forward());
        for (int i = 0; i < 2; ++i) {
            auto& layer = drops[i];
            if ((layer.age += dt) >= 4.f) layer = {layer.age-4.f};
            const float step = dt*(i ? .7f : 1.f);
            layer.x += step*(z*layer.x - along(r.m_camera.right()));
            layer.y += step*(z*layer.y + along(r.m_camera.up()) + .035f);
            layer.spread = std::clamp(layer.spread*(1+z*step),.6f,1.55f);
            auto& flow = push.flow[i];
            flow[0] = layer.x;
            flow[1] = layer.y;
            flow[2] = (i ? 15.f : 9.f)/layer.spread;
            flow[3] = wetness*std::min({1.f,layer.age*2.f,(4.f-layer.age)*2.f});
        }
    }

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
        const VkDescriptorType types[] = {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER};
        VkDescriptorSetLayoutBinding binds[4]{};
        for (uint32_t i = 0; i < 4; ++i) binds[i] = {i, types[i], 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
        VkDescriptorSetLayoutCreateInfo li{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        li.bindingCount = 4;
        li.pBindings = binds;
        check(vk->vkCreateDescriptorSetLayout(device, &li, nullptr, &bindings));
        const VkDescriptorPoolSize counts[] = {{types[0], 4}, {types[1], 2}, {types[3], 2}};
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
            // The indirect dispatch header holds three floats after pass 8.
            VkDescriptorBufferInfo signal{r.m_lensBuffer ? r.m_lensBuffer : r.m_gaussianBuffer, 0, 12};
            for (uint32_t i = 0; i < 4; ++i) {
                VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
                write.dstSet = set[k];
                write.dstBinding = i;
                write.descriptorCount = 1;
                write.descriptorType = types[i];
                if (i == 3) write.pBufferInfo = &signal;
                else write.pImageInfo = &images[i];
                vk->vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);
            }
        }
        const VkPushConstantRange range{VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(Push)};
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
        ci.stage.module = r.createShaderModule(shaderFile("smooth.spv"));
        const uint32_t show = uint32_t(showing());
        const VkSpecializationMapEntry entry{20, 0, sizeof(show)};
        const VkSpecializationInfo spec{1, &entry, sizeof(show), &show};
        ci.stage.pSpecializationInfo = &spec;
        check(vk->vkCreateComputePipelines(device, r.m_cacheFile.handle, 1, &ci, nullptr, &pipeline));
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
        const QVector3D to = r.m_land ? r.m_land->heading() : focus.forward;
        const float focal = .5f * std::hypot(float(size.width()), float(size.height())) / focus.corner / std::max(.1f, QVector3D::dotProduct(to, focus.forward));
        const QPointF ahead(.5 * size.width() + focal * QVector3D::dotProduct(to, focus.right), .5 * size.height() + focal * QVector3D::dotProduct(to, focus.down));
        Push push{};
        push.width = size.width();
        push.height = size.height();
        push.share = share;
        push.aheadX = float(ahead.x());
        push.aheadY = float(ahead.y());
        push.edge = focus.edge;
        if (r.m_opticsProfile && r.opticsSupported()) {
            push.profile = uint32_t(r.m_opticsProfile);
            push.centreX = r.m_discCentre.x();
            push.centreY = r.m_discCentre.y();
        }
        windscreen(push);
        for (uint32_t pass = 0; pass < 2; ++pass) {
            VkMemoryBarrier b{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT};
            vk->vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &b, 0, nullptr, 0, nullptr);
            if (pass) latest = 1 - latest;
            vk->vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0, 1, &set[latest], 0, nullptr);
            push.pass = pass;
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
    const float left = pixel * part(2), down = pixel * part(3);
    m_camera.nudge(left, down);
    return view;
}
