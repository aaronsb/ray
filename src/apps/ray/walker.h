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
    explicit Walker(float eyeHeight, float gravity = 9.8f);
    ~Walker();

    // World positions of a local mesh follow from its transform, which may
    // change between steps. The returned ids count up from zero.
    size_t addMesh(const parametric::GPUVertex* vertices, const parametric::GPUTriangle* triangles, size_t count);
    size_t addInstance(size_t mesh, const parametric::Transform& transform);
    void moveInstance(size_t instance, const parametric::Transform& transform);
    // Shapes with the same tree as the first call only move. `solid` leaves
    // out roots, such as lamps, that nobody should bump into.
    void setShapes(const parametric::CSGScene& scene, const std::function<bool(uint32_t root)>& solid);
    // Once all nearby ground has arrived the safety plane belongs below it.
    void setFloor(float y, bool groundReady = false);
    struct Support {
        enum Source { None, Safety, Mesh, Object } source;
        float clearance; // eye to first vertical hit in scene units, negative for None
    };
    Support support() const;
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
    // How far the last step led while the way was `clear`.
    parametric::Vec3 went() const;
    // The same place under another name, when the scene moves.
    void shift(const parametric::Vec3& eye);
    // Carry the eased direction through a change of frame. The camera
    // axes in each scene are orthonormal, including while braking.
    struct FlightAxes { parametric::Vec3 right, up, forward; };
    void reframeFlight(const FlightAxes& before, const FlightAxes& after);
    // Fly instead of walk, also with ground below.
    void fly(bool on);
    bool grounded() const;
    bool floating() const;
    float pace = 1; // multiplies the walking speed
    float haste = 1; // and this the speed of flight
    float ease = 0; // seconds until a new way or speed holds, 0 for at once
    float bounce = 0; // how much speed a fall leaves over
    // Nothing solid is near. A flight then goes on without a look at the scene, and `went`
    // has its way instead of `eye`: far out, a step is less than a float can add to a place.
    bool clear = false;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
