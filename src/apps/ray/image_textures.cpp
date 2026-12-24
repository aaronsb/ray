// The scene's pictures: read, given smaller copies, compressed and sent.
#include "ray_renderer.h"
#include <QFile>
#include <QImage>
#include <QVulkanFunctions>
#include <array>
#include <cmath>
#include <cstring>
#include <map>
#include <optional>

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

// Colors in linear light by this curve.
static texture::Plane colors(const QImage& image, const std::array<float, 256>& curve) {
    texture::Plane plane(image.width(), image.height(), 3);
    for (int y = 0; y < plane.height; ++y) {
        const uchar* in = image.constScanLine(y);
        for (int x = 0; x < plane.width; ++x)
            for (int k = 0; k < 3; ++k) plane.at(x, y)[k] = curve[in[4*x + k]];
    }
    return plane;
}

// OBJ images follow a plain power of 2.2.
static texture::Plane linearColors(const QImage& image) {
    static const auto curve = [] {
        std::array<float, 256> c;
        for (int i = 0; i < 256; ++i) c[i] = std::pow(i / 255.f, 2.2f);
        return c;
    }();
    return colors(image, curve);
}

// Texture sets are sRGB.
static texture::Plane setColors(const QImage& image) {
    static const auto curve = [] {
        std::array<float, 256> c;
        for (int i = 0; i < 256; ++i) c[i] = texture::fromSRGB(i / 255.f);
        return c;
    }();
    return colors(image, curve);
}

static texture::Plane shares(const QImage& gray) {
    texture::Plane plane(gray.width(), gray.height(), 1);
    for (int y = 0; y < plane.height; ++y)
        for (int x = 0; x < plane.width; ++x) *plane.at(x, y) = gray.constScanLine(y)[x] / 255.f;
    return plane;
}

static texture::Plane heightsOf(const QImage& image) {
    texture::Plane plane(image.width(), image.height(), 1);
    for (int y = 0; y < plane.height; ++y) {
        const auto* in = reinterpret_cast<const quint16*>(image.constScanLine(y));
        for (int x = 0; x < plane.width; ++x) *plane.at(x, y) = in[x] / 65535.f;
    }
    return plane;
}

// Colors for pieces: lines of a number, two places and three linear values.
static std::vector<std::array<float, 3>> readPalette(const QString& path) {
    std::vector<std::array<float, 3>> colors;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) return colors;
    while (!file.atEnd()) {
        const auto cell = file.readLine().trimmed().split(',');
        bool ok[3]{};
        if (cell.size() < 6) continue;
        const std::array<float, 3> c{cell[3].toFloat(&ok[0]), cell[4].toFloat(&ok[1]), cell[5].toFloat(&ok[2])};
        if (ok[0] && ok[1] && ok[2]) colors.push_back(c); // not the head
    }
    return colors;
}

void RayRenderer::createImageBuffer() {
    // The buffer tells which pictures a material uses. The pictures themselves
    // are sampled images, a third of the size they had as plain texels.
    const auto& paths = m_materials.images();
    const auto& sets = m_materials.surfaces();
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
    if (!features.textureCompressionBC && !(paths.empty() && sets.empty())) qWarning("This device reads no compressed pictures, using the material colors");
    const size_t limit = features.textureCompressionBC ? largest / 4 : 0;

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

    // Matches image_texture.glsl.
    struct PictureUse {
        uint32_t color = 0, mask = 0, through = 0;
        float perMeter = 1, tint[3] = {1, 1, 1};
        uint32_t normal = 0, squares = 0, rest = 0;
        float allNormal[2] = {}, allSquares[3] = {};
        uint32_t pieces = 0, palette = 0, colors = 0;
        float bed = -1, pieceSize = 1;
        uint32_t spare = 0;
    };
    static_assert(sizeof(PictureUse) == 84);
    std::vector<PictureUse> uses(paths.size() + sets.size() + 1);
    for (size_t i = 0; i < paths.size() && limit; ++i) {
        const auto path = QString::fromStdString(paths[i].color), cut = QString::fromStdString(paths[i].mask);
        // Drop the image's own alpha, or scaling would turn clear texels black.
        const auto image = QImage(path).convertToFormat(QImage::Format_RGBA8888).convertToFormat(QImage::Format_RGBX8888);
        const QImage mask = coverage(cut);
        if (!path.isEmpty() && image.isNull()) qWarning("Cannot read texture %s, using the material color", qPrintable(path));
        if (!cut.isEmpty() && mask.isNull()) qWarning("Cannot read mask %s, leaving the surface whole", qPrintable(cut));
        if (!mask.isNull())
            uses[i].mask = keep(texture::compress({shares(mask)}, texture::Kind::Value), cut);
        if (image.isNull()) continue;
        // What is cut away does not color the smaller copies.
        texture::Plane weight;
        if (!mask.isNull())
            weight = shares(mask.scaled(image.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation).convertToFormat(QImage::Format_Grayscale8));
        uses[i].color = keep(texture::compress(texture::levels(linearColors(image), std::move(weight)), texture::Kind::Color), path);
    }
    // Materials may share the files of a set.
    std::map<std::string, std::pair<uint32_t, std::array<float, 3>>> known;
    std::map<std::pair<std::string, float>, std::optional<PictureUse>> reliefs;
    std::map<std::string, std::optional<PictureUse>> numbered;
    m_surfaceColors.assign(sets.size(), {.8f, .8f, .8f});
    for (size_t i = 0; i < sets.size(); ++i) {
        auto& use = uses[paths.size() + i];
        const auto [it, fresh] = known.try_emplace(sets[i].path + (sets[i].through ? "|" : std::to_string(sets[i].depth / sets[i].repeat)), 0u, sets[i].mean);
        auto& [color, mean] = it->second;
        if (fresh && limit) {
            const auto name = QString::fromStdString(sets[i].file(sets[i].through ? "through" : "color"));
            const auto image = QImage(name).convertToFormat(QImage::Format_RGBX8888);
            if (image.isNull()) qWarning("Cannot read texture %s, using the material color", qPrintable(name));
            else {
                // Fourth, how much light from all around reaches the place.
                const auto colors = setColors(image);
                texture::Plane open, four(colors.width, colors.height, 4);
                const auto height = QImage(QString::fromStdString(sets[i].file("height"))).convertToFormat(QImage::Format_Grayscale16);
                if (!sets[i].through && height.size() == image.size()) open = texture::openness(heightsOf(height), sets[i].depth, sets[i].repeat);
                for (size_t t = 0; t < size_t(four.width)*four.height; ++t) {
                    for (int k = 0; k < 3; ++k) four.data[4*t + k] = colors.data[3*t + k];
                    four.data[4*t + 3] = open.data.empty() ? 1.f : open.data[t];
                }
                const auto levels = texture::levels(std::move(four));
                color = keep(texture::compress(levels, texture::Kind::Color), name);
                for (int k = 0; k < 3; ++k) mean[k] = std::max(levels.back().data[k], 1e-3f);
            }
        }
        m_surfaceColors[i] = mean;
        use.color = color;
        use.perMeter = 1 / sets[i].repeat;
        if (sets[i].through) {
            // The parts that let nothing through are of the material itself.
            use.through = 1;
            m_surfaceColors[i] = {.08f, .08f, .08f};
            if (!sets[i].files.empty() && !sets[i].files.count("solid")) continue; // it has none
            const auto name = QString::fromStdString(sets[i].file("solid"));
            const QImage solid = QImage(name).convertToFormat(QImage::Format_Grayscale8);
            if (solid.isNull()) qWarning("Cannot read texture %s, leaving out the solid parts of the pane", qPrintable(name));
            else use.mask = keep(texture::compress(texture::levels(shares(solid)), texture::Kind::Value), name);
            continue;
        }
        for (int k = 0; k < 3 && color; ++k) use.tint[k] = 1 / mean[k];

        if (sets[i].files.count("block")) {
            auto& own = numbered[sets[i].path];
            if (!own && limit) {
                own.emplace();
                const auto name = QString::fromStdString(sets[i].file("block"));
                const auto map = QImage(name).convertToFormat(QImage::Format_Grayscale8);
                const auto colors = readPalette(QString::fromStdString(sets[i].file("palette")));
                if (map.isNull() || colors.empty()) qWarning("Cannot read %s and its palette, leaving all pieces alike", qPrintable(name));
                else {
                    std::vector<uint8_t> number;
                    for (int y = 0; y < map.height(); ++y) number.insert(number.end(), map.constScanLine(y), map.constScanLine(y) + map.width());
                    auto found = texture::pieces(number, map.width(), map.height());
                    own->bed = found.bed;
                    own->pieceSize = found.size;
                    own->colors = uint32_t(colors.size());
                    own->palette = keep(texture::palette(colors), name);
                    own->pieces = own->palette ? keep(std::move(found.map), name) : 0;
                }
            }
            if (own) {
                use.pieces = own->pieces; use.palette = own->palette; use.colors = own->colors;
                use.bed = own->bed; use.pieceSize = own->pieceSize;
            }
        }

        // Slopes depend on how large the set is made.
        auto& raised = reliefs[{sets[i].path, sets[i].depth / sets[i].repeat}];
        if (!raised && limit) {
            raised.emplace();
            const auto read = [&](const char* map, QImage::Format format) {
                const auto name = QString::fromStdString(sets[i].file(map));
                const auto image = QImage(name).convertToFormat(format);
                if (image.isNull()) qWarning("Cannot read texture %s, leaving the surface %s", qPrintable(name), format == QImage::Format_Grayscale16 ? "flat" : "dull");
                return image;
            };
            const auto height = read("height", QImage::Format_Grayscale16);
            auto rough = read("rough", QImage::Format_Grayscale8);
            const QSize size = !height.isNull() ? height.size() : rough.size();
            if (!size.isEmpty()) {
                texture::Plane heights(size.width(), size.height(), 1), dull(size.width(), size.height(), 1);
                if (!height.isNull()) heights = heightsOf(height);
                if (rough.isNull()) std::fill(dull.data.begin(), dull.data.end(), 1.f);
                else {
                    if (rough.size() != size)
                        rough = rough.scaled(size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation).convertToFormat(QImage::Format_Grayscale8);
                    dull = shares(rough);
                }
                auto relief = texture::relief(heights, sets[i].depth, sets[i].repeat);
                const auto normal = texture::levels(std::move(relief.normal)), squares = texture::levels(std::move(relief.squares)),
                           rest = texture::levels(texture::paired(relief.diagonal, dull));
                const auto name = QString::fromStdString(sets[i].path);
                const uint32_t kept[3] = {keep(texture::compress(normal, texture::Kind::Normal), name),
                                          keep(texture::compress(squares, texture::Kind::Pair), name),
                                          keep(texture::compress(rest, texture::Kind::Pair), name)};
                if (kept[0] && kept[1] && kept[2]) {
                    raised->normal = kept[0]; raised->squares = kept[1]; raised->rest = kept[2];
                    for (int k = 0; k < 2; ++k) {
                        raised->allNormal[k] = normal.back().data[k];
                        raised->allSquares[k] = squares.back().data[k];
                    }
                    raised->allSquares[2] = rest.back().data[0];
                }
            }
        }
        if (raised) {
            use.normal = raised->normal; use.squares = raised->squares; use.rest = raised->rest;
            std::copy(std::begin(raised->allNormal), std::end(raised->allNormal), use.allNormal);
            std::copy(std::begin(raised->allSquares), std::end(raised->allSquares), use.allSquares);
        }
    }
    m_materials.settleColors(m_surfaceColors);
    uploadPictures(pictures);

    const uint32_t head[4] = {uint32_t(paths.size())};
    const VkDeviceSize table = sizeof(head) + uses.size()*sizeof(uses[0]);
    createBuffer(table, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, m_imageBuffer, m_imageBufferMemory);
    void* data;
    if (m_devFuncs->vkMapMemory(m_window->device(), m_imageBufferMemory, 0, table, 0, &data) != VK_SUCCESS) qFatal("Cannot map textures");
    memcpy(data, head, sizeof(head));
    memcpy(static_cast<char*>(data) + sizeof(head), uses.data(), table - sizeof(head));
    m_devFuncs->vkUnmapMemory(m_window->device(), m_imageBufferMemory);
    if (pictures.size() > 1) printf("  Textures:   %zu pictures (%.1f MB)\n", pictures.size() - 1, bytes/1048576.);
}

static VkFormat formatOf(texture::Kind kind) {
    switch (kind) {
        case texture::Kind::Color: return VK_FORMAT_BC7_SRGB_BLOCK;
        case texture::Kind::Normal: return VK_FORMAT_BC5_SNORM_BLOCK;
        case texture::Kind::Pair: return VK_FORMAT_BC5_UNORM_BLOCK;
        case texture::Kind::Value: return VK_FORMAT_BC4_UNORM_BLOCK;
        case texture::Kind::Pieces: return VK_FORMAT_R8G8_UNORM;
        case texture::Kind::Plain: return VK_FORMAT_R8G8B8A8_UNORM;
    }
    return VK_FORMAT_UNDEFINED;
}

void RayRenderer::uploadPictures(const std::vector<texture::Compressed>& pictures) {
    VkDevice dev = m_window->device();
    const auto check = [](VkResult result) { if (result != VK_SUCCESS) qFatal("Cannot upload textures: %d", int(result)); };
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
        m_pictures.push_back({image, VK_NULL_HANDLE});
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
        check(m_devFuncs->vkAllocateMemory(dev, &alloc, nullptr, &m_pictureMemory.emplace_back()));

        VkBuffer staging;
        VkDeviceMemory memory;
        createBuffer(sent, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                     VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, staging, memory);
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
                b.image = m_pictures[i].image;
                b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, VK_REMAINING_MIP_LEVELS, 0, 1};
                barriers.push_back(b);
            }
            m_devFuncs->vkCmdPipelineBarrier(cmd, last, next, 0, 0, nullptr, 0, nullptr, uint32_t(barriers.size()), barriers.data());
        };
        for (size_t i = first; i < end; ++i) check(m_devFuncs->vkBindImageMemory(dev, m_pictures[i].image, m_pictureMemory.back(), place[i - first]));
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
            m_devFuncs->vkCmdCopyBufferToImage(cmd, staging, m_pictures[i].image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, uint32_t(copies.size()), copies.data());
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
        m_devFuncs->vkFreeCommandBuffers(dev, m_window->graphicsCommandPool(), 1, &cmd);
        m_devFuncs->vkDestroyBuffer(dev, staging, nullptr);
        m_devFuncs->vkFreeMemory(dev, memory, nullptr);
        first = end;
    }
    for (size_t i = 0; i < pictures.size(); ++i) {
        VkImageViewCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        info.image = m_pictures[i].image;
        info.viewType = VK_IMAGE_VIEW_TYPE_2D;
        info.format = formatOf(pictures[i].kind);
        info.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, VK_REMAINING_MIP_LEVELS, 0, 1};
        check(m_devFuncs->vkCreateImageView(dev, &info, nullptr, &m_pictures[i].view));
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
    check(m_devFuncs->vkCreateSampler(dev, &sampler, nullptr, &m_pictureSampler));
}

void RayRenderer::bindPictures() {
    std::vector<VkDescriptorImageInfo> views;
    for (const auto& p : m_pictures) views.push_back({VK_NULL_HANDLE, p.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL});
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

void RayRenderer::destroyPictures() {
    VkDevice dev = m_window->device();
    for (const auto& p : m_pictures) {
        m_devFuncs->vkDestroyImageView(dev, p.view, nullptr);
        m_devFuncs->vkDestroyImage(dev, p.image, nullptr);
    }
    for (auto memory : m_pictureMemory) m_devFuncs->vkFreeMemory(dev, memory, nullptr);
    if (m_pictureSampler) m_devFuncs->vkDestroySampler(dev, m_pictureSampler, nullptr);
    m_pictures.clear();
    m_pictureMemory.clear();
    m_pictureSampler = VK_NULL_HANDLE;
}
