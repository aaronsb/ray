#include "physics.h"
#include "surface_lod.h"
#include "mesh/tessellate.h"
#include <LinearMath/btConvexHullComputer.h>
#include <btBulletDynamicsCommon.h>
#include <cmath>
#include <random>

namespace {
using Scene = parametric::PhysicsScene;
constexpr int bodyGroup = 1 << 8;
using Mesh = parametric::Mesh;
btVector3 vec(const Scene::Vec& v) {
    return {float(v[0]), float(v[1]), float(v[2])};
}

// Keep the six existing outer planes. Fill only the complement of the
// authored union, so touching and overlapping rooms have no internal walls.
std::vector<Scene::Box> gaps(const Scene& scene) {
    if (scene.regions.size() < 2) return {};
    std::vector<Scene::Box> remaining{*scene.bounds}, next;
    for (const auto& room : scene.regions) {
        next.clear();
        for (auto b : remaining) {
            bool separate = false;
            for (int i = 0; i < 3; ++i)
                separate |= b.min[i] >= room.max[i] || b.max[i] <= room.min[i];
            if (separate) {
                next.push_back(b);
                continue;
            }
            // Peel at most two slabs per axis from the intersection.
            for (int i = 0; i < 3; ++i) {
                if (b.min[i] < room.min[i]) {
                    next.push_back(b);
                    next.back().max[i] = b.min[i] = room.min[i];
                }
                if (b.max[i] > room.max[i]) {
                    next.push_back(b);
                    next.back().min[i] = b.max[i] = room.max[i];
                }
            }
        }
        remaining.swap(next);
    }
    return remaining;
}
const std::vector<std::string> shapes = {"sphere",      "round-brilliant", "emerald",        "rod",
                                         "cone",        "princess",        "hexagonal-rose", "teapot",
                                         "icosahedron", "octahedron",      "dragon"};

Mesh model(const std::string& name) {
    Mesh mesh;
    if (name == "dragon")
        mesh = Mesh::loadOBJ(RAY_SCENE_DIR "/assets/xyzrgb_dragon.obj");
    else {
        parametric::SceneData data;
        if (parametric::SceneLoader::loadFile(RAY_SCENE_DIR "/assets/teapot-patches.scene", data))
            mesh = parametric::tessellatePatches(data.allPatches(), 8);
    }
    if (mesh.triangles.empty())
        throw std::runtime_error("Missing model " + name);
    parametric::Vec3 lo, hi;
    mesh.computeBounds(lo, hi);
    float radius = 0;
    for (auto& v : mesh.vertices) {
        auto& p = v.position;
        // Newell's pot has its lid on +Z. Center on the lid axis, since
        // the handle and spout extend different distances from it.
        if (name == "teapot") {
            p = {p.x, p.z - (lo.z + hi.z) * .5f, -p.y};
            // The patch normals are also Z-up. Use the same rotation for
            // optical entry and exit, without the translation or scale.
            v.normal = {v.normal.x, v.normal.z, -v.normal.y};
        } else
            p = p - (lo + hi) * .5f;
        radius = std::max(radius, std::sqrt(p.x * p.x + p.y * p.y + p.z * p.z));
    }
    for (auto& v : mesh.vertices) {
        auto& p = v.position;
        p.x *= .395f / radius;
        p.y *= .395f / radius;
        p.z *= .395f / radius;
    }
    return mesh;
}

// Build the original gemstone cuts from rotated rings. Duplicate triangle
// vertices so that neighbouring facets retain independent optical normals.
Mesh cut(const std::string& name) {
    std::vector<btVector3> points;
    auto ring = [&](int count, float y, float radius, float phase = 0) {
        for (int i = 0; i < count; i++) {
            float a = phase + SIMD_2_PI * i / count;
            points.emplace_back(radius * cosf(a), y, radius * sinf(a));
        }
    };
    float size = .395f;
    if (name == "sphere") {
        size = .33f;
        for (int i = 0; i <= 16; i++) {
            float a = SIMD_PI * i / 16;
            ring(i == 0 || i == 16 ? 1 : 32, cosf(a), sinf(a));
        }
    } else if (name == "prism") {
        ring(3, -.66f, .38f);
        ring(3, .66f, .38f);
        size = std::hypot(.66f, .38f);
    } else if (name == "rod" || name == "cone") {
        float h = name == "rod" ? .36f : .285f, r = name == "rod" ? .145f : .27f;
        size = std::hypot(h, r);
        ring(32, -h, r);
        ring(32, h, name == "rod" ? r : 0);
    } else if (name == "round-brilliant") {
        ring(12, .55, .53, SIMD_PI / 12);
        ring(12, .19, 1);
        ring(12, .12, 1);
        ring(1, -.84, 0);
    } else if (name == "emerald") {
        for (auto [y, r] : std::vector<std::pair<float, float>>{
                 {.48, .64}, {.38, .86}, {.19, 1}, {.08, 1}, {-.27, .78}, {-.56, .39}})
            for (int x : {-1, 1})
                for (int z : {-1, 1}) {
                    points.emplace_back(.76 * r * x, y, .61 * r * z);
                    points.emplace_back(r * x, y, .37 * r * z);
                }
    } else if (name == "step-cut") {
        // Clipped-square outline. Each successive slope is shallower toward
        // the culet, so each tier survives convex hull construction.
        constexpr std::pair<float, float> tiers[] = {
            {.35f, .74f}, {.32f, .85f}, {.27f, .94f}, {.20f, 1.f},
            {.14f, 1.f}, {-.12f, .82f}, {-.34f, .62f}, {-.53f, .40f},
            {-.66f, .19f}, {-.73f, .035f}};
        for (auto [height, radius] : tiers)
            for (int a : {-1, 1})
                for (int b : {-1, 1}) {
                    const float corner = radius * .13f;
                    points.emplace_back(a * radius, height, b * corner);
                    points.emplace_back(a * corner, height, b * radius);
                }
    } else if (name == "princess") {
        ring(4, .72, .65 * std::sqrt(2.f));
        ring(4, .32, std::sqrt(2.f));
        ring(4, .21, std::sqrt(2.f));
        ring(4, -.51, .52 * std::sqrt(2.f), .22);
        ring(1, -1.18, 0);
    } else if (name == "hexagonal-rose") {
        ring(1, .91, 0);
        ring(6, .56, .74, SIMD_PI / 6);
        ring(6, -.21, 1);
        ring(6, -.39, .94);
    } else {
        for (int i = 0; i < 3; i++)
            for (int a : {-1, 1})
                for (int b : {-1, 1}) {
                    btVector3 p(0, 0, 0);
                    p[i] = a;
                    if (name == "icosahedron")
                        p[(i + 1) % 3] = 1.618034f * b;
                    points.push_back(p);
                }
    }
    float radius = 0;
    for (auto& p : points)
        radius = std::max(radius, p.length());
    btConvexHullComputer hull;
    hull.compute(&points[0][0], sizeof(btVector3), points.size(), 0, 0);
    Mesh m;
    for (int f = 0; f < hull.faces.size(); f++) {
        auto first = &hull.edges[hull.faces[f]];
        auto edge = first->getNextEdgeOfFace();
        while (edge->getTargetVertex() != first->getSourceVertex()) {
            auto start = uint32_t(m.vertices.size());
            for (int i : {first->getSourceVertex(), edge->getSourceVertex(), edge->getTargetVertex()}) {
                auto p = hull.vertices[i] * (size / radius);
                m.vertices.push_back({{p.x(), p.y(), p.z()}, {}, 0, 0});
            }
            m.triangles.push_back({start, start + 1, start + 2, 0});
            edge = edge->getNextEdgeOfFace();
        }
    }
    m.computeNormals();
    if (name == "sphere")
        for (auto& v : m.vertices) {
            auto p = v.position;
            v.normal = {p.x / size, p.y / size, p.z / size};
        }
    return m;
}
// Links extend along local -Z, stopping where the chain meets the pendant.
Mesh makeChain(float length, float attachment) {
    Mesh mesh;
    constexpr int around = 16, tube = 6;
    const int links = std::max(2, int((length - attachment) / .081f));
    const float pitch = (length - attachment) / links;
    for (int k = 0; k < links; ++k) {
        const float angle = (k % 2 ? -.25f : .25f) * SIMD_PI;
        const btVector3 u(cosf(angle), sinf(angle), 0), v(0, 0, -1), w = u.cross(v);
        const auto base = uint32_t(mesh.vertices.size());
        for (int i = 0; i < around; ++i) {
            float a = SIMD_2_PI * i / around;
            auto center =
                v * (length - (k + .5f) * pitch + .67f * pitch * sinf(a)) + u * (.36f * pitch * cosf(a));
            auto outward = (u * (.67f * cosf(a)) + v * (.36f * sinf(a))).normalized();
            for (int j = 0; j < tube; ++j) {
                float b = SIMD_2_PI * j / tube;
                auto n = outward * cosf(b) + w * sinf(b);
                auto p = center + n * (.112f * pitch);
                mesh.vertices.push_back({{p.x(), p.y(), p.z()}, {n.x(), n.y(), n.z()}, 0, 0});
                auto idx = [&](int x, int y) { return base + uint32_t((x % around) * tube + y % tube); };
                mesh.triangles.push_back({idx(i, j), idx(i + 1, j), idx(i + 1, j + 1), 0});
                mesh.triangles.push_back({idx(i, j), idx(i + 1, j + 1), idx(i, j + 1), 0});
            }
        }
    }
    return mesh;
}
} // namespace

struct PhysicsWorld::Impl {
    Scene scene;
    const std::vector<Scene::Box> excluded = gaps(scene);
    btDefaultCollisionConfiguration config;
    btCollisionDispatcher dispatcher{&config};
    btDbvtBroadphase broadphase;
    btSequentialImpulseConstraintSolver solver;
    btDiscreteDynamicsWorld world{&dispatcher, &broadphase, &solver, &config};
    std::map<std::string, Mesh> meshes;
    std::unique_ptr<SurfaceLod> surface;
    std::unique_ptr<btRigidBody> terrain;
    void attachSurface() {
        if (!terrain) {
            terrain = std::make_unique<btRigidBody>(0, nullptr, surface.get());
            terrain->setFriction(.75);
        } else {
            world.removeRigidBody(terrain.get());
        }
        world.addRigidBody(terrain.get());
    }
    std::map<std::pair<std::string, double>, std::unique_ptr<btCollisionShape>> colliders;
    std::vector<std::unique_ptr<btRigidBody>> walls;
    struct Item {
        std::string shape, material;
        float scale;
        std::unique_ptr<btRigidBody> body;
        bool updateProbe;
    };
    std::vector<Item> items;
    // Indices stay stable until clear, just like the renderer and picker IDs.
    std::map<std::string, std::vector<size_t>> buffers;
    struct Job {
        const Scene::Emitter* source;
        uint64_t due;
        int index;
        bool repeat;
    };
    std::vector<Job> jobs;
    struct Timer {
        const Scene::Hook* hook;
        size_t target = capacity;
    };
    static constexpr double hz = 120;
    const int substeps;
    static uint64_t ticks(double seconds) { return uint64_t(std::ceil(seconds * hz - 1e-9)); }
    std::multimap<uint64_t, Timer> timers;
    uint64_t tick = 0;
    double accumulator = 0, credit = 0;
    std::mt19937 finishes;
    int metal = 0;
    bool paused = false, dirty = true;
    int selected = -1;
    std::unique_ptr<btPoint2PointConstraint> joint, suspension;
    float lateralStiffness = 0;
    btVector3 grabOffset{0, 0, 0};
    float depth = 0;
    void release() {
        if (joint)
            world.removeConstraint(joint.get());
        joint.reset();
        depth = 0;
    }

    explicit Impl(const Scene& s)
        : scene(s), substeps(int(std::ceil(1. / std::sqrt(s.metersPerUnit)))) {
        // Keep Bullet coordinates aligned with picking, collision shapes and rendering.
        world.setGravity(vec(scene.gravity) / btScalar(scene.metersPerUnit));
        for (int i = 0; i < 3; i++)
            for (int sign : {-1, 1}) {
                if (!scene.bounds && !(scene.floorY && i == 1 && sign == 1))
                    continue;
                btVector3 n(0, 0, 0);
                n[i] = sign;
                auto& plane = colliders[{std::to_string(i * 3 + sign), 1}];
                const auto distance = sign > 0 ? scene.lower(i) : -scene.upper(i);
                plane = std::make_unique<btStaticPlaneShape>(n, btScalar(distance));
                auto wall = std::make_unique<btRigidBody>(0, nullptr, plane.get());
                wall->setRestitution(1);
                wall->setFriction(.75);
                world.addRigidBody(wall.get());
                walls.push_back(std::move(wall));
            }
        if (scene.surface) {
            double smallest = scene.bodies.empty() ? 1.0 : 10.0;
            for (const auto& [name, body] : scene.bodies) smallest = std::min(smallest, body.scale);
            surface = std::make_unique<SurfaceLod>(*scene.surface, float(smallest));
            attachSurface();
        }
        auto addBox = [&](btVector3 center, btVector3 half, float restitution) {
            auto& shape = colliders[{"box-" + std::to_string(walls.size()), 1}];
            shape = std::make_unique<btBoxShape>(half);
            auto wall = std::make_unique<btRigidBody>(0, nullptr, shape.get());
            wall->setWorldTransform(btTransform(btQuaternion::getIdentity(), center));
            wall->setRestitution(restitution);
            wall->setFriction(.75);
            world.addRigidBody(wall.get());
            walls.push_back(std::move(wall));
        };
        for (const auto& b : excluded)
            addBox((vec(b.max)+vec(b.min))*.5f, (vec(b.max)-vec(b.min))*.5f, 1);
        for (const auto& box : scene.colliders)
            addBox(vec(box.center), vec(box.half), 0);
        for (auto& [id, b] : scene.bodies)
            for (const auto& name : b.shape == "mixed" ? shapes : std::vector<std::string>{b.shape}) {
                // Share the render mesh across sizes. Each collider has one immutable scale.
                auto& c = colliders[{name, b.scale}];
                if (c) continue;
                auto [it, inserted] = meshes.try_emplace(name);
                if (inserted) {
                    it->second = (name == "teapot" || name == "dragon") ? model(name) : cut(name);
                    if (auto opt = scene.smoothing.find(name); opt != scene.smoothing.end())
                        it->second.smooth(opt->second);
                }
                const auto& m = it->second;
                if (name == "sphere")
                    c = std::make_unique<btSphereShape>(.33);
                else if (name == "rod")
                    c = std::make_unique<btCylinderShape>(btVector3(.145, .36, .145));
                else if (name == "cone")
                    c = std::make_unique<btConeShape>(.27, .57);
                else {
                    auto hull = std::make_unique<btConvexHullShape>();
                    for (auto& v : m.vertices)
                        hull->addPoint({v.position.x, v.position.y, v.position.z}, false);
                    hull->optimizeConvexHull();
                    // Dense model hulls make the support search expensive on
                    // rough terrain. Keep the extreme points in 98 directions.
                    if (surface && hull->getNumPoints() > 128) {
                        auto reduced = std::make_unique<btConvexHullShape>();
                        for (int i = -2; i <= 2; ++i)
                            for (int j = -2; j <= 2; ++j)
                                for (int k = -2; k <= 2; ++k) {
                                    if (std::max({std::abs(i),std::abs(j),std::abs(k)}) != 2) continue;
                                    btVector3 direction(i,j,k);
                                    reduced->addPoint(hull->localGetSupportingVertexWithoutMargin(direction),false);
                                }
                        reduced->optimizeConvexHull();
                        hull = std::move(reduced);
                    }
                    hull->setMargin(.002);
                    hull->recalcLocalAabb();
                    c = std::move(hull);
                }
                const btScalar scale = btScalar(b.scale);
                c->setLocalScaling(btVector3(scale, scale, scale));
            }
        restart();
    }
    ~Impl() {
        clear();
        if (terrain) world.removeRigidBody(terrain.get());
        for (auto& w : walls)
            world.removeRigidBody(w.get());
    }
    void clear() {
        release();
        selected = -1;
        if (suspension) {
            world.removeConstraint(suspension.get());
            suspension.reset();
        }
        for (auto& i : items)
            world.removeRigidBody(i.body.get());
        items.clear();
        if (surface) surface->clear();
        buffers.clear();
        jobs.clear();
        timers.clear();
        credit = metal = 0;
        paused = false;
        dirty = true;
    }
    void suspend(const Scene::Pendulum& spec) {
        Scene::Emitter mount;
        mount.at = spec.anchor;
        mount.at[1] -= spec.length;
        if (!spawn(spec.body, mount))
            return;
        // Gem cuts face the camera along their table normal. The models
        // hang upright from the dragon's back or the knob of the teapot.
        const auto& bob = items.front();
        const bool dragon = bob.shape == "dragon";
        const bool pot = bob.shape == "teapot";
        if (!meshes.count("chain")) {
            float attachment = (dragon ? .06f : .27f) * bob.scale;
            if (pot) {
                parametric::Vec3 lo, hi;
                meshes.at(bob.shape).computeBounds(lo, hi);
                attachment = hi.y * bob.scale;
            }
            meshes["chain"] = makeChain(spec.length, std::min(attachment, float(spec.length) - .16f));
        }
        auto& body = *bob.body;
        auto t = body.getWorldTransform();
        if (dragon) t.setRotation(btQuaternion(btVector3(0, 1, 0), SIMD_PI));
        else if (!pot) t.setRotation(btQuaternion(btVector3(1, 0, 0), SIMD_HALF_PI));
        body.setCenterOfMassTransform(t);
        world.updateSingleAabb(&body);
        body.setDamping(spec.damping, spec.angularDamping);
        // Facets redirect light even when the bob moves a fraction of a
        // pixel. Keep that motion alive, but let a resting pendant sleep.
        body.setSleepingThresholds(.0005f / scene.metersPerUnit, .001f);
        const auto pivot = t.getBasis().transpose() * btVector3(0, spec.length, 0);
        suspension = std::make_unique<btPoint2PointConstraint>(body, pivot);
        suspension->setPivotB(vec(spec.anchor));
        world.addConstraint(suspension.get());
        // A separate stream keeps launch variation independent of material draws.
        std::mt19937 launch(scene.seed ^ 0xb0bU);
        auto jitter = [&] { return float(spec.variation * (2. * launch() / launch.max() - 1.)); };
        // Keep the lateral frequency relative to the gravity-driven swing.
        lateralStiffness = 1.25f * (1 + jitter()) / scene.metersPerUnit;
        const float speed = spec.speed * (1 + .25f * jitter());
        const float heading = spec.heading * SIMD_RADS_PER_DEG + jitter();
        btVector3 velocity(speed * std::cos(heading), 0, speed * std::sin(heading));
        body.setLinearVelocity(velocity);
        body.setAngularVelocity(btVector3(-velocity.z(), spec.twist * spec.length, velocity.x()) / spec.length);
    }
    void restart() {
        clear();
        finishes.seed(scene.seed);
        tick = 0;
        accumulator = 0;
        if (scene.pendulum)
            suspend(*scene.pendulum);
        for (auto& h : scene.hooks)
            if (h.event == "start")
                execute(h.commands);
        for (auto& h : scene.hooks) {
            if (h.event == "after" || h.event == "time")
                timers.emplace(ticks(h.seconds), Timer{&h});
            else if (h.event == "tick")
                timers.emplace(h.ticks, Timer{&h});
        }
    }
    // Keep the rotated collision shape inside the declared planes.
    bool constrain(const btRigidBody& body, btTransform local, btVector3& center, bool clamp) const {
        local.setOrigin({0, 0, 0});
        btVector3 lo, hi;
        body.getCollisionShape()->getAabb(local, lo, hi);
        for (int i = 0; i < 3; ++i) {
            const float low = scene.lower(i) - lo[i], high = scene.upper(i) - hi[i];
            if (!std::isfinite(center[i]) || low > high)
                return false;
            if (!clamp && (center[i] < low || center[i] > high))
                return false;
            center[i] = std::clamp(center[i], low, high);
        }
        for (const auto& b : excluded) {
            const auto low = vec(b.min)-hi, high = vec(b.max)-lo;
            const auto from = body.getCenterOfMassPosition();
            // Sweep drag targets to the first wall, including when paused.
            // Explicit placement can teleport directly to another room.
            float enter = 0, exit = 1;
            for (int i = 0; i < 3; ++i) {
                const float delta = center[i]-from[i];
                if (!clamp || std::abs(delta) < 1.e-7f) {
                    if (center[i] <= low[i] || center[i] >= high[i]) exit = 0;
                    continue;
                }
                float a = (low[i]-from[i])/delta, z = (high[i]-from[i])/delta;
                enter = std::max(enter, std::min(a,z));
                exit = std::min(exit, std::max(a,z));
            }
            if (enter < exit) {
                if (!clamp) return false;
                center = from.lerp(center, std::max(0.f, enter-1.e-5f));
            }
        }
        return true;
    }
    bool full(const std::string& id) const {
        if (items.size() >= capacity)
            return true;
        const auto& name = scene.bodies.at(id).buffer;
        const auto it = buffers.find(name);
        return it != buffers.end() && it->second.size() >= scene.buffers.at(name);
    }
    bool spawn(const std::string& id, const Scene::Emitter& e) {
        if (!scene.bodies.count(id) || full(id))
            return false;
        auto& b = scene.bodies.at(id);
        auto p = vec(e.at);
        for (auto& i : items)
            if (i.body->getWorldTransform().getOrigin().distance(p) < .41 * (i.scale + b.scale))
                return false;
        auto name = b.shape == "mixed" ? shapes[items.size() % shapes.size()] : b.shape;
        auto material = b.material;
        const auto palette = scene.palettes.find(material);
        auto pick = [this](const std::vector<std::string>& group) {
            return group[(uint64_t(finishes()) * group.size()) >> 32];
        };
        if (palette != scene.palettes.end() && !palette->second.pick.empty()) {
            material = pick(palette->second.pick);
        } else if (material == "mixed" || palette != scene.palettes.end()) {
            credit += scene.metalPercent;
            const bool metallic = credit >= 100;
            if (metallic)
                credit -= 100;
            if (palette != scene.palettes.end()) {
                material = pick(metallic ? palette->second.metal : palette->second.glass);
            } else {
                material = metallic ? std::array{"steel", "gold", "copper"}[metal++ % 3] : "glass";
            }
        }
        auto c = colliders.at({name, b.scale}).get();
        btVector3 inertia(0, 0, 0);
        if (!e.fixed)
            c->calculateLocalInertia(1, inertia);
        auto body = std::make_unique<btRigidBody>(e.fixed ? 0 : 1, nullptr, c, inertia);
        body->setWorldTransform(btTransform(btQuaternion(btVector3(0, 1, 0), e.yaw * SIMD_RADS_PER_DEG), p));
        if (!e.fixed) {
            body->setLinearVelocity(vec(e.velocity));
            body->setAngularVelocity(vec(e.spin));
            body->setDamping(.22, .48);
            body->setCcdMotionThreshold(.1 * b.scale);
            body->setCcdSweptSphereRadius(.1 * b.scale);
        }
        body->setUserIndex(int(items.size()));
        body->setFriction(b.friction);
        body->setRestitution(b.restitution);
        world.addRigidBody(body.get(), bodyGroup, -1);
        if (!b.buffer.empty())
            buffers[b.buffer].push_back(items.size());
        items.push_back({name, material, float(b.scale), std::move(body), b.updateProbe});
        for (const auto& h : scene.hooks)
            if (h.event == "delay" && h.body == id)
                timers.emplace(tick + ticks(h.seconds), Timer{&h, items.size() - 1});
        dirty = true;
        return true;
    }
    bool impulse(size_t i, btVector3 amount) {
        auto& body = *items[i].body;
        if (body.isStaticObject())
            return false;
        body.activate(true);
        body.applyCentralImpulse(amount);
        return true;
    }
    void execute(const Scene::Action& steps, size_t target = capacity) {
        for (const auto& cmd : steps) {
            if (cmd.op == "impulse") {
                if (target < items.size())
                    impulse(target, vec(cmd.impulse));
            } else if (cmd.op == "for-each") {
                for (auto i : buffers[cmd.name])
                    impulse(i, vec(cmd.impulse));
            } else
                command(cmd.op, cmd.name);
        }
    }
    bool command(const std::string& op, const std::string& name) {
        if (op == "pause") {
            release();
            paused = !paused;
            dirty = true;
        } else if (op == "clear" || op == "reset")
            clear();
        else if (op == "restart")
            restart();
        else if (op == "spawn")
            return spawn(name, {});
        else if (op == "call" && scene.actions.count(name))
            execute(scene.actions.at(name));
        else if (op == "emit" || op == "repeat") {
            for (auto& e : scene.emitters)
                if (e.name == name) {
                    if (op == "repeat")
                        for (auto it = jobs.begin(); it != jobs.end(); ++it)
                            if (it->source == &e && it->repeat) {
                                jobs.erase(it);
                                return true;
                            }
                    if (jobs.size() >= capacity)
                        return false;
                    jobs.push_back({&e, tick + ticks(e.start), 0, op == "repeat"});
                    return true;
                }
            return false;
        } else
            return false;
        return true;
    }
    void fireTimers() {
        while (!timers.empty() && timers.begin()->first <= tick) {
            const auto timer = timers.begin()->second;
            timers.erase(timers.begin());
            // Reschedule before dispatch so a clear command cancels the next occurrence.
            if (timer.hook->ticks)
                timers.emplace(tick + timer.hook->ticks, timer);
            execute(timer.hook->commands, timer.target);
        }
    }
    void step(double dt) {
        fireTimers();
        for (auto it = jobs.begin(); it != jobs.end();) {
            auto& e = *it->source;
            if (tick >= it->due && spawn(e.bodies[it->index % e.bodies.size()], e)) {
                it->index++;
                it->due = tick + ticks(e.interval);
            }
            if ((!it->repeat && it->index == e.count) || full(e.bodies[it->index % e.bodies.size()]))
                it = jobs.erase(it);
            else
                ++it;
        }
        fireTimers(); // Zero-delay events run after the emitter traversal.
        if (terrain) {
            surface->beginTick();
            for (const auto& item : items) surface->predict(*item.body);
        }
        // Free-fall time scales with sqrt(length). Subdivide short falls so
        // contacts stay resolved without accelerating timers or emitters.
        for (int i = 0; i < substeps; ++i) {
            if (suspension) {
                // Slightly different X/Z periods mimic an anisotropic suspension.
                auto& bob = *items.front().body;
                auto offset = bob.getCenterOfMassPosition() - suspension->getPivotInB();
                bob.applyCentralForce({0, 0, -lateralStiffness * offset.z()});
            }
            world.stepSimulation(dt / substeps, 0);
        }
        ++tick;
        fireTimers();
    }
};

PhysicsWorld::PhysicsWorld(const Scene& s) : impl(std::make_unique<Impl>(s)) {}
PhysicsWorld::~PhysicsWorld() = default;
const Scene& PhysicsWorld::scene() const {
    return impl->scene;
}
const std::map<std::string, Mesh>& PhysicsWorld::meshes() const {
    return impl->meshes;
}
bool PhysicsWorld::command(const std::string& op, const std::string& id) {
    return impl->command(op, id);
}
bool PhysicsWorld::key(const std::string& key) {
    bool handled = false;
    for (auto& h : scene().hooks)
        if (h.event == "key" && h.key == key) {
            impl->execute(h.commands);
            handled = true;
        }
    return handled;
}
bool PhysicsWorld::move(size_t i, float x, float y, float z) {
    if (i >= impl->items.size())
        return false;
    auto b = impl->items[i].body.get();
    auto t = b->getWorldTransform();
    btVector3 center(x, y, z);
    if (i == 0 && impl->suspension) {
        const auto anchor = impl->suspension->getPivotInB();
        auto radial = center - anchor;
        if (radial.length2() < 1e-8f)
            return false;
        radial.normalize();
        const auto current = t.getBasis() * -impl->suspension->getPivotInA().normalized();
        t.setRotation(shortestArcQuat(current, radial) * t.getRotation());
        center = anchor + radial * scene().pendulum->length;
    }
    if (!impl->constrain(*b, t, center, false))
        return false;
    t.setOrigin(center);
    b->setCenterOfMassTransform(t);
    impl->world.updateSingleAabb(b);
    b->activate(true);
    impl->dirty = true;
    return true;
}
bool PhysicsWorld::running() const {
    if (impl->paused)
        return false;
    if (!impl->jobs.empty() || !impl->timers.empty())
        return true;
    for (auto& i : impl->items)
        if (!i.body->isStaticObject() && i.body->isActive())
            return true;
    return false;
}
bool PhysicsWorld::advance(double seconds) {
    bool changed = impl->dirty;
    if (!impl->paused) {
        constexpr double dt = 1. / Impl::hz;
        impl->accumulator += std::clamp(seconds, 0., .1);
        while (impl->accumulator >= dt) {
            // Pending timers keep the clock awake but do not invalidate the light cache.
            for (const auto& item : impl->items)
                changed |= !item.body->isStaticObject() && item.body->isActive();
            impl->step(dt);
            impl->accumulator -= dt;
        }
    }
    changed |= impl->dirty;
    impl->dirty = false;
    return changed;
}
std::vector<PhysicsWorld::Instance> PhysicsWorld::instances() const {
    std::vector<Instance> result;
    for (auto& i : impl->items) {
        auto& t = i.body->getWorldTransform();
        auto p = t.getOrigin();
        auto q = t.getRotation();
        parametric::Transform x;
        x.scale = i.scale;
        x.px = p.x();
        x.py = p.y();
        x.pz = p.z();
        x.rotation = {q.x(), q.y(), q.z(), q.w()};
        result.push_back({i.shape, i.material, x, i.body->isStaticObject(), i.updateProbe});
    }
    return result;
}

std::optional<PhysicsWorld::Instance> PhysicsWorld::chain() const {
    if (!impl->suspension)
        return {};
    const auto& t = impl->items.front().body->getWorldTransform();
    auto p = t.getOrigin();
    auto q = t.getRotation() * shortestArcQuat(btVector3(0, 0, -1), impl->suspension->getPivotInA().normalized());
    parametric::Transform x;
    x.px = p.x();
    x.py = p.y();
    x.pz = p.z();
    x.rotation = {q.x(), q.y(), q.z(), q.w()};
    return Instance{"chain", scene().pendulum->chain, x, false};
}

PhysicsWorld::SurfaceStats PhysicsWorld::surfaceStats() const {
    if (!impl->surface) return {};
    const auto& s = *impl->surface;
    return {s.warmTiles(), s.fineFaces(), s.totalFaces(), s.capacity(), s.byteLimit(),
            s.evictions(), s.generatedFaces()};
}

void PhysicsWorld::sampleSplat(const float* xyzOpacity, unsigned normalAxis) {
    if (!impl->surface) {
        static const Mesh empty;
        impl->surface = std::make_unique<SurfaceLod>(empty, 1);
    }
    impl->surface->sample(xyzOpacity, normalAxis);
}

void PhysicsWorld::finishSplats() {
    if (impl->surface && impl->surface->finishSamples()) impl->attachSurface();
}

std::vector<float> PhysicsWorld::contactTriangles() const {
    return impl->surface ? impl->surface->contactTriangles() : std::vector<float>{};
}

int PhysicsWorld::selected() const {
    return impl->selected;
}
bool PhysicsWorld::paused() const {
    return impl->paused;
}
void PhysicsWorld::release() {
    impl->release();
}

bool PhysicsWorld::select(int index) {
    if (index < -1 || index >= int(impl->items.size()))
        return false;
    release();
    impl->selected = index;
    impl->dirty = true;
    return true;
}

bool PhysicsWorld::impulse(size_t i, float x, float y, float z) {
    if (i >= impl->items.size() || std::max({fabs(x), fabs(y), fabs(z)}) > 50)
        return false;
    return impl->impulse(i, {x, y, z});
}

bool PhysicsWorld::pick(Vec origin, Vec direction) {
    const auto from = vec(origin), to = from + vec(direction) * 100;
    btCollisionWorld::ClosestRayResultCallback hit(from, to);
    hit.m_collisionFilterMask = bodyGroup; // Exclude the six invisible containment planes.
    impl->world.rayTest(from, to, hit);
    select(hit.hasHit() ? hit.m_collisionObject->getUserIndex() : -1);
    if (selected() < 0)
        return false;
    auto& body = *impl->items[selected()].body;
    if (!body.isStaticObject()) {
        impl->depth = 100 * hit.m_closestHitFraction;
        impl->grabOffset = hit.m_hitPointWorld - body.getCenterOfMassPosition();
    }
    return true;
}

void PhysicsWorld::drag(Vec origin, Vec direction) {
    if (impl->depth <= 0 || selected() < 0)
        return;
    auto& body = *impl->items[selected()].body;
    auto center = vec(origin) + vec(direction) * impl->depth - impl->grabOffset;
    if (!impl->constrain(body, body.getWorldTransform(), center, true))
        return;
    if (impl->paused) {
        move(selected(), center.x(), center.y(), center.z());
        return;
    }
    if (!impl->joint) {
        auto local = body.getCenterOfMassTransform().getBasis().transpose() * impl->grabOffset;
        impl->joint = std::make_unique<btPoint2PointConstraint>(body, local);
        impl->joint->m_setting.m_impulseClamp = 3;
        impl->joint->m_setting.m_tau = .2;
        impl->world.addConstraint(impl->joint.get());
    }
    impl->joint->setPivotB(center + impl->grabOffset);
    body.activate(true);
}
