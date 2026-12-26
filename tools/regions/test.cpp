// Lines between labels: made-up maps first, then what the program wrote for bodies (files as arguments).
#include "lines.h"
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <cstdio>
#include <set>
#include <string>

using namespace regions;
static int faults = 0;
static void check(bool good, const std::string& what) { if (!good && ++faults < 30) std::printf("FAILED: %s\n", what.c_str()); }

template <class Label> Labels made(int wide, int high, const Label& label) {
    Labels out{wide, high, std::vector<int>(size_t(wide) * high)};
    for (int j = 0; j < high; ++j) for (int i = 0; i < wide; ++i) out.cell[size_t(j) * wide + i] = label((i + .5) * 360 / wide - 180, (j + .5) * 180 / high - 90);
    return out;
}
static void whole(const std::vector<Line>& lines, const std::string& what) {
    for (const auto& l : lines) {
        check(l.points.size() > 1 && l.left != l.right, what + ": a line without two sides");
        check(l.closed == (l.points.front() == l.points.back()), what + ": closed where it closes");
        for (size_t k = 0; k < l.points.size(); ++k) {
            check(std::abs(l.points[k][0]) <= 180 && std::abs(l.points[k][1]) <= 90, what + ": within the map");
            if (k) check(std::abs(l.points[k][0] - l.points[k - 1][0]) < longest + .02, what + ": no long way between two points, and none across the map at the date line");
        }
    }
}
static double apart(const std::map<int, double>& a, std::map<int, double> b) {
    double most = 0;
    for (const auto& [n, s] : a) most = std::max(most, std::abs(s - b[n])), b.erase(n);
    for (const auto& [n, s] : b) most = std::max(most, std::abs(s));
    return most;
}

int main(int count, char** argument) {
    // Two belts: each edge goes around the globe, and is cut at the date line.
    const auto belts = made(360, 180, [](double, double y) { return y > 40 ? 2 : y > -20 ? 1 : 0; });
    auto lines = linesOf(belts, .3);
    whole(lines, "belts");
    check(lines.size() == 2, "two edges, not " + std::to_string(lines.size()));
    for (const auto& l : lines) check(std::abs(l.points.front()[0] - l.points.back()[0]) == 360 && std::abs(l.points[7][1] - (l.left + l.right == 3 ? 40 : -20)) < 1e-9, "an edge around the globe keeps its latitude");
    check(apart(belts.shares(), sharesOf(lines, 0, 2)) < 1e-6, "belts keep their areas");

    // A patch over the date line, one at home, and one around the north pole.
    const auto round = [](double x, double y, double at, double north, double r) { return std::hypot(std::remainder(x - at, 360.) * std::cos(y * M_PI / 180), y - north) < r; };
    const auto patches = made(720, 360, [&](double x, double y) { return y > 75 ? 3 : round(x, y, 178, 10, 20) ? 1 : round(x, y, -40, -30, 15) ? 2 : 0; });
    lines = linesOf(patches, .1);
    whole(lines, "patches");
    int closed = 0, cut = 0;
    for (const auto& l : lines) closed += l.closed, cut += !l.closed && (l.left == 1 || l.right == 1) && std::abs(l.points.front()[0]) == 180 && std::abs(l.points.back()[0]) == 180;
    check(lines.size() == 4 && closed == 1 && cut == 2, "one patch is closed, and one in two pieces that end at the date line");
    check(apart(patches.shares(), sharesOf(lines, 0, 3)) < .001, "patches keep their areas, also at the pole");

    // Three that meet, which gives lines with ends. No border twice.
    const auto three = made(360, 180, [](double x, double y) { return y > 80 || y < -80 ? 0 : x < -60 ? 1 : x < 60 ? 2 : 3; });
    lines = linesOf(three, .1);
    whole(lines, "three");
    std::set<std::pair<int, int>> pairs;
    for (const auto& l : lines) pairs.insert(std::minmax(l.left, l.right));
    // Each touches the two caps, and each other, at 60, -60 and the date line. The two caps are one label.
    check(pairs.size() == 6 && lines.size() == 9, "nine borders, not " + std::to_string(lines.size()));
    check(apart(three.shares(), sharesOf(lines, 0, 0)) < .001, "three keep their areas");

    // Small patches go, and with them their lines.
    const auto specks = made(360, 180, [](double x, double y) { return int(std::abs(x) < 1 && std::abs(y) < 1); });
    check(linesOf(cleaned(specks, 3), .1).size() == 1 && linesOf(cleaned(specks, 5), .1).empty(), "a patch of four cells goes when five are the least");

    // Bodies, by what the program wrote alone.
    for (int n = 1; n < count; ++n) {
        const std::string name = argument[n];
        QFile file(argument[n]);
        check(file.open(QIODevice::ReadOnly), "no file " + name);
        const auto body = QJsonDocument::fromJson(file.readAll()).object();
        std::map<QString, int> number;
        const auto of = [&](const QJsonValue& v) { return number.emplace(v.toString(), int(number.size())).first->second; };
        std::map<int, double> cells;
        for (const QJsonValue c : body["classes"].toArray()) cells[of(c["letters"])] = c["share"].toDouble();
        check(!body["says"].toArray().isEmpty(), name + ": says what stands in");
        if (cells.empty()) continue;
        // The share of sea is that of the body, or of the nearest file: 11 % has 10, 64 has 60, 97 has 95, and no sea is none.
        const double wet = cells.count(of("sea")) ? cells[of("sea")] : 0, wished = name == "dry.json" ? 0 : name == "p12-wet.json" ? .6 : name == "p4.json" ? .95 : .1;
        check(std::abs(wet - wished) < .012, name + ": " + std::to_string(wet) + " of the map is sea, not " + std::to_string(wished));
        check((wished > 0) == !body["coasts"]["fine"].toArray().isEmpty(), name + ": coasts are there if there is a sea");
        // The sea first, and then from cold to warm.
        double before = -2;
        for (const QJsonValue c : body["classes"].toArray()) {
            const bool isSea = c["letters"].toString() == "sea";
            check(isSea == !c.toObject().contains("warmth") && (isSea ? before == -2 : c["warmth"].toDouble() > before), name + ": from cold to warm");
            if (!isSea) before = c["warmth"].toDouble();
        }
        // p12 of seed 190 leans by 79 degrees, p4 of 1797 by 102. The note is only for these.
        const bool leans = body["says"].toVariant().toStringList().join(' ').contains("poles get more light");
        check(leans == (name.rfind("p12", 0) == 0 || name.rfind("p4", 0) == 0), name + ": warm poles are explained");
        double all = 0;
        for (const auto& [k, s] : cells) all += s;
        check(std::abs(all - 1) < 1e-3, name + ": the shares are of the whole globe");
        for (const char* set : {"coarse", "fine"}) {
            std::vector<Line> found;
            size_t points = 0;
            for (const char* what : {"outlines", "coasts"})
                for (const QJsonValue l : body[what][set].toArray()) {
                    Line line{of(l["left"]), of(l["right"]), l["closed"].toBool(), {}};
                    for (const QJsonValue p : l["points"].toArray()) line.points.push_back({p.toArray()[0].toDouble(), p.toArray()[1].toDouble()});
                    check((std::string(what) == "coasts") == (l["left"].toString() == "sea" || l["right"].toString() == "sea"), name + ": coasts are where the sea is");
                    points += line.points.size(), found.push_back(line);
                }
            whole(found, name);
            const double off = apart(cells, sharesOf(found, of(body["poles"][set]["south"]), of(body["poles"][set]["north"])));
            std::printf("%s, %s: %zu lines, %zu points, shares off by at most %.2f %% of the globe\n", name.c_str(), set, found.size(), points, 100 * off);
            check(off < .01, name + ": the lines enclose the areas of the cells");
            check((points > 20 || cells.size() == 1) && points < 4000, name + ": a number of points that can be drawn");
        }
    }
    std::printf(faults ? "%d checks failed\n" : "all checks passed\n", faults);
    return faults != 0;
}
