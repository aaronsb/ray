// worldmap - draws the standpoint classification map of one or more worlds:
// what it is like to stand at each place, after Koeppen. No graphics card.
#include "land/globe.h"
#include "land/world_map.h"
#include "scene/scene_loader.h"
#include <QFontMetricsF>
#include <QGuiApplication>
#include <QImage>
#include <QPainter>
#include <atomic>
#include <cstdio>
#include <filesystem>
#include <thread>
#include <unistd.h>

using namespace parametric;
namespace {

constexpr const char* usage = R"(worldmap sheet.png world [world ...]

A world starts with one of these:
  --seed n            Ray's own planet
  --scene file.scene  the planet of a scene
  --heights file.map  heights from a file, and its sea if it has one

and can go on with:
  --sea share         puts so much of a seed or a scene under water, from 0 to 1
  --landforms plates  continents and ocean floors, in place of today's land,
                      with 71 % under water unless --sea says otherwise.
                      Or a file.map with heights, whose sea stands at 0
  --save file.map     writes its heights and sea, for another tool
  --climate file.map  a climate from a file, or classes. Without it, Ray's rule
  --classes file.txt  a table of classes with their colors and words
  --name "text"       what the sheet calls it
  --note "text"       the line below the name

It prints the share of each group and class, one a line, with tabs between.
tools/worldmap/README.md has the form of the files.
)";

constexpr double degree = M_PI / 180;
constexpr int wide = 720, high = 360; // places looked at, every half degree
constexpr int unknown = -1, underSea = -2, beyond = -3; // no class, sea, and no height either

struct Class { QString name, group, words; QColor color; };
struct Table {
    QString title;
    std::vector<Class> groups; // group is empty
    std::map<int, Class> classes;
    std::string path;

    explicit Table(const std::string& path) : path(path) {
        const auto wrong = [&](const std::string& what) { throw std::runtime_error(path + ": " + what); };
        std::ifstream in(path);
        if (!in) wrong("cannot be opened");
        for (std::string line; std::getline(in, line);) {
            if (line.empty() || line[0] == '#') continue;
            std::istringstream words(line);
            std::string key, name, group, rest;
            int number = 0, r = -1, g = -1, b = -1;
            words >> key;
            if (key == "title") {
                std::getline(words >> std::ws, rest);
                title = QString::fromStdString(rest);
                continue;
            }
            if (key == "class") words >> number >> name >> group;
            else if (key == "group") words >> name;
            else wrong("has a line that does not fit: " + line);
            words >> r >> g >> b;
            const QColor color(r, g, b);
            if (!words || !color.isValid()) wrong("has a line that does not fit: " + line);
            std::getline(words >> std::ws, rest);
            const Class made{QString::fromStdString(name), QString::fromStdString(group), QString::fromStdString(rest), color};
            if (key == "group") groups.push_back(made);
            else if (number < 0 || !classes.emplace(number, made).second) wrong("has a number below 0, or twice: " + line);
        }
        for (const auto& [n, c] : classes)
            if (std::none_of(groups.begin(), groups.end(), [&](const Class& g) { return g.name == c.group; })) wrong("has no group for the class " + c.name.toStdString());
        if (classes.empty()) wrong("has no classes");
    }
};

struct World {
    QString name, note;
    Climate::World ground; // of a file, or made from the next two
    std::optional<int64_t> seed;
    std::optional<double> sea; // the share asked for, if any
    double wet = 0;            // the share it has, or -1 for a sea at height 0
    std::string forms = landformsKinds().front().name; // or the path of a file
    std::map<std::string, double> values; // parameters of the landforms
    std::string from; // where the heights come from
    std::string climateFile, tableFile, saveFile;
    std::shared_ptr<const Table> table;
    std::vector<float> height; // of each place
    std::vector<int> kind;     // a number of the table, or one of those below 0
    std::shared_ptr<const WorldMap> file; // of the heights, if they come from one
    std::map<int, double> share; // of the land that is known, in percent
    double known = 0;            // and how much of the land that is

    void look();
};

// The landforms that go by this name, or none, for the path of a file.
const LandformsKind* kindOf(const std::string& name) {
    for (const auto& k : landformsKinds()) if (name == k.name) return &k;
    return nullptr;
}

void World::look() {
    if (seed) {
        const auto* known = kindOf(forms);
        wet = sea.value_or(known ? known->sea : -1);
        const Planet planet = known ? planetOf({*seed, forms, values, wet}) : Planet(*seed, wet, landformsFrom(std::make_shared<WorldMap>(forms)));
        const bool sea = planet.seaLevel() != Planet::none;
        if (forms != landformsKinds().front().name) {
            const auto at = planet.home();
            if (std::hypot(at[0], at[1], at[2]) - Planet::radius > planet.seaLevel())
                std::printf("%s\tstart\t%.2f\t%.2f\tdegrees north and east\n", name.toUtf8().constData(), globe::latitude(at) / degree, globe::longitude(at) / degree);
        }
        if (sea) std::printf("%s\tlevel\t-\t%.1f\tmeters of the sea\n", name.toUtf8().constData(), planet.seaLevel());
        if (sea || !saveFile.empty()) {
            const auto map = std::make_shared<WorldMap>(planet);
            if (!saveFile.empty()) map->save(saveFile);
            ground = sea ? worldFrom(std::shared_ptr<const WorldMap>(map)) : worldFrom(planet);
        } else {
            ground = worldFrom(planet);
        }
    }
    const auto heights = file;
    std::shared_ptr<const WorldMap> file;
    if (!climateFile.empty()) file = std::make_shared<WorldMap>(climateFile);
    const bool classes = file && file->has("class");
    if (tableFile.empty()) tableFile = file && !file->classes().empty() ? file->classes() : RAY_CLASSES;
    table = std::make_shared<Table>(tableFile);
    const ClimateAt climate = !file ? [rule = Climate(ground)](const Climate::Vec& up, double y) { return rule.at(up, y); } : classes ? ClimateAt() : climateFrom(file);

    height.resize(size_t(wide) * high), kind.resize(height.size());
    const double cell = M_PI * Planet::radius / high;
    std::atomic<int> next{0};
    std::atomic<bool> below{false};
    std::vector<std::thread> pool;
    for (int t = std::clamp(int(std::thread::hardware_concurrency()) / 2, 1, 16); t; --t)
        pool.emplace_back([&] {
            for (int j; (j = next++) < high;)
                for (int i = 0; i < wide; ++i) {
                    const auto up = globe::direction(((j + .5) / high - .5) * M_PI, ((i + .5) / wide - .5) * 2 * M_PI);
                    const size_t k = size_t(j) * wide + i;
                    const double y = ground.height(up, cell);
                    height[k] = float(y);
                    if (ground.sea && ground.sea(up, cell) >= .5) {
                        kind[k] = underSea;
                    } else if (heights && std::isnan(heights->read("height", up, cell))) {
                        kind[k] = beyond;
                    } else if (classes) {
                        const double n = file->nearest("class", up);
                        if (n < 0 || n > 1e6) below = true;
                        kind[k] = n >= 0 && n <= 1e6 ? int(std::lround(n)) : unknown;
                    } else {
                        const auto p = climate(up, y);
                        kind[k] = p.known() ? int(p.kind()) : unknown;
                    }
                }
        });
    for (auto& t : pool) t.join();
    if (below) throw std::runtime_error(climateFile + ": has a class below 0 or above a million");

    double land = 0;
    for (int j = 0; j < high; ++j)
        for (int i = 0; i < wide; ++i) {
            const int n = kind[size_t(j) * wide + i];
            const double area = std::cos(((j + .5) / high - .5) * M_PI);
            if (n == underSea || n == beyond) continue;
            land += area;
            if (n == unknown) continue;
            if (!table->classes.count(n)) throw std::runtime_error("The class " + std::to_string(n) + " is not in " + table->path);
            known += area, share[n] += area;
        }
    for (auto& [n, s] : share) s *= 100 / known;
    known *= land > 0 ? 100 / land : 0;
}

// ---- The sheet

constexpr int margin = 40, gap = 50;
const QColor ink(34, 34, 34), quiet(100, 100, 100), blank(238, 238, 238);

QColor blend(const std::vector<QColor>& row, double at) {
    at = std::clamp(at, 0., 1.) * double(row.size() - 1);
    const int k = std::min(int(at), int(row.size()) - 2);
    const double f = at - k;
    const auto mix = [&](int a, int b) { return int(std::lround(a + f * (b - a))); };
    return QColor(mix(row[k].red(), row[k + 1].red()), mix(row[k].green(), row[k + 1].green()), mix(row[k].blue(), row[k + 1].blue()));
}
const std::vector<QColor> depths{{203, 217, 230}, {122, 160, 196}, {38, 84, 132}}; // down to 6000 m
const std::vector<QColor> heights{{237, 233, 214}, {205, 187, 142}, {158, 122, 78}, {101, 67, 45}, {52, 32, 26}};

QFont fontOf(double size, bool strong = false) {
    QFont font("sans-serif");
    font.setPixelSize(int(size)), font.setBold(strong);
    return font;
}
void write(QPainter& p, double x, double y, const QString& text, double size, const QColor& color = ink, bool strong = false) {
    p.setFont(fontOf(size, strong)), p.setPen(color), p.drawText(QPointF(x, y), text);
}
QString shorten(const QString& text, double size, double room, bool strong = false) { return QFontMetricsF(fontOf(size, strong)).elidedText(text, Qt::ElideRight, room); }

// The projection of Mollweide, which keeps areas: a class covers as much of the
// picture as of the world.
double bow(double lat) {
    double t = lat;
    for (int k = 0; k < 50 && std::abs(std::cos(t)) > 1e-6; ++k) t -= (2 * t + std::sin(2 * t) - M_PI * std::sin(lat)) / (2 + 2 * std::cos(2 * t));
    return t;
}
template <class Paint> void globe(QPainter& p, const QRect& box, const World& world, const Paint& paint) {
    QImage image(box.size(), QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    const auto at = [&](int i, int j) { return world.height[size_t(std::clamp(j, 0, high - 1)) * wide + (i + wide) % wide]; };
    for (int y = 0; y < box.height(); ++y)
        for (int x = 0; x < box.width(); ++x) {
            // Four looks for each pixel, for smooth edges.
            int r = 0, g = 0, b = 0, count = 0;
            for (int s = 0; s < 4; ++s) {
                const double v = 1 - 2 * (y + .25 + .5 * (s >> 1)) / box.height(), t = std::asin(v), u = (2 * (x + .25 + .5 * (s & 1)) / box.width() - 1) / std::cos(t);
                if (!(std::abs(u) < 1)) continue;
                const double lat = std::asin(std::clamp((2 * t + std::sin(2 * t)) / M_PI, -1., 1.));
                const int j = std::clamp(int((lat / M_PI + .5) * high), 0, high - 1), i = std::clamp(int((u + 1) / 2 * wide), 0, wide - 1);
                const size_t k = size_t(j) * wide + i;
                // Light from the northwest, so that mountains show.
                const double light = world.kind[k] == underSea ? 1 : std::clamp(1 + (at(i + 1, j) - at(i - 1, j) - at(i, j + 1) + at(i, j - 1)) / -5000., .8, 1.12);
                const QColor c = paint(k);
                r += std::min(255, int(c.red() * light)), g += std::min(255, int(c.green() * light)), b += std::min(255, int(c.blue() * light)), ++count;
            }
            if (count) image.setPixel(x, y, qPremultiply(qRgba(r / count, g / count, b / count, 255 * count / 4)));
        }
    p.drawImage(box.topLeft(), image);
    for (const int lat : {-60, -30, 0, 30, 60}) {
        const double t = bow(lat * degree), y = box.center().y() - std::sin(t) * box.height() / 2, half = std::cos(t) * box.width() / 2;
        p.setPen(QPen(QColor(0, 0, 0, 80), 1)), p.drawLine(QPointF(box.center().x() - half, y), QPointF(box.center().x() + half, y));
        write(p, box.center().x() + half + 6, y + 5, QString::number(std::abs(lat)) + (lat > 0 ? "°N" : lat < 0 ? "°S" : "°"), 13, quiet);
    }
}

QImage sheetOf(const std::vector<World>& worlds) {
    const int count = int(worlds.size()), column = count > 4 ? 600 : count > 2 ? 760 : 940, map = column - 60, tall = map / 2;
    const int width = std::max(2 * margin + count * column + (count - 1) * gap, 1500);
    // One legend for each table, with the classes that some world has.
    std::vector<std::pair<std::shared_ptr<const Table>, std::map<int, bool>>> legends;
    for (const auto& w : worlds) {
        auto it = std::find_if(legends.begin(), legends.end(), [&](const auto& l) { return l.first->path == w.table->path; });
        if (it == legends.end()) it = legends.insert(it, {w.table, {}});
        for (const auto& [n, s] : w.share) it->second[n] = true;
    }
    int entries = 0;
    for (const auto& [table, used] : legends) {
        int most = 0;
        for (const auto& g : table->groups) most = std::max(most, int(std::count_if(used.begin(), used.end(), [&](const auto& u) { return table->classes.at(u.first).group == g.name; })));
        entries += 100 + 28 * most;
    }
    const int top = 170, second = top + tall + 80, steps = second + tall + 80, shares = steps + 250, bars = shares + 60 + 46 * count, height = bars + 30 + entries + 20;
    QImage sheet(width, height, QImage::Format_ARGB32_Premultiplied);
    sheet.fill(Qt::white);
    QPainter p(&sheet);
    p.setRenderHint(QPainter::Antialiasing), p.setRenderHint(QPainter::TextAntialiasing);
    write(p, margin, 56, "Standpoint classification map", 30, ink, true);

    // One scale of heights for all, so that they compare. The top thousandth
    // of the land may lie above it.
    std::vector<float> all;
    for (const auto& w : worlds) for (size_t k = 0; k < w.height.size(); ++k) if (w.kind[k] != underSea && w.kind[k] != beyond) all.push_back(w.height[k]);
    double highest = 1000;
    if (!all.empty()) {
        const auto it = all.begin() + ptrdiff_t(all.size() * .999);
        std::nth_element(all.begin(), it, all.end());
        highest = std::max(1000., std::ceil(*it / 1000.) * 1000);
    }
    for (int k = 0; k < count; ++k) {
        const auto& w = worlds[k];
        const int x = margin + k * (column + gap);
        write(p, x, 112, shorten(w.name, 23, column, true), 23, ink, true);
        write(p, x, 138, shorten(w.note, 15, column), 15, quiet);
        globe(p, {x, top, map, tall}, w, [&](size_t i) { return w.kind[i] == underSea ? depths[0] : w.kind[i] < 0 ? blank : w.table->classes.at(w.kind[i]).color; });
        write(p, x, second - 12, "Height", 17, ink, true);
        globe(p, {x, second, map, tall}, w, [&](size_t i) { return w.kind[i] == beyond ? blank : w.kind[i] == underSea ? blend(depths, -w.height[i] / 6000) : blend(heights, w.height[i] / highest); });
    }
    // How much of the surface lies at which height, in steps of 200 m.
    constexpr int least = -8000, most = 6000, each = 200, room = 150;
    double tallest = 0;
    std::vector<std::vector<double>> found(count, std::vector<double>((most - least) / each));
    for (int k = 0; k < count; ++k) {
        for (int j = 0; j < high; ++j)
            for (int i = 0; i < wide; ++i) {
                if (worlds[k].kind[size_t(j) * wide + i] == beyond) continue;
                const double y = worlds[k].height[size_t(j) * wide + i], area = std::cos(((j + .5) / high - .5) * M_PI) * M_PI / 2 / high / wide;
                found[k][size_t(std::clamp(int(std::floor((y - least) / each)), 0, int(found[k].size()) - 1))] += area;
            }
        tallest = std::max(tallest, *std::max_element(found[k].begin(), found[k].end()));
    }
    for (int k = 0; k < count; ++k) {
        const int x = margin + k * (column + gap);
        const double bar = double(map) / double(found[k].size());
        write(p, x, steps, QString("Share of the surface at each height, up to %1 %").arg(100 * tallest, 0, 'f', 0), 17, ink, true);
        for (size_t i = 0; i < found[k].size(); ++i) {
            const double y = least + (double(i) + .5) * each, size = found[k][i] / tallest * room;
            p.fillRect(QRectF(x + double(i) * bar, steps + 20 + room - size, bar - 1, size), y < 0 ? blend(depths, -y / 6000) : blend(heights, y / highest));
        }
        p.setPen(QPen(quiet, 1)), p.drawLine(x, steps + 20 + room, x + map, steps + 20 + room);
        for (int y = least; y <= most; y += 2000) write(p, x + double(y - least) / (most - least) * map - (y < 0 ? 18 : 8), steps + 40 + room, QString::number(y / 1000), 13, quiet);
        write(p, x + map + 14, steps + 40 + room, "km", 13, quiet);
    }
    for (int k = 0; k < 300; ++k) p.fillRect(margin + k, second + tall + 14, 1, 14, blend(heights, k / 299.));
    write(p, margin + 310, second + tall + 27, QString("0 to %1 m").arg(int(highest)), 14, quiet);

    write(p, margin, shares + 34, "Share of the land in percent", 17, ink, true);
    double names = 0;
    for (const auto& w : worlds) names = std::max(names, QFontMetricsF(fontOf(16)).horizontalAdvance(w.name));
    names = std::min(names, 420.) + 20;
    for (int k = 0; k < count; ++k) {
        const auto& w = worlds[k];
        const double y = shares + 56 + 46 * k, room = width - 2 * margin - names;
        write(p, margin, y + 24, shorten(w.name, 16, names - 16), 16);
        double x = margin + names;
        for (const auto& g : w.table->groups) {
            double share = 0;
            for (const auto& [n, s] : w.share) if (w.table->classes.at(n).group == g.name) share += s;
            const double wide = share / 100 * room;
            if (share <= 0) continue;
            p.fillRect(QRectF(x, y, std::max(1., wide - 2), 36), g.color);
            const QColor on = .3 * g.color.red() + .59 * g.color.green() + .11 * g.color.blue() > 125 ? ink : Qt::white;
            const QString number = QString::number(share, 'f', share < 1 ? 1 : 0), full = g.name + " " + g.words + " " + number;
            const QFontMetricsF size(fontOf(15));
            const QString text = size.horizontalAdvance(full) + 12 < wide ? full : size.horizontalAdvance(g.name + " " + number) + 12 < wide ? g.name + " " + number : QString();
            if (!text.isEmpty()) write(p, x + 8, y + 24, text, 15, on);
            x += wide;
        }
    }

    int y = bars + 50;
    for (const auto& [table, used] : legends) {
        write(p, margin, y, "Classes: " + table->title, 17, ink, true);
        const double each = double(width - 2 * margin) / std::max<size_t>(1, table->groups.size());
        int most = 0;
        for (size_t g = 0; g < table->groups.size(); ++g) {
            const double x = margin + each * double(g);
            write(p, x, y + 30, shorten(table->groups[g].name + "  " + table->groups[g].words, 15, each - 10, true), 15, ink, true);
            int row = 0;
            for (const auto& [n, yes] : used) {
                const auto& c = table->classes.at(n);
                if (c.group != table->groups[g].name) continue;
                const double line = y + 44 + 28 * row++;
                p.fillRect(QRectF(x, line, 24, 20), c.color);
                write(p, x + 32, line + 16, shorten(c.name + "  " + c.words, 15, each - 42), 15);
            }
            most = std::max(most, row);
        }
        y += 100 + 28 * most;
    }
    return sheet;
}

int64_t number(const std::string& text) {
    size_t end = 0;
    int64_t out = -1;
    try { out = std::stoll(text, &end); } catch (const std::exception&) {}
    if (end != text.size() || out < 0) throw std::runtime_error("A seed is a whole number, not \"" + text + "\"");
    return out;
}

double share(const std::string& text) {
    size_t end = 0;
    double out = -1;
    try { out = std::stod(text, &end); } catch (const std::exception&) {}
    if (end != text.size() || !(out >= 0 && out <= 1)) throw std::runtime_error("The share of a sea goes from 0 to 1, not \"" + text + "\"");
    return out;
}

int run(const std::vector<std::string>& words) {
    if (words.size() < 3 || words[0].rfind("--", 0) == 0) {
        std::fputs(usage, words.size() == 1 && words[0] == "--help" ? stdout : stderr);
        return words.size() == 1 && words[0] == "--help" ? 0 : 1;
    }
    std::vector<World> worlds;
    const auto file = [](const std::string& path) { return std::filesystem::path(path).filename().string(); };
    for (size_t k = 1; k < words.size(); k += 2) {
        const auto& key = words[k];
        if (k + 1 == words.size()) throw std::runtime_error("Nothing follows " + key);
        const auto& value = words[k + 1];
        if (key == "--seed" || key == "--scene" || key == "--heights") {
            worlds.push_back({});
            auto& w = worlds.back();
            if (key == "--seed") {
                w.seed = number(value), w.from = "seed " + value, w.name = "Ray's planet, seed " + QString::fromStdString(value);
            } else if (key == "--scene") {
                SceneData scene;
                // The loader tells of its meshes on the output, which is for shares.
                std::fflush(stdout);
                const int out = dup(1);
                dup2(2, 1);
                const bool good = SceneLoader::loadFile(value, scene);
                std::fflush(stdout), dup2(out, 1), close(out);
                if (!good) throw std::runtime_error(value + " cannot be read");
                if (!scene.planet || !scene.land) throw std::runtime_error(value + " has no planet. Its scene needs (planet (seed n))");
                const auto& spec = scene.planetSpec;
                w.forms = spec.landforms, w.values = spec.values;
                if (spec.sea != kindOf(spec.landforms)->sea) w.sea = spec.sea;
                w.seed = scene.land, w.from = "seed " + std::to_string(*scene.land), w.name = QString::fromStdString(file(value));
            } else {
                w.file = std::make_shared<WorldMap>(value), w.ground = worldFrom(w.file), w.from = file(value), w.name = QString::fromStdString(w.from);
            }
            continue;
        }
        if (worlds.empty()) throw std::runtime_error(key + " needs a world before it: --seed, --scene or --heights");
        auto& w = worlds.back();
        if (key == "--climate") w.climateFile = value;
        else if (key == "--classes") w.tableFile = value;
        else if (key == "--landforms") {
            if (!w.seed) throw std::runtime_error("--landforms is for --seed and --scene. A file has its own");
            w.forms = value, w.values.clear();
        } else if (key == "--sea" || key == "--save") {
            if (!w.seed) throw std::runtime_error(key + " is for --seed and --scene. A file brings its own sea");
            if (key == "--save") w.saveFile = value;
            else w.sea = share(value);
        } else if (key == "--name") w.name = QString::fromStdString(value);
        else if (key == "--note") w.note = QString::fromStdString(value);
        else throw std::runtime_error("There is no option " + key + ". worldmap --help lists them");
    }
    for (auto& w : worlds) {
        w.look();
        if (w.note.isEmpty()) w.note = QString::fromStdString("Heights from " + w.from + (w.forms == landformsKinds().front().name ? "" : kindOf(w.forms) ? " and its " + w.forms : " and " + file(w.forms)) + ", climate from " + (w.climateFile.empty() ? "Ray's rule" : file(w.climateFile)) + (w.wet > 0 ? ", " + QString::number(100 * w.wet).toStdString() + " % under water" : w.ground.sea ? "" : ", no sea"));
        const auto line = [&](const char* what, const Class& c, double share) {
            std::printf("%s\t%s\t%s\t%.1f\t%s\n", w.name.toUtf8().constData(), what, c.name.toUtf8().constData(), share, c.words.toUtf8().constData());
        };
        for (const auto& g : w.table->groups) {
            double share = 0;
            for (const auto& [n, s] : w.share) if (w.table->classes.at(n).group == g.name) share += s;
            line("group", g, share);
        }
        for (const auto& [n, s] : w.share) line("class", w.table->classes.at(n), s);
        std::printf("%s\tknown\t-\t%.1f\tof the land\n", w.name.toUtf8().constData(), w.known);
    }
    if (!sheetOf(worlds).save(QString::fromStdString(words[0]))) throw std::runtime_error(words[0] + " cannot be written. Its name has to end in .png or .jpg");
    return 0;
}
} // namespace

int main(int argc, char** argv) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QGuiApplication app(argc, argv);
    try {
        return run({argv + 1, argv + argc});
    } catch (const std::exception& e) {
        std::fprintf(stderr, "%s\n", e.what());
        return 1;
    }
}
