#include "pipelines.h"
#include "ray_renderer.h"
#include "show.h"
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QLockFile>
#include <QVulkanFunctions>
#include <QVulkanInstance>
#include <algorithm>
#include <chrono>
#include <cstring>
#include <map>
#include <thread>
#ifdef __linux__
#include <sys/resource.h>
#endif

namespace {
void check(VkResult result) {
    if (result != VK_SUCCESS) qFatal("Cannot prepare a pipeline: %d", int(result));
}
VkDescriptorSetLayout bindingsOf(QVulkanDeviceFunctions* vk, VkDevice device, const std::vector<VkDescriptorSetLayoutBinding>& all) {
    VkDescriptorSetLayoutCreateInfo info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    info.bindingCount = uint32_t(all.size());
    info.pBindings = all.data();
    VkDescriptorSetLayout layout;
    check(vk->vkCreateDescriptorSetLayout(device, &info, nullptr, &layout));
    return layout;
}
QString shaderFolder() { return QCoreApplication::applicationDirPath() + "/shaders"; }
} // namespace

PipelineFile::Key Pipelines::keyOf(const VkPhysicalDeviceProperties& card) {
    PipelineFile::Key key;
    key.vendor = card.vendorID, key.device = card.deviceID, key.driver = card.driverVersion;
    std::copy_n(card.pipelineCacheUUID, key.cache.size(), key.cache.begin());
    static const auto shaders = PipelineFile::shaderSum(shaderFolder());
    key.shaders = shaders;
    return key;
}

Pipelines::Pipelines(QVulkanDeviceFunctions* vk, VkDevice device, const VkPhysicalDeviceProperties& card, bool tells)
    : vk(vk), device(device), m_key(keyOf(card)), m_file(m_key), m_tells(tells) {
    m_content = m_file.read();
    VkPipelineCacheCreateInfo info{VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
    info.initialDataSize = size_t(m_content.data.size());
    info.pInitialData = m_content.data.constData();
    if (vk->vkCreatePipelineCache(device, &info, nullptr, &m_cache) != VK_SUCCESS) {
        m_content = {};
        info.initialDataSize = 0;
        if (vk->vkCreatePipelineCache(device, &info, nullptr, &m_cache) != VK_SUCCESS) m_cache = VK_NULL_HANDLE; // then without
    }
    m_content.data.clear(); // the driver has its own copy
}

Pipelines::~Pipelines() {
    if (qEnvironmentVariableIsSet("RAY_LOG_SHADERS")) printf("Pipelines in the end: %u from the cache, %u built\n", found(), built()), fflush(stdout);
    save();
    vk->vkDestroyPipelineCache(device, m_cache, nullptr);
}

VkShaderModule Pipelines::module(const QString& name) const {
    const auto path = shaderFolder() + '/' + name + ".spv";
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) qFatal("Failed to open shader file: %s", qPrintable(path));
    const auto code = file.readAll();
    VkShaderModuleCreateInfo info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    info.codeSize = size_t(code.size());
    info.pCode = reinterpret_cast<const uint32_t*>(code.data());
    VkShaderModule module;
    if (vk->vkCreateShaderModule(device, &info, nullptr, &module) != VK_SUCCESS) qFatal("Failed to create shader module");
    return module;
}

VkPipeline Pipelines::made(VkResult result, VkPipeline pipeline, const VkPipelineCreationFeedbackEXT& feedback, qint64 took, const QString& name) {
    if (result != VK_SUCCESS) {
        fprintf(stderr, "The driver cannot make the pipeline %s: %d\n", qPrintable(name), int(result));
        return VK_NULL_HANDLE;
    }
    const bool found = feedback.flags & VK_PIPELINE_CREATION_FEEDBACK_VALID_BIT_EXT && feedback.flags & VK_PIPELINE_CREATION_FEEDBACK_APPLICATION_PIPELINE_CACHE_HIT_BIT_EXT;
    ++(found ? m_found : m_built);
    static const bool log = qEnvironmentVariableIsSet("RAY_LOG_SHADERS");
    if (log) printf("Pipeline %s: %s, %.3f s\n", qPrintable(name), found ? "from the cache" : "built", double(took) * 1e-9), fflush(stdout);
    std::lock_guard hold(m_lock);
    if (!m_content.names.contains(name)) m_content.names.insert(name), m_new = true;
    m_new |= !found && m_tells;
    return pipeline;
}

std::function<VkPipeline()> Pipelines::maker(VkShaderModule module, VkPipelineLayout layout, std::vector<VkSpecializationMapEntry> entries, const void* constants, size_t size, QString name) {
    const auto* bytes = static_cast<const char*>(constants);
    return [this, module, layout, entries = std::move(entries), values = std::vector<char>(bytes, bytes + size), name = std::move(name)]() -> VkPipeline {
        const VkSpecializationInfo special{uint32_t(entries.size()), entries.data(), values.size(), values.data()};
        VkPipelineCreationFeedbackEXT feedback{};
        VkPipelineCreationFeedbackCreateInfoEXT ask{VK_STRUCTURE_TYPE_PIPELINE_CREATION_FEEDBACK_CREATE_INFO_EXT, nullptr, &feedback, 0, nullptr};
        VkComputePipelineCreateInfo info{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        if (m_tells) info.pNext = &ask;
        info.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        info.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
        info.stage.module = module;
        info.stage.pName = "main";
        if (!entries.empty()) info.stage.pSpecializationInfo = &special;
        info.layout = layout;
        VkPipeline pipeline = VK_NULL_HANDLE;
        QElapsedTimer timer; // the driver may tell less than it took
        timer.start();
        const auto result = vk->vkCreateComputePipelines(device, m_cache, 1, &info, nullptr, &pipeline);
        return made(result, pipeline, feedback, timer.nsecsElapsed(), name);
    };
}

std::function<VkPipeline()> Pipelines::maker(VkShaderModule module, VkPipelineLayout layout, const pipelines::Pipeline& what) {
    // For the tests: a driver that takes its time. The small ones, which the
    // window waits for, stay quick.
    const auto slowly = [](std::function<VkPipeline()> make) -> std::function<VkPipeline()> {
        const int delay = qEnvironmentVariableIntValue("RAY_SHADER_DELAY");
        if (!delay) return make;
        return [delay, make = std::move(make)] { return std::this_thread::sleep_for(std::chrono::milliseconds(delay)), make(); };
    };
    std::vector<VkSpecializationMapEntry> entries;
    const auto name = QString::fromStdString(what.name());
    if (what.shader == pipelines::Shader::Room) return slowly(maker(module, layout, entries, nullptr, 0, name));
    if (what.shader == pipelines::Shader::Photons) {
        const struct { float cell; uint32_t mode; } settings{what.constants.cell, what.mode};
        entries.push_back({0, 0, sizeof(float)});
        // Specialize away the reverse walk in the much wider forward pass.
        if (what.mode) entries.push_back({1, sizeof(float), sizeof(uint32_t)});
        return slowly(maker(module, layout, entries, &settings, sizeof(settings), name));
    }
    for (uint32_t i = 0; i < std::size(pipelines::Constants::numbers); ++i) entries.push_back({pipelines::Constants::numbers[i], 4 * i, 4});
    return slowly(maker(module, layout, entries, &what.constants, sizeof(what.constants), name));
}

VkDescriptorSetLayout Pipelines::sceneBindings(bool room, uint32_t pictures) const {
    std::vector<VkDescriptorSetLayoutBinding> all;
    for (uint32_t i = 0; i < (room ? 16 : 35); ++i)
        all.push_back({i, i == 16 || i == 24 ? VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR : VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr});
    all[0] = {0, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
    if (!room) {
        all.push_back({36, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, pictures, VK_SHADER_STAGE_COMPUTE_BIT, nullptr});
        all.push_back({37, VK_DESCRIPTOR_TYPE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr});
    }
    return bindingsOf(vk, device, all);
}

VkDescriptorSetLayout Pipelines::photonBindings() const {
    std::vector<VkDescriptorSetLayoutBinding> all;
    for (uint32_t i = 0; i < 14; ++i) all.push_back({i, i == 5 ? VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR : VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr});
    return bindingsOf(vk, device, all);
}

VkDescriptorSetLayout Pipelines::splatBindings() const {
    std::vector<VkDescriptorSetLayoutBinding> all;
    for (uint32_t i = 0; i < 15; ++i) {
        const auto type = i == 8 ? VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR : (i >= 3 && i <= 5) || i == 14 ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE : VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        const VkShaderStageFlags stages = i <= 2 || i == 7 ? splatStages : i == 13 ? VK_SHADER_STAGE_COMPUTE_BIT | VK_SHADER_STAGE_FRAGMENT_BIT : VK_SHADER_STAGE_COMPUTE_BIT;
        all.push_back({i, type, 1, stages, nullptr});
    }
    return bindingsOf(vk, device, all);
}

VkDescriptorSetLayout Pipelines::smoothBindings() const {
    std::vector<VkDescriptorSetLayoutBinding> all;
    for (uint32_t i = 0; i < 3; ++i) all.push_back({i, i == 1 ? VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER : VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr});
    return bindingsOf(vk, device, all);
}

VkPipelineLayout Pipelines::layout(VkDescriptorSetLayout bindings, VkShaderStageFlags stages, uint32_t push) const {
    const VkPushConstantRange range{stages, 0, push};
    VkPipelineLayoutCreateInfo info{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    info.setLayoutCount = info.pushConstantRangeCount = 1;
    info.pSetLayouts = &bindings;
    info.pPushConstantRanges = &range;
    VkPipelineLayout layout;
    check(vk->vkCreatePipelineLayout(device, &info, nullptr, &layout));
    return layout;
}

VkRenderPass Pipelines::splatPass(bool hasDepth) const {
    VkAttachmentDescription targets[3]{};
    VkAttachmentReference refs[3]{};
    for (uint32_t i = 0; i < 3; i++) {
        auto &t = targets[i];
        t.format = splatFormat;
        t.samples = VK_SAMPLE_COUNT_1_BIT;
        t.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        t.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        t.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        t.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        t.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        t.finalLayout = VK_IMAGE_LAYOUT_GENERAL;
        refs[i] = {i, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    }
    targets[2].format = VK_FORMAT_D32_SFLOAT;
    targets[2].storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    targets[2].finalLayout = refs[2].layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    VkSubpassDescription sub{};
    sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sub.colorAttachmentCount = 2;
    sub.pColorAttachments = refs;
    if (hasDepth) sub.pDepthStencilAttachment = &refs[2];
    VkSubpassDependency deps[] = {{VK_SUBPASS_EXTERNAL, 0, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                                   VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                                   VK_ACCESS_SHADER_READ_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, 0},
                                  {0, VK_SUBPASS_EXTERNAL, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                                   VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                                   VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT, 0}};
    if (hasDepth) { // each frame clears it after the last one has used it
        constexpr VkPipelineStageFlags tests = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
        deps[0].srcStageMask |= tests, deps[0].dstStageMask |= tests;
        deps[0].srcAccessMask |= VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        deps[0].dstAccessMask |= VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    }
    VkRenderPassCreateInfo rp{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    rp.attachmentCount = hasDepth ? 3 : 2;
    rp.pAttachments = targets;
    rp.subpassCount = 1;
    rp.pSubpasses = &sub;
    rp.dependencyCount = 2;
    rp.pDependencies = deps;
    VkRenderPass pass;
    check(vk->vkCreateRenderPass(device, &rp, nullptr, &pass));
    return pass;
}

VkRenderPass Pipelines::probePass() const {
    VkAttachmentDescription targets[2]{};
    VkAttachmentReference refs[2]{};
    for (uint32_t i = 0; i < 2; ++i) {
        targets[i].format = splatFormat;
        targets[i].samples = VK_SAMPLE_COUNT_1_BIT;
        targets[i].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        targets[i].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        targets[i].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        targets[i].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        targets[i].finalLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        refs[i] = {i, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    }
    VkSubpassDescription sub{};
    sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sub.colorAttachmentCount = 2;
    sub.pColorAttachments = refs;
    const VkSubpassDependency copy{0, VK_SUBPASS_EXTERNAL, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                                   VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT, 0};
    VkRenderPassCreateInfo rp{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    rp.attachmentCount = 2;
    rp.pAttachments = targets;
    rp.subpassCount = rp.dependencyCount = 1;
    rp.pSubpasses = &sub;
    rp.pDependencies = &copy;
    VkRenderPass pass;
    check(vk->vkCreateRenderPass(device, &rp, nullptr, &pass));
    return pass;
}

VkPipeline Pipelines::graphics(VkRenderPass pass, VkPipelineLayout layout, const QString& vertexName, const QString& colorName, Draws draws, const VkSpecializationInfo* constants) {
    const bool splats = draws != Draws::Window && draws != Draws::OverWindow && draws != Draws::TracedDepth;
    VkPipelineShaderStageCreateInfo stages[2]{};
    for (auto& stage : stages) {
        stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stage.pName = "main";
    }
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = module(vertexName);
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = module(colorName);
    stages[1].pSpecializationInfo = constants;

    VkPipelineVertexInputStateCreateInfo vertex{};
    vertex.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    VkPipelineInputAssemblyStateCreateInfo assembly{};
    assembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    assembly.topology = splats ? VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP : VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo viewport{};
    viewport.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    viewport.viewportCount = viewport.scissorCount = 1;
    VkDynamicState states[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamic{};
    dynamic.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dynamic.dynamicStateCount = 2;
    dynamic.pDynamicStates = states;
    VkPipelineRasterizationStateCreateInfo raster{};
    raster.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    raster.lineWidth = 1.f;
    VkPipelineMultisampleStateCreateInfo samples{};
    samples.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    samples.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineDepthStencilStateCreateInfo depth{};
    depth.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    depth.depthTestEnable = draws == Draws::TracedDepth || draws == Draws::SplatsInFront || draws == Draws::Wrong || draws == Draws::Planted;
    depth.depthWriteEnable = draws == Draws::TracedDepth;
    depth.depthCompareOp = draws == Draws::TracedDepth ? VK_COMPARE_OP_ALWAYS : draws == Draws::Wrong ? VK_COMPARE_OP_GREATER : VK_COMPARE_OP_LESS_OR_EQUAL;
    VkPipelineColorBlendAttachmentState attachment{};
    attachment.colorWriteMask = draws == Draws::TracedDepth || draws == Draws::Wrong || draws == Draws::Planted ? 0 : 0xf;
    VkPipelineColorBlendStateCreateInfo blend{};
    blend.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    if (splats) {
        attachment.blendEnable = VK_TRUE;
        // The shader has multiplied by alpha. Alpha gathers what still passes, see splat_share.glsl.
        attachment.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
        attachment.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        attachment.srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
        attachment.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    }
    if (draws == Draws::OverWindow) { // the same for the color, and the window stays opaque
        attachment.blendEnable = VK_TRUE;
        attachment.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
        attachment.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        attachment.srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
        attachment.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    }
    const VkPipelineColorBlendAttachmentState attachments[] = {attachment, attachment};
    blend.attachmentCount = draws == Draws::Window || draws == Draws::OverWindow ? 1 : 2;
    blend.pAttachments = attachments;

    VkGraphicsPipelineCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    info.stageCount = 2;
    info.pStages = stages;
    info.pVertexInputState = &vertex;
    info.pInputAssemblyState = &assembly;
    info.pViewportState = &viewport;
    info.pRasterizationState = &raster;
    info.pMultisampleState = &samples;
    info.pDepthStencilState = &depth;
    info.pColorBlendState = &blend;
    info.pDynamicState = &dynamic;
    info.layout = layout;
    info.renderPass = pass;
    VkPipelineCreationFeedbackEXT feedback{};
    VkPipelineCreationFeedbackCreateInfoEXT ask{VK_STRUCTURE_TYPE_PIPELINE_CREATION_FEEDBACK_CREATE_INFO_EXT, nullptr, &feedback, 0, nullptr};
    if (m_tells) info.pNext = &ask;
    VkPipeline pipeline = VK_NULL_HANDLE;
    QElapsedTimer timer;
    timer.start();
    const auto result = vk->vkCreateGraphicsPipelines(device, m_cache, 1, &info, nullptr, &pipeline);
    const auto took = timer.nsecsElapsed();
    for (auto& stage : stages) vk->vkDestroyShaderModule(device, stage.module, nullptr);
    if (result != VK_SUCCESS) qFatal("Failed to create graphics pipeline");
    auto name = vertexName + ' ' + colorName + ' ' + QString::number(int(draws));
    if (constants) name += ' ' + QString::fromLatin1(QByteArray(static_cast<const char*>(constants->pData), qsizetype(constants->dataSize)).toHex());
    return made(result, pipeline, feedback, took, name);
}

bool Pipelines::has(const QString& name) const {
    std::lock_guard hold(m_lock);
    return m_content.names.contains(name);
}

void Pipelines::finished() {
    std::lock_guard hold(m_lock);
    m_content.names.insert("all"), m_new = true;
}

void Pipelines::save() {
    std::lock_guard saving(m_saving);
    PipelineFile::Content now;
    {
        std::lock_guard hold(m_lock);
        if (!m_new || !m_cache) return;
        m_new = false;
        now.names = m_content.names;
    }
    const auto dataOf = [&](VkPipelineCache cache) {
        size_t size = 0;
        vk->vkGetPipelineCacheData(device, cache, &size, nullptr);
        QByteArray data(qsizetype(size), Qt::Uninitialized);
        if (vk->vkGetPipelineCacheData(device, cache, &size, data.data()) != VK_SUCCESS) size = 0;
        data.truncate(qsizetype(size));
        return data;
    };
    now.data = dataOf(m_cache);
    if (now.data.isEmpty()) return;
    m_content.sum = m_file.write(now, m_content.sum, [&](const QByteArray& others) {
        VkPipelineCacheCreateInfo info{VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
        info.initialDataSize = size_t(others.size());
        info.pInitialData = others.constData();
        VkPipelineCache both;
        if (vk->vkCreatePipelineCache(device, &info, nullptr, &both) != VK_SUCCESS) return now.data;
        vk->vkMergePipelineCaches(device, both, 1, &m_cache);
        const auto data = dataOf(both);
        vk->vkDestroyPipelineCache(device, both, nullptr);
        return data;
    });
}

// ---- What Ray asks of a card

QByteArrayList CardFeatures::extensions() {
    return {"VK_KHR_acceleration_structure", "VK_KHR_ray_query",
            "VK_KHR_deferred_host_operations", // Required by acceleration_structure
            "VK_KHR_buffer_device_address"};   // Required by acceleration_structure
}

void CardFeatures::ask(VkPhysicalDeviceFeatures2& features, QVulkanInstance& instance, VkPhysicalDevice card) {
    address.bufferDeviceAddress = VK_TRUE;
    acceleration.accelerationStructure = VK_TRUE;
    queries.rayQuery = VK_TRUE;
    address.pNext = features.pNext;
    acceleration.pNext = &address;
    queries.pNext = &acceleration;
    pictures.runtimeDescriptorArray = VK_TRUE;
    pictures.shaderSampledImageArrayNonUniformIndexing = VK_TRUE;
    pictures.pNext = &queries;
    features.pNext = &pictures;
    VkPhysicalDeviceFeatures offered{};
    instance.functions()->vkGetPhysicalDeviceFeatures(card, &offered);
    features.features.textureCompressionBC |= offered.textureCompressionBC;
    features.features.samplerAnisotropy |= offered.samplerAnisotropy;
    features.features.shaderSampledImageArrayDynamicIndexing |= offered.shaderSampledImageArrayDynamicIndexing;
}

// ---- ray --prepare-shaders

int prepareShaders(QVulkanInstance& instance, const QByteArray& key) {
#ifdef __linux__
    setpriority(PRIO_PROCESS, 0, 19);
#endif
    auto* f = instance.functions();
    uint32_t count = 0;
    f->vkEnumeratePhysicalDevices(instance.vkInstance(), &count, nullptr);
    std::vector<VkPhysicalDevice> cards(count);
    f->vkEnumeratePhysicalDevices(instance.vkInstance(), &count, cards.data());
    // One at a time. The other one's work goes into the same file.
    const auto folder = PipelineFile::defaultFolder();
    QDir().mkpath(folder);
    QLockFile alone(folder + "/preparing.lock");
    alone.setStaleLockTime(0); // only when that process is gone
    if (!alone.tryLock(0) && alone.error() == QLockFile::LockFailedError) return 0;
    VkPhysicalDevice card = VK_NULL_HANDLE;
    VkPhysicalDeviceProperties properties{};
    for (auto c : cards) {
        f->vkGetPhysicalDeviceProperties(c, &properties);
        if (key.isEmpty() || Pipelines::keyOf(properties).sum().toHex() == key) {
            card = c;
            break;
        }
    }
    if (!card) return fprintf(stderr, "No card has this key.\n"), 1;
    f->vkGetPhysicalDeviceQueueFamilyProperties(card, &count, nullptr);
    std::vector<VkQueueFamilyProperties> families(count);
    f->vkGetPhysicalDeviceQueueFamilyProperties(card, &count, families.data());
    uint32_t family = 0;
    while (family < count && !(families[family].queueFlags & VK_QUEUE_GRAPHICS_BIT)) ++family;
    f->vkEnumerateDeviceExtensionProperties(card, nullptr, &count, nullptr);
    std::vector<VkExtensionProperties> offered(count);
    f->vkEnumerateDeviceExtensionProperties(card, nullptr, &count, offered.data());
    const auto offers = [&](const char* name) { return std::any_of(offered.begin(), offered.end(), [&](const auto& e) { return !std::strcmp(e.extensionName, name); }); };
    auto wanted = CardFeatures::extensions();
    for (const auto& name : wanted)
        if (!offers(name.constData())) return fprintf(stderr, "This card has no %s.\n", name.constData()), 1;
    const bool tells = offers(CardFeatures::tells);
    if (tells) wanted << CardFeatures::tells;
    if (qgetenv("RAY_PREPARE_LIKE").contains("swapchain")) wanted.prepend("VK_KHR_swapchain");
    std::vector<const char*> names;
    for (const auto& name : wanted) names.push_back(name.constData());

    CardFeatures features;
    VkPhysicalDeviceFeatures2 all{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
    features.ask(all, instance, card);
    const float priority = 0;
    VkDeviceQueueCreateInfo queue{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    queue.queueFamilyIndex = family, queue.queueCount = 1, queue.pQueuePriorities = &priority;
    VkDeviceCreateInfo info{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    info.pNext = &all;
    info.queueCreateInfoCount = 1, info.pQueueCreateInfos = &queue;
    info.enabledExtensionCount = uint32_t(names.size()), info.ppEnabledExtensionNames = names.data();
    VkDevice device;
    if (f->vkCreateDevice(card, &info, nullptr, &device) != VK_SUCCESS) return fprintf(stderr, "Cannot open the card.\n"), 1;
    auto* vk = instance.deviceFunctions(device);
    {
        Pipelines made(vk, device, properties, tells);
        std::vector<std::pair<QString, std::function<VkPipeline()>>> jobs;
        std::vector<VkShaderModule> modules;
        std::vector<VkDescriptorSetLayout> bindings;
        std::vector<VkPipelineLayout> layouts;
        std::vector<VkRenderPass> passes;
        const auto module = [&](const QString& name) { return modules.emplace_back(made.module(name)); };
        const auto layout = [&](VkDescriptorSetLayout b, VkShaderStageFlags stages, uint32_t push) { return layouts.emplace_back(made.layout(bindings.emplace_back(b), stages, push)); };

        // The small ones first. They are for splats, and all lands have some.
        const auto splats = layout(made.splatBindings(), Pipelines::splatStages, Pipelines::splatPush);
        for (const bool hasDepth : {true, false})
            for (const VkBool32 towardZero : {VK_TRUE, VK_FALSE}) {
                const auto pass = passes.emplace_back(made.splatPass(hasDepth));
                jobs.emplace_back(QString("splats %1 %2").arg(hasDepth).arg(towardZero), [&made, pass, splats, hasDepth, towardZero] {
                    const VkSpecializationMapEntry entry{1, 0, sizeof(VkBool32)};
                    const VkSpecializationInfo rounding{1, &entry, sizeof(VkBool32), &towardZero};
                    return made.graphics(pass, splats, "splat_vertex", "splat_color", hasDepth ? Pipelines::Draws::SplatsInFront : Pipelines::Draws::Splats, &rounding);
                });
            }
        jobs.emplace_back("traced depth", [&made, pass = passes.front(), splats] { return made.graphics(pass, splats, "traced_depth_vertex", "traced_depth_color", Pipelines::Draws::TracedDepth); });
        jobs.emplace_back("blend probe", [&made, pass = passes.emplace_back(made.probePass()), splats] { return made.graphics(pass, splats, "present_vertex", "blend_probe_color", Pipelines::Draws::Splats); });
        jobs.emplace_back("splat_sort", made.maker(module("splat_sort"), splats, {}, nullptr, 0, "splat_sort"));
        const auto resolve = module("splat_resolve");
        for (const float cell : pipelines::cells()) {
            const ResolveConstants constants{cell, 0};
            jobs.emplace_back(constants.name(), made.maker(resolve, splats, constants.entries(), &constants, sizeof(constants), constants.name()));
        }
        const uint32_t show = 0;
        jobs.emplace_back("smooth", made.maker(module("smooth"), layout(made.smoothBindings(), VK_SHADER_STAGE_COMPUTE_BIT, Pipelines::smoothPush), {{20, 0, sizeof(show)}}, &show, sizeof(show), "smooth 0"));

        std::map<std::pair<bool, uint32_t>, VkPipelineLayout> scene;
        const auto photons = layout(made.photonBindings(), VK_SHADER_STAGE_COMPUTE_BIT, Pipelines::photonPush);
        const auto ray = module("ray"), room = module("room"), caustics = module("caustics");
        for (const auto& p : pipelines::prepared()) {
            const bool isRoom = p.shader == pipelines::Shader::Room;
            auto& of = scene[{isRoom, p.pictures}];
            if (!of) of = layout(made.sceneBindings(isRoom, p.pictures), VK_SHADER_STAGE_COMPUTE_BIT, sizeof(RayPushConstants));
            const bool light = p.shader == pipelines::Shader::Photons;
            jobs.emplace_back(QString::fromStdString(p.name()), made.maker(isRoom ? room : light ? caustics : ray, light ? photons : of, p));
        }

        if (const auto only = qgetenv("RAY_PREPARE_ONLY"); !only.isEmpty()) jobs.erase(std::remove_if(jobs.begin(), jobs.end(), [&](const auto& j) { return !j.first.contains(only); }), jobs.end());
        // Half of the cores, and each pipeline goes into the file soon, so that
        // the next start goes on from here when this one is ended.
        std::mutex lock;
        size_t next = 0, done = 0;
        QElapsedTimer sinceSave;
        sinceSave.start();
        const auto work = [&] {
            std::unique_lock hold(lock);
            while (next < jobs.size()) {
                const auto& job = jobs[next++];
                hold.unlock();
                if (const auto p = job.second()) vk->vkDestroyPipeline(device, p, nullptr);
                hold.lock();
                printf("%zu of %zu\n", ++done, jobs.size()), fflush(stdout);
                if (sinceSave.elapsed() > 5000 && done < jobs.size()) sinceSave.start(), hold.unlock(), made.save(), hold.lock();
            }
        };
        std::vector<std::thread> threads;
        for (unsigned i = 0; i < std::max(1u, std::thread::hardware_concurrency() / 2); ++i) threads.emplace_back(work);
        for (auto& t : threads) t.join();
        made.finished();
        made.save();
        for (auto p : passes) vk->vkDestroyRenderPass(device, p, nullptr);
        for (auto l : layouts) vk->vkDestroyPipelineLayout(device, l, nullptr);
        for (auto b : bindings) vk->vkDestroyDescriptorSetLayout(device, b, nullptr);
        for (auto m : modules) vk->vkDestroyShaderModule(device, m, nullptr);
    }
    vk->vkDestroyDevice(device, nullptr);
    instance.resetDeviceFunctions(device);
    return 0;
}
