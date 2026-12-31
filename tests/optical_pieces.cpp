#include "../src/parametric/mesh/mesh.h"
#include "../src/apps/ray/splat_levels.h"
#include <QTemporaryDir>
#include <cstdio>
#include <fstream>
#include <stdexcept>

static void check(bool good, const char* reason) {
    if (!good) throw std::runtime_error(reason);
}

int main() try {
    QTemporaryDir dir;
    check(dir.isValid(), "temporary directory");
    const auto path = dir.filePath("pieces.obj").toStdString();
    // A fan gives triangles 0,1. Face 2 stands at right angles to them.
    // The final quad has a different material and keeps its ordinary pairing.
    auto load = [&](const std::string& before, const std::string& after = {}) {
        std::ofstream(path) << before
            << "v 0 0 0\nv 1 0 0\nv 1 1 0\nv 0 1 0\nv 0 0 1\n"
               "usemtl a\nf 1 2 3 4\nf 1 4 5\nf 1 2 5\nusemtl b\nf 1 2 3 4\n" << after;
        return parametric::Mesh::loadOBJ(path);
    };
    const auto base = load("# ray-piece-v2 1 3\n");
    check(base.triangles.size() == 6 && base.opticalPieces.empty(), "ordinary OBJ");
    auto mesh = load("# ray-piece-v1 1 2\n", "  # ray-piece-v1 3 1\r\n");
    check(mesh.opticalPieces.size() == 2 && mesh.opticalPieces[0].first == 1 &&
          mesh.opticalPieces[0].count == 2 && mesh.opticalPieces[1].first == 3, "range order");
    auto preserved = [&](const auto& other) {
        check(base.vertices.size() == other.vertices.size() && base.triangles.size() == other.triangles.size(), "mesh size");
        for (size_t i = 0; i < base.triangles.size(); ++i) {
            const auto a = base.triangles[i], b = other.triangles[i];
            check(a.v0 == b.v0 && a.v1 == b.v1 && a.v2 == b.v2 && a.materialId == b.materialId, "face identity");
        }
    };
    preserved(mesh);
    const auto tagged = load("# ray-spectrum-v1 2 5\n# ray-piece-v1 1 2\n");
    preserved(tagged);
    const auto aggregateMesh = load("# ray-aggregate-v1\n# ray-piece-v1 0 2\n");
    preserved(aggregateMesh);
    check(aggregateMesh.aggregate && !base.aggregate, "aggregate opt-in");
    check(!load("# ray-aggregate-v1 extra\n").aggregate &&
          !load("# ray-aggregate-v1\n# ray-aggregate-v1\n").aggregate, "invalid aggregate hint");
    check(tagged.spectrum == 42 && tagged.opticalPieces.size()==1, "independent detail and piece hints");
    check(!load("# ray-spectrum-v1 1 8\n").spectrum &&
          !load("# ray-spectrum-v1 -1 3\n").spectrum &&
          !load("# ray-spectrum-v1 1 2 foo\n").spectrum &&
          !load("# ray-spectrum-v1 1 2\n# ray-spectrum-v1 2 3\n").spectrum, "invalid hints fall back");
    for (auto spread : {0.f, .37f, 1.f}) {
        for (uint8_t tag : {63,64,127}) {
            const float code = -SplatLevels::encodeSpread(spread, tag);
            check(int(code)==tag && std::abs(2*(code-tag)-spread)<.00001f, "facing round trip");
        }
    }
    // Deform after reading. The two upright triangles now each have area 1.
    for (auto& v : mesh.vertices) v.position.z *= 2;
    auto point = [&](uint32_t i) {
        const auto& p = mesh.vertices[i].position;
        return QVector3D(p.x, p.y, p.z);
    };
    std::vector<SplatLevels::Triangle> faces;
    for (auto t : mesh.triangles) faces.push_back({point(t.v0), point(t.v1), point(t.v2), t.materialId});
    SplatLevels display, shadows, ordinary;
    display.build(faces, packNormal, mesh.opticalPieces);
    shadows.build(faces, [](QVector3D) { return 0u; }, mesh.opticalPieces);
    ordinary.build(faces, packNormal);
    check(display.opticalPieces == 2 && display.groupedTriangles == 3, "consumption");
    check(display.levels.front().count == 4 && display.splats.size() == shadows.splats.size(), "piece count");
    const auto& group = display.splats[1];
    check(group.material == 0 && group.area == 1.5f && group.spread > .4f &&
          std::abs(group.at[2] - 4.f / 9) < 1.e-6f, "deformed group facing and centroid");
    check(display.splats[0].area == .5f && display.splats[2].area == 1 &&
          display.splats[3].material == 1 && display.splats[3].area == 1, "exact face partition");
    for (auto& level : display.levels) {
        double area[2]{};
        for (size_t i = level.first; i < level.first + level.count; ++i) {
            const auto& a = display.splats[i];
            const auto& b = shadows.splats[i];
            check(a.material < 2 && a.material == b.material && a.area == b.area &&
                  a.shape[5] == b.shape[5] && a.at[2] == b.at[2], "shared moments");
            area[a.material] += a.area;
        }
        check(area[0] == 3 && area[1] == 1, "area by material at every level");
    }
    check(ordinary.splats[0].area == 1 && !ordinary.opticalPieces, "legacy pairing");
    const auto allFirst = load("", "# ray-piece-v1 0 4\n");
    SplatLevels reduced;
    reduced.build(faces, packNormal, allFirst.opticalPieces);
    check(reduced.levels.front().count == 2 && reduced.splats[0].area == 3 &&
          reduced.splats[1].area == 1 && reduced.groupedTriangles == 4, "group replaces covered triangles");
    for (auto bad : {"", "0", "2 0", "-1 2", "3 1 more", "2 1.5", "2 4294967296",
                     "4294967295 2", "5 2", "3 2", "1 1", "0 1"}) {
        auto fallback = load("# ray-piece-v1 1 1\n", std::string("# ray-piece-v1 ") + bad + "\n");
        check(fallback.opticalPieces.empty(), "reject entire hint set");
        preserved(fallback);
    }
    return 0;
} catch (const std::exception& error) {
    std::fprintf(stderr, "%s\n", error.what());
    return 1;
}
