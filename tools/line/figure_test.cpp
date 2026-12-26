// Clicks into the figure of a system as somebody would, without a display. The
// figure is the real one. figure_test NAVIGATOR.PY SYSTEM.jsonl [PICTURE]
#include "panes.h"
#include <QApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QLocalServer>
#include <QMouseEvent>
#include <QScrollArea>
#include <cstdio>

int main(int argc, char** argv) {
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")) qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication app(argc, argv);
    int bad = 0;
    const auto check = [&](bool good, const QString& what) { good ? void() : void((++bad, printf("wrong: %s\n", qPrintable(what)))); };
    const auto until = [&](auto ready) {
        QElapsedTimer time;
        for (time.start(); !ready();) {
            if (time.elapsed() > 20000) return false;
            app.processEvents(QEventLoop::AllEvents, 20);
        }
        return true;
    };
    QFile file(argv[2]);
    if (!file.open(QIODevice::ReadOnly)) return printf("no system\n"), 1;
    QJsonArray bodies;
    while (!file.atEnd())
        if (const auto o = QJsonDocument::fromJson(file.readLine()).object(); o.contains("id")) bodies.append(o);

    QLocalServer server;
    server.listen(QString("figure-test-%1").arg(app.applicationPid()));
    Link link;
    link.socket.connectToServer(server.fullServerName());
    if (!link.socket.waitForConnected(5000) || !server.waitForNewConnection(5000)) return printf("no socket\n"), 1;
    auto* line = server.nextPendingConnection();
    QStringList heard;
    QObject::connect(line, &QLocalSocket::readyRead, [&] { while (line->canReadLine()) heard << QString::fromUtf8(line->readLine()).trimmed(); });

    const Look look{"dark", "#07090d", "#d6d6cc", "#8b939e", "#3d4653", "#ff6b4a"};
    FigurePane pane(link, look, argv[1]);
    QJsonObject card;
    QString shows; // of which body the figure is
    int places = 0; // the star has many, p4 few. A figure of p4 can still come when the line is at the star again
    link.tell = [&](const QString& text) {
        const auto o = QJsonDocument::fromJson(text.toUtf8()).object();
        if (o.contains("card")) card = o;
        else if (o.contains("shows")) shows = o["shows"].toString(), places = o["places"].toInt();
    };
    pane.resize(1700, 850), pane.show();
    link.now = {{"at", "star"}, {"seed", "190"}, {"sort", "well"}, {"from", 0}, {"bodies", bodies}, {"worlds", QJsonObject{{"p12", QJsonArray{"coast", "orbit", "home"}}}}, {"paints", true}};
    for (const auto& l : link.listeners) l({{"now", link.now}});
    check(until([&] { return shows == "star" && places > 30; }), "no figure");
    auto* page = pane.findChild<QScrollArea*>()->widget();

    const auto click = [&](QPointF at) {
        for (const auto type : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease}) {
            QMouseEvent e(type, at, page->mapToGlobal(at), Qt::LeftButton, type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(page, &e);
        }
        card = {}, page->grab(); // this paints it now
    };
    const auto escape = [&] {
        QKeyEvent e(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
        QApplication::sendEvent(&pane, &e), card = {}, page->grab();
    };
    const auto names = [&] { QStringList all; for (const auto& w : card["ways"].toArray()) all << w.toObject()["way"].toString(); return all.join(" "); };
    const auto way = [&](const QString& name) {
        for (const auto& w : card["ways"].toArray())
            if (const auto o = w.toObject(); o["way"] == name) return QPointF(o["x"].toDouble(), o["y"].toDouble());
        return QPointF(-1, -1);
    };
    // Where the figure has a body: the first point that opens its card.
    const auto find = [&](const QString& id) {
        for (int y = 200; y < 300; y += 8)
            for (int x = 40; x < page->width(); x += 8) {
                click(QPointF(x, y));
                const bool found = card["card"] == id;
                if (found) return QPointF(x, y);
                if (!card.isEmpty()) escape();
            }
        check(false, id + " cannot be hit");
        return QPointF(-1, -1);
    };
    const auto p12 = find("p12");
    check(names() == "near surface orbit picture", "p12 offers: " + names());
    if (argc > 3) pane.grab().save(argv[3]);
    escape();
    check(card.isEmpty(), "Esc does not close the card");
    click(p12), click(way("orbit"));
    check(until([&] { return !heard.isEmpty(); }) && heard.size() == 1 && heard[0].endsWith("go p12 orbit") && card.isEmpty(), "a click on the orbit sends: " + heard.join(", "));

    const auto p4 = find("p4");
    check(names() == "near picture", "a giant that Ray cannot show offers: " + names());
    // Another place closes it.
    click(QPointF(page->width() - 4, 4));
    check(card.isEmpty(), "a click beside the card does not close it");
    click(p4), link.now["at"] = "p4";
    for (const auto& l : link.listeners) l({{"changed", "at"}, {"to", "p4"}});
    card = {}, page->grab();
    check(until([&] { return shows == "p4" && places < 30; }) && card.isEmpty(), "a card stays while the figure goes elsewhere");
    link.now["at"] = "star", link.now["paints"] = false;
    for (const auto& l : link.listeners) l({{"changed", "at"}, {"to", "star"}});
    check(until([&] { return shows == "star" && places > 30; }), "the figure does not come back");
    const auto there = find("p4"); // in this picture, which is another one than before
    check(names() == "near", "without a program that draws bodies it offers: " + names());
    // While the line asks for a body, a click is the answer.
    escape(), heard.clear();
    link.now["asks"] = "body", click(there);
    const bool answers = until([&] { return heard.contains("p4"); }); // the line of an earlier click may come first
    check(answers && card.isEmpty(), "a click does not answer: " + heard.join(", "));
    if (!bad) printf("A click into the figure keeps a card, and its words lead on.\n");
    return bad ? 1 : 0;
}
