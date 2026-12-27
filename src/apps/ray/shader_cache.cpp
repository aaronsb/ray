#include "shader_cache.h"
#include "shader_files.h"
#include <algorithm>
#include <cstdio>

namespace {
const std::shared_future<QByteArray>& fingerprint() {
    // Warm the OS file cache while the scene and device are being opened.
    static const auto result = std::async(std::launch::async, [dir=shaderFile({})] {
        return PipelineFile::shaderSum(dir) + QByteArrayLiteral(RAY_PIPELINE_ABI);
    }).share();
    return result;
}
bool enabled() { return qEnvironmentVariable("RAY_PIPELINE_CACHE") != "0"; }
void report(const char* action, qsizetype bytes) {
    if (qEnvironmentVariableIsSet("RAY_LOG_SHADERS"))
        printf("Shaders: cache %s (%lld bytes)\n",action,static_cast<long long>(bytes)), fflush(stdout);
}
}

void ShaderCache::prefetch() {
    if (enabled()) fingerprint();
}

void ShaderCache::begin(const VkPhysicalDeviceProperties& p) {
    if (!enabled()) return;
    PipelineFile::Key key{p.vendorID,p.deviceID,p.driverVersion,{},{}};
    std::copy_n(p.pipelineCacheUUID,key.cache.size(),key.cache.begin());
    pending = std::async(std::launch::async, [key, shader=fingerprint()]() mutable {
        key.shaders = shader.get();
        PipelineFile file(key);
        return Loaded{file,file.read()};
    });
}

void ShaderCache::open(QVulkanDeviceFunctions* vk, VkDevice device) {
    if (!pending.valid()) return;
    loaded.emplace(pending.get());
    auto& data = loaded->content.data;
    VkPipelineCacheCreateInfo info{VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
    info.initialDataSize = data.size();
    info.pInitialData = data.isEmpty() ? nullptr : data.constData();
    if (vk->vkCreatePipelineCache(device,&info,nullptr,&handle) != VK_SUCCESS) {
        info.initialDataSize = 0;
        info.pInitialData = nullptr;
        data.clear();
        if (vk->vkCreatePipelineCache(device,&info,nullptr,&handle) != VK_SUCCESS) {
            handle = VK_NULL_HANDLE;
            loaded.reset();
            return report("unavailable",0);
        }
    }
    report(data.isEmpty() ? "cold" : "restored",data.size());
    data.clear();
}

// Sessions can terminate the process without running Qt teardown. Persist
// the visible scene immediately, outside the first frame's critical path.
void ShaderCache::checkpoint(QVulkanDeviceFunctions* vk, VkDevice device) {
    if (!handle || saving()) return;
    if (writer.valid()) writer.get();
    writer = std::async(std::launch::async, [this,vk,device] { save(vk,device); });
}

bool ShaderCache::saving() const {
    return writer.valid() && writer.wait_for(std::chrono::seconds(0)) != std::future_status::ready;
}

void ShaderCache::save(QVulkanDeviceFunctions* vk, VkDevice device) {
    // All compiler workers have joined. No pipeline creation can race this snapshot.
    const auto bytes = [&](VkPipelineCache cache) {
        size_t size = 0;
        if (vk->vkGetPipelineCacheData(device,cache,&size,nullptr) != VK_SUCCESS ||
            !size || size > size_t(PipelineFile::roomForOld)) return QByteArray{};
        QByteArray data(qsizetype(size),Qt::Uninitialized);
        if (vk->vkGetPipelineCacheData(device,cache,&size,data.data()) != VK_SUCCESS) return QByteArray{};
        data.resize(qsizetype(size));
        return data;
    };
    const auto data = bytes(handle);
    if (!data.isEmpty()) {
        loaded->content.sum = loaded->file.write({data,{},{}}, loaded->content.sum, [&](const QByteArray& other) {
            VkPipelineCacheCreateInfo info{VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
            info.initialDataSize = other.size();
            info.pInitialData = other.constData();
            VkPipelineCache extra{};
            if (vk->vkCreatePipelineCache(device,&info,nullptr,&extra) != VK_SUCCESS) return other;
            const auto merged = vk->vkMergePipelineCaches(device,handle,1,&extra) == VK_SUCCESS ? bytes(handle) : QByteArray{};
            vk->vkDestroyPipelineCache(device,extra,nullptr);
            return merged.isEmpty() ? other : merged;
        });
        report(loaded->content.sum.isEmpty() ? "write skipped" : "snapshot",data.size());
    } else report("no snapshot",0);
}

void ShaderCache::close(QVulkanDeviceFunctions* vk, VkDevice device) {
    if (!handle) return;
    if (writer.valid()) writer.get();
    else save(vk,device);
    vk->vkDestroyPipelineCache(device,handle,nullptr);
    loaded.reset();
    handle = VK_NULL_HANDLE;
}
