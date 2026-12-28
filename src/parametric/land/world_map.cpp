#include "world_map.h"
#include "globe.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <thread>

namespace parametric {
namespace {
constexpr double degree = M_PI / 180;
constexpr float unknown = std::numeric_limits<float>::quiet_NaN();
} // namespace

WorldMap::WorldMap(const std::string& path) {
    const auto wrong = [&](const std::string& what) { throw std::runtime_error(path + ": " + what); };
    std::ifstream in(path, std::ios::binary);
    if (!in) wrong("cannot be opened");
    std::string line;
    if (!std::getline(in, line) || line != "ray-map 1") wrong("does not start with \"ray-map 1\"");
    int wide = 0, high = 0;
    double step = 0;
    std::optional<float> none;
    std::vector<std::string> names;
    bool data = false;
    while (!data && std::getline(in, line)) {
        std::istringstream words(line);
        std::string key;
        if (!(words >> key)) continue;
        if (key == "data") {
            data = true;
        } else if (key == "fields") {
            for (std::string name; words >> name;) {
                if (std::count(names.begin(), names.end(), name)) wrong("names the field \"" + name + "\" twice");
                names.push_back(name);
            }
        } else if (key == "note") {
            std::string label;
            if (words >> label && label == "terrain" && (!terrainId.empty() || !(words >> terrainId)))
                wrong("needs one terrain revision");
        } else if (key == "classes") {
            if (!(words >> table)) wrong("has no path after \"classes\"");
            table = (std::filesystem::path(path).parent_path() / table).string();
        } else {
            float value = 0;
            const bool good = key == "size" ? bool(words >> wide >> high) : key == "from" ? bool(words >> west >> south) :
                              key == "step" ? bool(words >> step) : key == "unknown" ? bool(words >> value) : false;
            if (!good) wrong("has a line that does not fit: " + line);
            if (key == "unknown") none = value;
        }
    }
    if (!data) wrong("has no line \"data\"");
    if (names.empty()) wrong("names no fields");
    if (wide < 1 || high < 1 || wide > 1 << 16 || high > 1 << 16 || !(step > 0)) wrong("has no size, or one that cannot be");
    // The step of a file is often rounded, so half a cell is let pass. A map
    // that goes around, or from pole to pole, gets the exact step.
    const double spare = step / 2;
    if (!(wide * step < 360 + spare && south > -90 - spare && south + high * step < 90 + spare)) wrong("reaches further than around the ball");
    stepX = stepY = step;
    around = wide * step > 360 - spare;
    if (around) stepX = 360. / wide;
    if (south < -90 + spare && south + high * step > 90 - spare) south = -90, stepY = 180. / high;
    // Nothing is stored before the file is known to hold that much.
    const size_t cells = size_t(wide) * high;
    const auto from = in.tellg();
    in.seekg(0, std::ios::end);
    const size_t held = size_t(in.tellg() - from) / sizeof(float);
    in.seekg(from);
    if (held < cells * names.size()) wrong("ends before the field \"" + names[held / cells] + "\" does");
    for (const auto& name : names) {
        Grid grid{wide, high, std::vector<float>(size_t(wide) * high)};
        if (!in.read(reinterpret_cast<char*>(grid.value.data()), std::streamsize(grid.value.size() * sizeof(float)))) wrong("ends before the field \"" + name + "\" does");
        for (float& v : grid.value) if ((none && v == *none) || !std::isfinite(v)) v = unknown;
        add(name, std::move(grid));
    }
    if (in.peek() != std::ifstream::traits_type::eof()) wrong("goes on after its last field");
}

WorldMap::WorldMap(const Planet& planet) : stepX(.25), stepY(.25), around(true) {
    constexpr int wide = 1440, high = 720;
    const bool sea = planet.seaLevel() != Planet::none;
    const double zero = sea ? planet.seaLevel() : 0;
    Grid height{wide, high, std::vector<float>(size_t(wide) * high)}, share = height;
    std::atomic<int> next{0};
    std::vector<std::thread> pool;
    for (int t = std::clamp(int(std::thread::hardware_concurrency()) / 2, 1, 16); t; --t)
        pool.emplace_back([&] {
            for (int j; (j = next++) < high;)
                for (int i = 0; i < wide; ++i) {
                    const Vec place = globe::direction((south + (j + .5) * stepY) * degree, (west + (i + .5) * stepX) * degree);
                    const size_t k = size_t(j) * wide + i;
                    height.value[k] = float(planet.height(place, 25000) - zero);
                    // A coast has more detail than the mean of such a cell.
                    if (sea) share.value[k] = planet.water(place, 4096, false).wet();
                }
        });
    for (auto& t : pool) t.join();
    add("height", std::move(height));
    if (sea) add("sea", std::move(share));
}

void WorldMap::save(const std::string& path) const {
    std::ofstream out(path, std::ios::binary);
    const Grid& first = fields[0].levels[0];
    out << "ray-map 1\nsize " << first.wide << " " << first.high << "\nfrom " << west << " " << south << "\nstep " << std::setprecision(12) << stepY << "\nunknown -1e9\n";
    if (!table.empty()) out << "classes " << std::filesystem::absolute(table).string() << "\n";
    out << "fields";
    for (const auto& f : fields) out << " " << f.name;
    out << "\ndata\n";
    for (const auto& f : fields)
        for (float v : f.levels[0].value) {
            if (std::isnan(v)) v = -1e9f;
            out.write(reinterpret_cast<const char*>(&v), sizeof v);
        }
    if (!out.flush()) throw std::runtime_error(path + ": cannot be written");
}

// Keeps a field, and the mean of up to four known cells, again and again.
void WorldMap::add(const std::string& name, Grid grid) {
    Field field{name, {}};
    field.levels.push_back(std::move(grid));
    while (field.levels.back().wide > 1 || field.levels.back().high > 1) {
        const Grid& from = field.levels.back();
        Grid to{(from.wide + 1) / 2, (from.high + 1) / 2, {}};
        for (int j = 0; j < to.high; ++j)
            for (int i = 0; i < to.wide; ++i) {
                float sum = 0;
                int count = 0;
                for (int k = 0; k < 4; ++k) {
                    const int a = 2 * i + (k & 1), b = 2 * j + (k >> 1);
                    if (a >= from.wide || b >= from.high) continue;
                    const float v = from.value[size_t(b) * from.wide + a];
                    if (!std::isnan(v)) sum += v, ++count;
                }
                to.value.push_back(count ? sum / float(count) : unknown);
            }
        field.levels.push_back(std::move(to));
    }
    fields.push_back(std::move(field));
}

const WorldMap::Field* WorldMap::find(const std::string& name) const {
    for (const auto& f : fields) if (f.name == name) return &f;
    return nullptr;
}

double WorldMap::value(const Field& field, int level, const Vec& place, bool smooth) const {
    const Grid& grid = field.levels[level];
    const double lat = globe::latitude(place) / degree;
    double lon = globe::longitude(place) / degree - west;
    lon -= 360 * std::floor(lon / 360);
    // In cells of the file first, to see whether it reaches here.
    const double u = lon / stepX, v = (lat - south) / stepY, rounding = 1e-9;
    if (u > field.levels[0].wide + rounding || v < -rounding || v > field.levels[0].high + rounding) return unknown;
    const double x = u / (1 << level) - .5, y = v / (1 << level) - .5;
    const auto cell = [&](int i, int j) -> double {
        i = around ? (i % grid.wide + grid.wide) % grid.wide : std::clamp(i, 0, grid.wide - 1);
        return grid.value[size_t(std::clamp(j, 0, grid.high - 1)) * grid.wide + i];
    };
    if (!smooth) return cell(int(std::floor(x + .5)), int(std::floor(y + .5)));
    const int i = int(std::floor(x)), j = int(std::floor(y));
    double sum = 0, all = 0;
    for (int k = 0; k < 4; ++k) {
        const double share = (k & 1 ? x - i : 1 - x + i) * (k >> 1 ? y - j : 1 - y + j), there = cell(i + (k & 1), j + (k >> 1));
        if (!std::isnan(there)) sum += share * there, all += share;
    }
    return all > 0 ? sum / all : double(unknown);
}

double WorldMap::read(const std::string& name, const Vec& up, double wide) const {
    const Field* field = find(name);
    if (!field) return unknown;
    const double own = stepY * degree * Planet::radius;
    const int level = wide > own ? int(std::lround(std::log2(wide / own))) : 0;
    return value(*field, std::min(level, int(field->levels.size()) - 1), up, true);
}

double WorldMap::nearest(const std::string& name, const Vec& up) const {
    const Field* field = find(name);
    return field ? value(*field, 0, up, false) : double(unknown);
}

ClimateAt climateFrom(std::shared_ptr<const WorldMap> map) {
    for (const char* name : {"warmth", "swing", "rain", "summer"})
        if (!map->has(name)) throw std::runtime_error(std::string("the climate has no field \"") + name + "\"");
    return [map](const Climate::Vec& up, double height) {
        Climate::Place out;
        out.warmth = map->read("warmth", up), out.swing = map->read("swing", up), out.rain = map->read("rain", up), out.summer = map->read("summer", up);
        // Its warmth is that of its own ground, which can be lower than ours.
        if (map->has("height")) out.warmth -= Climate::lapse * (std::max(0., height) - std::max(0., map->read("height", up)));
        if (map->has("sea")) out.sea = map->read("sea", up);
        out.north = up[1] >= 0;
        return out;
    };
}

Climate::World worldFrom(std::shared_ptr<const WorldMap> map) {
    if (!map->has("height")) throw std::runtime_error("the map has no field \"height\"");
    Climate::World out;
    out.height = [map](const Climate::Vec& up, double cell) { const double y = map->read("height", up, cell); return std::isnan(y) ? 0 : y; };
    if (map->has("sea")) out.sea = [map](const Climate::Vec& up, double cell) { const double share = map->read("sea", up, cell); return std::isnan(share) ? 0 : share; };
    return out;
}

void WorldMap::requireTerrain(const std::string& revision, double scale) const {
    if (terrainId != revision || revision.empty()) throw std::runtime_error("height-map revision mismatch");
    const auto* heights = find("height");
    if (!heights || !around || south != -90 || std::abs(heights->levels.front().high * stepY - 180) > 1e-8 || has("sea"))
        throw std::runtime_error("height-map requires full spherical dry coverage");
    for (const float v : heights->levels.front().value)
        if (!(std::abs(v * scale) <= 6000.001)) throw std::runtime_error("height-map needs finite elevations within +/-6000 m after scaling");
}

std::shared_ptr<const Landforms> landformsFrom(std::shared_ptr<const WorldMap> map, double scale) {
    if (!map->has("height")) throw std::runtime_error("the map has no field \"height\"");
    struct Heights : Landforms {
        std::shared_ptr<const WorldMap> map;
        double scale;
        std::vector<Landform> at(const std::vector<Vec>& up, double cell, const Noise&) const override {
            std::vector<Landform> out;
            for (const Vec& p : up) {
                const auto high = [&](const Vec& q) {
                    const double y = scale * map->read("height", q, cell), sea = map->has("sea") ? map->read("sea", q, cell) : 0;
                    // A file that knows no depths still has water.
                    return std::isnan(y) ? 0 : sea > 0 && y > -1 ? y * (1 - sea) - 400 * std::max(0., 2 * sea - 1) : y;
                };
                // Steep land in the file is taken for mountains.
                constexpr double off = 25000 / Planet::radius;
                // East and north. Another pair closer to the poles would see
                // other ground, and leave a step in the land where it begins.
                const double flat = std::hypot(p[0], p[2]);
                const Vec side = flat > 1e-9 ? Vec{p[2] / flat, 0, -p[0] / flat} : Vec{1, 0, 0};
                const Vec other{p[1] * side[2] - p[2] * side[1], p[2] * side[0] - p[0] * side[2], p[0] * side[1] - p[1] * side[0]};
                double low = 1e9, top = -1e9;
                for (const auto& [way, s] : {std::pair{&side, off}, {&side, -off}, {&other, off}, {&other, -off}}) {
                    Vec q;
                    for (int i = 0; i < 3; ++i) q[i] = p[i] + s * (*way)[i];
                    const double length = std::hypot(q[0], q[1], q[2]);
                    for (double& x : q) x /= length;
                    const double y = high(q);
                    low = std::min(low, y), top = std::max(top, y);
                }
                Landform l;
                l.height = high(p), l.detail = l.height > 0 ? 1 : .35;
                const double t = std::clamp((top - low - 150) / 900, 0., 1.);
                l.mountains = l.height > 0 ? t : .3 * t;
                out.push_back(l);
            }
            return out;
        }
    };
    auto out = std::make_shared<Heights>();
    out->scale = scale;
    out->map = std::move(map);
    return out;
}

Climate::World worldFrom(const Planet& planet) {
    if (planet.seaLevel() != Planet::none) return worldFrom(std::make_shared<WorldMap>(planet));
    Climate::World out;
    out.height = [planet](const Climate::Vec& up, double cell) { return planet.height(up, cell); };
    return out;
}

} // namespace parametric
