#pragma once
#include "../../parametric/transform.h"
#include "../../parametric/scene/local_solid.h"
#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

// The solid surfaces around a place, for bodies that move there. A land returns
// its ground and trunks, a scene could return its shapes. The caller does not
// depend on which of them it is.
//
// World coordinates are meters in doubles. They may be those of a planet, so
// that up is another direction at every place.
class Solids {
  public:
    using Vec = std::array<double, 3>;
    using Key = uint64_t;
    struct Piece {
        Vec origin{};                             // of the numbers below, along the axes of the world
        std::vector<std::array<float, 3>> corners; // three for each triangle, seen from outside against the clock
        struct Post { std::array<float, 3> foot, top; float radius; }; // round at both ends
        std::vector<Post> posts;
        std::vector<uint8_t> surface; // of each triangle, below 32, or empty for 0 everywhere
        bool pendingPosts = false; // terrain is usable while local placements arrive
    };
    // A local free surface at a body's centre. The collision mesh must
    // provide the actual bed. The normal points out of the liquid.
    struct Wave {
        double height; // metres from the mean surface
        Vec slope; // dimensionless gradient in world axes
        double sigma; // footprint standard deviation, metres
        std::string clock;
        double seconds;
        // Speed of the local free boundary along Fluid::normal. A separate
        // current would require a fluid velocity field.
        struct Motion { double normalMps, clockRate; };
        std::optional<Motion> motion{};
    };
    struct Fluid {
        Vec surface, normal; // metres, unit vector
        double density; // kg/m³
        std::optional<Wave> wave{};
        Vec hullCenter{}; // world-space centre of mass at the immersion step
        int localIndex = -1; // bounded fluid surface, -1 for the global layer
    };
    virtual std::optional<Fluid> fluid(const Vec&) const { return {}; }
    // Optional footprint-aware interface. The default still uses the mean plane.
    virtual std::optional<Fluid> fluid(const Vec& at, double) const { return fluid(at); }
    virtual ~Solids() = default;
    // The pieces within reach of a place. Details much smaller than `size` may
    // be missing from them.
    virtual void near(const Vec& at, double reach, double size, std::vector<Key>& out) const = 0;
    // One of them, or nothing if it is still being made and nobody waits. Of
    // several, the one that is the least far away is made first.
    virtual std::shared_ptr<const Piece> piece(Key key, bool wait, double far) const = 0;
    virtual Vec gravity(const Vec& at) const = 0; // m/s2
};

// Things that fall, bounce, roll and come to rest. A body gets the ground
// around it from a source, and not from what a screen shows. All of them are in
// one simulation with positions in doubles, so that nothing depends on where
// the camera or a scene is. Jolt does the work and does not show here.
class Fall {
  public:
    using Vec = Solids::Vec;
    enum class Kind : uint8_t { Ball, Box, Teapot, Lamp };
    static constexpr size_t capacity = 128, mostLamps = 16; // of them. The oldest lamp makes room for the next
    static constexpr double rolls = .06; // how much its weight holds back a ball that rolls on soft ground
    static constexpr double ball = .25, box = .3, teapot = .4, lamp = .12; // radius, half of an edge, from the middle to the furthest point, and radius

    // `corners` are of the teapot, whose middle is at 0.
    explicit Fall(std::shared_ptr<const Solids> solids, std::vector<std::array<float, 3>> corners = {});
    ~Fall();
    double bounce = .4;  // how much of its speed a ball keeps when it hits the ground
    int threads = 1;     // with the one that calls, 8 at most
    bool wait = false;   // for ground that is not made yet. Otherwise a body hangs in the air until then

    Vec viewer{}; // ground below the bodies nearest to it is made first
    // How far from the viewer a place out of view is, or below 0 in view. When
    // there is no room for a new body, the furthest one at rest and out of view
    // gives way, or else the oldest.
    std::function<double(const Vec& at)> unseen;

    size_t drop(Kind kind, const Vec& at, const Vec& velocity = {}, const Vec& spin = {}); // its number
    // Release a scene-supplied box from rest. Its mass follows its actual collision volume.
    size_t release(const parametric::SolidBox& box, const Vec& at);
    bool full(Kind kind) const; // whether a body gives way to the next one of this kind
    void clear();
    // Goes on by some time and returns whether anything has moved.
    bool advance(double seconds);
    bool running() const; // or else all is at rest
    void wakeSurface(std::optional<bool> local = {}); // wake only the changed family of surfaces
    const std::optional<Solids::Fluid>& fluid(size_t number) const; // at the last physics step

    struct Drag {
        double surfaceNormalMps, hullNormalMps, area, impulse, clockRate, step;
        static constexpr double coefficient = .5;
    };
    const std::optional<Drag>& drag(size_t number) const; // at the immersion step

    struct Body {
        Kind kind;
        Vec at;               // of its middle
        parametric::Quat turn; // from its own axes to those of the world
        Vec velocity;
        bool rests;
        double age;           // simulated seconds since it was dropped
        uint64_t born;        // no other body ever has this number
        std::optional<float> submerged; // fraction of collision volume at the last step
        double massKg, volumeM3;
    };
    size_t count() const;
    Body body(size_t number) const; // between two steps, for the time that has passed

    // What has touched what since the last call, the hardest first, for
    // whoever wants to ring, splash or wear something down.
    static constexpr size_t ground = SIZE_MAX;
    struct Touch {
        size_t body, other; // or `ground`
        Vec at;
        double hard;        // kg m/s
    };
    std::vector<Touch> touches();

  private:
    size_t insert(Kind, const Vec&, const Vec&, const Vec&, const parametric::SolidBox*);
    struct Impl;
    std::unique_ptr<Impl> impl;
};
