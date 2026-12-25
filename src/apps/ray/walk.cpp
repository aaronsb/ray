#include "live_land.h"
#include "live_fall.h"
#include <QCursor>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <algorithm>
#include <iterator>
#include <map>

// The first-person camera. The walker collides with the scene; this file
// feeds it keys and time, and moves Ray's camera along with it.

namespace {
parametric::Vec3 eyeOf(const RayCamera& camera) {
    parametric::Vec3 eye;
    camera.getPosition(eye.x, eye.y, eye.z);
    return eye;
}
} // namespace

void RayRenderer::turn(float degrees) {
    m_camera.turn(degrees);
    walkFromHere();
    markCameraMotion();
}

std::optional<Place> RayRenderer::place() const { return m_land ? m_land->place() : std::nullopt; }

std::optional<Spot> RayRenderer::spot() const { return m_land ? m_land->spot() : std::nullopt; }

bool RayRenderer::goTo(const Place& to, std::string* remark) {
    if (!m_land) {
        if (remark) *remark = "This scene has no planet.";
        return false;
    }
    if (!m_land->go(to, remark)) return false;
    setOrbitSpeed(0);
    if (!m_walking) m_tracksPaused = true; // a path would pull the camera back
    m_window->requestUpdate();
    return true;
}

bool RayRenderer::setWalking(bool on) {
    if (on == m_walking) return true;
    // An export holds the camera. Leaving would move it as much as entering.
    if (exporting() || m_capturePending || m_bakeView || (on && m_field.room)) return false;
    m_walking = on;
    m_walkInput = {}, m_walkSpeed = {};
    if (on) {
        setOrbitSpeed(0);
        if (!m_walker) buildWalker();
        moveWalkerScenery();
        startWalker();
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

// Begin at the camera, with nothing left of an earlier walk or fall.
void RayRenderer::startWalker() {
    const auto eye = eyeOf(m_camera);
    if (m_land) {
        const float ground = m_land->height(eye.x, eye.z);
        m_flying = m_walker->startAbove(eye, ground);
        m_walker->haste = std::clamp((eye.y - ground) / 10, 1.f, 5e5f);
    }
    else m_walker->start(eye);
    walkFromHere();
}

void RayRenderer::buildWalker() {
    m_walker = std::make_unique<Walker>(m_walkHeight);
    // Milliseconds, to try out how smooth the keys and the mouse should be.
    if (qEnvironmentVariableIsSet("RAY_KEY_EASE")) m_walker->ease = qEnvironmentVariable("RAY_KEY_EASE").toFloat() / 1000;
    if (qEnvironmentVariableIsSet("RAY_MOUSE_EASE")) m_mouseEase = qEnvironmentVariable("RAY_MOUSE_EASE").toFloat() / 1000;
    m_walkerInstances = 0;
    std::map<std::pair<uint32_t, bool>, size_t> meshes;
    auto collider = [&](uint32_t id, bool ownMaterials) {
        const auto& r = m_meshRanges[id];
        const auto first = m_meshTriangles.begin() + r.triBase, last = first + r.triCount;
        // Walk through leaves and other triangles with holes cut by an image.
        // As in the picture, one material for the whole instance fills the holes.
        auto cut = [&](const auto& t) { return m_materials.hasMask(t.materialId); };
        const bool holes = ownMaterials && std::any_of(first, last, cut);
        const auto [found, added] = meshes.try_emplace({id, holes});
        if (added) {
            std::vector<parametric::GPUTriangle> solid;
            std::copy_if(first, last, std::back_inserter(solid), [&](const auto& t) { return !holes || !cut(t); });
            found->second = m_walker->addMesh(m_meshVertices.data(), solid.data(), solid.size());
        }
        return found->second;
    };
    // Simulated bodies come and go. The walker passes through them.
    if (!m_physics)
        for (size_t i = 0; i < (m_land ? m_land->others : m_meshInstances.size()); ++i) {
            const auto& instance = m_meshInstances[i];
            m_walker->addInstance(collider(instance.meshId, instance.materialId == UINT32_MAX), instance.xform);
            ++m_walkerInstances;
        }
    // The collision surface of a captured scene is already in world space.
    if (m_surfaceMesh != UINT32_MAX) m_walker->addInstance(collider(m_surfaceMesh, false), {});
    if (m_floor.enabled) m_walker->setFloor(m_floor.y);
    if (m_land) m_walker->setFloor(m_land->height(eyeOf(m_camera).x, eyeOf(m_camera).z));
}

void RayRenderer::moveWalkerScenery() {
    for (size_t i = 0; i < m_walkerInstances; ++i) m_walker->moveInstance(i, m_meshInstances[i].xform);
    m_walker->setShapes(m_csgScene, [this](uint32_t root) {
        const auto material = m_csgScene.nodes()[root].materialId;
        return m_materials.materials()[material].type != uint32_t(parametric::MaterialType::Emissive);
    });
}

// The mean over about .05 s, since steps and pictures do not match.
void RayRenderer::measureWalk(const parametric::Vec3& before, double seconds) {
    if (seconds <= 0) return;
    const auto now = m_walker->eye();
    const QVector3D speed = QVector3D(now.x - before.x, now.y - before.y, now.z - before.z) / float(seconds);
    m_walkSpeed += (speed - m_walkSpeed) * (1 - std::exp(-float(seconds) / .05f));
    if (m_walkSpeed.length() < 1e-3f) m_walkSpeed = {};
}

void RayRenderer::advanceWalk(double seconds) {
    seconds = m_walkTime.next(seconds);
    // A named view, Home or the inspector moved the camera. Go on from there.
    if (!m_camera.stands(m_walkCamera)) m_walker->start(eyeOf(m_camera)), walkFromHere(), m_turnLeft = m_turnDown = 0;
    const bool turns = m_turnLeft || m_turnDown;
    if (turns) turnOn(m_mouseEase > 0 ? 1 - std::exp(-float(std::min(seconds, .1)) / m_mouseEase) : 1), markCameraMotion();
    const auto before = m_walker->eye();
    moveWalkerScenery();
    if (m_land) {
        const float ground = m_land->height(m_walker->eye().x, m_walker->eye().z), above = m_walker->eye().y - ground;
        // Close to the ground, it and the trunks are solid. Until they are
        // made, and from high up, a floor at the height of the ground will do.
        const bool solid = above < 100 && m_falls->surround(*m_walker, m_walker->eye(), above < 10 ? 6 : 20);
        m_walker->setFloor(solid ? ground - 1 : ground);
        m_walker->bounce = std::max(0.f, m_falls->bounce);
        // The higher, the faster, or nobody would ever see the planet.
        // It takes a moment to follow, or a hill below would show in the speed.
        // Toward the ground it is quick, so that nobody runs into it.
        const float haste = std::clamp((m_walker->eye().y - ground) / 10, 1.f, 5e5f), time = haste > m_walker->haste ? .4f : .05f;
        m_walker->haste += (haste - m_walker->haste) * (1 - std::exp(-float(std::min(seconds, .1)) / time));
    }
    const auto ways = m_camera.ways();
    const auto way = [](const QVector3D& v) { return parametric::Vec3{v.x(), v.y(), v.z()}; };
    m_walkBusy = m_walker->step(seconds, m_walkInput, {way(ways.level), way(ways.ahead), way(ways.side), way(ways.over)});
    m_walkBusy |= turns;
    const auto to = m_walker->eye();
    measureWalk(before, seconds);
    const QVector3D eye(to.x, to.y, to.z);
    const bool planet = m_camera.frame();
    // On a planet the camera adds up the steps in doubles. The walker counts in
    // floats, and thousands of kilometers up those are meters apart.
    const auto by = eye - (planet ? m_walkEye : m_camera.position());
    const float moved = std::max({std::abs(by.x()), std::abs(by.y()), std::abs(by.z())});
    // Rounding must not restart the refinement of a still view.
    if (moved > (planet ? 2e-7f * eye.length() : 1e-5f * std::max(1.f, m_camera.distance()))) {
        if (planet) m_camera.move(by, 1 - std::exp(-std::min(seconds, .1) / .6)), m_walkEye = eye;
        else m_camera.standAt(eye);
        markCameraMotion();
    }
    m_walkCamera = m_camera;
}

void RayRenderer::turnHead(float dAzimuth, float dElevation) {
    if (exporting() || m_capturePending || m_bakeView) return;
    m_turnLeft += dAzimuth, m_turnDown += dElevation;
    if (m_mouseEase <= 0) turnOn(1);
    markCameraMotion();
}

// Turns the view by a share of what the mouse still asks for.
void RayRenderer::turnOn(float share) {
    if (std::hypot(m_turnLeft, m_turnDown) < 1e-5f) share = 1;
    const float left = m_turnLeft * share, down = m_turnDown * share;
    m_turnLeft -= left, m_turnDown -= down;
    if (m_camera.frame()) m_camera.look(left, down);
    else {
        const auto eye = m_walker->eye();
        m_camera.rotate(left, down);
        m_camera.standAt({eye.x, eye.y, eye.z});
    }
    m_walkCamera = m_camera;
}

void RayRenderer::setWalkInput(const Walker::Input& input) {
    // A tap can end before the next frame.
    if (input.jump && !m_walkInput.jump) m_walker->jump();
    m_walkInput = input;
    m_window->requestUpdate();
}

bool RayRenderer::toggleFlight() {
    if (!m_walking || !m_land) return false;
    m_flying = !m_flying;
    m_walker->fly(m_flying);
    return true;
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
    // An embedded viewer may still be waiting for the keyboard. focusInEvent
    // holds the pointer then.
    holdPointer(on && m_keyboard);
    return true;
}

// Wayland gives an embedded window the keyboard only on a click. Until then its
// container has it, and passes on what arrives.
bool RayWindow::eventFilter(QObject*, QEvent* event) {
    const bool direct = QGuiApplication::focusWindow() == this;
    switch (event->type()) {
    case QEvent::FocusIn: if (!direct) focusInEvent(static_cast<QFocusEvent*>(event)); return false;
    case QEvent::FocusOut: if (!direct) focusOutEvent(static_cast<QFocusEvent*>(event)); return false;
    case QEvent::KeyPress:
    case QEvent::KeyRelease: QCoreApplication::sendEvent(this, event); return event->isAccepted();
    default: return false;
    }
}

// Hide the cursor and keep it in the middle. Where the desktop refuses to move
// it, dragging turns.
void RayWindow::holdPointer(bool on) {
    m_holding = on;
    if (!on) return unsetCursor();
    setCursor(Qt::BlankCursor);
    const auto at = mapFromGlobal(QCursor::pos());
    if (m_pointer.enter({float(at.x()), float(at.y())}, pointerCenter())) centerPointer();
}

PointerHold::Point RayWindow::pointerCenter() const { return {float(width() / 2), float(height() / 2)}; }

void RayWindow::centerPointer() { QCursor::setPos(mapToGlobal(QPoint(width() / 2, height() / 2))); }

void RayWindow::walkMouse(QMouseEvent* event) {
    if (!m_holding) return;
    const auto at = event->position();
    const auto moved = m_pointer.move({float(at.x()), float(at.y())}, pointerCenter());
    if (!m_pointer.usable()) {
        unsetCursor();
        if (event->buttons() == Qt::NoButton) return;
    }
    if (moved.x || moved.y) m_renderer->turnHead(-moved.x * .0025f, moved.y * .0025f);
    if (m_pointer.stray(pointerCenter(), std::min(width(), height()) / 4)) centerPointer();
}

bool RayWindow::walkKey(QKeyEvent* event, bool down) {
    static const QSet<int> keys{Qt::Key_W,  Qt::Key_A,    Qt::Key_S,    Qt::Key_D,     Qt::Key_Up,   Qt::Key_Down,
                                Qt::Key_Left, Qt::Key_Right, Qt::Key_Space, Qt::Key_Shift};
    const int key = event->key();
    if (!keys.contains(key)) return false;
    if (down && event->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)) return false;
    if (event->isAutoRepeat()) return true;
    if (down && key == Qt::Key_Space) {
        // Twice in a row starts and ends flight.
        const auto at = event->timestamp();
        if (at - m_lastSpace < 300) m_renderer->toggleFlight(), m_lastSpace = 0;
        else m_lastSpace = at;
    }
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
