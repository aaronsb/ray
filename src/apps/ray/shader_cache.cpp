#include "shader_cache.h"
#include "shader_files.h"
#include "shader_timing.h"
#include <algorithm>
#include <cstdio>
#include <utility>

namespace {
bool enabled() {
    static const bool use = qEnvironmentVariable("RAY_PIPELINE_CACHE") != "0";
    return use;
}
const std::shared_future<ShaderCatalog>& catalog() {
    // A later scene may need a module for the first time after an in-place
    // rebuild. Use the bytes that produced this process's cache key.
    static const auto result = std::async(std::launch::async, [dir=shaderFile({}), hash=enabled()] {
        const auto start = shaderTiming::now();
        ShaderCatalog catalog(dir, hash);
        shaderTiming::event("catalog", start);
        return catalog;
    }).share();
    return result;
}
void report(const char* action, qsizetype bytes) {
    if (qEnvironmentVariableIsSet("RAY_LOG_SHADERS"))
        printf("Shaders: cache %s (%lld bytes)\n",action,static_cast<long long>(bytes)), fflush(stdout);
}
}

void ShaderCache::prefetch() {
    catalog();
}

QByteArray ShaderCache::bytecode(const QString& path) {
    return catalog().get().code(QFileInfo(path).fileName());
}

void ShaderCache::begin(const VkPhysicalDeviceProperties& p) {
    if (handle || !enabled()) return;
    PipelineFile::Key key{p.vendorID,p.deviceID,p.driverVersion,{},{}};
    std::copy_n(p.pipelineCacheUUID,key.cache.size(),key.cache.begin());
    pending = std::async(std::launch::async, [key, shaders=catalog()]() mutable {
        key.shaders = shaders.get().sum() + QByteArrayLiteral(RAY_PIPELINE_ABI);
        const auto start = shaderTiming::now();
        PipelineFile file(key);
        Loaded loaded{file,file.read()};
        shaderTiming::event("cache-read", start);
        return loaded;
    });
}

void ShaderCache::open(QVulkanDeviceFunctions* vk, VkDevice device) {
    if (!pending.valid()) return;
    const auto wait = shaderTiming::now();
    loaded.emplace(pending.get());
    shaderTiming::event("cache-wait", wait);
    const auto start = shaderTiming::now();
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
            shaderTiming::event("cache-unavailable", start);
            return report("unavailable",0);
        }
    }
    shaderTiming::event(data.isEmpty() ? "cache-cold" : "cache-restored", start);
    report(data.isEmpty() ? "cold" : "restored",data.size());
    data.clear();
}

// Sessions can terminate the process without running Qt teardown. Persist
// the visible scene immediately, outside the first frame's critical path.
void ShaderCache::checkpoint(QVulkanDeviceFunctions* vk, VkDevice device) {
    if (!handle || saving()) return;
    if (writer.valid()) writer.get();
    writer = std::async(std::launch::async, [this,vk,device] {
        const auto start = shaderTiming::now();
        save(vk,device);
        shaderTiming::event("checkpoint", start);
    });
}

bool ShaderCache::saving() const {
    return writer.valid() && writer.wait_for(std::chrono::seconds(0)) != std::future_status::ready;
}

void ShaderCache::save(QVulkanDeviceFunctions* vk, VkDevice device) {
    // Lazy pipeline creation can grow the internally synchronized cache
    // between reads. Bound retries and never persist a partial snapshot.
    const auto bytes = [&](VkPipelineCache cache) {
        for (int attempt = 0; attempt < 3; ++attempt) {
            size_t size = 0;
            if (vk->vkGetPipelineCacheData(device,cache,&size,nullptr) != VK_SUCCESS ||
                !size || size > size_t(PipelineFile::roomForOld)) break;
            QByteArray data(qsizetype(size),Qt::Uninitialized);
            const auto status = vk->vkGetPipelineCacheData(device,cache,&size,data.data());
            if (status == VK_INCOMPLETE) continue;
            if (status != VK_SUCCESS) break;
            data.resize(qsizetype(size));
            return data;
        }
        return QByteArray{};
    };
    const auto data = bytes(handle);
    if (data.isEmpty()) return report("no snapshot",0);

    // A merge destination needs exclusive host access. Only the writer
    // touches these two handles, even while Ray is drawing its next frame.
    bool joined = false;
    qsizetype size = data.size();
    auto committed = loaded->file.write({data,{},{}}, loaded->content.sum, [&](const QByteArray& other) {
        const auto reopen = [&](const QByteArray& blob, VkPipelineCache& cache) {
            VkPipelineCacheCreateInfo info{VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
            info.initialDataSize = blob.size();
            info.pInitialData = blob.constData();
            return vk->vkCreatePipelineCache(device,&info,nullptr,&cache) == VK_SUCCESS;
        };
        VkPipelineCache local{}, peer{};
        if (!reopen(data,local)) return QByteArray{};
        QByteArray result;
        if (reopen(other,peer)) {
            if (vk->vkMergePipelineCaches(device,local,1,&peer) == VK_SUCCESS)
                result = bytes(local);
            vk->vkDestroyPipelineCache(device,peer,nullptr);
        }
        vk->vkDestroyPipelineCache(device,local,nullptr);
        joined = true;
        size = result.size();
        return result;
    });
    // Peer entries live on disk only. Include them again at the next write.
    loaded->content.sum = joined ? QByteArray{} : committed;
    report(committed.isEmpty() ? "write skipped" : joined ? "merged" : "snapshot",size);
}

void ShaderCache::transferTo(ShaderCache& next) {
    if (!handle) return;
    // The writer captures this. Finish it before moving the snapshot state.
    if (writer.valid()) writer.get();
    next.handle = std::exchange(handle, VK_NULL_HANDLE);
    next.loaded = std::move(loaded);
    if (qEnvironmentVariableIsSet("RAY_LOG_SHADERS"))
        printf("Shaders: cache retained on device\n"), fflush(stdout);
}

void ShaderCache::close(QVulkanDeviceFunctions* vk, VkDevice device) {
    if (!handle) return;
    if (writer.valid()) writer.get();
    else save(vk,device);
    vk->vkDestroyPipelineCache(device,handle,nullptr);
    loaded.reset();
    handle = VK_NULL_HANDLE;
}
