// Restoring a camera takes a scene that is already open. Only the caller
// knows which reality and generation supplied that scene.
#include "live_land.h"
#include "live_fall.h"
#include <QJsonDocument>
#include <QVulkanFunctions>
#include <cmath>

QString RayRenderer::renderedView() const {
    // Qt owns queue submission and presentation. At this point frameReady
    // returned and the graphics queue can be drained for this one request.
    // No compositor or physical display acknowledgement is available here.
    if (!m_submitted || m_submitted->frame != m_totalFrames || !m_window->isValid() ||
        m_devFuncs->vkQueueWaitIdle(m_window->graphicsQueue()) != VK_SUCCESS)
        return {};
    auto sample = describeView(*m_submitted, true);
    reportDistant(sample);
    return QString::fromUtf8(QJsonDocument(sample).toJson(QJsonDocument::Compact));
}

namespace {
using Vec = RayCamera::Vec;

bool vectorOf(const QJsonValue& field, Vec& out) {
    const auto row = field.toArray();
    if (row.size() != 3) return false;
    for (int n = 0; n < 3; ++n) {
        if (!row[n].isDouble()) return false;
        out[n] = row[n].toDouble();
        if (!std::isfinite(out[n]) || std::abs(out[n]) > 1e18) return false;
    }
    return true;
}

bool near(const Vec& a, const QVector3D& b) {
    for (int n = 0; n < 3; ++n)
        if (std::abs(a[n]-b[n]) > 1e-6 * std::max(1.,std::abs(a[n]))) return false;
    return true;
}
} // namespace

bool RayRenderer::restoreView(const QString& token, QString& reason) {
    const auto refuse = [&](const char* why) {
        reason = QStringLiteral("Invalid view ") + why;
        return false;
    };
    if (m_restore || exporting() || m_capturePending || travelling() || token.size() > 32768)
        return refuse("request.");
    const auto bytes = QByteArray::fromBase64(token.toLatin1(), QByteArray::Base64UrlEncoding |
                                                              QByteArray::AbortOnBase64DecodingErrors);
    const auto o = QJsonDocument::fromJson(bytes).object();
    const bool world = m_camera.frame();
    if (o["sample"] != "rendered" || o["lastRecordedFrame"].toInteger() <= 0 ||
        o["frame"] != (world ? "world" : "scene"))
        return refuse("sample or coordinate frame.");

    // Older projections used the default radius and carried no explicit datum.
    const auto radius = o["terrain"].toObject().value("referenceRadiusM");
    if ((!radius.isUndefined() && (!world || !radius.isDouble() || radius.toDouble() != m_camera.frame()->radius)) ||
        (radius.isUndefined() && world && m_camera.frame()->radius != parametric::Planet::radius))
        return refuse("terrain reference radius.");

    // Construct and validate a full candidate before moving anything.
    CameraSample next{};
    Vec position, target, forward, up;
    using namespace land_math;
    if (!vectorOf(o["position"], position) || !vectorOf(o["target"], target) ||
        !vectorOf(o["forward"], forward) || !vectorOf(o["up"], up) ||
        std::abs(dot(forward,forward)-1) > 1e-5 || std::abs(dot(up,up)-1) > 1e-5 ||
        std::abs(dot(forward,up)) > 1e-5)
        return refuse("position or orientation.");

    const auto between = [&](const char* key, double lo, double hi) {
        const auto value = o[key];
        return value.isDouble() && value.toDouble() >= lo && value.toDouble() <= hi;
    };
    if (!between("timeSeconds", 0, 1e12) || (!m_scene && o["timeSeconds"].toDouble() != 0) ||
        !between("distance", 1e-12, 1e16) || !between("filmScale", .0001, 100) ||
        !between("aperture", 0, 100) || !between("focusDistance", .00099999, 1e6) ||
        !between("exposureStops", -10, 16) ||
        std::abs(o["filmScale"].toDouble() * o["focalLengthMm"].toDouble() - 24.) > .0001)
        return refuse("clock or lens.");
    next.seconds = o["timeSeconds"].toDouble();
    // Earlier fixed-clock samples have no pause field.
    next.paused = o["paused"].toBool(true);
    if ((o.contains("paused") && !o["paused"].isBool()) || (!next.paused && !m_scene))
        return refuse("track clock.");
    next.aperture = o["aperture"].toDouble();
    next.focus = o["focusDistance"].toDouble();
    next.exposure = o["exposureStops"].toDouble();
    const auto mode = o["exposureMode"];
    if (mode.isUndefined() != exposureWords().isEmpty() ||
        (!mode.isUndefined() && mode != "fixed" && mode != "eye" && mode != "camera"))
        return refuse("exposure.");
    next.adapts = mode != "fixed";
    next.centered = mode == "camera";
    const auto nav = o["navigation"];
    if (nav != "flight" && nav != "walk" && nav != "camera")
        return refuse("navigation.");
    next.walking = nav != "camera";
    next.flying = nav == "flight";
    // A saved view predating the canonical-frame flag still carries XYZ.
    next.cartesian = (m_land && m_land->canonicalFrame) || o["cartesian"].toBool();
    if ((o.contains("cartesian") && !o["cartesian"].isBool()) ||
        (next.cartesian && (!world || m_ground))) return refuse("Cartesian frame.");

    auto& camera = next.camera;
    const float distance = o["distance"].toDouble();
    camera.filmScale = o["filmScale"].toDouble();
    if (world) {
        if (!m_land || !m_land->planet || dot(position,position) < 1. ||
            (!m_land->movable() && !m_land->start.withinColumn(position)))
            return refuse("world position.");
        camera.setDistance(distance);
        camera.stand(*m_camera.frame(),position,forward,cross(forward,up),o["rolled"].toBool());
        const auto aim = camera.worldTarget();
        for (int n = 0; n < 3; ++n)
            if (std::abs(aim[n] - target[n]) > 1e-10 * std::max({1., double(distance), std::abs(target[n])}))
                return refuse("world target.");
    } else {
        if (!between("azimuth",-1e9,1e9) || !between("elevation",-1e9,1e9))
            return refuse("orbit.");
        camera.circle({float(target[0]),float(target[1]),float(target[2])},distance,
                      o["azimuth"].toDouble(),o["elevation"].toDouble());
        if (!near(position,camera.position()) || !near(forward,camera.forward()) || !near(up,camera.up()))
            return refuse("orbit orientation.");
    }

    if (!static_cast<RayWindow*>(m_window)->setWalking(next.walking))
        return refuse("walk mode.");
    setOrbitSpeed(0);
    m_restore = next;
    expectChange();
    return true;
}

// Run inside the next command buffer so terrain can rebase before the first
// restored image. Hold input, camera tracks and walking for that one frame.
void RayRenderer::applyView(VkCommandBuffer cmd) {
    const auto& v = *m_restore;
    if (m_scene) {
        m_trackTime = v.seconds;
        m_seeking = true;
        advanceTracks(cmd,0);
        m_tracksPaused = v.paused;
    }
    m_camera = v.camera;
    m_render.focalLength = 24.f/m_camera.filmScale;
    m_render.aperture = v.aperture;
    m_render.focusDistance = v.focus;
    setExposure(v.exposure,v.adapts,v.centered);
    m_walkWaits.reset();
    m_waitToHover = m_aloft = m_launch = false;
    m_walkInput = {};
    m_walkSpeed = {};
    m_gait = {};
    m_gaitAway = {};
    m_roll = m_leant = 0;
    m_spaceFor = 0;
    if (m_camera.frame()) {
        m_land->cartesian = v.cartesian;
        m_land->relocate(cmd,m_camera.world());
    } else jumped();
    if (m_walking) {
        startWalker(v.flying, true);
        if (m_flying != v.flying) m_walker->fly(m_flying = v.flying);
    }
    markCameraMotion();
}

// The caller supplies only the primary direction and radiometry. Distant
// descriptors and surface coefficients remain those of the loaded scene.
bool RayRenderer::queueEpoch(const QJsonArray& a, int patience, QString& reason) {
    const auto refuse = [&](const char* why) { reason = QString::fromLatin1(why); return false; };
    if (a[2].toInteger() != m_sceneSerial || !static_cast<RayWindow*>(m_window)->showingScene())
        return refuse("Scene changed.");
    if (!m_epochSeconds || !m_land || !m_ground || !m_land->planet || !m_lights.sun.ofPlanet)
        return refuse("A ground scene with an explicit epoch and world-space sun is required.");
    if (a[3].toDouble() != *m_epochSeconds) return refuse("Scene epoch changed.");
    if (m_lights.directional || (m_scene && (m_scene->animated.count("sun") || m_scene->animated.count("light"))))
        return refuse("Other directional lights and light tracks require a scene reload.");
    if (m_epochSun || m_restore || travelling() || m_land->movingToPlace() || exporting() || m_capturePending ||
        m_bakeView || !m_submitted || !m_window->isValid() || !m_window->isExposed())
        return refuse("Wait for a visible, idle scene.");
    const double length = std::hypot(a[5].toDouble(), a[6].toDouble(), a[7].toDouble());
    if (!std::isfinite(length) || std::abs(length - 1.) > 1e-5)
        return refuse("The solar direction must be a unit vector.");
    auto sun = m_lights.sun;
    for (int i = 0; i < 3; ++i) sun.toward[i] = a[5+i].toDouble() / length;
    sun.r = a[8].toDouble();
    sun.g = a[9].toDouble();
    sun.b = a[10].toDouble();
    sun.intensity = a[11].toDouble();
    sun.ambient = a[12].toDouble();
    sun.angularRadius = a[13].toDouble();
    m_epochSun = EpochSun{a[1].toInteger(), a[4].toDouble(), sun, QDeadlineTimer(patience,Qt::PreciseTimer), {}};
    expectChange();
    return true;
}

void RayRenderer::applyEpoch(VkCommandBuffer cmd) {
    if (m_epochSun->deadline.hasExpired() || m_restore || travelling() || m_land->movingToPlace() ||
        m_capturePending || exporting() || m_bakeView)
        return finishEpoch(false);

    if (!m_sceneEpochSeconds) m_sceneEpochSeconds = m_epochSeconds;
    m_epochSeconds = m_epochSun->seconds; // also read by the anchored sea packet on this frame
    const auto& old = m_lights.sun;
    const auto& sun = m_epochSun->sun;
    if (std::equal(std::begin(old.toward),std::end(old.toward),sun.toward) &&
        old.r == sun.r && old.g == sun.g && old.b == sun.b && old.intensity == sun.intensity &&
        old.ambient == sun.ambient && old.angularRadius == sun.angularRadius) return;
    m_lights.sun = sun;
    m_land->sunFromStart();
    uploadLights(cmd);
    // As for a lighting track, keep geometry resident. The land compares
    // the new direction with its cached shadows and cloud maps each frame.
    if (!m_field.clear) {
        m_field.follow = true;
        m_field.remembered = false;
        m_memoryRest = 0;
    }
    m_sheetBands = 0;
    m_causticsNeedUpdate = true;
    if (m_causticsActive) updateCausticGridBounds();
    m_shadowReset = true;
    markCameraMotion();
}

// Qt owns the submission fence. Append a zero-work fence on the same
// graphics queue after frameReady and keep that frame's exact sample.
// Later frames may continue rendering without blocking the event loop.
void RayRenderer::fenceEpoch() {
    if (!m_submitted) return finishEpoch(false);
    if (m_falls && m_falls->awaitingWaveStep(m_epochSun->seconds)) {
        m_window->requestUpdate();
        return;
    }
    VkFenceCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    VkFence fence;
    if (m_devFuncs->vkCreateFence(m_window->device(), &info, nullptr, &fence) != VK_SUCCESS)
        return finishEpoch(false);
    m_epochFence = fence;
    if (m_devFuncs->vkQueueSubmit(m_window->graphicsQueue(), 0, nullptr, fence) != VK_SUCCESS)
        return finishEpoch(false);
    m_epochSun->view = describeView(*m_submitted, true);
    // Sample the hull at submission, before another frame can move it
    // while the fence is pending. Keep ordinary pose updates lightweight.
    if (m_falls && m_falls->count()) {
        auto terrain = m_epochSun->view["terrain"].toObject();
        terrain["dynamics"] = m_falls->observations();
        m_epochSun->view["terrain"] = terrain;
    }
    reportDistant(m_epochSun->view);
    if (!m_epochPoll.interval()) {
        m_epochPoll.setInterval(4);
        m_epochPoll.callOnTimeout(m_window, [this] {
            const auto status = m_devFuncs->vkGetFenceStatus(m_window->device(),m_epochFence);
            if (status != VK_NOT_READY) finishEpoch(status == VK_SUCCESS);
        });
    }
    m_epochPoll.start();
}

void RayRenderer::finishEpoch(bool ok) {
    if (!m_epochSun) return;
    if (m_epochFence) {
        m_epochPoll.stop();
        m_devFuncs->vkDestroyFence(m_window->device(),m_epochFence,nullptr);
        m_epochFence = VK_NULL_HANDLE;
    }
    const auto pending = std::move(*m_epochSun);
    m_epochSun.reset();
    emit static_cast<RayWindow*>(m_window)->epochApplied(pending.id, ok ? pending.view : QJsonObject{});
}
