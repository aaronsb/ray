#pragma once
// By Omar. How surfaces combine when two bodies touch in Jolt: products of
// friction and restitution, as Fall had with Bullet, and no bounce below .25 m/s.
#include "contact.h"
#include <Jolt/Jolt.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/Physics/Collision/PhysicsMaterial.h>

namespace contact {
// Build one immutable material per palette entry before starting the simulation.
// The mesh retains its references. Save the source palette with the tile.
JPH::PhysicsMaterialRefC material(Surface surface);
Surface at(const JPH::Body &body, const JPH::SubShapeID &part);
void install(JPH::PhysicsSystem &world);
} // namespace contact
