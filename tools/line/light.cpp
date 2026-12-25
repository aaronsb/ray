#include "light.h"
#include <QContextMenuEvent>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollArea>
#include <QScrollBar>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

struct LightPane::Page : QWidget {
    QPixmap picture;
    QJsonArray places;
    std::function<void(const QJsonObject& place)> clicked;
    std::function<void(double stops, bool over)> dragged;
    QJsonObject scale; // that somebody holds

    Page() { setMouseTracking(true); }
    void paintEvent(QPaintEvent*) override { QPainter(this).drawPixmap(0, 0, picture); }
    // The last place counts, as in the figure. The map counts the pixels of the picture.
    QJsonObject at(QPointF p) const {
        p *= picture.devicePixelRatio();
        for (qsizetype i = places.size(); i-- > 0;) {
            const auto o = places[i].toObject();
            if (QRectF(o["x"].toDouble(), o["y"].toDouble(), o["width"].toDouble(), o["height"].toDouble()).contains(p)) return o;
        }
        return {};
    }
    // Half stops, since nobody sees less.
    double stops(QPointF p) const {
        const double along = (p.x() * picture.devicePixelRatio() - scale["x"].toDouble()) / std::max(1., scale["width"].toDouble());
        const double from = scale["from"].toDouble(), to = scale["to"].toDouble();
        return std::round(2 * std::clamp(from + along * (to - from), std::min(from, to), std::max(from, to))) / 2;
    }
    void mousePressEvent(QMouseEvent* e) override {
        if (const auto place = at(e->position()); e->button() == Qt::LeftButton && place["what"] == "stops") scale = place, dragged(stops(e->position()), false);
    }
    void mouseMoveEvent(QMouseEvent* e) override {
        if (!scale.isEmpty()) return dragged(stops(e->position()), false);
        setCursor(at(e->position()).isEmpty() ? Qt::ArrowCursor : Qt::PointingHandCursor);
    }
    void mouseReleaseEvent(QMouseEvent* e) override {
        if (e->button() != Qt::LeftButton) return;
        if (!scale.isEmpty()) {
            const double to = stops(e->position());
            scale = {};
            return dragged(to, true);
        }
        if (const auto place = at(e->position()); !place.isEmpty()) clicked(place);
    }
};

LightPane::LightPane(Link& link, const Look& look, const QString& program) : link(link), look(look), program(program), page(new Page), scroll(new QScrollArea),
      folder((QFileInfo("/dev/shm").isWritable() ? QString("/dev/shm") : QDir::tempPath()) + "/navigator-light-XXXXXX") {
    auto* all = new QVBoxLayout(this);
    all->setContentsMargins(0, 0, 0, 0), all->addWidget(scroll);
    scroll->setWidget(page), scroll->setFrameShape(QFrame::NoFrame), scroll->setAlignment(Qt::AlignCenter), scroll->setFocusPolicy(Qt::NoFocus);
    page->clicked = [this](const QJsonObject& place) {
        const auto what = place["what"].toString(), to = place["to"].toString();
        if (what == "mapping") this->link.send("set mapping " + to);
        if (what == "exposure") this->link.send("set exposure " + to + " " + QString::number(exposure().second));
    };
    // The picture follows the hand, and the line hears of it once, at the end.
    page->dragged = [this](double stops, bool over) {
        if (!over && held == stops) return;
        const auto before = exposure();
        held = stops;
        if (over && stops != before.second) this->link.send("set exposure " + before.first + " " + QString::number(stops));
        if (over) held.reset();
        draw();
    };
    soon.setSingleShot(true), soon.setInterval(50);
    soon.callOnTimeout(this, [this] { draw(); });
    connect(&drawing, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart) trouble("The light needs python3: " + drawing.errorString());
    });
    connect(&drawing, &QProcess::readyReadStandardOutput, this, [this] {
        while (drawing.canReadLine()) take(QJsonDocument::fromJson(drawing.readLine()).object()["error"].toString());
    });
    connect(&drawing, &QProcess::finished, this, [this] {
        busy = false;
        trouble("The light is no longer drawn: " + QString::fromUtf8(drawing.readAllStandardError()).trimmed().section('\n', -1));
    });
    link.listeners.push_back([this](const QJsonObject& o) {
        const auto key = o["changed"].toString();
        if (o.contains("now") || key == "at" || key == "bodies" || key == "settings" || key == "mappings") QTimer::singleShot(0, this, [this] { draw(); });
    });
}

QString LightPane::chosen(const QString& name, const QString& otherwise) const {
    const auto value = link.now["settings"].toObject()[name].toString();
    return value.isEmpty() ? otherwise : value;
}

std::pair<QString, double> LightPane::exposure() const {
    const auto words = chosen("exposure", "eye 0").split(' ', Qt::SkipEmptyParts);
    return {words.value(0, "eye"), words.value(1).toDouble()};
}

// All that the figure needs, in numbers: the star that the body circles in the
// end, and how much of its light arrives.
QJsonObject LightPane::question() const {
    QHash<QString, QJsonObject> bodies;
    for (const auto& b : link.now["bodies"].toArray()) bodies[b.toObject()["id"].toString()] = b.toObject();
    const auto body = bodies.value(link.now["at"].toString());
    auto star = body;
    for (int k = 0; k < bodies.size() && bodies.contains(star["parent"].toString()); ++k) star = bodies.value(star["parent"].toString());
    const auto value = [](const QJsonObject& of, const char* name) { return of[name].toObject()["value"]; };
    const auto [mode, stops] = exposure();
    return {{"mode", look.mode}, {"body", body["id"]}, {"star", star["id"]}, {"kelvin", value(star, "temperature")}, {"light", value(body, "light")},
            {"air", value(body, "air") == "can stay" ? QJsonValue("earth") : QJsonValue()}, {"mapping", chosen("mapping", "eye")},
            {"mappings", link.now["mappings"].toArray()}, {"exposure", mode}, {"stops", held.value_or(stops)}};
}

void LightPane::draw() {
    if (!link.now.contains("bodies") || !isVisible()) return;
    if (busy) return void(stale = true);
    stale = false;
    auto all = question();
    all["width"] = std::max(960, int((scroll->maximumViewportSize().width() - scroll->verticalScrollBar()->sizeHint().width()) * devicePixelRatioF() / letters::whole(devicePixelRatioF())));
    all["map"] = folder.filePath("map");
    all[look.mode == "dark" ? "raw" : "draw"] = folder.filePath("light");
    if (drawing.state() == QProcess::NotRunning) drawing.start("python3", {program, "--serve"});
    drawing.write(QJsonDocument(all).toJson(QJsonDocument::Compact) + "\n");
    busy = true;
}

void LightPane::take(const QString& error) {
    busy = false;
    if (stale) QTimer::singleShot(0, this, [this] { draw(); }); // something changed meanwhile
    if (!error.isEmpty()) return trouble(error);
    QFile map(folder.filePath("map")), bare(folder.filePath("light"));
    if (!map.open(QIODevice::ReadOnly)) return trouble("The light cannot be read.");
    const auto what = QJsonDocument::fromJson(map.readAll()).object();
    if (const int wide = what["width"].toInt(), high = what["height"].toInt(); look.mode != "dark") page->picture.load(folder.filePath("light-light.png"));
    else if (bare.open(QIODevice::ReadOnly) && wide > 0 && bare.size() == qint64(wide) * high * 4) {
        const auto bytes = bare.readAll();
        page->picture = QPixmap::fromImage(QImage(reinterpret_cast<const uchar*>(bytes.constData()), wide, high, QImage::Format_RGBX8888).copy());
    } else return trouble("The light cannot be read.");
    page->places = what["places"].toArray();
    page->picture.setDevicePixelRatio(devicePixelRatioF() / letters::whole(devicePixelRatioF()));
    page->resize(page->picture.deviceIndependentSize().toSize());
    page->update();
    if (!link.tell) return;
    const auto asked = question();
    link.tell(QJsonDocument(QJsonObject{{"light", asked["body"]}, {"kelvin", asked["kelvin"]}, {"mapping", asked["mapping"]}, {"exposure", asked["exposure"]}, {"stops", asked["stops"]}, {"places", page->places}}).toJson(QJsonDocument::Compact));
}

void LightPane::contextMenuEvent(QContextMenuEvent* e) {
    QMenu menu(this);
    if (more) more(menu);
    menu.exec(e->globalPos());
}
