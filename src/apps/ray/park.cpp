// Cache the main splat view and one reflected view while the camera is still.
// Ray's meshes, photon grid and Bullet simulation remain live every frame.
#include "ray_renderer.h"
#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QQuaternion>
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
constexpr uint32_t histogramBytes = (4 + 65536) * 4;
constexpr auto stages = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_COMPUTE_BIT;

void check(VkResult result) {
    if (result != VK_SUCCESS)
        qFatal("Park Vulkan resource error %d", result);
}
} // namespace

struct RayRenderer::Park {
    RayRenderer &r;
    QVulkanDeviceFunctions *vk;
    VkDevice device;
    struct Buffer {
        VkBuffer handle{};
        VkDeviceMemory memory{};
    };
    Buffer centers, shapes, order, samples;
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
    View view{};
    RayCamera previous{};
    bool dirty = true, geometry = false;

    Park(RayRenderer &renderer, const parametric::SplatSet &set, QFile &file)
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
        auto upload = [&](Buffer &dst, VkDeviceSize size, auto fill) {
            r.createBuffer(size, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                           VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                           dst.handle, dst.memory);
            void *mapped;
            check(vk->vkMapMemory(device, dst.memory, 0, size, 0, &mapped));
            fill(static_cast<char *>(mapped));
            vk->vkUnmapMemory(device, dst.memory);
        };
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
                        if (links[i].face <= faces) {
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
        r.createBuffer(histogramBytes + view.count * 8,
                       VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT |
                           VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT,
                       VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, order.handle, order.memory);
        VkDescriptorSetLayoutBinding b[15]{};
        for (uint32_t i = 0; i < 15; i++) {
            auto type = i == 8                          ? VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR
                        : (i >= 3 && i <= 5) || i == 14 ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE
                                                        : VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            b[i] = {i, type, 1, (i <= 2 || i == 7) ? stages : VkShaderStageFlags(VK_SHADER_STAGE_COMPUTE_BIT),
                    nullptr};
        }
        VkDescriptorSetLayoutCreateInfo desc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        desc.bindingCount = 15;
        desc.pBindings = b;
        check(vk->vkCreateDescriptorSetLayout(device, &desc, nullptr, &bindings));
        VkPushConstantRange range{stages, 0, sizeof(View)};
        VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        pl.setLayoutCount = pl.pushConstantRangeCount = 1;
        pl.pSetLayouts = &bindings;
        pl.pPushConstantRanges = &range;
        check(vk->vkCreatePipelineLayout(device, &pl, nullptr, &layout));

        VkAttachmentDescription targets[2]{};
        VkAttachmentReference refs[2]{};
        for (uint32_t i = 0; i < 2; i++) {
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
        VkSubpassDescription sub{};
        sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        sub.colorAttachmentCount = 2;
        sub.pColorAttachments = refs;
        VkSubpassDependency deps[] = {{VK_SUBPASS_EXTERNAL, 0, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                                       VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                                       VK_ACCESS_SHADER_READ_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, 0},
                                      {0, VK_SUBPASS_EXTERNAL, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                                       VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                                       VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT, 0}};
        VkRenderPassCreateInfo rp{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
        rp.attachmentCount = 2;
        rp.pAttachments = targets;
        rp.subpassCount = 1;
        rp.pSubpasses = &sub;
        rp.dependencyCount = 2;
        rp.pDependencies = deps;
        check(vk->vkCreateRenderPass(device, &rp, nullptr, &pass));
        project = r.graphicsPipeline(pass, layout, "park", true);
        auto compute = [&](QString name, VkPipeline &pipeline) {
            VkComputePipelineCreateInfo ci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
            ci.layout = layout;
            ci.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
            ci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
            ci.stage.pName = "main";
            ci.stage.module =
                r.createShaderModule(QCoreApplication::applicationDirPath() + "/shaders/" + name + ".spv");
            const VkSpecializationMapEntry entry{0, 0, sizeof(float)};
            const VkSpecializationInfo spec{1, &entry, sizeof(float), &r.m_render.causticCellSize};
            if (name == "park_resolve")
                ci.stage.pSpecializationInfo = &spec;
            check(vk->vkCreateComputePipelines(device, VK_NULL_HANDLE, 1, &ci, nullptr, &pipeline));
            vk->vkDestroyShaderModule(device, ci.stage.module, nullptr);
        };
        compute("park_sort", sort);
        compute("park_resolve", resolve);
        printf("Splat set: %u Gaussians, %zu surface triangles\n", view.count, faces);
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
                              (local ? VK_IMAGE_USAGE_TRANSFER_SRC_BIT : 0), layer.image,
                          layer.memory);
            layer.view = r.createImageView(layer.image, format);
        }
        VkImageView attachments[] = {layers[0].view, layers[1].view};
        VkFramebufferCreateInfo fb{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
        fb.renderPass = pass;
        fb.attachmentCount = 2;
        fb.pAttachments = attachments;
        fb.width = view.width;
        fb.height = view.height;
        fb.layers = 1;
        check(vk->vkCreateFramebuffer(device, &fb, nullptr, &framebuffer));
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
                                         {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 4},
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
                              {}};
        for (uint32_t i = 0; i < 15; i++) {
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
            } else if ((i >= 3 && i <= 5) || i == 14) {
                image.imageView = i == 14  ? layers[reflected ? 2 : 0].view
                                  : i == 3 ? r.m_storageImageView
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
    void releaseImages() {
        vk->vkDestroyFramebuffer(device, probe, nullptr);
        vk->vkDestroyFramebuffer(device, framebuffer, nullptr);
        vk->vkDestroyFramebuffer(device, reflected, nullptr);
        vk->vkDestroyDescriptorPool(device, pool, nullptr);
        for (auto &layer : layers) {
            vk->vkDestroyImageView(device, layer.view, nullptr);
            vk->vkDestroyImage(device, layer.image, nullptr);
            vk->vkFreeMemory(device, layer.memory, nullptr);
        }
    }
    ~Park() {
        for (auto pipeline : {sort, project, resolve})
            vk->vkDestroyPipeline(device, pipeline, nullptr);
        vk->vkDestroyRenderPass(device, pass, nullptr);
        vk->vkDestroyPipelineLayout(device, layout, nullptr);
        vk->vkDestroyDescriptorSetLayout(device, bindings, nullptr);
        for (auto buf : {centers, shapes, order, samples}) {
            vk->vkDestroyBuffer(device, buf.handle, nullptr);
            vk->vkFreeMemory(device, buf.memory, nullptr);
        }
    }
};

void RayRenderer::initPark() {
    if (!m_park) {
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
        m_park = std::make_shared<Park>(*this, *m_splats, file);
        m_park->geometry = qEnvironmentVariableIntValue("RAY_PARK_GEOMETRY") != 0;
    }
    m_park->resize();
}
void RayRenderer::releaseParkImages() {
    if (m_park)
        m_park->releaseImages();
}

void RayRenderer::rasterSplats(VkCommandBuffer cmd, VkFramebuffer target) {
    auto &p = *m_park;
    auto &v = p.view;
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
    vk->vkCmdFillBuffer(cmd, p.order.handle, 0, histogramBytes, 0);
    barrier(VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, compute, read | write);
    vk->vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, p.sort);
    for (uint32_t i = 0; i < 3; i++) {
        if (i)
            barrier(compute, write, compute, read | write);
        v.pass = i;
        push();
        vk->vkCmdDispatch(cmd, i == 1 ? 1 : (v.count + 255) / 256, 1, 1);
    }
    barrier(compute, write, VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT | VK_PIPELINE_STAGE_VERTEX_SHADER_BIT,
            VK_ACCESS_INDIRECT_COMMAND_READ_BIT | read);
    VkClearValue clear[2]{};
    VkRenderPassBeginInfo begin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    begin.renderPass = p.pass;
    begin.framebuffer = target;
    begin.renderArea.extent = {v.width, v.height};
    begin.clearValueCount = 2;
    begin.pClearValues = clear;
    vk->vkCmdBeginRenderPass(cmd, &begin, VK_SUBPASS_CONTENTS_INLINE);
    VkViewport viewport{0, 0, float(v.width), float(v.height), 0, 1};
    vk->vkCmdSetViewport(cmd, 0, 1, &viewport);
    vk->vkCmdSetScissor(cmd, 0, 1, &begin.renderArea);
    vk->vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p.project);
    vk->vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p.layout, 0, 1, &p.set, 0, nullptr);
    vk->vkCmdDrawIndirect(cmd, p.order.handle, 0, 1, sizeof(VkDrawIndirectCommand));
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
    auto &p = *m_park;
    auto &v = p.view;
    if (!jobs.schedule(eye, {forward.x(), forward.y(), forward.z()}, v.height/m_camera.filmScale)) return;

    // Inverse of the cubemap addressing in escapedRadiance. The park alone
    // is captured. Native objects are still intersected along the actual ray.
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
    rasterSplats(cmd,p.probe);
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
    region.bufferOffset = 64 + sizeof(m_field.changes) + 4ull*(jobs.scratch+jobs.face*jobs.faceWords);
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

void RayRenderer::recordPark(VkCommandBuffer cmd, const RayPushConstants &pc) {
    auto &p = *m_park;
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
            rasterSplats(cmd, p.reflected);
            v = saved;
            barrier(VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                    VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
        }
        v.plane = {};
        rasterSplats(cmd, p.framebuffer);
    }
    v.plane = plane;
    barrier(compute, write, compute, read | write);
    vk->vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, p.resolve);
    v.pass = p.geometry ? 3u : 0u;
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

bool RayRenderer::parkKey(int key) {
    if (key == Qt::Key_Home)
        m_camera = m_initialCamera;
    else if (m_splats->surface && key == Qt::Key_W) {
        m_camera = m_initialCamera;
        applyCamera({{-7.8, 5.5, 11.9}, {1, -1, 0}});
        m_camera.filmScale = 24.f / 33;
    } else if (m_splats->surface && key == Qt::Key_F) {
        m_camera = m_initialCamera;
        applyCamera({{3.5, -.2, 12.}, {0, -6.3, 4.8}});
        m_camera.filmScale = 24.f / 33;
    } else if (m_physics && key == Qt::Key_R)
        m_physics->command("restart", "");
    else if (m_physics && key == Qt::Key_Space)
        m_physics->command("pause", "");
    else if (m_splats->surface && key == Qt::Key_G)
        m_park->geometry = !m_park->geometry;
    else if (m_splats->surface && m_causticsActive && key == Qt::Key_V)
        m_park->view.gain = m_park->view.gain > 0 ? 0 : 12;
    else
        return false;
    markCameraMotion();
    return true;
}

// Write the same binary Gaussian PLY layout that the scene reader accepts.
// Retain source SH and covariance exactly, transforming new samples into
// the resource frame. A synthetic-only bake uses scene coordinates.
struct RayRenderer::SplatWriter {
    QSaveFile file;
    qint64 countOffset;
    uint32_t count = 0;
    explicit SplatWriter(const QString &path) : file(path) {}
};

bool RayRenderer::exportSplats(const QString &path, const QImage &image, const float *hits) {
    const auto *source = m_splats ? &*m_splats : nullptr;
    const auto rest = source ? 3 * (source->coefficients - 1) : 0;
    if (!m_writer) {
        m_writer = std::make_shared<SplatWriter>(path);
        auto &out = m_writer->file;
        if (!out.open(QIODevice::WriteOnly))
            return false;
        QByteArray header = "ply\nformat binary_little_endian 1.0\nelement vertex ";
        m_writer->countOffset = header.size();
        header += "0000000000\n";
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
    float pixel = m_camera.filmScale / image.height();
    float scale = source ? 1.f / source->scale : 1.f;
    QByteArray block;
    block.reserve(1 << 20);
    // Every sample covers one pixel on its tangent plane. Stretch along
    // the projected ray at grazing incidence, with a limit near silhouettes.
    for (int j = 0; j < image.height(); ++j)
        for (int i = 0; i < image.width(); ++i) {
            auto h = hits + 4 * (j * image.width() + i);
            if (!(h[0] > 0 && std::isfinite(h[0])))
                continue;
            auto ray = m_camera.forward() + pixel * ((i + .5f - image.width() * .5f) * m_camera.right() -
                                                     (j + .5f - image.height() * .5f) * m_camera.up());
            auto pos = scale * inverse(eye + ray * h[0]);
            auto n = inverse({h[1], h[2], h[3]}).normalized();
            auto view = inverse(ray).normalized();
            auto tangent = QVector3D::crossProduct(n, view);
            if (tangent.lengthSquared() < 1.e-8f)
                tangent = QVector3D::crossProduct(n, inverse(m_camera.right()));
            tangent.normalize();
            auto q = QQuaternion::fromAxes(tangent, QVector3D::crossProduct(n, tangent), n).normalized();
            auto rgb = image.constScanLine(j) + 4 * i;
            float row[62] = {pos.x(), pos.y(), pos.z(), n.x(), n.y(), n.z()};
            for (int c = 0; c < 3; ++c)
                row[6 + c] = (rgb[c] / 255.f - .5f) / .282094792f;
            float *tail = row + 9 + rest;
            float sigma = std::max(1.e-9f, .76f * pixel * h[0] * scale);
            tail[0] = 4.6f;
            tail[1] = std::log(sigma);
            tail[2] = std::log(sigma / std::max(.2f, std::abs(QVector3D::dotProduct(n, view))));
            tail[3] = std::log(.1f * sigma);
            tail[4] = q.scalar();
            tail[5] = q.x();
            tail[6] = q.y();
            tail[7] = q.z();
            block.append(reinterpret_cast<const char *>(row), (17 + rest) * 4);
            if (++writer.count > 65535u * 256u) {
                qWarning("Too many splats, reduce views or resolution");
                return false;
            }
            if (block.size() >= (1 << 20)) {
                if (out.write(block) != block.size())
                    return false;
                block.clear();
            }
        }
    if (out.write(block) != block.size())
        return false;
    printf("PLY bake: %u Gaussians\n", writer.count);
    if (m_bakeView + 1 < m_bakeViews)
        return true;
    if (!writer.count || !out.seek(writer.countOffset) ||
        out.write(QByteArray::number(writer.count).rightJustified(10, '0')) != 10)
        return false;
    return out.commit();
}
