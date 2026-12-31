#pragma once

// Triangle mesh primitive with vertex/index buffers
// Supports loading from OBJ files

#include "optical_piece.h"
#include "../number.h"
#include "../types.h"
#include <algorithm>
#include <charconv>
#include <cstdio>
#include <vector>
#include <string>
#include <fstream>
#include <stdexcept>
#include <map>
#include <sstream>
#include <tuple>
#include <cmath>

namespace parametric {

// Vertex with position, normal, and UV
struct Vertex {
    Vec3 position;
    Vec3 normal;
    float u, v;
};

// GPU vertex - 32 bytes, 16-byte aligned
struct alignas(16) GPUVertex {
    float px, py, pz;  // position
    float nx, ny, nz;  // normal
    float u, v;        // texture coords
};

// Triangle as 3 vertex indices
struct Triangle {
    uint32_t v0, v1, v2;
    uint32_t materialId;
};

// GPU triangle - 16 bytes
struct alignas(16) GPUTriangle {
    uint32_t v0, v1, v2;
    uint32_t materialId;
};

// Mesh instance for placing meshes in scene
struct alignas(16) MeshInstance {
    Vec3 position;
    float scale;
    Vec3 rotation;     // Euler angles (radians)
    uint32_t meshId;   // Which mesh definition
    uint32_t materialId;
    uint32_t triangleOffset;  // Offset into global triangle buffer
    uint32_t triangleCount;
    uint32_t vertexOffset;    // Offset into global vertex buffer
};

// Mesh definition (CPU side)
class Mesh {
public:
    std::vector<Vertex> vertices;
    std::vector<Triangle> triangles;
    std::vector<OpticalPiece> opticalPieces;
    bool aggregate = false; // source faces approximate an unresolved group
    uint8_t spectrum = 0; // optional coarse and fine RMS codes, three bits each

    // Compute bounds
    void computeBounds(Vec3& outMin, Vec3& outMax) const {
        if (vertices.empty()) {
            outMin = outMax = Vec3{0, 0, 0};
            return;
        }
        outMin = outMax = vertices[0].position;
        for (const auto& v : vertices) {
            outMin.x = std::min(outMin.x, v.position.x);
            outMin.y = std::min(outMin.y, v.position.y);
            outMin.z = std::min(outMin.z, v.position.z);
            outMax.x = std::max(outMax.x, v.position.x);
            outMax.y = std::max(outMax.y, v.position.y);
            outMax.z = std::max(outMax.z, v.position.z);
        }
    }

    // Compute smooth normals from face normals
    void computeNormals() {
        // Zero all normals
        for (auto& v : vertices) {
            v.normal = Vec3{0, 0, 0};
        }

        // Accumulate face normals to vertices
        for (const auto& tri : triangles) {
            const Vec3& p0 = vertices[tri.v0].position;
            const Vec3& p1 = vertices[tri.v1].position;
            const Vec3& p2 = vertices[tri.v2].position;

            Vec3 e1{p1.x - p0.x, p1.y - p0.y, p1.z - p0.z};
            Vec3 e2{p2.x - p0.x, p2.y - p0.y, p2.z - p0.z};
            Vec3 n = cross(e1, e2);

            vertices[tri.v0].normal.x += n.x;
            vertices[tri.v0].normal.y += n.y;
            vertices[tri.v0].normal.z += n.z;
            vertices[tri.v1].normal.x += n.x;
            vertices[tri.v1].normal.y += n.y;
            vertices[tri.v1].normal.z += n.z;
            vertices[tri.v2].normal.x += n.x;
            vertices[tri.v2].normal.y += n.y;
            vertices[tri.v2].normal.z += n.z;
        }

        // Normalize
        for (auto& v : vertices) {
            v.normal = v.normal.normalized();
        }
    }

    struct Smoothing {
        unsigned passes = 32;
        float limit = .01f;
    };

    // Relax positions toward their one-ring average. Pin open edges and
    // split seams, and bound total travel from the original mesh. Scale is
    // relative to the diameter of the sphere about the bounds center.
    void smooth(Smoothing options) {
        if (!options.passes || !options.limit || triangles.empty()) return;
        Vec3 lo, hi;
        computeBounds(lo, hi);
        const Vec3 center = (lo + hi) * .5f;
        std::vector<std::vector<uint32_t>> neighbors(vertices.size());
        for (const auto& t : triangles) {
            neighbors[t.v0].insert(neighbors[t.v0].end(), {t.v1, t.v2});
            neighbors[t.v1].insert(neighbors[t.v1].end(), {t.v2, t.v0});
            neighbors[t.v2].insert(neighbors[t.v2].end(), {t.v0, t.v1});
        }
        float radius = 0;
        std::vector<Vec3> positions, next(vertices.size());
        positions.reserve(vertices.size());
        for (size_t i = 0; i < vertices.size(); ++i) {
            const auto& p = vertices[i].position;
            positions.push_back(p);
            radius = std::max(radius, (p - center).length());
            auto& ring = neighbors[i];
            std::sort(ring.begin(), ring.end());
            // Every edge of a closed, manifold fan occurs exactly twice.
            size_t n = 0;
            for (size_t j = 0; j < ring.size(); j += 2) {
                if (ring[j] != ring[j+1] || (j && ring[j] == ring[j-1])) {
                    n = 0;
                    break;
                }
                ring[n++] = ring[j];
            }
            ring.resize(n);
        }
        const float limit = 2 * radius * options.limit;
        if (limit <= 0) return;
        for (unsigned pass = 0; pass < options.passes; ++pass) {
            for (size_t i = 0; i < positions.size(); ++i) {
                next[i] = positions[i];
                if (neighbors[i].empty()) continue;
                Vec3 sum;
                for (auto j : neighbors[i]) sum = sum + positions[j];
                next[i] = positions[i] * .5f + sum * (.5f / neighbors[i].size());
            }
            positions.swap(next);
        }
        for (size_t i = 0; i < vertices.size(); ++i) {
            auto& original = vertices[i].position;
            const Vec3 delta = positions[i] - original;
            original = original + delta * (limit / std::sqrt(limit * limit + dot(delta, delta)));
        }
        computeNormals();
    }

    // Convert to GPU format
    std::vector<GPUVertex> toGPUVertices() const {
        std::vector<GPUVertex> gpu;
        gpu.reserve(vertices.size());
        for (const auto& v : vertices) {
            gpu.push_back({
                v.position.x, v.position.y, v.position.z,
                v.normal.x, v.normal.y, v.normal.z,
                v.u, v.v
            });
        }
        return gpu;
    }

    std::vector<GPUTriangle> toGPUTriangles() const {
        std::vector<GPUTriangle> gpu;
        gpu.reserve(triangles.size());
        for (const auto& t : triangles) {
            gpu.push_back({t.v0, t.v1, t.v2, t.materialId});
        }
        return gpu;
    }

    // Diffuse and emissive color of a material library entry, with the path
    // of the image that multiplies the diffuse color, if any. A triangle's
    // materialId indexes this list until the scene assigns its own IDs.
    struct FileMaterial {
        std::string name;
        Vec3 diffuse{.8f, .8f, .8f}, emission;
        std::string image, mask;
        float through = 0; // from a line "translucent .5", which only Ray reads
    };
    std::vector<FileMaterial> fileMaterials;
    std::vector<std::string> missingLibraries;
    bool authoredNormals = false;

    static std::string trimmed(const std::string& text) {
        const auto first = text.find_first_not_of(" \t\r"), last = text.find_last_not_of(" \t\r");
        return first == std::string::npos ? "" : text.substr(first, last - first + 1);
    }

    // Names run to the end of the line and may contain spaces.
    static std::string restOfLine(std::istream& in) {
        std::string text;
        std::getline(in, text);
        return trimmed(text);
    }

    // The file name of a map statement. It may contain spaces and Windows
    // separators. Options and their values come first and are skipped.
    static std::string mapFile(std::string text) {
        auto trim = [&] { text = trimmed(text); };
        // Remove the first word, but never the whole name.
        auto drop = [&](auto&& matches) {
            const auto end = text.find_first_of(" \t");
            if (end == std::string::npos || !matches(text.substr(0, end))) return false;
            text.erase(0, end);
            trim();
            return true;
        };
        auto number = [](const std::string& word) { return readNumber(word, std::chars_format::general).has_value(); };
        static const std::map<std::string, int> words{
            {"-blendu", 1}, {"-blendv", 1}, {"-cc", 1}, {"-clamp", 1}, {"-imfchan", 1}, {"-type", 1},
            {"-bm", 0}, {"-boost", 0}, {"-mm", 0}, {"-o", 0}, {"-s", 0}, {"-t", 0}, {"-texres", 0}};
        trim();
        for (int values = 0; drop([&](const std::string& word) {
                 const auto option = words.find(word);
                 if (option != words.end()) values = option->second;
                 return option != words.end();
             });) {
            if (values) drop([](const auto&) { return true; });
            else for (int i = 0; i < 3 && drop(number); ++i) {}
        }
        std::replace(text.begin(), text.end(), '\\', '/');
        return text;
    }

    static bool loadMTL(const std::string& path, std::vector<FileMaterial>& list) {
        std::ifstream file(path);
        if (!file.is_open()) return false;
        std::string line;
        FileMaterial* current = nullptr;
        while (std::getline(file, line)) {
            std::istringstream in(line);
            std::string key;
            in >> key;
            if (key == "newmtl") {
                const std::string name = restOfLine(in);
                auto it = std::find_if(list.begin(), list.end(), [&](const auto& m) { return m.name == name; });
                current = it == list.end() ? &list.emplace_back() : &*it;
                current->name = name;
            } else if (current && (key == "map_Kd" || key == "map_d")) {
                std::string name = mapFile(restOfLine(in));
                const auto slash = path.find_last_of("/\\");
                if (!name.empty() && name[0] != '/' && slash != std::string::npos)
                    name = path.substr(0, slash + 1) + name;
                (key == "map_d" ? current->mask : current->image) = name;
            } else if (current && key == "translucent") {
                in >> current->through;
            } else if (current && (key == "Kd" || key == "Ke")) {
                Vec3 c;
                if (in >> c.x >> c.y >> c.z) (key == "Kd" ? current->diffuse : current->emission) = c;
            }
        }
        return true;
    }

    // Average normals only across edges flatter than the crease angle, so a
    // wall and floor sharing vertices keep their own directions. Normals
    // that came with the file stay as they are.
    void computeCreaseNormals(float degrees) {
        const float limit = std::cos(degrees * 3.14159265f / 180);
        std::map<std::tuple<float, float, float>, std::vector<uint32_t>> around;
        std::vector<Vec3> face(triangles.size());
        for (uint32_t i = 0; i < triangles.size(); ++i) {
            const auto& t = triangles[i];
            const Vec3 a = vertices[t.v0].position, b = vertices[t.v1].position, c = vertices[t.v2].position;
            face[i] = cross(b - a, c - a);
            for (const auto& p : {a, b, c}) around[{p.x, p.y, p.z}].push_back(i);
        }
        std::vector<Vertex> split;
        split.reserve(3 * triangles.size());
        for (uint32_t i = 0; i < triangles.size(); ++i)
            for (uint32_t* id : {&triangles[i].v0, &triangles[i].v1, &triangles[i].v2}) {
                Vertex v = vertices[*id];
                if (authoredNormals && v.normal.length() > 0) {
                    *id = uint32_t(split.size());
                    split.push_back(v);
                    continue;
                }
                const Vec3 own = face[i].normalized();
                Vec3 sum;
                for (uint32_t j : around[{v.position.x, v.position.y, v.position.z}])
                    if (dot(own, face[j].normalized()) > limit) sum = sum + face[j];
                v.normal = sum.length() > 0 ? sum.normalized() : own;
                *id = uint32_t(split.size());
                split.push_back(v);
            }
        vertices = std::move(split);
    }

    // Read positions, normals, texture coordinates, faces and materials.
    static Mesh loadOBJ(const std::string& path, uint32_t materialId = 0) {
        Mesh mesh;
        std::ifstream file(path);
        if (!file.is_open()) {
            return mesh;
        }

        std::vector<Vec3> positions;
        std::vector<Vec3> normals;
        std::vector<std::pair<float, float>> uvs;
        // reuse a vertex per unique (v,vt,vn) triple; shared positions then
        // get smooth averaged normals instead of per-face duplicates
        std::map<std::tuple<uint32_t, uint32_t, uint32_t>, uint32_t> seen;

        // Hints may precede their faces. Bound storage independently of
        // the declared indices and validate the complete set after reading.
        const char* badHint = nullptr;
        bool seenSpectrum = false, seenAggregate = false;
        std::string line;
        while (std::getline(file, line)) {
            std::istringstream iss(line);
            std::string prefix;
            iss >> prefix;

            if (prefix == "#") {
                if (!(iss >> prefix)) continue;
                auto number = [&](uint32_t& out) {
                    std::string word;
                    if (!(iss >> word)) return false;
                    const auto end = word.data() + word.size();
                    const auto result = std::from_chars(word.data(), end, out);
                    return result.ec == std::errc{} && result.ptr == end;
                };
                if (prefix == "ray-aggregate-v1") {
                    mesh.aggregate = !seenAggregate && !(iss >> prefix);
                    seenAggregate = true;
                    continue;
                }
                if (prefix == "ray-spectrum-v1") {
                    uint32_t broad, fine;
                    mesh.spectrum = !seenSpectrum && number(broad) && number(fine) &&
                        broad < 8 && fine < 8 && !(iss >> prefix) ? uint8_t(broad | (fine << 3)) : 0;
                    seenSpectrum = true;
                    continue;
                }
                if (badHint || prefix != "ray-piece-v1") continue;
                OpticalPiece hint{};
                const auto& hints = mesh.opticalPieces;
                if (!number(hint.first) || !number(hint.count) || !hint.count || (iss >> prefix))
                    badHint = "expected FIRST and positive COUNT";
                else if (hints.size() >= 65536) badHint = "more than 65536 groups";
                else if (!hints.empty() && uint64_t(hints.back().first) + hints.back().count > hint.first)
                    badHint = "unordered or overlapping ranges";
                else mesh.opticalPieces.push_back(hint);
            }
            else if (prefix == "v") {
                float x, y, z;
                iss >> x >> y >> z;
                positions.push_back({x, y, z});
            }
            else if (prefix == "vn") {
                float x, y, z;
                iss >> x >> y >> z;
                normals.push_back({x, y, z});
            }
            else if (prefix == "vt") {
                float u, v;
                iss >> u >> v;
                uvs.push_back({u, v});
            }
            else if (prefix == "mtllib") {
                const auto slash = path.find_last_of("/\\");
                const std::string folder = slash == std::string::npos ? "" : path.substr(0, slash + 1);
                const std::string names = restOfLine(iss);
                // One name with spaces, or several names.
                if (!loadMTL(folder + names, mesh.fileMaterials)) {
                    std::istringstream words(names);
                    std::vector<std::string> missing;
                    size_t count = 0;
                    for (std::string name; words >> name; ++count)
                        if (!loadMTL(folder + name, mesh.fileMaterials)) missing.push_back(folder + name);
                    if (missing.size() == count) missing = {folder + names};
                    mesh.missingLibraries.insert(mesh.missingLibraries.end(), missing.begin(), missing.end());
                }
            }
            else if (prefix == "usemtl") {
                const std::string name = restOfLine(iss);
                auto& list = mesh.fileMaterials;
                auto it = std::find_if(list.begin(), list.end(), [&](const auto& m) { return m.name == name; });
                materialId = uint32_t(it - list.begin());
                if (it == list.end()) { list.emplace_back(); list.back().name = name; }
            }
            else if (prefix == "f") {
                // Parse face - handles v, v/vt, v/vt/vn, v//vn formats
                std::vector<uint32_t> faceVerts;
                std::string vertStr;

                while (iss >> vertStr) {
                    uint32_t vi = 0, ti = 0, ni = 0;
                    // Negative indices count back from the latest vertex.
                    auto index = [](const std::string& text, size_t count) {
                        const long i = std::stol(text);
                        return uint32_t(i < 0 ? std::max(0l, long(count) + 1 + i) : i);
                    };

                    // Parse vertex index
                    size_t slash1 = vertStr.find('/');
                    if (slash1 == std::string::npos) {
                        vi = index(vertStr, positions.size());
                    } else {
                        vi = index(vertStr.substr(0, slash1), positions.size());
                        size_t slash2 = vertStr.find('/', slash1 + 1);
                        if (slash2 != std::string::npos) {
                            if (slash2 > slash1 + 1) {
                                ti = index(vertStr.substr(slash1 + 1, slash2 - slash1 - 1), uvs.size());
                            }
                            if (slash2 + 1 < vertStr.size()) {
                                ni = index(vertStr.substr(slash2 + 1), normals.size());
                            }
                        } else if (slash1 + 1 < vertStr.size()) {
                            ti = index(vertStr.substr(slash1 + 1), uvs.size());
                        }
                    }

                    if (!vi || vi > positions.size())
                        throw std::runtime_error("Face refers to a missing vertex in " + path);
                    // OBJ indices are 1-based
                    auto key = std::make_tuple(vi, ti, ni);
                    auto it = seen.find(key);
                    if (it != seen.end()) {
                        faceVerts.push_back(it->second);
                    } else {
                        Vertex v;
                        v.position = positions[vi - 1];
                        v.normal = (ni > 0 && ni <= normals.size()) ? normals[ni - 1] : Vec3{0, 0, 0};
                        v.u = (ti > 0 && ti <= uvs.size()) ? uvs[ti - 1].first : 0;
                        v.v = (ti > 0 && ti <= uvs.size()) ? uvs[ti - 1].second : 0;

                        uint32_t idx = static_cast<uint32_t>(mesh.vertices.size());
                        mesh.vertices.push_back(v);
                        seen.emplace(key, idx);
                        faceVerts.push_back(idx);
                    }
                }

                // Triangulate face (fan triangulation)
                for (size_t i = 2; i < faceVerts.size(); i++) {
                    mesh.triangles.push_back({
                        faceVerts[0], faceVerts[i - 1], faceVerts[i], materialId
                    });
                }
            }
        }

        for (const auto& hint : mesh.opticalPieces) {
            if (badHint) break;
            const uint64_t end = uint64_t(hint.first) + hint.count;
            if (end > mesh.triangles.size()) {
                badHint = "range exceeds triangle count";
                break;
            }
            const auto first = mesh.triangles.begin() + hint.first;
            if (std::any_of(first + 1, first + hint.count,
                            [&](const Triangle& t) { return t.materialId != first->materialId; }))
                badHint = "range crosses materials";
        }
        if (badHint) {
            std::fprintf(stderr, "Ignoring all ray-piece-v1 hints in %s (%s). Using mesh triangles.\n", path.c_str(), badHint);
            mesh.opticalPieces.clear();
        }

        // Compute normals if not provided
        bool hasNormals = false;
        for (const auto& v : mesh.vertices) {
            if (v.normal.x != 0 || v.normal.y != 0 || v.normal.z != 0) {
                hasNormals = true;
                break;
            }
        }
        mesh.authoredNormals = hasNormals;
        if (!hasNormals) {
            mesh.computeNormals();
        }

        return mesh;
    }

    // Create simple box mesh
    static Mesh createBox(float halfX, float halfY, float halfZ, uint32_t materialId = 0) {
        Mesh mesh;

        // 8 vertices
        Vec3 corners[8] = {
            {-halfX, -halfY, -halfZ}, {+halfX, -halfY, -halfZ},
            {+halfX, +halfY, -halfZ}, {-halfX, +halfY, -halfZ},
            {-halfX, -halfY, +halfZ}, {+halfX, -halfY, +halfZ},
            {+halfX, +halfY, +halfZ}, {-halfX, +halfY, +halfZ}
        };

        // 6 faces, 2 triangles each
        int faces[6][4] = {
            {0, 1, 2, 3}, // back
            {5, 4, 7, 6}, // front
            {4, 0, 3, 7}, // left
            {1, 5, 6, 2}, // right
            {3, 2, 6, 7}, // top
            {4, 5, 1, 0}  // bottom
        };
        Vec3 normals[6] = {
            {0, 0, -1}, {0, 0, 1}, {-1, 0, 0}, {1, 0, 0}, {0, 1, 0}, {0, -1, 0}
        };

        for (int f = 0; f < 6; f++) {
            uint32_t base = static_cast<uint32_t>(mesh.vertices.size());
            for (int i = 0; i < 4; i++) {
                Vertex v;
                v.position = corners[faces[f][i]];
                v.normal = normals[f];
                v.u = (i == 1 || i == 2) ? 1.0f : 0.0f;
                v.v = (i == 2 || i == 3) ? 1.0f : 0.0f;
                mesh.vertices.push_back(v);
            }
            mesh.triangles.push_back({base, base + 1, base + 2, materialId});
            mesh.triangles.push_back({base, base + 2, base + 3, materialId});
        }

        return mesh;
    }
};

} // namespace parametric
