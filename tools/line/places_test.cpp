// The sky in Ray and the orbits tab show the same system: what tools/system/places.h
// says, and with it tools/looks, is where the tab draws the bodies. places_test SYSTEM.jsonl
#include "../system/places.h"
#include "orbits.h"
#include <QApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonDocument>
#include <QMouseEvent>
#include <cstdio>

int main(int argc, char** argv) {
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")) qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication app(argc, argv);
    int bad = 0;
    const auto check = [&](bool good, const QString& what) { good ? void() : void((++bad, printf("wrong: %s\n", qPrintable(what)))); };
    QFile file(argv[1]);
    if (!file.open(QIODevice::ReadOnly)) return printf("no system\n"), 1;
    QJsonArray bodies;
    QHash<QString, QJsonObject> all;
    while (!file.atEnd())
        if (const auto o = QJsonDocument::fromJson(file.readLine()).object(); o.contains("id")) bodies.append(o), all[o["id"].toString()] = o;
    const auto is = [&](const QString& id, const char* name) { return all[id][name].toObject()["value"].toDouble(); };
    const auto pathOf = [&](const QString& id) {
        places::Path p;
        p.size = is(id, "orbit"), p.eccentricity = is(id, "eccentricity"), p.lean = is(id, "inclination") * places::pi / 180;
        return places::invent(p, id.toStdString()), p;
    };

    // The axis is not in the picture, so the two functions stand side by side.
    for (const auto& id : all.keys()) {
        orbits::Path tab;
        const auto sky = pathOf(id);
        tab.size = sky.size, tab.eccentricity = sky.eccentricity, tab.lean = sky.lean;
        orbits::invent(tab, id);
        const auto a = orbits::axisOf(tab, is(id, "tilt") * places::pi / 180), b = places::axisOf(sky, is(id, "tilt") * places::pi / 180);
        check(a == b && tab.body() == sky.body(), "another place or axis for " + id);
    }

    // And the picture of the tab itself, in the true scale, from above and from the front.
    const Look look{"dark", "#07090d", "#d6d6cc", "#8b939e", "#3d4653", "#ff6b4a"};
    Link link;
    QJsonObject told;
    link.tell = [&](const QString& text) { told = QJsonDocument::fromJson(text.toUtf8()).object(); };
    OrbitsPane pane(link, look);
    pane.send = [](const QString&) {};
    pane.resize(1600, 1600), pane.show();
    link.now = {{"at", "star"}, {"bodies", bodies}};
    for (const auto& l : link.listeners) l({{"now", link.now}});
    pane.front(true);
    const auto wait = [&](int ms) {
        QElapsedTimer time;
        for (time.start(); time.elapsed() < ms;) app.processEvents(QEventLoop::AllEvents, 10);
        pane.repaint();
    };
    const auto spot = [&](const char* kind, const QString& name) {
        for (const auto& p : told["places"].toArray())
            if (p.toObject()[kind] == name) return QPointF(p.toObject()["x"].toDouble(), p.toObject()["y"].toDouble());
        return QPointF(-1, -1);
    };
    const auto click = [&](const char* word) {
        const auto at = spot("word", word);
        for (const auto type : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease}) {
            QMouseEvent e(type, at, pane.mapToGlobal(at), Qt::LeftButton, type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(&pane, &e);
        }
        wait(700);
    };
    wait(100), click("true scale");
    int compared = 0;
    for (const bool above : {true, false}) {
        click(above ? "top" : "front");
        const auto middle = spot("body", "star");
        // The outermost gives the scale, and all others have to fit it.
        QString far;
        for (const auto& id : all.keys())
            if (all[id]["parent"] == "star" && all[id]["kind"] == "planet" && spot("body", id).x() >= 0 && (far.isEmpty() || is(id, "orbit") > is(far, "orbit"))) far = id;
        const double scale = (spot("body", far).x() - middle.x()) / pathOf(far).body()[0];
        for (const auto& id : all.keys()) {
            if (all[id]["parent"] != "star" || all[id]["kind"] != "planet" || spot("body", id).x() < 0) continue;
            const auto at = pathOf(id).body();
            const auto off = spot("body", id) - middle - QPointF(at[0], above ? at[2] : -at[1]) * scale;
            check(std::hypot(off.x(), off.y()) < .02, QString("the tab has %1 elsewhere, %2 and %3 pixels away").arg(id).arg(off.x()).arg(off.y())), ++compared;
        }
    }
    check(compared >= 16, QString("only %1 places were compared").arg(compared));
    if (!bad) printf("The orbits and the sky agree about %d places.\n", compared);
    return bad != 0;
}
