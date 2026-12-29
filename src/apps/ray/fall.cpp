#include "fall.h"
#include "jolt_contact.h"
#include "workers.h"
#include <stdexcept>
#include <Jolt/Core/Factory.h>
#include <Jolt/Core/JobSystemSingleThreaded.h>
#include <Jolt/Core/JobSystemThreadPool.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Collision/BroadPhase/BroadPhaseLayer.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/ContactListener.h>
#include <Jolt/Physics/Collision/ObjectLayer.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/ConvexHullShape.h>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/Shape/StaticCompoundShape.h>
#include <Jolt/RegisterTypes.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <limits>
#include <cstdio>
#include <future>
#include <unordered_map>

namespace {
using Vec = Solids::Vec;
using parametric::Quat;
constexpr double tick = 1. / 120;
constexpr double ahead = .25; // s, for which a body wants its ground
constexpr uint64_t soon = 4;  // steps, for which it cannot do without

Vec operator+(const Vec& a, const Vec& b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
Vec operator-(const Vec& a, const Vec& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
Vec operator*(const Vec& a, double s) { return {a[0] * s, a[1] * s, a[2] * s}; }
double length(const Vec& a) { return std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]); }
JPH::Vec3 narrow(const Vec& a) { return {float(a[0]), float(a[1]), float(a[2])}; }
JPH::Vec3 narrow(const std::array<float, 3>& a) { return {a[0], a[1], a[2]}; }

constexpr JPH::ObjectLayer still = 0, moving = 1;
struct Layers : JPH::BroadPhaseLayerInterface {
    JPH::uint GetNumBroadPhaseLayers() const override { return 2; }
    JPH::BroadPhaseLayer GetBroadPhaseLayer(JPH::ObjectLayer layer) const override { return JPH::BroadPhaseLayer(JPH::uint8(layer)); }
#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
    const char* GetBroadPhaseLayerName(JPH::BroadPhaseLayer) const override { return "bodies"; }
#endif
};
struct Against : JPH::ObjectVsBroadPhaseLayerFilter {
    bool ShouldCollide(JPH::ObjectLayer a, JPH::BroadPhaseLayer b) const override { return a == moving || b == JPH::BroadPhaseLayer(JPH::uint8(moving)); }
};
struct Pairs : JPH::ObjectLayerPairFilter {
    bool ShouldCollide(JPH::ObjectLayer a, JPH::ObjectLayer b) const override { return a == moving || b == moving; }
};

// Jolt keeps its types and its allocator in one place for the whole program.
void prepare() {
    static const bool once = [] {
        JPH::RegisterDefaultAllocator();
        JPH::Factory::sInstance = new JPH::Factory();
        JPH::RegisterTypes();
        return true;
    }();
    (void)once;
}

// Which edges of each triangle, as bits, no other triangle of the piece shares.
std::vector<uint32_t> borders(const Solids::Piece& p) {
    struct Edge { std::array<float, 6> ends; uint32_t triangle, bit; };
    std::vector<Edge> edges;
    edges.reserve(p.corners.size());
    for (uint32_t i = 0; i < p.corners.size(); ++i) {
        const auto *a = &p.corners[i], *b = &p.corners[i % 3 == 2 ? i - 2 : i + 1];
        if (*b < *a) std::swap(a, b);
        edges.push_back({{(*a)[0], (*a)[1], (*a)[2], (*b)[0], (*b)[1], (*b)[2]}, i / 3, i % 3});
    }
    std::sort(edges.begin(), edges.end(), [](const auto& a, const auto& b) { return a.ends < b.ends; });
    std::vector<uint32_t> open(p.corners.size() / 3);
    for (size_t i = 0; i < edges.size(); ++i)
        if ((!i || edges[i].ends != edges[i - 1].ends) && (i + 1 == edges.size() || edges[i].ends != edges[i + 1].ends)) open[edges[i].triangle] |= 1u << edges[i].bit;
    return open;
}
// The next piece goes on where one ends, so its border is no obstacle. Jolt
// knows which edges are smooth within a mesh, but not from one to another, and
// takes the side of a triangle for a step. This turns such a contact upright.
struct Seams : JPH::CollideShapeCollector {
    JPH::CollideShapeCollector& next;
    const JPH::MeshShape& mesh;
    const float ball; // radius, or 0 for other shapes
    const JPH::Vec3 middle;
    Seams(JPH::CollideShapeCollector& next, const JPH::MeshShape& mesh, float ball, JPH::Vec3 middle) : JPH::CollideShapeCollector(next), next(next), mesh(mesh), ball(ball), middle(middle) {}
    void AddHit(const JPH::CollideShapeResult& hit) override {
        next.SetContext(GetContext());
        JPH::CollideShapeResult turned;
        next.AddHit(crosses(hit, turned) ? turned : hit);
        UpdateEarlyOutFraction(next.GetEarlyOutFraction());
    }
    bool crosses(const JPH::CollideShapeResult& hit, JPH::CollideShapeResult& turned) const {
        const uint32_t open = mesh.GetTriangleUserData(hit.mSubShapeID2);
        const auto& corner = hit.mShape2Face;
        if (!open || corner.size() != 3) return false;
        const JPH::Vec3 up = (corner[1] - corner[0]).Cross(corner[2] - corner[0]).Normalized();
        if (-up.Dot(hit.mPenetrationAxis.NormalizedOr(-up)) > .9998f) return false;
        for (int k = 0; k < 3; ++k) {
            if (!(open >> k & 1)) continue;
            const JPH::Vec3 along = (corner[(k + 1) % 3] - corner[k]).Normalized();
            if ((hit.mContactPointOn2 - corner[k]).Cross(along).LengthSq() > 1e-4f) continue;
            turned = hit;
            turned.mPenetrationAxis = -up;
            // A ball touches with its lowest point. Elsewhere its rotation would
            // count as speed into the ground.
            if (ball > 0) turned.mContactPointOn1 = middle - up * ball;
            turned.mContactPointOn2 = turned.mContactPointOn1 + up * hit.mPenetrationDepth;
            return true;
        }
        return false;
    }
};
void collide(const JPH::Body& a, const JPH::Body& b, JPH::Mat44Arg atA, JPH::Mat44Arg atB, JPH::CollideShapeSettings& settings, JPH::CollideShapeCollector& collector, const JPH::ShapeFilter& filter) {
    if (!b.IsStatic() || b.GetShape()->GetSubType() != JPH::EShapeSubType::Mesh) return JPH::PhysicsSystem::sDefaultSimCollideBodyVsBody(a, b, atA, atB, settings, collector, filter);
    const auto* shape = a.GetShape();
    Seams seams(collector, *static_cast<const JPH::MeshShape*>(b.GetShape()), shape->GetSubType() == JPH::EShapeSubType::Sphere ? static_cast<const JPH::SphereShape*>(shape)->GetRadius() : 0, atA.GetTranslation());
    JPH::PhysicsSystem::sDefaultSimCollideBodyVsBody(a, b, atA, atB, settings, seams, filter);
}

// What touched what in a step. Threads of the solver write here.
struct Contacts : JPH::ContactListener {
    struct Record {
        uint32_t a, b; // body numbers from 1, 0 for the ground. a is a body
        JPH::Vec3 normal; // out of b
        JPH::RVec3 at;
        float depth;
        bool fresh;
    };
    std::vector<Record> records;
    std::atomic<uint32_t> count{0};
    explicit Contacts(size_t most) : records(most) {}
    void write(const JPH::Body& a, const JPH::Body& b, const JPH::ContactManifold& m, bool fresh) {
        const uint32_t k = count.fetch_add(1, std::memory_order_relaxed);
        if (k >= records.size()) return;
        uint32_t i = uint32_t(a.GetUserData()), j = uint32_t(b.GetUserData());
        JPH::Vec3 normal = -m.mWorldSpaceNormal;
        if (!i) std::swap(i, j), normal = -normal;
        records[k] = {i, j, normal, m.GetWorldSpaceContactPointOn2(0), m.mPenetrationDepth, fresh};
    }
    void OnContactAdded(const JPH::Body& a, const JPH::Body& b, const JPH::ContactManifold& m, JPH::ContactSettings&) override { write(a, b, m, true); }
    void OnContactPersisted(const JPH::Body& a, const JPH::Body& b, const JPH::ContactManifold& m, JPH::ContactSettings&) override { write(a, b, m, false); }
};
} // namespace

struct Fall::Impl {
    Fall& own;
    std::shared_ptr<const Solids> solids;
    Layers layers;
    Against against;
    Pairs pairs;
    Contacts contacts;
    JPH::TempAllocatorImplWithMallocFallback scratch;
    std::unique_ptr<JPH::JobSystem> jobs;
    int workers = 0;
    JPH::PhysicsSystem world;
    // Positions are doubles, but Jolt sorts bodies into its tree by floats. So
    // they count from the first body, or on a planet all would seem to overlap.
    Vec base{};

    std::array<JPH::ShapeRefC, 4> shapes;
    std::array<double, 4> mass{8, 25, 6, 1}, bouncy{1, .7, .5, 1}, across{ball, box, .2, lamp};
    // Of those that are round, or 0.
    static double radius(Kind kind) { return kind == Kind::Ball ? ball : kind == Kind::Lamp ? lamp : 0; }
    struct Item {
        Kind kind;
        JPH::Body* body = nullptr;
        std::optional<float> submerged;
        std::optional<Solids::Fluid> fluid;
        std::optional<Drag> drag;
        double sigma = 0, kg = 0, across = 0;
        bool supported = false;
        JPH::Vec3 residual = JPH::Vec3::sZero();
        JPH::RVec3 before;  // one step ago
        JPH::Quat turned;
        JPH::Vec3 speed, pull; // at the start of the step, and gravity
        uint64_t stepped = 0; // the last step in which it was awake
        bool hangs = false; // there is no ground yet
        JPH::Vec3 kept, spin; // speeds meanwhile, since Jolt forgets those of a body that it does not have
        uint64_t due = 0;   // the step at which it looks for ground again
        uint64_t born = 0;  // counts the drops
        uint64_t since = 0; // the step at which it was dropped
        std::vector<Solids::Key> stands; // the ground that it keeps
    };
    std::vector<Item> items;
    std::vector<uint32_t> hanging;
    struct Made { JPH::ShapeRefC shape; bool mixed; };
    struct Ground {
        std::vector<JPH::BodyID> bodies;
        std::shared_ptr<const Solids::Piece> piece;
        std::future<std::vector<Made>> making; // beside the steps
        std::shared_ptr<char> wanted;          // as long as this is here
        bool laid = false;
        bool pendingPosts = false;
        uint32_t users = 0;
    };
    std::shared_ptr<Workers> crew = Workers::ground(); // makes shapes
    std::unordered_map<Solids::Key, Ground> ground;
    uint64_t drops = 0, now = 0;
    double spare = 0;
    std::vector<Touch> touched;
    std::vector<uint32_t> awake; // in this step
    std::vector<JPH::Vec3> support;

    static constexpr JPH::uint most = JPH::uint(std::max(size_t(4096), 16 * capacity));
    Impl(Fall& own, std::shared_ptr<const Solids> s, std::vector<std::array<float, 3>> corners) : own(own), solids(std::move(s)), contacts(most), scratch((prepare(), 4 << 20) + JPH::uint(most) * 1024) {
        world.Init(JPH::uint(capacity + std::min(size_t(65536), 24 * capacity)), 0, 2 * most, most, layers, against, pairs);
        world.SetGravity(JPH::Vec3::sZero()); // each body has its own
        contact::install(world);
        auto settings = world.GetPhysicsSettings();
        settings.mPenetrationSlop = .002f;
        world.SetPhysicsSettings(settings);
        world.SetContactListener(&contacts);
        world.SetSimCollideBodyVsBody(collide);

        shapes[0] = new JPH::SphereShape(float(ball));
        shapes[1] = new JPH::BoxShape(JPH::Vec3::sReplicate(float(box)), .01f);
        if (corners.empty()) corners = {{.4f, 0, 0}, {-.4f, 0, 0}, {0, .3f, 0}, {0, -.2f, .3f}, {0, -.2f, -.3f}};
        // The furthest points in 98 directions are as good as thousands.
        JPH::Array<JPH::Vec3> hull;
        for (int i = -2; i <= 2; ++i)
            for (int j = -2; j <= 2; ++j)
                for (int k = -2; k <= 2; ++k) {
                    if (std::max({std::abs(i), std::abs(j), std::abs(k)}) != 2) continue;
                    const auto far = [&](const auto& p) { return i * p[0] + j * p[1] + k * p[2]; };
                    hull.push_back(narrow(*std::max_element(corners.begin(), corners.end(), [&](const auto& a, const auto& b) { return far(a) < far(b); })));
                }
        const auto pot = JPH::ConvexHullShapeSettings(hull, .01f).Create();
        shapes[2] = pot.IsValid() ? pot.Get() : shapes[1];
        shapes[3] = new JPH::SphereShape(float(lamp));
    }
    ~Impl() { clear(); }
    JPH::BodyInterface& bodies() { return world.GetBodyInterfaceNoLock(); }
    JPH::RVec3 in(const Vec& at) const { const Vec d = at - base; return {d[0], d[1], d[2]}; }
    Vec out(const JPH::RVec3& at) const { return base + Vec{at.GetX(), at.GetY(), at.GetZ()}; }
    Vec place(const Item& i) const { return out(i.body->GetPosition()); }

    void clear() {
        for (auto& i : items) leave(i);
        items.clear(), hanging.clear(), touched.clear();
    }
    void leave(Item& i) {
        if (i.body) {
            if (!i.hangs) {
                // What rested on it or leaned against it has to wake up.
                auto around = i.body->GetWorldSpaceBounds();
                around.ExpandBy(JPH::Vec3::sReplicate(.05f));
                bodies().RemoveBody(i.body->GetID());
                bodies().ActivateBodiesInAABox(around, {}, {});
            }
            bodies().DestroyBody(i.body->GetID());
        }
        hanging.erase(std::remove(hanging.begin(), hanging.end(), uint32_t(&i - items.data())), hanging.end());
        for (const auto key : i.stands) release(key);
        i.stands.clear(), i.body = nullptr;
    }
    void release(Solids::Key key) {
        const auto it = ground.find(key);
        if (--it->second.users) return;
        for (const auto id : it->second.bodies) bodies().RemoveBody(id), bodies().DestroyBody(id);
        ground.erase(it);
    }
    size_t yields() const {
        size_t best = 0;
        double far = -1;
        for (size_t k = 0; own.unseen && k < items.size(); ++k) {
            if (items[k].hangs || items[k].body->IsActive()) continue;
            if (const double d = own.unseen(place(items[k])); d >= 0 && d > far) far = d, best = k;
        }
        if (far >= 0) return best;
        return size_t(std::min_element(items.begin(), items.end(), [](const auto& a, const auto& b) { return a.born < b.born; }) - items.begin());
    }

    static std::vector<Made> shape(const Solids::Piece& p, float bounce, bool postsOnly) {
        std::vector<Made> out;
        if (!postsOnly && !p.corners.empty()) {
            JPH::TriangleList triangles;
            triangles.reserve(p.corners.size() / 3);
            JPH::PhysicsMaterialList materials;
            const bool mixed = p.surface.size() == p.corners.size() / 3;
            // All of them behave alike so far.
            if (mixed) materials.resize(1u + *std::max_element(p.surface.begin(), p.surface.end()), contact::material({.8f, bounce, float(rolls)}));
            const auto corner = [&](size_t i) { return JPH::Float3(p.corners[i][0], p.corners[i][1], p.corners[i][2]); };
            const auto open = borders(p);
            for (size_t i = 0; i + 2 < p.corners.size(); i += 3) triangles.emplace_back(corner(i), corner(i + 1), corner(i + 2), mixed ? p.surface[i / 3] : 0u, open[i / 3]);
            JPH::MeshShapeSettings settings(std::move(triangles), std::move(materials));
            settings.mPerTriangleUserData = true;
            if (const auto made = settings.Create(); made.IsValid()) out.push_back({made.Get(), mixed});
        }
        if (p.posts.empty()) return out;
        JPH::StaticCompoundShapeSettings all;
        for (const auto& post : p.posts) {
            const JPH::Vec3 foot = narrow(post.foot), top = narrow(post.top), along = top - foot;
            all.AddShape((foot + top) / 2, JPH::Quat::sFromTo(JPH::Vec3::sAxisY(), along.Normalized()), new JPH::CapsuleShape(along.Length() / 2, post.radius));
        }
        if (const auto made = all.Create(); made.IsValid()) out.push_back({made.Get(), false});
        return out;
    }
    // Whether a piece is in place. Its shape takes .3 ms, so a thread makes it,
    // unless somebody waits.
    bool lay(Ground& g, Solids::Key key, double far) {
        // Keep colliding with the terrain while adding late posts. Never
        // rebuild the same triangle mesh twice or wait for the provider.
        if (g.laid && !g.pendingPosts) return true;
        if (g.laid && !g.piece) {
            auto next = solids->piece(key, false, far);
            if (!next || next->pendingPosts) return true;
            if (next->posts.empty()) {
                g.pendingPosts = false;
                return true;
            }
            g.piece = std::move(next);
        }
        if (!g.piece && !(g.piece = solids->piece(key, own.wait, far))) return false;
        if (!g.making.valid()) {
            auto task = std::make_shared<std::packaged_task<std::vector<Made>()>>([piece = g.piece, bounce = float(own.bounce), postsOnly = g.laid] { return shape(*piece, bounce, postsOnly); });
            g.making = task->get_future(), g.wanted = std::make_shared<char>();
            if (own.wait) (*task)();
            else crew->add(far, [task, wanted = std::weak_ptr<char>(g.wanted)] { if (!wanted.expired()) (*task)(); });
        }
        if (!own.wait && g.making.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return g.laid;
        for (const auto& made : g.making.get()) {
            JPH::BodyCreationSettings s(made.shape, in(g.piece->origin), JPH::Quat::sIdentity(), JPH::EMotionType::Static, still);
            s.mFriction = .8f, s.mRestitution = float(own.bounce);
            // Contacts of different surfaces must not become one.
            s.mUseManifoldReduction = !made.mixed;
            if (auto* body = bodies().CreateBody(s)) bodies().AddBody(body->GetID(), JPH::EActivation::DontActivate), g.bodies.push_back(body->GetID());
        }
        g.pendingPosts = g.piece->pendingPosts;
        g.piece = nullptr;
        return g.laid = true;
    }
    std::vector<Solids::Key> keys, urgent;
    // Brings the ground that a body can reach before it looks again.
    void look(uint32_t number) {
        auto& i = items[number];
        const auto v = i.hangs ? i.kept : i.body->GetLinearVelocity();
        const Vec at = place(i), next = at + Vec{v.GetX(), v.GetY(), v.GetZ()} * (ahead / 2);
        const double radius = i.across, speed = v.Length();
        keys.clear();
        solids->near(next, 2 * radius + 1 + speed * ahead / 2 + 5 * ahead * ahead, radius, keys);
        bool all = true, enough = true;
        const double far = length(at - own.viewer);
        for (const auto key : keys) {
            auto& g = ground[key];
            ++g.users;
            all &= lay(g, key, far);
        }
        if (!all) {
            // It goes on as long as what is missing is out of reach.
            constexpr double time = 2 * soon * tick;
            urgent.clear();
            solids->near(at, 2 * radius + .1 + speed * time + 5 * time * time, radius, urgent);
            for (const auto key : urgent) {
                const auto it = ground.find(key);
                enough &= it != ground.end() && it->second.laid;
            }
        }
        i.stands.swap(keys);
        for (const auto key : keys) release(key);
        if (enough && i.hangs) {
            bodies().AddBody(i.body->GetID(), JPH::EActivation::Activate);
            i.body->SetLinearVelocity(i.kept), i.body->SetAngularVelocity(i.spin);
            hanging.erase(std::find(hanging.begin(), hanging.end(), number));
        } else if (!enough && !i.hangs) {
            i.kept = v, i.spin = i.body->GetAngularVelocity();
            bodies().RemoveBody(i.body->GetID());
            hanging.push_back(number);
        }
        i.hangs = !enough;
        i.pull = narrow(solids->gravity(at));
        // Not all at once, when many were dropped together.
        constexpr uint64_t wait = uint64_t(ahead / tick);
        i.due = now + (all ? wait / 2 + number % (wait / 2) : soon);
    }

    // Use the known motion of the interface only while it intersects
    // the hull. Through the centre of mass this one-axis impulse cannot
    // impart spin. Its bound prevents crossing the interface velocity.
    void surfaceDrag(Item& i, const Solids::Fluid& fluid, JPH::Vec3 normal) {
        if (!fluid.wave || !fluid.wave->motion || *i.submerged >= 1.f) return;
        const auto& motion = *fluid.wave->motion;
        if (!(motion.clockRate > 0) || !std::isfinite(motion.clockRate) || !std::isfinite(motion.normalMps)) return;
        const double hull = i.speed.Dot(normal), relative = hull - motion.normalMps;
        // Footprint of the volume-equivalent sphere, weighted by immersion.
        const double area = 4. * M_PI * i.sigma * i.sigma * *i.submerged;
        const double magnitude = .5 * fluid.density * Drag::coefficient * area * relative * relative * tick;
        const double impulse = -std::copysign(std::min(magnitude,i.kg*std::abs(relative)),relative);
        if (!(std::abs(impulse) <= std::numeric_limits<float>::max())) return;
        i.body->AddImpulse(normal * float(impulse));
        i.drag = Drag{motion.normalMps,hull,area,float(impulse),motion.clockRate,tick};
    }

    void displace(Item& i, double kg) {
        i.submerged.reset();
        i.drag.reset();
        i.residual = i.pull;
        i.fluid = solids->fluid(place(i), i.sigma);
        if (i.fluid) i.fluid->hullCenter = out(i.body->GetCenterOfMassPosition());
        const auto& liquid = i.fluid;
        if (!liquid || !(liquid->density > 0) || !std::isfinite(liquid->density)) return;
        // Use the same convex shape and mass as contacts. Jolt accepts a
        // density ratio. Its buoyancy acts at the displaced volume's centre.
        float total, wet;
        JPH::Vec3 center;
        const auto normal = narrow(liquid->normal);
        const float length2 = normal.LengthSq();
        if (!(length2 > 0) || !std::isfinite(length2)) return;
        for (auto x : liquid->surface) if (!std::isfinite(x)) return;
        i.body->GetSubmergedVolume(in(liquid->surface), normal.Normalized(), total, wet, center);
        if (!(total > 0)) return;
        i.submerged = std::clamp(wet / total, 0.f, 1.f);
        if (!(wet > 0)) return;
        const float ratio = float(liquid->density * total / kg);
        if (!(ratio > 0) || !std::isfinite(ratio)) return;
        i.residual = i.pull * (1.f - ratio * wet / total);
        surfaceDrag(i, *liquid, normal.Normalized());
        // Keep Jolt's angular damping and buoyant torque. Use its legacy
        // still-fluid translation drag only when no surface drag was applied.
        i.body->ApplyBuoyancyImpulse(total, wet, center, ratio, i.drag ? 0.f : float(Drag::coefficient),
                                     .01f, JPH::Vec3::sZero(), i.pull, float(tick));
    }

    void step() {
        ++now;
        if (!hanging.empty())
            for (const auto k : std::vector<uint32_t>(hanging))
                if (now >= items[k].due) look(k);
        // Pulls bodies down as their place wants it, and notes where they are.
        awake.clear();
        const auto* ids = world.GetActiveBodiesUnsafe(JPH::EBodyType::RigidBody);
        const auto& found = world.GetBodyLockInterfaceNoLock();
        for (uint32_t k = 0; k < world.GetNumActiveBodies(JPH::EBodyType::RigidBody); ++k) awake.push_back(uint32_t(found.TryGetBody(ids[k])->GetUserData()) - 1);
        for (const auto k : awake) {
            auto& i = items[k];
            if (now >= i.due) look(k);
            i.before = i.body->GetPosition(), i.turned = i.body->GetRotation(), i.speed = i.body->GetLinearVelocity(), i.stepped = now;
            if (!i.hangs) {
                const auto kg = i.kg;
                displace(i, kg);
                // In weak gravity even free fall can fit within Jolt's sleep
                // tolerance. Wait for contact support or buoyant balance.
                if (!i.supported && i.submerged.value_or(0.f) < 1.f && i.speed.LengthSq() < .25f &&
                    i.residual.LengthSq() > .025f * .025f * i.pull.LengthSq())
                    i.body->ResetSleepTimer();
                // The instantaneous liquid impulse is not a collision.
                i.speed = i.body->GetLinearVelocity();
                i.body->AddForce(i.pull * float(kg));
            }
        }
        if (awake.empty()) return;
        if (const int want = std::clamp(own.threads, 1, 8) - 1; !jobs || want != workers) {
            workers = want;
            if (workers) jobs = std::make_unique<JPH::JobSystemThreadPool>(JPH::cMaxPhysicsJobs, JPH::cMaxPhysicsBarriers, workers);
            else jobs = std::make_unique<JPH::JobSystemSingleThreaded>(JPH::cMaxPhysicsJobs);
        }
        contacts.count = 0;
        const auto error = world.Update(float(tick), 1, &scratch, jobs.get());
        static bool told = false;
        if (error != JPH::EPhysicsUpdateError::None && !std::exchange(told, true)) fprintf(stderr, "Physics has no room for all contacts (%u). Some bodies pass through each other.\n", unsigned(error));
        settle();
    }
    // The impulse of all contacts of a body in this step.
    JPH::Vec3 pushed(const Item& i) const { return (i.body->GetLinearVelocity() - i.speed - i.pull * float(tick)) * float(i.kg); }
    void settle() {
        const uint32_t count = std::min(contacts.count.load(), uint32_t(contacts.records.size()));
        const auto first = contacts.records.begin(), last = first + count;
        support.resize(items.size());
        for (const auto k : awake) {
            support[k] = JPH::Vec3::sZero();
            items[k].supported = false;
        }
        bool fresh = false;
        for (auto r = first; r != last; ++r) {
            fresh |= r->fresh;
            if (!r->b) support[r->a - 1] += r->normal;
            // Speculative contacts across an open gap cannot carry weight.
            if (r->depth < -world.GetPhysicsSettings().mPenetrationSlop) continue;
            auto& a = items[r->a - 1];
            if (a.residual.Dot(r->normal) < 0) a.supported = true;
            if (r->b) {
                auto& b = items[r->b - 1];
                if (b.residual.Dot(r->normal) > 0) b.supported = true;
            }
        }
        // Grass and soil give way a little under a ball, which holds its
        // rotation back.
        for (const auto k : awake) {
            auto& i = items[k];
            if (!i.body->IsActive()) i.before = i.body->GetPosition(), i.turned = i.body->GetRotation();
            const float n = support[k].Length();
            const double round = radius(i.kind);
            if (round == 0 || n == 0 || i.hangs) continue;
            const double push = pushed(i).Dot(support[k] / n), fast = i.body->GetAngularVelocity().Length(), inertia = .4 * i.kg * round * round;
            if (push > 0 && fast > 0) i.body->SetAngularVelocity(i.body->GetAngularVelocity() * float(1 - std::min(1., rolls * round * push / (inertia * fast))));
        }
        if (!fresh) return;
        // In an order that does not depend on threads.
        std::vector<Contacts::Record> added;
        std::copy_if(first, last, std::back_inserter(added), [](const auto& r) { return r.fresh; });
        std::sort(added.begin(), added.end(), [](const auto& p, const auto& q) { return std::pair(p.a, p.b) < std::pair(q.a, q.b); });
        for (size_t k = 0; k < added.size() && touched.size() < 1024;) {
            const auto& r = added[k];
            double hard = 0;
            const auto& a = items[r.a - 1];
            for (; k < added.size() && added[k].a == r.a && added[k].b == r.b; ++k)
                if (a.stepped == now) hard = std::max(hard, double(pushed(a).Dot(added[k].normal)));
            // Nothing but its own weight for a step is no touch.
            if (hard > 30 * tick * a.kg) touched.push_back({r.a - 1, r.b ? r.b - 1 : Fall::ground, out(r.at), hard});
        }
    }
};

Fall::Fall(std::shared_ptr<const Solids> solids, std::vector<std::array<float, 3>> corners) : impl(std::make_unique<Impl>(*this, std::move(solids), std::move(corners))) {}
Fall::~Fall() = default;
void Fall::clear() { impl->clear(); }
size_t Fall::count() const { return impl->items.size(); }

bool Fall::full(Kind kind) const {
    const auto& all = impl->items;
    return all.size() == capacity || (kind == Kind::Lamp && size_t(std::count_if(all.begin(), all.end(), [](const auto& i) { return i.kind == Kind::Lamp; })) >= mostLamps);
}

size_t Fall::drop(Kind kind, const Vec& at, const Vec& velocity, const Vec& spin) {
    return insert(kind, at, velocity, spin, nullptr);
}

size_t Fall::release(const parametric::SolidBox& shape, const Vec& at) {
    if (!shape.valid()) throw std::invalid_argument("Invalid local solid dimensions or density");
    return insert(Kind::Box, at, {}, {}, &shape);
}

size_t Fall::insert(Kind kind, const Vec& at, const Vec& velocity, const Vec& spin, const parametric::SolidBox* supplied) {
    auto& f = *impl;
    size_t number = f.items.size();
    if (!number) f.base = at;
    if (kind == Kind::Lamp && size_t(std::count_if(f.items.begin(), f.items.end(), [](const auto& i) { return i.kind == Kind::Lamp; })) >= mostLamps) {
        number = f.items.size();
        for (size_t k = 0; k < f.items.size(); ++k)
            if (f.items[k].kind == Kind::Lamp && (number == f.items.size() || f.items[k].born < f.items[number].born)) number = k;
        f.leave(f.items[number]);
    } else if (number == capacity) number = f.yields(), f.leave(f.items[number]);
    else f.items.emplace_back();
    auto& i = f.items[number];
    i.submerged.reset();
    i.supported = false;
    i.kind = kind, i.born = ++f.drops, i.since = f.now;
    // It stands up straight at first.
    const Vec g = f.solids->gravity(at);
    const auto turn = length(g) > 0 ? JPH::Quat::sFromTo(JPH::Vec3::sAxisY(), -narrow(g).Normalized()) : JPH::Quat::sIdentity();
    JPH::ShapeRefC shape = f.shapes[size_t(kind)];
    i.kg = f.mass[size_t(kind)];
    i.across = f.across[size_t(kind)];
    if (supplied) {
        const auto& h = supplied->half;
        shape = new JPH::BoxShape(narrow(h), .01f);
        i.kg = float(supplied->density * shape->GetVolume());
        i.across = *std::max_element(h.begin(),h.end());
    }
    JPH::BodyCreationSettings s(shape, f.in(at), turn, JPH::EMotionType::Dynamic, moving);
    s.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia, s.mMassPropertiesOverride.mMass = float(i.kg);
    s.mFriction = .8f, s.mRestitution = float(f.bouncy[size_t(kind)]);
    const bool round = f.radius(kind) > 0;
    s.mLinearDamping = round ? 0 : .01f, s.mAngularDamping = round ? 0 : .05f;
    s.mMaxLinearVelocity = 5000, s.mMaxAngularVelocity = 2000;
    s.mMotionQuality = JPH::EMotionQuality::LinearCast;
    s.mEnhancedInternalEdgeRemoval = true;
    s.mUserData = number + 1;
    i.body = f.bodies().CreateBody(s);
    i.fluid.reset();
    i.drag.reset();
    // Match the per-axis variance of a disk with the radius of a sphere
    // enclosing the same volume. This approximation ignores orientation.
    i.sigma = .5 * std::cbrt(i.body->GetShape()->GetVolume() * (3. / (4. * M_PI)));
    i.before = i.body->GetPosition(), i.turned = i.body->GetRotation();
    i.kept = narrow(velocity), i.spin = narrow(spin);
    i.hangs = true, i.due = 0;
    f.hanging.push_back(uint32_t(number));
    return number;
}

bool Fall::running() const { return !impl->hanging.empty() || impl->world.GetNumActiveBodies(JPH::EBodyType::RigidBody); }

const std::optional<Solids::Fluid>& Fall::fluid(size_t number) const {
    return impl->items.at(number).fluid;
}

const std::optional<Fall::Drag>& Fall::drag(size_t number) const {
    return impl->items.at(number).drag;
}

void Fall::wakeSurface(std::optional<bool> local) {
    for (auto& i : impl->items)
        if (!i.hangs && !i.body->IsActive() && i.fluid && i.fluid->wave &&
            (!local || *local == (i.fluid->localIndex >= 0)) &&
            i.submerged && *i.submerged > 0 && *i.submerged < 1)
            impl->bodies().ActivateBody(i.body->GetID());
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
    const float part = float(impl->spare / tick);
    const auto at = i.before + (i.body->GetPosition() - i.before) * part;
    const auto q = i.turned.SLERP(i.body->GetRotation(), part);
    const auto v = i.hangs ? i.kept : i.body->GetLinearVelocity();
    return {i.kind, impl->out(at), Quat{q.GetX(), q.GetY(), q.GetZ(), q.GetW()}, {v.GetX(), v.GetY(), v.GetZ()}, !i.hangs && !i.body->IsActive(), double(impl->now - i.since) * tick, i.born, i.submerged,
            i.kg, i.body->GetShape()->GetVolume()};
}

std::vector<Fall::Touch> Fall::touches() {
    auto out = std::move(impl->touched);
    impl->touched.clear();
    std::sort(out.begin(), out.end(), [](const Touch& a, const Touch& b) { return a.hard > b.hard; });
    return out;
}
