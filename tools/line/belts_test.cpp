// The belts in the orbits tab: where their dots lie, and what a click on one of them does.
// belts_test SYSTEM.jsonl, printed with the places, with b1 beyond the planets and b2 between two
#include "letters.h"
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
    QFile file(argc > 1 ? argv[1] : "");
    if (!file.open(QIODevice::ReadOnly)) return printf("no system\n"), 2;
    QJsonArray bodies;
    QHash<QString, QJsonObject> all;
    while (!file.atEnd())
        if (const auto o = QJsonDocument::fromJson(file.readLine()).object(); o.contains("id")) bodies.append(o), all[o["id"].toString()] = o;
    const auto is = [&](const QString& id, const char* name) { return all[id][name].toObject()["value"].toDouble(); };
    const auto au = [&](const QString& id, const char* edge) { return is(id, edge) / 149597870.7; };

    struct Seen {
        Look look{"dark", "#07090d", "#d6d6cc", "#8b939e", "#3d4653", "#ff6b4a"};
        Link link;
        QJsonObject told;
        QStringList sent;
        OrbitsPane pane{link, look};
        Seen(const QJsonArray& bodies) {
            link.tell = [this](const QString& text) { told = QJsonDocument::fromJson(text.toUtf8()).object(); };
            pane.send = [this](const QString& text) { sent << text; };
            pane.resize(1000, 1000), pane.show();
            link.now = {{"at", "star"}, {"bodies", bodies}};
            for (const auto& l : link.listeners) l({{"now", link.now}});
            pane.front(true), wait(60);
        }
        void wait(int ms) {
            QElapsedTimer t;
            for (t.start(); t.elapsed() < ms || (ms >= 400 && told["moving"].toBool() && t.elapsed() < 9000);) QApplication::processEvents(QEventLoop::AllEvents, 10);
            pane.repaint();
        }
        void say(const char* key, const QJsonValue& to) { link.now[key] = to; for (const auto& l : link.listeners) l({{"changed", key}, {"to", to}}); }
        QPointF spot(const char* kind, const QString& name) const {
            for (const auto& p : told["places"].toArray())
                if (p.toObject()[kind] == name) return {p.toObject()["x"].toDouble(), p.toObject()["y"].toDouble()};
            return {-1, -1};
        }
        void mouse(QEvent::Type type, QPointF at, Qt::KeyboardModifiers keys = {}) {
            const bool move = type == QEvent::MouseMove;
            QMouseEvent e(type, at, pane.mapToGlobal(at), move ? Qt::NoButton : Qt::LeftButton, move || type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, keys);
            QApplication::sendEvent(&pane, &e), pane.repaint();
        }
        void click(QPointF at, Qt::KeyboardModifiers keys = {}) { mouse(QEvent::MouseButtonPress, at, keys), mouse(QEvent::MouseButtonRelease, at, keys); }
        QJsonObject belt(const QString& id) const {
            for (const auto& b : told["belts"].toArray())
                if (b.toObject()["belt"] == id) return b.toObject();
            return {};
        }
        QPointF dot(const QString& id) const { const auto p = belt(id)["first"].toArray(); return {p[0].toDouble(), p[1].toDouble()}; }
        // The blue pixels, by their distance from the star in au. Both belts are of ice and rock.
        std::vector<double> blue(double most) {
            const auto image = pane.grab().toImage();
            const auto middle = spot("body", "star");
            std::vector<double> out;
            for (int y = 90; y < image.height() - 30; ++y)
                for (int x = 0; x < image.width(); ++x)
                    if (const QColor c = image.pixelColor(x, y); c.blue() > c.red() + 40 && c.blue() > c.green() + 20) out.push_back(std::hypot(x - middle.x(), y - middle.y()) / told["scale"].toDouble() * most);
            return out;
        }
    };
    double most = 0; // au, the length 1 of the true scale
    for (const auto& b : all)
        if (b["kind"] == "planet") most = std::max(most, is(b["id"].toString(), "orbit"));

    // From above and in the true scale, the dots of each belt lie between its edges, but for what their bent paths add.
    Seen s(bodies);
    s.click(s.spot("word", "true scale")), s.wait(500), s.click(s.spot("word", "top")), s.wait(500);
    for (const auto* id : {"b1", "b2"}) {
        s.say("at", id), s.wait(1300);
        check(s.belt(id)["dots"].toInt() == 600, QString("%1 shows %2 of 600 dots").arg(id).arg(s.belt(id)["dots"].toInt()));
        check(s.told["stands"] == "star" && s.spot("path", id).x() > 0, QString("the view does not stand at the star of ") + id);
        const double share = au(id, "outer") / most * s.told["scale"].toDouble() / 500;
        check(share > .6 && share < .9, QString("%1 reaches %2 of the way to the edge").arg(id).arg(share));
        int inside = 0, near = 0;
        for (const double far : s.blue(most)) near += far > .6 * au(id, "inner") && far < 1.3 * au(id, "outer"), inside += far > .95 * au(id, "inner") && far < 1.05 * au(id, "outer");
        check(near > 400 && inside > .85 * near, QString("%1 of %2 dots of %3 lie between its edges").arg(inside).arg(near).arg(id));
    }
    // The same each time, and others for another star.
    const auto first = s.belt("b2")["from"].toDouble();
    Seen again(bodies);
    again.click(again.spot("word", "true scale")), again.wait(500);
    check(std::abs(again.belt("b2")["from"].toDouble() - first) < 1e-9, "the dots are others the next time");
    auto other = bodies;
    auto star = other[0].toObject();
    star["seed"] = 5, other[0] = star;
    again.say("bodies", other), again.wait(20);
    check(std::abs(again.belt("b2")["from"].toDouble() - first) > 1e-6, "another star has the same dots");

    // A dot brings up the card of its belt, and that leads there.
    s.say("at", "star"), s.wait(1300);
    const auto dot = s.dot("b2");
    s.mouse(QEvent::MouseMove, dot), s.wait(200);
    check(s.told["under"] == "b2", "the pointer on a dot finds " + s.told["under"].toString());
    s.sent.clear(), s.click(dot);
    check(s.told["held"] == "b2" && s.spot("word", "near").x() > 0, "a click on a dot does not keep the card");
    s.click(s.spot("word", "near"));
    check(s.sent == QStringList{"at b2"}, "the card leads to " + s.sent.join(", "));
    const double before = s.told["scale"].toDouble();
    s.click(s.dot("b2"), Qt::ControlModifier), s.wait(1300);
    check(s.told["stands"] == "star" && s.told["scale"].toDouble() > 1.2 * before, "Ctrl and a click do not fit the belt");
    s.click({20, 900}, Qt::ShiftModifier), s.wait(1300);
    check(std::abs(s.told["scale"].toDouble() / before - 1) < 1e-6, "Shift does not go out from the belt");
    // One far out does not count for what the view opens on, but it shows in the end.
    const double last = is("p7", "orbit") / most * s.told["scale"].toDouble() / 500;
    check(last > .6 && last < .9, "the view does not open on the planets, but shows p7 at " + QString::number(last));
    s.click({20, 900}, Qt::ShiftModifier), s.wait(1300);
    check(s.belt("b1")["dots"].toInt() == 600, "the last step out does not show the outer belt");

    // The dots grow with the letters, and with the pane.
    const auto pixels = [&] { return double(s.blue(most).size()) / (s.belt("b1")["dots"].toInt() + s.belt("b2")["dots"].toInt()); };
    const double small = pixels();
    letters::size = 2, s.pane.repaint();
    const double large = pixels();
    letters::size = 1, s.pane.resize(3000, 2000), s.wait(100);
    const double wide = pixels();
    s.pane.resize(1000, 1000), s.wait(100);
    check(small > 2.5 && large > 1.8 * small && wide > 1.4 * small, QString("a dot has %1 pixels, %2 with larger letters and %3 in a larger pane").arg(small).arg(large).arg(wide));

    // Held back by a filter it gets pale, and without room it is not there.
    check(s.blue(most).size() > 600, "no dots to compare with");
    s.say("passing", QJsonArray{"p1"}), s.wait(20);
    check(s.blue(most).empty(), "a belt that the filter holds back keeps its color");
    auto less = bodies;
    for (auto v : less)
        if (auto o = v.toObject(); o["id"] == "b2") o["room"] = QJsonObject{{"value", QJsonValue()}, {"none", "said so"}, {"origin", "stated"}}, v = o;
    s.say("bodies", less), s.wait(20);
    check(s.belt("b2").isEmpty() && !s.belt("b1").isEmpty(), "a belt without room shows");
    if (!bad) printf("The dots lie in their belts, and lead there.\n");
    return bad > 0;
}
