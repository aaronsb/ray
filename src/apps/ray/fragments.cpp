#include "fragments.h"
#include "land_frame.h"
#include "land_solids.h"
#include <random>

namespace fragments {
namespace {
using parametric::FragmentPatch;
using parametric::Planet;
using parametric::Vec3;
using land_math::narrow;

// Match the diagonal selected by LiveLand and LandSolids, including at
// ridges. The frozen interface is the filled tile, never the submerged bed.
std::optional<QVector3D> contact(const Planet& planet, const Planet::Ground& tile, const FragmentPatch::Item& item, bool frozen) {
    const auto water = planet.water(item.up, tile.tile.cell(), false);
    if (frozen ? !planet.frozenSea() || !water.wet() || water.level != planet.seaLevel() : water.wet()) return {};
    const auto hit = tile.contact(item.x, item.z);
    const auto sea = [&](int corner) { return tile.height[corner] == float(planet.seaLevel()); };
    if (frozen != std::all_of(hit.corners.begin(), hit.corners.end(), sea)) return {};
    return narrow(hit.point);
}

// A stable sample of a fractured outline per instance. Three points at
// height zero give the piece a foot, even for a zero burial request.
// Sample each new point at its own height to avoid a common waistline.
using Points = std::array<Planet::Vec, 18>;
Points outline(const FragmentPatch::Item& item) {
    uint32_t seed = 2166136261u;
    for (const unsigned char c : item.id) seed = (seed ^ c) * 16777619u;
    std::minstd_rand random(seed);
    const auto draw = [&] { return double(random()) / double(random.max()); };
    Points points;
    const double turn = draw() * 2 * M_PI;
    for (int i = 0; i < 3; ++i) {
        const double a = turn + i * 2 * M_PI / 3;
        points[i] = {.29 * std::cos(a), .29 * std::sin(a), 0};
    }
    const double tilt = item.chip ? .32 : .08 + .12 * draw();
    const double dx = tilt * std::cos(turn), dy = tilt * std::sin(turn);
    points[3] = {dx, dy, 1};
    for (int i = 4; i < int(points.size()); ++i) {
        const double z = .04 + .94 * (i - 4 + draw()) / (points.size() - 4);
        const double a = turn + 2.39996323 * i + .68 * draw();
        const double r = (.42 + .16 * draw()) * std::pow(std::sin(M_PI * z), .26) * (item.chip ? 1.25 - .75 * z : 1.);
        points[i] = {r * std::cos(a) + z * dx, r * std::sin(a) + z * dy, z};
    }
    for (int k : {0, 1}) {
        double lo = 0, hi = 0;
        for (const auto& p : points) lo = std::min(lo, p[k]), hi = std::max(hi, p[k]);
        for (auto& p : points) p[k] = (p[k] - lo) / (hi - lo) - .5;
    }
    return points;
}

// Grow the convex hull from the support triangle and the apex. Remove
// faces visible from the new vertex and join it to the exposed boundary.
// Adjacent faces have opposite edge directions, so shared edges cancel.
// At most 2*18-4 triangles. Work in unit coordinates before anisotropic scale.
struct Face { int a, b, c; };
std::vector<Face> hull(const Points& points) {
    std::vector<Face> faces{{0,2,1}, {0,1,3}, {1,2,3}, {2,0,3}};
    std::vector<std::pair<int, int>> boundary;
    const auto edge = [&](int a, int b) {
        auto other = std::find(boundary.begin(), boundary.end(), std::make_pair(b, a));
        if (other == boundary.end()) boundary.emplace_back(a, b);
        else boundary.erase(other);
    };
    const auto offset = [&](int a, int b) {
        const auto& x = points[a];
        const auto& y = points[b];
        return Planet::Vec{y[0]-x[0], y[1]-x[1], y[2]-x[2]};
    };
    faces.reserve(32);
    for (int i = 4; i < int(points.size()); ++i) {
        boundary.clear();
        faces.erase(std::remove_if(faces.begin(), faces.end(), [&](Face face) {
            const auto [a,b,c] = face;
            const auto normal = land_math::cross(offset(a, b), offset(a, c));
            if (land_math::dot(normal, offset(a, i)) <= 0) return false;
            edge(a, b);
            edge(b, c);
            edge(c, a);
            return true;
        }), faces.end());
        for (auto [a,b] : boundary) faces.push_back({a,b,i});
    }
    return faces;
}

void append(parametric::Mesh& mesh, const FragmentPatch::Item& item, QVector3D foot, uint32_t material) {
    const QVector3D up = narrow(item.up), east(float(std::cos(item.longitude)), 0, float(-std::sin(item.longitude)));
    const auto north = QVector3D::crossProduct(up, east);
    const double angle = item.turn * M_PI / 180;
    const float cs = float(std::cos(angle)), sn = float(std::sin(angle));
    const auto width = float(item.axes[0]) * (cs * east + sn * north);
    const auto depth = float(item.axes[1]) * (cs * north - sn * east);
    const auto height = float(item.axes[2]) * up;
    foot -= float(item.burial) * up;
    const auto points = outline(item);
    std::array<Vec3, 18> vertices;
    for (size_t i = 0; i < points.size(); ++i) {
        const auto [x, y, z] = points[i];
        const auto p = foot + width * float(x) + depth * float(y) + height * float(z);
        vertices[i] = {p.x(), p.y(), p.z()};
    }
    for (const auto& [a, b, c] : hull(points)) {
        const auto first = uint32_t(mesh.vertices.size());
        // Separate vertices keep the normals faceted.
        for (auto i : {a, b, c}) mesh.vertices.push_back({vertices[i], {}, 0, 0});
        mesh.triangles.push_back({first, first + 1, first + 2, material});
    }
}
} // namespace

FineFrame fineFrame(const Planet& planet, const FragmentPatch::Fines& f) {
    const double a = f.latitudeDeg * M_PI / 180, b = f.longitudeDeg * M_PI / 180;
    const Planet::Vec up{std::cos(a) * std::sin(b), std::sin(a), std::cos(a) * std::cos(b)};
    const Planet::Vec east{std::cos(b), 0, -std::sin(b)}, north = land_math::cross(up, east);
    const double radius = planet.referenceRadius() + planet.surface(up, 2);
    FineFrame frame{};
    for (int k = 0; k < 3; ++k) {
        frame.origin[k] = std::round(radius * up[k]);
        frame.fraction[k] = float(radius * up[k] - frame.origin[k]);
        frame.east[k] = float(east[k]);
        frame.north[k] = float(north[k]);
    }
    frame.east[3] = float(.5 * f.widthM);
    frame.north[3] = float(f.diameterM);
    frame.fraction[3] = float(f.share);
    return frame;
}

bool Projection::resolves(const Planet::Vec& eye, double pixel, bool held) const {
    if (!(pixel > 0)) return false;
    double distance2 = 0;
    for (int k = 0; k < 3; ++k) {
        const double delta = eye[k] - std::clamp(eye[k], lo[k], hi[k]);
        distance2 += delta * delta;
    }
    // Hysteresis around a subpixel footprint. Reversing near a threshold
    // should not keep rebuilding the tree or flashing groups in and out.
    const double reach = spanM / (pixel * (held ? .5 : .7));
    return distance2 <= reach * reach;
}

Batch build(const Planet& planet, const FragmentPatch::Home& home, const FragmentPatch& patch, const MaterialFor& material) {
    Batch batch;
    const auto tile = planet.surface({int(home[0]), 0, home[1], home[2]});
    for (const auto& item : patch.tiles.at(home))
        if (const auto foot = contact(planet, tile, item, patch.frozen)) {
            const auto span = *std::max_element(item.axes.begin(), item.axes.end());
            auto& group = batch.groups[std::ilogb(span)];
            append(group.mesh, item, *foot, material(item.albedo));
            group.projection.spanM = std::max(group.projection.spanM, span);
            ++group.count;
            ++batch.accepted;
        }
    for (auto& [octave, group] : batch.groups) {
        group.mesh.computeNormals();
        Vec3 lo, hi;
        group.mesh.computeBounds(lo, hi);
        const auto& o = tile.origin;
        group.projection.lo = {o[0]+lo.x, o[1]+lo.y, o[2]+lo.z};
        group.projection.hi = {o[0]+hi.x, o[1]+hi.y, o[2]+hi.z};
    }
    return batch;
}
} // namespace fragments
