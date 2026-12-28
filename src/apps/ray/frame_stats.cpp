// What --stats and the plate on the picture show of a renderer. All of it was counted anyway, or is noted
// while a frame is recorded. Nothing here waits for the GPU or takes a lock.
#include "stats.h"
#include "live_land.h"
#include "world_tree.h"
#include <QVulkanFunctions>
#include <algorithm>

void RayRenderer::countFrames() { m_stats = std::make_shared<stats::Frames>(), m_statsForTerminal = true; }

void RayRenderer::jumped() {
    if (m_stats) m_stats->jumped();
}

// Qt has waited for the last frame that used this place in m_feedback.
void RayRenderer::noteFrame(double ms) {
    m_stats->frame(ms);
    if (m_land && m_land->planet) m_stats->place(m_land->camera());
    if (!m_worldTree || !(m_levelPass || m_worldTree->lampCount)) return;
    uint32_t* asked = m_feedback + raysAsked(m_window->currentFrame()) / sizeof(uint32_t);
    m_stats->rays(m_worldTree->lampCount ? std::optional<uint64_t>(asked[0]) : std::nullopt, asked[1]);
    asked[0] = asked[1] = 0;
}

void RayRenderer::readStats(stats::Figures& to) {
    if (!m_statsForTerminal || !m_devFuncs || !m_window->isValid()) return;
    m_stats->take(to);
    describe(to);
}

void RayRenderer::describe(stats::Figures& to) {
    levelStats(to);
    if (m_splats) to.splatsLoaded = m_splats->count;
    if (liveSplats()) to.splatsPlaced = liveSplatCount();
    if (m_worldTree) {
        to.treeMeshes = m_worldTree->traced;
        if (to.splatRays) to.rayBudget = WorldTree::sunBudget;
    }
    if (m_land && m_land->tiles()) {
        to.ground = m_land->shown[LiveLand::Ground].size();
        to.forest = m_land->shown[LiveLand::Forest].size();
        if (m_land->weather) to.sky = m_land->shown[LiveLand::Sky].size();
        to.waiting = m_land->waiting();
        to.busy = m_land->tiles()->working();
        to.workers = m_land->tiles()->workers();
        to.tiles = m_land->tiles()->held();
        to.tilesBudget = m_land->tiles()->budget();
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
void RayRenderer::readMemory(stats::Figures& to) const {
    if (!m_window->supportedDeviceExtensions().contains("VK_EXT_memory_budget")) return;
    const auto query = reinterpret_cast<PFN_vkGetPhysicalDeviceMemoryProperties2>(m_window->vulkanInstance()->getInstanceProcAddr("vkGetPhysicalDeviceMemoryProperties2"));
    if (!query) return;
    VkPhysicalDeviceMemoryBudgetPropertiesEXT budget{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT};
    VkPhysicalDeviceMemoryProperties2 all{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2, &budget};
    query(m_window->physicalDevice(), &all);
    uint64_t used = 0, most = 0;
    for (uint32_t i = 0; i < all.memoryProperties.memoryHeapCount; ++i)
        if (all.memoryProperties.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) used += budget.heapUsage[i], most += budget.heapBudget[i];
    if (most) to.vram = used, to.vramBudget = most;
}
