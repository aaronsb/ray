#pragma once
#include "ray_renderer.h"
#include "movie.h"
#include "scene_session.h"
#include <QPointer>
#include <QVulkanInstance>
#include <functional>
#include <optional>

// Hosts the session's view and passes commands to its current renderer.
// The viewer must outlive the session.
class Viewer {
  public:
    struct Capture {
        QString file; // empty for none
        uint32_t frames = 30;
        int views = 1;
        bool bake = false; // Gaussians instead of a picture
        bool exitAfter = true;
    };
    struct Settings {
        bool validation = false;  // with the layers of Vulkan
        bool countFrames = false; // for figures of performance
        qint64 budgetMs = 0;      // for refinement at rest, 0 for no limit
        std::optional<float> dispersion; // for all glass, instead of the scene's
        bool spin = false, orbit = false;
        bool walk = false; // or fly, as the first thing on a land
        QString launchViewpoint; // requested for the first scene only
        uint32_t causticGrid = 0;
        Capture capture;
    };
    explicit Viewer(Settings given);
    QPointer<QWidget> viewHost; // only the standalone viewer owns the top-level viewport
    // Without \p embed the session shows bare windows. With it each window gets
    // a widget around it, which is handed over to be placed.
    void serve(SceneSession& session, std::function<void(QWidget&)> embed = {});
    void setMappingRequest(const SpectralRequest& request);
    RayWindow* window() const { return shown; } // the one that is there now
    // For \p embed, where all scenes come to the same place. The view before is
    // still there for a moment, and would share the room.
    static void replace(QLayout& room, QWidget& view);

  private:
    Settings settings;
    Movie movie;
    bool navigation = false;
    QString hudMode, hudBackground;
    SpectralRequest requestedMapping;
    DisplayOptics requestedOptics;
    bool requestedWindscreen = false;
    std::optional<int> pointerEase;
    QVulkanInstance instance;
    QPointer<RayWindow> shown;
    // Qt creates the logical device after the window is exposed. Keep the
    // extension feature chain alive throughout the session, including reloads.
    VkPhysicalDeviceBufferDeviceAddressFeatures address{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES};
    VkPhysicalDeviceAccelerationStructureFeaturesKHR acceleration{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR};
    VkPhysicalDeviceRayQueryFeaturesKHR queries{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR};
    // Neighboring pixels read different pictures. Every device that offers
    // descriptor indexing, as ray queries require, can do that.
    VkPhysicalDeviceDescriptorIndexingFeatures pictures{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_INDEXING_FEATURES};
};
