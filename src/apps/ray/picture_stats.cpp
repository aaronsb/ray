// The figures of --stats in the corner of the picture. They go onto the window
// alone, in the pass that presents the picture. Files are saved from the
// picture itself, so nothing of this gets into them.
#include "live_land.h"
#include "hud.h"
#include "spatial_hud.h"
#include "show.h"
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
    static constexpr VkDeviceSize stride = ((pageBytes + 15) & ~VkDeviceSize(15)) + guides::limit*sizeof(guides::Item);
    struct GuidePush { VkDeviceAddress source; float w, h; };
    guides::Canvas canvas;
    VkPipeline guidesPipeline = VK_NULL_HANDLE;
    VkPipelineLayout guidesLayout = VK_NULL_HANDLE;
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

bool RayRenderer::setHud(const QString& mode) {
    if (mode.isEmpty()) m_hudMode = (m_hudMode + 1) % 4;
    else if (mode == "solid" || mode == "translucent") m_hudSolid = mode == "solid";
    else if (mode == "off") m_hudMode = hud::Off;
    else if (mode == "minimal") m_hudMode = hud::Minimal;
    else if (mode == "full") m_hudMode = hud::Full;
    else if (mode == "maximum") m_hudMode = hud::Maximum;
    else return false;
    updatePlate();
    return true;
}

bool RayRenderer::showStats(bool on) {
    if (on != statsShown()) {
        m_showFigures = on;
        if (on) {
            if (!m_stats) m_stats = std::make_shared<stats::Frames>();
            if (!m_statsForTerminal)
                for (auto& marks : m_marks) marks.clear();
            if (m_timestampPools[0]) createMarkPools();
        } else if (!m_statsForTerminal) m_stats.reset();
        updatePlate();
    }
    emit static_cast<RayWindow*>(m_window)->statsChanged(on);
    return true;
}

void RayRenderer::updatePlate() {
    if (m_hudMode || m_showFigures) {
        if (!m_statsPlate) {
            m_statsPlate = std::make_shared<StatsPlate>();
            m_statsPlate->refresh.callOnTimeout([this] { refreshStats(); });
        }
        m_statsPlate->refresh.start(m_hudMode ? 100 : 250);
        m_statsPlate->rested = false;
        refreshStats();
    } else if (m_statsPlate) {
        if (m_statsPlate->pipeline) m_devFuncs->vkDeviceWaitIdle(m_window->device());
        releaseStatsPlate();
        m_statsPlate.reset();
    }
    if (m_devFuncs) m_window->requestUpdate();
}

void RayRenderer::refreshStats() {
    if (!m_devFuncs || !m_window->isValid() || !m_totalFrames) return;
    auto& p = *m_statsPlate;
    const bool rests = !m_lastFrameTime;
    const auto eye = m_camera.position();
    std::vector<stats::Row> location;
    if (m_hudMode && !m_ground) {
        if (const auto* focus = guides::reference(guideBodies())) {
            const double distance = distant::away(focus->at,m_camera.world()).far;
            location = {{"Focus",focus->name.substr(0,16)},
                {"Diameter",guides::distance(2*focus->radius*focus->focus)},
                {"Altitude",guides::distance((distance-focus->radius)*focus->focus)}};
        }
    }
    auto rows = hud::rows(hud::Mode(m_hudMode), m_ground ? place() : std::nullopt, {eye.x(), eye.y(), eye.z()},
                          travelling() ? &*m_land->journey : nullptr, m_walking, m_field.room, location);
    if (m_showFigures) {
        const auto newest = m_stats->newest();
        if (!m_hudMode && rests && p.rested && p.newest == newest) return;
        p.rested = rests, p.newest = newest;
        stats::Figures f;
        m_stats->recent(f, rests);
        describe(f);
        p.process.read(f);
        auto extra = stats::rows(f, p.passes);
        if (!rows.empty() && !extra.empty()) extra.front().first = true;
        rows.insert(rows.end(), extra.begin(), extra.end());
    }
    const auto size = m_window->swapChainImageSize();
    auto next = stats::plate(std::move(rows), size.width(), size.height(), m_window->devicePixelRatio());
    auto& pixels = next.page.pixels;
    if (m_hudMode && m_hudSolid) std::replace(pixels.begin(), pixels.end(), stats::Plate::Empty, stats::Plate::Solid);
    if (next.scale == p.now.scale && pixels == p.now.page.pixels) return;
    p.now = std::move(next);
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
        createBuffer(StatsPlate::stride * QVulkanWindow::MAX_CONCURRENT_FRAME_COUNT, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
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
    if (m_hudMode >= hud::Full && width >= 320 && height >= 240) {
        if (!p.guidesPipeline) {
            const VkPushConstantRange range{VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(StatsPlate::GuidePush)};
            VkPipelineLayoutCreateInfo info{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
            info.pushConstantRangeCount = 1, info.pPushConstantRanges = &range;
            if (m_devFuncs->vkCreatePipelineLayout(dev,&info,nullptr,&p.guidesLayout) != VK_SUCCESS) qFatal("Cannot create guide layout");
            p.guidesPipeline = graphicsPipeline(m_window->defaultRenderPass(),p.guidesLayout,"guide_vertex","guide_color",Draws::OverWindow);
        }
        const auto xyz = [](const QVector3D& a) { return guides::Vec{a.x(),a.y(),a.z()}; };
        const bool world = m_camera.frame() != nullptr;
        const guides::View view{world ? m_camera.world() : xyz(m_camera.position()),
                                world ? m_camera.worldForward() : xyz(m_camera.forward()),
                                world ? m_camera.worldUp() : xyz(m_camera.up()),
                                double(width),double(height),double(height)/m_camera.filmScale,
                                m_camera.distance(),world && m_ground,
                                double(page.width*scale + 2*margin),double(page.height*scale + 2*margin)};
        auto& canvas = p.canvas;
        canvas.items.clear();
        canvas.scale = std::clamp(scale,1,2);
        guides::draw(canvas,view,guideBodies(),m_hudMode == hud::Maximum && showing() == Show::Picture);
        const auto offset = (slot+1)*StatsPlate::stride - guides::limit*sizeof(guides::Item);
        if (!canvas.items.empty()) {
            std::memcpy(p.map+offset,canvas.items.data(),canvas.items.size()*sizeof(guides::Item));
            const StatsPlate::GuidePush pc{p.address+offset,float(width),float(height)};
            m_devFuncs->vkCmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,p.guidesPipeline);
            m_devFuncs->vkCmdPushConstants(cmd,p.guidesLayout,VK_SHADER_STAGE_VERTEX_BIT,0,sizeof(pc),&pc);
            m_devFuncs->vkCmdDraw(cmd,6,uint32_t(canvas.items.size()),0,0);
        }
    }
    if (p.written[slot] != p.version) {
        std::copy(page.pixels.begin(), page.pixels.end(), p.map + slot * StatsPlate::stride);
        p.written[slot] = p.version;
    }
    const VkRect2D plate{{int32_t(width) - margin - page.width * scale, margin}, {uint32_t(page.width * scale), uint32_t(page.height * scale)}};
    const StatsPlate::Push push{p.address + slot * StatsPlate::stride, {plate.offset.x, plate.offset.y}, {page.width, page.height}, scale};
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
    if (p.guidesPipeline) {
        m_devFuncs->vkDestroyPipeline(dev,p.guidesPipeline,nullptr);
        m_devFuncs->vkDestroyPipelineLayout(dev,p.guidesLayout,nullptr);
        p.guidesPipeline = VK_NULL_HANDLE;
    }
    m_devFuncs->vkDestroyPipeline(dev, p.pipeline, nullptr);
    m_devFuncs->vkDestroyPipelineLayout(dev, p.layout, nullptr);
    m_devFuncs->vkDestroyBuffer(dev, p.buffer, nullptr);
    m_devFuncs->vkFreeMemory(dev, p.memory, nullptr);
    p.pipeline = VK_NULL_HANDLE, p.map = nullptr;
    std::fill(std::begin(p.written), std::end(p.written), 0);
}
