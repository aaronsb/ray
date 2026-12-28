#include "../src/apps/ray/fragments.h"
#include "scene/scene_loader.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <cstdio>
#include <fstream>
#include <set>

using namespace parametric;
#define CHECK(expr) do { if (!(expr)) return std::fprintf(stderr, "check failed at line %d: %s\n", __LINE__, #expr), 1; } while (0)

// Each face has separate lighting normals, but the geometric edges must
// occur exactly twice, once in each direction. No point lies outside a face.
using Point = std::array<float, 3>;
std::vector<Point> shape(const Mesh& mesh) {
    std::vector<Point> points;
    for (const auto& v : mesh.vertices) points.push_back({v.position.x, v.position.y, v.position.z});
    return points;
}
bool closedConvex(const Mesh& mesh) {
    if (mesh.triangles.empty() || mesh.triangles.size() > 32) return false;
    const auto points = shape(mesh);
    std::set<std::pair<Point,Point>> edges;
    for (const auto& t : mesh.triangles) {
        const auto& a = mesh.vertices[t.v0];
        for (const auto& v : mesh.vertices) {
            const auto d = v.position - a.position;
            if (d.x*a.normal.x + d.y*a.normal.y + d.z*a.normal.z > .0001) return false;
        }
        if (!edges.emplace(points[t.v0], points[t.v1]).second ||
            !edges.emplace(points[t.v1], points[t.v2]).second ||
            !edges.emplace(points[t.v2], points[t.v0]).second) return false;
    }
    for (const auto& [a,b] : edges)
        if (!edges.count({b,a})) return false;
    return true;
}

int main() {
    QTemporaryDir dir;
    CHECK(dir.isValid());
    const auto base = dir.path().toStdString() + "/", path = base + "site.json";
    const auto save = [&](QJsonArray list, const char* support = "ground", QJsonValue fines = QJsonValue::Undefined) {
        std::ofstream(path) << QJsonDocument(QJsonObject{{"version", 1}, {"id", "site"}, {"support", support},
                                                       {"instances", list}, {"fines", fines}})
            .toJson(QJsonDocument::Compact).toStdString();
    };
    const auto refused = [&](QJsonArray list, const char* support = "ground") {
        save(list, support);
        try { readFragments(path); } catch (const std::runtime_error&) { return true; }
        return false;
    };
    const QJsonObject block{{"id","b"}, {"model","block"}, {"latitudeDeg",0}, {"longitudeDeg",0}, {"turnDeg",90},
                            {"axesM", QJsonArray{1.2,.6,.4}}, {"burialM",.12}, {"albedo", QJsonArray{.3,.4,.6}}};
    CHECK(refused({block, block}) && refused({block}, "water"));
    const auto bad = [&](const char* key, QJsonValue value) {
        auto item = block;
        item[key] = value;
        return refused({item});
    };
    CHECK(bad("model","plant") && bad("longitudeDeg",181) && bad("latitudeDeg",-91) && bad("turnDeg",false));
    CHECK(bad("axesM",QJsonArray{1,1,.0299}) && bad("axesM",QJsonArray{9,1,1}) && bad("burialM",.4));
    CHECK(bad("albedo",QJsonArray{.2,1.01,.7}) && bad("albedo",QJsonArray{1,.1}) && bad("burialM",-1));
    const QJsonObject fines{{"latitudeDeg",0}, {"longitudeDeg",0}, {"widthM",40}, {"diameterM",.0015}, {"share",.2}};
    const auto invalid = [&](const char* key, QJsonValue value) {
        auto f = fines;
        f[key] = value;
        save({}, "ground", f);
        try { readFragments(path); } catch (const std::runtime_error&) { return true; }
        return false;
    };
    CHECK(invalid("share", -1) && invalid("share", 1.001) && invalid("share", false));
    CHECK(invalid("widthM", 0) && invalid("widthM", 1025) && invalid("widthM", QJsonValue::Undefined));
    CHECK(invalid("diameterM", 0) && invalid("diameterM", .031) && invalid("extra", 0));
    CHECK(invalid("latitudeDeg", 91) && invalid("longitudeDeg", -181));
    auto noDetail = fines;
    noDetail["share"] = 0;
    save({}, "ground", noDetail);
    CHECK(readFragments(path)->fines->share == 0);
    QJsonArray dense;
    for (int i = 0; i < 801; ++i) {
        auto item = block;
        item["id"] = QString::number(i);
        dense.append(item);
    }
    CHECK(refused(dense));
    dense.removeLast();
    CHECK(!refused(dense));
    for (int i = 800; i < 4097; ++i) {
        auto item = block;
        item["id"] = QString::number(i);
        item["longitudeDeg"] = i / 800;
        dense.append(item);
    }
    CHECK(refused(dense));
    dense.removeLast();
    CHECK(!refused(dense));
    QJsonArray colors, tiles;
    for (int i = 0; i < 65; ++i) {
        auto item = block;
        item["id"] = QString::number(i);
        item["longitudeDeg"] = i;
        tiles.append(item);
        item["longitudeDeg"] = 0;
        item["albedo"] = QJsonArray{.01 * i, 0, 0};
        colors.append(item);
    }
    CHECK(refused(tiles) && refused(colors));
    std::ofstream(base + "covers.mtl") << "newmtl plain\nKd 1 1 1\n";
    std::ofstream(base + "covers.obj") << "mtllib covers.mtl\nusemtl plain\nv 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n";
    const std::string scene = R"((obj-mesh covers "covers.obj") (planet (seed 1) (cover 0) (fragments "site.json")))";
    const std::string bare = "(planet (bare .1 .1 .1))";
    const std::string ice = "(planet (sea 1) (ice .6 .7 .8))";
    save({block});
    SceneData dry, missing;
    CHECK(!SceneLoader::loadString(scene, missing, base));
    CHECK(SceneLoader::loadString(scene + bare, dry, base));
    const auto& patch = dry.planetSpec.fragments;
    CHECK(patch && !patch->frozen && patch->id == "site" && patch->supplied == 1);
    auto chip = block;
    chip["model"] = "chip";
    chip["axesM"] = QJsonArray{.08,.05,.03};
    chip["burialM"] = .005;
    save({chip}, "frozen-sea", fines);
    SceneData frozen, liquid;
    CHECK(!SceneLoader::loadString(scene + bare + "(planet (sea 1))", liquid, base));
    CHECK(SceneLoader::loadString(scene + bare + ice, frozen, base));
    const auto& flakes = frozen.planetSpec.fragments;
    CHECK(flakes && flakes->frozen);
    save({}); // scene snapshots survive file replacement
    const auto a = planetOf(dry.planetSpec), b = planetOf(frozen.planetSpec);
    CHECK(!patch->fines && flakes->fines && flakes->fines->diameterM == .0015);
    const auto sheet = fragments::fineFrame(b, *flakes->fines);
    CHECK(sheet.origin == b.home());
    CHECK(sheet.east[0] == 1 && sheet.north[1] == 1 && sheet.east[3] == 20);
    CHECK(sheet.north[3] == .0015f && sheet.fraction[3] == .2f);
    const FragmentPatch::Fines coast{-7.3377269,-28.3366886,40,.0015,.2};
    const auto soil = fragments::fineFrame(a, coast);
    const double lon = coast.longitudeDeg*M_PI/180, lat = coast.latitudeDeg*M_PI/180;
    const Planet::Vec normal{std::cos(lat)*std::sin(lon),std::sin(lat),std::cos(lat)*std::cos(lon)};
    const double radius = a.referenceRadius() + a.surface(normal, 2);
    for (int k = 0; k < 3; ++k) {
        CHECK(std::abs(soil.origin[k] + soil.fraction[k] - radius*normal[k]) < 1e-6);
        // Same support point relative to two tile origins, with a frame change.
        for (double shift : {-152.125, 211.75}) {
            const double tile = soil.origin[k] + (shift < 0 ? -64 : 64);
            const double frame = soil.origin[k] + shift;
            const float local = float(radius*normal[k] - tile);
            const float offset = std::round(float(frame-soil.origin[k]) + float(tile-frame));
            CHECK(std::abs(local + offset - soil.fraction[k]) < .00001f);
        }
    }
    const auto material = [](const FragmentPatch::Color& rgb) {
        return rgb == FragmentPatch::Color{.3f,.4f,.6f} ? 7u : 0u;
    };
    const auto home = patch->tiles.begin()->first;
    CHECK(!fragments::build(a, home, *flakes, material).accepted);
    CHECK(!fragments::build(b, home, *patch, material).accepted);
    // At (0,0) the radial direction is +Z. Turning the block 90 degrees
    // puts its longer axis along +Y. Both contacts are at the tile corner.
    const auto verify = [&](const Planet& planet, const FragmentPatch& input, float w, float d, float h, float burial) {
        const auto batch = fragments::build(planet, home, input, material);
        if (batch.accepted != 1 || batch.groups.size() != 1) return false;
        const auto& mesh = batch.groups.begin()->second.mesh;
        if (!closedConvex(mesh)) return false;
        for (const auto& tri : mesh.triangles)
            if (tri.materialId != 7) return false;
        for (const auto& v : mesh.vertices)
            if (!(std::abs(v.normal.length() - 1) < .0001)) return false;
        Vec3 lo, hi;
        mesh.computeBounds(lo, hi);
        const auto foot = planet.surface({int(home[0]), 0, home[1], home[2]}).at(0, 0);
        return std::abs(hi.x - lo.x - d) < .0001 && std::abs(hi.y - lo.y - w) < .0001 &&
               std::abs(hi.z - lo.z - h) < .0001 && std::abs(lo.z + burial - foot[2]) < .0001;
    };
    CHECK(verify(a, *patch, 1.2f, .6f, .4f, .12f));
    CHECK(verify(b, *flakes, .08f, .05f, .03f, .005f));
    const auto first = shape(fragments::build(a, home, *patch, material).groups.at(0).mesh);
    auto other = *patch;
    other.tiles.at(home).front().id = "other";
    auto changed = fragments::build(a, home, other, material);
    const auto& changedMesh = changed.groups.at(0).mesh;
    CHECK(closedConvex(changedMesh) && first != shape(changedMesh));
    CHECK(first == shape(fragments::build(a, home, *patch, material).groups.at(0).mesh));

    // The support point is in double world metres even at the nominal
    // planetary radius. Both sizes start visible. At the old tile cutoff
    // only the larger one remains, and a longer lens resolves both again.
    auto mixed = *patch;
    auto piece = flakes->tiles.at(home).front();
    piece.id = "chip";
    mixed.tiles[home].push_back(piece);
    const auto batch = fragments::build(a, home, mixed, material);
    CHECK(batch.accepted == 2 && batch.groups.size() == 2);
    const auto& large = batch.groups.at(0).projection;
    const auto& small = batch.groups.at(-4).projection;
    const double pixel = .8 / 600;
    const auto above = [&](double metres) { return Planet::Vec{0, 0, large.hi[2] + metres}; };
    CHECK(small.resolves(above(2), pixel, false));
    CHECK(!small.resolves(above(206), pixel, true));
    CHECK(small.resolves(above(206), pixel / 4, false));
    CHECK(large.resolves(above(206), pixel, false) && large.resolves(above(800), pixel, true));
    CHECK(!large.resolves(above(1500), pixel, false) && large.resolves(above(1500), pixel, true));
    CHECK(!large.resolves(above(2000), pixel, true));
    CHECK(shape(batch.groups.at(0).mesh) == first);
    return 0;
}
