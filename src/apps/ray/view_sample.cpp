// Restoring a camera takes a scene that is already open. Only the caller
// knows which reality and generation supplied that scene.
#include "live_land.h"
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
