#include "world_map.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <sstream>
#include <stdexcept>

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
    std::optional<float> none;
    bool data = false;
    while (!data && std::getline(in, line)) {
        std::istringstream words(line);
        std::string key;
        if (!(words >> key)) continue;
        if (key == "data") {
            data = true;
        } else if (key == "fields") {
            for (std::string name; words >> name;) {
                if (has(name)) wrong("names the field \"" + name + "\" twice");
                fields.push_back({name, {}});
            }
        } else if (key == "note") {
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
    if (fields.empty()) wrong("names no fields");
    if (wide < 1 || high < 1 || wide > 1 << 16 || high > 1 << 16 || !(step > 0)) wrong("has no size, or one that cannot be");
    if (wide * step > 360 + 1e-6 || south < -90 - 1e-6 || south + high * step > 90 + 1e-6) wrong("reaches further than around the ball");
    around = std::abs(wide * step - 360) < 1e-6;
    for (auto& field : fields) {
        Grid grid{wide, high, std::vector<float>(size_t(wide) * high)};
        if (!in.read(reinterpret_cast<char*>(grid.value.data()), std::streamsize(grid.value.size() * sizeof(float)))) wrong("ends before the field \"" + field.name + "\" does");
        for (float& v : grid.value) if ((none && v == *none) || !std::isfinite(v)) v = unknown;
        field.levels.push_back(std::move(grid));
        // The mean of up to four known cells, again and again.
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
    }
    if (in.peek() != std::ifstream::traits_type::eof()) wrong("goes on after its last field");
}

const WorldMap::Field* WorldMap::find(const std::string& name) const {
    for (const auto& f : fields) if (f.name == name) return &f;
    return nullptr;
}

double WorldMap::value(const Field& field, int level, const Vec& up, bool smooth) const {
    const Grid& grid = field.levels[level];
    const double lat = std::asin(std::clamp(up[1], -1., 1.)) / degree;
    double lon = std::atan2(-up[2], up[0]) / degree - west;
    lon -= 360 * std::floor(lon / 360);
    // In cells of the file first, to see whether it reaches here.
    const double u = lon / step, v = (lat - south) / step;
    if (u > field.levels[0].wide || v < 0 || v > field.levels[0].high) return unknown;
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
    const double own = step * degree * Planet::radius;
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

} // namespace parametric
