// The numerical inputs to fetch.py. Sample Ray's own terrain and spectrum.
#include "../../src/apps/ray/place.h"
#include "land/fetch.h"
#include "land/waves.h"
#include <QByteArray>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <charconv>
#include <cmath>
#include <vector>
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
    return spec;
}

constexpr int side = FetchGrid::side, step = FetchGrid::step, origin = FetchGrid::origin;

struct Study {
    double speed, gravity = 9.81;
    Liquid liquid{};

    QJsonArray sample(double fetch) const {
        const Waves waves(speed, 0, fetch, gravity, liquid);
        const auto stats = waves.statistics();
        if (!std::isfinite(stats.totalSlopeVariance) || !std::isfinite(stats.heightRmsM))
            throw std::runtime_error("Wave spectrum unavailable for these inputs");
        return {fetch, stats.totalSlopeVariance, stats.longWaveSlopeVariance, stats.heightRmsM};
    }

    QJsonArray spectrum() const {
        QJsonArray table;
        for (double fetch : {100., 250., 500., 1000., 2000., 4000., 8000., 16000., 64000., 500000.})
            table.append(sample(fetch));
        return table;
    }
};

// All saved probes use the renderer's fetch path and the same sampled terrain.
static QJsonObject measure(const QByteArray& map, int toward, const Study& study, double eastM, double northM) {
    const auto fetch = FetchGrid::measure(toward, eastM, northM,
        [&](int col, int row) { return map.at(row * side + col) == 0; });
    if (!fetch.valid) return {{"valid", false}};
    const auto stats = study.sample(fetch.fetchM);
    return {{"valid", true}, {"eastM", eastM}, {"northM", northM},
            {"directFetchM", fetch.directFetchM}, {"directEdge", fetch.directEdge},
            {"fetchM", fetch.fetchM}, {"edge", fetch.edge},
            {"totalSlopeVariance", stats[1]}, {"longWaveSlopeVariance", stats[2]}, {"heightRmsM", stats[3]}};
}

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

    return measure(map, toward, study, (x - origin) * step, (origin - y) * step);
}

// Sample a wet transect in the visible portion of the map. Geometry alone
// selects the locations so changing speed or material keeps both fixed.
static QJsonObject contrast(const QByteArray& map, int toward, const Study& study, const QJsonObject& start) {
    auto unavailable = [](const char* reason) {
        return QJsonObject{{"status", "unavailable"}, {"reason", reason}};
    };
    if (!start["valid"].toBool()) return unavailable("No initial water probe.");
    const double east = start["eastM"].toDouble(), north = start["northM"].toDouble();
    const double dx = .5 * step * std::sin(toward * place_math::degree);
    const double dy = .5 * step * std::cos(toward * place_math::degree);
    const auto wet = [&](int i) {
        const double col = origin + (east + i * dx) / step;
        const double row = origin - (north + i * dy) / step;
        return col >= .2 * side && col <= .8 * side && row >= .2 * side && row <= .8 * side
            && map.at(std::lround(row) * side + std::lround(col)) == 0;
    };
    if (!wet(0)) return unavailable("The probe is outside the central water region.");
    int up = 0, down = 0;
    while (wet(up - 1)) --up;
    while (wet(down + 1)) ++down;
    const int inset = int(std::lround(.1 * (down - up)));
    const auto at = [&](int i) { return measure(map, toward, study, east + i * dx, north + i * dy); };
    const auto sheltered = at(up + inset), open = at(down - inset);
    for (const auto* point : {&sheltered, &open}) {
        if (!(*point)["valid"].toBool()) return unavailable("A transect sample fell on dry ground.");
        if ((*point)["edge"].toBool()) return unavailable("An upwind ray reached the grid edge before land.");
    }
    for (const auto* field : {"directFetchM", "fetchM"}) {
        const double shortM = sheltered[field].toDouble();
        if (shortM < 4 * step || open[field].toDouble() < 2 * shortM)
            return unavailable("Insufficient resolved fetch contrast on this transect.");
    }
    return {{"status", "available"}, {"sheltered", sheltered}, {"open", open}};
}

static double number(const char* arg, double lo, double hi, const char* error) {
    bool ok;
    const double value = QByteArray(arg).toDouble(&ok);
    if (!ok || !(value >= lo && value <= hi)) throw std::runtime_error(error);
    return value;
}

// An exact radial query on the built-in terrain. Keep the filter scale
// distinct from the footprint and leave phase and material to the caller.
static QJsonObject point(const Planet& planet, const PlanetSpec& spec, const Place& at, double radius, double cell) {
    const double datum = planet.referenceRadius();
    const place_math::Axes axes(at);
    const QJsonObject base{{"provider", "ray.terrain"}, {"revision", 1}, {"terrain", QString::fromStdString(spec.name())},
                           {"referenceRadiusM", datum}, {"seaFraction", spec.sea}, {"cellM", cell},
                           {"latitudeDeg", at.latitude}, {"longitudeDeg", at.longitude}, {"radiusM", radius}};
    // All five queries share one terrain construction and one datum.
    const auto read = [&](double east, double north, const char* name) {
        const auto pos = axes.displaced(east, north, datum);
        const double ground = planet.height(pos, cell);
        const double level = planet.seaLevel();
        if (!std::isfinite(ground) || !std::isfinite(level)) throw std::runtime_error("Terrain height unavailable");
        const bool sea = level != Planet::none, covered = sea && ground <= level;
        const double depth = covered ? level - ground : 0.;
        auto data = base;
        if (name) data["name"] = name;
        if (east || north) {
            const double latitude = globe::latitude(pos) / place_math::degree;
            const double longitude = globe::longitude(pos) / place_math::degree;
            if (!std::isfinite(latitude) || !std::isfinite(longitude))
                throw std::runtime_error("Displaced coordinates unavailable");
            data["latitudeDeg"] = latitude;
            data["longitudeDeg"] = longitude;
        }
        if (!std::isfinite(depth)) throw std::runtime_error("Terrain depth unavailable");
        data["radiusM"] = 0;
        data["groundM"] = ground;
        data["seaLevelM"] = sea ? QJsonValue(level) : QJsonValue::Null;
        data["seaCovered"] = covered;
        data["depthM"] = depth;
        if (planet.fullSea()) data["assumedDepthM"] = Planet::assumedDepth;
        return data;
    };
    if (radius == 0.) return read(0,0,nullptr);
    auto data = base;
    data["points"] = QJsonArray{read(0,0,"center"), read(radius,0,"east"), read(-radius,0,"west"),
                                read(0,radius,"north"), read(0,-radius,"south")};
    return data;
}

// Validate the entire request before building a planet. Read one extra
// byte so an oversized stream cannot pass by ending with valid JSON.
static std::vector<Place> sites() {
    constexpr int limit = 128 * 1024;
    QByteArray bytes(limit + 1, Qt::Uninitialized);
    std::cin.read(bytes.data(),bytes.size());
    if (std::cin.bad()) throw std::runtime_error("Cannot read terrain sites");
    if (std::cin.gcount() > limit) throw std::runtime_error("Site input exceeds 128 KiB");
    bytes.resize(std::cin.gcount());
    const auto rows = QJsonDocument::fromJson(bytes).array();
    if (rows.isEmpty() || rows.size() > 1024)
        throw std::runtime_error("Supply a JSON array of 1 to 1024 [latitude, longitude] pairs");
    std::vector<Place> result;
    result.reserve(rows.size());
    for (const auto& row : rows) {
        const auto pair = row.toArray();
        if (pair.size() != 2 || !pair[0].isDouble() || !pair[1].isDouble())
            throw std::runtime_error("Expected a numeric [latitude, longitude] pair in degrees");
        Place at;
        at.latitude = pair[0].toDouble();
        at.longitude = pair[1].toDouble();
        if (!(std::abs(at.latitude) <= 90 && std::abs(at.longitude) <= 180))
            throw std::runtime_error("Latitude or longitude out of range");
        result.push_back(at);
    }
    return result;
}

static QJsonDocument measureTerrain(int argc, char** argv) {
    const std::string_view mode(argv[1]);
    const bool batch = mode == "--footprints", area = mode != "--point";
    if (batch && argc != 5)
        throw std::runtime_error("Use wind_fetch --footprints TERRAIN RADIUS_M CELL_M");
    if (!batch && area && argc != 7)
        throw std::runtime_error("Use wind_fetch --footprint TERRAIN LAT LON RADIUS_M CELL_M");
    if (!area && argc != 5 && argc != 6)
        throw std::runtime_error("Use wind_fetch --point TERRAIN LAT LON [CELL_M]");
    const auto spec = terrain(argv[2]);
    const double cell = area || argc > 5 ? number(argv[argc-1], .01, 100000,
                                                  "Cell width must be between 0.01 and 100000 m") : step / 2;
    std::vector<Place> places;
    if (batch) places = sites();
    else {
        Place at;
        at.latitude = number(argv[3], -90, 90, "Latitude must be between -90 and 90 degrees");
        at.longitude = number(argv[4], -180, 180, "Longitude must be between -180 and 180 degrees");
        places.push_back(at);
    }
    const auto planet = planetOf(spec);
    const double radius = area ? number(argv[argc-2], 0., planet.referenceRadius() * (90. * place_math::degree),
                                       "Footprint exceeds a quarter circumference") : 0.;
    if (area && !(radius > 0.)) throw std::runtime_error("Footprint radius must be positive");
    if (!batch) return QJsonDocument(point(planet,spec,places.front(),radius,cell));
    QJsonArray results;
    for (const auto& at : places) results.append(point(planet,spec,at,radius,cell));
    return QJsonDocument(results);
}

int main(int argc, char** argv) try {
    if (argc == 2 && std::string_view(argv[1]) == "--forms") {
        std::cout << R"({"ray.terrain":{"point":["1"],"footprint":["1"],"footprints":["1"]}})" << '\n';
        return 0;
    }
    if (argc > 1 && (std::string_view(argv[1]) == "--point" || std::string_view(argv[1]) == "--footprint" ||
                    std::string_view(argv[1]) == "--footprints")) {
        std::cout << measureTerrain(argc, argv).toJson(QJsonDocument::Compact).constData() << '\n';
        return 0;
    }
    if (argc != 3 && argc != 7)
        throw std::runtime_error("Use wind_fetch ADDRESS SPEED [GRAVITY DENSITY TENSION TOWARD]\n"
                                 "    wind_fetch --forms\n"
                                 "    wind_fetch --point TERRAIN LAT LON [CELL_M]\n"
                                 "    wind_fetch --footprint TERRAIN LAT LON RADIUS_M CELL_M\n"
                                 "    wind_fetch --footprints TERRAIN RADIUS_M CELL_M");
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
    const auto spec = terrain(place->body);
    if (!spec.sea) throw std::runtime_error("This planet has no sea. Addresses do not encode individual lakes");
    const auto planet = planetOf(spec);
    const place_math::Axes axes(*place);
    QByteArray map(side * side, 0);
    char* cells = map.data();
    constexpr int workers = 4;
    auto sample = [&](int start) {
        for (int row = start; row < side; row += workers) {
            for (int col = 0; col < side; ++col) {
                const double x = FetchGrid::east(col), y = FetchGrid::north(row);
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
        data["seaFraction"] = spec.sea;
        data["toward"] = toward;
        data["model"] = QJsonObject{{"gravityMps2", study.gravity}, {"densityKgM3", study.liquid.density},
                                     {"tensionNPerM", study.liquid.tension}};
        const auto initial = probe(map, place->heading, toward, study);
        data["probe"] = initial;
        data["contrast"] = contrast(map, toward, study, initial);
    }
    std::cout << QJsonDocument(data).toJson(QJsonDocument::Compact).constData() << '\n';
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
