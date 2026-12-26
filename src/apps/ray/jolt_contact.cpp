#include "jolt_contact.h"
#include <algorithm>

namespace contact {
using namespace JPH;
class SurfaceMaterial final : public PhysicsMaterial {
    JPH_DECLARE_RTTI_VIRTUAL(, SurfaceMaterial)
  public:
    SurfaceMaterial() = default;
    explicit SurfaceMaterial(Surface s) : surface(s) {}
    Surface surface{};
};
JPH_IMPLEMENT_RTTI_VIRTUAL(SurfaceMaterial){JPH_ADD_BASE_CLASS(SurfaceMaterial, PhysicsMaterial)}

PhysicsMaterialRefC material(Surface s) {
    return new SurfaceMaterial(s);
}

Surface at(const Body &body, const SubShapeID &part) {
    const auto *m = body.GetShape()->GetMaterial(part);
    if (m && m != PhysicsMaterial::sDefault.GetPtr())
        if (auto *local = DynamicCast<SurfaceMaterial>(m))
            return local->surface;
    return {body.GetFriction(), body.GetRestitution(), 0};
}

void install(PhysicsSystem &world) {
    // Preserve Fall's combination rules for ordinary bodies and untagged ground too.
    world.SetCombineFriction([](const Body &a, const SubShapeID &i, const Body &b, const SubShapeID &j) {
        return std::clamp(at(a, i).friction * at(b, j).friction, 0.f, 10.f);
    });
    world.SetCombineRestitution([](const Body &a, const SubShapeID &i, const Body &b, const SubShapeID &j) {
        return std::clamp(at(a, i).restitution * at(b, j).restitution, 0.f, 1.f);
    });
    auto settings = world.GetPhysicsSettings();
    settings.mMinVelocityForRestitution = .25f;
    world.SetPhysicsSettings(settings);
}
} // namespace contact
