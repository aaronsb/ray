// Restoring a camera takes a scene that is already open. Only the caller
// knows which reality and generation supplied that scene.
#include "live_land.h"
#include "live_fall.h"
#include "epoch_blend.h"
#include "show.h"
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
    // Older views and fixed local scenes leave the scene's wind alone.
    if (o.contains("windTimeSeconds")) {
        if (!between("windTimeSeconds", 0, 1e12)) return refuse("wind clock.");
        if (world && m_land && (windy() || m_land->flowing) && m_land->movable())
            next.windTime = o["windTimeSeconds"].toDouble();
    }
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
    // relocate() rebuilds the sky frame from this phase at the saved pose.
    if (v.windTime) m_windTime = *v.windTime;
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
    if (m_focusGain) restoreFocusGain(cmd);
    markCameraMotion();
}

bool RayRenderer::focusReady(QString& reason) const {
    if (!m_land || !m_land->planet || m_ground || !m_camera.frame() || !m_land->movable() ||
        !m_gaussianFile.empty() || m_splatPass || m_physics || !m_lights.lamps.empty() ||
        (m_falls && (m_falls->count() || m_falls->waits())))
        reason = "A groundless world frame without local objects is required.";
    else if (!distantReady(m_displaySlices, spectralView().emission()))
        reason = "Use the distant picture with levels and zero aperture.";
    else if (hasTracks() || autoOrbit() || autoSpin() || m_walkWaits || (m_walking && (!m_flying || !m_walker)))
        reason = "Use a stationary camera or free flight without tracks.";
    else return true;
    return false;
}

bool RayRenderer::queueEpoch(const QJsonArray& a, int patience, QString& reason) {
    const auto refuse = [&](const char* why) { reason = QString::fromLatin1(why); return false; };
    if (a[2].toInteger() != m_sceneSerial || !static_cast<RayWindow*>(m_window)->showingScene())
        return refuse("Scene changed.");
    if (!m_epochSeconds || !m_land || !m_land->planet)
        return refuse("A world scene with an explicit epoch is required.");
    if (a[3].toDouble() != *m_epochSeconds) return refuse("Scene epoch changed.");
    if (!m_epochInterval.isEmpty())
        return refuse("Interrupted surface segment. Resolve the paused scene before resuming.");
    if (m_pendingEpoch || m_restore || travelling() || m_land->movingToPlace() || exporting() || m_capturePending ||
        m_bakeView || !m_submitted || !m_window->isValid() || !m_window->isExposed())
        return refuse("Wait for a visible, idle scene.");

    const auto queue = [&](const auto& update) {
        m_pendingEpoch = PendingEpoch{a[1].toInteger(), a[4].toDouble(), update, QDeadlineTimer(patience,Qt::PreciseTimer), {}};
        expectChange();
        return true;
    };
    if (a[0] == "epoch-focus") {
        if (!focusReady(reason)) return false;
        auto focus = EpochFocus::read(a,distantBodies(),reason,m_scenePath,distantPictures(),m_camera.frame()->radius);
        if (!focus || !focus->follow(m_camera,distantBodies(),reason)) return false;
        return queue(*focus);
    }
    if (!m_ground || !m_lights.sun.ofPlanet)
        return refuse("A ground scene with an explicit epoch and world-space sun is required.");
    if (m_scene && (m_scene->animated.count("sun") || m_scene->animated.count("light")))
        return refuse("Light tracks require a scene reload.");
    if (a[0] == "epoch-spheres" && !m_camera.frame()) return refuse("A surface frame is required.");
    const auto lighting = a[0] == "epoch-spheres"
        ? EpochLighting::frame(a,m_lights,distantBodies(),m_camera.frame()->radius,reason)
        : EpochLighting::read(a,m_lights,reason);
    if (!lighting) return false;
    if (lighting->sky) {
        if (m_scene && m_scene->animated.count("aperture"))
            return refuse("Sky previews require a fixed zero aperture.");
        if (!distantReady(m_displaySlices, spectralView().emission()))
            return refuse("Sky previews require the distant picture with levels, zero aperture and a visible-light spectrum.");
    }
    queue(*lighting);
    // Only a previously submitted surface pose can start a segment. Dynamic
    // hulls need their own wave acknowledgement at the exact endpoint.
    const double span = std::abs(m_pendingEpoch->seconds - *m_epochSeconds);
    if (lighting->blendMs && span > 0 && span <= 1000 && (!m_falls || !m_falls->count())) {
        auto previous = surfaceStart();
        if (previous && epoch_blend::compatible(*previous,*lighting)) {
            m_pendingEpoch->start = std::move(previous);
            m_pendingEpoch->from = *m_epochSeconds;
            m_pendingEpoch->segment.start();
        }
    }
    return true;
}

void RayRenderer::applyEpoch(VkCommandBuffer cmd) {
    if (m_pendingEpoch->deadline.hasExpired() || m_restore || travelling() || m_land->movingToPlace() ||
        m_capturePending || exporting() || m_bakeView)
        return finishEpoch(false);

    const auto advance = [this] {
        if (!m_sceneEpochSeconds) m_sceneEpochSeconds = m_epochSeconds;
        m_epochSeconds = m_pendingEpoch->seconds;
    };
    if (const auto* focus = std::get_if<EpochFocus>(&m_pendingEpoch->update)) {
        // Input can change the camera after validation, so calculate the
        // final pose again before committing either the sphere or the eye.
        QString reason;
        if (!focusReady(reason)) return finishEpoch(false);
        const auto camera = focus->follow(m_camera,distantBodies(),reason);
        if (!camera || !orientFocus(*focus)) return finishEpoch(false);
        advance();
        if (m_walking) {
            // The host may choose entirely new scene axes at this epoch.
            // Follow the eye with the velocity too, even after key release.
            const auto axes = [](const RayCamera& c) {
                const auto v = [](QVector3D a) { return parametric::Vec3{a.x(),a.y(),a.z()}; };
                return Walker::FlightAxes{v(c.right()), v(c.up()), v(c.forward())};
            };
            m_walker->reframeFlight(axes(m_camera), axes(*camera));
        }
        m_camera = *camera;
        m_land->cartesian = true;
        if (m_walking) {
            const auto eye = m_camera.position() - m_gaitAway;
            m_walker->shift({eye.x(),eye.y(),eye.z()});
            walkFromHere();
        }
        markCameraMotion();
        return;
    }

    auto& pending = *m_pendingEpoch;
    const auto& target = std::get<EpochLighting>(pending.update);
    std::optional<EpochLighting> sample;
    double seconds = pending.seconds;
    if (pending.start) {
        const double f = double(pending.segment.nsecsElapsed()) / (1.e6 * target.blendMs);
        if (f < 1) {
            sample = epoch_blend::between(*pending.start,target,f);
            seconds = pending.from + (pending.seconds - pending.from) * f;
        } else pending.start.reset();
        pending.maxStep = std::max(pending.maxStep,std::abs(seconds - *m_epochSeconds));
    }
    const auto& lighting = sample ? *sample : target;
    // A lens or spectral change can arrive between validation and the frame.
    // Check again before orientSky mutates the loaded spheres or time advances.
    if (lighting.sky && !distantReady(m_displaySlices, spectralView().emission())) return finishEpoch(false);
    if (!orientSky(lighting.sky)) return finishEpoch(false);
    if (!m_sceneEpochSeconds) m_sceneEpochSeconds = m_epochSeconds;
    // If a later frame fails, the host can still identify this exact
    // interval and transfer just its camera onto the last confirmed scene.
    if (sample) {
        if (m_epochInterval.isEmpty())
            m_epochInterval = {{"requestId",pending.id},{"from",pending.from},{"to",pending.seconds}};
    } else m_epochInterval = {};
    m_epochSeconds = seconds; // also read by the anchored sea packet on this frame
    if (lighting.matches(m_lights)) return;
    m_lights.sun = lighting.sun;
    m_lights.directional = lighting.extra;
    // Rotate both world directions into the current frame for one buffer upload.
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
    // The final fence covers all preceding submissions on this queue.
    // An intermediate image never acknowledges a provider endpoint.
    if (m_pendingEpoch->start) {
        ++m_pendingEpoch->intermediate;
        m_window->requestUpdate();
        return;
    }
    if (m_falls && m_falls->awaitingWaveStep(m_pendingEpoch->seconds)) {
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
    m_pendingEpoch->view = describeView(*m_submitted, true);
    // Sample the hull at submission, before another frame can move it
    // while the fence is pending. Keep ordinary pose updates lightweight.
    if (m_falls && m_falls->count()) {
        auto terrain = m_pendingEpoch->view["terrain"].toObject();
        terrain["dynamics"] = m_falls->observations();
        m_pendingEpoch->view["terrain"] = terrain;
    }
    reportDistant(m_pendingEpoch->view);
    if (m_pendingEpoch->segment.isValid())
        m_pendingEpoch->view["epochSegment"] = QJsonObject{{"from",m_pendingEpoch->from},
            {"intermediateFrames",int(m_pendingEpoch->intermediate)},{"maxStepSeconds",m_pendingEpoch->maxStep}};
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
    if (!m_pendingEpoch) return;
    if (m_epochFence) {
        m_epochPoll.stop();
        m_devFuncs->vkDestroyFence(m_window->device(),m_epochFence,nullptr);
        m_epochFence = VK_NULL_HANDLE;
    }
    const auto pending = std::move(*m_pendingEpoch);
    m_pendingEpoch.reset();
    emit static_cast<RayWindow*>(m_window)->epochApplied(pending.id, ok ? pending.view : QJsonObject{});
}
