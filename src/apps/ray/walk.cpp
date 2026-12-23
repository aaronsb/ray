#include "ray_renderer.h"
#include <QCursor>
#include <QKeyEvent>
#include <QMouseEvent>
#include <algorithm>
#include <iterator>

// The first-person camera. The walker collides with the scene; this file
// feeds it keys and time, and turns its position into Ray's orbit camera.

namespace {
parametric::Vec3 eyeOf(const RayCamera& camera) {
    parametric::Vec3 eye;
    camera.getPosition(eye.x, eye.y, eye.z);
    return eye;
}
} // namespace

void RayRenderer::lookFrom(const parametric::Vec3& eye) {
    // Keep the orbit distance, so that orbiting resumes around a point ahead.
    const auto ahead = m_camera.forward() * m_camera.distance;
    m_camera.targetX = eye.x + ahead.x();
    m_camera.targetY = eye.y + ahead.y();
    m_camera.targetZ = eye.z + ahead.z();
    m_walkCamera = m_camera;
}

bool RayRenderer::setWalking(bool on) {
    if (on == m_walking) return true;
    if (on && (exporting() || m_capturePending || m_bakeView || m_field.room)) return false;
    m_walking = on;
    m_walkInput = {};
    if (on) {
        setOrbitSpeed(0);
        if (!m_walker) buildWalker();
        moveWalkerScenery();
        m_walker->start(eyeOf(m_camera));
        m_walkCamera = m_camera;
    } else if (m_scene) {
        // Rejoin the path, also while the tracks are paused.
        try {
            applyTrackCamera(parametric::SceneLoader::sample(*m_scene, m_trackTime));
        } catch (const std::exception& ex) {
            qWarning("The camera path is unavailable: %s", ex.what());
        }
    }
    markCameraMotion();
    emit static_cast<RayWindow*>(m_window)->walkChanged(on);
    return true;
}

void RayRenderer::buildWalker() {
    m_walker = std::make_unique<Walker>(m_walkHeight);
    m_walkerInstances = 0;
    std::vector<size_t> meshes;
    for (const auto& r : m_meshRanges) {
        // Walk through leaves and anything else with holes cut by an image.
        std::vector<parametric::GPUTriangle> solid;
        const auto first = m_meshTriangles.begin() + r.triBase;
        std::copy_if(first, first + r.triCount, std::back_inserter(solid),
                     [&](const auto& t) { return meshes.size() == m_surfaceMesh || !m_materials.hasMask(t.materialId); });
        meshes.push_back(m_walker->addMesh(m_meshVertices.data(), solid.data(), solid.size()));
    }
    // Simulated bodies come and go. The walker passes through them.
    if (!m_physics)
        for (const auto& instance : m_meshInstances) {
            m_walker->addInstance(meshes[instance.meshId], instance.xform);
            ++m_walkerInstances;
        }
    // The collision surface of a captured scene is already in world space.
    if (m_surfaceMesh != UINT32_MAX) m_walker->addInstance(meshes[m_surfaceMesh], {});
    if (m_floor.enabled) m_walker->setFloor(m_floor.y);
}

void RayRenderer::moveWalkerScenery() {
    for (size_t i = 0; i < m_walkerInstances; ++i) m_walker->moveInstance(i, m_meshInstances[i].xform);
    m_walker->setShapes(m_csgScene, [this](uint32_t root) {
        const auto material = m_csgScene.nodes()[root].materialId;
        return m_materials.materials()[material].type != uint32_t(parametric::MaterialType::Emissive);
    });
}

void RayRenderer::advanceWalk(double seconds) {
    // A named view, Home or the inspector moved the camera. Go on from there.
    const auto &now = m_camera, &last = m_walkCamera;
    if (now.targetX != last.targetX || now.targetY != last.targetY || now.targetZ != last.targetZ ||
        now.distance != last.distance || now.azimuth != last.azimuth || now.elevation != last.elevation)
        m_walker->start(eyeOf(m_camera));
    moveWalkerScenery();
    m_walkBusy = m_walker->step(seconds, m_walkInput, m_camera.azimuth, m_camera.elevation);
    const auto eye = m_walker->eye(), shown = eyeOf(m_camera);
    const float moved = std::max({std::abs(eye.x - shown.x), std::abs(eye.y - shown.y), std::abs(eye.z - shown.z)});
    // Rounding in the orbit camera must not restart the refinement of a still view.
    if (moved > 1e-5f * std::max(1.f, m_camera.distance)) {
        lookFrom(eye);
        markCameraMotion();
    } else
        m_walkCamera = m_camera;
}

void RayRenderer::turnHead(float dAzimuth, float dElevation) {
    if (exporting() || m_bakeView) return;
    m_camera.rotate(dAzimuth, dElevation);
    lookFrom(m_walker->eye());
    markCameraMotion();
}

void RayRenderer::setWalkInput(const Walker::Input& input) {
    m_walkInput = input;
    m_window->requestUpdate();
}

void RayRenderer::changePace(float steps) {
    m_walker->pace = std::clamp(m_walker->pace * std::pow(1.15f, steps), .1f, 10.f);
}

bool RayWindow::walking() const { return m_renderer && m_renderer->walking(); }

bool RayWindow::setWalking(bool on) {
    if (!m_renderer || !m_renderer->setWalking(on)) return false;
    m_walkKeys.clear();
    if (m_renderer->physics()) m_renderer->physics()->release();
    drag = Drag::None;
    holdPointer(on && isActive());
    return true;
}

// Hide the cursor and keep it in the middle, so that turning never ends at the
// edge of the window. Where the desktop refuses to move it, dragging turns.
void RayWindow::holdPointer(bool on) {
    m_holding = on;
    if (on && m_canWarp) {
        setCursor(Qt::BlankCursor);
        centerPointer(mapFromGlobal(QCursor::pos()));
    } else
        unsetCursor();
}

void RayWindow::centerPointer(QPointF from) {
    m_warpFrom = m_lastMousePos = from;
    m_warping = true;
    QCursor::setPos(mapToGlobal(QPoint(width() / 2, height() / 2)));
}

void RayWindow::walkMouse(QMouseEvent* event) {
    if (!m_holding) return;
    const QPointF at = event->position(), center(width() / 2, height() / 2);
    auto far = [](QPointF a, QPointF b) { return QPointF(a - b).manhattanLength(); };
    if (m_warping && far(m_warpFrom, center) > 40) {
        // The first event after a move shows whether the cursor followed.
        if (far(at, center) < far(at, m_warpFrom))
            m_lastMousePos = center;
        else if (++m_failedWarps > 3) {
            m_canWarp = false;
            unsetCursor();
        }
    }
    const bool settled = m_warping && m_lastMousePos == center;
    m_warping = false;
    if (settled) m_failedWarps = 0;
    const QPointF delta = at - m_lastMousePos;
    m_lastMousePos = at;
    if (!m_canWarp && event->buttons() == Qt::NoButton) return;
    if (!delta.isNull()) m_renderer->turnHead(-delta.x() * .0025f, delta.y() * .0025f);
    if (m_canWarp && far(at, center) > std::min(width(), height()) / 4) centerPointer(at);
}

bool RayWindow::walkKey(QKeyEvent* event, bool down) {
    static const QSet<int> keys{Qt::Key_W,  Qt::Key_A,    Qt::Key_S,    Qt::Key_D,     Qt::Key_Up,   Qt::Key_Down,
                                Qt::Key_Left, Qt::Key_Right, Qt::Key_Space, Qt::Key_Shift};
    const int key = event->key();
    if (!keys.contains(key)) return false;
    if (down && event->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)) return false;
    if (event->isAutoRepeat()) return true;
    if (down) m_walkKeys.insert(key);
    else m_walkKeys.remove(key);
    auto held = [&](int a, int b) { return float(m_walkKeys.contains(a) || m_walkKeys.contains(b)); };
    Walker::Input input;
    input.forward = held(Qt::Key_W, Qt::Key_Up) - held(Qt::Key_S, Qt::Key_Down);
    input.right = held(Qt::Key_D, Qt::Key_Right) - held(Qt::Key_A, Qt::Key_Left);
    input.up = input.jump = m_walkKeys.contains(Qt::Key_Space);
    input.run = m_walkKeys.contains(Qt::Key_Shift);
    m_renderer->setWalkInput(input);
    return true;
}
