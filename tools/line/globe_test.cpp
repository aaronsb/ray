// The ball and its map as numbers, and the hand that turns it. globe_test REGIONS.json ...
#include "ball.h"
#include <QApplication>
#include <QFile>
#include <QJsonDocument>
#include <cmath>
#include <cstdio>
#include <map>

using namespace globe;
static int bad = 0;
static void check(bool good, const QString& what) { if (!good) ++bad, printf("wrong: %s\n", qPrintable(what)); }
static double apart(QPointF a, QPointF b) { return std::hypot(std::remainder(a.x() - b.x(), 360.) * std::cos(a.y() * M_PI / 180), a.y() - b.y()); }

int main(int argc, char** argv) {
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")) qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication app(argc, argv);

    // The map and back, and its known measures: the poles are lines of .59 of the equator.
    double off = 0;
    for (double e = -175; e <= 175; e += 25) for (double n = -88; n <= 88; n += 8) off = std::max(off, apart({e, n}, unflat(flat({e, n}, 40), 40).value_or(QPointF(0, 90))));
    check(off < 1e-6, QString("the map and back is off by %1 degrees").arg(off));
    check(std::abs(flat({179.9999, 0}).x() - 1) < 1e-5 && std::abs(flat({0, 90}).y() - height) < 1e-5 && std::abs(flat({179.9999, 90}).x() - .59) < .01, "the size of the map");
    check(!unflat({.95, height * .9}) && !unflat({0, height * 1.01}), "beside the map lies no place");
    // Areas are true: each patch of the map has the share that it has on a ball.
    for (const double n : {0., 30., 60., 80.}) {
        const auto a = flat({0, n}), b = flat({1, n}), c = flat({0, n + 1});
        const double on = (b.x() - a.x()) * (c.y() - a.y()), ball = std::cos((n + .5) * M_PI / 180);
        static const double at0 = on / ball;
        check(std::abs(on / ball / at0 - 1) < .02, QString("the area at %1 degrees").arg(n));
    }

    // What one sees and back, from any side and with any lean.
    View view;
    off = 0;
    for (const double lean : {0., 79., 132.}) for (const QPointF at : {QPointF(20, 17.5), QPointF(-170, -60), QPointF(5, 90)}) {
        view.at = at, view.lean = lean;
        for (double e = -180; e < 180; e += 15) for (double n = -85; n <= 85; n += 17)
            if (const auto p = view.seen({e, n}); p[2] > .05) off = std::max(off, apart({e, n}, *view.place({p[0], p[1]})));
        check(apart(at, *view.place({0, 0})) < 1e-9, "the middle is the place one looks at");
    }
    check(off < 1e-6, QString("seen and back is off by %1 degrees").arg(off));
    // North leans to the right by the tilt, as in the figure.
    view.at = {0, 0}, view.lean = 30;
    check(std::abs(view.seen({0, 90})[0] - .5) < 1e-9 && view.seen({0, 90})[1] > 0, "north leans to the right");
    // The place under the hand goes with it.
    view = {{40, 10}, 79};
    const auto held = *view.place({0, 0});
    view.turn({.05, .03});
    const auto now = view.seen(held);
    check(std::hypot(now[0] - .05, now[1] - .03) < .003, "the ball goes with the hand");

    // Rings: one before the ball, the ball before the other half, and a gap that lets one through.
    Globe ringed;
    ringed.view = {{0, 20}, 0}, ringed.rings = {{"r", 1.5, 2, Qt::blue}};
    const QPointF middle(500, 500);
    const auto ring = [&](double x, double y) { return ringed.onRing(middle + QPointF(x, -y) * 100, middle, 100); };
    check(ring(1.7, 0) && std::abs(ring(1.7, 0)->second - 1.7) < 1e-9, "a ring beside the ball");
    check(ring(0, -1.7 * std::sin(20 * M_PI / 180)).has_value(), "the ring lies before the ball");
    check(!ring(0, 1.7 * std::sin(20 * M_PI / 180)), "the ball hides the ring behind it");
    check(!ring(1.2, 0) && !ring(2.1, 0), "nothing between the ball and the ring, or outside");

    // Regions from lines alone, against the shares that came from the cells.
    for (int k = 1; k < argc; ++k) {
        QFile file(argv[k]);
        if (!file.open(QIODevice::ReadOnly)) { check(false, QString("no file ") + argv[k]); continue; }
        const auto o = QJsonDocument::fromJson(file.readAll()).object();
        for (const bool fine : {false, true}) {
            const auto s = Surface::read(o, fine);
            check(!s.says.isEmpty(), "it says what it is based on");
            if (!s.known()) { check(!s.at({0, 0}) && o["classes"].toArray().isEmpty(), "nothing is made up"); continue; }
            std::map<const Region*, double> found;
            double all = 0;
            for (double n = -89.75; n < 90; n += .5) for (double e = -179.75; e < 180; e += .5) found[s.at({e, n})] += std::cos(n * M_PI / 180), all += std::cos(n * M_PI / 180);
            // Where two lines cross, a whole meridian could get the wrong region: a thin upright streak.
            int streak = 0;
            for (int i = 0; i < Surface::wide; ++i) {
                const auto cell = [&](int by, int j) { return s.cells[size_t(j) * Surface::wide + (i + by + Surface::wide) % Surface::wide]; };
                int alone = 0;
                for (int j = 0; j < Surface::high; ++j) alone += cell(0, j) != cell(-1, j) && cell(-1, j) == cell(1, j);
                streak = std::max(streak, alone);
            }
            check(streak < 16, QString("%1: a streak of %2 degrees along a meridian").arg(argv[k]).arg(streak / 2.));
            for (const auto& r : s.regions) check(std::abs(found[&r] / all - r.share) < .012, QString("%1, %2: %3 of the surface, not %4").arg(argv[k], r.letters).arg(found[&r] / all).arg(r.share));
        }
    }

    // The hand: a pull turns the ball, a click on the map turns it there, and the handle sends a word.
    const Look look{"dark", "#07090d", "#d6d6cc", "#8b939e", "#3d4653", "#ff6b4a"};
    QWidget on;
    on.resize(1000, 600);
    Ball ball(&on, look);
    QString told, sent;
    ball.tell = [&](const QString& t) { told = t; }, ball.send = [&](const QString& t) { sent = t; }, ball.changed = [] {};
    QString chosen;
    ball.chosen = [&](const QString& t) { chosen = t; };
    const auto place = [](const char* what, int x, int y, int w, int h) { return QJsonObject{{"what", what}, {"of", "p"}, {"x", x}, {"y", y}, {"width", w}, {"height", h}, {"color", QJsonObject{{"dark", "#00ff00"}}}, {"tilt", 0}, {"open", true}, {"others", true}}; };
    ball.put({place("globe", 0, 100, 300, 300), place("atlas", 400, 100, 400, 195), place("drawer", 820, 100, 20, 200)}, 1);
    check(ball.press({150, 250}) && ball.move({180, 250}) && ball.release({180, 250}) && told.contains("turned"), "a pull turns the ball");
    check(ball.press({150, 250}) && !ball.release({150, 250}), "a click without a pull is a click on the body");
    const auto rows = ball.rows("p");
    check(rows.size() == 1 && rows[0].first == "here" && ball.rows("q").empty(), "the card says where one clicked");
    check(QRegularExpression("^[\\d.]+ [NS] [\\d.]+ [EW]$").match(ball.spot("p")).hasMatch() && ball.spot("q").isEmpty(), "and go takes that place: " + ball.spot("p"));
    check(ball.press({600, 197}) && ball.release({600, 197}) && chosen == "p", "a click on the map asks for the card");
    check(ball.press({150, 250}) && !ball.release({150, 250}) && ball.rows("p")[0].second.startsWith("0."), "turns the ball there: " + ball.rows("p")[0].second);
    check(!ball.press({350, 250}) && !ball.press({405, 105}), "beside the two nothing is held");
    check(ball.press({830, 200}) && ball.release({830, 200}) && sent == "set atlas-with-others closed", "the handle sends: " + sent);
    if (!bad) printf("The ball turns, and shows the same places as its map.\n");
    return bad ? 1 : 0;
}
