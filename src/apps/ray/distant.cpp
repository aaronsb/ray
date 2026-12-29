// What lies beyond the planet, drawn by pass 36 of shaders/ray.comp. A scene
// without such things makes neither the shader nor the buffer, and a frame that
// sees none of them has no such pass.
#include "distant.h"
#include "focus_gain.h"
#include "world_tree.h"
#include "live_land.h"
#include "ray_renderer.h"
#include "show.h"
#include <QImage>
#include <QVulkanDeviceFunctions>

struct RayRenderer::DistantSky {
    std::vector<parametric::Distant> bodies;
    parametric::FarLights lights;
    std::optional<EpochSky> sky;
    bool skySubmitted = false;
    std::vector<distant::Surface> pictures;
    std::vector<uint32_t> strips; // of each body
    uint32_t firstLight = 0;                // row in distantData
    VkBuffer buffer{};
    VkDeviceMemory memory{};
    QByteArray focusRingDigest;
    bool focusSubmitted = false;
    bool shown = false;     // balls, in the last picture
    std::vector<char> sent; // of the head of the buffer, which changes with the view
};

void RayRenderer::takeDistant(parametric::SceneData& scene) {
    if (scene.distant.empty() && !scene.farLights) return;
    m_distant = std::make_shared<DistantSky>();
    m_distant->bodies = std::move(scene.distant);
    if (scene.farLights) m_distant->lights = std::move(*scene.farLights);
}

const std::vector<parametric::Distant>& RayRenderer::distantBodies() const {
    static const std::vector<parametric::Distant> empty;
    return m_distant ? m_distant->bodies : empty;
}

const std::vector<distant::Surface>& RayRenderer::distantPictures() const {
    static const std::vector<distant::Surface> empty;
    return m_distant ? m_distant->pictures : empty;
}

bool RayRenderer::orientFocus(const EpochFocus& focus) {
    if (focus.sheet && !replaceSheet(*focus.sheet,m_distant->pictures[focus.index])) return false;
    focus.apply(m_distant->bodies[focus.index]);
    return true;
}

std::shared_ptr<distant::FocusGain> RayRenderer::focusExposure(const CameraSample& v) const {
    QString reason;
    if (!m_epochSeconds || !m_worldTree || !v.adapts || v.journey || v.spectrum.emission() ||
        !focusReady(reason)) return {};
    const auto& d = *m_distant;
    for (size_t i = 0; i < d.bodies.size() && i < d.pictures.size(); ++i) {
        if (d.bodies[i].focus <= 0) continue;
        const auto& s = m_lights.sun;
        return std::make_shared<distant::FocusGain>(distant::FocusGain{
            d.bodies[i],d.pictures[i],d.focusRingDigest,
            {s.r,s.g,s.b,s.intensity,s.ambient,s.haze},
            *m_epochSeconds,v.camera,v.pixels,v.aperture,v.focus,v.exposure,v.adapts,v.centered,v.cartesian});
    }
    return {};
}

// A focused view ending in a retained-device reload needs GPU-to-host
// visibility. Queue one small buffer barrier before the ordinary drain.
// No polling, extra wait, per-frame work or readback for fixed exposure.
bool RayRenderer::drainForReplacement(bool withView) {
    const auto dev = m_window->device();
    const auto drain = [&] { return m_devFuncs->vkDeviceWaitIdle(dev) == VK_SUCCESS; };
    m_focusGain.reset();
    if ((!withView && !m_sceneEpochSeconds) || !m_eyeAdapts || m_ground ||
        !m_distant || !m_distant->focusSubmitted ||
        m_pendingEpoch || m_restore || m_exposureChanged || !m_submitted || m_submitted->frame != m_totalFrames ||
        m_needsImageTransition) return drain();
    auto state = focusExposure(*m_submitted);
    if (!state) return drain();
    state->preview = m_sceneEpochSeconds.has_value();
    if (!state->preview && !state->staticMap()) return drain();

    const auto pool = m_window->graphicsCommandPool();
    const VkCommandBufferAllocateInfo alloc{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,nullptr,
                                            pool,VK_COMMAND_BUFFER_LEVEL_PRIMARY,1};
    VkCommandBuffer cmd;
    if (m_devFuncs->vkAllocateCommandBuffers(dev,&alloc,&cmd) != VK_SUCCESS) return drain();
    const VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,nullptr,
                                         VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,nullptr};
    bool queued = false;
    constexpr auto offset = WorldTree::eyeGainOffset;
    if (m_devFuncs->vkBeginCommandBuffer(cmd,&begin) == VK_SUCCESS) {
        const VkBufferMemoryBarrier barrier{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER,nullptr,
            VK_ACCESS_SHADER_WRITE_BIT,VK_ACCESS_HOST_READ_BIT,VK_QUEUE_FAMILY_IGNORED,
            VK_QUEUE_FAMILY_IGNORED,m_worldTree->canopy,offset,sizeof(float)};
        m_devFuncs->vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            VK_PIPELINE_STAGE_HOST_BIT,0,0,nullptr,1,&barrier,0,nullptr);
        const VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO,nullptr,0,nullptr,nullptr,1,&cmd,0,nullptr};
        queued = m_devFuncs->vkEndCommandBuffer(cmd) == VK_SUCCESS &&
                 m_devFuncs->vkQueueSubmit(m_window->graphicsQueue(),1,&submit,VK_NULL_HANDLE) == VK_SUCCESS;
    }
    if (!drain()) return false;
    m_devFuncs->vkFreeCommandBuffers(dev,pool,1,&cmd);
    void* data;
    if (queued && m_devFuncs->vkMapMemory(dev,m_worldTree->canopyMemory,0,offset+sizeof(float),0,&data) == VK_SUCCESS) {
        memcpy(&state->gain,static_cast<const char*>(data)+offset,sizeof(float));
        m_devFuncs->vkUnmapMemory(dev,m_worldTree->canopyMemory); // HOST_COHERENT
        if (state->gain > 0 && std::isfinite(state->gain)) m_focusGain = std::move(state);
    }
    return true;
}

void RayRenderer::restoreFocusGain(VkCommandBuffer cmd) {
    const auto previous = std::move(m_focusGain);
    if (!previous->preview && m_totalFrames) return;
    if (m_sceneEpochSeconds || m_totalFrames >= 120) return;
    const auto next = focusExposure(view());
    if (!next || !next->accepts(*previous)) return;
    updateStorage(m_devFuncs,cmd,m_worldTree->canopy,sizeof(float),&previous->gain,WorldTree::eyeGainOffset);
    m_meterMicros = 0; // do not adapt to the scene's temporary opening view
    if (qEnvironmentVariableIsSet("RAY_LOG_DEVICE"))
        qInfo("Retained focus exposure gain %.9g",double(previous->gain));
}

std::optional<EpochLighting> RayRenderer::surfaceStart() const {
    if (!m_distant || !m_distant->sky || !m_distant->skySubmitted) return {};
    return EpochLighting{m_lights.sun, m_lights.directional, m_distant->sky};
}

bool RayRenderer::orientSky(const std::optional<EpochSky>& sky) {
    if (!sky) return !m_distant || !m_distant->sky;
    if (!m_distant || m_distant->lights.lights.empty() || !m_epochSeconds ||
        sky->base != m_sceneEpochSeconds.value_or(*m_epochSeconds)) return false;
    if (m_distant->sky && !m_distant->sky->spheres.empty() && sky->spheres.empty()) return false;
    if (!sky->spheres.empty()) {
        if (sky->spheres.size() != m_distant->bodies.size()) return false;
        for (size_t i=0;i<sky->spheres.size();++i) sky->spheres[i].apply(m_distant->bodies[i]);
    }
    m_distant->sky = sky;
    m_distant->skySubmitted = false;
    return true;
}

void RayRenderer::reportDistant(QJsonObject& sample) const {
    if (!m_epochInterval.isEmpty()) sample["epochInterval"] = m_epochInterval;
    if (m_distant && m_distant->sky && m_epochSeconds) {
        QJsonArray axes;
        for (const auto& axis : m_distant->sky->columns)
            for (double v : axis) axes.append(v);
        sample["farLights"] = QJsonObject{{"epochSeconds",*m_epochSeconds},{"sceneEpochSeconds",m_distant->sky->base},
            {"loadedFromWorld",axes},{"submitted",m_distant->skySubmitted}};
    }
    if (!m_distant || m_distant->bodies.empty()) return;
    const bool moving = m_distant->sky && !m_distant->sky->spheres.empty() && m_epochSeconds;
    auto report = distant::report(m_distant->bodies, m_distant->pictures, moving, m_epochSeconds.value_or(0));
    if (moving) report["epochSeconds"] = *m_epochSeconds;
    if (!m_ground && report.contains("focusId")) report["focusSubmitted"] = m_distant->focusSubmitted;
    sample["distant"] = report;
}

// The strip of a ring lies from left to right. More lines are taken together.
static std::vector<distant::Row> ringSums(const QString& path, QByteArray* digest) {
    const auto image = QImage(path).convertToFormat(QImage::Format_RGBA8888);
    if (image.isNull()) {
        qWarning("Cannot read %s, so its rings are left out", qPrintable(path));
        return distant::sumsOf([](double) { return std::array<float, 4>{}; });
    }
    std::vector<std::array<double, 4>> column(size_t(image.width()));
    for (int y = 0; y < image.height(); ++y) {
        const uchar* in = image.constScanLine(y);
        for (auto& c : column) {
            const double hides = in[3] / 255.;
            for (int k = 0; k < 3; ++k) c[k] += hides * std::pow(in[k] / 255., 2.2);
            c[3] += hides, in += 4;
        }
    }
    auto sums = distant::sumsOf([&](double x) {
        // The mean over the part of the picture that a row stands for, or between two columns.
        const double wide = std::max(1., double(column.size()) / distant::rows), at = x * double(column.size());
        double sum[4]{};
        const int steps = int(std::ceil(2 * wide));
        for (int i = 0; i < steps; ++i) {
            const double p = std::clamp(at + ((i + .5) / steps - .5) * wide - .5, 0., double(column.size()) - 1), f = p - std::floor(p);
            const auto& a = column[size_t(p)];
            const auto& b = column[std::min(size_t(p) + 1, column.size() - 1)];
            for (int k = 0; k < 4; ++k) sum[k] += ((1 - f) * a[size_t(k)] + f * b[size_t(k)]) / steps;
        }
        std::array<float, 4> out{};
        for (int k = 0; k < 3; ++k) out[size_t(k)] = float(sum[k] / std::max(1e-9, sum[3]));
        out[3] = float(sum[3] / image.height());
        return out;
    });
    if (digest) *digest = QCryptographicHash::hash(
        QByteArrayView(reinterpret_cast<const char*>(sums.data()),qsizetype(sums.size()*sizeof(sums[0]))),
        QCryptographicHash::Sha256);
    return sums;
}

// `pictures` tells which of the scene's pictures lies around each body, 0 for none.
void RayRenderer::createDistantBuffer(std::vector<distant::Surface> pictures) {
    auto& d = *m_distant;
    d.pictures = std::move(pictures);
    auto lights = distant::sorted(d.lights);
    std::vector<distant::Row> rows = std::move(lights.rows);
    d.firstLight = lights.first;
    d.strips.clear();
    d.focusRingDigest.clear();
    for (const auto& b : d.bodies) {
        d.strips.push_back(uint32_t(rows.size()));
        if (!b.rings) continue;
        const auto sums = ringSums(QString::fromStdString(b.rings->picture),
                                   b.focus > 0 ? &d.focusRingDigest : nullptr);
        rows.insert(rows.end(), sums.begin(), sums.end());
    }
    const VkDeviceSize size = sizeof(distant::Head) + rows.size() * sizeof(rows[0]);
    createBuffer(size, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, d.buffer, d.memory);
    void* data;
    if (m_devFuncs->vkMapMemory(m_window->device(), d.memory, 0, size, 0, &data) != VK_SUCCESS) qFatal("Cannot map the buffer for distant bodies");
    memset(data, 0, sizeof(distant::Head));
    memcpy(static_cast<char*>(data) + sizeof(distant::Head), rows.data(), rows.size() * sizeof(rows[0]));
    m_devFuncs->vkUnmapMemory(m_window->device(), d.memory);
    d.sent.clear();
    printf("  Distant:    %zu bodies, %zu far lights\n", d.bodies.size(), d.lights.lights.size());
}

VkBuffer RayRenderer::distantBuffer() const { return m_distant ? m_distant->buffer : VK_NULL_HANDLE; }

void RayRenderer::releaseDistant() {
    if (!m_distant) return;
    m_devFuncs->vkDestroyBuffer(m_window->device(), m_distant->buffer, nullptr);
    m_devFuncs->vkFreeMemory(m_window->device(), m_distant->memory, nullptr);
    m_distant->buffer = VK_NULL_HANDLE, m_distant->memory = VK_NULL_HANDLE;
    m_distant->pictures.clear();
}

const std::vector<parametric::Distant>& RayRenderer::guideBodies() const {
    static const std::vector<parametric::Distant> empty;
    return m_camera.frame() ? distantBodies() : empty;
}

double RayRenderer::toDistant() const { return m_distant && m_camera.frame() ? distant::toNearest(m_distant->bodies, m_camera.world()) : 1e300; }

void RayRenderer::zoom(float delta) {
    if (m_distant && m_camera.frame()) {
        const auto target = m_camera.worldTarget();
        for (const auto& b : m_distant->bodies) {
            if (distant::away(b.at,target).far >= b.radius) continue;
            if (!b.hasVolume()) return m_camera.zoom(delta,float(1.02*b.radius));
            // Scale the gap above the solid. Scaling distance to the
            // target can skip the entire layer in a single wheel step.
            const auto range = distant::zoomRange(b,target,m_camera.worldForward());
            return m_camera.zoom(delta,range.first,range.second);
        }
    }
    m_camera.zoom(delta);
}

void RayRenderer::keepOutside() {
    if (m_distant && m_camera.frame()) m_camera.place(distant::outside(m_distant->bodies, m_camera.world()));
}

bool RayRenderer::distantReady(uint32_t slices, bool emission) const {
    return distantBuffer() && m_passPipelines.count(36) && m_levelPass && m_camera.frame() &&
           distant::canProject(showing() == Show::Picture, m_render.aperture, emission, slices);
}

bool RayRenderer::distantShown() const { return m_distant && m_distant->shown; }

void RayRenderer::recordDistant(VkCommandBuffer cmd, const RayPushConstants& pc) {
    m_visibleGuides.clear();
    if (m_distant) m_distant->shown = m_distant->focusSubmitted = m_distant->skySubmitted = false;
    if (!distantReady(pc.sliceCount, m_spectrum.emission())) return;
    auto& d = *m_distant;
    const LandFrame& scene = *m_camera.frame();
    const double tall = .5 * m_camera.filmScale, across = tall * pc.width / pc.height;
    const distant::Eye eye{m_camera.world(), m_camera.worldForward(), double(m_camera.filmScale) / pc.height, std::atan(std::hypot(tall, across)), m_ground, scene.radius};
    QVector3D sun;
    m_lights.sun.getDirection(sun[0], sun[1], sun[2]);
    struct Seen { float size, far; distant::Body body; size_t index; };
    std::vector<Seen> view;
    for (size_t i = 0; i < d.bodies.size(); ++i)
        if (auto b = distant::seen(d.bodies[i], eye, scene, sun, d.pictures[i].sheet.texture, m_epochSeconds.value_or(0), d.pictures[i].detail.texture)) {
            b->picture = d.pictures[i].color, b->strip = d.strips[i];
            b->relief = d.pictures[i].relief, b->heightRange = d.pictures[i].range;
            const double far = distant::away(d.bodies[i].at, eye.at).far;
            view.push_back({float(d.bodies[i].radius / far), float(far), *b, i});
        }
    // Near ones first. If there are too many, the smallest stay out.
    if (view.size() > distant::mostBodies) {
        std::nth_element(view.begin(), view.begin() + distant::mostBodies, view.end(), [](const auto& a, const auto& b) { return a.size > b.size; });
        view.resize(distant::mostBodies);
    }
    std::sort(view.begin(), view.end(), [](const auto& a, const auto& b) { return a.far < b.far; });
    const bool lights = !d.lights.lights.empty();
    if (view.empty() && !lights) return;

    d.shown = !view.empty();
    if (m_hudMode || m_walking) for (const auto& item : view) m_visibleGuides.push_back(item.index);
    distant::Head head;
    head.count[0] = uint32_t(view.size()), head.count[1] = lights ? distant::cells : 0, head.count[2] = d.firstLight;
    // Only the directional catalogue uses these axes. Distant bodies
    // already arrive in world coordinates and keep their separate bindings.
    for (int j = 0; j < 3; ++j) {
        const auto axis = d.sky ? d.sky->transform(scene.axis[j]) : scene.axis[j];
        for (int k = 0; k < 3; ++k) head.axes[j][k] = float(axis[size_t(k)]);
    }
    if (d.sky) d.skySubmitted = true;
    for (size_t i = 0; i < view.size(); ++i) {
        head.body[i] = view[i].body;
        if (d.bodies[view[i].index].focus > 0) d.focusSubmitted = true;
    }
    const auto* bytes = reinterpret_cast<const char*>(&head);
    std::vector<char> now(bytes, bytes + offsetof(distant::Head, body) + view.size() * sizeof(distant::Body));
    if (now != d.sent) {
        updateStorage(m_devFuncs, cmd, d.buffer, now.size(), now.data());
        d.sent = std::move(now);
    }

    const auto barrier = [&] {
        const VkMemoryBarrier b{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT};
        m_devFuncs->vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &b, 0, nullptr, 0, nullptr);
    };
    RayPushConstants own = pc;
    own.updateGI = 36, own.pixelStride = 1;
    barrier();
    bindPass(cmd, 36);
    m_devFuncs->vkCmdPushConstants(cmd, m_pipelineLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(own), &own);
    m_devFuncs->vkCmdDispatch(cmd, (pc.width + 15) / 16, (pc.height + 15) / 16, 1);
    barrier();
    bindPass(cmd, UINT32_MAX);
    m_devFuncs->vkCmdPushConstants(cmd, m_pipelineLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pc), &pc);
    mark(cmd, "distant");
}
