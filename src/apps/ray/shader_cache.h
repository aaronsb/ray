#pragma once
#include "pipeline_file.h"
#include <QVulkanFunctions>
#include <future>
#include <optional>

// The bytecode belongs to the build. Vulkan handles belong to one device.
// Only the opaque pipeline cache bytes survive a device restart.
class ShaderCache {
  public:
    static void prefetch();
    static QByteArray bytecode(const QString& path);
    void begin(const VkPhysicalDeviceProperties& properties);
    void open(QVulkanDeviceFunctions* vk, VkDevice device);
    void checkpoint(QVulkanDeviceFunctions* vk, VkDevice device);
    bool saving() const;
    // The same logical device may continue with a fresh scene renderer.
    void transferTo(ShaderCache& next);
    void close(QVulkanDeviceFunctions* vk, VkDevice device);
    VkPipelineCache handle = VK_NULL_HANDLE;

  private:
    struct Loaded {
        PipelineFile file;
        PipelineFile::Content content;
    };
    std::future<Loaded> pending;
    std::future<void> writer;
    void save(QVulkanDeviceFunctions* vk, VkDevice device);
    std::optional<Loaded> loaded;
};
