#pragma once
#include "../../parametric/scene/distant.h"
#include <QJsonArray>
#include <QJsonObject>

// Mutable inputs of one loaded sphere. Keep identity, size, materials,
// rings and texture slots in the scene. Track vectors feed the HUD.
struct EpochSphere {
    using Body = parametric::Distant;
    using Vec = Body::Vec;
    Vec center{}, axis{};
    double turn = 0;
    Body::Light light{};
    std::optional<Body::Track> track;

    static bool vector(const QJsonValue& value, Vec& out, double bound) {
        const auto v = value.toArray();
        if (v.size() != 3) return false;
        for (int i=0;i<3;++i) {
            if (!v[i].isDouble() || !(std::abs(v[i].toDouble()) <= bound)) return false;
            out[i] = v[i].toDouble();
        }
        return true;
    }
    static bool direction(const QJsonValue& value, Vec& out) {
        if (!vector(value,out,1.000001)) return false;
        const double n = std::hypot(out[0],out[1],out[2]);
        if (std::abs(n-1) > 1.e-8) return false;
        for (auto& x : out) x /= n; // same normalization as a full scene
        return true;
    }
    bool read(const QJsonObject& row, const Body& loaded, double groundRadius) {
        if (loaded.focus || !loaded.light || row["id"] != QString::fromStdString(loaded.name) ||
            row["radius"] != loaded.radius || !vector(row["center"],center,1e16) ||
            !(std::hypot(center[0],center[1],center[2]) > loaded.reach()+groundRadius) ||
            !direction(row["axis"],axis) || !direction(row["lightTowardWorld"],light.toward) ||
            !row["turnDeg"].isDouble() || !(std::abs(row["turnDeg"].toDouble()) <= 1e6) ||
            !row["lightStrength"].isDouble()) return false;
        turn = row["turnDeg"].toDouble() * M_PI / 180.;
        light.strength = row["lightStrength"].toDouble();
        if (!(light.strength >= 0 && light.strength <= 1e9)) return false;
        if (!loaded.track) return !row.contains("track");
        const auto path = row["track"].toObject();
        auto& t = track.emplace();
        if (!vector(path["center"],t.center,1e18) ||
            !vector(path["u"],t.u,1e18) || !vector(path["v"],t.v,1e18)) return false;
        const auto& a = t.u;
        const auto& b = t.v;
        return std::hypot(a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0]) > 0;
    }
    void apply(Body& body) const {
        body.at = center;
        body.axis = axis;
        body.turn = turn;
        body.light = light;
        body.track = track;
    }
};
