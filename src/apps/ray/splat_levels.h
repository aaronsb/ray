#pragma once
// Ever coarser Gaussian sets for one mesh. Level 0 has a Gaussian per flat
// piece, such as a leaf. Each further level merges groups of four and keeps
// their total area, place, spread and the directions they face.
#include "../../parametric/mesh/optical_piece.h"
#include <QVector3D>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <utility>
#include <vector>

// Octahedral, as primaryNormal in primary.glsl reads it.
inline uint32_t packNormal(QVector3D n) {
    n /= std::max(1e-20f, std::abs(n.x()) + std::abs(n.y()) + std::abs(n.z()));
    float x = n.x(), y = n.y();
    if (n.z() < 0) {
        x = (1 - std::abs(n.y())) * (n.x() >= 0 ? 1 : -1);
        y = (1 - std::abs(n.x())) * (n.y() >= 0 ? 1 : -1);
    }
    auto pack = [](float v) { return uint32_t(uint16_t(int16_t(std::lround(std::clamp(v, -1.f, 1.f) * 32767)))); };
    return pack(x) | pack(y) << 16;
}

struct SplatLevels {
    // Preserve the optical role even if two layers share a material.
    // Survey sheets follow the bed. Grouped ground cover keeps its volume.
    enum class Layer : uint8_t { Object, Sheet, Ground };
    // As in field/levels.glsl
    struct Splat {
        float at[3];
        float area;     // of one side, in the mesh's own units
        float shape[6]; // covariance xx xy xz yy yz zz
        uint32_t normal; // packed, the main direction
        float spread;    // 0 all face one way, 1 any way, and above 1 normal holds what forest_density.h says
        uint32_t material;
        bool lowCover() const { return spread >= 3.f; }
        uint32_t below = 0; // first splat three levels finer times 128, plus how many
    };
    static_assert(sizeof(Splat) == 56);
    // Only profiled samples pay the small precision loss in facing.
    // Keep the storage stride, hierarchy offsets and area exact.
    static float encodeSpread(float spread, uint8_t spectrum) {
        return spectrum ? -(float(spectrum) + .5f*spread) : spread;
    }
    struct Level {
        uint32_t first, count;
        float sigma; // typical width, for choosing by size on screen
    };
    std::vector<Splat> splats;
    std::vector<Level> levels;
    uint32_t opticalPieces = 0, groupedTriangles = 0;
    float shadowAreaScale = 1; // CPU light maps can use a different projected area from the display

    struct Piece {
        QVector3D at;
        Layer layer = Layer::Object;
        uint8_t spectrum = 0;
        double area = 0;
        std::array<double, 6> cov{}, facing{}; // facing sums area * n nT
    };
    struct Triangle {
        QVector3D a, b, c;
        uint32_t material;
    };

    static Piece piece(const Triangle& t) {
        Piece p;
        p.at = (t.a + t.b + t.c) / 3;
        const auto n = QVector3D::crossProduct(t.b - t.a, t.c - t.a);
        p.area = .5 * n.length();
        const auto u = n.normalized();
        for (int i = 0, k = 0; i < 3; ++i)
            for (int j = i; j < 3; ++j, ++k) {
                for (const auto& v : {t.a, t.b, t.c}) p.cov[k] += (v - p.at)[i] * (v - p.at)[j] / 12.;
                p.facing[k] = p.area * u[i] * u[j];
            }
        return p;
    }
    // For an authored range, read the final, possibly bent triangles
    // twice rather than allocating a second array proportional to its size.
    template <class Read> static Piece moments(size_t n, Read read) {
        Piece out;
        double x[3]{}, bands[2]{};
        for (size_t i = 0; i < n; ++i) {
            const auto& p = read(i);
            out.layer = i == 0 || out.layer == p.layer ? p.layer : Layer::Object;
            out.area += p.area;
            if (p.spectrum) {
                bands[0] += p.area * (p.spectrum & 7);
                bands[1] += p.area * (p.spectrum >> 3);
            }
            for (int j = 0; j < 3; ++j) x[j] += p.area * p.at[j];
            for (int k = 0; k < 6; ++k) out.facing[k] += p.facing[k];
        }
        if (!(out.area > 0)) return {};
        if (bands[0] || bands[1])
            out.spectrum = uint8_t(std::lround(bands[0]/out.area) | (std::lround(bands[1]/out.area) << 3));
        out.at = QVector3D(float(x[0] / out.area), float(x[1] / out.area), float(x[2] / out.area));
        for (size_t i = 0; i < n; ++i) {
            const auto& p = read(i);
            const auto d = p.at - out.at;
            for (int a = 0, k = 0; a < 3; ++a)
                for (int b = a; b < 3; ++b, ++k) out.cov[k] += p.area / out.area * (p.cov[k] + double(d[a]) * d[b]);
        }
        return out;
    }
    static Piece merge(const Piece* p, size_t n) {
        return moments(n, [p](size_t i) -> const Piece& { return p[i]; });
    }

    // Order the pieces so that each run of 4^k of them makes one good splat.
    // A splat can be long or flat, so of several ways to cut a group in two
    // the best leaves halves that are thin. This keeps limbs apart.
    static void arrange(Piece* p, size_t n) {
        if (n <= 4) return;
        size_t block = 4;
        while (block * 4 < n) block *= 4;
        const size_t half = std::max<size_t>(1, (n / 2 + block / 2) / block) * block;
        if (half >= n) return arrange(p, block), arrange(p + block, n - block);
        // Large groups are round whatever the cut, so only small ones try.
        QVector3D cuts[6] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
        int tries = 3;
        if (n <= 4096) {
            const auto axes = shape(p, n).second;
            for (const auto& a : axes) cuts[tries++] = a;
        } else {
            QVector3D lo = p[0].at, hi = lo;
            for (size_t i = 1; i < n; ++i)
                for (int j = 0; j < 3; ++j) lo[j] = std::min(lo[j], p[i].at[j]), hi[j] = std::max(hi[j], p[i].at[j]);
            const auto size = hi - lo;
            cuts[0] = cuts[size.x() > size.y() && size.x() > size.z() ? 0 : size.y() > size.z() ? 1 : 2];
            tries = 1;
        }
        auto cut = [&](const QVector3D& d) {
            std::nth_element(p, p + half, p + n, [&](const Piece& a, const Piece& b) {
                return QVector3D::dotProduct(a.at, d) < QVector3D::dotProduct(b.at, d);
            });
        };
        int best = 0, last = 0;
        for (double least = 1e300; last < tries; ++last) {
            if (tries == 1) break;
            cut(cuts[last]);
            const double cost = half * shape(p, half).first + (n - half) * shape(p + half, n - half).first;
            if (cost < least) least = cost, best = last;
        }
        if (best != last - 1) cut(cuts[best]);
        arrange(p, half);
        arrange(p + half, n - half);
    }

    // The footprint of a group, as the area of its two larger sides plus some
    // for its length, and its axes from long to short.
    static std::pair<double, std::array<QVector3D, 3>> shape(const Piece* p, size_t n) {
        const auto all = merge(p, n);
        double m[3][3] = {{all.cov[0], all.cov[1], all.cov[2]}, {all.cov[1], all.cov[3], all.cov[4]}, {all.cov[2], all.cov[4], all.cov[5]}};
        double v[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
        // Jacobi rotations turn the covariance to its own axes.
        for (int round = 0; round < 4; ++round)
            for (int a = 0; a < 2; ++a)
                for (int b = a + 1; b < 3; ++b) {
                    if (std::abs(m[a][b]) < 1e-15) continue;
                    const double turn = .5 * std::atan2(2 * m[a][b], m[b][b] - m[a][a]), c = std::cos(turn), s = std::sin(turn);
                    for (auto& row : m) { const double x = row[a], y = row[b]; row[a] = c * x - s * y, row[b] = s * x + c * y; }
                    for (int k = 0; k < 3; ++k) { const double x = m[a][k], y = m[b][k]; m[a][k] = c * x - s * y, m[b][k] = s * x + c * y; }
                    for (auto& row : v) { const double x = row[a], y = row[b]; row[a] = c * x - s * y, row[b] = s * x + c * y; }
                }
        std::array<int, 3> order{0, 1, 2};
        std::sort(order.begin(), order.end(), [&](int a, int b) { return m[a][a] > m[b][b]; });
        std::array<QVector3D, 3> axes;
        double w[3];
        for (int i = 0; i < 3; ++i) {
            const int k = order[i];
            axes[i] = QVector3D(float(v[0][k]), float(v[1][k]), float(v[2][k]));
            w[i] = std::sqrt(std::max(0., m[k][k]));
        }
        return {w[0] * w[1] + w[1] * w[2] + w[0] * w[2], axes};
    }

    // Ranges have been checked against this mesh at OBJ load. Uncovered
    // faces retain the original pairing rule, up to the next group boundary.
    template <class Pack> void build(const std::vector<Triangle>& triangles, Pack&& packNormal,
                                     const std::vector<parametric::OpticalPiece>& groups = {}) {
        std::map<uint32_t, std::vector<Piece>> pieces;
        auto next = groups.begin();
        for (size_t i = 0; i < triangles.size(); ++i) {
            const auto& t = triangles[i];
            if (next != groups.end() && i == next->first) {
                const size_t count = next->count;
                ++next;
                const auto p = moments(count, [&](size_t j) { return piece(triangles[i + j]); });
                if (p.area > 0) {
                    pieces[t.material].push_back(p);
                    ++opticalPieces;
                    groupedTriangles += uint32_t(count);
                }
                i += count - 1;
                continue;
            }
            Piece p = piece(t);
            // The two halves of a flat quad are one piece.
            if (i + 1 < triangles.size() && (next == groups.end() || i + 1 < next->first) &&
                triangles[i + 1].material == t.material) {
                const auto& u = triangles[i + 1];
                int shared = 0;
                for (const auto& v : {t.a, t.b, t.c})
                    for (const auto& w : {u.a, u.b, u.c}) shared += v == w;
                if (shared == 2) {
                    const Piece both[] = {p, piece(u)};
                    p = merge(both, 2);
                    ++i;
                }
            }
            if (p.area > 0) pieces[t.material].push_back(p);
        }
        build(pieces, packNormal);
    }

    // Levels over pieces of any kind, by material.
    template <class Pack> void build(std::map<uint32_t, std::vector<Piece>>& pieces, Pack&& packNormal) {
        // A run points three levels back. Keep its children in the same
        // layer through every reduction, even at the coarsest level.
        struct Batch {
            uint32_t material;
            std::vector<Piece> list;
            std::array<uint32_t, 3> sizes{};
        };
        std::vector<Batch> batches;
        batches.reserve(pieces.size());
        for (auto& [material, list] : pieces) {
            if (list.empty()) continue;
            const auto layer = list.front().layer;
            if (std::all_of(list.begin(), list.end(), [layer](const Piece& p) { return p.layer == layer; })) {
                batches.push_back({material, std::move(list)});
            } else {
                for (auto role : {Layer::Object, Layer::Sheet, Layer::Ground}) {
                    Batch batch{material, {}};
                    for (const auto& p : list) if (p.layer == role) batch.list.push_back(p);
                    if (!batch.list.empty()) batches.push_back(std::move(batch));
                }
                list.clear();
            }
        }
        for (auto& batch : batches) arrange(batch.list.data(), batch.list.size());
        for (bool more = true; more;) {
            Level level{uint32_t(splats.size()), 0, 0};
            double sigma = 0, area = 0;
            for (const auto& [material, list, sizes] : batches)
                for (const auto& p : list) {
                    splats.push_back(pack(p, material, packNormal));
                    sigma += p.area * std::sqrt((p.cov[0] + p.cov[3] + p.cov[5]) / (levels.empty() ? 2 : 3));
                    area += p.area;
                }
            level.count = uint32_t(splats.size()) - level.first;
            // Runs of 64 keep their order, one material after the other.
            if (levels.size() >= 3) {
                const auto &fine = levels[levels.size() - 3];
                uint32_t next = fine.first, at = level.first;
                for (const auto& [material, list, sizes] : batches) {
                    uint32_t left = sizes[levels.size() % 3];
                    for (size_t i = 0; i < list.size(); ++i, ++at) {
                        const uint32_t n = std::min(64u, left);
                        splats[at].below = next * 128 + n;
                        next += n;
                        left -= n;
                    }
                }
            }
            for (auto& batch : batches) batch.sizes[levels.size() % 3] = uint32_t(batch.list.size());
            level.sigma = float(sigma / area);
            levels.push_back(level);
            more = false;
            for (auto& batch : batches) {
                auto& list = batch.list;
                if (list.size() <= 1) continue;
                more = true;
                std::vector<Piece> next;
                for (size_t i = 0; i < list.size(); i += 4) next.push_back(merge(&list[i], std::min<size_t>(4, list.size() - i)));
                list = std::move(next);
            }
        }
    }

  private:
    template <class Pack> static Splat pack(const Piece& p, uint32_t material, Pack&& packNormal) {
        Splat s{};
        for (int i = 0; i < 3; ++i) s.at[i] = p.at[i];
        for (int k = 0; k < 6; ++k) s.shape[k] = float(p.cov[k]);
        s.area = float(p.area);
        s.material = material;
        // The main direction is the strongest axis of the facing sums.
        std::array<double, 6> m;
        for (int k = 0; k < 6; ++k) m[k] = p.facing[k] / p.area;
        auto apply = [&](const QVector3D& v) {
            return QVector3D(float(m[0] * v.x() + m[1] * v.y() + m[2] * v.z()), float(m[1] * v.x() + m[3] * v.y() + m[4] * v.z()),
                             float(m[2] * v.x() + m[4] * v.y() + m[5] * v.z()));
        };
        QVector3D n = m[0] > m[3] && m[0] > m[5] ? QVector3D(1, .1f, .1f) : m[3] > m[5] ? QVector3D(.1f, 1, .1f) : QVector3D(.1f, .1f, 1);
        for (int i = 0; i < 24; ++i) n = apply(n).normalized();
        const float strongest = QVector3D::dotProduct(n, apply(n));
        if (p.layer == Layer::Object)
            s.spread = encodeSpread(std::clamp(1.5f * (1 - strongest), 0.f, 1.f), p.spectrum);
        else
            s.spread = (p.layer == Layer::Sheet ? 3.f : 4.f) + p.spectrum/128.f;
        s.normal = packNormal(n);
        return s;
    }
};

// The levels of a mesh, or of a group of Gaussians already in its place.
struct LevelAsset {
    struct Part { uint32_t first, count; };
    std::vector<SplatLevels::Level> levels;
    std::vector<std::vector<Part>> parts; // of each level, where it does not lie in one piece

    // To draw a level the shader goes through the groups of a coarser one that
    // stand for it, or through the level itself near the top. Says where they lie.
    template <class Each> void groupsOf(size_t level, Each&& each) const {
        const bool alone = level + 3 >= levels.size();
        const size_t from = alone ? level : level + 3;
        if (parts.empty()) each(levels[from].first, levels[from].count, alone);
        else for (const auto& part : parts[from]) each(part.first, part.count, alone);
    }
    QVector3D center;
    float radius = 0;
    bool soft = false;
    // Keep the size used for picking detail separate from the extent of the
    // soft edges. A sheet may cover the view with every center outside it.
    float cloudRadius = 0;
    float fieldArea = 0; // summed mesh area in a small-only surface page
    void boundCloud(const SplatLevels& built, const QVector3D& middle) {
        cloudRadius = radius;
        if (built.levels.empty()) return;
        const auto& fine = built.levels.front();
        for (uint32_t i = fine.first; i < fine.first + fine.count; ++i) {
            const auto& s = built.splats[i];
            const float spread = std::sqrt(s.shape[0] + s.shape[3] + s.shape[5]);
            const QVector3D at(s.at[0], s.at[1], s.at[2]);
            cloudRadius = std::max(cloudRadius, (at - middle).length() + 4.2f * spread);
        }
    }
};
