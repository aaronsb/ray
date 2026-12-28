#pragma once
#include "../../parametric/lights/lights.h"
#include <QJsonArray>
#include <algorithm>
#include <iterator>

// Only the existing directional slots may change. World axes are authoritative,
// so moving the render origin between request and submission is harmless.
struct EpochLighting {
    parametric::SunLight sun;
    std::optional<parametric::GroundDirectional> extra;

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
        EpochLighting result{loaded.sun, loaded.directional};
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
