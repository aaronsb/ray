// What --stats shows of a renderer. All of it was counted anyway, or is noted
// while a frame is recorded. Nothing here waits for the GPU or takes a lock.
#include "stats.h"
#include "live_land.h"
#include "world_tree.h"
#include <QVulkanFunctions>
#include <algorithm>

void RayRenderer::countFrames() { m_stats = std::make_shared<stats::Frames>(); }

// Qt has waited for the last frame that used this place in m_feedback.
void RayRenderer::noteFrame(double ms) {
    m_stats->frame(ms);
    if (!m_worldTree || !(m_levelPass || m_worldTree->lampCount)) return;
    uint32_t* asked = m_feedback + raysAsked(m_window->currentFrame()) / sizeof(uint32_t);
    m_stats->rays(m_worldTree->lampCount ? std::optional<uint64_t>(asked[0]) : std::nullopt, asked[1]);
    asked[0] = asked[1] = 0;
}

void RayRenderer::readStats(stats::Figures& to) {
    if (!m_stats || !m_devFuncs || !m_window->isValid()) return;
    m_stats->take(to);
    levelStats(to);
    if (m_splats) to.splatsLoaded = m_splats->count;
    if (liveSplats()) to.splatsPlaced = liveSplatCount();
    if (m_worldTree) {
        to.treeMeshes = m_worldTree->traced;
        if (to.splatRays) to.rayBudget = WorldTree::sunBudget;
    }
    if (m_land) {
        to.ground = m_land->shown[LiveLand::Ground].size();
        to.forest = m_land->shown[LiveLand::Forest].size();
        if (m_land->weather) to.sky = m_land->shown[LiveLand::Sky].size();
        to.waiting = m_land->waiting();
        to.busy = m_land->working();
        to.workers = m_land->workers();
    }
    if (m_worldTree && m_lights.haze() > 0) {
        const auto lamps = m_worldTree->lampsLit;
        if (lamps) to.lamps = lamps;
        if (lamps && m_land) to.litGround = m_worldTree->groundLit;
    } else {
        const auto& points = m_lights.pointLights;
        const auto lamps = m_lights.emissiveCount() + m_lights.spotLightCount() + std::count_if(points.begin(), points.end(), [](const auto& l) { return l.type == 1; });
        if (lamps) to.lamps = lamps;
    }
    to.spot = spot();
    readMemory(to);
}

// The driver tells what this process has and how much it could have. That may
// be asked of a device with the extension, even when it is not switched on.
std::pair<uint64_t, uint64_t> RayRenderer::videoMemory() const {
    if (!m_window->supportedDeviceExtensions().contains("VK_EXT_memory_budget")) return {};
    const auto query = reinterpret_cast<PFN_vkGetPhysicalDeviceMemoryProperties2>(m_window->vulkanInstance()->getInstanceProcAddr("vkGetPhysicalDeviceMemoryProperties2"));
    if (!query) return {};
    VkPhysicalDeviceMemoryBudgetPropertiesEXT budget{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT};
    VkPhysicalDeviceMemoryProperties2 all{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2, &budget};
    query(m_window->physicalDevice(), &all);
    uint64_t used = 0, most = 0;
    for (uint32_t i = 0; i < all.memoryProperties.memoryHeapCount; ++i)
        if (all.memoryProperties.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) used += budget.heapUsage[i], most += budget.heapBudget[i];
    // To try a small card on a large one.
    if (const auto less = qEnvironmentVariableIntValue("RAY_VIDEO_MEMORY_MIB")) most = std::min(most, uint64_t(less) << 20);
    return {used, most};
}

void RayRenderer::readMemory(stats::Figures& to) const {
    if (const auto [used, most] = videoMemory(); most) to.vram = used, to.vramBudget = most;
}
