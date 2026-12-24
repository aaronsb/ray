#include "fall.h"
#include <BulletCollision/CollisionDispatch/btInternalEdgeUtility.h>
#include <btBulletDynamicsCommon.h>
#include <algorithm>
#include <cmath>
#include <map>

namespace {
using Vec = Solids::Vec;
using parametric::Quat;
constexpr double tick = 1. / 120;
constexpr double joins = 700, leaves = 1500; // meters from the middle of a lot, for a new body and for one that has moved away
constexpr int bodyGroup = 1 << 8;

Vec operator+(const Vec& a, const Vec& b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
Vec operator-(const Vec& a, const Vec& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
Vec operator*(const Vec& a, double s) { return {a[0] * s, a[1] * s, a[2] * s}; }
double dot(const Vec& a, const Vec& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
double length(const Vec& a) { return std::sqrt(dot(a, a)); }

// What moves over the edge between two triangles of level ground must not feel
// it. Bullet corrects the normal of such a contact. A ball also needs the point
// moved to where its surface has that normal: at the old point, its rotation
// goes into the ground, and the ball would bounce.
bool smoothEdge(btManifoldPoint& p, const btCollisionObjectWrapper* a, int, int, const btCollisionObjectWrapper* b, int part, int index) {
    if (b->getCollisionShape()->getShapeType() != TRIANGLE_SHAPE_PROXYTYPE) return true;
    const btVector3 before = p.m_normalWorldOnB, touched = p.m_positionWorldOnB;
    btAdjustInternalEdgeContacts(p, b, a, part, index);
    const btVector3& n = p.m_normalWorldOnB;
    if (a->getCollisionShape()->getShapeType() != SPHERE_SHAPE_PROXYTYPE || n.dot(before) > .99999f) return true;
    const btVector3 at = a->getWorldTransform().getOrigin() - n * static_cast<const btSphereShape*>(a->getCollisionShape())->getRadius();
    p.m_distance1 = n.dot(at - touched);
    p.m_positionWorldOnA = at, p.m_positionWorldOnB = at - n * p.m_distance1;
    p.m_localPointA = a->getWorldTransform().invXform(at), p.m_localPointB = b->getWorldTransform().invXform(p.m_positionWorldOnB);
    return true;
}

// The axes of the world as Bullet has them, moved to a place.
struct Lot {
    Vec middle{};
    btVector3 in(const Vec& world) const { const Vec d = world - middle; return {btScalar(d[0]), btScalar(d[1]), btScalar(d[2])}; }
    Vec out(const btVector3& at) const { return middle + Vec{at.x(), at.y(), at.z()}; }

    btDefaultCollisionConfiguration config;
    btCollisionDispatcher dispatcher{&config};
    btDbvtBroadphase broadphase;
    btSequentialImpulseConstraintSolver solver;
    btDiscreteDynamicsWorld world{&dispatcher, &broadphase, &solver, &config};

    // A piece of what is solid, as long as a body is near it.
    struct Ground {
        std::shared_ptr<const Solids::Piece> piece;
        std::unique_ptr<btTriangleIndexVertexArray> mesh;
        std::vector<int> index;
        std::unique_ptr<btTriangleInfoMap> edges;
        std::vector<std::unique_ptr<btCollisionShape>> shapes;
        std::vector<std::unique_ptr<btRigidBody>> objects;
        uint64_t used = 0;
    };
    std::map<Solids::Key, Ground> ground;
    explicit Lot(const Vec& at) : middle(at) {
        world.getSolverInfo().m_restitutionVelocityThreshold = .25f;
        // To push a body out of the ground must not make it any faster.
        world.getSolverInfo().m_splitImpulse = true, world.getSolverInfo().m_splitImpulsePenetrationThreshold = 0;
        world.setGravity({0, 0, 0}); // each body has its own
        world.setForceUpdateAllAabbs(false);
    }
    void drop(Ground& g) { for (auto& o : g.objects) world.removeRigidBody(o.get()); }
    ~Lot() { for (auto& [key, g] : ground) drop(g); }

    void lay(Ground& g, double bounce) {
        const auto& p = *g.piece;
        const btTransform at(btQuaternion::getIdentity(), in(p.origin));
        const auto add = [&](btCollisionShape* shape, const btTransform& pose) {
            g.shapes.emplace_back(shape);
            auto object = std::make_unique<btRigidBody>(0, nullptr, shape);
            object->setWorldTransform(pose);
            object->setFriction(.8f), object->setRestitution(btScalar(bounce));
            world.addRigidBody(object.get(), btBroadphaseProxy::StaticFilter, bodyGroup);
            g.objects.push_back(std::move(object));
            return g.objects.back().get();
        };
        if (!p.corners.empty()) {
            g.index.resize(p.corners.size());
            for (size_t i = 0; i < g.index.size(); ++i) g.index[i] = int(i);
            g.mesh = std::make_unique<btTriangleIndexVertexArray>(int(p.corners.size() / 3), g.index.data(), int(3 * sizeof(int)), int(p.corners.size()),
                                                                  const_cast<btScalar*>(p.corners[0].data()), int(sizeof(p.corners[0])));
            auto* shape = new btBvhTriangleMeshShape(g.mesh.get(), true);
            shape->setMargin(.01f);
            g.edges = std::make_unique<btTriangleInfoMap>();
            btGenerateInternalEdgeInfo(shape, g.edges.get());
            auto* object = add(shape, at);
            object->setCollisionFlags(object->getCollisionFlags() | btCollisionObject::CF_CUSTOM_MATERIAL_CALLBACK);
        }
        for (const auto& post : p.posts) {
            const btVector3 foot(post.foot[0], post.foot[1], post.foot[2]), top(post.top[0], post.top[1], post.top[2]), along = top - foot;
            const btTransform pose(shortestArcQuat(btVector3(0, 1, 0), along.normalized()), (foot + top) / 2);
            add(new btCapsuleShape(post.radius, along.length()), at * pose);
        }
    }
};
} // namespace

struct Fall::Impl {
    Fall& own;
    std::shared_ptr<const Solids> solids;
    std::array<std::unique_ptr<btCollisionShape>, 3> shapes;
    std::array<double, 3> mass, bouncy{1, .7, .5}, across;
    struct Item {
        Kind kind;
        Lot* lot = nullptr;
        std::unique_ptr<btRigidBody> body;
        btTransform before; // one step ago
        bool hangs = false; // there is no ground yet
        uint64_t due = 0;   // the step at which it looks for ground again
        uint64_t born = 0;  // counts the drops
    };
    std::vector<Item> items;
    uint64_t drops = 0;
    std::vector<std::unique_ptr<Lot>> lots;
    uint64_t now = 0;
    double spare = 0;
    std::vector<Touch> touched;

    Impl(Fall& own, std::shared_ptr<const Solids> s, std::vector<std::array<float, 3>> corners) : own(own), solids(std::move(s)) {
        gContactAddedCallback = smoothEdge;
        shapes[0] = std::make_unique<btSphereShape>(btScalar(ball));
        shapes[1] = std::make_unique<btBoxShape>(btVector3(btScalar(box), btScalar(box), btScalar(box)));
        auto pot = std::make_unique<btConvexHullShape>();
        if (corners.empty()) corners = {{.4f, 0, 0}, {-.4f, 0, 0}, {0, .3f, 0}, {0, -.2f, .3f}, {0, -.2f, -.3f}};
        // The furthest points in 98 directions are as good as thousands.
        for (int i = -2; i <= 2; ++i)
            for (int j = -2; j <= 2; ++j)
                for (int k = -2; k <= 2; ++k) {
                    if (std::max({std::abs(i), std::abs(j), std::abs(k)}) != 2) continue;
                    const auto far = [&](const auto& p) { return i * p[0] + j * p[1] + k * p[2]; };
                    const auto& p = *std::max_element(corners.begin(), corners.end(), [&](const auto& a, const auto& b) { return far(a) < far(b); });
                    pot->addPoint({p[0], p[1], p[2]}, false);
                }
        pot->optimizeConvexHull();
        pot->setMargin(.01f);
        pot->recalcLocalAabb();
        shapes[2] = std::move(pot);
        mass = {8, 25, 6}, across = {ball, box, .2};
    }
    ~Impl() { clear(); }
    void clear() {
        for (auto& i : items) leave(i);
        items.clear(), lots.clear(), touched.clear();
    }
    void leave(Item& i) {
        if (i.lot && !i.hangs) i.lot->world.removeRigidBody(i.body.get());
        i.lot = nullptr;
    }
    size_t yields() const {
        size_t best = 0;
        double far = -1;
        for (size_t k = 0; own.unseen && k < items.size(); ++k) {
            if (items[k].hangs || items[k].body->isActive()) continue;
            if (const double d = own.unseen(place(items[k])); d >= 0 && d > far) far = d, best = k;
        }
        if (far >= 0) return best;
        return size_t(std::min_element(items.begin(), items.end(), [](const auto& a, const auto& b) { return a.born < b.born; }) - items.begin());
    }
    Vec place(const Item& i) const { return i.lot->out(i.body->getWorldTransform().getOrigin()); }

    // Puts a body into the nearest lot, or a new one.
    void settle(Item& i, const Vec& at, btTransform pose) {
        leave(i);
        for (auto& l : lots)
            if (length(at - l->middle) < joins && (!i.lot || length(at - l->middle) < length(at - i.lot->middle))) i.lot = l.get();
        if (!i.lot) lots.push_back(std::make_unique<Lot>(at)), i.lot = lots.back().get();
        pose.setOrigin(i.lot->in(at));
        i.body->setWorldTransform(pose), i.body->setInterpolationWorldTransform(pose);
        i.before = pose;
        i.hangs = true, i.due = 0;
    }
    // Pulls a body down as its place wants it.
    void pull(Item& i) {
        const Vec g = solids->gravity(place(i));
        i.body->setGravity({btScalar(g[0]), btScalar(g[1]), btScalar(g[2])});
    }
    std::vector<Solids::Key> keys;
    // Brings the ground that a body can reach before it looks again.
    void look(Item& i) {
        const auto& v = i.body->getLinearVelocity();
        const double radius = across[size_t(i.kind)], speed = v.length(), ahead = .25;
        const Vec at = place(i), next = at + Vec{v.x(), v.y(), v.z()} * (ahead / 2);
        keys.clear();
        solids->near(next, 2 * radius + 1 + speed * ahead / 2 + 5 * ahead * ahead, radius, keys);
        bool all = true;
        for (const auto key : keys) {
            auto& g = i.lot->ground[key];
            g.used = now;
            if (g.piece) continue;
            if (!(g.piece = solids->piece(key, own.wait))) all = false;
            else i.lot->lay(g, own.bounce);
        }
        if (all && i.hangs) {
            i.lot->world.addRigidBody(i.body.get(), bodyGroup, btBroadphaseProxy::AllFilter);
            i.body->activate(true);
        } else if (!all && !i.hangs)
            i.lot->world.removeRigidBody(i.body.get());
        i.hangs = !all;
        if (all) pull(i);
        i.due = now + (all ? uint64_t(ahead / tick) : 4);
    }
    // Grass and soil give way a little under a ball, which holds its rotation
    // back. Bullet does this along two fixed axes, and the path of a ball would
    // bend toward one of them.
    void slow(Lot& lot) {
        for (int m = 0; m < lot.dispatcher.getNumManifolds(); ++m) {
            const auto& pair = *lot.dispatcher.getManifoldByIndexInternal(m);
            const int a = pair.getBody0()->getUserIndex(), b = pair.getBody1()->getUserIndex();
            if ((a < 0) == (b < 0)) continue; // between two bodies nothing gives way
            auto& i = items[size_t(std::max(a, b))];
            if (i.kind != Kind::Ball) continue;
            double push = 0;
            for (int k = 0; k < pair.getNumContacts(); ++k) push += pair.getContactPoint(k).getAppliedImpulse();
            const btVector3 turn = i.body->getAngularVelocity();
            const double fast = turn.length(), inertia = .4 * mass[0] * ball * ball;
            if (fast > 0) i.body->setAngularVelocity(turn * btScalar(1 - std::min(1., rolls * ball * push / (inertia * fast))));
        }
    }
    void note(Lot& lot) {
        for (int m = 0; m < lot.dispatcher.getNumManifolds(); ++m) {
            const auto& pair = *lot.dispatcher.getManifoldByIndexInternal(m);
            double hard = 0;
            const btManifoldPoint* where = nullptr;
            for (int k = 0; k < pair.getNumContacts(); ++k) {
                const auto& p = pair.getContactPoint(k);
                if (p.getLifeTime() <= 1 && p.getAppliedImpulse() > hard) hard = p.getAppliedImpulse(), where = &p;
            }
            // Nothing but its own weight for a step is no touch.
            if (!where || touched.size() >= 1024) continue;
            const auto number = [](const btCollisionObject* o) { return o->getUserIndex() < 0 ? ground : size_t(o->getUserIndex()); };
            size_t a = number(pair.getBody0()), b = number(pair.getBody1());
            if (a == ground) std::swap(a, b);
            if (a != ground && hard > 30 * tick * mass[size_t(items[a].kind)]) touched.push_back({a, b, lot.out(where->getPositionWorldOnB()), hard});
        }
    }
    void step() {
        ++now;
        for (auto& i : items) {
            const bool awake = i.hangs || i.body->isActive();
            if (awake && !i.hangs && length(place(i) - i.lot->middle) > leaves) {
                settle(i, place(i), i.body->getWorldTransform());
                look(i); // or it would stand still for a step
            }
            if ((awake && now >= i.due) || now % 512 == 0) look(i);
            i.before = i.body->getWorldTransform();
        }
        for (auto& l : lots) {
            bool awake = false;
            for (auto& i : items) awake |= i.lot == l.get() && !i.hangs && i.body->isActive();
            if (!awake) continue;
            l->world.stepSimulation(btScalar(tick), 0);
            slow(*l), note(*l);
        }
        if (now % 512) return;
        for (auto& l : lots)
            for (auto it = l->ground.begin(); it != l->ground.end();)
                if (it->second.used != now) l->drop(it->second), it = l->ground.erase(it);
                else ++it;
        lots.erase(std::remove_if(lots.begin(), lots.end(), [&](auto& l) { return std::none_of(items.begin(), items.end(), [&](auto& i) { return i.lot == l.get(); }); }), lots.end());
    }
};

Fall::Fall(std::shared_ptr<const Solids> solids, std::vector<std::array<float, 3>> corners) : impl(std::make_unique<Impl>(*this, std::move(solids), std::move(corners))) {}
Fall::~Fall() = default;
void Fall::clear() { impl->clear(); }
size_t Fall::count() const { return impl->items.size(); }

size_t Fall::drop(Kind kind, const Vec& at, const Vec& velocity, const Vec& spin) {
    auto& f = *impl;
    size_t number = f.items.size();
    if (number == capacity) number = f.yields(), f.leave(f.items[number]);
    else f.items.emplace_back();
    auto& i = f.items[number];
    i.kind = kind, i.born = ++f.drops;
    auto* shape = f.shapes[size_t(kind)].get();
    btVector3 inertia;
    shape->calculateLocalInertia(btScalar(f.mass[size_t(kind)]), inertia);
    i.body = std::make_unique<btRigidBody>(btScalar(f.mass[size_t(kind)]), nullptr, shape, inertia);
    auto& b = *i.body;
    b.setUserIndex(int(number));
    b.setFriction(.8f), b.setRestitution(btScalar(f.bouncy[size_t(kind)]));
    if (kind != Kind::Ball) b.setDamping(.01f, .05f);
    b.setCcdMotionThreshold(btScalar(.5 * f.across[size_t(kind)])), b.setCcdSweptSphereRadius(btScalar(.5 * f.across[size_t(kind)]));
    b.setSleepingThresholds(.05f, .25f); // m/s and 1/s, where a ball that rolls at the one turns at .2
    b.setFlags(b.getFlags() | BT_DISABLE_WORLD_GRAVITY);
    f.settle(i, at, btTransform::getIdentity());
    // It stands up straight at first.
    const Vec g = f.solids->gravity(at);
    btTransform pose = b.getWorldTransform();
    if (length(g) > 0) pose.setRotation(shortestArcQuat(btVector3(0, 1, 0), btVector3(btScalar(-g[0]), btScalar(-g[1]), btScalar(-g[2])).normalized()));
    b.setWorldTransform(pose), b.setInterpolationWorldTransform(pose), i.before = pose;
    b.setLinearVelocity({btScalar(velocity[0]), btScalar(velocity[1]), btScalar(velocity[2])});
    b.setAngularVelocity({btScalar(spin[0]), btScalar(spin[1]), btScalar(spin[2])});
    return number;
}

bool Fall::running() const {
    return std::any_of(impl->items.begin(), impl->items.end(), [](const auto& i) { return i.hangs || i.body->isActive(); });
}

bool Fall::advance(double seconds) {
    if (!running()) return impl->spare = 0, false;
    // A long pause does not turn into a long fall.
    impl->spare += std::clamp(seconds, 0., .1);
    while (impl->spare >= tick) impl->spare -= tick, impl->step();
    return true;
}

Fall::Body Fall::body(size_t number) const {
    const auto& i = impl->items.at(number);
    const auto& now = i.body->getWorldTransform();
    const btScalar part = btScalar(impl->spare / tick);
    const auto at = i.before.getOrigin().lerp(now.getOrigin(), part);
    const auto q = i.before.getRotation().slerp(now.getRotation(), part);
    const auto& v = i.body->getLinearVelocity();
    return {i.kind, i.lot->out(at), Quat{q.x(), q.y(), q.z(), q.w()}, {v.x(), v.y(), v.z()}, !i.hangs && !i.body->isActive()};
}

std::vector<Fall::Touch> Fall::touches() {
    auto out = std::move(impl->touched);
    impl->touched.clear();
    std::sort(out.begin(), out.end(), [](const Touch& a, const Touch& b) { return a.hard > b.hard; });
    return out;
}
