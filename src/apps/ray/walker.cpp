#include "walker.h"
#include <btBulletCollisionCommon.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <vector>

using namespace parametric;

namespace {
// Bullet's margins and speeds suit a person in meters. The walker therefore
// scales the world until the eyes are this high, whatever the scene's units.
constexpr float eyeMeters = 1.6f, bodyMeters = 1.7f, radius = .25f, stepMeters = .4f;
constexpr float walkSpeed = 2.2f, runSpeed = 5.5f, jumpHeight = .55f;
constexpr float tick = 1.f / 120, far = 1e5f;
// Additional broadphase bit for authored geometry. Far flight must
// ignore the local safety plane and streamed ground in the old frame.
constexpr int scenery = 1 << 8;
constexpr float skin = .01f;           // gap kept to every surface, so that a sweep never starts inside one
constexpr float walkable = .64f;       // upward part of the normal of the steepest floor, 50 degrees

btCollisionShape* centered(btCollisionShape* shape, float height) {
    // Ray's cylinders and cones stand on their origin. Bullet's surround it.
    auto* compound = new btCompoundShape;
    compound->addChildShape(btTransform(btQuaternion::getIdentity(), {0, height / 2, 0}), shape);
    return compound;
}

// A ring of tubes about the Y axis
void torus(btTriangleMesh& mesh, float major, float minor) {
    constexpr int around = 32, across = 12;
    auto point = [&](int i, int j) {
        const float a = SIMD_2_PI * i / around, b = SIMD_2_PI * j / across, r = major + minor * std::cos(b);
        return btVector3(r * std::cos(a), minor * std::sin(b), r * std::sin(a));
    };
    for (int i = 0; i < around; ++i)
        for (int j = 0; j < across; ++j) {
            mesh.addTriangle(point(i, j), point(i + 1, j), point(i + 1, j + 1));
            mesh.addTriangle(point(i, j), point(i + 1, j + 1), point(i, j + 1));
        }
}
} // namespace

struct Walker::Impl {
    const float gravity; // m/s^2 in walker metres
    const float scale; // walker units per scene unit
    btDefaultCollisionConfiguration config;
    btCollisionDispatcher dispatcher{&config};
    btDbvtBroadphase broadphase;
    btCollisionWorld world{&dispatcher, &broadphase, &config};
    // Shapes refer to their mesh data, so the data goes last.
    std::vector<std::unique_ptr<btTriangleMesh>> triangles;
    std::vector<std::unique_ptr<btCollisionShape>> shapes;
    std::vector<btBvhTriangleMeshShape*> meshes;
    std::vector<std::unique_ptr<btCollisionObject>> objects;
    std::vector<btCollisionObject*> instances;
    std::vector<Transform> placed;
    // A track can resize a shape on every frame, so each solid owns its parts.
    struct Parts {
        std::unique_ptr<btTriangleMesh> mesh;
        std::vector<std::unique_ptr<btCollisionShape>> shapes; // the last one is the whole
    };
    struct Solid {
        uint32_t primitive;
        Parts parts;
        btCollisionObject* object;
    };
    std::vector<Solid> solids;
    std::vector<CSGPrimitive> primitives;
    std::vector<CSGTransform> transforms;
    // The flat bottom rests on a stair as soon as it reaches over the edge.
    btCylinderShape body{{radius, bodyMeters / 2, radius}};
    btVector3 at{0, 0, 0};
    float rise = 0; // vertical speed
    btVector3 drift{0, 0, 0}; // and what a throw left over to the sides
    float bounce = 0;
    struct Ground {
        std::unique_ptr<btTriangleMesh> mesh;
        std::vector<std::unique_ptr<btCollisionShape>> shapes;
        std::vector<std::unique_ptr<btCollisionObject>> objects;
        std::vector<btTransform> own; // of each object in the piece
    };
    std::map<Solids::Key, Ground> ground;
    bool grounds = false;
    double spare = 0;
    btVector3 pendingStride{0, 0, 0}; // input integrated so far in the current collision tick
    bool leap = false; // a jump was asked for since the last tick
    float shownY = 0;
    btVector3 lastAt{0, 0, 0};
    float lastY = 0;
    void remember() { lastAt = at, lastY = shownY; }
    bool floats = false, flies = false;
    btVector3 going{0, 0, 0}; // the way it goes now, as a share of full speed
    float ran = 0;            // and how much of that is a run
    btVector3 went{0, 0, 0};  // the way of the last step, while nothing is near

    Impl(float eyeHeight, float g) : gravity(g), scale(eyeMeters / eyeHeight) {
        world.setForceUpdateAllAabbs(false); // scenery only moves through moveInstance and setShapes
        body.setMargin(.005f);
    }
    ~Impl() {
        for (auto& object : objects) world.removeCollisionObject(object.get());
        for (auto& [key, g] : ground)
            for (auto& object : g.objects) world.removeCollisionObject(object.get());
    }
    btCollisionObject* floor = nullptr;
    btCollisionObject* add(btCollisionShape* shape, const btTransform& pose, int extraGroup = 0) {
        auto object = std::make_unique<btCollisionObject>();
        object->setCollisionShape(shape);
        object->setWorldTransform(pose);
        object->setCollisionFlags(btCollisionObject::CF_STATIC_OBJECT);
        world.addCollisionObject(object.get(), btBroadphaseProxy::StaticFilter | extraGroup, btBroadphaseProxy::DefaultFilter);
        objects.push_back(std::move(object));
        return objects.back().get();
    }
    btTransform pose(const Transform& t) const {
        return btTransform(btQuaternion(t.rotation.x, t.rotation.y, t.rotation.z, t.rotation.w),
                           scale * btVector3(t.px, t.py, t.pz));
    }
    btTransform pose(const CSGPrimitive& p, const CSGTransform& t) const {
        // The shaders apply Z first and X last.
        btMatrix3x3 x(btQuaternion({1, 0, 0}, t.rotX)), y(btQuaternion({0, 1, 0}, t.rotY)),
            z(btQuaternion({0, 0, 1}, t.rotZ));
        return btTransform(x * y * z, scale * btVector3(p.x, p.y, p.z));
    }
    Parts shape(const CSGPrimitive& p) const {
        const float a = scale * p.param0, b = scale * p.param1, c = scale * p.param2;
        Parts parts;
        auto keep = [&](btCollisionShape* s) {
            parts.shapes.emplace_back(s);
            return s;
        };
        switch (static_cast<CSGPrimType>(p.type)) {
        case CSGPrimType::Sphere: keep(new btSphereShape(a)); break;
        case CSGPrimType::Box: keep(new btBoxShape({a, b, c})); break;
        case CSGPrimType::Cylinder: keep(centered(keep(new btCylinderShape({a, b / 2, a})), b)); break;
        case CSGPrimType::Cone: keep(centered(keep(new btConeShape(a, b)), b)); break;
        case CSGPrimType::Torus:
            parts.mesh = std::make_unique<btTriangleMesh>();
            torus(*parts.mesh, a, b);
            keep(new btBvhTriangleMeshShape(parts.mesh.get(), true));
        }
        return parts;
    }
    // Cut and shared shapes collide as the whole of their first part.
    void collect(const CSGScene& scene, uint32_t index, std::vector<uint32_t>& found) const {
        const auto& node = scene.nodes()[index];
        if (node.type == uint32_t(CSGNodeType::Primitive)) return found.push_back(node.left);
        collect(scene, node.left, found);
        if (node.type == uint32_t(CSGNodeType::Union)) collect(scene, node.right, found);
    }
    float eyeY() const { return at.y() - skin - bodyMeters / 2 + eyeMeters; }
    // Distance to the first surface below, or a negative number
    float below(const btVector3& from, Support::Source* source = nullptr) const {
        const btVector3 to = from - btVector3(0, far, 0);
        btCollisionWorld::ClosestRayResultCallback hit(from, to);
        world.rayTest(from, to, hit);
        if (source) {
            const auto* object = hit.m_collisionObject;
            *source = !object ? Support::None : object == floor ? Support::Safety :
                object->getCollisionShape()->getShapeType() == TRIANGLE_MESH_SHAPE_PROXYTYPE ? Support::Mesh : Support::Object;
        }
        return hit.hasHit() ? far * hit.m_closestHitFraction : -1;
    }
    // Move the body until it nearly touches something. Return whether it did.
    bool sweep(btVector3& from, const btVector3& move, btVector3& normal, int mask = btBroadphaseProxy::AllFilter) const {
        const float length = move.length();
        if (length < 1e-7f) return false;
        const btVector3 ahead = move / length, to = from + move + skin * ahead;
        btCollisionWorld::ClosestConvexResultCallback hit(from, to);
        hit.m_collisionFilterMask = mask;
        world.convexSweepTest(&body, btTransform(btQuaternion::getIdentity(), from),
                              btTransform(btQuaternion::getIdentity(), to), hit);
        float distance = length;
        bool blocked = hit.hasHit();
        if (blocked) {
            distance = (length + skin) * hit.m_closestHitFraction - skin;
            normal = hit.m_hitNormalWorld.normalized();
        }
        // A person-sized convex cast can miss a kilometre-scale triangle.
        // Back it up with a segment through the body and stop short of the
        // face by the cylinder's support distance along its normal.
        if (flies && (!instances.empty() || !solids.empty())) {
            const float reach = length + bodyMeters;
            const auto end = from + ahead * reach;
            btCollisionWorld::ClosestRayResultCallback ray(from, end);
            ray.m_collisionFilterMask = scenery;
            world.rayTest(from, end, ray);
            if (ray.hasHit()) {
                const auto n = ray.m_hitNormalWorld.normalized();
                const float incidence = -n.dot(ahead);
                const float extent = std::abs(n.y()) * bodyMeters / 2 + std::hypot(n.x(), n.z()) * radius;
                if (incidence > 1e-6f) {
                    const float limit = reach * ray.m_closestHitFraction - (extent + skin) / incidence;
                    if (limit < distance) {
                        distance = limit;
                        normal = n;
                        blocked = true;
                    }
                }
            }
        }
        from += blocked ? ahead * std::max(0.f, distance) : move;
        return blocked;
    }
    // Move, and turn what a surface stops into sliding along it. Keep the
    // displacement separately in distant flight, where a clear step may be
    // too small to add to a float position.
    btVector3 slide(btVector3 from, const btVector3& move, bool level, btVector3* delta = nullptr) const {
        const auto origin = from;
        btVector3 left = move, normal, corner(0, 0, 0);
        for (int i = 0; i < 4; ++i) {
            const btVector3 start = from;
            if (!sweep(from, left, normal, delta ? scenery : btBroadphaseProxy::AllFilter)) {
                if (delta) *delta = (start - origin) + left;
                return from;
            }
            left -= from - start;
            // On foot, a steep surface is a wall and not a ramp.
            if (level && normal.y() < walkable) normal.setY(0);
            if (normal.length2() < 1e-6f) break;
            normal.normalize();
            left -= normal * std::min(0.f, float(left.dot(normal)));
            if (i && left.dot(corner) < 0) { // two walls meet: follow the crease
                const btVector3 crease = normal.cross(corner);
                if (crease.length2() < 1e-6f) break;
                left = crease * (left.dot(crease) / crease.length2());
            }
            corner = normal;
            if (left.dot(move) <= 0) break;
        }
        if (delta) *delta = from - origin;
        return from;
    }
    // Something may have moved into the body, or the camera path ran too close to a wall.
    void separate() {
        struct Contacts : btCollisionWorld::ContactResultCallback {
            btVector3 out{0, 0, 0};
            btScalar addSingleResult(btManifoldPoint& p, const btCollisionObjectWrapper*, int, int,
                                     const btCollisionObjectWrapper*, int, int) override {
                const float push = -p.getDistance() - out.dot(p.m_normalWorldOnB);
                if (p.getDistance() < 0 && push > 0) out += push * p.m_normalWorldOnB;
                return 0;
            }
        };
        btCollisionObject person;
        person.setCollisionShape(&body);
        for (int i = 0; i < 4; ++i) {
            Contacts contacts;
            person.setWorldTransform(btTransform(btQuaternion::getIdentity(), at));
            world.contactTest(&person, contacts);
            if (contacts.out.length2() < 1e-10f) return;
            at += contacts.out * (1 + skin);
        }
    }
    void advance(const btVector3& move, bool jump) {
        separate();
        floats = flies || below(at) < 0;
        if (floats) {
            grounds = false;
            rise = 0;
            drift.setZero();
            at = slide(at, move, false);
            return;
        }
        btVector3 normal;
        if (drift.length2() > 0) {
            // What stops it on its way takes that part of its speed.
            const btVector3 from = at;
            at = slide(from, drift * tick, true);
            drift = (at - from) / tick, drift.setY(0);
            if (grounds) drift *= std::exp(-8 * tick);
            if (drift.length2() < .01f) drift.setZero();
        }
        const btVector3 start = at;
        at = slide(start, move, true);
        if (grounds) {
            // Blocked? Try again from one step higher.
            const auto gone = [&](btVector3 to) { return (to - start).dot(move); };
            if (gone(at) < .98f * move.length2()) {
                btVector3 high = start;
                sweep(high, {0, stepMeters, 0}, normal);
                btVector3 there = slide(high, move, true);
                if (sweep(there, {0, start.y() - high.y() - skin, 0}, normal) && normal.y() > walkable &&
                    gone(there) > gone(at) + 1e-6f)
                    at = there;
            }
            if (jump) {
                rise = std::sqrt(2 * gravity * jumpHeight);
                grounds = false;
            }
        }
        if (grounds) {
            // Follow stairs and slopes down. Fall only where the floor ends.
            btVector3 low = at;
            grounds = sweep(low, {0, -stepMeters, 0}, normal) && normal.y() > walkable;
            if (grounds) at = low;
            rise = 0;
            return;
        }
        rise -= gravity * tick;
        const btVector3 fall(0, rise * tick, 0), from = at;
        if (!sweep(at, fall, normal)) return;
        if (const btVector3 speed = drift + btVector3(0, rise, 0); rise < 0 && bounce > 0 && -speed.dot(normal) > 1) {
            const btVector3 back = speed - (1 + bounce) * speed.dot(normal) * normal;
            drift = {back.x(), 0, back.z()}, rise = back.y();
            return;
        }
        if (rise < 0 && normal.y() <= walkable) at = slide(from, fall, false);
        // Wedged between steep surfaces counts as standing.
        grounds = rise < 0 && (normal.y() > walkable || (at - start).length2() < 1e-10f);
        if (rise > 0 || grounds) rise = 0;
    }
};

Walker::Walker(float eyeHeight, float gravity) : impl(std::make_unique<Impl>(eyeHeight, gravity)) {}
Walker::~Walker() = default;

size_t Walker::addMesh(const GPUVertex* v, const GPUTriangle* t, size_t count) {
    auto mesh = std::make_unique<btTriangleMesh>();
    mesh->preallocateVertices(int(3 * count));
    mesh->preallocateIndices(int(3 * count));
    auto at = [&](uint32_t i) { return btVector3(v[i].px, v[i].py, v[i].pz); };
    for (size_t i = 0; i < count; ++i) mesh->addTriangle(at(t[i].v0), at(t[i].v1), at(t[i].v2));
    btBvhTriangleMeshShape* shape = nullptr;
    if (count) {
        shape = new btBvhTriangleMeshShape(mesh.get(), true);
        shape->setMargin(.01f);
        impl->shapes.emplace_back(shape);
    }
    impl->triangles.push_back(std::move(mesh));
    impl->meshes.push_back(shape);
    return impl->meshes.size() - 1;
}

size_t Walker::addInstance(size_t mesh, const Transform& transform) {
    auto& w = *impl;
    btCollisionObject* object = nullptr;
    if (w.meshes.at(mesh)) {
        const float s = w.scale * transform.scale;
        auto* shape = new btScaledBvhTriangleMeshShape(w.meshes[mesh], {s, s, s});
        w.shapes.emplace_back(shape);
        object = w.add(shape, w.pose(transform), scenery);
    }
    w.instances.push_back(object);
    w.placed.push_back(transform);
    return w.instances.size() - 1;
}

void Walker::moveInstance(size_t instance, const Transform& transform) {
    auto& w = *impl;
    auto& before = w.placed.at(instance);
    auto* object = w.instances[instance];
    if (!object || !memcmp(&before, &transform, sizeof(transform))) return;
    if (before.scale != transform.scale) {
        const float s = w.scale * transform.scale;
        object->getCollisionShape()->setLocalScaling({s, s, s});
    }
    before = transform;
    object->setWorldTransform(w.pose(transform));
    w.world.updateSingleAabb(object);
}

void Walker::setShapes(const CSGScene& scene, const std::function<bool(uint32_t)>& solid) {
    auto& w = *impl;
    if (w.primitives.empty()) {
        for (uint32_t root : scene.roots()) {
            if (!solid(root)) continue;
            std::vector<uint32_t> found;
            w.collect(scene, root, found);
            for (uint32_t i : found) {
                const auto &p = scene.primitives()[i];
                const auto &t = scene.transforms()[i];
                auto parts = w.shape(p);
                auto* whole = parts.shapes.back().get();
                whole->setLocalScaling({t.scale, t.scale, t.scale});
                w.solids.push_back({i, std::move(parts), w.add(whole, w.pose(p, t), scenery)});
            }
        }
    } else {
        for (auto& s : w.solids) {
            const auto &p = scene.primitives().at(s.primitive), &old = w.primitives[s.primitive];
            const auto &t = scene.transforms()[s.primitive], &turn = w.transforms[s.primitive];
            const bool resized = memcmp(&p.param0, &old.param0, 3 * sizeof(float));
            if (!resized && !memcmp(&p, &old, sizeof(p)) && !memcmp(&t, &turn, sizeof(t))) continue;
            if (resized) {
                auto parts = w.shape(p);
                s.object->setCollisionShape(parts.shapes.back().get());
                std::swap(s.parts, parts);
            }
            if (resized || t.scale != turn.scale)
                s.object->getCollisionShape()->setLocalScaling({t.scale, t.scale, t.scale});
            s.object->setWorldTransform(w.pose(p, t));
            w.world.updateSingleAabb(s.object);
        }
    }
    w.primitives = scene.primitives();
    w.transforms = scene.transforms();
}

Walker::Support Walker::support() const {
    const auto p = eye();
    Support out;
    out.clearance = impl->below(btVector3(p.x, p.y, p.z) * impl->scale, &out.source) / impl->scale;
    return out;
}

void Walker::setFloor(float y, bool groundReady) {
    if (groundReady) {
        // The filtered height can sit above detailed terrain by more than a
        // metre. Keep a backup under the actual tiles, using the broadphase
        // bounds Bullet already updates when their frame moves.
        for (const auto& [key, piece] : impl->ground) {
            if (!piece.mesh) continue;
            const auto* proxy = piece.objects.front()->getBroadphaseHandle();
            y = std::min(y, proxy->m_aabbMin.y() / impl->scale);
        }
        y -= 1;
    }
    if (!impl->floor) {
        impl->shapes.push_back(std::make_unique<btStaticPlaneShape>(btVector3(0, 1, 0), btScalar(0)));
        impl->floor = impl->add(impl->shapes.back().get(), btTransform::getIdentity());
    }
    impl->floor->setWorldTransform(btTransform(btQuaternion::getIdentity(), btVector3(0, impl->scale * y, 0)));
}

void Walker::addGround(Solids::Key key, const Solids::Piece& piece, const Transform& transform) {
    auto& w = *impl;
    removeGround(key);
    auto& g = w.ground[key];
    const auto scaled = [&](const std::array<float, 3>& p) { return w.scale * btVector3(p[0], p[1], p[2]); };
    const auto add = [&](btCollisionShape* shape, const btTransform& own) {
        g.shapes.emplace_back(shape);
        auto object = std::make_unique<btCollisionObject>();
        object->setCollisionShape(shape);
        object->setCollisionFlags(btCollisionObject::CF_STATIC_OBJECT);
        object->setWorldTransform(w.pose(transform) * own);
        w.world.addCollisionObject(object.get(), btBroadphaseProxy::StaticFilter, btBroadphaseProxy::DefaultFilter);
        g.objects.push_back(std::move(object)), g.own.push_back(own);
    };
    if (!piece.corners.empty()) {
        g.mesh = std::make_unique<btTriangleMesh>();
        for (size_t i = 0; i + 2 < piece.corners.size(); i += 3) g.mesh->addTriangle(scaled(piece.corners[i]), scaled(piece.corners[i + 1]), scaled(piece.corners[i + 2]));
        auto* shape = new btBvhTriangleMeshShape(g.mesh.get(), true);
        shape->setMargin(.01f);
        add(shape, btTransform::getIdentity());
    }
    for (const auto& post : piece.posts) {
        const btVector3 foot = scaled(post.foot), along = scaled(post.top) - foot;
        add(new btCapsuleShape(w.scale * post.radius, along.length()), btTransform(shortestArcQuat(btVector3(0, 1, 0), along.normalized()), foot + along / 2));
    }
}
void Walker::moveGround(Solids::Key key, const Transform& transform) {
    auto& w = *impl;
    const auto found = w.ground.find(key);
    if (found == w.ground.end()) return;
    auto& g = found->second;
    for (size_t i = 0; i < g.objects.size(); ++i) {
        g.objects[i]->setWorldTransform(w.pose(transform) * g.own[i]);
        w.world.updateSingleAabb(g.objects[i].get());
    }
}
void Walker::removeGround(Solids::Key key) {
    auto& w = *impl;
    const auto found = w.ground.find(key);
    if (found == w.ground.end()) return;
    for (auto& object : found->second.objects) w.world.removeCollisionObject(object.get());
    w.ground.erase(found);
}
void Walker::push(const Vec3& v) {
    auto& w = *impl;
    const btVector3 speed = w.scale * btVector3(v.x, v.y, v.z);
    w.rise = speed.y(), w.drift = {speed.x(), 0, speed.z()}, w.grounds = false;
}

void Walker::start(const Vec3& eye) {
    auto& w = *impl;
    w.at = w.scale * btVector3(eye.x, eye.y, eye.z);
    const float drop = w.below(w.at);
    w.shownY = w.at.y();
    w.at.setY(w.at.y() - eyeMeters + bodyMeters / 2);
    // A path camera often runs lower than a person's eyes. Stand up there.
    if (drop >= 0 && drop < eyeMeters) w.at.setY(w.at.y() + eyeMeters - drop + skin);
    w.spare = w.rise = 0, w.drift.setZero();
    w.pendingStride.setZero();
    w.floats = w.flies || drop < 0;
    w.grounds = w.leap = false;
    w.going.setZero(), w.ran = 0;
    w.remember();
}

bool Walker::startAbove(const Vec3& eye, float ground) {
    setFloor(ground);
    fly(eye.y - ground > 30);
    start(eye);
    return impl->flies;
}

void Walker::jump() { impl->leap = true; }

bool Walker::step(double seconds, const Input& in, float azimuth, float elevation) {
    const Vec3 level{-std::sin(azimuth), 0, -std::cos(azimuth)};
    return step(seconds, in, {level, {level.x * std::cos(elevation), -std::sin(elevation), level.z * std::cos(elevation)},
                              {std::cos(azimuth), 0, -std::sin(azimuth)}, {0, 1, 0}});
}

bool Walker::step(double seconds, const Input& in, const Ways& ways) {
    auto& w = *impl;
    const auto way = [](const Vec3& v) { return btVector3(v.x, v.y, v.z); };
    const btVector3 level = way(ways.level), ahead = way(ways.ahead), side = way(ways.side), over = way(ways.over);
    const btVector3 before = w.at;
    const float shown = w.shownY;
    w.bounce = bounce;
    w.went.setZero();
    seconds = std::clamp(seconds, 0., longest);
    // Flight has no gravity to integrate. On foot keep the fixed physics
    // step and interpolate the view between the last two positions.
    const auto strideFor = [&](float dt) {
        const bool floating = w.flies || w.floats;
        btVector3 move = in.forward * level + in.right * side;
        if (floating) move = in.forward * ahead + in.right * side + in.up * over;
        if (move.length2() > 1) move.normalize();
        const float share = ease > 0 ? -std::expm1(-dt / ease) : 1;
        const btVector3 old = w.going - move;
        const float change = w.ran - float(in.run);
        w.going -= old * share, w.ran -= change * share;
        if ((move - w.going).length2() < 1e-6f) w.going = move;
        const float extra = runSpeed - walkSpeed;
        btVector3 travel = w.going * (dt * (walkSpeed + extra * w.ran));
        if (ease > 0) {
            // Integrate direction times speed over the frame. Each has a
            // decaying term, so their product also decays at twice the rate.
            const float speed = in.run ? runSpeed : walkSpeed;
            const float decay = ease * share;
            travel = move * (dt * speed) + (old * speed + move * (change * extra)) * decay
                     + old * (change * extra * decay * (1 - .5f * share));
        }
        return travel * (pace * (floating ? haste : 1));
    };
    const auto advance = [&](float dt, const btVector3& stride) {
        w.remember();
        const float lift = w.shownY - w.eyeY();
        if (clear && w.flies) {
            w.floats = true;
            w.grounds = false;
            if (w.instances.empty() && w.solids.empty()) w.went = stride;
            else w.at = w.slide(w.at, stride, false, &w.went);
        } else w.advance(stride, in.jump || w.leap);
        w.leap = false;
        // Ease over a step, but never lag behind a climb in flight.
        w.shownY = w.eyeY() + (w.flies ? lift : w.shownY - w.eyeY()) * std::exp(-18 * dt);
        if (std::abs(w.shownY - w.eyeY()) < 1e-3f) w.shownY = w.eyeY();
    };
    if (w.flies) {
        if (seconds > 0) advance(float(seconds), strideFor(float(seconds)));
        w.remember();
    } else {
        // A tap may begin and end inside a tick. Accumulate the actual
        // stride across key changes, keeping collision and gravity at 120 Hz.
        while (seconds >= tick - w.spare) {
            const double part = tick - w.spare;
            seconds -= part;
            w.pendingStride += strideFor(float(part));
            advance(tick, w.pendingStride);
            w.pendingStride.setZero();
            w.spare = 0;
        }
        if (seconds > 0) {
            w.spare += seconds;
            w.pendingStride += strideFor(float(seconds));
        }
    }
    return in.forward || in.right || in.jump || w.leap || w.pendingStride.length2() > 0 || w.drift.length2() > 0 || w.going.length2() > 0 || (w.floats && in.up) || !(w.floats || w.grounds) ||
           (w.at - before).length2() > 1e-8f || w.shownY != shown || w.shownY != w.lastY || (w.at - w.lastAt).length2() > 1e-8f;
}

Vec3 Walker::eye() const {
    const auto& w = *impl;
    const float part = float(w.spare / tick);
    const auto p = w.lastAt.lerp(w.at, part) / w.scale;
    return {p.x(), (w.lastY + (w.shownY - w.lastY) * part) / w.scale, p.z()};
}
Vec3 Walker::went() const {
    const auto p = impl->went / impl->scale;
    return {p.x(), p.y(), p.z()};
}
void Walker::shift(const Vec3& eye) {
    auto& w = *impl;
    if (!w.flies) {
        const auto now = this->eye();
        const btVector3 by = w.scale * btVector3(eye.x - now.x, eye.y - now.y, eye.z - now.z);
        w.at += by, w.lastAt += by;
        w.shownY += by.y(), w.lastY += by.y();
        return;
    }
    const btVector3 to = w.scale * btVector3(eye.x, eye.y, eye.z);
    // The eyes may still ease over a step. Far out a float has no digits left for that.
    const float lag = std::abs(w.shownY) < 1e5f ? w.shownY - w.eyeY() : 0;
    w.at = {to.x(), to.y() - lag - eyeMeters + skin + bodyMeters / 2, to.z()};
    w.shownY = to.y();
    w.remember();
}
void Walker::reframeFlight(const FlightAxes& before, const FlightAxes& after) {
    auto& w = *impl;
    if (!w.flies || w.going.isZero()) return;
    const auto v = [](const Vec3& p) { return btVector3(p.x,p.y,p.z); };
    w.going = v(after.right) * w.going.dot(v(before.right))
            + v(after.up) * w.going.dot(v(before.up))
            + v(after.forward) * w.going.dot(v(before.forward));
}
void Walker::fly(bool on) {
    if (impl->flies == on) return;
    impl->flies = on;
    impl->spare = 0;
    impl->pendingStride.setZero();
    impl->remember();
}
bool Walker::grounded() const { return impl->grounds; }
bool Walker::floating() const { return impl->floats; }
