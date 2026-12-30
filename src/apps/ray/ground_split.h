#pragma once
// When a tile of ground gives way to four finer ones, and how much coasts may
// ask for so that all tiles find a slot. Nothing here needs a renderer.
#include "focus.h"
#include "land_frame.h"
#include <algorithm>
#include <cmath>

namespace ground_split {
using Planet = parametric::Planet;
using Vec = Planet::Vec;
constexpr float fine = 2.2f; // a tile splits when it is closer than this many times its width
constexpr int room = 1536;   // slots for tiles, those included that have given way

// Prepare just the branch under a planned surface arrival. An ordinary
// split needs all four siblings. Descend only through a resident parent
// and leave a refused group alone under memory pressure. This never
// selects a tile for display or reserves a separate pool.
template<class Node, class Barred, class Request>
void approach(Node& root, const Planet::Tile& home, Barred barred, Request request) {
    Node* parent = &root;
    while (parent->ready && parent->tile.level > 0) {
        const auto tile = parent->tile;
        for (int i = 0; i < 4; ++i)
            if (barred(tile.child(i))) return;
        const int bit = tile.level - 1;
        const int branch = int((home.x >> bit) & 1) + 2 * int((home.z >> bit) & 1);
        Node* group[4];
        for (int i = 0; i < 4; ++i) group[i] = &request(tile.child(i), parent);
        parent = group[branch];
    }
}

// A weather tile can shade the landing patch if its bounding sphere
// intersects the ray from the eye toward the light. All lengths are in
// the local frame. Pad the sphere by the radius of the receiving patch.
inline bool castsOnLanding(QVector3D delta, QVector3D toward, float radius, float patch) {
    const float along = std::max(0.f, QVector3D::dotProduct(delta, toward));
    return (delta - along * toward).lengthSquared() <= (radius + patch) * (radius + patch);
}

// Below the horizon of a place, also if things on it are as high as `top`.
inline bool hidden(const Planet::Tile& tile, const Vec& from, double top = 9000, double datum = Planet::radius, double bottom = -500) {
    using land_math::dot;
    const Vec to = tile.origin(datum);
    const double far = std::sqrt(dot(from, from)), away = std::acos(std::clamp(dot(to, from) / (far * std::sqrt(dot(to, to))), -1., 1.));
    const double low = datum + bottom, high = datum + top;
    // The angular width of a cube tile is independent of the datum.
    return away - .85 * tile.size() / Planet::radius > std::acos(std::min(1., low / far)) + std::acos(low / high);
}

// A large tile's bounding circle can cross the horizon well before
// the tile itself. Keep the request in flight, but let its siblings
// draw if the four tighter bounds still rule out every visible point.
template<class Hidden>
bool beyondHorizon(const Planet::Tile& tile, Hidden hidden) {
    if (!tile.level) return false;
    for (int i = 0; i < 4; ++i)
        if (!hidden(tile.child(i))) return false;
    return true;
}

// How far a point lies outside of a box, along each of its axes.
inline QVector3D outside(const QVector3D& point, const QVector3D (&axis)[3], const QVector3D& lo, const QVector3D& hi) {
    QVector3D out;
    for (int k = 0; k < 3; ++k) {
        const float v = QVector3D::dotProduct(point, axis[k]);
        out[k] = std::max({lo[k] - v, v - hi[k], 0.f});
    }
    return out;
}

// A small world's nominal cells cover fewer metres, but the ray-to-map
// blend still ends at 280 m and local light queries reach 300 m. Extend
// refinement vertically within the existing footprint. Keep the next
// set of pages until the camera is beyond the local shadow transition.
constexpr float lowLightReach = 300.f;
// Keep the compact pages for the whole shadow fade. The map starts
// fading halfway through this range, after the last individual page
// hands its silhouettes to the compact representation.
constexpr float lowMapReach = 3 * lowLightReach;
// Spend the fixed light grid on detail when close to the surface and on
// a wider footprint when each pixel sees several metres of ground.
constexpr float widestShade = 6000.f;
struct ShadowCoverage {
    bool lowOnly;
    float local;
    float nearest = 1e30f, edge = 1e30f, supplied = 1e30f;
    int lastLevel() const { return lowOnly ? 1 : 4; }
    void page(int level, float away, float aside, bool hasCasters) {
        nearest = std::min(nearest, away);
        if (level > lastLevel()) edge = std::min(edge, aside);
        else if (hasCasters) supplied = std::min(supplied, away);
    }
    // At seven times the clearance a level plain is about eight degrees
    // below the horizon. Keep the map inside the packed depth range.
    float reach() const { return lowOnly ? local : std::clamp(7.f * nearest, local, widestShade); }
    // Altitude gates activation, but an active grid covers a horizontal
    // disc. A sphere about a high camera would omit most of that disc.
    bool includes(int level, float away, float aside) const {
        const float distance = lowOnly || supplied >= reach() + 300 ? away : aside;
        return level > 0 && level <= lastLevel() && distance < reach() + 300;
    }
    float ready() const {
        if (!lowOnly && supplied >= reach() + 300) return 0;
        return supplied < 1e30f ? std::min(reach(), edge) : 0.f;
    }
};
// Refresh an early, empty map when page data arrives. Ignore small
// changes at the edge of the footprint as the camera turns or rises.
inline bool moreCover(float mapped, float ready) {
    return ready > 0 && (mapped == 0 || ready > mapped + std::max(10.f, .25f * mapped));
}
inline bool scatterReach(int level, float away, float aside, float range) {
    if (aside >= range) return false;
    const float height = level == 1 ? lowLightReach : lowMapReach;
    return away < std::max(height, range);
}

// The line of a coast shows its corners long before the ground does. From high
// above, a tile in the picture that has land and sea splits until its cells
// are `coastPixels` wide.
//
// Mountains stand 40 km apart, and cells of 8 km hide them while cells of 4 km
// show them. Where the ground around a coast has the wide ones, the coast stops
// at those as well. Else the mountains beside it would stand out as a patch.
constexpr float coastPixels = 2;
constexpr int widest = 12;   // tiles of 524 km with such cells of 8 km
constexpr int narrowest = 8; // of 33 km. Lower down the horizon hides most
inline float coastReach(const Planet::Tile& tile, float away, float pixel, float ground) {
    const bool shown = away < ground * 128.f * float(1 << widest); // the ground around has narrower cells
    if (tile.level < narrowest || (tile.level <= widest && !shown)) return 0;
    return 1 / (Planet::cells * coastPixels * pixel);
}

// The share of that which coasts get, from 0 to 1. `asked` counts the tiles of
// this frame that hold a slot or wait for one. The share falls fast when they
// get too many, and rises slowly while there is ample room and no tile is on
// its way. In between it rests, or tiles would come and go.
constexpr int most = room - 136, ample = room - 286;
inline float coastShare(float share, int asked, bool waiting) {
    if (asked > most) return std::max(0.f, share - .05f - .005f * float(asked - most));
    return asked < ample && !waiting ? std::min(1.f, share + .002f) : share;
}
// The first frame of a picture for a file waits for all of its tiles, and no
// slot comes free within a frame. So coasts begin with nothing there, and get
// more each time that all tiles are ready, as long as there is ample room.
inline float firstShare(float share, int asked) { return asked < ample ? std::min(1.f, share + .1f) : share; }

// Closer than this many times its width, a tile splits. `lens` tells how much
// closer the picture brings things, and is 1 outside of it.
inline float reach(const Planet::Tile& tile, bool coast, bool seen, float away, float lens, float share, float pixel, float ground = fine) {
    const float own = ground * lens;
    return coast && seen ? std::max(own, ground + share * (coastReach(tile, away, pixel, ground) - ground)) : own;
}

// What a camera makes of that. Places count from the eye.
struct View {
    Focus focus, soon;  // the view, and where it is turning to
    float lens = 1;     // how much closer the picture brings things than an ordinary one
    float extra = 1;    // the share of it that there is room for
    float share = 1;    // of coasts
    float pixel = 1e-3f; // its width at a distance of 1

    bool sees(const QVector3D& middle, float radius) const { return focus.covers(middle, radius) || soon.covers(middle, radius); }
    // What counts is the angle of a pixel and not the distance. A long lens, or
    // many lines, ask for finer tiles inside the view. Those outside stay as
    // they are. A tile that has just split stays split a little longer.
    float magnified(const QVector3D& middle, float radius) const { return lens > 1 && sees(middle, radius) ? 1 + extra * (lens - 1) : 1; }
    float magnified(const QVector3D& middle, float radius, bool held) const { return lens > 1 ? magnified(middle, radius) * (held ? 1.1f : 1.f) : 1; }
    bool splits(const Planet::Tile& tile, bool coast, const QVector3D& middle, float radius, float away, bool held, float ground = fine, double metresPerNominal = 1) const {
        const bool seen = coast && share > 0 && sees(middle, radius);
        return tile.level && away < reach(tile, coast, seen, away, magnified(middle, radius, held), share, pixel, ground) * float(tile.size() * metresPerNominal);
    }
};
} // namespace ground_split
