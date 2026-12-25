// The orbits, first as geometry, and then with clicks as somebody would make
// them, without a display. A folder as second argument gets pictures.
#include "orbits.h"
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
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
    Path a, b;
    invent(a, "p4"), invent(b, "p4");
    check(a.node == b.node && a.place == b.place, "a name gives the same place each time");
    invent(b, "p5");
    check(a.node != b.node && a.nearest != b.nearest, "two names give two places");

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
    const auto wait = [&](int ms) { for (QElapsedTimer t = [] { QElapsedTimer t; t.start(); return t; }(); t.elapsed() < ms;) app.processEvents(QEventLoop::AllEvents, 10); pane.repaint(); };
    const auto say = [&](const char* key, const QJsonValue& to) { link.now[key] = to; for (const auto& l : link.listeners) l({{"changed", key}, {"to", to}}); };
    link.now = {{"at", "star"}, {"bodies", bodies}};
    for (const auto& l : link.listeners) l({{"now", link.now}});
    wait(50);
    check(told.isEmpty() || told["places"].toArray().size() < 20, "it draws the system while it lies behind another pane");
    pane.front(true), wait(50);
    const auto place = [&](const char* kind, const QString& name) {
        for (const auto& p : told["places"].toArray())
            if (p.toObject()[kind] == name) return QPointF(p.toObject()["x"].toDouble(), p.toObject()["y"].toDouble());
        return QPointF(-1, -1);
    };
    const auto mouse = [&](QEvent::Type type, QPointF at, Qt::KeyboardModifiers keys = {}) {
        const bool move = type == QEvent::MouseMove;
        QMouseEvent e(type, at, pane.mapToGlobal(at), move ? Qt::NoButton : Qt::LeftButton, type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, keys);
        QApplication::sendEvent(&pane, &e);
    };
    const auto click = [&](QPointF at) { mouse(QEvent::MouseButtonPress, at), mouse(QEvent::MouseButtonRelease, at); };
    const auto drag = [&](QPointF by, Qt::KeyboardModifiers keys = {}) {
        const QPointF at(620, 400);
        mouse(QEvent::MouseButtonPress, at, keys);
        for (int k = 1; k <= 10; ++k) mouse(QEvent::MouseMove, at + by * k / 10, keys);
        mouse(QEvent::MouseButtonRelease, at + by, keys), wait(20);
    };
    const auto keep = [&](const QString& name) { if (argc > 2) pane.grab().save(QString::fromLocal8Bit(argv[2]) + "/" + name + ".png"); };

    keep("first");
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
            sent.clear(), click(at);
            const auto got = sent.value(0).section(' ', 1);
            const auto off = place("body", got) - at;
            check(sent.size() == 1 && sent[0].startsWith("at ") && std::hypot(off.x(), off.y()) < 1, QString("a click on %1 from the %2 says %3").arg(id, side.name, sent.join(", ")));
            hits += got == id;
        }
    }
    check(hits > 70, QString("only %1 of 77 bodies can be hit").arg(hits));

    // There, and what circles it comes up.
    const auto start = place("body", "p4");
    sent.clear(), click(place("body", "p4")), say("at", "p4"), wait(350), keep("on the way");
    // It comes straight to the middle, and does not run out of the picture first.
    const auto half = place("body", "p4") - QPointF(620, 310), whole = start - QPointF(620, 310);
    check(told["moving"].toBool() && std::hypot(half.x(), half.y()) < .9 * std::hypot(whole.x(), whole.y()) && near(half.x() * whole.y(), half.y() * whole.x(), 100), "the way to p4 is not straight");
    wait(500);
    const auto middle = place("body", "p4");
    check(sent == QStringList{"at p4"} && near(middle.x(), 620, 1) && near(middle.y(), 310, 1), "the view does not go to p4");
    check(place("body", "p4.m1").x() > 0 && place("body", "p4.m2").x() > 0, "the moons do not come up");
    keep("p4");
    QElapsedTimer drawing;
    drawing.start();
    for (int k = 0; k < 20; ++k) pane.repaint();
    check(drawing.elapsed() < 20 * 50, QString("a picture takes %1 ms").arg(drawing.elapsed() / 20.));
    if (argc > 2) printf("%.1f ms for a picture at p4\n", double(drawing.elapsed()) / 20);
    sent.clear(), mouse(QEvent::MouseButtonDblClick, middle), mouse(QEvent::MouseButtonRelease, middle);
    check(sent.contains("go p4"), "a double click does not go there: " + sent.join(", "));
    sent.clear(), click(place("path", "star"));
    check(sent == QStringList{"at star"}, "the way up");
    say("at", "star"), wait(800);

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
    check(sent.size() == 1, "a moved view is a word of the line: " + sent.join(", "));

    // Other people change things.
    say("at", "p12"), wait(800);
    check(near(place("body", "p12").x(), 620, 1), "it does not follow the line");
    click(place("word", "true scale")), wait(400);
    check(near(told["true"].toDouble(), 1), "no true scale");
    say("at", "star"), wait(800), keep("true");
    click(place("word", "perspective")), click(place("word", "even scale")), wait(400);
    check(near(told["depth"].toDouble(), 1) && near(told["true"].toDouble(), 0), "two clicks one after the other");
    keep("perspective");
    say("passing", QJsonArray{"p12", "p6"}), look = bright, pane.update(), wait(20), keep("light");
    check(told["mode"] == "light", "the light page");
    say("bodies", QJsonArray{bodies[0]}), wait(20);
    check(place("body", "p12").x() < 0 && place("body", "star").x() > 0, "bodies that are gone still show");
    if (!bad) printf("The orbits are ellipses around their parents, and hands and clicks do what they should.\n");
    return bad > 0;
}
