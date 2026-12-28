#include "live_fall.h"
#include <QJsonArray>
#include "launch.h"
#include "world_tree.h"
#include "mesh/tessellate.h"
#include <algorithm>
#include <cmath>
#include <cstring>

using namespace parametric;
using namespace land_math;

namespace {
constexpr const char* names[] = {"ball", "box", "teapot", "lamp"};
constexpr double dropped[] = {6, 2, 2, 2}, thrown[] = {14, 9, 11, 14}; // m/s, along the view
constexpr double fastest = 1000; // of the camera, that a thing takes with it. Ground for more is not made in time
// A lamp as bright as a floodlight, or nobody would see its light by day.
constexpr float lumens = 60000, lampColor[] = {1, .84f, .62f};
void face(Mesh& m, std::initializer_list<Vec3> corners, uint32_t material) {
    const auto base = uint32_t(m.vertices.size());
    for (const auto& p : corners) m.vertices.push_back({p, {}, 0, 0});
    for (uint32_t i = 2; i < corners.size(); ++i) m.triangles.push_back({base, base + i - 1, base + i, material});
}
// Six segments in two colors, so that one sees it roll.
Mesh ballMesh(float radius, uint32_t light, uint32_t dark) {
    Mesh m;
    constexpr int around = 36, down = 18;
    const auto at = [&](int i, int j) {
        const float a = float(2 * M_PI) * float(i) / around, b = float(M_PI) * float(j) / down;
        return Vec3(std::sin(b) * std::cos(a), std::cos(b), std::sin(b) * std::sin(a));
    };
    for (int j = 0; j <= down; ++j)
        for (int i = 0; i <= around; ++i) {
            const Vec3 n = at(i, j);
            m.vertices.push_back({n * radius, n, 0, 0});
        }
    for (int j = 0; j < down; ++j)
        for (int i = 0; i < around; ++i) {
            const uint32_t k = uint32_t(j * (around + 1) + i), color = i / 6 % 2 ? dark : light;
            if (j) m.triangles.push_back({k, k + 1, k + around + 2, color});
            if (j + 1 < down) m.triangles.push_back({k, k + around + 2, k + around + 1, color});
        }
    return m;
}
Mesh boxMesh(const SolidBox& box, uint32_t wood, uint32_t frame) {
    Mesh m;
    for (int axis = 0; axis < 3; ++axis)
        for (const float side : {-1.f, 1.f}) {
            const auto at = [&](float u, float v) {
                float p[3];
                p[axis] = side * float(box.half[axis]);
                p[(axis + 1) % 3] = side * u * float(box.half[(axis + 1) % 3]);
                p[(axis + 2) % 3] = v * float(box.half[(axis + 2) % 3]);
                return Vec3(p[0], p[1], p[2]);
            };
            constexpr float in = .8f;
            face(m, {at(-in, -in), at(in, -in), at(in, in), at(-in, in)}, wood);
            face(m, {at(-1, -1), at(1, -1), at(in, -in), at(-in, -in)}, frame), face(m, {at(1, -1), at(1, 1), at(in, in), at(in, -in)}, frame);
            face(m, {at(1, 1), at(-1, 1), at(-in, in), at(in, in)}, frame), face(m, {at(-1, 1), at(-1, -1), at(-in, -in), at(-in, in)}, frame);
        }
    m.computeNormals();
    return m;
}
Mesh teapotMesh(double size, uint32_t material) {
    SceneData data;
    Mesh m;
    if (SceneLoader::loadFile(RAY_SCENE_DIR "/assets/teapot-patches.scene", data)) m = tessellatePatches(data.allPatches(), 8);
    if (m.triangles.empty()) return m;
    // The model has its lid on +Z.
    Vec3 lo, hi;
    for (auto& v : m.vertices) v.position = {v.position.x, v.position.z, -v.position.y}, v.normal = {v.normal.x, v.normal.z, -v.normal.y};
    m.computeBounds(lo, hi);
    float radius = 0;
    for (auto& v : m.vertices) {
        v.position = v.position - (lo + hi) * .5f;
        radius = std::max(radius, std::sqrt(v.position.x * v.position.x + v.position.y * v.position.y + v.position.z * v.position.z));
    }
    for (auto& v : m.vertices) v.position = v.position * (float(size) / radius);
    for (auto& t : m.triangles) t.materialId = material;
    return m;
}
} // namespace

RayRenderer::LiveFall::LiveFall(RayRenderer& renderer, float bounce, const std::optional<LocalSolid>& supplied)
    : r(renderer), bounce(bounce), solid(supplied), pendingSolid(supplied.has_value()) {
    const auto matte = [&](const char* name, float red, float green, float blue) {
        Material m;
        m.type = uint32_t(MaterialType::Diffuse), m.r = red, m.g = green, m.b = blue;
        return r.m_materials.add(name, m);
    };
    const uint32_t red = matte("fall/red", .75f, .06f, .04f), white = matte("fall/white", .82f, .80f, .74f);
    const uint32_t wood = matte("fall/wood", .52f, .30f, .13f), frame = matte("fall/frame", .33f, .17f, .07f), blue = matte("fall/blue", .10f, .24f, .55f);
    const Mesh made[] = {ballMesh(float(Fall::ball), white, red), boxMesh({{Fall::box,Fall::box,Fall::box}}, wood, frame), teapotMesh(Fall::teapot, blue)};
    for (size_t k = 0; k < 3; ++k) meshes[k] = r.appendLocalMesh(made[k].triangles.empty() ? made[1] : made[k]);
    if (solid) {
        const auto material = r.m_materials.find(solid->material);
        solidMesh = r.appendLocalMesh(boxMesh(solid->box, material, material));
    }
    for (const auto& v : made[2].vertices) pot.push_back({v.position.x, v.position.y, v.position.z});
    // Until something falls, their places are like those of tiles that are not
    // there, which nobody takes for plants.
    first = uint32_t(r.m_meshInstances.size());
    MeshInstanceRecord rec{};
    rec.xform.py = -1e6f, rec.materialId = UINT32_MAX, rec.meshId = meshes[1], rec.ground = true, rec.falls = true;
    r.m_meshInstances.insert(r.m_meshInstances.end(), Fall::capacity, rec);
}

Transform RayRenderer::LiveFall::toScene(const Vec& at, const Quat& turn) const {
    const auto p = r.m_land->frame.toScene(at);
    return {p.x(), p.y(), p.z(), 1, (r.m_land->frame.turn * turn).normalized()};
}

void RayRenderer::LiveFall::prepareFall() {
    if (fall) return;
    const auto& land = *r.m_land;
    // The walker keeps its own surface collision cache. Only moving
    // objects need the submerged terrain of an open sea.
    std::shared_ptr<const LandSolids> ground;
    if (land.planet && (land.sea || !land.lakes.empty())) {
        auto wet = std::make_shared<LandSolids>(land.land, land.planet, land.gravity,
                                                 land.sea ? land.sea->liquid.density : 0.);
        wet->liquidDensity = [this](int lake) {
            const auto& land = *r.m_land;
            return lake < 0 ? land.sea->liquid.density : land.lakes.at(lake).liquid.density;
        };
        wet->waves = [this](const Vec& up, double sigma, double above, int lake) -> std::optional<Solids::Wave> {
            const auto& land = *r.m_land;
            // Sum of absolute amplitudes <= sqrt(2N) * RMS. All current
            // collision hulls fit inside the remaining metre.
            const auto& waves = lake < 0 ? land.seaWaves : land.waves;
            const auto& stats = lake < 0 ? land.seaStats : land.lakeStats;
            if (std::abs(above) > 1. + std::sqrt(2.*waves.list.size())*stats.heightRmsM) return {};
            const auto& packet = land.packet;
            const auto rate = lake < 0 ? seaRate : lakeRate;
            const auto wave = packet.resolved(up,sigma,lake, rate > 0 ? &waves : nullptr);
            if (!wave) return {};
            const auto clock = lake < 0 ? packet.clock : packet.lakeClock;
            Solids::Wave sample{wave->height,wave->slope,sigma,clock.name(),clock.seconds};
            if (wave->normalSpeed) sample.motion = Solids::Wave::Motion{*wave->normalSpeed * rate, rate};
            return sample;
        };
        ground = std::move(wet);
    } else {
        if (!solids) solids = std::make_shared<LandSolids>(land.land, land.planet, land.gravity);
        ground = solids;
    }
    fall = std::make_unique<Fall>(ground, pot);
    if (bounce >= 0) fall->bounce = bounce;
}

void RayRenderer::LiveFall::releaseSolid() {
    prepareFall();
    // A delayed shader must not move the authored position to the eye
    // or the rebased renderer origin. Keep sub-metre coordinates in double.
    const auto& frame = r.m_land->start;
    Vec world = frame.at;
    for (int k = 0; k < 3; ++k)
        for (int j = 0; j < 3; ++j)
            world[k] += frame.axis[j][k] * solid->at[j];
    const auto n = fall->release(solid->box,world);
    solidBorn = fall->body(n).born;
    added(n);
}

bool RayRenderer::LiveFall::drop(const std::string& what, const QVector3D* carried) {
    const auto kind = std::find(std::begin(names), std::end(names), what);
    if (kind == std::end(names)) return false;
    r.m_window->requestUpdate();
    if (const auto state = r.bodyShaders(); state != BodyShaders::Ready) {
        if (state == BodyShaders::Failed) return false;
        waiting = {what, bool(carried)};
        return r.startBodyShaders(true), r.lookAgain(), true;
    }
    const auto& land = *r.m_land;
    prepareFall();
    Vec3 eye;
    r.m_camera.getPosition(eye.x, eye.y, eye.z);
    auto at = QVector3D(eye.x, eye.y, eye.z) + (carried ? 1.2f : 3) * r.m_camera.forward();
    at.setY(std::max(at.y(), land.height(at.x(), at.z()) + .6f));
    const Vec from = land.frame.toWorld({eye.x, eye.y, eye.z}), to = land.frame.toWorld({eye.x + r.m_camera.forward().x(), eye.y + r.m_camera.forward().y(), eye.z + r.m_camera.forward().z()});
    // How wide the view is, from its middle to a corner.
    const auto size = r.m_window->swapChainImageSize();
    const double corner = std::atan(.5 * r.m_camera.filmScale * std::hypot(1., double(size.width()) / size.height()));
    fall->unseen = [from, ahead = Vec{to[0] - from[0], to[1] - from[1], to[2] - from[2]}, corner](const Vec& at) {
        const Vec d{at[0] - from[0], at[1] - from[1], at[2] - from[2]};
        const double far = std::sqrt(dot(d, d));
        if (far < 1 || std::acos(std::clamp(dot(d, ahead) / far, -1., 1.)) < corner + 1 / far) return -1.;
        return far;
    };
    // A body that gives way is gone at once, and does not fade.
    if (fall->full(Fall::Kind(kind - names))) r.markCameraMotion();
    const double speed = (carried ? thrown : dropped)[kind - names];
    const Vec v = launchSpeed(land.frame, r.m_camera.forward(), speed, carried ? *carried : QVector3D(), fastest);
    const size_t n = fall->drop(Fall::Kind(kind - names), land.frame.toWorld(at), v);
    added(n);
    return true;
}

void RayRenderer::LiveFall::added(size_t n) {
    rests.resize(fall->count()), moved.resize(fall->count());
    rests[n] = Moves;
    r.m_window->requestUpdate();
}

// Physics reads the last submitted packet. The first draw of a changed
// epoch can therefore still have the previous hull support. Wait for a
// real fixed step, without manually ticking the simulation or relabeling it.
bool RayRenderer::LiveFall::awaitingWaveStep(double epoch) const {
    for (size_t k = 0; k < count(); ++k) {
        const auto& fluid = fall->fluid(k);
        if (!fluid || fluid->localIndex >= 0 || !fluid->wave ||
            fluid->wave->clock != "epoch" || fluid->wave->seconds == epoch) continue;
        const auto b = fall->body(k);
        // Only an intersecting hull wakes on a change to the surface.
        if (!b.rests || (b.submerged && *b.submerged > 0 && *b.submerged < 1)) return true;
    }
    return false;
}

// Explicit site and preview queries only. The local clock advances independently of
// scene animation. Immersion is sampled at the most recent physics step.
QJsonObject RayRenderer::LiveFall::observations() const {
    QJsonArray samples;
    for (size_t k = 0; k < count(); ++k) {
        const auto b = fall->body(k);
        const auto& fluid = fall->fluid(k);
        QJsonObject waves{{"status",fluid ? "mean" : "absent"}};
        const auto xyz = [](const Vec& v) { return QJsonArray{v[0],v[1],v[2]}; };
        if (fluid) {
            waves["contactPlane"] = contact && count() == 1;
            waves["atWorld"] = xyz(fluid->surface);
            waves["hullCenterWorld"] = xyz(fluid->hullCenter);
            waves["normalWorld"] = xyz(fluid->normal);
            waves["densityKgM3"] = fluid->density;
            if (fluid->localIndex >= 0) waves["lakeIndex"] = fluid->localIndex;
            if (const auto& wave = fluid->wave) {
                waves["status"] = "available";
                waves["method"] = SeaPacket::method(fluid->localIndex);
                waves["clock"] = QString::fromStdString(wave->clock);
                waves["seconds"] = wave->seconds;
                waves["heightM"] = wave->height;
                waves["slopeWorld"] = xyz(wave->slope);
                waves["sigmaM"] = wave->sigma;
            }
        }
        QJsonObject item{{"id",QString::number(b.born)}, {"kind",names[size_t(b.kind)]}, {"waves",waves},
            {"ageSeconds",b.age}, {"rests",b.rests}, {"massKg",b.massKg}, {"volumeM3",b.volumeM3},
            {"submergedFraction", b.submerged ? QJsonValue(*b.submerged) : QJsonValue(QJsonValue::Null)}};
        QJsonObject drag{{"current",QJsonValue::Null},
                         {"method",b.submerged && *b.submerged > 0 ? "still-fluid" : "none"}};
        if (const auto& d = fall->drag(k)) {
            drag["method"] = "surface-normal";
            drag["surfaceNormalMps"] = d->surfaceNormalMps;
            drag["hullNormalMps"] = d->hullNormalMps;
            drag["relativeNormalMps"] = d->hullNormalMps - d->surfaceNormalMps;
            drag["coefficient"] = d->coefficient;
            drag["areaM2"] = d->area;
            drag["impulseNs"] = d->impulse;
            drag["clockRate"] = d->clockRate;
            drag["stepSeconds"] = d->step;
        }
        item["drag"] = drag;
        if (solid && b.born == solidBorn) {
            item["solidId"] = QString::fromStdString(solid->id);
            item["material"] = QString::fromStdString(solid->material);
            item["halfM"] = xyz(solid->box.half);
            item["densityKgM3"] = solid->box.density;
            item["positionWorld"] = xyz(b.at);
            const auto& frame = r.m_land->start;
            Vec scene{};
            for (int j = 0; j < 3; ++j)
                for (int k = 0; k < 3; ++k)
                    scene[j] += (b.at[k]-frame.at[k])*frame.axis[j][k];
            item["positionSceneM"] = xyz(scene);
            item["rotationWorldXYZW"] = QJsonArray{b.turn.x,b.turn.y,b.turn.z,b.turn.w};
            item["velocityWorldMps"] = xyz(b.velocity);
        }
        samples.append(item);
    }
    QJsonObject result{{"pending",waits()}, {"running",running()}, {"bodies",samples}};
    if (failedSolid) result["error"] = "Local solid unavailable because body shaders failed.";
    return result;
}

std::string RayRenderer::LiveFall::tell() const {
    if (waiting && !count()) return "Throwing gets ready. Nothing is there yet.";
    if (!count()) return "Nothing has been dropped.";
    Vec3 eye;
    r.m_camera.getPosition(eye.x, eye.y, eye.z);
    const Vec from = r.m_land->frame.toWorld({eye.x, eye.y, eye.z});
    std::string text;
    for (uint32_t i = 0; i < count(); ++i) {
        const auto b = fall->body(i);
        const Vec d{b.at[0] - from[0], b.at[1] - from[1], b.at[2] - from[2]};
        char line[160];
        snprintf(line, sizeof(line), "%u %s, %.2f m from the camera, %.2f m/s, %.2f s after its drop%s\n", i, names[size_t(b.kind)], std::sqrt(dot(d, d)),
                 std::sqrt(dot(b.velocity, b.velocity)), b.age, b.rests ? ", at rest" : "");
        text += line;
        if (b.submerged) {
            snprintf(line, sizeof(line), "  %.2f%% of collision volume submerged\n", 100. * *b.submerged);
            text += line;
        }
    }
    return text + std::to_string(count()) + (count() == 1 ? " body in all." : " bodies in all.");
}

void RayRenderer::LiveFall::clear() {
    if (fall) fall->clear();
    waiting.reset();
    pendingSolid = failedSolid = false;
    rests.clear(), moved.clear();
    r.m_treeDirty = true;
    r.markCameraMotion();
    r.settleLevels();
}

void RayRenderer::LiveFall::advance(double seconds) {
    if (waits() || count()) {
        // There can be bodies without shaders when the graphics card came back.
        const bool shown = r.bodiesShow();
        const auto state = r.bodyShaders();
        if (state == BodyShaders::Making) r.startBodyShaders(true), r.lookAgain();
        else {
            if (std::exchange(pendingSolid, false)) {
                if (state == BodyShaders::Ready) releaseSolid();
                else failedSolid = true;
            }
            if (const auto next = std::exchange(waiting, {}); next && state == BodyShaders::Ready)
                drop(next->first, next->second ? &r.m_walkSpeed : nullptr);
        }
        if (r.bodiesShow() != shown) r.markCameraMotion();
    }
    // The view does not start anew. Only pixels where a body or its shadow
    // moves do, see bodyMoves in field/landscape.glsl.
    // A paused packet should allow the hull to sleep. A frame can
    // contain several physics steps, all observing the last submitted packet.
    if (count() && !r.m_land->packet.words.empty()) {
        const auto& land = *r.m_land;
        const auto wake = [&](std::optional<WaveClock>& previous, WaveClock clock, bool local) {
            if (!previous || previous->source != clock.source || previous->seconds != clock.seconds)
                fall->wakeSurface(local);
            previous = clock;
        };
        if (!land.seaWaves.list.empty()) wake(appliedClock, land.packet.clock, false);
        if (!land.waves.list.empty()) wake(appliedLakeClock, land.packet.lakeClock, true);
    }
    if (!running()) return;
    Vec3 eye;
    r.m_camera.getPosition(eye.x, eye.y, eye.z);
    fall->viewer = r.m_land->frame.toWorld({eye.x, eye.y, eye.z});
    const double simulated = r.m_capturePending ? 1. / 60 : std::clamp(seconds,0.,.1);
    const auto& land = *r.m_land;
    seaRate = land.packet.clock.rateTo(land.seaClock(),seconds,simulated);
    if (land.packet.clock.source == WaveClock::Track && r.m_tracksPaused) seaRate = 0;
    lakeRate = land.packet.lakeClock.rateTo({WaveClock::Wind,r.m_windTime},seconds,simulated);
    fall->advance(simulated);
    r.m_window->requestUpdate();
    // The pixels of the last one that comes to rest still have to settle.
    if (!running()) r.settleLevels();
}

void RayRenderer::LiveFall::place(VkCommandBuffer cmd) {
    const auto tell = [&](const BodyGroups& bodies) {
        updateStorage(r.m_devFuncs, cmd, r.m_worldTree->canopy, sizeof(bodies), &bodies, WorldTree::bodiesStart);
        shown = count();
        contact = bodies.contact[1] > 0;
    };
    if (!count()) {
        if (shown) tell({});
        return;
    }
    const bool elsewhere = !std::exchange(placed, true) || placedFor != r.m_land->frame.at;
    placedFor = r.m_land->frame.at;
    uint32_t low = UINT32_MAX, high = 0;
    for (uint32_t i = 0; i < count(); ++i) {
        const auto b = fall->body(i);
        const bool lamp = b.kind == Fall::Kind::Lamp;
        if (lamp ? rests[i] == Hidden : rests[i] == Rests && b.rests && !elsewhere) continue;
        rests[i] = lamp ? Hidden : b.rests ? Rests : Moves;
        auto& rec = r.m_meshInstances[first + i];
        // A lamp is a disk of light, see lampsInView. As a mesh it would hide that.
        if (lamp) rec.xform = {}, rec.xform.py = -1e6f, rec.ground = true, rec.awake = false;
        else rec.xform = toScene(b.at, b.turn), rec.meshId = b.born == solidBorn ? solidMesh : meshes[size_t(b.kind)], rec.ground = false, rec.awake = !b.rests;
        low = std::min(low, i), high = i;
    }
    if (low == UINT32_MAX) return;
    std::vector<std::array<float, 3>> at;
    std::vector<uint32_t> number;
    for (uint32_t i = 0; i < count(); ++i) {
        if (r.m_meshInstances[first + i].xform.py == -1e6f) continue;
        number.push_back(i);
        const auto& t = r.m_meshInstances[first + i].xform;
        at.push_back({t.px, t.py, t.pz});
    }
    static_assert(BodyGroups::bodies == Fall::capacity);
    BodyGroups group(at, first, float(std::sqrt(3) * Fall::box), number);
    const auto& land = *r.m_land;
    // Only a lone hull on open water. The ordinary primary ray can hit
    // nothing else here. Use the actual fixed-step plane, including its
    // footprint filter and clock, while the mesh interpolates between steps.
    if (count() == 1 && group.count && land.sea && land.lakes.empty() &&
        land.seaStats.heightRmsM > 0 && land.movable() && land.planet->fullSea()) {
        const auto& fluid = fall->fluid(0);
        if (fluid && fluid->localIndex < 0 && fluid->wave) {
            const auto normal = land.frame.turned(fluid->normal);
            const auto center = fall->body(0).at;
            double offset = 0;
            for (int i = 0; i < 3; ++i) offset += fluid->normal[i] * (fluid->surface[i] - center[i]);
            group.support({normal.x(), normal.y(), normal.z()}, float(offset), fluid->wave->height);
        }
    }
    tell(group);
    r.moveInstances(cmd, first + low, high - low + 1);
    r.m_treeDirty = true;
}

void RayRenderer::LiveFall::lamps(uint32_t time, std::vector<lamp_tree::Lamp>& out) {
    for (uint32_t i = 0; i < count(); ++i) {
        const auto b = fall->body(i);
        if (b.kind != Fall::Kind::Lamp) continue;
        // Frames count anew when the light field starts anew.
        moved[i] = b.rests ? std::min(moved[i], time) : time;
        const auto p = r.m_land->frame.toScene(b.at);
        const float power = lumens * lamp_tree::lux / (4 * lamp_tree::pi) / lamp_tree::bright({lampColor[0], lampColor[1], lampColor[2]});
        lamp_tree::Lamp l{};
        l.at = {p.x(), p.y(), p.z()}, l.radius = float(Fall::lamp), l.light = {power * lampColor[0], power * lampColor[1], power * lampColor[2]};
        l.own = lamp_tree::ownOf(lamp_tree::Kind::Lamp, (size_t(1) << 24) + b.born), l.peak = lamp_tree::peakOf(0), l.moved = moved[i];
        out.push_back(l);
    }
}

bool RayRenderer::LiveFall::surround(Walker& walker, float above) {
    const auto& land = *r.m_land;
    if (!solids) solids = std::make_shared<LandSolids>(land.land, land.planet, land.gravity);
    return around.follow(walker, *solids, land.frame, above);
}

// The light of lamps on a land goes through its haze. The loader refuses lamps
// in a scene without it, too.
bool RayRenderer::lampShows(const std::string& what, std::string* remark) const {
    if (what != "lamp" || m_lights.haze() > 0) return true;
    if (remark) *remark = "A lamp would not show, because the sun of this scene has no haze. Add it, for example (sun (haze 0.000025)).";
    return false;
}

bool RayRenderer::fell(bool done, std::string* remark) const {
    if (remark && m_falls->waits()) *remark = "Throwing gets ready. The last thing you threw follows in a moment.";
    if (remark && !done && m_bodyShaders.state == BodyShaders::Failed) *remark = "Nothing can be thrown here, because the driver cannot make the shaders for it.";
    return done;
}

bool RayRenderer::drop(const std::string& what, std::string* remark) {
    if (!m_falls || exporting() || !lampShows(what, remark)) return false;
    if (what == "nothing") return m_falls->clear(), true;
    return fell(m_falls->drop(what.empty() ? names[m_dropped++ % 3] : what), remark);
}

bool RayRenderer::toss(const std::string& what, std::string* remark) {
    if (!m_falls || exporting() || !lampShows(what, remark)) return false;
    return fell(m_falls->drop(what.empty() ? names[m_dropped++ % 3] : what, &m_walkSpeed), remark);
}

std::string RayRenderer::bodies() const { return m_falls ? m_falls->tell() : std::string(); }

// Up at 9 m/s and ahead at 12 m/s.
bool RayRenderer::throwWalker() {
    if (!m_land || exporting() || (!m_walking && !setWalking(true))) return false;
    if (m_flying) toggleFlight();
    const auto ahead = m_camera.forward();
    const float level = std::max(1e-3f, std::hypot(ahead.x(), ahead.z()));
    m_walker->push({12 * ahead.x() / level, 9, 12 * ahead.z() / level});
    m_window->requestUpdate();
    return true;
}
