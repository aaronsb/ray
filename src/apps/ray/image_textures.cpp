// Pack the scene's base-color images into one storage buffer.
#include "ray_renderer.h"
#include <QImage>
#include <QVulkanFunctions>
#include <cstring>

// How solid a surface is at each texel. A mask counts by its alpha if any of
// it is transparent, else by its brightness.
static QImage coverage(const QString& path) {
    const auto mask = QImage(path).convertToFormat(QImage::Format_RGBA8888);
    if (mask.isNull()) return {};
    QImage gray(mask.size(), QImage::Format_Grayscale8), alpha(mask.size(), QImage::Format_Grayscale8);
    bool transparent = false;
    for (int y = 0; y < mask.height(); ++y) {
        const uchar* in = mask.constScanLine(y);
        for (int x = 0; x < mask.width(); ++x, in += 4) {
            gray.scanLine(y)[x] = uchar(qGray(in[0], in[1], in[2]));
            alpha.scanLine(y)[x] = in[3];
            transparent |= in[3] < 255;
        }
    }
    return transparent ? alpha : gray;
}

void RayRenderer::createImageBuffer() {
    // A table of first texel, width and height, then the texels of every
    // image. The top bit of the height marks a mask in the alpha channel.
    // image_texture.glsl reads the same words.
    const auto& paths = m_materials.images();
    // Leave most of the device's memory to the renderer.
    VkPhysicalDeviceMemoryProperties device;
    m_window->vulkanInstance()->functions()->vkGetPhysicalDeviceMemoryProperties(m_window->physicalDevice(), &device);
    VkDeviceSize largest = 0;
    for (uint32_t i = 0; i < device.memoryHeapCount; ++i)
        if (device.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT)
            largest = std::max(largest, device.memoryHeaps[i].size);
    const size_t limit = std::min<VkDeviceSize>(m_window->physicalDeviceProperties()->limits.maxStorageBufferRange,
                                                largest / 4) / sizeof(uint32_t);
    std::vector<uint32_t> words(std::max<size_t>(3*paths.size(), 1));
    for (size_t i = 0; i < paths.size(); ++i) {
        const auto path = QString::fromStdString(paths[i].color), cut = QString::fromStdString(paths[i].mask);
        // Drop the image's own alpha, or scaling would turn clear texels black.
        auto image = QImage(path).convertToFormat(QImage::Format_RGBA8888).convertToFormat(QImage::Format_RGBX8888);
        QImage mask = coverage(cut);
        if (!path.isEmpty() && image.isNull()) qWarning("Cannot read texture %s, using the material color", qPrintable(path));
        if (!cut.isEmpty() && mask.isNull()) qWarning("Cannot read mask %s, leaving the surface whole", qPrintable(cut));
        if (image.isNull()) { // white leaves the material's own color
            image = QImage(1, 1, QImage::Format_RGBX8888);
            image.fill(Qt::white);
        }
        // Color and mask share texels. Keep the detail of the larger one.
        const QSize size = mask.isNull() ? image.size() : image.size().expandedTo(mask.size());
        const size_t reserve = paths.size() - i;
        if (words.size() + size_t(size.width())*size.height() + reserve > limit) {
            qWarning("No room for texture %s, using the material color", qPrintable(path.isEmpty() ? cut : path));
            image = QImage(1, 1, QImage::Format_RGBX8888);
            image.fill(Qt::white);
            mask = {};
        }
        if (!mask.isNull()) {
            auto fit = [&](QImage& from) {
                if (from.size() != size)
                    from = from.scaled(size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation).convertToFormat(from.format());
            };
            fit(image);
            fit(mask);
            for (int y = 0; y < size.height(); ++y)
                for (int x = 0; x < size.width(); ++x)
                    image.scanLine(y)[4*x + 3] = mask.constScanLine(y)[x];
        }
        const size_t first = words.size(), row = image.width();
        words[3*i] = uint32_t(first);
        words[3*i+1] = uint32_t(image.width());
        words[3*i+2] = uint32_t(image.height()) | (mask.isNull() ? 0u : 0x80000000u);
        words.resize(first + row*image.height());
        for (int y = 0; y < image.height(); ++y)
            memcpy(&words[first + y*row], image.constScanLine(y), row*sizeof(uint32_t));
    }

    // Shading reads texels at random, so keep them in device memory.
    VkDevice dev = m_window->device();
    const VkDeviceSize bytes = words.size()*sizeof(uint32_t);
    createBuffer(bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                 VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, m_imageBuffer, m_imageBufferMemory);
    if (paths.empty()) return;
    printf("  Textures:   %zu images (%.1f MB)\n", paths.size(), bytes/1048576.);

    VkBuffer staging;
    VkDeviceMemory memory;
    createBuffer(bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, staging, memory);
    void* data;
    if (m_devFuncs->vkMapMemory(dev, memory, 0, bytes, 0, &data) != VK_SUCCESS) qFatal("Cannot map textures");
    memcpy(data, words.data(), bytes);
    m_devFuncs->vkUnmapMemory(dev, memory);

    VkCommandBufferAllocateInfo allocInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    allocInfo.commandPool = m_window->graphicsCommandPool();
    allocInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    allocInfo.commandBufferCount = 1;
    VkCommandBuffer cmd;
    VkCommandBufferBeginInfo beginInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (m_devFuncs->vkAllocateCommandBuffers(dev, &allocInfo, &cmd) != VK_SUCCESS ||
        m_devFuncs->vkBeginCommandBuffer(cmd, &beginInfo) != VK_SUCCESS)
        qFatal("Cannot upload textures");
    const VkBufferCopy copy{0, 0, bytes};
    m_devFuncs->vkCmdCopyBuffer(cmd, staging, m_imageBuffer, 1, &copy);
    VkMemoryBarrier barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    m_devFuncs->vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                                     0, 1, &barrier, 0, nullptr, 0, nullptr);
    VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &cmd;
    if (m_devFuncs->vkEndCommandBuffer(cmd) != VK_SUCCESS ||
        m_devFuncs->vkQueueSubmit(m_window->graphicsQueue(), 1, &submit, VK_NULL_HANDLE) != VK_SUCCESS ||
        m_devFuncs->vkQueueWaitIdle(m_window->graphicsQueue()) != VK_SUCCESS)
        qFatal("Cannot upload textures");
    m_devFuncs->vkFreeCommandBuffers(dev, m_window->graphicsCommandPool(), 1, &cmd);
    m_devFuncs->vkDestroyBuffer(dev, staging, nullptr);
    m_devFuncs->vkFreeMemory(dev, memory, nullptr);
}
