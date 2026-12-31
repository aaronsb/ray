#include "live_land.h"
#include "live_fall.h"
#include "launch.h"
#include "spatial_hud.h"
#include <QCursor>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QStyleHints>
#include <algorithm>
#include <iterator>
#include <utility>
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
    cancelJourney();
    m_camera.turn(degrees);
    walkFromHere();
    markCameraMotion();
}

std::optional<Place> RayRenderer::place() const { return m_land && !m_land->cartesian ? m_land->place() : std::nullopt; }

std::optional<Spot> RayRenderer::spot() const { return m_land && !m_land->cartesian ? m_land->spot() : std::nullopt; }

bool RayRenderer::travelling() const { return m_land && (m_land->journey || m_land->crossing); }

bool RayRenderer::cancelJourney() {
    if (!travelling()) return false;
    const auto crossing = std::exchange(m_land->crossing, {});
    m_land->journey.reset();
    if (m_walking) {
        m_walkInput = {}, m_walkSpeed = {}, m_roll = 0;
        m_gait = {}, m_gaitAway = {}, m_leant = 0, m_spaceFor = 0;
        m_aloft = m_launch = false;
        m_walkWaits.reset();
        const auto eye = m_camera.position();
        // Let the local ground catch up before asking the walker for a floor.
        if (m_ground && m_camera.frame() && m_land->movable() && (std::hypot(eye.x(), eye.z()) > 50000 || eye.y() < -50000) &&
            !qEnvironmentVariableIsSet("RAY_FIXED_FRAME") && m_bakeViews <= 1) {
            m_walkWaits = m_camera.frame()->at;
            m_waitToHover = true;
            m_walkBusy = true;
        } else startWalker(true);
    }
    walkFromHere();
    if (crossing && crossing->seconds > 0) {
        auto report = cameraReport();
        report["arrived"] = crossing->progress() >= 1;
        qInfo("Ray coast %s", QJsonDocument(report).toJson(QJsonDocument::Compact).constData());
    }
    m_window->requestUpdate();
    return true;
}

bool RayRenderer::goPose(const RayCamera::Vec& at, const RayCamera::Vec& forward, const RayCamera::Vec& up,
                         double focalMm, double seconds, QString& remark) {
    if (!m_land || m_ground || !m_camera.frame()) {
        remark = "A Cartesian pose needs a world frame without ground.";
        return false;
    }
    using Pose = CartesianFlight::Pose;
    const auto start = Pose::from(m_camera.world(), m_camera.worldForward(), m_camera.worldUp(), 24./m_camera.filmScale);
    const auto finish = Pose::from(at, forward, up, focalMm);
    if (!start || !finish) {
        remark = "Keep one unit from the origin and supply independent forward and up directions.";
        return false;
    }
    const auto flight = CartesianFlight::plan(*start, *finish, seconds);
    if (!flight) {
        remark = "A flight must stay at least one unit from the frame origin.";
        return false;
    }
    cancelJourney();
    setOrbitSpeed(0);
    if (!m_walking) m_tracksPaused = true;
    m_walkWaits.reset();
    m_waitToHover = false;
    clearPointer();
    m_land->begin(*flight);
    m_window->requestUpdate();
    return true;
}

bool RayRenderer::goTo(const Place& to, std::string* remark, bool ease, bool surface) {
    if (!m_land) {
        if (remark) *remark = "This scene has no planet.";
        return false;
    }
    if (!m_land->go(to, remark, ease, surface)) return false;
    clearPointer();
    setOrbitSpeed(0);
    if (!m_walking) m_tracksPaused = true; // a path would pull the camera back
    m_window->requestUpdate();
    return true;
}

bool RayRenderer::setWalking(bool on) {
    if (on == m_walking) return true;
    // An export holds the camera. Leaving would move it as much as entering.
    if (exporting() || m_capturePending || m_bakeView || (on && m_field.room)) return false;
    cancelJourney();
    m_walking = on;
    m_walkInput = {}, m_walkSpeed = {}, m_roll = 0, m_walkWaits.reset();
    if (on) m_leant = 0;
    else leanHead(0);
    m_gait = {}, m_gaitAway = {};
    jumped();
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
void RayRenderer::startWalker(bool hover, bool restore) {
    m_restoreGround.invalidate();
    const auto eye = eyeOf(m_camera);
    if (m_falls) m_falls->leave(*m_walker);
    // Nobody can stand on a ground that is left out.
    if (hover) {
        m_walker->setFloor(-1e30f);
        m_walker->fly(true);
        m_walker->start(eye);
        m_flying = true;
    } else if (m_land) {
        const float ground = m_ground ? m_land->height(eye.x, eye.z) : -1e30f;
        // A settled eye came from the local collision mesh. Starting on the
        // coarser height probe can push it up before that mesh arrives.
        const bool resume = restore && m_ground && std::abs(eye.y - ground - m_walkHeight) < 1.f;
        m_flying = m_walker->startAbove(eye, resume ? ground - 1 : ground);
        if (resume && !m_falls->surround(*m_walker, eye.y - ground)) {
            m_restoreGround.start();
            m_walkBusy = true;
        }
    } else m_walker->start(eye);
    walkFromHere();
}

void RayRenderer::buildWalker() {
    m_walker = std::make_unique<Walker>(m_walkHeight, float(m_surfaceGravity.value_or(9.8)));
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
void RayRenderer::measureWalk(const QVector3D& moved, double seconds) {
    m_walkSpeed = carriedSpeed(m_walkSpeed, moved, seconds, Walker::longest);
}

// Between flight and foot, by a touch of the ground and by Space held down.
void RayRenderer::heroics(float above, double seconds) {
    m_launch = m_launch && m_flying && m_walkInput.current().jump;
    if (m_flying) {
        m_spaceFor = 0;
        if (above > 1.6f * m_walkHeight) m_aloft = true;
        if (!m_aloft || above > 1.2f * m_walkHeight || m_walkInput.current().up > 0) return;
        m_gait.land(m_walkSpeed.length() * 1.6 / m_walkHeight);
        toggleFlight();
    } else {
        m_spaceFor = m_walkInput.current().jump ? m_spaceFor + std::min(seconds, Walker::longest) : 0;
        if (m_spaceFor < .4) return;
        toggleFlight();
        m_launch = true;
    }
    m_aloft = false;
}

bool RayRenderer::setSuperhero(bool on) {
    s_superhero = on;
    m_window->requestUpdate();
    return true;
}

void RayRenderer::advanceWalk(double seconds, qint64 nowNs) {
    // A named view, Home or the inspector moved the camera. Go on from there.
    if (!m_camera.stands(m_walkCamera)) {
        m_walkWaits.reset();
        m_waitToHover = false;
        m_gait = {}, m_gaitAway = {}, m_leant = 0, m_spaceFor = 0;
        m_walker->start(eyeOf(m_camera)), walkFromHere();
        // A view may lie half a planet away. The scene follows once the light
        // there is known, and until then that place is far below a floor that
        // would throw the walker out into space.
        const auto eye = m_walker->eye();
        if (m_camera.frame() && m_land && m_land->movable() && (std::hypot(eye.x, eye.z) > 5e4f || eye.y < -5e4f) &&
            !qEnvironmentVariableIsSet("RAY_FIXED_FRAME") && m_bakeViews <= 1)
            m_walkWaits = m_camera.frame()->at;
        else if (m_land) startWalker(); // in the air or on foot, as one arrives
    }
    if (m_walkWaits) {
        m_walkBusy = true;
        if (m_camera.frame() && m_camera.frame()->at == *m_walkWaits) return;
        m_walkWaits.reset();
        startWalker(m_waitToHover);
        m_waitToHover = false;
    }
    const auto before = m_walker->eye();
    moveWalkerScenery();
    const bool hero = s_superhero && m_land;
    const float lent = m_leant;
    if (lent != 0) leanHead(0);
    if (m_land) {
        // During a long flight the local tangent plane can lag well behind
        // the eye. Use radial clearance for speed and automatic landing.
        const bool away = m_flying && m_ground && m_camera.frame() &&
                          (std::hypot(before.x, before.z) > 50000 || before.y < -50000);
        const auto radial = away ? m_land->spot() : std::nullopt;
        const float ground = radial ? before.y - float(radial->above) : m_land->height(before.x, before.z);
        const float above = radial ? float(radial->above) : before.y - ground;
        // Close to the ground, it and the trunks are solid. Until they are
        // made, and from high up, a floor at the height of the ground will do.
        const bool solid = m_ground && m_falls->surround(*m_walker, above);
        if (m_restoreGround.isValid()) {
            // Keep drawing and looking around. Movement or a missing piece
            // after half a second returns control to the ordinary floor.
            if (!solid && !m_flying && !m_roll && !m_walkInput.current().forward && !m_walkInput.current().right &&
                !m_walkInput.current().up && !m_walkInput.current().jump && !m_restoreGround.hasExpired(500)) {
                m_walkBusy = true;
                return;
            }
            m_restoreGround.invalidate();
        }
        m_walker->setFloor(ground, solid);
        m_walker->bounce = std::max(0.f, m_falls->bounce);
        if (hero && m_ground) heroics(above, seconds);
        // The higher, the faster, or nobody would ever see the planet.
        // Near another ball that one counts.
        m_walker->haste = float(std::clamp(std::min(m_ground ? double(above) : 1e300, toDistant()) / 10, 1., 5e5));
        if (m_launch) m_walker->haste = std::max(m_walker->haste, 8.f);
        if (!m_ground) m_walker->setFloor(-1e30f);
    }
    m_walker->ease = !hero ? 0 : m_flying ? .35f : .14f;
    if (m_roll != 0 && !(hero && !m_flying)) {
        m_camera.roll(m_roll * float(std::min(seconds, Walker::longest)) * 1.2f);
        if (!m_flying) m_camera.righten(); // on foot one leans only while the key is down
        m_walkCamera = m_camera;
        markCameraMotion();
    }
    const auto ways = m_camera.ways();
    const auto way = [](const QVector3D& v) { return parametric::Vec3{v.x(), v.y(), v.z()}; };
    // Far from the frame origin, accumulate steps in double precision.
    // The local terrain plane no longer applies, but authored walls do.
    const bool clear = m_walker->clear = m_flying && m_camera.frame() && std::hypot(before.x, before.y, before.z) > 1e5f;
    parametric::Vec3 went;
    m_walkBusy = m_walkInput.step(*m_walker, {way(ways.level), way(ways.ahead), way(ways.side), way(ways.over)},
                                  nowNs, seconds, went) || m_roll != 0;
    const auto to = m_walker->eye();
    const QVector3D stride = clear ? QVector3D(went.x, went.y, went.z) : QVector3D(to.x - before.x, to.y - before.y, to.z - before.z);
    measureWalk(stride, seconds);
    Gait::Pose pose;
    if (hero) {
        const double unit = m_walkHeight / 1.6;
        const bool stands = m_walker->grounded();
        if (stands && !m_stood && !m_flying) m_gait.land(std::max(0.f, -m_walkSpeed.y()) / unit * .5); // after a jump
        m_stood = stands;
        pose = m_gait.step(seconds, {std::hypot(m_walkSpeed.x(), m_walkSpeed.z()) / unit, m_walkInput.current().right, m_flying ? 0 : -m_roll, stands, m_flying});
        m_gaitAway = float(unit) * (float(pose.up) * QVector3D(0, 1, 0) + float(pose.side) * ways.side);
        m_walkBusy = m_walkBusy || !m_gait.still();
    } else m_gait = {}, m_gaitAway = {};
    const QVector3D eye = QVector3D(to.x, to.y, to.z) + m_gaitAway;
    const bool planet = m_camera.frame();
    // On a planet the camera adds up the steps in doubles. The walker counts in
    // floats, and thousands of kilometers up those are meters apart.
    const auto by = clear ? stride : eye - (planet ? m_walkEye : m_camera.position());
    const float moved = std::max({std::abs(by.x()), std::abs(by.y()), std::abs(by.z())});
    // Rounding must not restart the refinement of a still view.
    if (moved > (clear ? 0 : 1e-5f * std::max(1.f, m_camera.distance()) + (planet ? 2e-7f * eye.length() : 0))) {
        if (planet) m_camera.move(by, 1 - std::exp(-std::min(seconds, .1) / .6)), m_walkEye = eye, keepOutside();
        if (clear) {
            m_walkEye = m_camera.position();
            const auto stands = m_walkEye - m_gaitAway;
            m_walker->shift({stands.x(), stands.y(), stands.z()});
        }
        else m_camera.standAt(eye);
        markCameraMotion();
    }
    if (pose.lean != 0) leanHead(float(pose.lean));
    if (m_leant != lent) markCameraMotion();
    m_walkCamera = m_camera;
}

void RayRenderer::queuePointer(PointerHold::Point delta, const pointer::Motion::Pivot& pivot) {
    if (exporting() || m_capturePending || m_bakeView || m_restore) return;
    // Stopping a journey must not wait for the next image.
    if (travelling()) cancelJourney();
    if (m_frameLog) {
        m_lastPointerNs = FrameLog::monotonicNs();
        if (!m_motion.events()) m_firstPointerNs = m_lastPointerNs;
    }
    const bool wake = !m_motion.pending();
    m_motion.add(delta.x, delta.y, pivot);
    if (wake) m_window->requestUpdate();
}

void RayRenderer::samplePointer(double intervalMs) {
    if (!m_walking || travelling() || exporting() || m_capturePending || m_bakeView || m_restore) return clearPointer();
    const auto count = m_motion.events();
    const auto ease = static_cast<RayWindow*>(m_window)->pointerEaseMs();
    const auto turns = m_motion.sample(intervalMs, ease, [this](const pointer::Motion::Turn& turn) {
        const float left = float(-turn.x * .0025), down = float(turn.y * .0025);
        if (turn.pivot) circleTarget(*turn.pivot, left, -down);
        else turnHead(left, down);
    });
    if (turns) markCameraMotion();
    if (m_frameLog) {
        const auto sample = FrameLog::monotonicNs();
        if (count && turns) {
            m_frameLog.count("pointer-events", count);
            m_frameLog.count("pointer-first-ns", m_firstPointerNs);
            m_frameLog.count("pointer-last-ns", m_lastPointerNs);
            m_frameLog.count("pointer-sample-ns", sample);
        }
        printf("pointer frame %u events %u turns %u reset %d ageMs %.3f\n", m_totalFrames + 1, count, turns,
               int(turns != 0), count ? (sample - m_firstPointerNs) * 1e-6 : 0.);
    }
}

void RayRenderer::turnHead(float dAzimuth, float dElevation) {
    if (m_camera.frame()) {
        const float lent = m_leant;
        leanHead(0), m_camera.look(dAzimuth, dElevation), leanHead(lent);
    }
    else {
        const auto eye = m_walker->eye();
        m_camera.rotate(dAzimuth, dElevation);
        m_camera.standAt({eye.x, eye.y, eye.z});
    }
    m_walkCamera = m_camera;
}

std::optional<RayCamera::Vec> RayRenderer::orbitPivot() const {
    if (!m_camera.frame()) return RayCamera::Vec{}; // orbitAround uses the scene camera target
    const auto& bodies = guideBodies();
    if (m_picked && *m_picked < bodies.size()) return bodies[*m_picked].at;
    if (const auto hit = guides::pick(m_camera.world(),m_camera.worldForward(),bodies,m_visibleGuides,
                                      m_ground ? m_camera.frame()->radius : 0.))
        return bodies[*hit].at;
    if (const auto* focus = guides::reference(bodies)) return focus->at;
    if (m_ground && m_flying) return RayCamera::Vec{};
    return std::nullopt;
}

void RayRenderer::circleTarget(const RayCamera::Vec& pivot, float left, float down) {
    m_camera.orbitAround(pivot,left,down);
    keepOutside();
    // A mouse turn alone normally leaves the walker at its old position.
    // Start subsequent WASD steps at the new eye instead.
    m_walkSpeed = {};
    m_walker->start(eyeOf(m_camera));
    walkFromHere();
}

void RayRenderer::setRoll(float left) {
    if (left == 0 && m_roll != 0 && s_superhero) m_camera.righten(), m_walkCamera = m_camera;
    m_roll = left;
    m_window->requestUpdate();
}

void RayRenderer::setWalkInput(const Walker::Input& input) {
    m_walkInput.set(m_frameTimer.isValid() ? m_frameTimer.nsecsElapsed() : 0, input);
    m_window->requestUpdate();
}

bool RayRenderer::toggleFlight() {
    if (!m_walking || !m_land) return false;
    cancelJourney();
    if (m_walkWaits) return false;
    m_flying = !m_flying;
    if (!m_flying) m_camera.righten();
    m_walker->fly(m_flying);
    return true;
}

void RayRenderer::changePace(float steps) {
    m_walker->pace = std::clamp(m_walker->pace * std::pow(1.15f, steps), .1f, 10.f);
}

bool RayWindow::walking() const { return m_renderer && m_renderer->walking(); }

RayWindow::RayWindow() {
    QObject::connect(&m_gesture.timer, &QTimer::timeout, this, [this] {
        if (!walking()) return; // losing focus already cancels the timer
        m_wantsPointer = !m_wantsPointer;
        holdPointer(m_wantsPointer);
    });
}

bool RayWindow::setWalking(bool on) {
    if (!m_renderer || !m_renderer->setWalking(on)) return false;
    m_walkKeys.clear();
    if (m_renderer->physics()) m_renderer->physics()->release();
    drag = Drag::None;
    // An embedded viewer may still be waiting for the keyboard. focusInEvent
    // holds the pointer then.
    m_wantsPointer = on && m_gesture.controls.look;
    holdPointer(m_wantsPointer && m_keyboard);
    return true;
}

namespace {
bool steers(int key) {
    static const QSet<int> keys{Qt::Key_W,  Qt::Key_A,    Qt::Key_S,    Qt::Key_D,     Qt::Key_Up,   Qt::Key_Down,
                                Qt::Key_Left, Qt::Key_Right, Qt::Key_Space, Qt::Key_Shift, Qt::Key_Q,    Qt::Key_E,
                                Qt::Key_Control};
    return keys.contains(key);
}
} // namespace

bool RayWindow::steeredBy(int key) const { return walking() && m_holding && steers(key); }

// Wayland gives an embedded window the keyboard only on a click. Until then its
// container has it, and passes on what arrives.
bool RayWindow::eventFilter(QObject* object, QEvent* event) {
    const bool direct = QGuiApplication::focusWindow() == this;
    switch (event->type()) {
    case QEvent::FocusIn: if (!direct) focusInEvent(static_cast<QFocusEvent*>(event)); return false;
    case QEvent::FocusOut: if (!direct) focusOutEvent(static_cast<QFocusEvent*>(event)); return false;
    case QEvent::ShortcutOverride: // a key that steers is no shortcut meanwhile
        if (steeredBy(static_cast<QKeyEvent*>(event)->key())) event->accept();
        return event->isAccepted();
    case QEvent::KeyPress:
    case QEvent::KeyRelease: QCoreApplication::sendEvent(this, event); return event->isAccepted();
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonDblClick:
    case QEvent::MouseButtonRelease:
    case QEvent::MouseMove:
    case QEvent::Wheel: // the widget is as large as the window, so places are the same
        if (object != m_shell) return false;
        // A window would get a press for the second click as well, and a widget does not.
        if (event->type() == QEvent::MouseButtonDblClick) {
            const auto* second = static_cast<QMouseEvent*>(event);
            QMouseEvent press(QEvent::MouseButtonPress, second->position(), second->scenePosition(), second->globalPosition(), second->button(), second->buttons(), second->modifiers(), second->pointingDevice());
            QCoreApplication::sendEvent(this, &press);
            return true;
        }
        QCoreApplication::sendEvent(this, event);
        return event->type() != QEvent::MouseButtonPress; // which gives the widget the keys
    default: return false;
    }
}

void RayWindow::takeInputFrom(QWidget& widget) {
    m_shell = &widget;
    setFlag(Qt::WindowTransparentForInput);
    widget.setMouseTracking(true);
}

void RayWindow::hideCursor(bool hide) {
    if (m_shell) hide ? m_shell->setCursor(Qt::BlankCursor) : m_shell->unsetCursor();
    else hide ? setCursor(Qt::BlankCursor) : unsetCursor();
}

// Hide the cursor and keep it in the middle. Where the desktop refuses to move
// it, dragging turns.
void RayWindow::holdPointer(bool on) {
    m_gesture.cancel();
    m_dragPivot.reset();
    if (m_renderer) m_renderer->clearPointer();
    m_holding = on;
    hideCursor(on);
    if (!on) return;
    const auto at = mapFromGlobal(QCursor::pos());
    if (m_pointer.enter({float(at.x()), float(at.y())}, pointerCenter())) centerPointer();
}

PointerHold::Point RayWindow::pointerCenter() const { return {float(width() / 2), float(height() / 2)}; }

void RayWindow::centerPointer() { QCursor::setPos(mapToGlobal(QPoint(width() / 2, height() / 2))); }

void RayWindow::walkMouse(QMouseEvent* event) {
    const auto at = event->position();
    // Dragging to look on a desktop without cursor warping is not a hold.
    if (m_gesture.timer.isActive() && (at - m_pressAt).manhattanLength() > QGuiApplication::styleHints()->startDragDistance())
        m_gesture.cancel();
    if (!m_holding) return;
    const auto moved = m_pointer.move({float(at.x()), float(at.y())}, pointerCenter());
    if (!m_pointer.usable()) {
        hideCursor(false);
        if (event->buttons() == Qt::NoButton) return;
    }
    if (moved.x || moved.y)
        m_renderer->queuePointer(moved, event->buttons() == Qt::RightButton ? m_dragPivot : std::nullopt);
    if (m_pointer.stray(pointerCenter(), std::min(width(), height()) / 4)) centerPointer();
}

bool RayWindow::walkKey(QKeyEvent* event, bool down) {
    const int key = event->key();
    if (!steers(key)) return false;
    // Ctrl leads down. Its combinations with letters stay shortcuts, except
    // while the picture has the pointer: then nobody means Ctrl+D as one.
    const auto other = event->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier);
    if (down && key != Qt::Key_Control && other && !(m_holding && other == Qt::ControlModifier)) return false;
    if (event->isAutoRepeat()) return true;
    if (!down && m_renderer->travelling()) return m_walkKeys.remove(key), true;
    if (down) m_renderer->cancelJourney();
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
    input.jump = m_walkKeys.contains(Qt::Key_Space);
    input.up = float(input.jump) - float(m_walkKeys.contains(Qt::Key_Control));
    input.run = m_walkKeys.contains(Qt::Key_Shift);
    m_renderer->setWalkInput(input);
    m_renderer->setRoll(float(m_walkKeys.contains(Qt::Key_Q)) - float(m_walkKeys.contains(Qt::Key_E)));
    return true;
}
