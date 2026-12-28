// The numerical inputs to fetch.py. Sample Ray's own terrain and spectrum.
#include "../../src/apps/ray/place.h"
#include "land/waves.h"
#include <QByteArray>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <charconv>
#include <thread>
#include <iostream>
#include <stdexcept>

using namespace parametric;

// Invert PlanetSpec::name for built-in terrain. Never guess what an
// unrecognised option or an external height map would have done.
static PlanetSpec terrain(std::string_view name) {
    PlanetSpec spec;
    auto tail = name;
    auto number = [&](auto& value) {
        auto end = std::from_chars(tail.data(), tail.data() + tail.size(), value);
        if (end.ec != std::errc()) throw std::runtime_error("Expected a number in the planet name");
        tail.remove_prefix(end.ptr - tail.data());
    };
    auto take = [&](std::string_view prefix) {
        if (tail.substr(0, prefix.size()) != prefix) return false;
        tail.remove_prefix(prefix.size());
        return true;
    };
    number(spec.seed);
    const auto* kind = &landformsKinds().front();
    for (const auto& k : landformsKinds()) {
        if (take(std::string("-") + k.name)) {
            kind = &k;
            break;
        }
    }
    spec.landforms = kind->name;
    spec.sea = kind->sea;
    for (const auto& p : kind->parameters) {
        if (!take(std::string("-") + p.name)) continue;
        int value;
        number(value);
        if (value < p.low || value > p.high) throw std::runtime_error("Landform parameter out of range");
        spec.values[p.name] = value;
    }
    if (take("-sea")) {
        number(spec.sea);
    }
    if (!tail.empty() || spec.name() != name || !PlanetSpec::validSea(spec.sea))
        throw std::runtime_error("Use a copied address on a built-in Ray planet");
    if (!spec.sea) throw std::runtime_error("This planet has no sea. Addresses do not encode individual lakes");
    return spec;
}

constexpr int side = 320, step = 32;
constexpr double origin = side / 2.;

struct Study {
    double speed, gravity = 9.81;
    Liquid liquid{};

    QJsonArray sample(double fetch) const {
        const Waves waves(speed, 0, fetch, gravity, liquid);
        double total = waves.alongRest + waves.acrossRest, longWaves = 0, height = 0;
        for (const auto& wave : waves.list) {
            const double k = std::hypot(wave.kx, wave.kz), variance = .5 * wave.slope * wave.slope;
            total += variance;
            if (k < M_PI) longWaves += variance; // wavelengths over two metres
            height += variance / (k * k);
        }
        if (!std::isfinite(total) || !std::isfinite(height))
            throw std::runtime_error("Wave spectrum unavailable for these inputs");
        return {fetch, total, longWaves, std::sqrt(height)};
    }

    QJsonArray spectrum() const {
        QJsonArray table;
        for (double fetch : {100., 250., 500., 1000., 2000., 4000., 8000., 16000., 64000., 500000.})
            table.append(sample(fetch));
        return table;
    }
};

// Choose the same point across wind scenarios, without assuming the camera is over water.
// Distances in the grid are tangent-plane displacements from the copied address.
static QJsonObject probe(const QByteArray& map, double heading, int toward, const Study& study) {
    const auto water = [&](double x, double y) {
        return map.at(std::lround(y) * side + std::lround(x)) == 0;
    };
    double x = 0, y = 0;
    bool found = false;
    for (double distance : {900., 500., 3000.}) {
        x = origin + distance / step * std::sin(heading * place_math::degree);
        y = origin - distance / step * std::cos(heading * place_math::degree);
        if (water(x, y)) { found = true; break; }
    }
    if (!found) {
        // Central 230 x 212 cells fully visible on the map, in row-major order.
        int best = side * side;
        for (int j = -106; j < 106; ++j) {
            for (int i = -115; i < 115; ++i) {
                const int d = i * i + j * j;
                if (d < best && water(origin + i, origin + j)) {
                    best = d;
                    x = origin + i;
                    y = origin + j;
                    found = true;
                }
            }
        }
        if (!found) return {{"valid", false}};
    }

    // Trace upwind in half-cell steps. An edge hit provides a lower bound.
    double sum = 0, weights = 0, direct = 0;
    bool edge = false, directEdge = false;
    for (int i = -2; i <= 2; ++i) {
        const double angle = (toward + 15 * i) * place_math::degree;
        const double dx = -std::sin(angle), dy = std::cos(angle);
        double distance = 0;
        bool cut = false;
        for (;;) {
            distance += .5;
            const double u = x + distance * dx, v = y + distance * dy;
            if (u < 0 || v < 0 || u >= side - 1 || v >= side - 1) {
                cut = edge = true;
                break;
            }
            if (!water(u, v)) break;
        }
        const double weight = std::exp(-.5 * i * i);
        sum += distance * weight;
        weights += weight;
        if (i == 0) { direct = distance * step; directEdge = cut; }
    }
    const auto stats = study.sample(sum * step / weights);
    return {{"valid", true}, {"eastM", (x - origin) * step}, {"northM", (origin - y) * step},
            {"directFetchM", direct}, {"directEdge", directEdge}, {"fetchM", stats[0]}, {"edge", edge},
            {"totalSlopeVariance", stats[1]}, {"longWaveSlopeVariance", stats[2]}, {"heightRmsM", stats[3]}};
}

static double number(const char* arg, double lo, double hi, const char* error) {
    bool ok;
    const double value = QByteArray(arg).toDouble(&ok);
    if (!ok || !(value >= lo && value <= hi)) throw std::runtime_error(error);
    return value;
}

int main(int argc, char** argv) try {
    if (argc != 3 && argc != 7)
        throw std::runtime_error("Use wind_fetch ADDRESS SPEED [GRAVITY DENSITY TENSION TOWARD]");
    std::string why;
    const auto place = Place::read(argv[1], &why);
    if (!place) throw std::runtime_error(why);
    Study study{number(argv[2], 0, 60, "Wind speed must be between 0 and 60 m/s")};
    int toward = 0;
    if (argc == 7) {
        // Match the scene reader's supported ranges. Liquid stores floats.
        study.gravity = number(argv[3], .001, 100, "Gravity must be between 0.001 and 100 m/s²");
        study.liquid.density = number(argv[4], 10, 30000, "Density must be between 10 and 30000 kg/m³");
        // Accept the exact float value sent by terrainSettings at the lower limit.
        study.liquid.tension = number(argv[5], .0001f, 1, "Surface tension must be between 0.0001 and 1 N/m");
        bool ok;
        toward = QByteArray(argv[6]).toInt(&ok);
        if (!ok || toward < 0 || toward > 359) throw std::runtime_error("Expected a whole compass bearing from 0 to 359");
    }
    const auto planet = planetOf(terrain(place->body));
    const place_math::Axes axes(*place);
    QByteArray map(side * side, 0);
    char* cells = map.data();
    constexpr int workers = 4;
    auto sample = [&](int start) {
        for (int row = start; row < side; row += workers) {
            for (int col = 0; col < side; ++col) {
                const double x = (col - side / 2) * step, y = (side / 2 - row) * step;
                Place::Vec p;
                for (int i = 0; i < 3; ++i)
                    p[i] = axes.up[i] * Planet::radius + axes.east[i] * x + axes.north[i] * y;
                const double h = planet.height(land_math::unit(p), step / 2) - planet.seaLevel();
                // Zero is water. Positive bytes shade the relief on land.
                if (h > 0) cells[row * side + col] = static_cast<unsigned char>(std::min(255., 1 + 2 * h));
            }
        }
    };
    std::thread rows[workers];
    for (int i = 0; i < workers; ++i) rows[i] = std::thread(sample, i);
    for (auto& worker : rows) worker.join();
    QJsonObject data{{"map", QString::fromLatin1(map.toBase64())}, {"side", side}, {"step", step},
                     {"heading", place->heading}, {"speed", study.speed}, {"waves", study.spectrum()}};
    if (argc == 7) {
        data["toward"] = toward;
        data["model"] = QJsonObject{{"gravityMps2", study.gravity}, {"densityKgM3", study.liquid.density},
                                     {"tensionNPerM", study.liquid.tension}};
        data["probe"] = probe(map, place->heading, toward, study);
    }
    std::cout << QJsonDocument(data).toJson(QJsonDocument::Compact).constData() << '\n';
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
