#pragma once

#include "ray_camera.h"
#include "epoch_sheet.h"
#include <memory>
#include "../../parametric/scene/distant.h"
#include <QJsonArray>

// One rigid reference sphere receives a new orientation and local light.
// The focus scale describes physical metres per scene unit and cancels out
// in this rotation. Avoid round trips through local floats or map angles.
struct EpochFocus {
    using Sphere = parametric::Distant;
    using Vec = Sphere::Vec;
    size_t index;
    Vec axis;
    double turn;
    Sphere::Light light;
    std::shared_ptr<const EpochSheet> sheet; // no token preserves the loaded sheet

    // commands::refusal has checked types, bounds and arity.
    static std::optional<EpochFocus> read(const QJsonArray& a, const std::vector<Sphere>& bodies, QString& reason,
                                          const QString& scene = {}, const std::vector<distant::Surface>& pictures = {},
                                          double groundRadius = 0) {
        const auto refuse = [&](const char* why) {
            reason = QString::fromLatin1(why);
            return std::nullopt;
        };
        const auto focus = std::find_if(bodies.begin(), bodies.end(), [](const Sphere& b) { return b.focus > 0; });
        if (focus == bodies.end() || QString::fromStdString(focus->name) != a[5].toString())
            return refuse("The loaded focus does not match.");
        const Vec center{a[6].toDouble(),a[7].toDouble(),a[8].toDouble()};
        if (focus->at != center || focus->radius != a[9].toDouble() || focus->focus != a[10].toDouble())
            return refuse("A change of center, radius or scale requires a reload.");
        const Vec pole{a[11].toDouble(),a[12].toDouble(),a[13].toDouble()};
        if (!(std::abs(std::sqrt(land_math::dot(pole,pole)) - 1.) <= 1e-8))
            return refuse("The focus axis must be a unit vector.");
        // As in SceneLoader::wayOf, a light direction may have any nonzero
        // finite length. Its strength is independent and may be zero.
        Vec toward{a[15].toDouble(),a[16].toDouble(),a[17].toDouble()};
        const double length = std::hypot(toward[0],toward[1],toward[2]);
        if (!(length > 0 && std::isfinite(length)))
            return refuse("The focus needs a finite nonzero light direction.");
        for (double& value : toward) value /= length;
        EpochFocus request{size_t(focus-bodies.begin()), land_math::unit(pole), a[14].toDouble()*M_PI/180,
                           {toward,a[18].toDouble()}};
        if (a.size() == 20) {
            auto sheet = std::make_shared<EpochSheet>();
            if (request.index >= pictures.size() ||
                !sheet->read(a[19].toString(),scene,*focus,pictures[request.index],groundRadius))
                return refuse("Invalid optical sheet or missing map for this focus.");
            request.sheet = std::move(sheet);
        }
        return request;
    }

    // The same meridian used by the shader, including the inverted pole.
    // Project it back onto the equator before constructing the rotation.
    static std::array<Vec,3> basis(const Sphere& sphere) {
        using namespace land_math;
        const Vec east = unit(cross(sphere.axis, sphere.zero()));
        return {east, sphere.axis, cross(east, sphere.axis)};
    }

    void apply(Sphere& body) const {
        body.axis = axis;
        body.turn = turn;
        body.light = light;
        if (sheet) body.sheet = sheet->layer;
    }

    std::optional<RayCamera> follow(const RayCamera& camera, const std::vector<Sphere>& bodies, QString& reason) const {
        const auto refuse = [&](const char* why) {
            reason = QString::fromLatin1(why);
            return std::nullopt;
        };
        if (!camera.frame() || index >= bodies.size() || !(camera.distance() > 0))
            return refuse("No world camera for the focus.");
        using namespace land_math;
        const auto& source = bodies[index];
        Sphere next = source;
        apply(next);
        const auto from = basis(source), to = basis(next);
        const auto rotate = [&](const Vec& v) {
            Vec out{};
            for (int k=0; k<3; ++k) {
                const double projection = dot(from[k], v);
                for (int i=0; i<3; ++i) out[i] += to[k][i]*projection;
            }
            return out;
        };
        const auto offset = [](Vec a, const Vec& b) {
            for (int i=0; i<3; ++i) a[i] -= b[i];
            return a;
        };
        Vec eye = rotate(offset(camera.world(),source.at));
        for (int i=0; i<3; ++i) eye[i] += source.at[i];
        const Vec forward = rotate(camera.worldForward()), up = rotate(camera.worldUp());
        if (!(dot(eye,eye) >= 1 && std::abs(dot(forward,forward)-1) < 1e-6 &&
              std::abs(dot(up,up)-1) < 1e-6 && std::abs(dot(forward,up)) < 1e-6))
            return refuse("The transformed camera is invalid.");
        for (const auto& b : bodies) {
            const auto delta = offset(eye,b.at);
            const auto limit = (&b == &source ? next : b).cameraLimit();
            if (dot(delta,delta) < limit*limit)
                return refuse("The camera would enter a distant sphere.");
        }
        RayCamera result = camera;
        result.stand(*camera.frame(),eye,forward,cross(forward,up),true);
        for (const auto& point : {eye,result.worldTarget()})
            for (const auto value : point)
                if (!(std::abs(value) <= 1e18)) return refuse("The transformed camera is out of range.");
        return result;
    }
};
