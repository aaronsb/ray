// regions BODY [--heights FILE] < BODIES > LINES: the borders between the climates on a body, its coasts and
// the edge of the snow that lasts, as lines of longitude and latitude. README.md has the form.
#include "../climate/printed.h"
#include "../climate/table.h"
#include "../looks/ground.h"
#include "lines.h"
#include <QFile>
#include <QJsonDocument>
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <stdexcept>

namespace {

constexpr int wide = 720, high = 360; // cells of half a degree
struct Fineness { const char* name; double least, near; }; // the smallest patch in cells, and how far a point may lie off
constexpr Fineness sets[] = {{"coarse", 60, .9}, {"fine", 6, .2}};

double latitudeOf(int j) { return (j + .5) * 180 / high - 90; } // of the middle of a row, in degrees north

// The ground of Ray's own planet, from a file that the program tools/heights of Ray writes: for each cell, row by row
// from the south pole and from 180 degrees west, the meters above the sea, or that the sea is there.
constexpr int16_t wet = -32768;
std::vector<int16_t> groundFrom(const QString& name) {
    const auto wrong = [&](const QString& what) { throw std::runtime_error((name + ": " + what).toStdString()); };
    QFile file(name);
    if (!file.open(QIODevice::ReadOnly)) wrong(file.errorString());
    const auto all = file.readAll();
    const auto at = all.indexOf("\ndata\n");
    if (!all.startsWith("heights 1\nsize 720 360\n") || at < 0) wrong("it does not begin as a file of heights does");
    constexpr qsizetype cells = qsizetype(wide) * high;
    const auto plain = qUncompress(all.mid(at + 6));
    if (plain.size() != 2 * cells) wrong("it is not whole");
    std::vector<int16_t> out(cells);
    uint16_t before = 0; // each holds what it adds to the one before it, first all upper bytes and then all lower ones
    for (qsizetype k = 0; k < cells; ++k) out[size_t(k)] = int16_t(before = uint16_t(before + (uint8_t(plain[k]) << 8 | uint8_t(plain[k + cells]))));
    return out;
}

// What a cell can be. The classes are those of Köppen and Geiger by warmth alone, as if enough fell everywhere in every
// month. Words and colors are those of tools/worldmap/koppen.txt in Ray for the classes without a dry season. `warmth`
// goes from -1 for the coldest to 1 for the warmest, so that all bodies can have them in the same colors.
enum Kind { Sea, Land, EF, ET, Dd, Dc, Db, Da, Cc, Cb, Ca, A };
struct Word { const char *letters, *words, *color; double warmth; };
enum Cover { Bare = Land, White };
constexpr Word words[] = {{"sea", "under the sea", "#26548a", 0}, {"land", "land", "#bdbdbd", 0}, {"EF", "frost", "#737373", -1}, {"ET", "tundra", "#bdbdbd", -.8},
                          {"Dd", "cold, bitter winter", "#224462", -.62}, {"Dc", "cold, cold summer", "#356997", -.46}, {"Db", "cold, warm summer", "#5992c5", -.3}, {"Da", "cold, hot summer", "#9dbfdd", -.14},
                          {"Cc", "temperate, cold summer", "#359749", .2}, {"Cb", "temperate, warm summer", "#59c56e", .42}, {"Ca", "temperate, hot summer", "#9dddaa", .68}, {"A", "tropical", "#c43156", 1}};

Kind classOf(const std::array<double, 12>& celsius) {
    const auto [cold, warm] = std::minmax_element(celsius.begin(), celsius.end());
    const auto mild = std::count_if(celsius.begin(), celsius.end(), [](double t) { return t > 10; });
    if (*cold >= 18) return A;
    if (*warm < 10) return *warm > 0 ? ET : EF;
    const int summer = *warm >= 22 ? 0 : mild >= 4 ? 1 : 2; // hot, warm or cold
    if (*cold > 0) return Kind(Ca - summer);
    return summer == 2 && *cold < -38 ? Dd : Kind(Da - summer);
}
Kind classAt(const climate::Climate& c, double latitude, double height) {
    const double x = std::clamp((latitude / 180 + .5) * (c.places - 1), 0., c.places - 1.001), y = std::clamp(height / c.rise, 0., c.heights - 1.001);
    const int i = int(x), h = int(y);
    const double u = x - i, v = y - h;
    std::array<double, 12> year;
    for (int m = 0; m < 12; ++m) {
        const auto at = [&](int a, int b) { return double(c.months[a][b][m]); };
        year[m] = (1 - u) * ((1 - v) * at(i, h) + v * at(i, h + 1)) + u * ((1 - v) * at(i + 1, h) + v * at(i + 1, h + 1)) - 273.15;
    }
    return classOf(year);
}

// The height in meters from where snow stays all year, as Ray reads it from snowTable() for a forest: below the sea if
// even its shore has it, and far up if nothing has.
double snowFrom(const climate::Climate& c, double latitude) {
    const auto of = [&](int place) {
        const auto share = [&](int h) { return std::round(c.snow[place][h] * 1000) / 1000; }; // the table has three digits
        constexpr double always = .995;
        if (share(0) >= always) return -500.;
        for (int h = 1; h < c.heights; ++h)
            if (share(h) >= always) return c.rise * (h - 1 + (always - share(h - 1)) / (share(h) - share(h - 1)));
        return 20000.;
    };
    const double x = std::clamp(latitude / 180 + .5, 0., 1.) * (c.places - 1);
    const int i = std::min(int(x), c.places - 2);
    return (1 - (x - i)) * of(i) + (x - i) * of(i + 1);
}

double rounded(double x) { return std::round(x * 100) / 100; }

int run(int count, char** argument) {
    QString id;
    QString file = QStringLiteral(REGIONS_HEIGHTS);
    for (int i = 1; i < count; ++i) {
        const std::string word = argument[i];
        if (word == "--heights" && i + 1 < count) file = QString::fromLocal8Bit(argument[++i]);
        else if (id.isEmpty() && word[0] != '-') id = QString::fromStdString(word);
        else return std::fprintf(stderr, "regions BODY [--heights FILE] < BODIES\n"), 2;
    }
    if (id.isEmpty()) return std::fprintf(stderr, "regions BODY [--heights FILE] < BODIES\n"), 2;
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

    const auto height = groundFrom(file);
    regions::Labels places{wide, high, std::vector<int>(size_t(wide) * high)}, snow = places;
    for (int j = 0; j < high; ++j) {
        const double latitude = latitudeOf(j), from = known ? snowFrom(c, latitude) : 0;
        for (int i = 0; i < wide; ++i) {
            const size_t k = size_t(j) * wide + i;
            if (height[k] == wet) { places.cell[k] = snow.cell[k] = Sea; continue; }
            places.cell[k] = known ? classAt(c, latitude, height[k]) : Land;
            snow.cell[k] = known && (from < 0 || height[k] >= from) ? White : Bare; // below 0: also in basins deeper than the sea
        }
    }

    QJsonObject lines[3], poles;
    const auto put = [](QJsonArray& to, const regions::Line& l, const QString& left, const QString& right) {
        QJsonArray points;
        for (const auto& p : l.points) points << QJsonArray{rounded(p[0]), rounded(p[1])};
        to << QJsonObject{{"left", left}, {"right", right}, {"closed", l.closed}, {"points", points}};
    };
    for (const auto& [name, least, near] : sets) {
        QJsonArray outlines, coasts, edges;
        const auto clean = regions::cleaned(places, least);
        for (const auto& l : regions::linesOf(clean, near)) put(l.left == Sea || l.right == Sea ? coasts : outlines, l, words[l.left].letters, words[l.right].letters);
        if (known)
            for (const auto& l : regions::linesOf(regions::cleaned(snow, least), near))
                if (l.left != Sea && l.right != Sea) put(edges, l, l.left == White ? "snow" : "bare", l.right == White ? "snow" : "bare");
        lines[0][name] = outlines, lines[1][name] = coasts, lines[2][name] = edges;
        poles[name] = QJsonObject{{"south", words[clean.at(0, 0)].letters}, {"north", words[clean.at(0, high - 1)].letters}};
    }
    out["outlines"] = lines[0], out["coasts"] = lines[1], out["snow"] = lines[2], out["poles"] = poles;
    QJsonArray classes;
    auto shares = places.shares();
    for (const auto& [kind, share] : shares) { // the sea first, then from cold to warm, as they stand above
        QJsonObject one{{"letters", words[kind].letters}, {"words", words[kind].words}, {"color", words[kind].color}, {"share", std::round(share * 1e5) / 1e5}};
        if (kind != Sea) one["warmth"] = words[kind].warmth;
        classes << one;
    }
    const auto percent = [](double x) { return QString::number(100 * x, 'f', x < .01 && x > 0 ? 1 : 0) + " %"; };
    says << "Heights and coasts: Ray's own planet, " + percent(shares[Sea]) + " sea.";
    // The map does not follow the graph yet, and the renderer does.
    if (const auto its = looks::groundOf(body); its == looks::Ground::Ice || its == looks::Ground::Rock) says << "A stand-in: in Ray " + id + " has no sea.";
    else if (const int now = looks::seaPercent(body); now != looks::usualSea) says << QString("A stand-in: in Ray %1 has %2 % sea and other coasts.").arg(id).arg(now);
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
