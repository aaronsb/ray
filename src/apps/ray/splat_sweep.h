#pragma once

#include "ray_renderer.h"
#include <cmath>
#include <deque>
#include <cstring>

// The probe direction is eye -> hit, the negative of the physical outgoing
// direction. PLY evaluates its harmonics using this same sign.
struct SplatHit {
    float depth;
    uint32_t packed, surface, material;

    QVector3D normal() const {
        // Inverse of packPrimaryNormal in primary.glsl.
        float x = int16_t(packed)/32767.f, y = int16_t(packed >> 16)/32767.f;
        float z = 1.f - std::abs(x) - std::abs(y);
        float t = std::max(0.f,-z);
        return QVector3D(x-std::copysign(t,x),y-std::copysign(t,y),z).normalized();
    }
};
static_assert(sizeof(SplatHit)==16);

struct SplatProbe {
    QVector3D position;
    uint32_t surface;
    QVector3D normal;
    uint32_t material;
    QVector3D ray;
    float reach; // overwritten with packed RGBA by pass 13, alpha zero means occluded
    uint32_t result() const {
        uint32_t bits;
        std::memcpy(&bits,&reach,sizeof(bits));
        return bits;
    }
};
static_assert(sizeof(SplatProbe)==48);

struct SplatAppearance {
    using V = QVector3D;
    // Only one system lives at a time. The final three columns are the
    // right-hand sides for RGB, all sharing a Cholesky factorization.
    double system[16][19]{};
    double weight = 0, energy = 0;
    int terms;

    explicit SplatAppearance(int terms) : terms(terms) {}

    static std::array<double,16> basis(V d) {
        // Same order, normalization and signs as splat_vertex.vert.
        const double x=d.x(), y=d.y(), z=d.z();
        return {.282094792, -.488602512*y, .488602512*z, -.488602512*x,
                1.092548431*x*y, -1.092548431*y*z, .315391565*(3*z*z-1),
                -1.092548431*x*z, .546274215*(x*x-y*y),
                -.59004359*y*(3*x*x-y*y), 2.890611443*x*y*z, -.457045799*y*(5*z*z-1),
                .373176333*z*(5*z*z-3), -.457045799*x*(5*z*z-1),
                1.445305721*z*(x*x-y*y), -.59004359*x*(x*x-3*y*y)};
    }

    void observe(V ray, V rgb, float incidence) {
        const auto b = basis(ray);
        weight += incidence;
        energy += incidence*(rgb-V(.5f,.5f,.5f)).lengthSquared();
        for (int i=0; i<terms; ++i) {
            const double k = b[i] * incidence;
            for (int j=0; j<=i; ++j) system[i][j] += k*b[j];
            for (int c=0; c<3; ++c) system[i][16+c] += k*(rgb[c]-.5);
        }
    }

    bool needsRefinement() const {
        // Test unexplained RMS contrast after the first fit. The squared
        // forward solve is the reduction in regularized squared error.
        SplatAppearance copy = *this;
        float scratch[48];
        return weight<2. || (copy.encode(scratch,terms) && copy.energy > 3*.065*.065*weight);
    }

    // Minimize weighted display-space residuals plus a penalty on angular
    // variation. The DC term is free, even if only one ray was visible.
    bool encode(float* dc, int stride, double damping=.0002) {
        if (!(weight>0)) return false;
        for (int i=0; i<terms; ++i) {
            int l = i==0 ? 0 : i<4 ? 1 : i<9 ? 2 : 3;
            system[i][i] += weight*damping*l*(l+1);
            for (int j=0; j<=i; ++j) {
                double value = system[i][j];
                for (int k=0; k<j; ++k) value -= system[i][k]*system[j][k];
                if (i==j && !(value>0)) return false;
                system[i][j] = i==j ? std::sqrt(value) : value/system[j][j];
            }
            for (int c=16; c<19; ++c) {
                for (int j=0; j<i; ++j) system[i][c] -= system[i][j]*system[j][c];
                system[i][c] /= system[i][i];
                energy -= system[i][c]*system[i][c];
            }
        }
        for (int i=terms-1; i>=0; --i)
            for (int c=0; c<3; ++c) {
                double& value = system[i][16+c];
                for (int j=i+1; j<terms; ++j) value -= system[j][i]*system[j][16+c];
                value /= system[i][i];
                dc[i ? 3+c*(stride-1)+i-1 : c] = float(value);
            }
        return true;
    }
};

struct SplatSweep {
    using V = QVector3D;
    struct Sample {
        V position, normal, ray;
        float sigma;
        uint32_t surface, material;
        // Placed samples can set their own footprint axes. A null tangent
        // leaves the footprint to the viewing direction.
        V tangent;
        float across = 0;
        uint32_t face = 0; // the triangle it was cut from
    };

    // Equal solid angles in the hemisphere facing the discovery camera.
    static V direction(V facing, int i, int count, float phase=0) {
        const V axis = std::abs(facing.y()) < .9f ? V(0,1,0) : V(1,0,0);
        const V u = V::crossProduct(axis,facing).normalized();
        const V v = V::crossProduct(facing,u);
        const float z = (i+.5f)/count, phi = phase+i*2.39996323f;
        return -z*facing - std::sqrt(1.f-z*z)*(std::cos(phi)*u + std::sin(phi)*v);
    }

    std::deque<Sample> samples;
    // Leave space for later reveals, even when the first view includes
    // an infinite floor. This bounds the temporary CPU accumulator.
    static constexpr size_t capacity = 4 * 1024 * 1024;

    bool collect(const RayCamera& camera, QSize size, const SplatHit* hits,
                 int index, int views, size_t limit) {
        const int width = size.width(), height = size.height();
        const float pixel = camera.filmScale / height;
        const auto forward = camera.forward(), right = camera.right(), down = -camera.up();
        float x, y, z;
        camera.getPosition(x, y, z);
        const V eye(x,y,z);
        auto ray = [&](int i, int j) {
            return forward + pixel * ((i + .5f - width * .5f) * right + (j + .5f - height * .5f) * down);
        };
        std::vector<uint8_t> covered(size_t(width) * height);
        size_t reused = 0;
        for (auto& s : samples) {
            const V delta = s.position - eye;
            const float depth = V::dotProduct(delta, forward);
            if (depth <= .01f) continue;
            const float unit = pixel * depth;
            const float u = width * .5f + V::dotProduct(delta, right) / unit;
            const float v = height * .5f + V::dotProduct(delta, down) / unit;
            if (!(u >= 0 && u < width && v >= 0 && v < height)) continue;
            // Reuse only the same visible surface. A sloping plane
            // can have different axial depths at neighboring pixel centers.
            auto matches = [&](int i, int j) {
                const auto& h = hits[j*width+i];
                if (!(h.depth>0) || h.surface!=s.surface || h.material!=s.material ||
                    std::abs(h.depth-depth) > 8.f*unit || V::dotProduct(s.normal,h.normal()) < .94f)
                    return false;
                return std::abs(V::dotProduct(s.normal,ray(i,j)*h.depth-delta)) < .35f*unit;
            };
            if (!matches(int(u),int(v))) continue;
            ++reused;
            covered[int(v) * width + int(u)] = 1;
            // A coarser footprint may already cover several pixels. Test
            // their own planes too, to preserve narrow reveals at silhouettes.
            const float radius = std::min(3.f, s.sigma / unit);
            for (int j = std::max(0, int(std::ceil(v-.5f-radius))); j < height && j+.5f <= v+radius; ++j)
                for (int i = std::max(0, int(std::ceil(u-.5f-radius))); i < width && i+.5f <= u+radius; ++i) {
                    float du = i+.5f-u, dv = j+.5f-v;
                    if (du*du+dv*dv <= radius*radius && !covered[j*width+i] && matches(i,j))
                        covered[j*width+i] = 1;
                }
        }

        size_t missing = 0;
        for (size_t k = 0; k < covered.size(); ++k)
            if (!covered[k] && hits[k].depth > 0) ++missing;
        const size_t before = samples.size();
        if (before > limit) return false;
        const size_t remaining = limit - before;
        const size_t budget = remaining / std::min(views-index, index ? 8 : 4);
        if (missing && !budget) return false;
        // Sample a regular grid across the whole view if it would exhaust
        // the budget. Enlarge each new footprint to match its spacing.
        const int step = missing ? int(std::ceil(std::sqrt(double(missing) / budget))) : 1;
        for (int j = step/2; j < height; j += step)
            for (int i = step/2; i < width; i += step) {
                const int k = j*width+i;
                const auto& h = hits[k];
                if (covered[k] || !(h.depth>0 && std::isfinite(h.depth))) continue;
                if (samples.size() - before >= remaining) return false;
                const V r = ray(i,j);
                Sample s{eye + h.depth*r, h.normal(), r.normalized(), .76f*step*pixel*h.depth,
                         h.surface, h.material};
                samples.push_back(s);
            }
        printf("Sweep %d/%d: %zu surfaces reused, %zu added, %zu collectors (step %d)\n",
               index+1, views, reused, samples.size()-before, samples.size(), step);
        return true;
    }
};
