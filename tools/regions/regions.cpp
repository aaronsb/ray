// regions BODY [--heights FILE] < BODIES > LINES: the borders between the climates on a body, its coasts and
// the edge of the snow that lasts, as lines of longitude and latitude. README.md has the form.
#include "../climate/printed.h"
#include "../climate/table.h"
#include "land/globe.h"
#include "land/planet.h"
#include "land/snow.h"
#include "land/world_map.h"
#include "lines.h"
#include <QFile>
#include <QJsonDocument>
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <thread>
#include <unistd.h>

using namespace parametric;
namespace {

constexpr int sea = -1, ground = 0, wide = 720, high = 360; // labels beside those of Koppen, and cells of half a degree
struct Fineness { const char* name; double least, near; }; // the smallest patch in cells, and how far a point may lie off
constexpr Fineness sets[] = {{"coarse", 60, .9}, {"fine", 6, .2}};

std::array<double, 2> middle(int i, int j) { return {(i + .5) * 360 / wide - 180, (j + .5) * 180 / high - 90}; } // of a cell, degrees east and north
Planet::Vec toward(int i, int j) { const auto [east, north] = middle(i, j); return globe::direction(north * M_PI / 180, east * M_PI / 180); }

// Ray's own planet, as in scenes/planet/continents.scene: height above the sea and share of water for each cell, as a
// map that worldmap reads as well. Takes some 40 seconds of one core, so it is made once and kept.
void makeHeights(const std::string& path) {
    PlanetSpec spec;
    spec.seed = 1, spec.landforms = "plates", spec.sea = .71;
    const Planet planet = planetOf(spec);
    std::vector<float> value(2 * size_t(wide) * high);
    std::atomic<int> next{0};
    std::vector<std::thread> pool;
    for (int t = std::clamp(int(std::thread::hardware_concurrency()) / 2, 1, 16); t; --t)
        pool.emplace_back([&] {
            for (int j; (j = next++) < high;)
                for (int i = 0; i < wide; ++i) {
                    const size_t k = size_t(j) * wide + i;
                    const auto up = toward(i, j);
                    value[k] = float(planet.height(up, 50000) - planet.seaLevel());
                    value[k + size_t(wide) * high] = planet.water(up, 8192, false).wet();
                }
        });
    for (auto& t : pool) t.join();
    const auto part = path + "." + std::to_string(getpid()); // whole or not at all, also if two of these run at once
    std::ofstream out(part, std::ios::binary);
    out << "ray-map 1\nsize " << wide << " " << high << "\nfrom -180 -90\nstep .5\nnote Ray's own planet of seed 1, plates, sea .71\nfields height sea\ndata\n";
    out.write(reinterpret_cast<const char*>(value.data()), std::streamsize(value.size() * sizeof(float)));
    out.close();
    if (!out) throw std::runtime_error(part + ": cannot be written");
    std::filesystem::rename(part, path);
}

// The class of Köppen and Geiger by warmth alone: as if enough fell everywhere in every month.
Koppen classFor(const climate::Climate& c, double latitude, double height) {
    const double x = std::clamp((latitude / 180 + .5) * (c.places - 1), 0., c.places - 1.001), y = std::clamp(height / c.rise, 0., c.heights - 1.001);
    const int i = int(x), h = int(y);
    const double u = x - i, v = y - h;
    Year year;
    for (int m = 0; m < 12; ++m) {
        const auto at = [&](int a, int b) { return double(c.months[a][b][m]); };
        year.warmth[m] = (1 - u) * ((1 - v) * at(i, h) + v * at(i, h + 1)) + u * ((1 - v) * at(i + 1, h) + v * at(i + 1, h + 1)) - 273.15;
        year.rain[m] = 1000;
    }
    return classOf(year);
}

// Their letters, words and colors are those of the classes without a dry season in koppen.txt, without the rain.
struct Kind { QString letters, words, color; };
std::map<int, Kind> kinds() {
    std::ifstream file(REGIONS_CLASSES);
    if (!file) throw std::runtime_error(std::string("There is no ") + REGIONS_CLASSES);
    const auto hex = [](int r, int g, int b) { char text[8]; std::snprintf(text, sizeof text, "#%02x%02x%02x", r & 255, g & 255, b & 255); return QString(text); };
    std::map<int, Kind> out;
    std::map<std::string, Kind> groups;
    for (std::string line; std::getline(file, line);) {
        std::istringstream in(line);
        std::string key, letters, group, words;
        int number = 0, r = 0, g = 0, b = 0;
        in >> key;
        if (key == "group") in >> letters >> r >> g >> b, std::getline(in >> std::ws, words), groups[letters] = {QString::fromStdString(letters), QString::fromStdString(words), hex(r, g, b)};
        if (key != "class") continue;
        in >> number >> letters >> group >> r >> g >> b, std::getline(in >> std::ws, words);
        if (group == "A") { if (number == int(Koppen::Af)) out[number] = groups[group]; }
        else if (group == "E") out[number] = {QString::fromStdString(letters), QString::fromStdString(words), hex(r, g, b)};
        else if (letters.size() == 3 && letters[1] == 'f') out[number] = {QString::fromStdString({letters[0], letters[2]}), groups[group].words + ", " + QString::fromStdString(words.substr(words.find(' ') + 1)), hex(r, g, b)};
    }
    return out;
}

// From -1 for the coldest class to 1 for the warmest, so that all bodies can have them in the same colors. 0 is land of
// which nothing is known.
double warmthOf(const QString& letters) {
    static const std::map<QString, double> all{{"EF", -1}, {"ET", -.8}, {"Dd", -.62}, {"Dc", -.46}, {"Db", -.3}, {"Da", -.14}, {"Cc", .2}, {"Cb", .42}, {"Ca", .68}, {"A", 1}};
    const auto it = all.find(letters);
    return it == all.end() ? 0 : it->second;
}

double rounded(double x) { return std::round(x * 100) / 100; }

int run(int count, char** argument) {
    QString id;
    std::string file = REGIONS_HEIGHTS;
    for (int i = 1; i < count; ++i) {
        const std::string word = argument[i];
        if (word == "--heights" && i + 1 < count) file = argument[++i];
        else if (id.isEmpty() && word[0] != '-') id = QString::fromStdString(word);
        else return std::fprintf(stderr, "regions BODY [--heights FILE] < BODIES\n"), 2;
    }
    if (id.isEmpty()) { // only the heights, for whoever builds this
        return makeHeights(file), 0;
    }
    QJsonArray bodies;
    QFile in;
    if (!in.open(stdin, QIODevice::ReadOnly)) return std::fprintf(stderr, "nothing to read\n"), 1;
    for (const auto& line : in.readAll().split('\n')) if (const auto b = QJsonDocument::fromJson(line).object(); b.contains("kind")) bodies << b;
    const auto body = climate::printedBody(bodies, id);
    if (body.isEmpty()) return std::fprintf(stderr, "There is no %s.\n", qPrintable(id)), 1;

    QJsonObject out{{"body", id}, {"classes", QJsonArray()}};
    for (const char* what : {"outlines", "coasts", "snow"}) out[what] = QJsonObject{{"coarse", QJsonArray()}, {"fine", QJsonArray()}};
    QJsonArray says;
    const auto print = [&] { out["says"] = says, std::printf("%s\n", QJsonDocument(out).toJson(QJsonDocument::Compact).constData()); return 0; };
    const auto kind = body["kind"].toString(), cls = climate::printedValue(body, "class").toString();
    if (kind != "planet" && kind != "moon") return says << id + " is a " + kind + ". It has no ground.", print();
    if (cls == "giant" || cls == "hulled") return says << id + " has no ground, only gas.", print();
    if (!(climate::printedValue(body, "pressure").toDouble() > 0)) return says << id + " has no air, so there are no climates to tell apart.", print();

    QJsonArray reasons; // more than a figure has room for
    climate::Climate c;
    const auto warmth = body["warmth"].toObject();
    if (warmth["value"].isDouble()) c = climate::climateOf(climate::fromPrinted(bodies, id));
    else c.outside = warmth.isEmpty() ? "it was not asked for" : warmth["none"].toString().toStdString();
    const bool known = c.outside.empty();
    reasons << "Ray's own planet stands in for the heights and coasts of every body with ground.";
    if (known) {
        reasons << "The climate is that of " + id + ", by latitude and height. How dry a place is, is not known, so no desert, steppe or dry season is shown.";
        if (!c.note.empty()) reasons << "On the climate: " + QString::fromStdString(c.note) + ".";
    }

    if (!std::filesystem::exists(file)) makeHeights(file);
    const WorldMap map(file);
    std::istringstream table(known ? climate::snowTable(c) : "snow 2 2 1\n0 0\n0 0\n");
    const Snow white(table);
    regions::Labels places{wide, high, std::vector<int>(size_t(wide) * high)}, snow = places;
    for (int j = 0; j < high; ++j) {
        const double latitude = middle(0, j)[1], from = white.at(latitude * M_PI / 180).forest;
        for (int i = 0; i < wide; ++i) {
            const size_t k = size_t(j) * wide + i;
            const auto up = toward(i, j);
            const double y = map.nearest("height", up);
            const bool wet = map.nearest("sea", up) >= .5;
            places.cell[k] = wet ? sea : known ? int(classFor(c, latitude, y)) : ground;
            snow.cell[k] = wet ? sea : known && (from < 0 || y >= from); // below 0: also in basins deeper than the sea
        }
    }

    auto names = kinds();
    names[sea] = {"sea", "under the sea", "#26548a"}, names[ground] = {"land", "land", "#bdbdbd"};
    QJsonObject lines[3], poles;
    const auto put = [](QJsonArray& to, const regions::Line& l, const QString& left, const QString& right) {
        QJsonArray points;
        for (const auto& p : l.points) points << QJsonArray{rounded(p[0]), rounded(p[1])};
        to << QJsonObject{{"left", left}, {"right", right}, {"closed", l.closed}, {"points", points}};
    };
    for (const auto& [name, least, near] : sets) {
        QJsonArray outlines, coasts, edges;
        const auto clean = regions::cleaned(places, least);
        for (const auto& l : regions::linesOf(clean, near)) put(l.left == sea || l.right == sea ? coasts : outlines, l, names.at(l.left).letters, names.at(l.right).letters);
        if (known)
            for (const auto& l : regions::linesOf(regions::cleaned(snow, least), near))
                if (l.left != sea && l.right != sea) put(edges, l, l.left ? "snow" : "bare", l.right ? "snow" : "bare");
        lines[0][name] = outlines, lines[1][name] = coasts, lines[2][name] = edges;
        poles[name] = QJsonObject{{"south", names.at(clean.at(0, 0)).letters}, {"north", names.at(clean.at(0, high - 1)).letters}};
    }
    out["outlines"] = lines[0], out["coasts"] = lines[1], out["snow"] = lines[2], out["poles"] = poles;
    QJsonArray classes;
    auto shares = places.shares();
    std::vector<int> order; // the sea first, then from cold to warm
    for (const auto& [n, share] : shares) order.push_back(n);
    std::sort(order.begin(), order.end(), [&](int a, int b) { return a == sea || (b != sea && warmthOf(names.at(a).letters) < warmthOf(names.at(b).letters)); });
    for (const int n : order) {
        QJsonObject one{{"letters", names.at(n).letters}, {"words", names.at(n).words}, {"color", names.at(n).color}, {"share", std::round(shares[n] * 1e5) / 1e5}};
        if (n != sea) one["warmth"] = warmthOf(names.at(n).letters);
        classes << one;
    }
    const auto percent = [](double x) { return QString::number(100 * x, 'f', x < .01 && x > 0 ? 1 : 0) + " %"; };
    says << "Heights and coasts: Ray's own planet, " + percent(shares[sea]) + " sea.";
    const auto own = climate::printedValue(body, "sea");
    if (known) says << "Warmth: the climate of " + id + (own.isDouble() ? ", which has " + percent(own.toDouble()) + " sea." : ".") << "No rain is known.";
    else says << "No climate is known: " + QString::fromStdString(c.outside) + ".";
    // Over a year a pole and the equator get the same light at a tilt of 54 degrees. 102 is as 78, with north below.
    if (const double tilt = climate::printedValue(body, "tilt").toDouble(); known && std::min(tilt, 180 - tilt) > 54) {
        says << "Tilt " + QString::number(tilt, 'f', 0) + ": over the year the poles get more light than the equator.";
        reasons << "The axis leans by " + QString::number(tilt, 'f', 0) + " degrees" + (tilt > 90 ? ", which counts as " + QString::number(180 - tilt, 'f', 0) : QString()) + ". From about 54 on, the poles get more light over the year than the equator.";
    }
    out["reasons"] = reasons;
    out["classes"] = classes;
    return print();
}
} // namespace

int main(int count, char** argument) {
    try {
        return run(count, argument);
    } catch (const std::exception& e) {
        return std::fprintf(stderr, "%s\n", e.what()), 1;
    }
}
