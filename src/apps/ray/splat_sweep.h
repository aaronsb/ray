#pragma once

#include "ray_renderer.h"
#include <QImage>
#include <cmath>
#include <deque>

// Direction is camera -> sample in the PLY frame, as in splat_vertex.vert.
// Keep centered moments online, so a long sweep needs no per-view images.
struct SplatAppearance {
    using V = QVector3D;
    V color, direction;
    V covariance[3], response[3];
    float weight = 0, support = 0;

    void observe(V d, V rgb, float incidence, float priority) {
        const float w = incidence * priority;
        support += incidence;
        const V delta = d - direction;
        weight += w;
        direction += delta * (w / weight);
        color += (rgb - color) * (w / weight);
        for (int i = 0; i < 3; ++i) {
            covariance[i] += (d - direction) * (w * delta[i]);
            response[i] += (rgb - color) * (w * delta[i]);
        }
    }

    // Fit rgb = intercept + slope . direction. Ridge regularization keeps
    // a single observation constant and damps poorly observed directions.
    void encode(float* dc, unsigned rest) const {
        V intercept = color;
        if (rest && support > 0) {
            V a = covariance[0], b = covariance[1], c = covariance[2];
            const float ridge = .08f * support;
            a[0] += ridge;
            b[1] += ridge;
            c[2] += ridge;
            const V u = V::crossProduct(b, c), v = V::crossProduct(c, a), w = V::crossProduct(a, b);
            const float det = V::dotProduct(a, u);
            for (int channel = 0; channel < 3; ++channel) {
                V slope = (u * response[0][channel] + v * response[1][channel] + w * response[2][channel]) / det;
                intercept[channel] -= V::dotProduct(slope, direction);
                float* sh = dc + 3 + channel * (rest / 3);
                sh[0] = -slope.y() / .488602512f;
                sh[1] =  slope.z() / .488602512f;
                sh[2] = -slope.x() / .488602512f;
            }
        }
        for (int i = 0; i < 3; ++i) dc[i] = (intercept[i] - .5f) / .282094792f;
    }
};

struct SplatSweep {
    using V = QVector3D;
    struct Sample {
        V position, normal, ray;
        float sigma;
        SplatAppearance appearance;
    };
    std::deque<Sample> samples;
    // Leave space for later reveals, even when the first view includes
    // an infinite floor. This bounds the temporary CPU accumulator.
    static constexpr size_t capacity = 4 * 1024 * 1024;

    template<class Rotate>
    bool collect(const RayCamera& camera, const QImage& image, const float* hits,
                 int index, int views, size_t limit, Rotate toFile) {
        const int width = image.width(), height = image.height();
        const float pixel = camera.filmScale / height;
        const auto forward = camera.forward(), right = camera.right(), down = -camera.up();
        float x, y, z;
        camera.getPosition(x, y, z);
        const V eye(x,y,z);
        auto ray = [&](int i, int j) {
            return forward + pixel * ((i + .5f - width * .5f) * right + (j + .5f - height * .5f) * down);
        };
        auto color = [&](int i, int j) {
            const auto* p = image.constScanLine(j) + 4 * i;
            return V(p[0], p[1], p[2]) / 255.f;
        };
        std::vector<uint8_t> covered(size_t(width) * height);
        // Preserve two complementary reference images when fitting highly
        // directional surfaces. Keep regularization tied to actual support.
        const float priority = index == 0 || index * 2 == views ? float(views) : 1.f;
        size_t reused = 0;
        for (auto& s : samples) {
            const V delta = s.position - eye;
            const float depth = V::dotProduct(delta, forward);
            if (depth <= .01f) continue;
            const float unit = pixel * depth;
            const float u = width * .5f + V::dotProduct(delta, right) / unit;
            const float v = height * .5f + V::dotProduct(delta, down) / unit;
            if (!(u >= 0 && u < width && v >= 0 && v < height)) continue;
            // Only update through an observed surface. A sloping plane
            // can have different axial depths at neighboring pixel centers.
            auto matches = [&](int i, int j) {
                const auto* h = hits + 4 * (j * width + i);
                if (!(h[0] > 0) || std::abs(h[0] - depth) > 8.f * unit ||
                    V::dotProduct(s.normal, V(h[1],h[2],h[3])) < .94f) return false;
                return std::abs(V::dotProduct(s.normal, ray(i,j) * h[0] - delta)) < .35f * unit;
            };
            if (!matches(int(u),int(v))) continue;
            const V d = delta.normalized();
            const float incidence = std::abs(V::dotProduct(d, s.normal));
            s.appearance.observe(toFile(d), color(int(u),int(v)), std::max(.1f, incidence), priority);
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
            if (!covered[k] && hits[4*k] > 0) ++missing;
        const size_t before = samples.size();
        if (before > std::min(limit, capacity)) return false;
        const size_t remaining = std::min(limit, capacity) - before;
        const size_t budget = remaining / std::min(views-index, index ? 8 : 4);
        if (missing && !budget) return false;
        // Sample a regular grid across the whole view if it would exhaust
        // the budget. Enlarge each new footprint to match its spacing.
        const int step = missing ? int(std::ceil(std::sqrt(double(missing) / budget))) : 1;
        for (int j = step/2; j < height; j += step)
            for (int i = step/2; i < width; i += step) {
                const int k = j*width+i;
                const auto* h = hits + 4*k;
                if (covered[k] || !(h[0] > 0 && std::isfinite(h[0]))) continue;
                if (samples.size() - before >= remaining) return false;
                const V r = ray(i,j), n = V(h[1],h[2],h[3]).normalized();
                if (n.isNull()) continue;
                Sample s{eye + h[0]*r, n, r.normalized(), .76f * step * pixel * h[0], {}};
                s.appearance.observe(toFile(s.ray), color(i,j), std::max(.1f, std::abs(V::dotProduct(n,s.ray))), priority);
                samples.push_back(s);
            }
        printf("Sweep %d/%d: %zu observations reused, %zu added, %zu collectors (step %d)\n",
               index+1, views, reused, samples.size()-before, samples.size(), step);
        return true;
    }
};
