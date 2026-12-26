// The orbits, first as geometry, and then with clicks as somebody would make
// them, without a display. A folder as second argument gets pictures.
#include "letters.h"
#include "orbits.h"
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QWheelEvent>
#include <cmath>
#include <cstdio>
using namespace orbits;

int main(int argc, char** argv) {
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")) qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication app(argc, argv);
    int bad = 0;
    const auto check = [&](bool good, const QString& what) { good ? void() : void((++bad, printf("wrong: %s\n", qPrintable(what)))); };
    const auto near = [](double a, double b, double within = 1e-9) { return std::abs(a - b) <= within; };
    const double pi = std::acos(-1.);

    // An ellipse has the same sum of distances to both of its foci everywhere, and the parent is one of them.
    Path path{2, .4, .3, 1.1, .7, 0};
    const auto close = path.at(0), far = path.at(pi);
    check(near(std::sqrt(dot(close, close)), 2 * .6) && near(std::sqrt(dot(far, far)), 2 * 1.4), "the nearest and the farthest point");
    const auto other = close + far; // the second focus, since both are on one line with the first
    double high = 0, ahead = 0;
    for (int k = 0; k < 360; ++k) {
        const auto p = path.at(k * pi / 180), q = p - other, next = path.at((k + 1) * pi / 180);
        check(near(std::sqrt(dot(p, p)) + std::sqrt(dot(q, q)), 4), "the parent is not in the focus");
        high = std::max(high, std::asin(p[1] / std::sqrt(dot(p, p)))), ahead += p[2] * next[0] - p[0] * next[2];
    }
    check(near(high, .3, 1e-4), "the lean of the orbit");
    check(ahead > 0, "seen from above, bodies go around against the clock");
    Path rises{1, 0, .3, 1.1, 0, 0};
    check(near(rises.at(0)[0], std::cos(1.1)) && near(rises.at(0)[1], 0) && near(rises.at(0)[2], -std::sin(1.1)) && rises.at(.1)[1] > 0, "the line where it rises");
    const auto upright = axisOf(path, 0), leans = axisOf(path, .5);
    check(near(dot(upright, path.at(1)), 0) && near(dot(upright, path.at(2.5)), 0) && upright[1] > 0 && near(dot(upright, leans), std::cos(.5)) && near(dot(leans, leans), 1), "the axis stands upright on the orbit, and leans by the tilt");
    Path a, b;
    invent(a, "p4"), invent(b, "p4");
    check(a.node == b.node && a.place == b.place, "a name gives the same place each time");
    invent(b, "p5");
    check(a.node != b.node && a.nearest != b.nearest, "two names give two places");

    // These places are known to people by now, and Ray's sky shows the same ones. They were taken down
    // once and are not worked out here, so that another way to draw them does not go unnoticed.
    struct Fixed { const char* id; double eccentricity, lean, tilt; Vec body, axis; };
    const Fixed taken[] = {
        {"p12", 0.046, 0.0382, 1.3767, {-1.891335502788, -0.072459085929, 0.249567183099}, {0.377298089058, 0.215286754168, -0.900720692264}},
        {"p4.m1", 0.00542, 0.0256, 0, {1.762292592123, 0.051011896979, -0.935916974625}, {-0.021893110329, 0.999672337895, 0.013263052705}},
        {"earth", 0.0167, 0, 0.409, {1.503773417982, -0.000000000000, 1.367143144125}, {-0.122747544497, 0.917518973518, -0.378274997264}},
        {"p1", 0.6, 0.8, 2.5, {1.660185312211, 1.660600350469, -1.849076489858}, {0.105866175494, -0.977354601001, -0.183222096887}},
    };
    for (const auto& f : taken) {
        Path p{2, f.eccentricity, f.lean};
        invent(p, f.id);
        const auto from = p.body() - f.body, off = axisOf(p, f.tilt) - f.axis;
        check(std::sqrt(dot(from, from)) < 1e-9 && std::sqrt(dot(off, off)) < 1e-9, QString("%1 stands elsewhere than before, or its axis does").arg(f.id));
    }

    View view;
    view.width = 400, view.height = 300;
    const auto seen = [&](Vec p) { const auto at = view.project(p); return at ? *at - QPointF(200, 150) : QPointF(1e9, 1e9); };
    const auto shows = [&](const char* name, Vec right, Vec up) {
        for (const auto& side : sides)
            if (!qstrcmp(side.name, name)) view.yaw = side.yaw, view.pitch = side.pitch;
        const auto x = seen(right), y = seen(up);
        check(near(x.x(), 100) && near(x.y(), 0) && near(y.x(), 0) && near(y.y(), -100), QString("the view from ") + name);
    };
    shows("front", {1, 0, 0}, {0, 1, 0}), shows("back", {-1, 0, 0}, {0, 1, 0}), shows("right", {0, 0, -1}, {0, 1, 0});
    shows("left", {0, 0, 1}, {0, 1, 0}), shows("bottom", {1, 0, 0}, {0, 0, 1}), shows("top", {1, 0, 0}, {0, 0, -1});
    // Whatever one does with the mouse, what was below it stays below it.
    for (const double depth : {0., 1.}) {
        view = {.4, .5, {.1, .2, .3}, 100, depth, 400, 300};
        const auto held = view.target + view.right() * .5 + view.up() * .3;
        const auto before = *view.project(held);
        view.zoom(3, before);
        check(near(view.project(held)->x(), before.x(), 1e-6) && near(view.project(held)->y(), before.y(), 1e-6), "the wheel zooms toward the pointer");
        view.zoom(1. / 3, before), view.slide(12, -7);
        check(near(view.project(held)->x(), before.x() + 12, 1e-6) && near(view.project(held)->y(), before.y() - 7, 1e-6), "the picture follows a hand that slides it");
        const double level = view.target[1];
        view.push(5, 9);
        check(near(view.target[1], level), "the other plane is the one of reference");
    }
    view = {0, 0, {}, 100, 1, 400, 300};
    check(seen({1, 0, 1}).x() > 100 && seen({1, 0, -1}).x() < 100 && !view.project({0, 0, 50}), "what is nearer is larger, and nothing shows behind the eye");

    // A band is a circle in space: a ring around the pole from above, a line from the side, and an arc in between.
    const auto spread = [&](const Vec& axis, const View& eye) { // half of the width and of the height of the band at the equator, along its axis in the picture
        double wide = 0, high = 0;
        for (const auto& p : around(axis, 1, 0)) wide = std::max(wide, std::abs(dot(p, eye.right()))), high = std::max(high, std::abs(dot(p, eye.up())));
        return QPointF(wide, high);
    };
    View eye;
    const auto side = spread({0, 1, 0}, eye);
    eye.pitch = pi / 2;
    const auto above = spread({0, 1, 0}, eye);
    eye.pitch = std::asin(.3);
    const auto between = spread({0, 1, 0}, eye);
    check(near(side.x(), 1) && near(side.y(), 0) && near(above.x(), 1) && near(above.y(), 1) && near(between.x(), 1) && near(between.y(), .3), "the bands do not curve with the view");
    for (const auto& p : around(leans, .8, .6)) check(near(dot(p, p), 1) && near(dot(p, leans), .6), "a band does not lie on the ball");
    // With perspective, one looks at a body beside the middle from the side: the way to the eye is its own.
    View wide{0, 0, {}, 100, 1, 400, 300};
    const double eyes = 300 / 100. / (2 * std::tan(pi / 9));
    const auto beside = wide.from({1, 0, 0}).toward();
    check(near(beside[0] / beside[2], -1 / eyes) && near(wide.from({}).toward()[2], 1), "perspective does not turn the bands");

    // The pane.
    QFile file(QString::fromLocal8Bit(argc > 1 ? argv[1] : ""));
    if (!file.open(QIODevice::ReadOnly)) return printf("no system at %s\n", argc > 1 ? argv[1] : "the first argument"), 2;
    QJsonArray bodies;
    for (const auto& line : file.readAll().split('\n'))
        if (const auto o = QJsonDocument::fromJson(line).object(); o.contains("id")) bodies << o;
    const Look dark{"dark", "#07090d", "#d6d6cc", "#8b939e", "#3d4653", "#ff6b4a"}, bright{"light", "#ffffff", "#1a1a1a", "#707070", "#cdcdcd", "#b0341e"};
    Look look = dark;
    Link link;
    QJsonObject told;
    link.tell = [&](const QString& text) { told = QJsonDocument::fromJson(text.toUtf8()).object(); };
    OrbitsPane pane(link, look);
    QStringList sent;
    pane.send = [&](const QString& text) { sent << text; };
    pane.resize(1240, 620), pane.show();
    // So long, and from 400 on until the view stands still, which takes longer on a busy machine.
    const auto wait = [&](int ms) {
        QElapsedTimer t;
        for (t.start(); t.elapsed() < ms || (ms >= 400 && told["moving"].toBool() && t.elapsed() < 9000);) app.processEvents(QEventLoop::AllEvents, 10);
        pane.repaint();
    };
    const auto say = [&](const char* key, const QJsonValue& to) { link.now[key] = to; for (const auto& l : link.listeners) l({{"changed", key}, {"to", to}}); };
    link.now = {{"at", "star"}, {"bodies", bodies}, {"worlds", QJsonObject{{"p12", QJsonArray{"coast", "orbit", "home"}}}}};
    for (const auto& l : link.listeners) l({{"now", link.now}});
    wait(50);
    check(told.isEmpty() || told["places"].toArray().size() < 20, "it draws the system while it lies behind another pane");
    pane.front(true), wait(50);
    const auto place = [&](const char* kind, const QString& name) {
        for (const auto& p : told["places"].toArray())
            if (p.toObject()[kind] == name) return QPointF(p.toObject()["x"].toDouble(), p.toObject()["y"].toDouble());
        return QPointF(-1, -1);
    };
    const auto sizeOf = [&](const QString& name) {
        for (const auto& p : told["places"].toArray())
            if (p.toObject()["body"] == name) return p.toObject()["size"].toDouble();
        return -1.;
    };
    const auto mouse = [&](QEvent::Type type, QPointF at, Qt::KeyboardModifiers keys = {}) {
        const bool move = type == QEvent::MouseMove;
        QMouseEvent e(type, at, pane.mapToGlobal(at), move ? Qt::NoButton : Qt::LeftButton, type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, keys);
        QApplication::sendEvent(&pane, &e);
    };
    const auto click = [&](QPointF at, Qt::KeyboardModifiers keys = {}) { mouse(QEvent::MouseButtonPress, at, keys), mouse(QEvent::MouseButtonRelease, at, keys); };
    const auto drag = [&](QPointF by, Qt::KeyboardModifiers keys = {}) {
        const QPointF at(620, 400);
        mouse(QEvent::MouseButtonPress, at, keys);
        for (int k = 1; k <= 10; ++k) mouse(QEvent::MouseMove, at + by * k / 10, keys);
        mouse(QEvent::MouseButtonRelease, at + by, keys), wait(20);
    };
    const auto keep = [&](const QString& name) { if (argc > 2) pane.grab().save(QString::fromLocal8Bit(argv[2]) + "/" + name + ".png"); };

    keep("first");
    const auto escape = [&] {
        QKeyEvent e(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
        QApplication::sendEvent(&pane, &e), pane.repaint();
    };
    check(place("body", "p12").x() > 0 && place("body", "p4.m1").x() < 0, "planets show, and moons not yet");
    // Under all six views a click on a body means that body, or one that covers it.
    int hits = 0;
    for (const auto& side : sides) {
        click(place("word", side.name)), wait(400), keep(side.name);
        check(near(told["yaw"].toDouble(), side.yaw, 1e-6) && near(told["pitch"].toDouble(), side.pitch, 1e-6), QString("a click on ") + side.name);
        for (const auto& p : told["places"].toArray()) {
            const auto id = p.toObject()["body"].toString();
            if (id.isEmpty()) continue;
            const auto at = place("body", id);
            sent.clear(), click(at), pane.repaint();
            const auto got = told["held"].toString();
            const auto off = place("body", got) - at;
            check(sent.isEmpty() && std::hypot(off.x(), off.y()) < 1, QString("a click on %1 from the %2 means %3").arg(id, side.name, got));
            hits += got == id;
            escape();
            check(told["held"] == "" && told["under"] == "", "Esc does not close the card");
        }
    }
    check(hits > 70, QString("only %1 of 77 bodies can be hit").arg(hits));

    // There, and what circles it comes up.
    const auto start = place("body", "p4");
    mouse(QEvent::MouseMove, start + QPointF(6, 5)), wait(200), keep("hover");
    check(told["under"] == "p4" && told["held"] == "", "the pointer does not find p4");
    sent.clear(), click(start), wait(20), keep("card");
    check(place("word", "near").x() > 0 && place("word", "orbit").x() < 0 && place("word", "surface").x() < 0, "a giant that Ray cannot show has only one place");
    click(place("word", "near")), say("at", "p4");
    // It comes straight to the middle, and does not run out of the picture first.
    const auto whole = start - QPointF(620, 328.5);
    auto half = whole;
    for (int k = 0; k < 500 && std::hypot(half.x(), half.y()) >= .9 * std::hypot(whole.x(), whole.y()); ++k) wait(5), half = place("body", "p4") - QPointF(620, 328.5);
    keep("on the way");
    check(told["moving"].toBool() && std::hypot(half.x(), half.y()) < .9 * std::hypot(whole.x(), whole.y()) && near(half.x() * whole.y(), half.y() * whole.x(), 100), "the way to p4 is not straight");
    wait(500);
    const auto middle = place("body", "p4");
    check(sent == QStringList{"at p4"} && near(middle.x(), 620, 1) && near(middle.y(), 328.5, 1), "the view does not go to p4");
    check(place("body", "p4.m1").x() > 0 && place("body", "p4.m2").x() > 0, "the moons do not come up");
    check(told["under"] == "" && told["held"] == "", "a card stays where nobody points any more");
    keep("p4");
    QElapsedTimer drawing;
    drawing.start();
    for (int k = 0; k < 20; ++k) pane.repaint();
    check(drawing.elapsed() < 20 * 50, QString("a picture takes %1 ms").arg(drawing.elapsed() / 20.));
    if (argc > 2) printf("%.1f ms for a picture at p4\n", double(drawing.elapsed()) / 20);
    sent.clear(), click(place("path", "star"));
    check(sent == QStringList{"at star"}, "the way up");
    say("at", "star"), wait(800);
    for (const auto& [name, line] : {std::pair{"orbit", "go p12 orbit"}, {"surface", "go p12 coast"}}) {
        sent.clear(), click(place("body", "p12")), wait(20), keep("card of p12"), click(place("word", name));
        check(sent == QStringList{line}, QString("the way to the %1 says %2").arg(name, sent.join(", ")));
    }
    click(place("body", "p12")), wait(10), click({620, 40}), wait(10);
    check(told["held"] == "", "a click beside it does not close the card");
    // Zooming goes in with Ctrl, and out with Shift, by the parents. The line hears nothing.
    sent.clear(), click(place("body", "p4"), Qt::ControlModifier), wait(800), keep("in");
    check(told["stands"] == "p4" && told["orbits"] == "star" && near(place("body", "p4").x(), 620, 1) && place("body", "p4.m1").x() > 0, "Ctrl and a click do not fit p4 with its moons");
    click(place("body", "p4.m1"), Qt::ControlModifier), wait(800);
    wait(400), keep("in moon");
    check(told["stands"] == "p4.m1" && near(place("body", "p4.m1").x(), 620, 1) && sizeOf("p4.m1") > 150 && sizeOf("p4.m1") < 290, QString("a moon does not fill the view: %1 pixels").arg(sizeOf("p4.m1")));
    click({900, 60}, Qt::ShiftModifier), wait(1200);
    check(told["stands"] == "p4" && near(place("body", "p4").x(), 620, 1) && sizeOf("p4") < 40, "Shift and a click do not go out to the planet with its moons");
    // The planet by itself, and back.
    click(place("body", "p4"), Qt::ControlModifier), wait(1200), keep("in planet");
    check(told["stands"] == "p4" && sizeOf("p4") > 150, "a second click does not come to the planet itself");
    click(place("body", "p4"), Qt::ShiftModifier), wait(1200);
    check(told["stands"] == "p4" && sizeOf("p4") < 40, "nor does Shift lead back to its moons");
    click(place("body", "p4"), Qt::ShiftModifier), wait(800);
    check(told["stands"] == "star" && near(place("body", "star").x(), 620, 1), "nor to the star");
    // Somebody who came by the wheel goes out from what is in view.
    const auto turn = [&](QPointF at, int notches) {
        QWheelEvent e(at, pane.mapToGlobal(at), {}, {0, 120 * notches}, Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QApplication::sendEvent(&pane, &e), pane.repaint();
    };
    wait(400), turn(place("body", "p4"), 24);
    check(told["stands"] == "star" && place("body", "p4.m1").x() > 0, "the wheel does not come to p4");
    click({900, 60}, Qt::ShiftModifier), wait(1200); // beside all bodies
    check(told["stands"] == "p4" && sizeOf("p4") < 40, "after the wheel, Shift leaves out the moons of p4");
    click({900, 60}, Qt::ShiftModifier), wait(1200);
    check(told["stands"] == "star", "and then the star");
    click(place("body", "p12"), Qt::ControlModifier), wait(800), click(place("path", "star")), wait(800);
    check(told["stands"] == "star" && sent.isEmpty() && told["held"] == "", "the way back does not lead back, or it is a word of the line: " + sent.join(", "));
    sent = {"at star"};

    // Hands.
    const double yaw = told["yaw"].toDouble();
    drag({100, 0});
    check(!near(told["yaw"].toDouble(), yaw, .1), "dragging does not spin it");
    const auto stood = place("body", "star");
    drag({60, 30}, Qt::ShiftModifier);
    const auto moved = place("body", "star") - stood;
    check(near(moved.x(), 60, .5) && near(moved.y(), 30, .5), "Shift does not slide it");
    drag({40, -30}, Qt::ControlModifier);
    const auto pushed = place("body", "star") - stood - moved;
    check(near(pushed.x(), 40, .5) && pushed.y() < -5 && pushed.y() > -30, "Ctrl does not push it along the plane");
    const auto p12 = place("body", "p12");
    QWheelEvent wheel(p12, pane.mapToGlobal(p12), {}, {0, 240}, Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
    const double before = told["scale"].toDouble();
    QApplication::sendEvent(&pane, &wheel), wait(20);
    check(told["scale"].toDouble() > 1.4 * before, "the wheel does not zoom");
    // Back until all shows, and no further, with the star in the middle.
    QWheelEvent back(p12, pane.mapToGlobal(p12), {}, {0, -120}, Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
    for (int k = 0; k < 40; ++k) QApplication::sendEvent(&pane, &back);
    wait(20), keep("extents");
    check(near(told["scale"].toDouble(), told["extents"].toDouble(), 1e-6) && near(place("body", "star").x(), 620, .5) && near(place("body", "star").y(), 328.5, .5), "the wheel does not end where all shows");
    check(sent.size() == 1, "a moved view is a word of the line: " + sent.join(", "));

    // Other people change things.
    say("at", "p12"), wait(800);
    check(near(place("body", "p12").x(), 620, 1), "it does not follow the line");
    click(place("word", "true scale")), wait(400);
    check(near(told["true"].toDouble(), 1), "no true scale");
    say("at", "star"), wait(800), keep("true");
    check(told["cell"].toString().endsWith(" au") && told["scale"].toDouble() > 2 * told["extents"].toDouble(), "the view does not open on the main group: cell " + told["cell"].toString());
    click({900, 500}, Qt::ShiftModifier), wait(800);
    check(near(told["scale"].toDouble() / told["extents"].toDouble(), 1, 1e-6) && place("body", "p8").x() > 0, "the last step out does not show all");
    say("at", "p4"), wait(800), keep("true p4");
    check(told["cell"].toString().endsWith(" km"), "cells around a planet are in km: " + told["cell"].toString());
    say("at", "star"), wait(800);
    click(place("word", "perspective")), click(place("word", "even scale")), wait(400);
    check(near(told["depth"].toDouble(), 1) && near(told["true"].toDouble(), 0), "two clicks one after the other");
    keep("perspective");
    say("passing", QJsonArray{"p12", "p6"}), look = bright, pane.active(false), wait(20), keep("light"), pane.active(true);
    check(told["mode"] == "light", "the light page");
    say("bodies", QJsonArray{bodies[0]}), wait(20);
    check(place("body", "p12").x() < 0 && place("body", "star").x() > 0, "bodies that are gone still show");
    // The ring at 1 au is the orbit of 1 au, in both scales and between them.
    auto one = bodies[1].toObject(), two = one, star = bodies[0].toObject();
    const auto put = [](QJsonObject& b, const char* name, double v) { b[name] = QJsonObject{{"value", v}, {"unit", "au"}, {"origin", "stated"}}; };
    for (auto* b : {&one, &two}) put(*b, "eccentricity", 0), put(*b, "inclination", 0);
    one["id"] = "one", two["id"] = "two", put(one, "orbit", 1), put(two, "orbit", 7);
    look = dark, say("at", "star"), say("bodies", QJsonArray{star, one, two}), say("passing", {}), click(place("word", "top")), click(place("word", "ortho")), wait(400);
    const auto away = place("body", "one") - place("body", "star");
    check(near(std::hypot(away.x(), away.y()), told["rings"].toObject()["1"].toDouble() * told["scale"].toDouble(), .01), "the ring at 1 au lies elsewhere than an orbit of 1 au");
    keep("rings");
    // The signs point where they should, stand past the main group and not at the one far out, and cover nothing.
    const std::pair<const char*, Vec> ways[] = {{"center", {.568, .286, .772}}, {"one", {-.322, .262, -.910}}, {"two", {.912, .399, -.099}}, {"three", {.9, .3, .1}}, {"four", {.05, .99, .02}}, {"five", {-.4, -.7, .6}}, {"six", {.7, -.1, .3}}};
    QJsonArray signs;
    for (const auto& [name, way] : ways) signs << QJsonObject{{"name", name}, {"kind", signs.isEmpty() ? "galaxy" : "star"}, {"toward", QJsonArray{way[0], way[1], way[2]}}, {"distance", signs.isEmpty() ? 8275. : 3.6}, {"unit", "pc"}, {"origin", "made up"}};
    say("bodies", bodies), say("signs", signs), say("at", "star"), click(place("word", "slanted")), wait(400);
    int least = 9, looks = 0;
    double fewest = 0;
    QString fewestAt;
    const auto rect = [](const QJsonValue& v) { const auto a = v.toArray(); return QRectF(a[0].toDouble(), a[1].toDouble(), a[2].toDouble(), a[3].toDouble()); };
    const auto clear = [&](const QString& when, double size) {
        const auto posts = told["posts"].toArray();
        std::vector<QRectF> boxes;
        for (const auto& v : posts) {
            const auto p = v.toObject();
            const auto stood = p["foot"].toArray();
            const auto off = rect(p["arrow"]).center() - QPointF(stood[0].toDouble(), stood[1].toDouble());
            check(std::hypot(off.x(), off.y()) < 105 * size, when + ": a sign stands far from its place");
            for (const auto* part : {"arrow", "board"}) {
                const auto box = rect(p[part]);
                check(QRectF(0, 0, pane.width(), pane.height()).contains(box), when + ": a sign runs out of the picture");
                for (const auto& other : boxes) check(!other.intersects(box), when + ": two signs cover each other");
                for (const auto& n : told["names"].toArray()) check(!rect(n).intersects(box), when + ": a sign covers a name");
                for (const auto& s : told["places"].toArray()) {
                    const auto o = s.toObject();
                    if (o.contains("body")) check(!box.contains(o["x"].toDouble(), o["y"].toDouble()) && !box.intersects(QRectF(o["x"].toDouble() - .7 * o["size"].toDouble(), o["y"].toDouble() - .7 * o["size"].toDouble(), 1.4 * o["size"].toDouble(), 1.4 * o["size"].toDouble())), when + ": a sign covers " + o["body"].toString());
                }
                boxes.push_back(box);
            }
            View eye;
            eye.yaw = told["yaw"].toDouble(), eye.pitch = told["pitch"].toDouble();
            for (const auto& [name, way] : ways)
                if (p["name"] == name) {
                    const double x = p["way"].toArray()[0].toDouble(), y = p["way"].toArray()[1].toDouble(), wide_ = dot(way, eye.right()), high_ = -dot(way, eye.up());
                    check(near(x * high_, y * wide_, .1) && x * wide_ + y * high_ >= 0, when + ": the sign to " + name + " points elsewhere");
                }
        }
        check(when.contains("turned") || (!posts.isEmpty() && posts[0].toObject()["name"] == "center"), when + ": no sign to the center of the galaxy");
        if (int(posts.size()) < least) fewestAt = when;
        least = std::min(least, int(posts.size())), fewest += posts.size(), ++looks;
    };
    for (const double size : {1., 1.5, 2.}) {
        letters::size = size;
        for (const auto* scale : {"even scale", "true scale"}) {
            click(place("word", scale)), wait(400);
            click(place("word", QString(scale) == "true scale" ? "ortho" : "perspective"));
            for (const auto& side : sides) click(place("word", side.name)), wait(400), clear(QString("size %1, %2, %3").arg(size).arg(scale, side.name), size), keep(QString("signs %1 %2 %3").arg(size).arg(scale, side.name));
            for (int k = 0; k < 12; ++k) { drag({74, k % 2 ? 23. : -23.}), clear(QString("size %1, %2, turned %3 times").arg(size).arg(scale).arg(k + 1), size); keep(QString("signs %1 %2 turned %3").arg(size).arg(scale).arg(k + 1)); }
        }
        if (argc > 2) printf("size %.1f: at least %d of 7 signs (%s), %.1f on average\n", size, least, qPrintable(fewestAt), fewest / looks);
        check(least >= (size < 2 ? 5 : 4), QString("%1: only %2 of 7 signs find room").arg(fewestAt).arg(least));
        least = 9, fewest = looks = 0;
    }
    // In a small window with large letters it is crowded, and they still do not stand among the orbits.
    letters::size = 2, pane.resize(1000, 500);
    for (const auto* scale : {"even scale", "true scale"}) {
        click(place("word", scale)), click(place("word", "slanted")), wait(400), keep(QString("signs small %1").arg(scale));
        const auto star = place("body", "star");
        for (const auto& v : told["posts"].toArray()) {
            const auto p = v.toObject();
            const auto foot = p["foot"].toArray(), way = p["way"].toArray();
            const auto arrow = rect(p["arrow"]).center();
            const auto far = [&](double x, double y) { return std::hypot(x - star.x(), (y - star.y()) / std::sin(told["pitch"].toDouble())); };
            const double half = std::hypot(way[0].toDouble(), way[1].toDouble()) > 14 ? .5 : 0;
            check(far(arrow.x() - half * way[0].toDouble(), arrow.y() - half * way[1].toDouble()) > .85 * far(foot[0].toDouble(), foot[1].toDouble()), QString("small window, %1: the sign to %2 stands among the orbits").arg(scale, p["name"].toString()));
        }
    }
    letters::size = 1, pane.resize(1240, 620);
    click(place("word", "top")), wait(400);
    const auto first = told["posts"].toArray()[0].toObject()["foot"].toArray();
    const auto away_ = [&](QPointF p) { return std::hypot(p.x() - place("body", "star").x(), p.y() - place("body", "star").y()); };
    const double stands = away_({first[0].toDouble(), first[1].toDouble()});
    check(stands > 1.05 * away_(place("body", "p4")) && stands < .6 * away_(place("body", "p8")), QString("the signs stand %1 pixels from the star, p4 %2 and p8 %3").arg(stands).arg(away_(place("body", "p4"))).arg(away_(place("body", "p8"))));
    say("at", "p4"), wait(800);
    check(told["posts"].toArray().size() == 1 && told["posts"][0]["name"] == "star" && told["posts"][0]["far"].toString().endsWith(" au"), "from the moons of p4 no sign leads to the star");
    say("signs", QJsonArray()), say("at", "star"), wait(800);
    check(told["posts"].toArray().isEmpty(), "a star without neighbors has signs");
    letters::size = 1, click(place("word", "slanted")), click(place("word", "even scale")), wait(400);
    // Larger letters: nothing overlaps, and all words are still there.
    look.small = 2, say("bodies", bodies), say("at", "p4"), wait(800), keep("large");
    for (const auto& side : sides) check(place("word", side.name).x() > 0, "a word has no room");
    check(place("word", "slanted").x() < 1240 && place("path", "p4").x() < place("word", "ortho").x() && near(place("body", "p4").y(), (620 + 110 - 42) / 2., 1), "large letters push the drawing out of its place");
    if (!bad) printf("The orbits are ellipses around their parents, and hands and clicks do what they should.\n");
    return bad > 0;
}
