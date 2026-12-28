#pragma once
#include "../../parametric/lights/lights.h"
#include "epoch_spheres.h"
#include "commands.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>

// A direction in current world coordinates resolves into the static angular
// catalogue loaded with the scene. Never accumulate deltas across ticks.
struct EpochSky {
    using Vec = std::array<double,3>;
    double base = 0;
    std::vector<EpochSphere> spheres;
    std::array<Vec,3> columns{};
    Vec transform(const Vec& v) const {
        Vec out{};
        for (int i=0;i<3;++i)
            for (int j=0;j<3;++j) out[i] += columns[j][i] * v[j];
        return out;
    }
    bool valid() const {
        const auto& x = columns[0];
        const auto& y = columns[1];
        const auto& z = columns[2];
        auto dot = [](const Vec& a, const Vec& b) {return a[0]*b[0]+a[1]*b[1]+a[2]*b[2];};
        for (int i=0;i<3;++i)
            for (int j=0;j<=i;++j)
                if (!(std::abs(dot(columns[i],columns[j]) - (i==j ? 1. : 0.)) <= 1e-6)) return false;
        return std::isfinite(base) && dot(z,{x[1]*y[2]-x[2]*y[1],x[2]*y[0]-x[0]*y[2],x[0]*y[1]-x[1]*y[0]}) > 0;
    }
};

// Only the existing directional slots may change. World axes are authoritative,
// so moving the render origin between request and submission is harmless.
struct EpochLighting {
    parametric::SunLight sun;
    std::optional<parametric::GroundDirectional> extra;
    std::optional<EpochSky> sky;
    int blendMs = 0; // optional wall duration of a short surface segment

    // The shared command table checks count, types, finite values and ranges
    // before dispatch. Validate both directions before publishing either.
    static std::optional<EpochLighting> read(const QJsonArray& a,
                                            const parametric::LightList& loaded, QString& reason) {
        const auto refuse = [&](const char* why) {
            reason = QString::fromLatin1(why);
            return std::nullopt;
        };
        const bool pair = a[0] == "epoch-lights";
        if (pair != loaded.directional.has_value())
            return refuse("Use epoch-lights for two directional sources and epoch-sun for one.");
        const auto direction = [&](int first, auto& toward) {
            const double length = std::hypot(a[first].toDouble(), a[first+1].toDouble(), a[first+2].toDouble());
            if (!std::isfinite(length) || std::abs(length - 1.) > 1e-5) return false;
            for (int i = 0; i < 3; ++i) toward[i] = a[first+i].toDouble() / length;
            return true;
        };
        EpochLighting result{loaded.sun, loaded.directional, {}};
        const int offset = pair ? 21 : 14;
        if (a.size() != offset) {
            if (a.size() != offset+10) return refuse("Expected a complete sky frame.");
            EpochSky frame;
            frame.base = a[offset].toDouble();
            int k = offset+1;
            for (auto& axis : frame.columns)
                for (auto& v : axis) v = a[k++].toDouble();
            if (!frame.valid()) return refuse("Sky axes must be a right-handed orthonormal frame.");
            result.sky = frame;
        }
        auto& sun = result.sun;
        if (!direction(5, sun.toward)) return refuse("The solar direction must be a unit vector.");
        sun.r = a[8].toDouble();
        sun.g = a[9].toDouble();
        sun.b = a[10].toDouble();
        sun.intensity = a[11].toDouble();
        sun.ambient = a[12].toDouble();
        sun.angularRadius = a[13].toDouble();
        if (auto& extra = result.extra) {
            if (!direction(14, extra->toward)) return refuse("The second direction must be a unit vector.");
            for (int i = 17; i <= 20; ++i) {
                const double v = a[i].toDouble();
                if (v > 0 && !std::isnormal(float(v)))
                    return refuse("The second source has a value too small to represent.");
            }
            extra->local.r = a[17].toDouble();
            extra->local.g = a[18].toDouble();
            extra->local.b = a[19].toDouble();
            extra->local.intensity = a[20].toDouble();
        }
        return result;
    }

    // A bounded packet reuses the numeric validation of either light
    // command, then validates every existing sphere before any mutation.
    static std::optional<EpochLighting> frame(const QJsonArray& a, const parametric::LightList& loaded,
                                              const std::vector<parametric::Distant>& bodies,
                                              double groundRadius, QString& reason) {
        reason = "Expected a matching lighting and sphere snapshot.";
        if (a[5].toString().size() > commands::epochTokenLimit || bodies.empty() || bodies.size() > 128) return {};
        const auto decoded = QByteArray::fromBase64(a[5].toString().toLatin1(),
                            QByteArray::Base64UrlEncoding | QByteArray::AbortOnBase64DecodingErrors);
        const auto frame = QJsonDocument::fromJson(decoded).object();
        const auto rows = frame["spheres"].toArray();
        if (frame["epochSeconds"] != a[4] || rows.size() != qsizetype(bodies.size())) return {};
        QJsonArray lights{loaded.directional ? "epoch-lights" : "epoch-sun",a[1],a[2],a[3],a[4]};
        for (const auto value : frame["lighting"].toArray()) lights.append(value);
        if (!commands::refusal(lights).isEmpty()) return {};
        auto result = read(lights,loaded,reason);
        if (!result || !result->sky) return {};
        if (frame.contains("blendMs")) {
            result->blendMs = frame["blendMs"].toInt(-1);
            if (result->blendMs < 0 || result->blendMs > 200) return {};
        }
        auto& updates = result->sky->spheres;
        updates.resize(bodies.size());
        for (size_t i=0;i<bodies.size();++i)
            if (!updates[i].read(rows[qsizetype(i)].toObject(),bodies[i],groundRadius)) return {};
        reason.clear();
        return result;
    }

    bool matches(const parametric::LightList& loaded) const {
        const auto& old = loaded.sun;
        if (!std::equal(std::begin(old.toward),std::end(old.toward),sun.toward) ||
            old.r != sun.r || old.g != sun.g || old.b != sun.b || old.intensity != sun.intensity ||
            old.ambient != sun.ambient || old.angularRadius != sun.angularRadius) return false;
        if (!extra || !loaded.directional) return !extra && !loaded.directional;
        const auto& a = extra->local;
        const auto& b = loaded.directional->local;
        return extra->toward == loaded.directional->toward && a.r == b.r && a.g == b.g &&
               a.b == b.b && a.intensity == b.intensity;
    }
};
