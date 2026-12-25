#pragma once
#include "csg/csg.h"
#include "fall.h"
#include "mesh/mesh.h"
#include "transform.h"
#include <functional>
#include <memory>

// A person walking through the scene. It keeps its own copy of the geometry
// for collisions and never touches the simulation or the renderer. One number,
// the eye height, sets the walking speed, jump, step height and body width.
class Walker {
  public:
    static constexpr double longest = .1; // seconds of a frame that count, so that a long pause does not become a long jump
    struct Input {
        float forward = 0, right = 0, up = 0; // -1 to 1. Up only counts while floating.
        bool run = false, jump = false;
    };
    explicit Walker(float eyeHeight);
    ~Walker();

    // World positions of a local mesh follow from its transform, which may
    // change between steps. The returned ids count up from zero.
    size_t addMesh(const parametric::GPUVertex* vertices, const parametric::GPUTriangle* triangles, size_t count);
    size_t addInstance(size_t mesh, const parametric::Transform& transform);
    void moveInstance(size_t instance, const parametric::Transform& transform);
    // Shapes with the same tree as the first call only move. `solid` leaves
    // out roots, such as lamps, that nobody should bump into.
    void setShapes(const parametric::CSGScene& scene, const std::function<bool(uint32_t root)>& solid);
    void setFloor(float y);
    // A piece of land. The transform takes its numbers into the scene, and may
    // change when the scene moves.
    void addGround(Solids::Key key, const Solids::Piece& piece, const parametric::Transform& transform);
    void moveGround(Solids::Key key, const parametric::Transform& transform);
    void removeGround(Solids::Key key);

    // Stand below this eye position, or float there if nothing is below.
    void start(const parametric::Vec3& eye);
    // The same on a land, whose ground is the floor here: on foot near it, and
    // in flight from more than 30 m above. Returns whether the walker flies.
    bool startAbove(const parametric::Vec3& eye, float ground);
    // Jump at the next step, even if no input holds the key by then.
    void jump();
    // Throws the walker, by a speed in the units of the scene a second.
    void push(const parametric::Vec3& velocity);
    // Advance and return whether the walker is still moving or could move on.
    // The keys go by these directions: ahead along the ground, ahead in
    // flight, to the right, and up in flight.
    struct Ways { parametric::Vec3 level, ahead, side, over; };
    bool step(double seconds, const Input& input, const Ways& ways);
    bool step(double seconds, const Input& input, float azimuth, float elevation); // the same with y up
    parametric::Vec3 eye() const;
    // The same place under another name, when the scene moves.
    void shift(const parametric::Vec3& eye);
    // Fly instead of walk, also with ground below.
    void fly(bool on);
    bool grounded() const;
    bool floating() const;
    float pace = 1; // multiplies the walking speed
    float haste = 1; // and this the speed of flight
    // In flight, the seconds after which the speed is two thirds of the way to
    // what the keys ask for. 0 starts and stops at once.
    float ease = .16f;
    static constexpr float easeToStop = .6f, easeOnFoot = .3f; // shares of it, to get slower and on foot
    float bounce = 0; // how much speed a fall leaves over

  private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
