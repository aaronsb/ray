// Takes hold of the pins of a mapping as somebody would, without a display. The figure is
// the real one, and this test answers in place of the line. light_test SPECTRUM.PY [PICTURE]
#include "light.h"
#include <QApplication>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLineEdit>
#include <QLocalServer>
#include <QMouseEvent>
#include <QScrollArea>
#include <cmath>
#include <cstdio>

int main(int argc, char** argv) {
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")) qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication app(argc, argv);
    int bad = 0;
    const auto check = [&](bool good, const QString& what) { good ? void() : void((++bad, printf("wrong: %s\n", qPrintable(what)))); };
    const auto until = [&](auto ready) {
        QElapsedTimer time;
        for (time.start(); !ready();) {
            if (time.elapsed() > 10000) return false;
            app.processEvents(QEventLoop::AllEvents, 20);
        }
        return true;
    };
    const auto object = [](const char* text) { return QJsonDocument::fromJson(text).object(); };
    const auto first = object(R"({"now":{"at":"p","settings":{"mapping":"plants"},"bodies":[
        {"id":"s","kind":"star","temperature":{"value":5772}},{"id":"p","parent":"s","light":{"value":1},"air":{"value":"can stay"}}],
        "mappings":[{"name":"eye","own":false,"unsaved":false,"ranges":[{"from":[380,700],"to":[380,700]}],"bands":[]},
                    {"name":"plants","own":false,"unsaved":false,"ranges":[],"bands":[{"at":850,"width":100,"falloff":20,"to":610},{"at":560,"width":40,"falloff":0,"to":465}]},
                    {"name":"mine","own":true,"unsaved":true,"ranges":[{"from":[1000,1600],"to":[640,450]}],"bands":[{"at":656.28,"width":1,"falloff":0,"to":610}]}]}})");
    QLocalServer server;
    server.listen(QString("light-test-%1").arg(app.applicationPid()));
    Link link;
    link.socket.connectToServer(server.fullServerName());
    if (!link.socket.waitForConnected(5000) || !server.waitForNewConnection(5000)) return printf("no socket\n"), 1;
    auto* line = server.nextPendingConnection();
    QStringList heard;
    QObject::connect(line, &QLocalSocket::readyRead, [&] { while (line->canReadLine()) heard << QString::fromUtf8(line->readLine()).trimmed(); });
    QObject::connect(&link.socket, &QLocalSocket::readyRead, [&] { link.hear(); });
    const auto tell = [&](const QJsonObject& o) { line->write(QJsonDocument(o).toJson(QJsonDocument::Compact) + "\n"); };

    Look look{"dark", "#07090d", "#d6d6cc", "#8b939e", "#3d4653", "#ff6b4a"};
    LightPane pane(link, look, argv[1]);
    QStringList troubles;
    pane.trouble = [&](const QString& why) { troubles << why; };
    QJsonObject shown;
    int pictures = 0;
    link.tell = [&](const QString& text) { shown = QJsonDocument::fromJson(text.toUtf8()).object(), ++pictures; };
    pane.resize(1280, 900), pane.show(), pane.front(true), tell(first);
    check(until([&] { return pictures > 0; }), "no picture");
    auto* page = pane.findChild<QScrollArea*>()->widget();

    const auto place = [&](const QString& what, const QString& to, int number = 0, int side = 0) {
        for (const auto& p : shown["places"].toArray())
            if (const auto o = p.toObject(); o["what"] == what && o["to"] == to && (!number || o["number"] == number) && (!side || o["side"] == side)) return QPointF(o["x"].toDouble() + o["width"].toDouble() / 2, o["y"].toDouble() + o["height"].toDouble() / 2);
        check(false, "there is no " + what + " " + to);
        return QPointF();
    };
    const auto mouse = [&](QEvent::Type type, QPointF at) {
        QMouseEvent e(type, at, page->mapToGlobal(at), type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton, type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(page, &e);
    };
    const auto click = [&](QPointF at) { mouse(QEvent::MouseButtonPress, at), mouse(QEvent::MouseButtonRelease, at); };
    const auto scale = [&](int which) { const auto s = shown["scales"].toArray()[which].toObject(); return s["width"].toDouble() / (s["to"].toDouble() - s["from"].toDouble()); };
    const auto next = [&](qsizetype before) { return until([&] { return heard.size() > before; }) ? heard.last() : "nothing"; };
    // Somebody drags to there in some steps. What the line hears.
    const auto drag = [&](QPointF from, double nm, int which) {
        const auto before = heard.size();
        const int seen = pictures;
        mouse(QEvent::MouseButtonPress, from);
        for (int k = 1; k <= 4; ++k) mouse(QEvent::MouseMove, from + QPointF(nm * scale(which) * k / 4, 0));
        check(until([&] { return pictures > seen; }) && heard.size() == before, "the picture does not follow the hand, or the line hears of each step");
        mouse(QEvent::MouseButtonRelease, from + QPointF(nm * scale(which), 0));
        return next(before);
    };
    // The line has answered, and this test changes nothing, so the pins go back.
    QJsonArray still;
    const auto answered = [&] {
        tell({{"entry", QJsonObject{{"id", 1}, {"by", "light"}, {"done", true}}}});
        check(until([&] { return shown["places"].toArray() == still; }), "the picture does not show what the line says");
    };
    const auto choose = [&](const char* name) {
        const int seen = pictures;
        tell({{"changed", "settings"}, {"to", QJsonObject{{"mapping", name}}}});
        until([&] { return pictures > seen && shown["light"].toObject()["mapping"] == name; });
        still = shown["places"].toArray();
    };
    const auto hears = [&](const QString& is, const QString& wanted) { check(is == wanted, "the line hears \"" + is + "\" and not \"" + wanted + "\""); };

    still = shown["places"].toArray();
    hears(drag(place("pin", "at", 1), 60, 1), "@light mapping plants band 1 at 910"), answered();
    hears(drag(place("pin", "width", 1, 1), 25, 1), "@light mapping plants band 1 width 150"), answered();
    hears(drag(place("pin", "width", 1, -1), 25, 1), "@light mapping plants band 1 width 50"), answered();
    hears(drag(place("pin", "falloff", 1, -1), -10, 1), "@light mapping plants band 1 falloff 30"), answered();
    hears(drag(place("pin", "falloff", 2, 1), 15, 1), "@light mapping plants band 2 falloff 15"), answered();
    hears(drag(place("pin", "to", 2), 20, 0), "@light mapping plants band 2 to 485"), answered();
    hears(drag(place("pin", "to", 2), 900, 0), "@light mapping plants band 2 to 700"), answered();
    hears(drag(place("pin", "width", 1, 1), -400, 1), "@light mapping plants band 1 width 1"), answered();
    if (argc > 2) mouse(QEvent::MouseMove, place("pin", "at", 1)), pane.grab().save(argv[2]);

    // Who only clicks changes nothing.
    auto before = heard.size();
    click(place("pin", "at", 1));
    app.processEvents(QEventLoop::AllEvents, 100), check(heard.size() == before, "a click without a way changes a pin");
    click(place("verb", "copy")), hears(next(before), "@light mapping copy plants");
    before = heard.size(), click(place("do", "drop band 2")), hears(next(before), "@light mapping plants drop band 2");
    const auto has = [&](const QString& to) {
        for (const auto& p : shown["places"].toArray())
            if (p.toObject()["what"] == "verb" && p.toObject()["to"] == to) return true;
        return false;
    };
    check(!has("save") && !has("rename") && !has("remove"), "one that comes along can be saved, renamed or removed");

    // Numbers and a name can be typed.
    const auto type = [&](QPointF at, const QString& text) {
        const auto sent = heard.size();
        click(at);
        auto* field = page->findChild<QLineEdit*>();
        if (!field) return check(false, "no field to type into"), QString();
        field->setText(text), emit field->returnPressed();
        app.sendPostedEvents(nullptr, QEvent::DeferredDelete);
        return next(sent);
    };
    hears(type(place("number", "at", 1), "1,200.5"), "@light mapping plants band 1 at 1200.5");
    choose("mine");
    hears(type(place("number", "from", 1), "900 - 1,500"), "@light mapping mine range 1 from 900 1500");
    check(has("save") && has("rename") && has("remove"), "what one can do with one's own is missing");
    hears(type(place("verb", "rename"), "My Leaves"), "@light mapping rename mine my-leaves");
    hears(drag(place("pin", "from 0", 1), -100, 1), "@light mapping mine range 1 from 900 1600"), answered();
    hears(drag(place("pin", "from 0", 1), 5000, 1), "@light mapping mine range 1 from 1595 1600"), answered();
    hears(drag(place("pin", "from", 1), 50, 1), "@light mapping mine range 1 from 1050 1650"), answered();
    hears(drag(place("pin", "to 1", 1), 50, 0), "@light mapping mine range 1 to 640 500"), answered();
    // However narrow a band is, each of its parts can be taken.
    hears(drag(place("pin", "width", 1, 1), 10, 1), "@light mapping mine band 1 width 21"), answered();
    before = heard.size(), click(place("verb", "save")), hears(next(before), "@light mapping save mine");
    // With larger letters the places grow along, and a drag means the same.
    for (const double size : {1.5, 2.}) {
        const auto high = [&] { return shown["scales"].toArray()[1].toObject()["height"].toDouble(); }; // 196 at first
        letters::size = size, pane.draw();
        check(until([&] { return std::abs(high() - 196 * size) < 2; }), "the figure does not grow with the letters");
        still = shown["places"].toArray();
        hears(drag(place("pin", "width", 1, 1), 10, 1), "@light mapping mine band 1 width 21"), answered();
        hears(drag(place("pin", "from 0", 1), -100, 1), "@light mapping mine range 1 from 900 1600"), answered();
        hears(type(place("number", "at", 1), "600"), "@light mapping mine band 1 at 600");
        if (argc > 2) mouse(QEvent::MouseMove, place("pin", "at", 1)), pane.grab().save(argv[2]);
    }
    tell({{"changed", "settings"}, {"to", QJsonObject{{"mapping", "gone"}}}});
    check(until([&] { return shown["light"].toObject()["mapping"] == "eye"; }), "a mapping that is gone leaves no picture");
    check(troubles.isEmpty(), "trouble: " + troubles.join(", "));
    printf("%s\n", bad ? "failed" : "Pins follow the hand, and the line hears one word for each.");
    return bad != 0;
}
