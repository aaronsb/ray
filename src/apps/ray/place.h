#pragma once
// A place on a planet as people write it: latitude, longitude, height, and
// where one looks. One line of text brings back the same view.
#include "land_frame.h"
#include "../../parametric/land/globe.h"
#include <cctype>
#include <charconv>
#include <optional>
#include <string>
#include <string_view>

struct Place {
    using Vec = parametric::Planet::Vec;
    std::string body = "1";                       // the name of the planet, see PlanetSpec::name()
    double latitude = 0, longitude = 0;           // degrees, north and east are positive
    double height = 0;                            // meters above the ball, not above the ground
    double heading = 0, pitch = 0;                // degrees, clockwise from north, and up from the horizon

    // Straight up and down has no heading, so there the top of the picture tells it.
    static Place of(std::string body, const Vec& world, const Vec& forward, const Vec& top = {}, double radius = parametric::Planet::radius);
    Vec world(double radius = parametric::Planet::radius) const;
    Vec forward() const;
    LandFrame localFrame(double radius) const; // level with this heading, +Z points back
    Vec right() const; // of a level picture
    bool operator==(const Place& o) const {
        return body == o.body && latitude == o.latitude && longitude == o.longitude && height == o.height && heading == o.heading && pitch == o.pitch;
    }
    std::string text() const; // body@latitude,longitude,height,heading,pitch
    // Heading and pitch may be missing. What is wrong with a text goes to why.
    static std::optional<Place> read(std::string_view text, std::string* why = nullptr);
};

namespace place_math {
constexpr double degree = 3.14159265358979323846 / 180;
struct Axes {
    Place::Vec east, up, north;
    explicit Axes(const Place& p) {
        const double a = p.latitude * degree, o = p.longitude * degree;
        up = parametric::globe::direction(a, o);
        east = {std::cos(o), 0, -std::sin(o)};
        north = land_math::cross(up, east);
    }
    // Walk a surface arc along the initial tangent bearing. Distances
    // are physical metres, independent of the terrain sampling filter.
    Place::Vec displaced(double eastM, double northM, double radius) const {
        const double distance = std::hypot(eastM, northM);
        const double angle = distance / radius;
        const double scale = distance ? std::sin(angle) / distance : 0.;
        Place::Vec point{};
        for (int i = 0; i < 3; ++i)
            point[i] = radius * (std::cos(angle) * up[i] + scale * (eastM * east[i] + northM * north[i]));
        return point;
    }
};
} // namespace place_math

inline Place Place::of(std::string body, const Vec& at, const Vec& ahead, const Vec& top, double radius) {
    using namespace place_math;
    using land_math::dot;
    Place p;
    p.body = std::move(body);
    const double away = std::sqrt(dot(at, at));
    p.latitude = parametric::globe::latitude(at) / degree;
    p.longitude = parametric::globe::longitude(at) / degree;
    p.height = away - radius;
    const Axes axes(p);
    const double east = dot(ahead, axes.east), north = dot(ahead, axes.north), up = dot(ahead, axes.up), level = std::hypot(east, north);
    p.pitch = std::atan2(up, level) / degree;
    const Vec& way = level > 1e-4 || dot(top, top) == 0 ? ahead : up < 0 ? top : Vec{-top[0], -top[1], -top[2]};
    if (const double e = dot(way, axes.east), n = dot(way, axes.north); std::hypot(e, n) > 1e-9) p.heading = std::atan2(e, n) / degree;
    if (p.heading < 0) p.heading += 360;
    return p;
}

inline Place::Vec Place::world(double radius) const {
    auto at = place_math::Axes(*this).up;
    for (double& v : at) v *= radius + height;
    return at;
}

inline Place::Vec Place::forward() const {
    using place_math::degree;
    const place_math::Axes axes(*this);
    const double level = std::cos(pitch * degree), up = std::sin(pitch * degree), e = level * std::sin(heading * degree), n = level * std::cos(heading * degree);
    Vec out;
    for (int k = 0; k < 3; ++k) out[k] = e * axes.east[k] + n * axes.north[k] + up * axes.up[k];
    return out;
}

inline Place::Vec Place::right() const {
    const place_math::Axes axes(*this);
    const double c = std::cos(heading * place_math::degree), s = std::sin(heading * place_math::degree);
    Vec out;
    for (int k = 0; k < 3; ++k) out[k] = c * axes.east[k] - s * axes.north[k];
    return out;
}

inline LandFrame Place::localFrame(double radius) const {
    LandFrame frame;
    frame.radius = radius;
    frame.at = world(radius);
    frame.axis[0] = right();
    frame.axis[1] = place_math::Axes(*this).up;
    frame.axis[2] = land_math::cross(frame.axis[0], frame.axis[1]);
    frame.settle();
    return frame;
}

inline std::string Place::text() const {
    std::string out = body + "@";
    const auto add = [&](double v, int digits, const char* after) {
        char number[64];
        const auto end = std::to_chars(number, number + sizeof(number), v, std::chars_format::fixed, digits);
        out.append(number, end.ptr).append(after);
    };
    add(latitude, 7, ","), add(longitude, 7, ","), add(height, 2, ","), add(heading, 2, ","), add(pitch, 2, "");
    return out;
}

inline std::optional<Place> Place::read(std::string_view text, std::string* why) {
    const auto no = [&](std::string reason) {
        if (why) *why = std::move(reason);
        return std::nullopt;
    };
    const auto blank = [](char c) { return std::isspace(static_cast<unsigned char>(c)); };
    while (!text.empty() && blank(text.front())) text.remove_prefix(1);
    while (!text.empty() && blank(text.back())) text.remove_suffix(1);
    // Fields after the first are for later. One marked with ! must be known.
    if (const auto more = text.find(';'); more != text.npos) {
        if (const auto must = text.find(";!", more); must != text.npos)
            return no("This address needs " + std::string(text.substr(must + 2, text.find_first_of("=;", must + 2) - must - 2)) + ", which this version of Ray does not know.");
        text = text.substr(0, more);
    }
    Place p;
    if (const auto at = text.find('@'); at != text.npos) {
        if (at) p.body = std::string(text.substr(0, at));
        text.remove_prefix(at + 1);
    }
    double* const parts[] = {&p.latitude, &p.longitude, &p.height, &p.heading, &p.pitch};
    int count = 0;
    for (;; ++count) {
        const auto comma = text.find(',');
        auto part = text.substr(0, comma);
        while (!part.empty() && blank(part.front())) part.remove_prefix(1);
        while (!part.empty() && blank(part.back())) part.remove_suffix(1);
        if (count == 5) return no("An address has five numbers at most: latitude, longitude, height, heading and pitch.");
        if (!part.empty() && part.front() == '+') part.remove_prefix(1);
        const auto end = std::from_chars(part.data(), part.data() + part.size(), *parts[count]);
        if (part.empty() || end.ec != std::errc() || end.ptr != part.data() + part.size() || !std::isfinite(*parts[count]))
            return no("\"" + std::string(part) + "\" is not a number.");
        if (comma == text.npos) break;
        text.remove_prefix(comma + 1);
    }
    if (count < 2) return no("An address needs latitude, longitude and height, such as 43.7,-10.04,500.");
    if (std::abs(p.latitude) > 90) return no("Latitude goes from -90 to 90 degrees.");
    if (std::abs(p.longitude) > 360 || std::abs(p.heading) > 360) return no("Longitude and heading go from -360 to 360 degrees.");
    if (std::abs(p.pitch) > 90) return no("Pitch goes from -90, straight down, to 90, straight up.");
    if (p.height < -10000 || p.height > 1e9) return no("Height goes from -10,000 meters to a million kilometers.");
    return p;
}
