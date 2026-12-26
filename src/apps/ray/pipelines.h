#pragma once
#include "pipeline_file.h"
#include "pipeline_list.h"
#include <QString>
#include <QVulkanDeviceFunctions>
#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <vector>

class QVulkanInstance;
class QVulkanWindow;

struct ResolveConstants { // of splat_resolve.comp
    float cell;
    uint32_t show;
    std::vector<VkSpecializationMapEntry> entries() const { return {{0, 0, 4}, {20, 4, 4}}; }
    QString name() const { return QString("splat_resolve %1 %2").arg(double(cell)).arg(show); }
};

// Makes all pipelines of Ray, out of one cache that lasts from start to start.
// The viewer has one for its device, and ray --prepare-shaders another.
class Pipelines {
  public:
    // Splats behind what was traced, in a pass with a depth buffer, are dropped.
    // Wrong draws only these, into nothing, to count what must not be among them.
    // Planted draws the others the same way, to show that the count finds something.
    // OverWindow puts colors that are multiplied by their alpha on top.
    enum class Draws { Window, OverWindow, Splats, TracedDepth, SplatsInFront, Wrong, Planted };

    // `tells`: the device has VK_EXT_pipeline_creation_feedback.
    Pipelines(QVulkanDeviceFunctions* vk, VkDevice device, const VkPhysicalDeviceProperties& card, bool tells);
    ~Pipelines(); // saves what is new
    Pipelines(const Pipelines&) = delete;
    Pipelines& operator=(const Pipelines&) = delete;

    VkShaderModule module(const QString& name) const; // of shaders/name.spv
    // To be called on any thread. The module and the layout have to outlive it.
    std::function<VkPipeline()> maker(VkShaderModule module, VkPipelineLayout layout, std::vector<VkSpecializationMapEntry> entries, const void* constants, size_t size, QString name = {});
    std::function<VkPipeline()> maker(VkShaderModule module, VkPipelineLayout layout, const pipelines::Pipeline& what);
    VkPipeline graphics(VkRenderPass pass, VkPipelineLayout layout, const QString& vertex, const QString& color, Draws draws, const VkSpecializationInfo* constants = nullptr);

    // The layouts are part of what the driver compiles for, so they stand here once.
    VkDescriptorSetLayout sceneBindings(bool room, uint32_t pictures) const;
    VkDescriptorSetLayout photonBindings() const;
    VkDescriptorSetLayout splatBindings() const;
    VkDescriptorSetLayout smoothBindings() const;
    static constexpr uint32_t splatPush = 128, smoothPush = 28, photonPush = 128;
    static constexpr VkShaderStageFlags splatStages = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_COMPUTE_BIT;
    VkPipelineLayout layout(VkDescriptorSetLayout bindings, VkShaderStageFlags stages, uint32_t push) const;
    VkRenderPass splatPass(bool hasDepth) const;
    VkRenderPass probePass() const; // of blend_rounding.cpp
    static constexpr VkFormat splatFormat = VK_FORMAT_R16G16B16A16_SFLOAT;

    void save(); // if there is anything new
    // How many the driver has built, and how many it found in the cache. Without the extension all count as built.
    uint32_t built() const { return m_built; }
    uint32_t found() const { return m_found; }
    bool has(const QString& name) const;
    bool complete() const { return has("all"); } // --prepare-shaders went through
    void finished();
    QByteArray keySum() const { return m_key.sum(); }
    static PipelineFile::Key keyOf(const VkPhysicalDeviceProperties& card);

  private:
    VkPipeline made(VkResult result, VkPipeline pipeline, const VkPipelineCreationFeedbackEXT& feedback, qint64 took, const QString& name); // took so many nanoseconds
    QVulkanDeviceFunctions* const vk;
    const VkDevice device;
    const PipelineFile::Key m_key;
    const PipelineFile m_file;
    const bool m_tells;
    VkPipelineCache m_cache = VK_NULL_HANDLE;
    std::atomic<uint32_t> m_built{0}, m_found{0};
    std::mutex m_saving;       // for m_content.sum
    mutable std::mutex m_lock; // for the rest
    PipelineFile::Content m_content; // data only as it was read
    bool m_new = false;
};

// What Ray asks of a card, for the window and for --prepare-shaders alike, since
// a driver may compile for exactly these.
struct CardFeatures {
    static QByteArrayList extensions();
    static constexpr const char* tells = "VK_EXT_pipeline_creation_feedback";
    void ask(VkPhysicalDeviceFeatures2& features, QVulkanInstance& instance, VkPhysicalDevice card);

  private: // has to live until the device is made
    VkPhysicalDeviceBufferDeviceAddressFeatures address{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES};
    VkPhysicalDeviceAccelerationStructureFeaturesKHR acceleration{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR};
    VkPhysicalDeviceRayQueryFeaturesKHR queries{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR};
    // Neighboring pixels read different pictures. Every device that offers
    // descriptor indexing, as ray queries require, can do that.
    VkPhysicalDeviceDescriptorIndexingFeatures pictures{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_INDEXING_FEATURES};
};

// ray --prepare-shaders KEY: builds all of pipelines::prepared() for the card
// with that key, without a window, and says "N of M" for each.
int prepareShaders(QVulkanInstance& instance, const QByteArray& key);
