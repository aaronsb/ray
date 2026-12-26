// What tools/looks makes of a few bodies. Without a card, and without Ray.
#include "looks.h"
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QTemporaryDir>
#include <QJsonObject>
#include <QRegularExpression>
#include <cmath>
#include <cstdio>

static int faults = 0;
static void check(bool good, const char* what) { if (!good) ++faults, printf("FAILED: %s\n", what); }
static QJsonObject v(const QJsonValue& x) { return {{"value", x}}; }

static QJsonArray system(double kelvin, double radius, double orbit, double light, const char* cls = "rock", const char* water = "may be liquid") {
    return {QJsonObject{{"id", "star"}, {"kind", "star"}, {"temperature", v(kelvin)}, {"radius", v(radius)}},
        QJsonObject{{"id", "p1"}, {"kind", "planet"}, {"parent", "star"}, {"class", v(cls)}, {"orbit", v(orbit)}, {"light", v(light)}, {"water", v(water)}, {"air", v("can stay")}, {"sea", v(.11)}},
        QJsonObject{{"id", "p1.m1"}, {"kind", "moon"}, {"parent", "p1"}, {"class", v("rock")}, {"orbit", v(.002)}, {"light", v(light)}, {"air", v("lost")}}};
}
struct Read { double r, g, b, strength, size, sky; };
static Read read(const QString& text) {
    const auto m = QRegularExpression(R"(\(color (\S+) (\S+) (\S+)\) \(intensity (\S+)\) \(ambient (\S+)\) \(radius (\S+)\))").match(text);
    return {m.captured(1).toDouble(), m.captured(2).toDouble(), m.captured(3).toDouble(), m.captured(4).toDouble(), m.captured(6).toDouble(), m.captured(5).toDouble()};
}
static bool near(double a, double b) { return std::abs(a - b) <= 1e-3 * std::abs(b); }

int main(int, char** argv) {
    const QString scenes = argv[1];
    const auto earth = looks::scene(system(5772, 109.1, 1, 1), "p1", scenes);
    const auto e = read(earth.text);
    check(earth.refused.isEmpty(), "the Earth gets a scene");
    check(near(e.r, 1) && near(e.g, .83) && near(e.b, .58) && near(e.strength, 3.6) && near(e.size, .27), "the Earth's light is that of continents.scene");

    // Seed 190 with a star of .6 suns
    const auto cool = looks::scene(system(3900, 66, .993, .132, "rock", "frozen"), "p1", scenes);
    const auto c = read(cool.text);
    check(c.b / c.r < .7 * e.b / e.r && c.g / c.r < e.g / e.r, "a cool star is redder");
    check(c.strength < .132 * e.strength && c.strength > .05 * e.strength, "a cool star sends less of its light as visible light");
    check(c.size < e.size, "a small star is a small disc");
    check(cool.said.join(" ").contains("frozen"), "ice that Ray cannot show is said");
    check(cool.ground == earth.ground, "another star leaves the ground as it is");

    const auto hot = read(looks::scene(system(9000, 200, 2, 3), "p1", scenes).text);
    check(hot.b / hot.r > e.b / e.r, "a hot star is bluer");
    const auto close = looks::scene(system(5772, 109.1, .048, 417), "p1", scenes);
    check(near(read(close.text).strength, 4 * 3.6) && close.said.join(" ").contains("weaker"), "too much light is cut, and said");
    check(read(close.text).size <= 5.001, "the disc has a widest size");
    const auto outside = looks::scene(system(5772, 109.1, 18, .0028), "p1", scenes);
    check(near(read(outside.text).strength, .02 * 3.6) && outside.said.join(" ").contains("stronger"), "too little light is raised, and said");

    for (const auto& one : {c, hot, read(close.text), read(outside.text)}) check(near(one.sky / one.strength, e.sky / e.strength), "the light of the sky follows the star");
    check(near(e.sky, .34), "and at the Earth it is that of continents.scene");

    const auto moon = looks::scene(system(5772, 109.1, 1, 1), "p1.m1", scenes);
    check(near(read(moon.text).size, .27), "a moon sees the star from its planet's place");
    check(moon.said.join(" ").contains("no air"), "a sky that would be black is said");
    check(!looks::scene(system(5772, 109.1, 5, .04, "giant"), "p1", scenes).refused.isEmpty(), "a giant has no ground");
    check(!looks::scene(system(5772, 109.1, 1, 1), "star", scenes).refused.isEmpty(), "a star has no ground");
    check(!looks::scene(system(5772, 109.1, 1, 1), "p7", scenes).refused.isEmpty(), "a body that is not there");
    // Snow, for a system that the generator printed with its climates. What is worked
    // out here again has to be the climate that it printed.
    QJsonArray kept;
    for (QFile file(argv[2]); file.open(QIODevice::ReadOnly);) {
        for (const auto& line : file.readAll().split('\n')) if (const auto b = QJsonDocument::fromJson(line).object(); b.contains("kind")) kept << b;
        break;
    }
    int climates = 0;
    for (const auto& b : kept) {
        const auto body = b.toObject();
        const bool known = body["warmth"].toObject()["value"].isDouble();
        const auto table = looks::snow(kept, body["id"].toString());
        check(table.isEmpty() == !known, "a table for a body with a climate, and only then");
        if (!known) continue;
        ++climates;
        // The lowest height from which snow lies all year is the printed snow line.
        QStringList rows;
        for (const auto& row : table.split('\n')) if (!row.isEmpty() && row[0] != '#') rows << row;
        const auto lines = body["snow-line"].toObject()["value"].toArray();
        check(rows.size() == 20 && rows[0] == "snow 19 25 500" && lines.size() == 19, "the table has 19 latitudes");
        for (int i = 0; i < 19 && i + 1 < rows.size(); ++i) {
            const auto shares = rows[i + 1].split(' ');
            check(shares.size() == 25, "and 25 heights");
            int first = 0;
            while (first < shares.size() && shares[first] != "1") ++first;
            const double printed = lines[i].isDouble() ? lines[i].toDouble() : 1e9;
            check(first == 25 ? printed > 11999 : printed <= 500 * first + 1 && printed >= 500 * (first - 1) - 1, "snow stays where the climate printed it");
        }
    }
    check(climates > 0, "the kept system has a climate");

    // A Ray that reads such tables has one in its own scene.
    QTemporaryDir other;
    QDir(other.path()).mkdir("planet");
    QFile from(scenes + "/planet/continents.scene"), to(other.filePath("planet/continents.scene"));
    check(from.open(QIODevice::ReadOnly) && to.open(QIODevice::WriteOnly), "a folder of scenes");
    auto text = QString::fromUtf8(from.readAll()).remove(QRegularExpression(R"re( \(snow "[^"]+"\))re"));
    to.write(text.toUtf8()), to.close();
    const auto none = looks::scene(kept, "p12", other.path());
    check(none.snow.isEmpty() && !none.text.contains("(snow ") && none.said.join(" ").contains("cannot show the ice") == none.said.join(" ").contains("frozen"), "a Ray without tables gets none");
    check(to.open(QIODevice::WriteOnly) && to.write(text.replace("water))", "water) (snow \"earth.snow\"))").toUtf8()) > 0, "another scene"), to.close();
    const auto snowy = looks::scene(kept, "p12", other.path());
    check(!snowy.snow.isEmpty() && snowy.text.contains("(snow \"body.snow\")") && !snowy.text.contains("earth.snow"), "a Ray with tables gets that of the body");
    check(looks::scene(kept, "p12", other.path(), false).snow.isEmpty(), "but not for a question");
    check(looks::scene(system(5772, 109.1, 1, 1), "p1", other.path()).text.contains("(snow \"" + other.path() + "/planet/earth.snow\")"), "without a climate it keeps the table of its scene");
    printf(faults ? "%d checks failed\n" : "all checks passed\n", faults);
    return faults != 0;
}
