// The scene's pictures: read, given mip levels, compressed and sent.
#include "ray_renderer.h"
#include "distant_report.h"
#include <QImage>
#include <QScopeGuard>
#include <QVulkanFunctions>
#include <array>
#include <cmath>
#include <cstring>
#include <map>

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

// Colors in linear light. OBJ images follow a plain power of 2.2.
static texture::Plane linearColors(const QImage& image, bool srgb = false) {
    static const auto curve = [] {
        std::array<float, 256> c;
        for (int i = 0; i < 256; ++i) c[i] = std::pow(i / 255.f, 2.2f);
        return c;
    }();
    static const auto standard = [] {
        std::array<float, 256> c;
        for (int i = 0; i < 256; ++i) {
            const float v = i / 255.f;
            c[i] = v <= .04045f ? v / 12.92f : std::pow((v + .055f) / 1.055f, 2.4f);
        }
        return c;
    }();
    const auto& decode = srgb ? standard : curve;
    texture::Plane plane(image.width(), image.height(), 3);
    for (int y = 0; y < plane.height; ++y) {
        const uchar* in = image.constScanLine(y);
        for (int x = 0; x < plane.width; ++x)
            for (int k = 0; k < 3; ++k) plane.at(x, y)[k] = decode[in[4*x + k]];
    }
    return plane;
}

static texture::Plane shares(const QImage& gray) {
    texture::Plane plane(gray.width(), gray.height(), 1);
    for (int y = 0; y < plane.height; ++y)
        for (int x = 0; x < plane.width; ++x) *plane.at(x, y) = gray.constScanLine(y)[x] / 255.f;
    return plane;
}

void RayRenderer::createImageBuffer() {
    // The buffer tells which pictures a material uses. The pictures themselves
    // are sampled images, a third of the size they had as plain texels.
    const auto& paths = m_materials.images();
    auto* functions = m_window->vulkanInstance()->functions();
    // Leave most of the device's memory to the renderer.
    VkPhysicalDeviceMemoryProperties device;
    functions->vkGetPhysicalDeviceMemoryProperties(m_window->physicalDevice(), &device);
    VkDeviceSize largest = 0;
    for (uint32_t i = 0; i < device.memoryHeapCount; ++i)
        if (device.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT)
            largest = std::max(largest, device.memoryHeaps[i].size);
    VkPhysicalDeviceFeatures features;
    functions->vkGetPhysicalDeviceFeatures(m_window->physicalDevice(), &features);
    if (!features.textureCompressionBC && (!paths.empty() || m_distant)) qWarning("This device reads no compressed pictures, using the material colors");
    const size_t limit = largest / 4;
    const bool compressed = features.textureCompressionBC && limit;

    // All shaders name the array, and it needs an entry. Every device reads this one.
    std::vector<texture::Compressed> pictures{{texture::Kind::Plain, 1, 1, {{255, 255, 255, 255}}}};
    const auto& limits = m_window->physicalDeviceProperties()->limits;
    // The last limit counts the other bindings too, fewer than 64.
    const size_t most = std::min({limits.maxPerStageDescriptorSampledImages, limits.maxDescriptorSetSampledImages, std::max(65u, limits.maxPerStageResources) - 64});
    size_t bytes = 0;
    // Returns 0, the white one, if the device cannot take the picture.
    const auto keep = [&](texture::Compressed picture, const QString& name) {
        if (uint32_t(std::max(picture.width, picture.height)) > limits.maxImageDimension2D) {
            qWarning("Texture %s is wider or higher than the %u texels this device allows, using the material color", qPrintable(name), limits.maxImageDimension2D);
            return 0u;
        }
        if (bytes + picture.bytes() > limit || pictures.size() >= most) {
            if (limit) qWarning("No room for texture %s, using the material color", qPrintable(name));
            return 0u;
        }
        bytes += picture.bytes();
        pictures.push_back(std::move(picture));
        return uint32_t(pictures.size() - 1);
    };

    // Linear data stays out of the colour decoder. Store tangent X and Y
    // as two BC4 planes and reconstruct positive Z after filtering.
    auto channel = [&](const QImage& pixels, const QString& name, int component) {
        texture::Plane plane(pixels.width(), pixels.height(), 1);
        for (int y = 0; y < plane.height; ++y)
            for (int x = 0; x < plane.width; ++x)
                *plane.at(x,y) = pixels.constScanLine(y)[4*x + component] / 255.f;
        return keep(texture::compress(texture::levels(std::move(plane), {}), texture::Kind::Value), name);
    };
    // std430 in image_texture.glsl
    struct PictureUse {
        uint32_t color, mask, normalX, normalY, roughness, height, occlusion;
        float relief;
    };
    static_assert(sizeof(PictureUse) == 32);
    std::vector<PictureUse> uses(std::max<size_t>(paths.size(), 1));
    for (size_t i = 0; i < paths.size(); ++i) {
        auto& use = uses[i];
        use.relief = paths[i].relief;
        if (!compressed) continue;
        const auto read = [&](const std::string& file, uint32_t& index, uint32_t* second = nullptr) {
            if (file.empty()) return;
            const auto name = QString::fromStdString(file);
            const auto pixels = QImage(name).convertToFormat(QImage::Format_RGBA8888);
            if (pixels.isNull()) {
                qWarning("Cannot read data map %s, skipping channel", qPrintable(name));
                return;
            }
            index = channel(pixels, name, 0);
            if (second && index) *second = channel(pixels, name, 1);
        };
        read(paths[i].normal, use.normalX, &use.normalY);
        read(paths[i].roughness, use.roughness);
        read(paths[i].height, use.height);
        read(paths[i].occlusion, use.occlusion);
        const auto path = QString::fromStdString(paths[i].color), cut = QString::fromStdString(paths[i].mask);
        // Drop the image's own alpha, or scaling would turn clear texels black.
        const auto image = path.isEmpty() ? QImage{} : QImage(path).convertToFormat(QImage::Format_RGBA8888).convertToFormat(QImage::Format_RGBX8888);
        const QImage mask = cut.isEmpty() ? QImage{} : coverage(cut);
        if (!path.isEmpty() && image.isNull()) qWarning("Cannot read texture %s, using the material color", qPrintable(path));
        if (!cut.isEmpty() && mask.isNull()) qWarning("Cannot read mask %s, leaving the surface whole", qPrintable(cut));
        if (!mask.isNull())
            uses[i].mask = keep(texture::compress({shares(mask)}, texture::Kind::Value), cut);
        if (image.isNull()) continue;
        // What is cut away does not color the mip levels.
        texture::Plane weight;
        if (!mask.isNull())
            weight = shares(mask.scaled(image.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation).convertToFormat(QImage::Format_Grayscale8));
        uses[i].color = keep(texture::compress(texture::levels(linearColors(image, use.relief >= 0), std::move(weight)), texture::Kind::Color), path);
        if (use.relief >= 0 && qEnvironmentVariableIsSet("RAY_LOG_FINISH"))
            qInfo("dielectric %s %dx%d albedo=%u normal=%u,%u roughness=%u height=%u occlusion=%u",
                  qPrintable(path), image.width(), image.height(), use.color, use.normalX, use.normalY,
                  use.roughness, use.height, use.occlusion);
    }
    std::vector<distant::Surface> around;
    std::map<QString, distant::Surface> kept; // bodies may share a picture
    const auto& bodies = distantBodies();
    QSet<QString> sampled;
    for (size_t i : distant::reportOrder(bodies))
        sampled.insert(QString::fromStdString(bodies[i].picture));
    for (const auto& body : bodies) {
        const auto path = QString::fromStdString(body.picture);
        const auto [at, first] = kept.try_emplace(path);
        if (first && !path.isEmpty() && compressed) {
            const auto image = QImage(path).convertToFormat(QImage::Format_RGBA8888);
            if (image.isNull()) qWarning("Cannot read %s, using a plain color", qPrintable(path));
            else {
                auto& map = at->second;
                map.color = keep(texture::compress(texture::levels(linearColors(image), {}), texture::Kind::Color), path);
                if (map.color && sampled.contains(path)) map.identify(image);
                // Only tagged maps use linear height in alpha. Keep scalar
                // mip levels independent of the sRGB colour compression.
                const float range = image.text("radiusHeightRange").toFloat();
                if (map.color && range > 0 && range <= 1) {
                    texture::Plane relief(image.width(), image.height(), 1);
                    for (int y = 0; y < image.height(); ++y) {
                        const auto* row = image.constScanLine(y);
                        for (int x = 0; x < image.width(); ++x) *relief.at(x,y) = row[4*x + 3] / 255.f;
                    }
                    map.relief = keep(texture::compress(texture::levels(std::move(relief), {}), texture::Kind::Value), path);
                    if (map.relief) map.range = range;
                }
            }
        }
        around.push_back(at->second);
    }
    // Give all existing colour and relief maps first claim on the budget.
    // A sheet is an independent linear scalar, even when its file is RGB.
    std::map<std::pair<QString,bool>, distant::Surface::SheetMap> sheets;
    const auto scalarMap = [&](const std::string& file, bool depth16) {
        const auto path = QString::fromStdString(file);
        const auto [at, first] = sheets.try_emplace(std::make_pair(path, depth16));
        if (first) {
            if (depth16) {
                VkFormatProperties properties;
                functions->vkGetPhysicalDeviceFormatProperties(m_window->physicalDevice(), VK_FORMAT_R16_UNORM, &properties);
                constexpr auto required = VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT |
                                          VK_FORMAT_FEATURE_TRANSFER_DST_BIT;
                if ((properties.optimalTilingFeatures & required) != required) {
                    qWarning("Cannot sample filtered R16 on this device, omitting sheet %s", qPrintable(path));
                    return at->second;
                }
            }
            const auto image = QImage(path).convertToFormat(QImage::Format_RGBA8888);
            if (image.isNull()) {
                qWarning("Cannot read %s, omitting this sheet map", qPrintable(path));
                return at->second;
            }
            const auto index = keep(texture::sheetMap(image.width(), image.height(), image.constBits(), image.bytesPerLine(), depth16), path);
            if (index) {
                distant::Surface map;
                map.identify(image);
                at->second = {index, map.width, map.height, map.digest};
            }
        }
        return at->second;
    };
    // Reserve all base maps before spending any slots on close detail.
    for (size_t i = 0; i < bodies.size() && limit; ++i)
        if (const auto& sheet = bodies[i].sheet; sheet && (compressed || sheet->depth16))
            around[i].sheet = scalarMap(sheet->picture, sheet->depth16);
    for (size_t i = 0; i < bodies.size() && compressed; ++i)
        if (around[i].sheet.texture && bodies[i].sheet->repeats)
            around[i].detail = scalarMap(bodies[i].sheet->detail, false);
    if (m_distant) createDistantBuffer(std::move(around));
    // A different number of distant colour and relief maps should not force
    // every pass through the driver compiler again. Group small sky layouts
    // within the device limit. Keep large and standalone layouts exact.
    const size_t minimum = m_distant ? std::min<size_t>(16, most) : 1;
    // A preview owns two private descriptors. Most layouts already have
    // these white aliases. Never displace a picture supplied at scene load.
    const bool focus = std::any_of(bodies.begin(),bodies.end(),[](const auto& b) { return b.focus > 0; });
    m_sheetBudget = limit - bytes;
    const size_t wanted = focus ? std::min(most,pictures.size()+2) : pictures.size();
    m_pictureSlots = uint32_t(std::max(minimum,wanted));
    if (qEnvironmentVariableIsSet("RAY_LOG_SHADERS"))
        printf("Shaders: picture descriptors %zu of %u\n", pictures.size(), m_pictureSlots);
    uploadPictures(pictures);

    const VkDeviceSize table = uses.size()*sizeof(uses[0]);
    createBuffer(table, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, m_imageBuffer, m_imageBufferMemory);
    void* data;
    if (m_devFuncs->vkMapMemory(m_window->device(), m_imageBufferMemory, 0, table, 0, &data) != VK_SUCCESS) qFatal("Cannot map textures");
    memcpy(data, uses.data(), table);
    m_devFuncs->vkUnmapMemory(m_window->device(), m_imageBufferMemory);
    if (pictures.size() > 1) printf("  Textures:   %zu pictures (%.1f MB)\n", pictures.size() - 1, bytes/1048576.);
}

static VkFormat formatOf(texture::Kind kind) {
    switch (kind) {
        case texture::Kind::Color: return VK_FORMAT_BC7_SRGB_BLOCK;
        case texture::Kind::Value: return VK_FORMAT_BC4_UNORM_BLOCK;
        case texture::Kind::Value16: return VK_FORMAT_R16_UNORM;
        case texture::Kind::Plain: return VK_FORMAT_R8G8B8A8_UNORM;
    }
    return VK_FORMAT_UNDEFINED;
}

void RayRenderer::uploadImages(const std::vector<texture::Compressed>& pictures, Pictures& target) {
    VkDevice dev = m_window->device();
    const auto check = [](VkResult result) { if (result != VK_SUCCESS) throw result; };
    // Many pictures share a piece of memory, since a device allows few pieces.
    constexpr VkDeviceSize piece = 256 << 20;
    std::vector<VkMemoryRequirements> needs;
    for (const auto& p : pictures) {
        VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        info.imageType = VK_IMAGE_TYPE_2D;
        info.format = formatOf(p.kind);
        info.extent = {uint32_t(p.width), uint32_t(p.height), 1};
        info.mipLevels = uint32_t(p.level.size());
        info.arrayLayers = 1;
        info.samples = VK_SAMPLE_COUNT_1_BIT;
        info.tiling = VK_IMAGE_TILING_OPTIMAL;
        info.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        VkImage image;
        check(m_devFuncs->vkCreateImage(dev, &info, nullptr, &image));
        target.images.push_back({image, VK_NULL_HANDLE});
        target.bytes += p.bytes();
        m_devFuncs->vkGetImageMemoryRequirements(dev, image, &needs.emplace_back());
    }
    for (size_t first = 0; first < pictures.size();) {
        VkDeviceSize size = 0, sent = 0;
        uint32_t types = UINT32_MAX;
        size_t end = first;
        std::vector<VkDeviceSize> place;
        for (; end < pictures.size(); ++end) {
            const auto& need = needs[end];
            const VkDeviceSize at = (size + need.alignment - 1) / need.alignment * need.alignment;
            if (end > first && (at + need.size > piece || !(types & need.memoryTypeBits))) break;
            place.push_back(at);
            size = at + need.size;
            types &= need.memoryTypeBits;
            sent += (pictures[end].bytes() + 15) & ~VkDeviceSize(15);
        }
        VkMemoryAllocateInfo alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        alloc.allocationSize = size;
        alloc.memoryTypeIndex = findMemoryType(types, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        VkDeviceMemory allocation;
        check(m_devFuncs->vkAllocateMemory(dev, &alloc, nullptr, &allocation));
        target.memory.push_back(allocation);

        VkBuffer staging;
        VkDeviceMemory memory;
        if (!tryBuffer(sent, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                       VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, staging, memory))
            throw VK_ERROR_OUT_OF_DEVICE_MEMORY;
        const auto release = qScopeGuard([&] {
            m_devFuncs->vkDestroyBuffer(dev, staging, nullptr);
            m_devFuncs->vkFreeMemory(dev, memory, nullptr);
        });
        void* data;
        check(m_devFuncs->vkMapMemory(dev, memory, 0, sent, 0, &data));
        VkCommandBufferAllocateInfo allocInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        allocInfo.commandPool = m_window->graphicsCommandPool();
        allocInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        allocInfo.commandBufferCount = 1;
        VkCommandBuffer cmd;
        VkCommandBufferBeginInfo beginInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        check(m_devFuncs->vkAllocateCommandBuffers(dev, &allocInfo, &cmd));
        const auto freeCommand = qScopeGuard([&] {
            m_devFuncs->vkFreeCommandBuffers(dev, m_window->graphicsCommandPool(), 1, &cmd);
        });
        check(m_devFuncs->vkBeginCommandBuffer(cmd, &beginInfo));
        const auto turn = [&](VkImageLayout from, VkImageLayout to, VkAccessFlags before, VkAccessFlags after, VkPipelineStageFlags last, VkPipelineStageFlags next) {
            std::vector<VkImageMemoryBarrier> barriers;
            for (size_t i = first; i < end; ++i) {
                VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
                b.srcAccessMask = before;
                b.dstAccessMask = after;
                b.oldLayout = from;
                b.newLayout = to;
                b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                b.image = target.images[i].image;
                b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, VK_REMAINING_MIP_LEVELS, 0, 1};
                barriers.push_back(b);
            }
            m_devFuncs->vkCmdPipelineBarrier(cmd, last, next, 0, 0, nullptr, 0, nullptr, uint32_t(barriers.size()), barriers.data());
        };
        for (size_t i = first; i < end; ++i) check(m_devFuncs->vkBindImageMemory(dev, target.images[i].image, target.memory.back(), place[i - first]));
        turn(VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, VK_ACCESS_TRANSFER_WRITE_BIT,
             VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
        VkDeviceSize at = 0;
        for (size_t i = first; i < end; ++i) {
            std::vector<VkBufferImageCopy> copies;
            for (uint32_t l = 0; l < pictures[i].level.size(); ++l) {
                const auto& level = pictures[i].level[l];
                memcpy(static_cast<char*>(data) + at, level.data(), level.size());
                VkBufferImageCopy copy{};
                copy.bufferOffset = at;
                copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, l, 0, 1};
                copy.imageExtent = {uint32_t(std::max(1, pictures[i].width >> l)), uint32_t(std::max(1, pictures[i].height >> l)), 1};
                copies.push_back(copy);
                at += level.size();
            }
            at = (at + 15) & ~VkDeviceSize(15); // the next one may have larger blocks
            m_devFuncs->vkCmdCopyBufferToImage(cmd, staging, target.images[i].image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, uint32_t(copies.size()), copies.data());
        }
        turn(VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
             VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
        m_devFuncs->vkUnmapMemory(dev, memory);
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        submit.commandBufferCount = 1;
        submit.pCommandBuffers = &cmd;
        check(m_devFuncs->vkEndCommandBuffer(cmd));
        check(m_devFuncs->vkQueueSubmit(m_window->graphicsQueue(), 1, &submit, VK_NULL_HANDLE));
        check(m_devFuncs->vkQueueWaitIdle(m_window->graphicsQueue()));
        first = end;
    }
    for (size_t i = 0; i < pictures.size(); ++i) {
        VkImageViewCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        info.image = target.images[i].image;
        info.viewType = VK_IMAGE_VIEW_TYPE_2D;
        info.format = formatOf(pictures[i].kind);
        info.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, VK_REMAINING_MIP_LEVELS, 0, 1};
        VkImageView view;
        check(m_devFuncs->vkCreateImageView(dev, &info, nullptr, &view));
        target.images[i].view = view;
    }
}

void RayRenderer::uploadPictures(const std::vector<texture::Compressed>& pictures) {
    try {
        uploadImages(pictures,m_pictures);
    } catch (VkResult result) {
        qFatal("Cannot upload textures: %d",int(result));
    }
    VkPhysicalDeviceFeatures features;
    m_window->vulkanInstance()->functions()->vkGetPhysicalDeviceFeatures(m_window->physicalDevice(), &features);
    VkSamplerCreateInfo sampler{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    sampler.magFilter = sampler.minFilter = VK_FILTER_LINEAR;
    sampler.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    sampler.addressModeU = sampler.addressModeV = sampler.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    // A wall at a flat angle is seen in long thin pieces.
    sampler.anisotropyEnable = features.samplerAnisotropy;
    sampler.maxAnisotropy = std::min(8.f, m_window->physicalDeviceProperties()->limits.maxSamplerAnisotropy);
    sampler.maxLod = VK_LOD_CLAMP_NONE;
    if (m_devFuncs->vkCreateSampler(m_window->device(), &sampler, nullptr, &m_pictureSampler) != VK_SUCCESS)
        qFatal("Cannot create picture sampler");
}

void RayRenderer::bindPictures() {
    std::vector<VkDescriptorImageInfo> views;
    for (const auto& p : m_pictures.images) views.push_back({VK_NULL_HANDLE, p.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL});
    // Bind every slot without allocating or owning another image.
    views.resize(m_pictureSlots, views.front());
    for (size_t i = 0; i < m_sheetPictures.size(); ++i)
        if (!m_sheetPictures[i].images.empty())
            views[m_pictures.images.size()+i].imageView = m_sheetPictures[i].images[0].view;
    const VkDescriptorImageInfo sampler{m_pictureSampler, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED};
    VkWriteDescriptorSet writes[2]{};
    for (auto& w : writes) {
        w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w.dstSet = m_descriptorSet;
    }
    writes[0].dstBinding = 36;
    writes[0].descriptorCount = uint32_t(views.size());
    writes[0].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
    writes[0].pImageInfo = views.data();
    writes[1].dstBinding = 37;
    writes[1].descriptorCount = 1;
    writes[1].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER;
    writes[1].pImageInfo = &sampler;
    m_devFuncs->vkUpdateDescriptorSets(m_window->device(), 2, writes, 0, nullptr);
}

void RayRenderer::releaseImages(Pictures& pictures) {
    VkDevice dev = m_window->device();
    for (const auto& p : pictures.images) {
        m_devFuncs->vkDestroyImageView(dev, p.view, nullptr);
        m_devFuncs->vkDestroyImage(dev, p.image, nullptr);
    }
    for (auto memory : pictures.memory) m_devFuncs->vkFreeMemory(dev, memory, nullptr);
    pictures = {};
}

void RayRenderer::destroyPictures() {
    releaseImages(m_pictures);
    for (auto& images : m_sheetPictures) releaseImages(images);
    if (m_pictureSampler) m_devFuncs->vkDestroySampler(m_window->device(), m_pictureSampler, nullptr);
    m_pictureSampler = VK_NULL_HANDLE;
}

// Called after the final camera check and before binding this frame's
// descriptors. The ordinary upload waits for the graphics queue, including
// any earlier users of these slots. A failed upload leaves both maps alone.
bool RayRenderer::replaceSheet(const EpochSheet& sheet, distant::Surface& map) {
    auto base = sheet.base.info, detail = sheet.detail.info;
    if (!sheet.base.upload.empty() || !sheet.detail.upload.empty()) {
        const std::array maps{&sheet.base,&sheet.detail};
        const auto first = m_pictures.images.size();
        auto* functions = m_window->vulkanInstance()->functions();
        const auto device = m_window->physicalDevice();
        VkPhysicalDeviceFeatures features;
        functions->vkGetPhysicalDeviceFeatures(device,&features);
        const auto side = m_window->physicalDeviceProperties()->limits.maxImageDimension2D;
        // Count peak residency. Both old images stay bound until all
        // replacements are ready, even if only one map is changing.
        size_t budget = m_sheetBudget;
        for (const auto& batch : m_sheetPictures) {
            if (batch.bytes > budget) return false;
            budget -= batch.bytes;
        }
        for (size_t i = 0; i < maps.size(); ++i) {
            if (maps[i]->upload.empty()) continue;
            const auto& image = maps[i]->upload.front();
            if (first+i >= m_pictureSlots || image.bytes() > budget ||
                uint32_t(std::max(image.width,image.height)) > side ||
                (image.kind == texture::Kind::Value && !features.textureCompressionBC)) return false;
            VkFormatProperties properties;
            functions->vkGetPhysicalDeviceFormatProperties(device,formatOf(image.kind),&properties);
            constexpr auto required = VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT |
                                      VK_FORMAT_FEATURE_TRANSFER_DST_BIT;
            if ((properties.optimalTilingFeatures & required) != required) return false;
            budget -= image.bytes();
            (i ? detail : base).texture = uint32_t(first+i);
        }
        std::array<Pictures,2> fresh;
        const auto cleanup = qScopeGuard([&] { for (auto& batch : fresh) releaseImages(batch); });
        try {
            for (size_t i = 0; i < maps.size(); ++i)
                if (!maps[i]->upload.empty()) uploadImages(maps[i]->upload,fresh[i]);
        } catch (VkResult error) {
            qWarning("Cannot upload a focus sheet (%d)",int(error));
            return false;
        }
        if (m_pendingEpoch->deadline.hasExpired()) return false;
        for (size_t i = 0; i < maps.size(); ++i)
            if (!fresh[i].images.empty()) std::swap(m_sheetPictures[i],fresh[i]);
        bindPictures();
    }
    map.sheet = base;
    map.detail = detail;
    return true;
}
