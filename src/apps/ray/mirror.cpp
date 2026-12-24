// What lakes mirror. shaders/mirror.comp tells how.
#include "ray_renderer.h"
#include <QCoreApplication>
#include <QVulkanDeviceFunctions>

struct RayRenderer::MirrorPass {
    RayRenderer& r;
    QVulkanDeviceFunctions* vk = r.m_devFuncs;
    const VkDevice device = r.m_window->device();
    const QSize size = r.m_window->swapChainImageSize();
    const uint32_t width = (size.width() + 1) / 2, height = (size.height() + 1) / 2; // in cells of 2 x 2 pixels
    const VkImageView splats, depths;
    // The light and how far it comes from, each with all of its smaller copies.
    struct Chain {
        VkFormat format;
        VkImage image{};
        VkDeviceMemory memory{};
        VkImageView all{};
        std::vector<VkImageView> level;
    } chains[2]{{VK_FORMAT_R16G16B16A16_SFLOAT}, {VK_FORMAT_R16G16_SFLOAT}};
    uint32_t levels = 1;
    VkBuffer cells{};
    VkDeviceMemory cellMemory{};
    VkSampler sampler{};
    VkDescriptorSetLayout bindings{};
    VkDescriptorPool pool{};
    std::vector<VkDescriptorSet> sets; // k writes level k, and all but 0 read the one before
    VkPipelineLayout layout{};
    VkPipeline pipeline{};
    bool fresh = true;

    static void check(VkResult result) {
        if (result != VK_SUCCESS) qFatal("The pass that mirrors in lakes failed: %d", int(result));
    }

    VkImageView viewOf(const Chain& chain, uint32_t first, uint32_t count) {
        VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vi.image = chain.image;
        vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vi.format = chain.format;
        vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, first, count, 0, 1};
        VkImageView view{};
        check(vk->vkCreateImageView(device, &vi, nullptr, &view));
        return view;
    }

    MirrorPass(RayRenderer& renderer, VkImageView splats, VkImageView depths) : r(renderer), splats(splats), depths(depths) {
        while (std::max(width, height) >> levels) ++levels;
        for (auto& chain : chains) {
            VkImageCreateInfo ii{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
            ii.imageType = VK_IMAGE_TYPE_2D;
            ii.format = chain.format;
            ii.extent = {width, height, 1};
            ii.mipLevels = levels;
            ii.arrayLayers = 1;
            ii.samples = VK_SAMPLE_COUNT_1_BIT;
            ii.usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
            check(vk->vkCreateImage(device, &ii, nullptr, &chain.image));
            VkMemoryRequirements need;
            vk->vkGetImageMemoryRequirements(device, chain.image, &need);
            VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
            ai.allocationSize = need.size;
            ai.memoryTypeIndex = r.findMemoryType(need.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
            check(vk->vkAllocateMemory(device, &ai, nullptr, &chain.memory));
            check(vk->vkBindImageMemory(device, chain.image, chain.memory, 0));
            chain.all = viewOf(chain, 0, levels);
            for (uint32_t k = 0; k < levels; ++k) chain.level.push_back(viewOf(chain, k, 1));
        }
        r.createBuffer(VkDeviceSize(width) * height * 5 * 4, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                       VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, cells, cellMemory);
        VkSamplerCreateInfo si{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        si.magFilter = si.minFilter = VK_FILTER_LINEAR;
        si.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
        si.maxLod = float(levels);
        si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        // The window turns on all features that the device has.
        VkPhysicalDeviceFeatures features{};
        r.m_window->vulkanInstance()->functions()->vkGetPhysicalDeviceFeatures(r.m_window->physicalDevice(), &features);
        si.anisotropyEnable = features.samplerAnisotropy;
        si.maxAnisotropy = std::min(16.f, r.m_window->physicalDeviceProperties()->limits.maxSamplerAnisotropy);
        check(vk->vkCreateSampler(device, &si, nullptr, &sampler));

        const VkDescriptorType image = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, buffer = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, sampled = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        const std::pair<uint32_t, VkDescriptorType> kinds[] = {{0, image}, {1, image}, {2, image}, {3, buffer}, {4, buffer}, {5, sampled}, {6, sampled}, {7, image}, {8, image}, {35, buffer}, {36, buffer}};
        std::vector<VkDescriptorSetLayoutBinding> binds;
        for (const auto& [at, type] : kinds) binds.push_back({at, type, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr});
        VkDescriptorSetLayoutCreateInfo li{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        li.bindingCount = uint32_t(binds.size());
        li.pBindings = binds.data();
        check(vk->vkCreateDescriptorSetLayout(device, &li, nullptr, &bindings));
        const VkDescriptorPoolSize counts[] = {{image, 5 * levels}, {buffer, 4 * levels}, {sampled, 2 * levels}};
        VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        pi.maxSets = levels;
        pi.poolSizeCount = 3;
        pi.pPoolSizes = counts;
        check(vk->vkCreateDescriptorPool(device, &pi, nullptr, &pool));
        const std::vector<VkDescriptorSetLayout> same(levels, bindings);
        sets.resize(levels);
        VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        ai.descriptorPool = pool;
        ai.descriptorSetCount = levels;
        ai.pSetLayouts = same.data();
        check(vk->vkAllocateDescriptorSets(device, &ai, sets.data()));
        for (uint32_t k = 0; k < levels; ++k) {
            const auto from = [&](const Chain& chain) { return VkDescriptorImageInfo{sampler, k ? chain.level[k - 1] : chain.all, VK_IMAGE_LAYOUT_GENERAL}; };
            const auto plain = [](VkImageView view) { return VkDescriptorImageInfo{{}, view, VK_IMAGE_LAYOUT_GENERAL}; };
            const std::map<uint32_t, VkDescriptorImageInfo> images{{0, plain(r.m_storageImageView)}, {1, plain(splats)}, {2, plain(depths)}, {5, from(chains[0])},
                                                                   {6, from(chains[1])}, {7, plain(chains[0].level[k])}, {8, plain(chains[1].level[k])}};
            const std::map<uint32_t, VkDescriptorBufferInfo> buffers{{3, {r.m_lensBuffer, 0, VK_WHOLE_SIZE}}, {4, {cells, 0, VK_WHOLE_SIZE}},
                                                                     {35, {r.m_lakeBuffer, 0, VK_WHOLE_SIZE}}, {36, {r.m_lakePicture, 0, VK_WHOLE_SIZE}}};
            for (const auto& [at, type] : kinds) {
                VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
                write.dstSet = sets[k];
                write.dstBinding = at;
                write.descriptorCount = 1;
                write.descriptorType = type;
                if (type == buffer) write.pBufferInfo = &buffers.at(at);
                else write.pImageInfo = &images.at(at);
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
        ci.stage.module = r.createShaderModule(QCoreApplication::applicationDirPath() + "/shaders/mirror.spv");
        check(vk->vkCreateComputePipelines(device, VK_NULL_HANDLE, 1, &ci, nullptr, &pipeline));
        vk->vkDestroyShaderModule(device, ci.stage.module, nullptr);
    }
    ~MirrorPass() {
        vk->vkDestroyPipeline(device, pipeline, nullptr);
        vk->vkDestroyPipelineLayout(device, layout, nullptr);
        vk->vkDestroyDescriptorPool(device, pool, nullptr);
        vk->vkDestroyDescriptorSetLayout(device, bindings, nullptr);
        vk->vkDestroySampler(device, sampler, nullptr);
        vk->vkDestroyBuffer(device, cells, nullptr);
        vk->vkFreeMemory(device, cellMemory, nullptr);
        for (auto& chain : chains) {
            for (auto view : chain.level) vk->vkDestroyImageView(device, view, nullptr);
            vk->vkDestroyImageView(device, chain.all, nullptr);
            vk->vkDestroyImage(device, chain.image, nullptr);
            vk->vkFreeMemory(device, chain.memory, nullptr);
        }
    }

    struct Push { // as in mirror.comp
        QVector3D eye;
        float focal;
        QVector3D right;
        uint32_t width;
        QVector3D down;
        uint32_t height;
        QVector3D forward;
        uint32_t pass;
        uint32_t splatted;
    };
    static_assert(sizeof(Push) == 68);

    void record(VkCommandBuffer cmd, Push push) {
        constexpr auto compute = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, transfer = VK_PIPELINE_STAGE_TRANSFER_BIT;
        constexpr auto read = VK_ACCESS_SHADER_READ_BIT, write = VK_ACCESS_SHADER_WRITE_BIT;
        const auto wait = [&](VkPipelineStageFlags from, VkAccessFlags src, VkPipelineStageFlags to, VkAccessFlags dst) {
            VkMemoryBarrier b{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, src, dst};
            vk->vkCmdPipelineBarrier(cmd, from, to, 0, 1, &b, 0, nullptr, 0, nullptr);
        };
        if (std::exchange(fresh, false)) {
            VkImageMemoryBarrier b[2]{};
            for (int k = 0; k < 2; ++k) {
                b[k].sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
                b[k].dstAccessMask = read | write;
                b[k].newLayout = VK_IMAGE_LAYOUT_GENERAL;
                b[k].srcQueueFamilyIndex = b[k].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                b[k].image = chains[k].image;
                b[k].subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, levels, 0, 1};
            }
            vk->vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, compute, 0, 0, nullptr, 0, nullptr, 2, b);
        }
        wait(compute, read | write, transfer, VK_ACCESS_TRANSFER_WRITE_BIT);
        vk->vkCmdFillBuffer(cmd, cells, 0, VK_WHOLE_SIZE, 0);
        wait(transfer | compute, VK_ACCESS_TRANSFER_WRITE_BIT | write, compute, read | write);
        vk->vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
        const auto run = [&](uint32_t pass, uint32_t set, uint32_t across, uint32_t high) {
            push.pass = pass;
            vk->vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0, 1, &sets[set], 0, nullptr);
            vk->vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(push), &push);
            vk->vkCmdDispatch(cmd, (across + 7) / 8, (high + 7) / 8, 1);
            wait(compute, write, compute, read | write);
        };
        run(1, 0, push.width, push.height);
        run(2, 0, push.width, push.height);
        run(3, 0, width, height);
        for (uint32_t k = 1; k < levels; ++k) run(4, k, std::max(1u, width >> k), std::max(1u, height >> k));
        run(5, 0, push.width, push.height);
    }
};

// Bytes of LakePicture in lakes.glsl, and those of them that each frame clears.
static std::pair<VkDeviceSize, VkDeviceSize> lakePictureBytes(QSize size) {
    const VkDeviceSize pixels = VkDeviceSize(size.width()) * size.height(), blocks = VkDeviceSize((size.width() + 3) / 4) * ((size.height() + 3) / 4);
    const VkDeviceSize cleared = 32 + 4 * (pixels + 3 * blocks);
    return {cleared + 4 * 5 * pixels, cleared};
}

void RayRenderer::createLakePicture() {
    createBuffer(lakePictureBytes(m_window->swapChainImageSize()).first, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                 VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, m_lakePicture, m_lakePictureMemory);
}

void RayRenderer::releaseLakePicture() {
    m_mirror.reset();
    if (!m_lakePicture) return;
    m_devFuncs->vkDestroyBuffer(m_window->device(), m_lakePicture, nullptr);
    m_devFuncs->vkFreeMemory(m_window->device(), m_lakePictureMemory, nullptr);
    m_lakePicture = VK_NULL_HANDLE;
    m_lakePictureMemory = VK_NULL_HANDLE;
}

void RayRenderer::clearLakePicture(VkCommandBuffer cmd) {
    VkMemoryBarrier b{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_WRITE_BIT};
    m_devFuncs->vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &b, 0, nullptr, 0, nullptr);
    m_devFuncs->vkCmdFillBuffer(cmd, m_lakePicture, 0, lakePictureBytes(m_window->swapChainImageSize()).second, 0);
    b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    b.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
    m_devFuncs->vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &b, 0, nullptr, 0, nullptr);
}

// Between drawing the splats and laying them over the picture.
void RayRenderer::mirrorLakes(VkCommandBuffer cmd, const RayPushConstants& pc, VkImageView splats, VkImageView depths, bool splatted) {
    if (!m_lakePicture) return;
    if (!m_mirror || m_mirror->splats != splats || m_mirror->depths != depths) {
        if (m_mirror) m_devFuncs->vkDeviceWaitIdle(m_window->device());
        m_mirror = std::make_shared<MirrorPass>(*this, splats, depths);
    }
    m_mirror->record(cmd, {{pc.camPosX, pc.camPosY, pc.camPosZ}, pc.height / m_camera.filmScale, m_camera.right(), pc.width,
                           -m_camera.up(), pc.height, m_camera.forward(), 0, splatted});
    mark(cmd, "mirror");
}
