// The figures of --stats in the corner of the picture. They go onto the window
// alone, in the pass that presents the picture. Files are saved from the
// picture itself, so nothing of this gets into them.
#include "live_land.h"
#include "stats_plate.h"
#include <QTimer>
#include <QVulkanFunctions>

struct RayRenderer::StatsPlate {
    QTimer refresh;
    stats::Process process;
    std::vector<std::string> passes; // that have a row
    stats::Plate now;
    uint32_t version = 0; // of the page
    bool rested = false; // it says that the picture is at rest
    std::optional<stats::Frames::Clock::time_point> newest; // frame that it tells of

    // A page for each frame that can be on its way.
    static constexpr VkDeviceSize pageBytes = stats::Plate::width * stats::Plate::highest;
    struct Push {
        VkDeviceAddress page;
        int32_t corner[2], size[2], scale;
    };
    VkBuffer buffer = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    uint8_t* map = nullptr;
    VkDeviceAddress address = 0;
    uint32_t written[QVulkanWindow::MAX_CONCURRENT_FRAME_COUNT]{};
    VkPipelineLayout layout = VK_NULL_HANDLE;
    VkPipeline pipeline = VK_NULL_HANDLE;
};

bool RayRenderer::showStats(bool on) {
    if (on != statsShown()) {
        if (on) {
            m_statsPlate = std::make_shared<StatsPlate>();
            if (!m_stats) m_stats = std::make_shared<stats::Frames>();
            if (!m_statsForTerminal)
                for (auto& marks : m_marks) marks.clear(); // of an earlier time
            if (m_timestampPools[0]) createMarkPools();
            m_statsPlate->refresh.setInterval(250);
            m_statsPlate->refresh.callOnTimeout([this] { refreshStats(); });
            m_statsPlate->refresh.start();
        } else {
            if (m_statsPlate->pipeline) m_devFuncs->vkDeviceWaitIdle(m_window->device());
            releaseStatsPlate();
            m_statsPlate.reset();
            if (!m_statsForTerminal) m_stats.reset(); // and nobody counts any more
        }
        if (m_devFuncs) m_window->requestUpdate();
    }
    emit static_cast<RayWindow*>(m_window)->statsChanged(on);
    return true;
}

void RayRenderer::refreshStats() {
    if (!m_devFuncs || !m_window->isValid() || !m_totalFrames) return;
    auto& p = *m_statsPlate;
    stats::Figures f;
    const bool rests = !m_lastFrameTime;
    m_stats->recent(f, rests);
    const auto newest = m_stats->newest();
    if (rests && p.rested && p.newest == newest) return; // or the figures themselves would keep the picture busy
    p.rested = rests, p.newest = newest;
    describe(f);
    p.process.read(f);
    const auto size = m_window->swapChainImageSize();
    p.now = stats::plate(stats::rows(f, p.passes), size.width(), size.height(), m_window->devicePixelRatio());
    ++p.version;
    if (rests) m_window->requestUpdate();
}

void RayRenderer::drawStats(VkCommandBuffer cmd, uint32_t width, uint32_t height) {
    auto& p = *m_statsPlate;
    const auto& page = p.now.page;
    const int scale = p.now.scale, margin = stats::Plate::margin * scale;
    if (page.pixels.empty() || page.width * scale + 2 * margin > int(width) || page.height * scale + 2 * margin > int(height)) return; // the window has just changed
    const VkDevice dev = m_window->device();
    if (!p.pipeline) {
        createBuffer(StatsPlate::pageBytes * QVulkanWindow::MAX_CONCURRENT_FRAME_COUNT, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
                     VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, p.buffer, p.memory);
        m_devFuncs->vkMapMemory(dev, p.memory, 0, VK_WHOLE_SIZE, 0, reinterpret_cast<void**>(&p.map));
        const VkBufferDeviceAddressInfo where{VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO, nullptr, p.buffer};
        p.address = m_vkGetBufferDeviceAddressKHR(dev, &where);
        const VkPushConstantRange range{VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(StatsPlate::Push)};
        VkPipelineLayoutCreateInfo info{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        info.pushConstantRangeCount = 1, info.pPushConstantRanges = &range;
        if (m_devFuncs->vkCreatePipelineLayout(dev, &info, nullptr, &p.layout) != VK_SUCCESS) qFatal("Failed to create the pipeline layout of the figures");
        p.pipeline = graphicsPipeline(m_window->defaultRenderPass(), p.layout, "present_vertex", "plate_color", Draws::OverWindow);
    }
    const int slot = m_window->currentFrame();
    if (p.written[slot] != p.version) {
        std::copy(page.pixels.begin(), page.pixels.end(), p.map + slot * StatsPlate::pageBytes);
        p.written[slot] = p.version;
    }
    const VkRect2D plate{{int32_t(width) - margin - page.width * scale, margin}, {uint32_t(page.width * scale), uint32_t(page.height * scale)}};
    const StatsPlate::Push push{p.address + slot * StatsPlate::pageBytes, {plate.offset.x, plate.offset.y}, {page.width, page.height}, scale};
    m_devFuncs->vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p.pipeline);
    m_devFuncs->vkCmdSetScissor(cmd, 0, 1, &plate);
    m_devFuncs->vkCmdPushConstants(cmd, p.layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(push), &push);
    m_devFuncs->vkCmdDraw(cmd, 3, 1, 0, 0);
}

// What it has on the device. It comes back with the next frame.
void RayRenderer::releaseStatsPlate() {
    if (!m_statsPlate || !m_statsPlate->pipeline) return;
    auto& p = *m_statsPlate;
    const VkDevice dev = m_window->device();
    m_devFuncs->vkDestroyPipeline(dev, p.pipeline, nullptr);
    m_devFuncs->vkDestroyPipelineLayout(dev, p.layout, nullptr);
    m_devFuncs->vkDestroyBuffer(dev, p.buffer, nullptr);
    m_devFuncs->vkFreeMemory(dev, p.memory, nullptr);
    p.pipeline = VK_NULL_HANDLE, p.map = nullptr;
    std::fill(std::begin(p.written), std::end(p.written), 0);
}
