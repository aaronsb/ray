// Cache the main splat view and one reflected view while the camera is still.
// Ray's meshes, photon grid and Bullet simulation remain live every frame.
#include "ray_renderer.h"
#include "splat_place.h"
#include "splat_levels.h"
#include "splat_batches.h"
#include "world_tree.h"
#include "live_land.h"
#include "show.h"
#include "stats.h"
#include <future>
#include <set>
#include <map>
#include <QMatrix4x4>
#include <QElapsedTimer>
#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QQuaternion>
#include <QVector2D>
#include <QSaveFile>
#include <QVulkanFunctions>
#include <cstring>
#include <qfloat16.h>

namespace {
struct View {
    QVector3D eye;
    float focal;
    QVector3D right;
    uint32_t width;
    QVector3D down;
    uint32_t height;
    QVector3D forward;
    uint32_t count;
    QVector3D x;
    uint32_t pass;
    QVector3D y;
    float gain;
    QVector3D z;
    uint32_t meshes;
    QVector4D plane;
};
static_assert(sizeof(View) == 128);
constexpr auto format = VK_FORMAT_R16G16B16A16_SFLOAT;
// As the buffer Sort in splat.glsl
constexpr uint32_t mostBatches = SplatBatches::most, startsAt = (mostBatches + 1) * 16, binsAt = startsAt + 20 * 4, histogramBytes = binsAt + 65536 * 4;
constexpr auto stages = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_COMPUTE_BIT;

// The marks read what a batch has drawn, and the next batch waits for them.
constexpr VkSubpassDependency betweenBatches{0, 0,
    VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
    VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
    VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_INPUT_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
    VK_DEPENDENCY_BY_REGION_BIT};

// packPrimaryNormal in primary.glsl
void check(VkResult result) {
    if (result != VK_SUCCESS)
        qFatal("SplatPass Vulkan resource error %d", result);
}
} // namespace

// One Gaussian on a mesh of this scene, as in ray.comp. Position and
// covariance stay in the mesh's space, so that a moving mesh carries it along.
struct RayRenderer::LiveSplat {
    float cov[6]{};
    uint32_t face = UINT32_MAX; // tells splat_vertex.vert to use one color
    float confidence = 0;
    uint32_t rgb[2]{}, normal, surface, material, image = UINT32_MAX;
    float at[3], shape[6];
    uint32_t spare[9]{};
};

// Where a triangle lies in its image, to read the picture on the CPU.
struct ImageCorners {
    QVector3D a, b, c;
    QVector2D uvA, uvB, uvC;
    QVector3D color(const QImage &image, QVector3D p) const {
        const auto ab = b - a, ac = c - a, ap = p - a, n = QVector3D::crossProduct(ab, ac);
        const float area2 = std::max(1e-30f, n.lengthSquared());
        const float u = QVector3D::dotProduct(QVector3D::crossProduct(ap, ac), n) / area2;
        const float v = QVector3D::dotProduct(QVector3D::crossProduct(ab, ap), n) / area2;
        const auto uv = uvA + u * (uvB - uvA) + v * (uvC - uvA);
        auto texel = [](float t, int size) { return std::clamp(int((t - std::floor(t)) * size), 0, size - 1); };
        const QRgb rgb = image.pixel(texel(uv.x(), image.width()), texel(1 - uv.y(), image.height()));
        return QVector3D(qRed(rgb), qGreen(rgb), qBlue(rgb)) / 255;
    }
};

struct RayRenderer::SplatPass {
    RayRenderer &r;
    QVulkanDeviceFunctions *vk;
    VkDevice device;
    struct Buffer {
        VkBuffer handle{};
        VkDeviceMemory memory{};
    };
    Buffer centers, shapes, order, samples;
    Buffer staging; // holds newly placed Gaussians until the first frame copies them
    uint32_t age = 0; // frames drawn since
    struct Image {
        VkImage image{};
        VkImageView view{};
        VkDeviceMemory memory{};
    };
    // Main color/depth, mirror color, then local probe color/depth.
    Image layers[5];
    uint32_t mirror = UINT32_MAX, mirrorMaterial = 0;
    QVector4D previousPlane;
    VkFramebuffer reflected{}, probe{};
    // A polished box presents a planar mirror on its two broad local Z faces.
    // Compute the same local Z axis as buildRotationMatrix in transforms.glsl.
    QVector4D mirrorPlane(QVector3D eye) const {
        if (mirror == UINT32_MAX)
            return {};
        const auto &box = r.m_csgScene.primitives()[mirror];
        const auto &tr = r.m_csgScene.transforms()[mirror];
        QVector3D n(std::sin(tr.rotY), -std::sin(tr.rotX) * std::cos(tr.rotY),
                    std::cos(tr.rotX) * std::cos(tr.rotY));
        QVector3D c(box.x, box.y, box.z);
        if (QVector3D::dotProduct(n, eye - c) < 0)
            n = -n;
        return {n, -QVector3D::dotProduct(c, n) - box.param2 * tr.scale};
    }
    VkDescriptorPool pool{};
    VkDescriptorSet set{};
    VkDescriptorSetLayout bindings{};
    VkPipelineLayout layout{};
    VkRenderPass pass{};
    VkFramebuffer framebuffer{};
    VkPipeline sort{}, project{}, resolve{};
    // Levels of a land are hidden by a depth buffer that holds what was traced.
    bool hasDepth = false;
    Image depth;
    VkPipeline traced{}, wrong{};
    VkQueryPool dropped{}; // see countWrong
    std::vector<bool> asked; // the slots of its queries in use
    uint32_t wrongFrames = 0, countedFrames = 0;
    // They can also be drawn from near to far in batches. Between two batches a
    // mark in the depth buffer closes the pixels that need no more splats.
    // From near to far a layer adds less and less, and beside a large sum a half
    // float would lose it: up to 7 of 255 in thin sheets of cloud. So the sum
    // begins at the color of the last frame, below 0, and goes to 0 as the pixel
    // closes. Its steps then shrink as fast as what is added. splat_resolve.comp
    // gives the color back.
    struct Batched {
        VkRenderPass pass{};
        VkFramebuffer framebuffer{};
        VkPipeline begin{}, project{}, mark{};
        VkDescriptorSetLayout bindings{};
        VkPipelineLayout layout{};
        VkDescriptorPool pool{};
        VkDescriptorSet set{};
        VkQueryPool shaded{}; // see countBatches
        Image last; // the mean color of the splats in each pixel, in 8 bits
        bool empty = true, stale = true; // it holds nothing yet, or another view or brightness. Then one draw does better
    } batched;
    SplatBatches plan;
    // What the queries of each frame in flight belong to.
    struct Counted {
        uint32_t batches = 0;
        std::array<double, mostBatches + 1> cuts{};
    };
    std::array<Counted, 4> counted;
    bool canCount = false, nearToFar = false; // how the splats of this frame are drawn
    const bool logBatches = qEnvironmentVariableIsSet("RAY_LOG_BATCHES");
    VkBuffer sizes{}; // holds the number of splats at byte 16 if a shader counts them
    View view{};
    QVector4D sun; // where its disc is in the picture, in pixels, and how far it reaches, squared
    RayCamera previous{};
    bool dirty = true, geometry = false;

    void upload(Buffer &dst, VkDeviceSize size, const std::function<void(char *)> &fill,
                VkBufferUsageFlags usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT) {
        // Every frame reads the storage buffers. Over the bus that took a
        // capture of three million Gaussians from 9 to 40 ms.
        if (!(usage & VK_BUFFER_USAGE_STORAGE_BUFFER_BIT) || !r.createDirectBuffer(size, usage, dst.handle, dst.memory))
            r.createBuffer(size, usage, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                           dst.handle, dst.memory);
        void *mapped;
        check(vk->vkMapMemory(device, dst.memory, 0, size, 0, &mapped));
        fill(static_cast<char *>(mapped));
        vk->vkUnmapMemory(device, dst.memory);
    }

    // Gaussians placed on the scene's own meshes. The shader fills in their
    // centers, world shapes and colors.
    SplatPass(RayRenderer &renderer, const std::vector<LiveSplat> &placed)
        : r(renderer), vk(r.m_devFuncs), device(r.m_window->device()) {
        view.count = uint32_t(placed.size());
        view.gain = 1; // footprint size
        const VkDeviceSize bytes = placed.size() * sizeof(LiveSplat);
        upload(staging, bytes, [&](char *p) { memcpy(p, placed.data(), bytes); }, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
        constexpr auto usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        r.createBuffer(bytes, usage, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, shapes.handle, shapes.memory);
        r.createBuffer(view.count * 16ull, usage, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, centers.handle, centers.memory);
        upload(samples, 16, [](char *p) { memset(p, 0, 16); });
        createPipelines();
    }

    // Room for Gaussians that a shader writes every frame.
    SplatPass(RayRenderer &renderer, uint32_t capacity) : r(renderer), vk(r.m_devFuncs), device(r.m_window->device()) {
        view.count = capacity;
        view.gain = 1;
        hasDepth = true;
        constexpr auto usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
        // LevelDraw in level_draw.glsl. Six floats and two packed half pairs.
        r.createBuffer(capacity * 32ull, usage, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, shapes.handle, shapes.memory);
        r.createBuffer(capacity * 16ull, usage, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, centers.handle, centers.memory);
        upload(samples, 16, [](char *p) { memset(p, 0, 16); });
        createPipelines();
    }

    SplatPass(RayRenderer &renderer, const parametric::SplatSet &set, QFile &file)
        : r(renderer), vk(r.m_devFuncs), device(r.m_window->device()) {
        for (auto root : r.m_csgScene.roots()) {
            const auto &node = r.m_csgScene.nodes()[root];
            if (node.type != uint32_t(parametric::CSGNodeType::Primitive))
                continue;
            const auto &box = r.m_csgScene.primitives()[node.left];
            const auto &mat = r.m_materials.materials()[node.materialId];
            if (box.type == uint32_t(parametric::CSGPrimType::Box) &&
                box.param2 < std::min(box.param0, box.param1) &&
                mat.type == uint32_t(parametric::MaterialType::Metal) && mat.roughness == 0) {
                mirror = node.left;
                mirrorMaterial = node.materialId;
                break;
            }
        }
        view.count = set.count;
        view.gain = r.m_causticsActive && set.surface ? 12 : 0;
        auto axis = [&](int i) {
            const auto a = set.axes[i];
            return QVector3D(a.x, a.y, a.z);
        };
        view.x = axis(0);
        view.y = axis(1);
        view.z = axis(2);
        // Stream the PLY into the two GPU arrays, keeping only one chunk on the CPU.
        struct Shape {
            float cov[6];
            uint32_t face;
            float confidence;
            qfloat16 sh[3][16];
        };
        static_assert(sizeof(Shape) == 128);
        struct Link {
            uint32_t face;
            float confidence;
        };
        QFile cache(QString::fromStdString(set.cache.string()));
        const auto faces = set.surface ? set.surface->triangles.size() : 0;
        if (faces &&
            (!cache.open(QIODevice::ReadOnly) || !cache.seek(12 + 24 * set.probeSide * set.probeSide)))
            qFatal("Cannot reopen splat cache");
        upload(centers, view.count * 16ull, [&](char *positions) {
            upload(shapes, view.count * 128ull, [&](char *attributes) {
                constexpr uint32_t chunk = 16384;
                std::vector<float> src(chunk * set.stride() / 4);
                std::vector<Link> links(chunk);
                for (uint32_t start = 0; start < view.count; start += chunk) {
                    const auto n = std::min(chunk, view.count - start);
                    const qint64 bytes = n * set.stride();
                    if (file.read(reinterpret_cast<char *>(src.data()), bytes) != bytes ||
                        (faces && cache.read(reinterpret_cast<char *>(links.data()), n * 8) != n * 8))
                        qFatal("Truncated splat set");
                    for (uint32_t i = 0; i < n; ++i) {
                        const float *f = src.data() + i * set.stride() / 4;
                        const float *tail = f + 6 + 3 * set.coefficients;
                        auto rotate = [&](QVector3D v) {
                            return QVector3D(QVector3D::dotProduct(view.x, v),
                                             QVector3D::dotProduct(view.y, v),
                                             QVector3D::dotProduct(view.z, v));
                        };
                        auto xyz = rotate({f[0], f[1], f[2]}) * set.scale;
                        float pos[4] = {xyz.x() + set.at.x, xyz.y() + set.at.y, xyz.z() + set.at.z,
                                        1.f / (1.f + std::exp(-tail[0]))};
                        Shape out{};
                        auto matrix =
                            QQuaternion(tail[4], tail[5], tail[6], tail[7]).normalized().toRotationMatrix();
                        if (start+i >= set.skyCount && r.m_physics && pos[3] >= .1f && !links[i].face) {
                            const int j = std::min_element(tail+1,tail+4) - (tail+1);
                            auto n = rotate({matrix(0,j),matrix(1,j),matrix(2,j)});
                            float axes[]{std::abs(n.x()),std::abs(n.y()),std::abs(n.z())};
                            r.m_physics->sampleSplat(pos, std::max_element(axes,axes+3)-axes);
                        }
                        for (int j = 0; j < 3; ++j) {
                            auto v = rotate({matrix(0, j), matrix(1, j), matrix(2, j)}) *
                                     (set.scale * std::exp(std::clamp(tail[1 + j], -20.f, 20.f)));
                            out.cov[0] += v.x() * v.x();
                            out.cov[1] += v.x() * v.y();
                            out.cov[2] += v.x() * v.z();
                            out.cov[3] += v.y() * v.y();
                            out.cov[4] += v.y() * v.z();
                            out.cov[5] += v.z() * v.z();
                        }
                        if (start+i < set.skyCount) out.confidence = -1.f;
                        else if (links[i].face <= faces) {
                            out.face = links[i].face;
                            out.confidence = std::clamp(links[i].confidence, 0.f, 1.f);
                        }
                        for (int c = 0; c < 3; ++c) {
                            out.sh[c][0] = qfloat16(f[6 + c]);
                            for (unsigned j = 1; j < set.coefficients; ++j)
                                out.sh[c][j] = qfloat16(f[8 + c * (set.coefficients - 1) + j]);
                        }
                        memcpy(positions + 16ull * (start + i), pos, sizeof(pos));
                        memcpy(attributes + 128ull * (start + i), &out, sizeof(out));
                    }
                }
            });
        });
        if (r.m_physics) r.m_physics->finishSplats();
        upload(samples, std::max<size_t>(1, faces) * 16, [&](char *p) {
            if (!faces) {
                memset(p, 0, 16);
                return;
            }
            const auto &mesh = *set.surface;
            for (const auto &t : mesh.triangles) {
                auto center = (mesh.vertices[t.v0].position + mesh.vertices[t.v1].position +
                               mesh.vertices[t.v2].position) *
                              (1.f / 3.f);
                float point[]{center.x, center.y, center.z, 1};
                memcpy(p, point, 16);
                p += 16;
            }
        });
        createPipelines();
        printf("Splat set: %u Gaussians, %zu surface triangles\n", view.count, faces);
    }

    void createPipelines() {
        r.createBuffer(histogramBytes + view.count * 8,
                       VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT |
                           VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT,
                       VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, order.handle, order.memory);
        VkDescriptorSetLayoutBinding b[16]{};
        for (uint32_t i = 0; i < 16; i++) {
            auto type = i == 8                          ? VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR
                        : (i >= 3 && i <= 5) || i >= 14 ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE
                                                        : VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            b[i] = {i, type, 1, (i <= 2 || i == 7) ? stages
                                : i == 13 || i == 15 ? VkShaderStageFlags(VK_SHADER_STAGE_COMPUTE_BIT | VK_SHADER_STAGE_FRAGMENT_BIT)
                                          : VkShaderStageFlags(VK_SHADER_STAGE_COMPUTE_BIT),
                    nullptr};
        }
        VkDescriptorSetLayoutCreateInfo desc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        desc.bindingCount = 16;
        desc.pBindings = b;
        check(vk->vkCreateDescriptorSetLayout(device, &desc, nullptr, &bindings));
        VkPushConstantRange range{stages, 0, sizeof(View)};
        VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        pl.setLayoutCount = pl.pushConstantRangeCount = 1;
        pl.pSetLayouts = &bindings;
        pl.pPushConstantRanges = &range;
        check(vk->vkCreatePipelineLayout(device, &pl, nullptr, &layout));

        VkAttachmentDescription targets[3]{};
        VkAttachmentReference refs[3]{};
        for (uint32_t i = 0; i < 3; i++) {
            auto &t = targets[i];
            t.format = format;
            t.samples = VK_SAMPLE_COUNT_1_BIT;
            t.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
            t.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            t.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
            t.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
            t.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            t.finalLayout = VK_IMAGE_LAYOUT_GENERAL;
            refs[i] = {i, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
        }
        targets[2].format = VK_FORMAT_D32_SFLOAT;
        targets[2].storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        targets[2].finalLayout = refs[2].layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        VkSubpassDescription sub{};
        sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        sub.colorAttachmentCount = 2;
        sub.pColorAttachments = refs;
        if (hasDepth) sub.pDepthStencilAttachment = &refs[2];
        VkSubpassDependency deps[] = {{VK_SUBPASS_EXTERNAL, 0, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                                       VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                                       VK_ACCESS_SHADER_READ_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, 0},
                                      {0, VK_SUBPASS_EXTERNAL, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                                       VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                                       VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT, 0}};
        if (hasDepth) { // each frame clears it after the last one has used it
            constexpr VkPipelineStageFlags tests = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
            deps[0].srcStageMask |= tests, deps[0].dstStageMask |= tests;
            deps[0].srcAccessMask |= VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
            deps[0].dstAccessMask |= VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        }
        VkRenderPassCreateInfo rp{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
        rp.attachmentCount = hasDepth ? 3 : 2;
        rp.pAttachments = targets;
        rp.subpassCount = 1;
        rp.pSubpasses = &sub;
        rp.dependencyCount = 2;
        rp.pDependencies = deps;
        check(vk->vkCreateRenderPass(device, &rp, nullptr, &pass));
        const VkBool32 towardZero = r.blendsTowardZero(layout); // see splat_share.glsl
        const VkSpecializationMapEntry roundingEntry{1, 0, sizeof towardZero};
        const VkSpecializationInfo rounding{1, &roundingEntry, sizeof towardZero, &towardZero};
        project = r.graphicsPipeline(pass, layout, "splat_vertex", "splat_color", hasDepth ? Draws::SplatsInFront : Draws::Splats, &rounding);
        if (hasDepth) traced = r.graphicsPipeline(pass, layout, "traced_depth_vertex", "traced_depth_color", Draws::TracedDepth);
        if (hasDepth && qEnvironmentVariableIsSet("RAY_COUNT_WRONG")) {
            wrong = r.graphicsPipeline(pass, layout, "splat_vertex", "splat_color", qEnvironmentVariable("RAY_COUNT_WRONG") == "planted" ? Draws::Planted : Draws::Wrong, &rounding);
            asked.resize(size_t(r.m_window->concurrentFrameCount()));
            VkQueryPoolCreateInfo ci{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
            ci.queryType = VK_QUERY_TYPE_OCCLUSION;
            ci.queryCount = uint32_t(r.m_window->concurrentFrameCount());
            check(vk->vkCreateQueryPool(device, &ci, nullptr, &dropped));
        }
        // Measured on two cards: an RX 7900 XTX, which rounds toward zero, gains in clouds.
        // An RTX 4060 Ti, which rounds to the nearest, took 6.0 ms in place of 3.8 for a
        // storm that was 1.7 of 255 too dark. So cards like it keep to the one draw.
        if (hasDepth && towardZero) {
            VkPhysicalDeviceFeatures can;
            r.m_window->vulkanInstance()->functions()->vkGetPhysicalDeviceFeatures(r.m_window->physicalDevice(), &can);
            canCount = can.pipelineStatisticsQuery;
            targets[0].loadOp = targets[1].loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE; // the first draw fills them
            // The marks read the picture while it is drawn.
            refs[0].layout = VK_IMAGE_LAYOUT_GENERAL;
            sub.inputAttachmentCount = 1;
            sub.pInputAttachments = refs;
            const VkSubpassDependency three[] = {deps[0], deps[1], betweenBatches};
            rp.dependencyCount = 3;
            rp.pDependencies = three;
            check(vk->vkCreateRenderPass(device, &rp, nullptr, &batched.pass));
            const VkDescriptorSetLayoutBinding picture{0, VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
            desc.bindingCount = 1;
            desc.pBindings = &picture;
            check(vk->vkCreateDescriptorSetLayout(device, &desc, nullptr, &batched.bindings));
            pl.pSetLayouts = &batched.bindings;
            const VkPushConstantRange disc{VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(QVector4D)};
            pl.pPushConstantRanges = &disc;
            check(vk->vkCreatePipelineLayout(device, &pl, nullptr, &batched.layout));
            const VkBool32 both[]{towardZero, VK_TRUE};
            const VkSpecializationMapEntry entries[]{{1, 0, sizeof(VkBool32)}, {2, sizeof(VkBool32), sizeof(VkBool32)}};
            const VkSpecializationInfo fromLast{2, entries, sizeof both, both};
            batched.begin = r.graphicsPipeline(batched.pass, layout, "traced_depth_vertex", "traced_depth_color", Draws::Begin);
            batched.project = r.graphicsPipeline(batched.pass, layout, "splat_vertex", "splat_color", Draws::NearToFar, &fromLast);
            batched.mark = r.graphicsPipeline(batched.pass, batched.layout, "splat_mark_vertex", "splat_mark_color", Draws::Marks);
        }
        auto compute = [&](QString name, VkPipeline &pipeline) {
            VkComputePipelineCreateInfo ci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
            ci.layout = layout;
            ci.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
            ci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
            ci.stage.pName = "main";
            ci.stage.module =
                r.createShaderModule(QCoreApplication::applicationDirPath() + "/shaders/" + name + ".spv");
            const struct { float cell; uint32_t show; } settings{r.m_render.causticCellSize, uint32_t(showing())};
            const VkSpecializationMapEntry entries[]{{0, 0, sizeof(float)}, {20, sizeof(float), sizeof(uint32_t)}};
            const VkSpecializationInfo spec{2, entries, sizeof(settings), &settings};
            if (name == "splat_resolve")
                ci.stage.pSpecializationInfo = &spec;
            check(vk->vkCreateComputePipelines(device, VK_NULL_HANDLE, 1, &ci, nullptr, &pipeline));
            vk->vkDestroyShaderModule(device, ci.stage.module, nullptr);
        };
        compute("splat_sort", sort);
        compute("splat_resolve", resolve);
    }

    void resize() {
        dirty = true;
        auto size = r.m_window->swapChainImageSize();
        view.width = size.width();
        view.height = size.height();
        for (auto &layer : layers) {
            if (&layer == &layers[2] && mirror == UINT32_MAX)
                continue;
            bool local = &layer >= &layers[3];
            if (local && r.m_field.probes.table.empty()) continue;
            constexpr auto side = LightField::ProbeSchedule::side;
            r.createImage(local ? side : view.width, local ? side : view.height, format,
                          VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_STORAGE_BIT |
                              (local ? VK_IMAGE_USAGE_TRANSFER_SRC_BIT : 0) | (batched.pass && &layer == layers ? VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT : 0), layer.image,
                          layer.memory);
            layer.view = r.createImageView(layer.image, format);
        }
        if (hasDepth) {
            r.createImage(view.width, view.height, VK_FORMAT_D32_SFLOAT, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, depth.image, depth.memory);
            depth.view = r.createImageView(depth.image, VK_FORMAT_D32_SFLOAT, VK_IMAGE_ASPECT_DEPTH_BIT);
        }
        VkImageView attachments[] = {layers[0].view, layers[1].view, depth.view};
        VkFramebufferCreateInfo fb{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
        fb.renderPass = pass;
        fb.attachmentCount = hasDepth ? 3 : 2;
        fb.pAttachments = attachments;
        fb.width = view.width;
        fb.height = view.height;
        fb.layers = 1;
        check(vk->vkCreateFramebuffer(device, &fb, nullptr, &framebuffer));
        if (batched.pass) {
            r.createImage(view.width, view.height, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, batched.last.image, batched.last.memory);
            batched.last.view = r.createImageView(batched.last.image, VK_FORMAT_R8G8B8A8_UNORM);
            batched.empty = batched.stale = true;
            fb.renderPass = batched.pass;
            check(vk->vkCreateFramebuffer(device, &fb, nullptr, &batched.framebuffer));
            fb.renderPass = pass;
            const VkDescriptorPoolSize one{VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT, 1};
            VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
            pi.poolSizeCount = pi.maxSets = 1;
            pi.pPoolSizes = &one;
            check(vk->vkCreateDescriptorPool(device, &pi, nullptr, &batched.pool));
            VkDescriptorSetAllocateInfo alloc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
            alloc.descriptorPool = batched.pool;
            alloc.descriptorSetCount = 1;
            alloc.pSetLayouts = &batched.bindings;
            check(vk->vkAllocateDescriptorSets(device, &alloc, &batched.set));
            const VkDescriptorImageInfo picture{{}, layers[0].view, VK_IMAGE_LAYOUT_GENERAL};
            VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            write.dstSet = batched.set;
            write.descriptorCount = 1;
            write.descriptorType = VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT;
            write.pImageInfo = &picture;
            vk->vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);
        }
        if (mirror != UINT32_MAX) {
            attachments[0] = layers[2].view;
            check(vk->vkCreateFramebuffer(device, &fb, nullptr, &reflected));
        }
        if (layers[3].view) {
            attachments[0] = layers[3].view;
            attachments[1] = layers[4].view;
            fb.width = fb.height = LightField::ProbeSchedule::side;
            check(vk->vkCreateFramebuffer(device, &fb, nullptr, &probe));
        }
        VkDescriptorPoolSize counts[] = {{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 10},
                                         {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 5},
                                         {VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, 1}};
        VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        pi.poolSizeCount = 3;
        pi.pPoolSizes = counts;
        pi.maxSets = 1;
        check(vk->vkCreateDescriptorPool(device, &pi, nullptr, &pool));
        VkDescriptorSetAllocateInfo alloc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        alloc.descriptorPool = pool;
        alloc.descriptorSetCount = 1;
        alloc.pSetLayouts = &bindings;
        check(vk->vkAllocateDescriptorSets(device, &alloc, &set));
        VkBuffer buffers[] = {centers.handle,
                              shapes.handle,
                              order.handle,
                              {},
                              {},
                              {},
                              r.m_causticsActive ? r.m_causticHashBuffer : r.m_gaussianBuffer,
                              samples.handle,
                              {},
                              r.m_meshVertexBuffer,
                              r.m_meshTriBuffer,
                              r.m_meshBoundsBuffer,
                              r.m_meshInstanceBuffer,
                              r.m_lensBuffer,
                              {},
                              {}};
        for (uint32_t i = 0; i < 16; i++) {
            VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            write.dstSet = set;
            write.dstBinding = i;
            write.descriptorCount = 1;
            VkDescriptorBufferInfo buffer{buffers[i], 0, VK_WHOLE_SIZE};
            VkDescriptorImageInfo image{};
            VkWriteDescriptorSetAccelerationStructureKHR as{
                VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR};
            if (i == 8) {
                as.accelerationStructureCount = 1;
                as.pAccelerationStructures = &r.m_topLevel.handle;
                write.descriptorType = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
                write.pNext = &as;
            } else if ((i >= 3 && i <= 5) || i >= 14) {
                // Without batches nothing writes the last one, but it has to be there.
                image.imageView = i == 14  ? layers[reflected ? 2 : 0].view
                                  : i == 15 && batched.pass ? batched.last.view
                                  : i == 3 || i == 15 ? r.m_storageImageView
                                           : layers[i - 4].view;
                image.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
                write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
                write.pImageInfo = &image;
            } else {
                write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
                write.pBufferInfo = &buffer;
            }
            vk->vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);
        }
    }
    // Tells the plan what an earlier frame shaded, and makes room for the counts
    // of this one. With RAY_LOG_BATCHES it prints them for each batch, in layers
    // over the picture. Returns the first query, or none if the card cannot count.
    uint32_t countBatches(VkCommandBuffer cmd, uint32_t batches, const std::array<double, mostBatches + 1> &cuts) {
        if (!canCount) return UINT32_MAX;
        auto &slot = counted[size_t(r.m_window->currentFrame())];
        const uint32_t frames = uint32_t(r.m_window->concurrentFrameCount()), first = uint32_t(r.m_window->currentFrame()) * mostBatches;
        if (!batched.shaded) {
            VkQueryPoolCreateInfo ci{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
            ci.queryType = VK_QUERY_TYPE_PIPELINE_STATISTICS;
            ci.queryCount = frames * mostBatches;
            ci.pipelineStatistics = VK_QUERY_PIPELINE_STATISTIC_FRAGMENT_SHADER_INVOCATIONS_BIT;
            check(vk->vkCreateQueryPool(device, &ci, nullptr, &batched.shaded));
        } else if (const uint32_t batches = slot.batches) {
            uint64_t ran[mostBatches]{};
            const double pixels = double(view.width) * view.height;
            if (vk->vkGetQueryPoolResults(device, batched.shaded, first, batches, sizeof(ran), ran, 8, VK_QUERY_RESULT_64_BIT) == VK_SUCCESS) {
                std::array<double, mostBatches> layers{};
                for (uint32_t k = 0; k < batches; ++k) layers[k] = double(ran[k]) / pixels;
                if (batches == mostBatches) plan.drawn(layers, slot.cuts);
                else if (batches == 1) plan.drawn(layers[0]);
                if (logBatches) {
                    printf("batches");
                    for (uint32_t k = 0; k < batches; ++k) printf(" %.2f", layers[k]);
                    printf("\n"), fflush(stdout);
                }
            }
        }
        slot = {batches, cuts};
        vk->vkCmdResetQueryPool(cmd, batched.shaded, first, mostBatches);
        return first;
    }
    void releaseImages() {
        vk->vkDestroyFramebuffer(device, batched.framebuffer, nullptr);
        vk->vkDestroyImageView(device, batched.last.view, nullptr);
        vk->vkDestroyImage(device, batched.last.image, nullptr);
        vk->vkFreeMemory(device, batched.last.memory, nullptr);
        vk->vkDestroyDescriptorPool(device, batched.pool, nullptr);
        vk->vkDestroyFramebuffer(device, probe, nullptr);
        vk->vkDestroyFramebuffer(device, framebuffer, nullptr);
        vk->vkDestroyFramebuffer(device, reflected, nullptr);
        vk->vkDestroyDescriptorPool(device, pool, nullptr);
        for (auto &layer : layers) {
            vk->vkDestroyImageView(device, layer.view, nullptr);
            vk->vkDestroyImage(device, layer.image, nullptr);
            vk->vkFreeMemory(device, layer.memory, nullptr);
        }
        vk->vkDestroyImageView(device, depth.view, nullptr);
        vk->vkDestroyImage(device, depth.image, nullptr);
        vk->vkFreeMemory(device, depth.memory, nullptr);
    }
    // With RAY_COUNT_WRONG set: draws what the depth buffer drops, and looks for
    // pixels that the comparison in the shader would have kept. There must be none.
    // With RAY_COUNT_WRONG=planted it draws what the buffer keeps, and finds them.
    void countWrong(VkCommandBuffer cmd) {
        const auto slot = uint32_t(r.m_window->currentFrame());
        vk->vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, wrong);
        vk->vkCmdBeginQuery(cmd, dropped, slot, 0);
        vk->vkCmdDrawIndirect(cmd, order.handle, 0, 1, sizeof(VkDrawIndirectCommand));
        vk->vkCmdEndQuery(cmd, dropped, slot);
    }
    void readWrong(VkCommandBuffer cmd) {
        const auto slot = uint32_t(r.m_window->currentFrame());
        uint64_t n = 0; // without precise queries only 0 or not
        if (asked[slot] && vk->vkGetQueryPoolResults(device, dropped, slot, 1, 8, &n, 8, VK_QUERY_RESULT_64_BIT) == VK_SUCCESS) {
            wrongFrames += n != 0;
            if (++countedFrames % 60 == 0) printf("Traced depth: wrong drops in %u of %u frames\n", wrongFrames, countedFrames), fflush(stdout);
        }
        asked[slot] = true;
        vk->vkCmdResetQueryPool(cmd, dropped, slot, 1);
    }
    ~SplatPass() {
        for (auto pipeline : {sort, project, resolve, traced, wrong, batched.begin, batched.project, batched.mark})
            vk->vkDestroyPipeline(device, pipeline, nullptr);
        for (auto pool : {dropped, batched.shaded}) vk->vkDestroyQueryPool(device, pool, nullptr);
        for (auto way : {pass, batched.pass}) vk->vkDestroyRenderPass(device, way, nullptr);
        vk->vkDestroyPipelineLayout(device, batched.layout, nullptr);
        vk->vkDestroyDescriptorSetLayout(device, batched.bindings, nullptr);
        vk->vkDestroyPipelineLayout(device, layout, nullptr);
        vk->vkDestroyDescriptorSetLayout(device, bindings, nullptr);
        for (auto buf : {centers, shapes, order, samples, staging}) {
            vk->vkDestroyBuffer(device, buf.handle, nullptr);
            vk->vkFreeMemory(device, buf.memory, nullptr);
        }
    }
};

// Triangles up close and Gaussian levels further away, chosen per instance by
// size on screen. See splat_levels.h and field/levels.glsl.
// As in field/clouds.glsl
static constexpr uint32_t cloudMaterial = 0xffffffd0u, standMaterial = 0xffffff00u;
struct RayRenderer::LevelPass {
    using Asset = LevelAsset;
    struct Picked {
        uint32_t instance, first, start, alone;
        float margin;
    };
    static constexpr uint32_t capacity = 4000000, depthPixels = 3840 * 2160, depthBlocks = 480 * 270, runs = 1000000, tileSplats = LiveLand::tileSplats;
    RayRenderer &r;
    SplatPass view; // buffers, sorting and drawing
    SplatPass::Buffer splats, picks, seen, groups;
    char *mapped = nullptr;
    uint32_t *lastSeen = nullptr, frame = 16;
    std::map<uint32_t, Asset> assets; // by mesh
    std::vector<Asset> far;           // clouds and forest, already in their places
    uint32_t still = 0;               // an instance that is not moved or turned
    uint32_t count = 0, drawn = 0, splatCount = 0; // groups to test, instances, splats in view
    uint32_t plants = 0;              // of those instances, single plants
    uint32_t seenFrame = UINT32_MAX;  // that wrote how far one can see through the splats
    RayCamera seenView;               // of that frame, without the shift of a view at rest
    bool closes = true;               // the depths may stop camera rays, also those of a new buffer, which holds anything
    float used = 0;                   // the splat width in pixels that fits, in the middle of the picture
    QVector3D lastEye, lastForward;
    float lastStep = 0; // of the eye, between the last two frames with splats
    float room = capacity / 2;        // what the splats in view may come to
    int resting = 0;                  // frames since the camera last moved
    float share = 1;                  // of the splats in view that nothing hides
    std::array<float, 8> asked{};     // splats in view for each of the last frames
    std::array<float, 8> steps{};     // of the eye in the last frames, in meters
    int settling = 60;                // frames to go on drawing in a still view
    // Smoothing adds 1/16 of each frame, and after this many 1 % of an old
    // picture is left.
    static constexpr int blend = 72;
    struct Visible {
        uint32_t instance;
        const Asset *asset;
        float pixels, margin;
        float focus; // of the detail in the middle, this much
    };
    std::vector<Visible> visible;
    size_t pickBytes = 0, mostPicked = 0;

    LevelPass(RayRenderer &renderer, std::map<uint32_t, Asset> found, const std::vector<SplatLevels::Splat> &all)
        : r(renderer), view(renderer, capacity), assets(std::move(found)) {
        const VkDeviceSize bytes = all.size() * sizeof(all[0]);
        if (r.m_land) {
            // The rest of the buffer is for tiles, which come and go.
            r.createBuffer(bytes + VkDeviceSize(tileSplats) * sizeof(all[0]), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                           VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT | VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, splats.handle, splats.memory);
            void *p = nullptr;
            check(view.vk->vkMapMemory(view.device, splats.memory, 0, VK_WHOLE_SIZE, 0, &p));
            memcpy(p, all.data(), bytes);
            // A Gaussian names those below it with 25 bits.
            const size_t reach = size_t(1) << 25, room = all.size() < reach ? std::min<size_t>(tileSplats, reach - all.size()) : 0;
            r.m_land->lend(static_cast<SplatLevels::Splat *>(p), uint32_t(all.size()), uint32_t(room));
            blocks.resize(LiveLand::treeSlots);
        } else
            view.upload(splats, bytes, [&](char *p) { memcpy(p, all.data(), bytes); });
        // Of a tile no more pieces show than it has pages.
        mostPicked = r.m_meshInstances.size() + r.m_worldTree->far.size() + (r.m_land ? tileSplats / PageLayout::size : 0);
        pickBytes = 16 + mostPicked * sizeof(Picked);
        const int frames = r.m_window->concurrentFrameCount();
        r.createBuffer(pickBytes * frames, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                       VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, staging.handle, staging.memory);
        check(view.vk->vkMapMemory(view.device, staging.memory, 0, VK_WHOLE_SIZE, 0, reinterpret_cast<void **>(&mapped)));
        r.createBuffer(pickBytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                       VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, picks.handle, picks.memory);
        r.createBuffer(32 + runs * 16ull, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                       VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, groups.handle, groups.memory);
        r.createBuffer(8, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, seen.handle, seen.memory);
        check(view.vk->vkMapMemory(view.device, seen.memory, 0, VK_WHOLE_SIZE, 0, reinterpret_cast<void **>(&lastSeen)));
        lastSeen[0] = lastSeen[1] = 0;
        const size_t fixed = r.m_land ? r.m_land->others : r.m_meshInstances.size();
        for (uint32_t i = 0; i < fixed; ++i)
            if (const auto found = assets.find(r.m_meshInstances[i].meshId); found != assets.end()) spots.push_back(place(i, found->second));
        view.sizes = groups.handle;
        // The resolve pass leaves the depth of the splats in this buffer.
        view.vk->vkDestroyBuffer(view.device, view.samples.handle, nullptr);
        view.vk->vkFreeMemory(view.device, view.samples.memory, nullptr);
        r.createBuffer((depthPixels + depthBlocks) * 4ull, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                       VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, view.samples.handle, view.samples.memory);
    }
    SplatPass::Buffer staging;
    ~LevelPass() {
        if (r.m_land) r.m_land->lend(nullptr, 0, 0);
        for (auto &b : {splats, picks, staging, seen, groups}) {
            view.vk->vkDestroyBuffer(view.device, b.handle, nullptr);
            view.vk->vkFreeMemory(view.device, b.memory, nullptr);
        }
    }

    // Where each tree stands. Looking it up again in every frame took longer
    // than drawing.
    struct Spot {
        QVector3D at;
        float scale, vary;
        uint32_t instance;
        const Asset *asset;
    };
    std::vector<Spot> spots;
    // In a land of tiles, those of each slot of trees.
    struct Block {
        uint64_t stamp = 0;
        std::vector<Spot> spots;
    };
    std::vector<Block> blocks;
    Spot place(uint32_t i, const Asset &a) const {
        float m[12];
        r.m_meshInstances[i].xform.worldFromLocal(m);
        const auto &c = a.center;
        const QVector3D at(m[0] * c.x() + m[1] * c.y() + m[2] * c.z() + m[3], m[4] * c.x() + m[5] * c.y() + m[6] * c.z() + m[7],
                           m[8] * c.x() + m[9] * c.y() + m[10] * c.z() + m[11]);
        // Trees change at slightly different distances, so no line shows.
        const float vary = 1 + .5f * (float(((uint32_t(int(m[3] * 16)) * 73856093u ^ uint32_t(int(m[11] * 16)) * 19349663u) * 2654435761u) >> 16 & 1023) / 1023 - .5f);
        return {at, r.m_meshInstances[i].xform.scale, vary, i, &a};
    }

    // Returns true when an instance changed between triangles and splats.
    bool pick(QVector3D eye, QVector3D right, QVector3D down, QVector3D forward, float focal, float width, float height,
              const Focus &focus, std::vector<char> &asSplats, std::vector<char> &left) {
        bool changed = false;
        // Rays need the trees drawn as triangles and those near enough to cast
        // a shadow by rays into the view. Maps hold the shadows of the rest.
        // Mirrors may look anywhere, so they keep all of them.
        static const bool forced = qEnvironmentVariableIntValue("RAY_TRIM") != 0;
        const bool trim = forced || (r.m_land && !r.shapesReflect());
        const float lit = r.m_worldTree && r.m_worldTree->lampCount ? 300 : 0; // lamps cast shadows from any side
        if (trim) left.resize(r.m_meshInstances.size(), 0);
        QVector3D sun;
        r.m_lights.sun.getDirection(sun[0], sun[1], sun[2]);
        const float shadow = 3 / std::max(.2f, sun.y()); // times the radius, longer on a slope
        auto *head = reinterpret_cast<uint32_t *>(mapped + r.m_window->currentFrame() * pickBytes);
        auto *out = reinterpret_cast<Picked *>(head + 4);
        count = drawn = plants = 0;
        visible.clear();
        ++frame;
        const float sx = std::hypot(1.f, .5f * width / focal), sy = std::hypot(1.f, .5f * height / focal);
        const float wide = .5f * width / focal, high = .5f * height / focal;
        const auto inView = [&](const QVector3D &d, float radius) {
            const float z = QVector3D::dotProduct(d, forward);
            return z >= -radius && std::abs(QVector3D::dotProduct(d, right)) <= wide * z + radius * sx &&
                   std::abs(QVector3D::dotProduct(d, down)) <= high * z + radius * sy;
        };
        float closest = 1e9f; // to a tree
        const auto consider = [&](Spot &spot) {
            const uint32_t i = spot.instance;
            if (r.m_meshInstances[i].moves) spot = place(i, *spot.asset);
            const auto &a = *spot.asset;
            const float scale = spot.scale, radius = a.radius * scale, vary = spot.vary;
            const auto d = spot.at - eye;
            closest = std::min(closest, d.length());
            const float pixels = scale * focal / std::max(.01f, d.length() - radius);
            const bool far = a.levels[0].sigma * pixels * vary < r.m_levelNear;
            changed |= bool(asSplats[i]) != far;
            asSplats[i] = far;
            if (trim) {
                const float z = QVector3D::dotProduct(d, forward);
                const auto end = d - shadow * radius * sun;
                // Out of reach when the tree and the end of its shadow both
                // lie beyond one side of the view.
                const auto beyond = [&](const QVector3D &side, float slope, float spread) {
                    const float past = radius * spread;
                    return QVector3D::dotProduct(d, side) - slope * z > past &&
                           QVector3D::dotProduct(end, side) - slope * QVector3D::dotProduct(end, forward) > past;
                };
                const bool gone = d.length() > lit && ((far && d.length() > 280 + (1 + shadow) * radius) || beyond(-forward, 0, 1) || beyond(right, wide, sx) ||
                                  beyond(-right, wide, sx) || beyond(down, high, sy) || beyond(-down, high, sy));
                changed |= bool(left[i]) != gone;
                left[i] = gone;
            }
            if (far && inView(d, radius)) ++plants, visible.push_back({i, &a, pixels * vary, r.m_levelMargin * radius, focus.at(d, radius)});
        };
        for (auto &spot : spots) consider(spot);
        const auto drift = r.cloudDrift();
        const auto farGroup = [&](const Asset &a, uint32_t instance) {
            const auto d = (a.soft ? a.center + drift : a.center) - eye;
            // Clouds are soft, so wider splats will do.
            if (inView(d, a.radius))
                visible.push_back({instance, &a, (a.soft ? .4f : 1.f) * focal / std::max(1.f, d.length() - a.radius), a.soft ? a.radius : 40.f, focus.at(d, a.radius)});
        };
        if (r.m_land) {
            auto &near = r.m_worldTree->near;
            std::vector<uint32_t> needed;
            for (const auto *n : r.m_land->shown[LiveLand::Forest]) {
                if (n->tile.level) {
                    if (!n->pages.empty()) farGroup(n->asset, r.m_land->anchor(*n));
                    continue;
                }
                // Whole tiles behind the camera cost nothing.
                const bool close = n->away < 400;
                if (trim && !close && !inView(r.m_land->middle(*n) - eye, n->radius())) continue;
                auto &block = blocks[n->slot];
                if (block.stamp != n->stamp) {
                    block.stamp = n->stamp;
                    block.spots.clear();
                    const auto add = [&](uint32_t base, uint32_t count) {
                        for (uint32_t i = base; i < base + count; ++i)
                            if (const auto found = assets.find(r.m_meshInstances[i].meshId); found != assets.end()) block.spots.push_back(place(i, found->second));
                    };
                    add(r.m_land->treeBase(*n), n->trees);
                    if (n->small >= 0) add(r.m_land->smallBase(*n), std::min(uint32_t(n->plants.size()) - n->trees, LiveLand::smallEach));
                }
                for (auto &spot : block.spots) {
                    consider(spot);
                    if (!trim || !left[spot.instance]) needed.push_back(spot.instance);
                }
            }
            changed |= needed != near;
            near = std::move(needed);
        }
        if (!r.m_land || !r.m_land->weather)
            for (const auto &a : far) farGroup(a, still);
        else { // each stands for many clouds
            for (const auto *n : r.m_land->shown[LiveLand::High])
                if (!n->pages.empty()) farGroup(n->asset, r.m_land->anchor(*n));
            for (const auto *n : r.m_land->shown[LiveLand::Sky]) {
                if (n->tile.level > parametric::Weather::cloudLevel) {
                    if (!n->pages.empty()) farGroup(n->asset, r.m_land->anchor(*n));
                    continue;
                }
                if (n->plants.empty() || !inView(r.m_land->middle(*n) + drift - eye, n->radius())) continue;
                for (size_t i = 0; i < n->plants.size(); ++i) {
                    const auto &a = far[n->plants[i].model];
                    const float scale = n->plants[i].scale, radius = a.radius * scale;
                    const auto d = n->middles[i] + drift - eye;
                    if (inView(d, radius)) visible.push_back({r.m_land->skyBase(*n) + uint32_t(i), &a, .4f * scale * focal / std::max(1.f, d.length() - radius), radius, focus.at(d, radius)});
                }
            }
        }
        // Coarsen all trees when the splats do not fit, those toward the edges
        // of the picture first. With room for everything all are alike.
        const float finest = r.m_levelPixels, least = finest * focus.edge;
        const auto pickFor = [finest](const Visible &v, float middle) {
            const float width = std::max(finest, middle / v.focus);
            size_t level = 0;
            while (level + 1 < v.asset->levels.size() && v.asset->levels[level + 1].sigma * v.pixels <= width) ++level;
            return level;
        };
        // A moving view has to be quick. One that rests can take its time, so it
        // gets finer bit by bit, up to twice the splats.
        const bool moved = eye != lastEye || forward != lastForward;
        // A step opens gaps between trees that the last view did not see through.
        // The share knows those of flight, once its frames have been drawn. The
        // longest step among them counts, or uneven frames would add them again.
        const uint32_t ago = r.m_window->concurrentFrameCount();
        const float step = r.m_frameMoved ? steps[(frame - 1) % steps.size()] : (eye - lastEye).length();
        float usual = 0;
        for (uint32_t k = ago; k < steps.size(); ++k) usual = std::max(usual, steps[(frame - k) % steps.size()]);
        usual = std::min(usual, step);
        steps[frame % steps.size()] = step;
        const bool jumped = !r.m_frameMoved && ((eye - lastEye).length() > 50 || QVector3D::dotProduct(forward, lastForward) < .9f);
        r.m_frameMoved = false;
        // Nothing is known to be hidden in the part of the picture that the last
        // view did not show, so there all splats count. This is roughly that
        // part: a roll is left out. With another lens it is the whole picture. A
        // sudden step adds what it opens, the more the closer the trees are. The
        // first 2 % do not count: where hardly any splats show, the small
        // differences between the steps of a flight would make the width swing.
        const float ahead = std::max(.1f, QVector3D::dotProduct(lastForward, forward));
        const float across = std::min(1.f, std::abs(QVector3D::dotProduct(lastForward, right)) / (ahead * 2 * wide)), along = std::min(1.f, std::abs(QVector3D::dotProduct(lastForward, down)) / (ahead * 2 * high));
        const float opened = std::clamp((step - usual) / std::max(15.f, closest) - .02f, 0.f, 1.f);
        const float fresh = seenView.filmScale == r.m_camera.filmScale ? 1 - (1 - across) * (1 - along) * (1 - opened) : 1;
        lastEye = eye, lastForward = forward;
        resting = moved ? 0 : resting + 1;
        if (moved || (r.m_land && r.m_land->changed)) settling = blend; // the exposure takes a moment too
        // It stops where a frame would take longer than 1/60 s on the GPU, and
        // draws fewer splats again above that.
        const float half = .5f * capacity, spent = r.m_shownGpuMs;
        if (jumped) room = half, share = std::max(share, .7f); // nothing is known about the new view
        else if (!resting) room = std::max(half, .95f * room);
        else if (resting > 15 && room < capacity && spent < 15) room = std::min(float(capacity), 1.02f * room), settling = std::max(settling, blend);
        else if (resting > 15 && room > half && spent > 18) room = std::max(half, .98f * room), settling = std::max(settling, blend);
        // The GPU leaves out what is hidden and tells how much an earlier frame
        // drew. With that share, the CPU can tell what a width will bring, so
        // a sudden view never asks for more than fits.
        splatCount = lastSeen[0];
        const auto wanted = [&](float at) {
            size_t sum = 0;
            for (const auto &v : visible) sum += v.asset->levels[pickFor(v, at)].count;
            return float(sum);
        };
        if (const float before = asked[(frame - ago) % asked.size()]; splatCount && before > 0) {
            const float now = std::clamp(std::max(splatCount / before, lastSeen[1] / (.45f * runs) * (.4f * room) / before), .02f, 1.f);
            share = std::max(now, share + .25f * (now - share)); // quick to grow
        }
        used = std::max(used, least);
        const float shown = share + fresh * (1 - share);
        float expected = shown * wanted(used);
        if (expected > .9f * room || (expected < .72f * room && used > least)) {
            float low = least, high = 40;
            for (int k = 0; k < 10; ++k) {
                const float middle = std::sqrt(low * high);
                (shown * wanted(middle) > .8f * room ? low : high) = middle;
            }
            // Finer again only bit by bit, which hides the change.
            const float next = shown * wanted(least) <= .8f * room ? least : high;
            if (std::abs(next / used - 1) > .01f) settling = std::max(settling, blend);
            used = std::max(next, .9f * used);
        }
        asked[frame % asked.size()] = wanted(used);
        if (settling) --settling;
        static const bool report = qEnvironmentVariableIsSet("RAY_LOG_LEVELS");

        for (const auto &v : visible) {
            const size_t level = pickFor(v, used);
            v.asset->groupsOf(level, [&](uint32_t first, uint32_t groups, bool alone) {
                if (drawn == mostPicked) return;
                out[drawn++] = {v.instance, first, count, uint32_t(alone) | uint32_t(level) << 1, v.margin};
                count += groups;
            });
        }
        if (report) printf("levels used %.2f splats %u groups %u tested %u settling %d visible %zu share %.2f picks %u of %zu fresh %.2f closest %.0f\n", used, lastSeen[0], lastSeen[1], count, settling, visible.size(), share, drawn, mostPicked, fresh, closest);
        head[0] = drawn;
        head[1] = count;
        head[2] = frame;
        memcpy(head + 3, &r.m_levelSharp, 4);
        return changed;
    }
};

void RayRenderer::initSplatPass() {
    if (m_livePass) m_livePass->resize();
    if (m_levelPass) m_levelPass->view.resize();
    if (!m_splatPass) {
        if (!m_splats)
            return;
        const auto &limits = m_window->physicalDeviceProperties()->limits;
        QFile file(QString::fromStdString(m_splats->path.string()));
        if (!file.open(QIODevice::ReadOnly) || !file.seek(m_splats->offset) ||
            limits.maxStorageBufferRange < m_splats->count * 128ull ||
            limits.maxComputeWorkGroupCount[0] < (m_splats->count + 255u) / 256u || !m_lensBuffer) {
            qWarning("Splat set unavailable or too large for this device: %s", qPrintable(file.fileName()));
            return;
        }
        m_splatPass = std::make_shared<SplatPass>(*this, *m_splats, file);
        m_splatPass->geometry = qEnvironmentVariableIntValue("RAY_SPLAT_GEOMETRY") != 0;
    }
    m_splatPass->resize();
    emit static_cast<RayWindow*>(m_window)->splatOverlayChanged(m_splatPass->geometry,
                                                               m_splatPass->view.gain > 0);
}
// Without a pipeline for photons nobody clears the buffer that a capture would read.
void RayRenderer::dropSplatCaustics() {
    if (m_splatPass) m_splatPass->view.gain = 0;
}

void RayRenderer::releaseSplatPassImages() {
    for (auto &pass : {m_splatPass, m_livePass})
        if (pass) pass->releaseImages();
    if (m_levelPass) m_levelPass->view.releaseImages();
}

// Draws from far to near in one go or, where much of what is shaded would be
// hidden, from near to far in batches. Between two batches, the pixels that are
// closed already get a mark, and the depth test then drops what lies behind.
void RayRenderer::rasterSplats(VkCommandBuffer cmd, SplatPass &p, VkFramebuffer target) {
    auto &v = p.view;
    // To compare: RAY_SPLAT_BATCHES from 1 to 16 draws as many of equal number, and
    // RAY_SPLAT_MARKS=0 waits between them as with marks, but draws none.
    static const uint32_t fixed = std::min(qEnvironmentVariable("RAY_SPLAT_BATCHES").toUInt(), mostBatches);
    static const bool marking = qEnvironmentVariable("RAY_SPLAT_MARKS") != "0";
    // What a mark drops is no wrong drop of the depth buffer, so there are none while these are counted.
    const bool may = p.batched.pass && !p.wrong && !std::exchange(p.batched.stale, false), plans = may && p.canCount && !fixed;
    const uint32_t batches = !may ? 1 : fixed ? fixed : plans && p.plan.next() ? mostBatches : 1;
    auto cuts = p.plan.cuts;
    if (batches != mostBatches || fixed)
        for (uint32_t k = 0; k <= mostBatches; ++k) cuts[k] = std::min(1., double(k) / batches);
    p.nearToFar = batches > 1;
    const uint32_t shares = p.nearToFar ? batches : 0; // 0 draws from far to near
    auto vk = m_devFuncs;
    auto push = [&] { vk->vkCmdPushConstants(cmd, p.layout, stages, 0, sizeof(v), &v); };
    auto barrier = [&](VkPipelineStageFlags from, VkAccessFlags src, VkPipelineStageFlags to,
                       VkAccessFlags dst) {
        VkMemoryBarrier b{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        b.srcAccessMask = src;
        b.dstAccessMask = dst;
        vk->vkCmdPipelineBarrier(cmd, from, to, 0, 1, &b, 0, nullptr, 0, nullptr);
    };
    constexpr auto compute = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
    constexpr auto read = VK_ACCESS_SHADER_READ_BIT, write = VK_ACCESS_SHADER_WRITE_BIT;
    vk->vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, p.layout, 0, 1, &p.set, 0, nullptr);
    barrier(VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT,
            VK_PIPELINE_STAGE_TRANSFER_BIT | compute, VK_ACCESS_TRANSFER_WRITE_BIT | write);
    if (p.batched.last.image && std::exchange(p.batched.empty, false)) {
        VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        b.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        b.newLayout = VK_IMAGE_LAYOUT_GENERAL;
        b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.image = p.batched.last.image;
        b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        vk->vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
        const VkClearColorValue black{};
        vk->vkCmdClearColorImage(cmd, b.image, b.newLayout, &black, 1, &b.subresourceRange);
        barrier(VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | compute, read | write);
    }
    vk->vkCmdFillBuffer(cmd, p.order.handle, 0, histogramBytes, 0);
    std::array<uint32_t, 20> starts{};
    for (uint32_t k = 0; k <= batches; ++k) starts[k] = uint32_t(cuts[k] * (1 << 24));
    barrier(VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
    vk->vkCmdUpdateBuffer(cmd, p.order.handle, startsAt, sizeof(starts), starts.data());
    barrier(VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, compute, read | write);
    vk->vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, p.sort);
    for (uint32_t i = 0; i < 3; i++) {
        if (i)
            barrier(compute, write, compute, read | write);
        v.pass = i | shares << 8;
        push();
        if (i != 1 && p.sizes) vk->vkCmdDispatchIndirect(cmd, p.sizes, 16);
        else vk->vkCmdDispatch(cmd, i == 1 ? 1 : (v.count + 255) / 256, 1, 1);
    }
    // The fragment shader reads the depth of the traced picture.
    barrier(compute, write, VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT | VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
            VK_ACCESS_INDIRECT_COMMAND_READ_BIT | read);
    if (p.wrong) p.readWrong(cmd);
    VkClearValue clear[3]{};
    for (auto k : {0, 1}) clear[k].color.float32[3] = 1; // all passes
    clear[2].depthStencil = {1, 0};
    VkRenderPassBeginInfo begin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    begin.renderPass = p.nearToFar ? p.batched.pass : p.pass;
    begin.framebuffer = p.nearToFar ? p.batched.framebuffer : target;
    begin.renderArea.extent = {v.width, v.height};
    begin.clearValueCount = p.hasDepth ? 3 : 2;
    begin.pClearValues = clear;
    const uint32_t firstQuery = plans || (may && p.logBatches && p.canCount) ? p.countBatches(cmd, batches, cuts) : UINT32_MAX;
    vk->vkCmdBeginRenderPass(cmd, &begin, VK_SUBPASS_CONTENTS_INLINE);
    VkViewport viewport{0, 0, float(v.width), float(v.height), 0, 1};
    vk->vkCmdSetViewport(cmd, 0, 1, &viewport);
    vk->vkCmdSetScissor(cmd, 0, 1, &begin.renderArea);
    vk->vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p.layout, 0, 1, &p.set, 0, nullptr);
    if (p.hasDepth) {
        vk->vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p.nearToFar ? p.batched.begin : p.traced);
        vk->vkCmdDraw(cmd, 3, 1, 0, 0);
    }
    for (uint32_t k = 0; k < batches; ++k) {
        if (k) {
            const VkMemoryBarrier drawn{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, betweenBatches.srcAccessMask, betweenBatches.dstAccessMask};
            const auto wait = [&] { vk->vkCmdPipelineBarrier(cmd, betweenBatches.srcStageMask, betweenBatches.dstStageMask, betweenBatches.dependencyFlags, 1, &drawn, 0, nullptr, 0, nullptr); };
            wait();
            if (marking) {
                vk->vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p.batched.mark);
                vk->vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p.batched.layout, 0, 1, &p.batched.set, 0, nullptr);
                vk->vkCmdPushConstants(cmd, p.batched.layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(p.sun), &p.sun);
                vk->vkCmdDraw(cmd, 3, 1, 0, 0);
            }
            wait(); // the next batch must not write what the marks still read
            if (marking) vk->vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p.layout, 0, 1, &p.set, 0, nullptr);
        }
        vk->vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p.nearToFar ? p.batched.project : p.project);
        v.pass = k | shares << 8;
        push();
        if (firstQuery != UINT32_MAX) vk->vkCmdBeginQuery(cmd, p.batched.shaded, firstQuery + k, 0);
        vk->vkCmdDrawIndirect(cmd, p.order.handle, k * sizeof(VkDrawIndirectCommand), 1, sizeof(VkDrawIndirectCommand));
        if (firstQuery != UINT32_MAX) vk->vkCmdEndQuery(cmd, p.batched.shaded, firstQuery + k);
    }
    if (p.wrong) p.countWrong(cmd);
    vk->vkCmdEndRenderPass(cmd);
}

void RayRenderer::scheduleProbes(VkCommandBuffer cmd) {
    auto &jobs = m_field.probes;
    for (auto &t : jobs.targets) t.diameter = 0;
    if (!m_probeRoots.empty()) {
        const auto boxes = m_csgScene.computeRootAABBs();
        for (auto i : m_probeRoots)
            jobs.request(m_csgScene.roots()[i], boxes[i].center(), boxes[i].diagonal());
    }
    for (size_t i = 0; i < m_meshInstances.size(); ++i) {
        if (!m_meshInstances[i].updateProbe) continue;
        const auto &inst = m_uploadedInstances[i];
        const auto bounds = worldBounds(inst.meshId, inst.worldFromLocal);
        parametric::Vec3 lo{bounds.lo[0], bounds.lo[1], bounds.lo[2]};
        parametric::Vec3 hi{bounds.hi[0], bounds.hi[1], bounds.hi[2]};
        jobs.request(m_csgScene.nodeCount()+i, (lo+hi)*.5f, (hi-lo).length());
    }
    parametric::Vec3 eye;
    m_camera.getPosition(eye.x, eye.y, eye.z);
    auto forward = m_camera.forward();
    auto &p = *m_splatPass;
    auto &v = p.view;
    if (!jobs.schedule(eye, {forward.x(), forward.y(), forward.z()}, v.height/m_camera.filmScale)) return;

    // Inverse of the cubemap addressing in escapedRadiance. Only project the PLY.
    // Native objects are still intersected along the actual ray.
    static const QVector3D normal[] = {{1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1}};
    static const QVector3D right[] = {{0,0,-1},{0,0,1},{1,0,0},{1,0,0},{1,0,0},{-1,0,0}};
    const auto saved = v;
    v.eye = {jobs.origin.x,jobs.origin.y,jobs.origin.z};
    v.forward = normal[jobs.face];
    v.right = right[jobs.face];
    v.down = QVector3D::crossProduct(v.right,v.forward);
    v.width = v.height = jobs.side;
    v.focal = jobs.side*.5f;
    v.plane = {};
    rasterSplats(cmd,p,p.probe);
    v = saved;

    VkImageMemoryBarrier ready{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    ready.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    ready.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    ready.oldLayout = VK_IMAGE_LAYOUT_GENERAL;
    ready.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    ready.srcQueueFamilyIndex = ready.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    ready.image = p.layers[3].image;
    ready.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
    m_devFuncs->vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
        VK_PIPELINE_STAGE_TRANSFER_BIT,0,0,nullptr,0,nullptr,1,&ready);
    VkBufferImageCopy region{};
    region.bufferOffset = cameraHeader + 4ull*(jobs.scratch+jobs.face*jobs.faceWords);
    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};
    region.imageExtent = {jobs.side,jobs.side,1};
    m_devFuncs->vkCmdCopyImageToBuffer(cmd,ready.image,ready.newLayout,m_cameraHistoryBuffer,1,&region);
    VkMemoryBarrier done{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    done.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    done.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    m_devFuncs->vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                                    0,1,&done,0,nullptr,0,nullptr);
    if (jobs.face == 5) {
        ++m_field.pose;
        if (qEnvironmentVariableIsSet("RAY_FIELD_DUMP"))
            printf("Probe owner %u at %.3f %.3f %.3f, field frame %u\n",jobs.active,
                   jobs.origin.x,jobs.origin.y,jobs.origin.z,m_field.frame);
    }
    jobs.finishFace(m_field.pose);
}

void RayRenderer::recordSplatPass(VkCommandBuffer cmd, const RayPushConstants &pc) {
    auto &p = *m_splatPass;
    auto &v = p.view;
    auto vk = m_devFuncs;
    v.eye = {pc.camPosX, pc.camPosY, pc.camPosZ};
    v.focal = pc.height / m_camera.filmScale;
    v.right = m_camera.right();
    v.down = -m_camera.up();
    v.forward = m_camera.forward();
    v.meshes = pc.numMeshes;
    auto push = [&] { vk->vkCmdPushConstants(cmd, p.layout, stages, 0, sizeof(v), &v); };
    auto barrier = [&](VkPipelineStageFlags from, VkAccessFlags src, VkPipelineStageFlags to,
                       VkAccessFlags dst) {
        VkMemoryBarrier b{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        b.srcAccessMask = src;
        b.dstAccessMask = dst;
        vk->vkCmdPipelineBarrier(cmd, from, to, 0, 1, &b, 0, nullptr, 0, nullptr);
    };
    constexpr auto compute = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
    constexpr auto read = VK_ACCESS_SHADER_READ_BIT, write = VK_ACCESS_SHADER_WRITE_BIT;
    vk->vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, p.layout, 0, 1, &p.set, 0, nullptr);
    auto plane = p.mirrorPlane(v.eye);
    if (p.dirty || p.previous != m_camera || p.previousPlane != plane) {
        p.previous = m_camera;
        p.previousPlane = plane;
        p.dirty = false;
        if (p.reflected) {
            // Reflect the whole camera basis, including its handedness. The
            // same screen coordinate then addresses both projected views.
            View saved = v;
            v.plane = plane;
            auto n = plane.toVector3D();
            auto reflect = [&](QVector3D d) { return d - 2 * QVector3D::dotProduct(d, n) * n; };
            v.eye = reflect(v.eye) - 2 * plane.w() * n;
            v.right = reflect(v.right);
            v.down = reflect(v.down);
            v.forward = reflect(v.forward);
            rasterSplats(cmd, p, p.reflected);
            v = saved;
            barrier(VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                    VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
        }
        v.plane = {};
        rasterSplats(cmd, p, p.framebuffer);
    }
    v.plane = plane;
    barrier(compute, write, compute, read | write);
    vk->vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, p.resolve);
    const bool inspect = p.geometry && !m_window->property("splatExport").toBool();
    if (inspect) {
        // Reuse the depth pass's last normal word and the already consumed
        // sort histogram. This path only runs while inspecting contacts.
        v.pass = 4;
        push();
        vk->vkCmdDispatch(cmd, (pc.width+15)/16, (pc.height+15)/16, 1);
        const auto triangles = m_physics ? m_physics->contactTriangles() : std::vector<float>{};
        const auto count = v.count;
        v.pass = 5;
        for (size_t start=0; start<triangles.size(); ) {
            const size_t floats = std::min<size_t>(9*1800, triangles.size()-start);
            barrier(VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT,
                    VK_PIPELINE_STAGE_TRANSFER_BIT | compute, VK_ACCESS_TRANSFER_WRITE_BIT | read | write);
            vk->vkCmdUpdateBuffer(cmd,p.order.handle,16,floats*sizeof(float),triangles.data()+start);
            barrier(VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, compute, read);
            v.count = floats/9;
            push();
            vk->vkCmdDispatch(cmd,(v.count+255)/256,1,1);
            start += floats;
        }
        v.count = count;
        barrier(compute, write, compute, read | write);
    }
    v.pass = inspect ? 3u : 0u;
    // Resolve reads display-space splats. Convert the linear metal
    // reflectance using the same gamma as the camera shader.
    const auto axis = v.x;
    if (p.reflected) {
        const auto &m = m_materials.materials()[p.mirrorMaterial];
        v.x = {m.r, m.g, m.b};
    }
    push();
    v.x = axis;
    vk->vkCmdDispatch(cmd, (pc.width + 15) / 16, (pc.height + 15) / 16, 1);
}

bool RayRenderer::setSplatOverlay(bool geometry, bool on) {
    if (!m_splatPass) return false;
    if (geometry) {
        if (!m_splats->surface && !m_physics) return false;
        m_splatPass->geometry = on;
    } else {
        if (!m_splats->surface || !m_causticsActive) return false;
        m_splatPass->view.gain = on ? 12 : 0;
    }
    emit static_cast<RayWindow*>(m_window)->splatOverlayChanged(m_splatPass->geometry,
                                                               m_splatPass->view.gain > 0);
    m_window->requestUpdate();
    return true;
}

bool RayRenderer::splatOverlay(bool geometry) const {
    return m_splatPass && (geometry ? m_splatPass->geometry : m_splatPass->view.gain > 0);
}

// Place Gaussians on every matte mesh. This takes seconds, so the result
// arrives on a worker thread while the traced picture stays up.
bool RayRenderer::canShowSplats() const {
    if (m_field.room || m_splatPass || !m_lensBuffer) return false;
    const auto matte = [&](uint32_t id) {
        if (id >= m_materials.materials().size()) return false; // clouds are no surface
        const auto type = parametric::MaterialType(m_materials.materials().at(id).type);
        return type == parametric::MaterialType::Diffuse || type >= parametric::MaterialType::Checker;
    };
    return std::any_of(m_meshInstances.begin(), m_meshInstances.end(), [&](const auto &inst) {
        if (inst.materialId != UINT32_MAX) return matte(inst.materialId);
        const auto &range = m_meshRanges[inst.meshId];
        return std::any_of(m_meshTriangles.begin() + range.triBase, m_meshTriangles.begin() + range.triBase + range.triCount,
                           [&](const auto &t) { return matte(t.materialId); });
    });
}

void RayRenderer::placeSplats() {
    if (m_placing.valid()) return; // adoptSplats checks the count again
    m_placedBudget = m_splatBudget;
    // Every copy of a mesh shares one placement. The budget follows area.
    struct Asset {
        QMatrix4x4 back;
        std::vector<SplatPlacement::Facet> facets;
        std::vector<ImageCorners> images; // by the face of a facet
        std::vector<std::pair<uint32_t, uint32_t>> copies; // instance, its material
        double area = 0;
    };
    std::map<uint32_t, Asset> assets;
    double total = 0;
    std::vector<std::pair<uint32_t, uint32_t>> instances;
    for (const auto &inst : m_meshInstances) instances.push_back({inst.meshId, inst.materialId});
    for (uint32_t i = 0; i < m_meshInstances.size(); ++i) {
        const auto &inst = m_meshInstances[i];
        if (inst.materialId != UINT32_MAX && inst.materialId >= m_materials.materials().size()) continue; // clouds are no surface
        auto &asset = assets[inst.meshId];
        asset.copies.push_back({i, inst.materialId});
        float m[12];
        inst.xform.worldFromLocal(m);
        const QMatrix4x4 move(m[0], m[1], m[2], m[3], m[4], m[5], m[6], m[7], m[8], m[9], m[10], m[11], 0, 0, 0, 1);
        if (asset.copies.size() == 1) {
            asset.back = move.inverted();
            const auto &range = m_meshRanges[inst.meshId];
            for (uint32_t t = range.triBase; t < range.triBase + range.triCount; ++t) {
                const auto &tri = m_meshTriangles[t];
                auto corner = [&](uint32_t v) {
                    const auto &p = m_meshVertices[v];
                    return move.map(QVector3D(p.px, p.py, p.pz));
                };
                SplatPlacement::Facet f{corner(tri.v0), corner(tri.v1), corner(tri.v2), {}, 0, tri.materialId};
                f.normal = QVector3D::crossProduct(f.b - f.a, f.c - f.a).normalized();
                if (f.normal.isNull()) continue;
                const auto &v = m_meshVertices[tri.v0];
                if (QVector3D::dotProduct(f.normal, move.mapVector(QVector3D(v.nx, v.ny, v.nz))) < 0) f.normal *= -1;
                asset.area += .5 * QVector3D::crossProduct(f.b - f.a, f.c - f.a).length();
                f.face = uint32_t(asset.images.size());
                const auto &b = m_meshVertices[tri.v1], &c = m_meshVertices[tri.v2];
                asset.images.push_back({f.a, f.b, f.c, {v.u, v.v}, {b.u, b.v}, {c.u, c.v}});
                asset.facets.push_back(f);
            }
        }
        total += asset.area;
    }
    std::vector<char> matte;
    std::vector<QString> pictures; // by material
    for (const auto &m : m_materials.materials()) {
        const bool textured = m.type == uint32_t(parametric::MaterialType::Diffuse) && m.baseMap;
        pictures.push_back(textured ? QString::fromStdString(m_materials.images().at(m.baseMap - 1).color) : QString());
        matte.push_back(m.type == uint32_t(parametric::MaterialType::Diffuse) ||
                        m.type >= uint32_t(parametric::MaterialType::Checker));
    }
    const auto &limits = m_window->physicalDeviceProperties()->limits;
    const size_t room = std::min<size_t>(limits.maxStorageBufferRange / sizeof(LiveSplat),
                                         256ull * limits.maxComputeWorkGroupCount[0]);
    m_placing = std::async(std::launch::async, [assets = std::move(assets), matte = std::move(matte), pictures = std::move(pictures), total, room, budget = m_splatBudget,
                                                 instances = std::move(instances), stop = m_stopPlacing]() mutable {
        Placement done{{}, std::move(instances)};
        auto &out = done.splats;
        // Light changes later, so only the pictures count as detail.
        std::vector<QImage> images;
        for (const auto &path : pictures)
            images.push_back(path.isEmpty() ? QImage() : QImage(path).convertToFormat(QImage::Format_RGB32));
        for (auto &[mesh, asset] : assets) {
            const SplatPlacement::Shade detail = [&, corners = &asset.images](const auto &at, auto &color) {
                color.clear();
                for (const auto &s : at) {
                    const auto &image = images.at(s.material);
                    color.push_back(image.isNull() ? QVector3D(.5f, .5f, .5f) : corners->at(s.face).color(image, s.position));
                }
                return !*stop;
            };
            const auto own = std::partition(asset.facets.begin(), asset.facets.end(), [&](const auto &f) {
                return std::any_of(asset.copies.begin(), asset.copies.end(), [&](const auto &copy) {
                    return matte.at(copy.second == UINT32_MAX ? f.material : copy.second);
                });
            });
            asset.facets.erase(own, asset.facets.end());
            std::deque<SplatPlacement::Sample> model;
            if (asset.facets.empty() ||
                !SplatPlacement::cover(asset.facets, size_t(std::max(1., double(budget) * asset.area / total)), detail, model)) continue;
            for (const auto &[instance, material] : asset.copies)
                for (const auto &s : model) {
                    const uint32_t id = material == UINT32_MAX ? s.material : material;
                    if (!matte.at(id) || out.size() == room) continue;
                    LiveSplat live{};
                    const auto at = asset.back.map(s.position), n = asset.back.mapVector(s.normal).normalized();
                    const QVector3D axes[] = {asset.back.mapVector(s.tangent * s.sigma),
                                              asset.back.mapVector(QVector3D::crossProduct(s.normal, s.tangent) * s.across),
                                              asset.back.mapVector(s.normal * (.1f * std::min(s.sigma, s.across)))};
                    for (int i = 0, k = 0; i < 3; ++i) {
                        live.at[i] = at[i];
                        for (int j = i; j < 3; ++j, ++k)
                            for (const auto &a : axes) live.shape[k] += a[i] * a[j];
                    }
                    live.normal = packNormal(n);
                    live.surface = 0x80000000u | instance;
                    live.material = id;
                    out.push_back(live);
                }
        }
        return done;
    });
}

bool RayRenderer::setSplatCount(uint32_t count) {
    m_splatBudget = count;
    emit static_cast<RayWindow *>(m_window)->liveSplatsChanged(m_showSplats, m_splatBudget, m_splatSize);
    if (m_showSplats && count != m_placedBudget) placeSplats();
    markCameraMotion();
    return true;
}

bool RayRenderer::showSplats(bool on) {
    if (on && !canShowSplats()) return false;
    m_showSplats = on;
    if (on && (!m_livePass || m_placedBudget != m_splatBudget)) placeSplats();
    emit static_cast<RayWindow *>(m_window)->liveSplatsChanged(on, m_splatBudget, m_splatSize);
    markCameraMotion();
    return true;
}

uint32_t RayRenderer::liveSplatCount() const { return m_livePass->view.count; }

bool RayRenderer::setSplatSize(float size) {
    m_splatSize = size;
    emit static_cast<RayWindow *>(m_window)->liveSplatsChanged(m_showSplats, m_splatBudget, m_splatSize);
    markCameraMotion();
    return true;
}

// Take a finished placement before the frame records anything.
void RayRenderer::adoptSplats() {
    if (!m_placing.valid() || m_placing.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
    auto [placed, instances] = m_placing.get();
    if (m_placedBudget != m_splatBudget) placeSplats();
    if (placed.empty()) {
        qWarning("No Gaussians could be placed on this scene");
        m_showSplats = false;
        emit static_cast<RayWindow *>(m_window)->liveSplatsChanged(false, m_splatBudget, m_splatSize);
        return;
    }
    m_devFuncs->vkDeviceWaitIdle(m_window->device());
    if (m_livePass) m_livePass->releaseImages();
    m_livePass.reset(); // before the new one takes as much again
    m_livePass = std::make_shared<SplatPass>(*this, placed);
    m_livePass->resize();
    m_placed = std::move(instances);
    m_meshDirty = true; // tell the shader which meshes the Gaussians cover
    bindLiveSplats();
    printf("Live splats: %zu Gaussians\n", placed.size());
    fflush(stdout); // scripts wait for this line
    markCameraMotion();
}

// Bindings 19 and 20 of ray.comp. Without live Gaussians nothing reads them.
void RayRenderer::bindLiveSplats() {
    if (m_field.room) return;
    const SplatPass *pass = m_levelPass ? &m_levelPass->view : m_livePass.get();
    const VkBuffer buffers[] = {pass ? pass->centers.handle : m_gaussianBuffer, pass ? pass->shapes.handle : m_gaussianBuffer,
                                m_levelPass ? m_levelPass->splats.handle : m_gaussianBuffer,
                                m_levelPass ? m_levelPass->picks.handle : m_gaussianBuffer,
                                m_levelPass ? m_levelPass->view.samples.handle : m_gaussianBuffer,
                                m_levelPass ? m_levelPass->seen.handle : m_gaussianBuffer,
                                m_levelPass ? m_levelPass->groups.handle : m_gaussianBuffer,
                                m_worldTree ? m_worldTree->sun : m_gaussianBuffer,
                                m_worldTree ? m_worldTree->shade : m_gaussianBuffer};
    static constexpr uint32_t binding[] = {19, 20, 25, 26, 27, 28, 29, 31, 32};
    for (uint32_t i = 0; i < std::size(buffers); ++i) {
        const VkDescriptorBufferInfo info{buffers[i], 0, VK_WHOLE_SIZE};
        VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        write.dstSet = m_descriptorSet;
        write.dstBinding = binding[i];
        write.descriptorCount = 1;
        write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        write.pBufferInfo = &info;
        m_devFuncs->vkUpdateDescriptorSets(m_window->device(), 1, &write, 0, nullptr);
    }
}

void RayRenderer::recordLiveSplats(VkCommandBuffer cmd, RayPushConstants pc) {
    auto &p = *m_livePass;
    auto &v = p.view;
    auto vk = m_devFuncs;
    constexpr auto compute = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
    constexpr auto read = VK_ACCESS_SHADER_READ_BIT, write = VK_ACCESS_SHADER_WRITE_BIT;
    auto barrier = [&](VkPipelineStageFlags from, VkAccessFlags src, VkPipelineStageFlags to, VkAccessFlags dst) {
        VkMemoryBarrier b{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        b.srcAccessMask = src;
        b.dstAccessMask = dst;
        vk->vkCmdPipelineBarrier(cmd, from, to, 0, 1, &b, 0, nullptr, 0, nullptr);
    };
    auto light = [&](uint32_t pass) {
        pc.updateGI = pass;
        pc.sliceIndex = v.count;
        vk->vkCmdPushConstants(cmd, m_pipelineLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pc), &pc);
        vk->vkCmdDispatch(cmd, (v.count + 255) / 256, 1, 1);
        barrier(compute, write, compute | VK_PIPELINE_STAGE_VERTEX_SHADER_BIT, read | write);
    };
    barrier(compute, write, compute, read | write);
    if (!p.age) {
        const VkBufferCopy all{0, 0, v.count * sizeof(LiveSplat)};
        vk->vkCmdCopyBuffer(cmd, p.staging.handle, p.shapes.handle, 1, &all);
        barrier(VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, compute, read | write);
        light(18);
    } else if (p.age == uint32_t(m_window->concurrentFrameCount()) + 1) {
        vk->vkDestroyBuffer(p.device, p.staging.handle, nullptr);
        vk->vkFreeMemory(p.device, p.staging.memory, nullptr);
        p.staging = {};
    }
    ++p.age;
    light(17);
    v.eye = {pc.camPosX, pc.camPosY, pc.camPosZ};
    v.focal = pc.height / m_camera.filmScale;
    v.right = m_camera.right();
    v.down = -m_camera.up();
    v.forward = m_camera.forward();
    v.gain = m_splatSize;
    rasterSplats(cmd, p, p.framebuffer);
    barrier(VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | compute, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | write,
            compute, read | write);
    vk->vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, p.layout, 0, 1, &p.set, 0, nullptr);
    vk->vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, p.resolve);
    v.pass = 6;
    vk->vkCmdPushConstants(cmd, p.layout, stages, 0, sizeof(v), &v);
    vk->vkCmdDispatch(cmd, (pc.width + 15) / 16, (pc.height + 15) / 16, 1);
}

// Write the same binary Gaussian PLY layout that the scene reader accepts.
// Retain source SH and covariance exactly, transforming new samples into
// the resource frame. A synthetic-only bake uses scene coordinates.
struct RayRenderer::SplatWriter {
    QSaveFile file;
    qint64 countOffset;
    uint32_t count = 0;
    SplatSweep sweep;
    explicit SplatWriter(const QString &path) : file(path) {}
};

bool RayRenderer::exportSplats(const QString &path, QSize size, void* staging, uint32_t skyCount,
                               const std::function<bool(uint32_t, uint32_t)>& settle,
                               const std::function<bool(uint32_t, uint32_t)>& trace) {
    const auto *source = m_splats ? &*m_splats : nullptr;
    const auto rest = source ? 3 * (source->coefficients - 1) : 45u;
    float x, y, z;
    m_camera.getPosition(x, y, z);
    auto inverse = [&](QVector3D v) {
        if (!source)
            return v;
        QVector3D p;
        for (int i = 0; i < 3; ++i) {
            auto a = source->axes[i];
            p += v[i] * QVector3D(a.x, a.y, a.z);
        }
        return p;
    };
    auto eye = QVector3D(x, y, z);
    if (source)
        eye -= QVector3D(source->at.x, source->at.y, source->at.z);
    float scale = source ? 1.f / source->scale : 1.f;
    if (!m_writer) {
        m_writer = std::make_shared<SplatWriter>(path);
        auto &out = m_writer->file;
        if (!out.open(QIODevice::WriteOnly))
            return false;
        QByteArray header = "ply\nformat binary_little_endian 1.0\nelement vertex ";
        m_writer->countOffset = header.size();
        header += "0000000000\n";
        // Keep the first camera with the bake, even for a multi-view file.
        auto target = m_camera.target();
        if (source) target -= QVector3D(source->at.x, source->at.y, source->at.z);
        header += "comment ray_camera_v1";
        for (auto position : {eye, target}) {
            const auto local = scale * inverse(position);
            for (int i = 0; i < 3; ++i) header += ' ' + QByteArray::number(local[i], 'g', 9);
        }
        header += ' ' + QByteArray::number(24.f / m_camera.filmScale, 'g', 9) + '\n';
        const uint32_t sky = source ? source->skyCount : skyCount;
        if (sky) header += "comment ray_sky_v1 " + QByteArray::number(sky) + '\n';
        auto property = [&](QByteArray name) { header += "property float " + name + "\n"; };
        for (auto k : {"x", "y", "z", "nx", "ny", "nz", "f_dc_0", "f_dc_1", "f_dc_2"})
            property(k);
        for (unsigned i = 0; i < rest; ++i)
            property("f_rest_" + QByteArray::number(i));
        for (auto k : {"opacity", "scale_0", "scale_1", "scale_2", "rot_0", "rot_1", "rot_2", "rot_3"})
            property(k);
        header += "end_header\n";
        if (out.write(header) != header.size())
            return false;
        if (source) {
            QFile in(QString::fromStdString(source->path.string()));
            if (QFileInfo(in) == QFileInfo(path) || !in.open(QIODevice::ReadOnly) || !in.seek(source->offset))
                return false;
            qint64 left = source->count * source->stride();
            while (left > 0) {
                auto block = in.read(std::min<qint64>(left, 4 << 20));
                if (block.isEmpty() || out.write(block) != block.size())
                    return false;
                left -= block.size();
            }
            m_writer->count = source->count;
        }
    }
    auto &writer = *m_writer;
    auto &out = writer.file;
    QByteArray block;
    block.reserve(1 << 20);
    const auto& limits = m_window->physicalDeviceProperties()->limits;
    const uint32_t limit = std::min({65535u * 256u, limits.maxStorageBufferRange / 128u,
                                     limits.maxComputeWorkGroupCount[0] * 256u});
    auto append = [&](QVector3D pos, QVector3D n, QVector3D view, float sigma,
                      SplatAppearance& appearance, QVector3D along = {}, float across = 0) {
        const bool placedAxes = !along.isNull();
        auto tangent = placedAxes ? along : QVector3D::crossProduct(n, view);
        if (tangent.lengthSquared() < 1.e-8f) {
            const auto axis = std::abs(n.x()) < .9f ? QVector3D(1,0,0) : QVector3D(0,1,0);
            tangent = QVector3D::crossProduct(n, axis);
        }
        tangent.normalize();
        auto q = QQuaternion::fromAxes(tangent, QVector3D::crossProduct(n, tangent), n).normalized();
        float row[62] = {pos.x(), pos.y(), pos.z(), n.x(), n.y(), n.z()};
        if (!appearance.encode(row+6,1+rest/3)) return false;
        float *tail = row + 9 + rest;
        sigma = std::max(1.e-9f, sigma);
        tail[0] = 4.6f;
        tail[1] = std::log(sigma);
        tail[2] = std::log(placedAxes ? std::max(1.e-9f, across)
                                      : sigma / std::max(.2f, std::abs(QVector3D::dotProduct(n, view))));
        tail[3] = std::log(.1f * (placedAxes ? std::min(sigma, across) : sigma));
        tail[4] = q.scalar();
        tail[5] = q.x();
        tail[6] = q.y();
        tail[7] = q.z();
        block.append(reinterpret_cast<const char *>(row), (17 + rest) * 4);
        if (++writer.count > limit) {
            qWarning("Too many splats for this device, reduce the resolution");
            return false;
        }
        if (block.size() >= (1 << 20)) {
            if (out.write(block) != block.size()) return false;
            block.clear();
        }
        return true;
    };
    // The complete sky is sampled once at the first pose. Put it before
    // the surfaces so later round trips can copy the same prefix intact.
    if (skyCount) {
        const auto target = m_camera.target();
        const float radius = std::clamp(512.f * m_camera.distance(), 512.f, 12000.f);
        const float sigma = radius * std::sqrt(4.f * float(M_PI) / skyCount);
        const float* sky = static_cast<const float*>(staging) + 4 * size.width() * size.height();
        for (uint32_t i = 0; i < skyCount; ++i) {
            const auto* p = sky + 4*i;
            const QVector3D d(p[0], p[1], p[2]);
            const auto* rgb = reinterpret_cast<const unsigned char*>(p+3);
            SplatAppearance appearance(1);
            appearance.observe(d,QVector3D(rgb[0],rgb[1],rgb[2])/255.f,1.f);
            if (!append(target + d * radius, -d, d, sigma, appearance)) return false;
        }
        printf("Sweep sky: %u environment Gaussians\n", skyCount);
    }
    auto& samples = writer.sweep.samples;
    // Placement experiment. RAY_SPLAT_LATE shades every sample after the last
    // view, with the diffuse field settled at the samples themselves.
    // RAY_SPLAT_PLACE=count also replaces the camera's samples with that many
    // points taken from the geometry.
    const int placed = qEnvironmentVariableIntValue("RAY_SPLAT_PLACE");
    const bool late = placed > 0 || qEnvironmentVariableIsSet("RAY_SPLAT_LATE");
    const size_t first = late ? 0 : samples.size();
    if (writer.count > limit) return false;
    const size_t budget = std::min(samples.size() + limit - writer.count, m_bakeViews > 1 ?
                                   SplatSweep::capacity : size_t(limit));
    if (placed <= 0 && !writer.sweep.collect(m_camera, size, static_cast<const SplatHit*>(staging),
                              m_bakeView, m_bakeViews, budget)) return false;

    if (late && m_bakeView+1 < m_bakeViews) return out.write(block) == block.size();
    // Asset experiment. RAY_SPLAT_ASSET places Gaussians once on each mesh,
    // without looking at light, and gives every instance a copy of them.
    const bool assets = placed > 0 && qEnvironmentVariableIsSet("RAY_SPLAT_ASSET");
    // Triangles from every mesh instance, facing whichever side is lit.
    std::vector<SplatPlacement::Facet> facets;
    // Points close enough together to reach every light field patch.
    auto coverFacets = [&](bool bothSides) {
        samples.clear();
        for (const auto& f : facets) {
            const float longest = std::max({(f.b-f.a).length(),(f.c-f.b).length(),(f.a-f.c).length()});
            const int n = std::clamp(int(std::ceil(longest/.2f)),1,64);
            for (int i=0; i<n; ++i)
                for (int j=0; j<n-i; ++j) {
                    const QVector3D p = f.a+(i+1/3.f)/n*(f.b-f.a)+(j+1/3.f)/n*(f.c-f.a);
                    for (float side : {1.f,-1.f})
                        if (side > 0 || bothSides)
                            samples.push_back({p,side*f.normal,-side*f.normal,.1f,f.surface,f.material,{},0});
                }
        }
    };
    if (placed > 0 && !m_meshInstances.empty()) {
        if (!m_csgScene.roots().empty() || m_floor.enabled || !qEnvironmentVariableIsSet("RAY_SPLAT_DETAIL")) {
            qWarning("Mesh placement needs RAY_SPLAT_DETAIL and a scene of meshes alone");
            return false;
        }
        for (uint32_t i=0; i<m_meshInstances.size(); ++i) {
            const auto& inst = m_meshInstances[i];
            const auto& range = m_meshBounds.at(inst.meshId);
            float m[12];
            inst.xform.worldFromLocal(m);
            auto world = [&](uint32_t v) {
                const auto& p = m_meshVertices[v];
                return QVector3D(m[0]*p.px+m[1]*p.py+m[2]*p.pz+m[3], m[4]*p.px+m[5]*p.py+m[6]*p.pz+m[7],
                                 m[8]*p.px+m[9]*p.py+m[10]*p.pz+m[11]);
            };
            for (uint32_t t=range.firstTriangle; t<range.firstTriangle+range.triangleCount; ++t) {
                const auto& tri = m_meshTriangles[t];
                SplatPlacement::Facet f{world(tri.v0),world(tri.v1),world(tri.v2),{},0x80000000u|i,
                                        inst.materialId == UINT32_MAX ? tri.materialId : inst.materialId};
                f.normal = QVector3D::crossProduct(f.b-f.a,f.c-f.a).normalized();
                if (f.normal.isNull()) continue;
                // An asset cannot wait for light to choose its outer side.
                const auto& v = m_meshVertices[tri.v0];
                if (assets && QVector3D::dotProduct(f.normal,QVector3D(m[0]*v.nx+m[1]*v.ny+m[2]*v.nz,
                        m[4]*v.nx+m[5]*v.ny+m[6]*v.nz, m[8]*v.nx+m[9]*v.ny+m[10]*v.nz)) < 0) f.normal *= -1;
                facets.push_back(f);
            }
        }
        coverFacets(true);
        printf("Mesh placement: %zu triangles\n", facets.size());
    } else if (placed > 0) {
        SplatPlacement placement;
        if (!placement.load(m_csgScene) || m_floor.enabled) {
            qWarning("RAY_SPLAT_PLACE supports separate boxes and spheres only");
            return false;
        }
        printf("Placed from geometry at spacing %.5f\n", placement.fit(placed, samples));
    }
    auto settleSamples = [&] {
        // One request per half patch is enough to reach every patch.
        std::set<std::array<int,7>> seen;
        auto points = static_cast<SplatProbe*>(staging);
        const size_t room = size_t(size.width())*size.height()/3;
        size_t count = 0;
        for (const auto& s : samples) {
            auto cell = [&](float v) { return int(std::floor(v/(facets.empty() ? .12f : .2f))); };
            auto side = [](float v) { return int(std::lround(4*v)); };
            if (!seen.insert({int(s.surface),cell(s.position.x()),cell(s.position.y()),cell(s.position.z()),
                              side(s.normal.x()),side(s.normal.y()),side(s.normal.z())}).second) continue;
            if (count == room) { qWarning("Too many diffuse patches to settle"); return false; }
            points[count++] = {s.position,s.surface,s.normal,s.material,s.ray,0.f};
        }
        const int rounds = qEnvironmentVariableIntValue("RAY_SPLAT_LATE");
        if (count && !settle(uint32_t(count), rounds > 1 ? rounds : 3000)) return false;
        printf("Settled the diffuse field at %zu points\n", count);
        return true;
    };
    if (late && !settleSamples()) return false;
    if (placed > 0 && qEnvironmentVariableIsSet("RAY_SPLAT_DETAIL")) {
        using parametric::MaterialType;
        const auto& mats = m_materials.materials();
        auto points = static_cast<SplatProbe*>(staging);
        const size_t room = std::min<size_t>(size_t(size.width())*size.height()/3,196608);
        auto shade = [&](const std::vector<SplatPlacement::Sample>& at, std::vector<QVector3D>& color) {
            color.clear();
            for (size_t start=0; start<at.size(); start+=room) {
                const size_t n = std::min(room,at.size()-start);
                for (size_t i=0; i<n; ++i) {
                    const auto& s = at[start+i];
                    points[i] = {s.position,s.surface,s.normal,s.material,s.ray,0.f};
                }
                if (!trace(uint32_t(n),16)) return false;
                for (size_t i=0; i<n; ++i) {
                    const auto& mat = mats.at(points[i].material);
                    QVector3D c = QVector3D(mat.r,mat.g,mat.b)*(points[i].position+points[i].normal+points[i].ray);
                    // Judge detail as it is displayed, like displayRGB in ray.comp.
                    const float peak = std::max({c.x(),c.y(),c.z()});
                    if (m_lights.sun.intensity > 0 && peak > .75f) c *= (.75f+.25f*(peak-.75f)/(peak-.5f))/peak;
                    for (int k=0; k<3; ++k) c[k] = std::pow(std::clamp(c[k],0.f,1.f),1/2.2f);
                    color.push_back(c);
                }
            }
            return true;
        };
        auto kind = [&](uint32_t material) {
            const auto type = MaterialType(mats.at(material).type);
            return type == MaterialType::Diffuse ? SplatPlacement::Shaded
                 : type == MaterialType::Emissive ? SplatPlacement::Flat : SplatPlacement::Even;
        };
        SplatPlacement placement;
        if (assets && !facets.empty()) {
            auto matrix = [&](uint32_t instance) {
                float m[12];
                m_meshInstances[instance].xform.worldFromLocal(m);
                return QMatrix4x4(m[0],m[1],m[2],m[3],m[4],m[5],m[6],m[7],m[8],m[9],m[10],m[11],0,0,0,1);
            };
            std::map<uint32_t,std::vector<uint32_t>> copies;
            std::vector<double> area(m_meshInstances.size());
            double total = 0;
            for (uint32_t i=0; i<m_meshInstances.size(); ++i) copies[m_meshInstances[i].meshId].push_back(i);
            for (const auto& f : facets) {
                const double a = .5*QVector3D::crossProduct(f.b-f.a,f.c-f.a).length();
                area[f.surface & 0x7fffffffu] += a;
                total += a;
            }
            auto plain = [&](const std::vector<SplatPlacement::Sample>& at, std::vector<QVector3D>& color) {
                color.assign(at.size(),QVector3D(.5f,.5f,.5f));
                return true;
            };
            samples.clear();
            for (const auto& [mesh, instances] : copies) {
                std::vector<SplatPlacement::Facet> own;
                for (const auto& f : facets)
                    if ((f.surface & 0x7fffffffu) == instances[0]) own.push_back(f);
                std::deque<SplatPlacement::Sample> model;
                if (own.empty()) continue;
                if (!SplatPlacement::cover(own,size_t(std::max(1.,placed*area[instances[0]]/total)),plain,model)) return false;
                const auto back = matrix(instances[0]).inverted();
                for (uint32_t i : instances) {
                    const auto move = matrix(i)*back;
                    const float size = move.mapVector(QVector3D(1,0,0)).length();
                    for (auto s : model) {
                        s.position = move.map(s.position);
                        s.normal = move.mapVector(s.normal).normalized();
                        s.ray = -s.normal;
                        s.tangent = move.mapVector(s.tangent).normalized();
                        s.sigma *= size;
                        s.across *= size;
                        s.surface = 0x80000000u|i;
                        if (m_meshInstances[i].materialId != UINT32_MAX) s.material = m_meshInstances[i].materialId;
                        samples.push_back(s);
                    }
                }
                printf("Asset %u: %zu Gaussians, %zu copies\n", mesh, model.size(), instances.size());
            }
            if (!settleSamples()) return false;
            // How long one relighting of every copy takes on the GPU.
            QElapsedTimer clock;
            clock.start();
            size_t lit = 0;
            for (size_t start=0; start<samples.size(); start+=room) {
                const size_t n = std::min(room,samples.size()-start);
                for (size_t i=0; i<n; ++i) {
                    const auto& s = samples[start+i];
                    points[i] = {s.position,s.surface,s.normal,s.material,s.ray,0.f};
                }
                const qint64 before = clock.nsecsElapsed();
                if (!trace(uint32_t(n),15)) return false;
                lit += clock.nsecsElapsed()-before;
            }
            printf("Relit %zu Gaussians in %.2f ms\n", samples.size(), lit*1e-6);
        } else if (!facets.empty()) {
            std::vector<SplatPlacement::Sample> sides;
            for (const auto& f : facets)
                for (float side : {1.f,-1.f})
                    sides.push_back({(f.a+f.b+f.c)/3,side*f.normal,-side*f.normal,0,f.surface,f.material,{},0});
            std::vector<QVector3D> color;
            if (!shade(sides,color)) return false;
            for (size_t i=0; i<facets.size(); ++i)
                if (color[2*i+1].lengthSquared() > color[2*i].lengthSquared()) facets[i].normal *= -1;
            // The other side no longer competes for the field's limited patches.
            coverFacets(false);
            if (!settleSamples()) return false;
            samples.clear();
            if (!SplatPlacement::cover(facets,placed,shade,samples)) return false;
        } else if (!placement.load(m_csgScene) || !placement.refine(placed,kind,shade,samples,
                                                                     qEnvironmentVariableIsSet("RAY_SPLAT_STRETCH"))) return false;
    }

    // Shade a collector only when it is discovered. Reprojected survivors
    // are solely a coverage test. The viewport image never enters the fit.
    auto probes = static_cast<SplatProbe*>(staging);
    const auto capacity = std::min(size.width()*size.height()/3, 196608);
    const QVector3D origin = source ? QVector3D(source->at.x,source->at.y,source->at.z) : QVector3D();
    const auto& materials = m_materials.materials();
    const int terms = 1 + rest/3;
    auto directionCount = [&](const SplatSweep::Sample& s) {
        if (m_field.room) return s.surface>=6 ? 64 : 0;
        const auto& mat = materials.at(s.material);
        if (mat.type == uint32_t(parametric::MaterialType::Glass)) return 64;
        if (mat.type == uint32_t(parametric::MaterialType::Metal)) return mat.roughness>.2f ? 48 : 64;
        return 0;
    };
    size_t tested = 0, rejected = 0, refined = 0;
    auto queueDirections = [&](const SplatSweep::Sample& s, int count, int offset, float phase) {
        const auto facing = QVector3D::dotProduct(s.ray,s.normal)<0 ? s.normal : -s.normal;
        const float reach = (s.position - QVector3D(x,y,z)).length();
        for (int i=0; i<count; ++i) {
            auto d = SplatSweep::direction(facing,i,count,phase);
            probes[offset+i] = {s.position,s.surface,s.normal,s.material,d,reach};
        }
    };
    auto gather = [&](SplatAppearance& fit, int offset, int count) {
        tested += count;
        for (int i=offset; i<offset+count; ++i) {
            const auto& job = probes[i];
            const auto rgba = job.result();
            if (!rgba) { ++rejected; continue; }
            const QVector3D rgb = QVector3D(rgba&255,(rgba>>8)&255,(rgba>>16)&255)/255.f;
            const float incidence = std::abs(QVector3D::dotProduct(job.ray,job.normal));
            fit.observe(inverse(job.ray).normalized(),rgb,std::max(.01f,incidence));
        }
    };
    auto write = [&](const SplatSweep::Sample& s, SplatAppearance& fit) {
        return append(scale*inverse(s.position-origin),inverse(s.normal).normalized(),
                      inverse(s.ray).normalized(),scale*s.sigma,fit,
                      inverse(s.tangent).normalized(),scale*s.across);
    };
    // Keep only the difficult fits until the end of each batch. A second
    // rotated hemisphere reduces angular aliasing across sharp boundaries.
    struct Pending { size_t index; SplatAppearance fit; };
    std::vector<Pending> pending;
    for (size_t start=first; start<samples.size();) {
        size_t end = start;
        int count = 0;
        for (; end<samples.size(); ++end) {
            const auto& s = samples[end];
            const int extra = directionCount(s);
            if (count+1+extra>capacity) break;
            probes[count++] = {s.position,s.surface,s.normal,s.material,s.ray,0.f};
            queueDirections(s,extra,count,0.f);
            count += extra;
        }
        if (!count || !trace(count,13)) return false;
        int next = 0;
        pending.clear();
        for (; start<end; ++start) {
            const auto& s = samples[start];
            const int extra = directionCount(s);
            SplatAppearance fit(extra ? terms : 1);
            gather(fit,next,1+extra);
            next += 1+extra;
            if (extra && fit.needsRefinement()) pending.push_back({start,fit});
            else if (!write(s,fit)) return false;
        }
        refined += pending.size();
        const int more = std::min(192,capacity);
        for (size_t i=0; i<pending.size();) {
            const int batch = std::min<int>(pending.size()-i,capacity/more);
            for (int j=0; j<batch; ++j)
                queueDirections(samples[pending[i+j].index],more,j*more,1.71f);
            if (!trace(batch*more,13)) return false;
            for (int j=0; j<batch; ++j) {
                auto& entry = pending[i++];
                gather(entry.fit,j*more,more);
                if (!write(samples[entry.index],entry.fit)) return false;
            }
        }
    }
    // Linear light at each diffuse sample, before surface color and display
    // conversion. Twelve floats: position, then direct, bounce and caustics.
    const auto lightPath = qEnvironmentVariable("RAY_SPLAT_LIGHT");
    if (!lightPath.isEmpty() && m_bakeView+1 == m_bakeViews) {
        QFile light(lightPath);
        if (!light.open(QIODevice::WriteOnly)) return false;
        std::vector<float> rows;
        for (size_t start=0; start<samples.size(); start+=capacity) {
            const int count = std::min<size_t>(capacity,samples.size()-start);
            for (int i=0; i<count; ++i) {
                const auto& s = samples[start+i];
                probes[i] = {s.position,s.surface,s.normal,s.material,s.ray,0.f};
            }
            if (!trace(count,15)) return false;
            rows.clear();
            for (int i=0; i<count; ++i) {
                const auto& s = samples[start+i];
                if (materials.at(s.material).type != uint32_t(parametric::MaterialType::Diffuse)) continue;
                for (const auto& v : {s.position,probes[i].position,probes[i].normal,probes[i].ray})
                    rows.insert(rows.end(),{v.x(),v.y(),v.z()});
            }
            const qint64 bytes = rows.size()*sizeof(float);
            if (light.write(reinterpret_cast<const char*>(rows.data()),bytes) != bytes) return false;
        }
    }
    printf("Radiance: %zu probes, %zu occluded, %zu refined, %d SH terms\n", tested,rejected,refined,terms);
    if (out.write(block) != block.size())
        return false;
    if (m_bakeView+1 < m_bakeViews) return true;
    printf("PLY bake: %u Gaussians\n", writer.count);
    if (!writer.count || !out.seek(writer.countOffset) ||
        out.write(QByteArray::number(writer.count).rightJustified(10, '0')) != 10)
        return false;
    return out.commit();
}

bool RayRenderer::showLevels(bool on) {
    if (on && (!m_worldTree || m_splatPass || !m_lensBuffer)) return false;
    if (on == bool(m_levelPass)) return true;
    m_devFuncs->vkDeviceWaitIdle(m_window->device());
    if (!on) {
        m_levelPass->view.releaseImages();
        m_levelPass.reset();
        std::fill(m_worldTree->asSplats.begin(), m_worldTree->asSplats.end(), 0);
        m_worldTree->left.clear();
        m_meshDirty = m_treeDirty = true;
        bindLiveSplats();
        markCameraMotion();
        return true;
    }
    QElapsedTimer timer;
    timer.start();
    std::map<uint32_t, uint32_t> copies;
    for (const auto &inst : m_meshInstances) copies[inst.meshId] += !inst.ground;
    std::map<uint32_t, LevelPass::Asset> assets;
    std::vector<SplatLevels::Splat> all;
    std::map<uint32_t, std::future<SplatLevels>> building;
    for (const auto &[mesh, n] : copies) {
        if (n < 8) continue; // the ground stays triangles
        const auto &range = m_meshRanges[mesh];
        std::vector<SplatLevels::Triangle> triangles;
        QVector3D lo(1e30f, 1e30f, 1e30f), hi = -lo;
        for (uint32_t t = range.triBase; t < range.triBase + range.triCount; ++t) {
            const auto &tri = m_meshTriangles[t];
            auto corner = [&](uint32_t v) { return QVector3D(m_meshVertices[v].px, m_meshVertices[v].py, m_meshVertices[v].pz); };
            triangles.push_back({corner(tri.v0), corner(tri.v1), corner(tri.v2), tri.materialId});
            for (const auto &p : {triangles.back().a, triangles.back().b, triangles.back().c})
                for (int j = 0; j < 3; ++j) lo[j] = std::min(lo[j], p[j]), hi[j] = std::max(hi[j], p[j]);
        }
        building[mesh] = std::async(std::launch::async, [list = std::move(triangles)] {
            SplatLevels built;
            built.build(list, packNormal);
            return built;
        });
        auto &asset = assets[mesh];
        asset.center = (lo + hi) / 2;
        asset.radius = (hi - lo).length() / 2;
    }
    for (auto &[mesh, result] : building) {
        SplatLevels built = result.get();
        auto &asset = assets[mesh];
        printf("Levels of mesh %u, %u copies:", mesh, copies[mesh]);
        for (auto &l : built.levels) {
            printf(" %u (%.3f)", l.count, l.sigma);
            l.first += uint32_t(all.size());
            asset.levels.push_back(l);
        }
        printf("\n");
        for (auto &s : built.splats) s.below += 128 * uint32_t(all.size());
        all.insert(all.end(), built.splats.begin(), built.splats.end());
    }
    std::vector<std::future<SplatLevels>> growing;
    for (const auto &group : m_worldTree->far)
        growing.push_back(std::async(std::launch::async, [&group] {
            std::map<uint32_t, std::vector<SplatLevels::Piece>> puffs;
            for (const auto &p : group) {
                SplatLevels::Piece piece;
                piece.at = QVector3D(p.at[0], p.at[1], p.at[2]);
                piece.area = 2 * p.area; // half of a piece that faces any way shows
                for (int k = 0; k < 6; ++k) piece.cov[k] = p.cov[k];
                for (int k : {0, 3, 5}) piece.facing[k] = piece.area / 3;
                puffs[p.kind == 0 ? cloudMaterial : standMaterial + uint32_t(p.kind) - 1].push_back(piece);
            }
            SplatLevels built;
            built.build(puffs, packNormal);
            return built;
        }));
    std::vector<LevelPass::Asset> far;
    for (size_t i = 0; i < growing.size(); ++i) {
        SplatLevels built = growing[i].get();
        auto &asset = far.emplace_back();
        QVector3D lo(1e30f, 1e30f, 1e30f), hi = -lo;
        for (const auto &p : m_worldTree->far[i])
            for (int j = 0; j < 3; ++j) lo[j] = std::min(lo[j], p.at[j]), hi[j] = std::max(hi[j], p.at[j]);
        asset.center = (lo + hi) / 2;
        asset.radius = (hi - lo).length() / 2 + 100;
        asset.soft = m_worldTree->far[i][0].kind == 0;
        for (auto &l : built.levels) {
            l.first += uint32_t(all.size());
            asset.levels.push_back(l);
        }
        for (auto &s : built.splats) s.below += 128 * uint32_t(all.size());
        all.insert(all.end(), built.splats.begin(), built.splats.end());
    }
    if (assets.empty()) return false;
    m_levelPass = std::make_shared<LevelPass>(*this, std::move(assets), all);
    m_levelPass->far = std::move(far);
    for (uint32_t i = 0; i < m_meshInstances.size(); ++i) {
        float m[12];
        m_meshInstances[i].xform.worldFromLocal(m);
        if (m[0] == 1 && m[5] == 1 && m[10] == 1 && !m[3] && !m[7] && !m[11] && m_meshInstances[i].materialId == UINT32_MAX) { m_levelPass->still = i; break; }
        if (i + 1 == m_meshInstances.size()) m_levelPass->far.clear();
    }
    m_levelPass->view.resize();
    printf("Splat levels: %zu Gaussians, %.1f MB, %lld ms\n", all.size(), all.size() * sizeof(all[0]) / 1048576., timer.elapsed());
    fflush(stdout);
    bindLiveSplats();
    markCameraMotion();
    return true;
}

bool RayRenderer::shapesReflect() const {
    const auto& materials = m_materials.materials();
    const auto& nodes = m_csgScene.nodes();
    const auto reflects = [&](const auto& n) {
        const auto type = n.materialId < materials.size() ? materials[n.materialId].type : 0;
        return type == uint32_t(parametric::MaterialType::Metal) || type == uint32_t(parametric::MaterialType::Glass);
    };
    if (std::any_of(nodes.begin(), nodes.end(), reflects)) return true;
    // Materials from a file are never glass or metal.
    for (size_t i = 0; i < ownInstances(); ++i)
        if (m_meshInstances[i].materialId != UINT32_MAX && reflects(m_meshInstances[i])) return true;
    return false;
}

Focus RayRenderer::focus() const {
    const auto size = m_window->swapChainImageSize();
    return {m_camera.right(), -m_camera.up(), m_camera.forward(), .5f * m_camera.filmScale * std::hypot(1.f, float(size.width()) / std::max(1, size.height())), m_focusEdge};
}

// Before the instance tree is built, which hides far trees from camera rays.
void RayRenderer::pickLevels() {
    const auto size = m_window->swapChainImageSize();
    float x, y, z;
    m_camera.getPosition(x, y, z);
    if (m_levelPass->pick({x, y, z}, m_camera.right(), -m_camera.up(), m_camera.forward(), size.height() / m_camera.filmScale,
                          size.width(), size.height(), focus(), m_worldTree->asSplats, m_worldTree->left))
        m_treeDirty = true;
}

bool RayRenderer::levelsSettling() const { return m_levelPass && m_levelPass->settling; }
void RayRenderer::settleLevels() {
    if (!m_levelPass) return;
    m_levelPass->settling = std::max(m_levelPass->settling, LevelPass::blend);
    m_levelPass->view.batched.stale = true;
}

QString RayRenderer::levelStatus() const {
    return m_levelPass ? QString(" · %1 trees as %2 splats of %3 px, %4 in the ray tree").arg(m_levelPass->drawn).arg(m_levelPass->splatCount).arg(std::max(m_levelPass->used, m_levelPixels), 0, 'f', 2).arg(m_worldTree->traced) : QString();
}

void RayRenderer::levelStats(stats::Figures &to) const {
    if (!m_levelPass) return;
    const auto &p = *m_levelPass;
    to.splats = p.count ? p.splatCount : 0;
    to.splatPixels = std::max(p.used, m_levelPixels);
    to.splatPlants = p.plants;
    if (m_land) to.treePlants = m_worldTree->near.size();
}

// Sends the rays that pixels or splats queued in this frame. Pass 32 sizes
// pass 31, and then the queue is empty again.
void RayRenderer::sendRays(VkCommandBuffer cmd, RayPushConstants pc, bool splats) {
    auto vk = m_devFuncs;
    const VkBuffer queue = m_worldTree->sun;
    constexpr auto compute = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, transfer = VK_PIPELINE_STAGE_TRANSFER_BIT;
    constexpr auto read = VK_ACCESS_SHADER_READ_BIT, write = VK_ACCESS_SHADER_WRITE_BIT;
    auto barrier = [&](VkPipelineStageFlags from, VkAccessFlags src, VkPipelineStageFlags to, VkAccessFlags dst) {
        const VkMemoryBarrier b{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, src, dst};
        vk->vkCmdPipelineBarrier(cmd, from, to, 0, 1, &b, 0, nullptr, 0, nullptr);
    };
    auto start = [&](uint32_t pass) {
        pc.updateGI = pass;
        vk->vkCmdPushConstants(cmd, m_pipelineLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pc), &pc);
        bindPass(cmd, pass);
    };
    vk->vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, m_pipelineLayout, 0, 1, &m_descriptorSet, 0, nullptr);
    barrier(compute, write, compute, read | write);
    start(32);
    vk->vkCmdDispatch(cmd, 1 + (1 << 24) / 128 / 256, 1, 1); // and drops old results, see sizeSun
    barrier(compute, write, compute | VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT | transfer, read | write | VK_ACCESS_INDIRECT_COMMAND_READ_BIT | VK_ACCESS_TRANSFER_READ_BIT);
    if (m_stats) {
        const VkBufferCopy asked{12, raysAsked(m_window->currentFrame()) + (splats ? 4 : 0), 4};
        vk->vkCmdCopyBuffer(cmd, queue, m_feedbackBuffer, 1, &asked);
        barrier(transfer, 0, compute, 0);
    }
    start(31);
    vk->vkCmdDispatchIndirect(cmd, queue, 0);
    m_worldTree->clearAsked(cmd);
    bindPass(cmd, UINT32_MAX);
    mark(cmd, "sunrays");
}

// Whether the frame before this one tells how far one can see through its
// splats, in a view that m_prevCam holds, as flags for the shaders. Not after a
// jump or another lens. The second says that the camera rests.
uint32_t RayRenderer::levelsSeen(const QVector3D &eye) const {
    if (!m_levelPass || !m_prevCamValid || m_levelPass->seenFrame + 1 != uint32_t(m_totalFrames)) return 0;
    if (m_levelPass->seenView == m_restView) return 1048576 | 2097152;
    return m_levelPass->seenView.filmScale == m_restView.filmScale && (eye - m_prevCam[0]).length() < 50 ? 1048576 : 0;
}

// For looking at one step: the pass after which recordLevels() ends.
static int lastLevelPass() {
    static const int last = qEnvironmentVariable("RAY_LEVEL_STOP", "99").toInt();
    return last;
}

// Splats have to lie over the picture. With an aperture above 0 the words that
// tell pass 7 of the sun belong to the lens, and a view of the insides shows no light.
bool RayRenderer::drawsSun() const {
    return m_levelPass && m_levelPass->count && lastLevelPass() == 99 && m_render.aperture == 0 && showing() == Show::Picture;
}

// Camera rays stop where the splats of the last frame closed a pixel. With no
// splats in view, no pass writes these depths again, and the last splats would
// stay in the picture as dark shapes.
void RayRenderer::reopenView(VkCommandBuffer cmd) {
    auto &p = *m_levelPass;
    if (p.count || !p.closes) return;
    p.closes = false;
    auto barrier = [&](VkPipelineStageFlags from, VkAccessFlags src, VkPipelineStageFlags to, VkAccessFlags dst) {
        const VkMemoryBarrier b{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, src, dst};
        m_devFuncs->vkCmdPipelineBarrier(cmd, from, to, 0, 1, &b, 0, nullptr, 0, nullptr);
    };
    constexpr auto compute = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, transfer = VK_PIPELINE_STAGE_TRANSFER_BIT;
    barrier(compute, VK_ACCESS_SHADER_WRITE_BIT, transfer, VK_ACCESS_TRANSFER_WRITE_BIT);
    m_devFuncs->vkCmdFillBuffer(cmd, p.view.samples.handle, 0, VK_WHOLE_SIZE, 0);
    barrier(transfer, VK_ACCESS_TRANSFER_WRITE_BIT, compute, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
}

void RayRenderer::recordLevels(VkCommandBuffer cmd, RayPushConstants pc) {
    auto &p = *m_levelPass;
    auto &v = p.view.view;
    auto vk = m_devFuncs;
    if (!p.count) {
        p.view.batched.stale = true; // nothing writes the colors of this frame
        if (!m_worldTree->lampCount) sendRays(cmd, pc, true); // which also drops old results
        return;
    }
    const int stopAfter = lastLevelPass();
    if (stopAfter == 0) return;
    constexpr auto compute = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
    constexpr auto read = VK_ACCESS_SHADER_READ_BIT, write = VK_ACCESS_SHADER_WRITE_BIT;
    auto barrier = [&](VkPipelineStageFlags from, VkAccessFlags src, VkPipelineStageFlags to, VkAccessFlags dst) {
        VkMemoryBarrier b{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        b.srcAccessMask = src;
        b.dstAccessMask = dst;
        vk->vkCmdPipelineBarrier(cmd, from, to, 0, 1, &b, 0, nullptr, 0, nullptr);
    };
    const VkBufferCopy copy{m_window->currentFrame() * p.pickBytes, 0, 16 + p.drawn * sizeof(LevelPass::Picked)};
    barrier(compute, read | write, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
    vk->vkCmdCopyBuffer(cmd, p.staging.handle, p.picks.handle, 1, &copy);
    barrier(VK_PIPELINE_STAGE_TRANSFER_BIT | compute, VK_ACCESS_TRANSFER_WRITE_BIT | write, compute, read | write);
    // Find the groups in view, expand and light them, then sort and draw.
    vk->vkCmdFillBuffer(cmd, p.groups.handle, 0, 32, 0);
    barrier(VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, compute, read | write);
    pc.sliceIndex = UINT32_MAX;
    v.count = LevelPass::capacity;
    for (uint32_t pass : {29, 26, 27, 25, 28}) {
        pc.updateGI = pass;
        vk->vkCmdPushConstants(cmd, m_pipelineLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pc), &pc);
        bindPass(cmd, pass);
        if (pass == 25) vk->vkCmdDispatchIndirect(cmd, p.groups.handle, 0);
        else vk->vkCmdDispatch(cmd, pass == 26 ? (p.count + 255) / 256 : pass == 29 ? ((pc.width + 7) / 8 * ((pc.height + 7) / 8) + 255) / 256 : 1, 1, 1);
        barrier(compute, write, compute | VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT,
                read | write | VK_ACCESS_INDIRECT_COMMAND_READ_BIT);
        if (pass == 26) mark(cmd, "find");
        if (pass == 25) mark(cmd, "light");
        if (stopAfter == int(pass)) return;
    }
    sendRays(cmd, pc, true);
    if (stopAfter == 31) return;
    const QVector3D eye(pc.camPosX, pc.camPosY, pc.camPosZ), forward = m_camera.forward();
    const auto right = m_camera.right();
    const float focal = pc.height / m_camera.filmScale, step = (eye - v.eye).length();
    // A jump is a step much longer than the one before. No length would tell it:
    // viewpoints in a forest are 30 m apart, and a flight high up makes more than
    // 50 m a frame.
    // Turning by 3 degrees a frame, batches differed from one draw by up to 4 of 255
    // over 16 x 16 pixels, at outlines. By 8 degrees it was up to 39.
    if (step > 2 + 3 * p.lastStep || focal != v.focal || std::min(QVector3D::dotProduct(forward, v.forward), QVector3D::dotProduct(right, v.right)) < .9976f) // 4 degrees
        p.view.batched.stale = true;
    p.lastStep = step;
    v.eye = eye;
    v.focal = focal;
    v.right = right;
    v.down = -m_camera.up();
    v.forward = forward;
    v.gain = 1;
    v.meshes = UINT32_MAX; // compact LevelDraw records and depth comparison
    p.view.sun = {};
    if (drawsSun()) {
        QVector3D sun;
        m_lights.sun.getDirection(sun[0], sun[1], sun[2]);
        if (const float ahead = QVector3D::dotProduct(sun, v.forward); ahead > .05f) {
            const QVector2D at(QVector3D::dotProduct(sun, v.right), QVector3D::dotProduct(sun, v.down));
            // Toward the side of the picture the disc gets longer. Some more for the
            // part of a pixel that a view at rest moves by.
            const float reach = 1.2f * v.focal * std::tan(qDegreesToRadians(m_lights.sunAngularRadius())) / (ahead * ahead) + 4;
            p.view.sun = {.5f * v.width + v.focal * at.x() / ahead, .5f * v.height + v.focal * at.y() / ahead, reach * reach, 0};
        }
    }
    rasterSplats(cmd, p.view, p.view.framebuffer);
    mark(cmd, "draw");
    barrier(VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | compute, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | write, compute, read | write);
    vk->vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, p.view.layout, 0, 1, &p.view.set, 0, nullptr);
    vk->vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, p.view.resolve);
    v.pass = 7 | (p.view.nearToFar ? 256 : 0) | (p.view.batched.pass ? 512 : 0); // 512: `last` is there and takes the colors
    v.plane = p.view.sun; // this pass has no other use for the plane, and the sorting of the next frame wants none
    vk->vkCmdPushConstants(cmd, p.view.layout, stages, 0, sizeof(v), &v);
    vk->vkCmdDispatch(cmd, (pc.width + 15) / 16, (pc.height + 15) / 16, 1);
    p.seenFrame = uint32_t(m_totalFrames), p.seenView = m_restView;
    v.plane = {};
    p.closes = true;
    mark(cmd, "resolve");
}
