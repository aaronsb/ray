#include "light.h"
#include "figure.h"
#include <QContextMenuEvent>
#include <QDir>
#include <QHash>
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

static const QString plain = "eye"; // what Ray draws, and what counts as long as nobody has chosen

struct LightPane::Page : QWidget {
    QPixmap picture, gray;
    bool resting = false;
    QJsonArray places;
    std::function<void(const QJsonObject& place)> clicked;
    std::function<void(double stops, bool over)> dragged;
    QJsonObject scale; // that somebody holds

    Page() { setMouseTracking(true); }
    void paintEvent(QPaintEvent*) override { QPainter(this).drawPixmap(0, 0, resting ? gray : picture); }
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
    setFocusProxy(scroll);
    page->clicked = [this](const QJsonObject& place) {
        const auto what = place["what"].toString(), to = place["to"].toString();
        if (what == "mapping") this->link.send("set mapping " + to, "light");
        if (what == "exposure") this->link.send("set exposure " + to + " " + QString::number(exposure().second), "light");
    };
    // The picture follows the hand, and the line hears of it once, at the end.
    page->dragged = [this](double stops, bool over) {
        if (!over && held == stops) return;
        const auto before = exposure();
        held = stops;
        // Until the line has answered, or the old value would come up once more.
        if (over && stops == before.second) held.reset();
        else if (over) this->link.send("set exposure " + before.first + " " + QString::number(stops), "light"), QTimer::singleShot(1000, this, [this] { if (page->scale.isEmpty() && held) held.reset(), draw(); });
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
        if (key == "settings" && page->scale.isEmpty()) held.reset();
        if (o.contains("now") || key == "at" || key == "bodies" || key == "shown" || key == "settings" || key == "mappings") QTimer::singleShot(0, this, [this] { draw(); });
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

// All in numbers: the star that the body circles in the end, how much of its
// light arrives, and how it becomes a picture.
QJsonObject LightPane::question() const {
    QHash<QString, QJsonObject> bodies;
    for (const auto& b : link.now["bodies"].toArray()) bodies[b.toObject()["id"].toString()] = b.toObject();
    auto body = bodies.value(link.now["at"].toString());
    // As long as nobody has chosen a planet, it is the one that Ray shows.
    if (const auto shown = link.now["shown"].toString(); !bodies.contains(body["parent"].toString()) && bodies.contains(shown)) body = bodies.value(shown);
    auto star = body;
    for (qsizetype k = 0; k < bodies.size() && bodies.contains(star["parent"].toString()); ++k) star = bodies.value(star["parent"].toString());
    const auto value = [](const QJsonObject& of, const char* name) -> QJsonValue { return of[name].toObject()["value"]; };
    const bool alone = star["id"] == body["id"];
    // What the air of a generated body takes away is not known.
    const auto air = body["id"] == "earth" ? QJsonValue("earth") : alone || value(body, "air") == "lost" ? QJsonValue("none") : QJsonValue();
    auto mappings = link.now["mappings"].toArray();
    if (mappings.isEmpty()) mappings = {QJsonObject{{"name", plain}, {"title", "human eye"}, {"ranges", QJsonArray{QJsonObject{{"from", QJsonArray{400, 700}}, {"to", QJsonArray{400, 700}}}}}, {"bands", QJsonArray{}}}};
    const auto [mode, stops] = exposure();
    return {{"body", alone ? QJsonValue("") : body["id"]}, {"star", star["id"]}, {"kelvin", value(star, "temperature")}, {"light", alone ? QJsonValue() : value(body, "light")}, {"air", air},
            {"mapping", chosen("mapping", plain)}, {"mappings", mappings}, {"drawn", plain}, {"exposure", mode}, {"stops", held.value_or(stops)}};
}

LightPane::~LightPane() { figure::end(drawing); }

void LightPane::active(bool is) { page->resting = !is, page->update(); }

void LightPane::front(bool is) {
    seen = is;
    if (is) soon.start();
}

void LightPane::draw() {
    if (!link.now.contains("bodies") || !seen) return;
    if (busy) return void(stale = true);
    stale = false;
    const int width = int((scroll->maximumViewportSize().width() - scroll->verticalScrollBar()->sizeHint().width()) * devicePixelRatioF() / letters::whole(devicePixelRatioF()));
    auto all = question();
    all["width"] = std::max(figure::least, width), all["mode"] = look.mode;
    // The program remembers what it was asked, so the other one has to go.
    all["raw"] = QJsonValue(), all["draw"] = QJsonValue(), all["map"] = folder.filePath("map");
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
    page->gray = rested(page->picture, what["accents"].toArray(), look);
    page->resize(page->picture.deviceIndependentSize().toSize());
    page->update();
    if (drawn) drawn(page->size());
    if (!link.tell) return;
    auto asked = question();
    asked.remove("mappings");
    link.tell(QJsonDocument(QJsonObject{{"light", asked}, {"mode", look.mode}, {"places", page->places}}).toJson(QJsonDocument::Compact));
}

void LightPane::contextMenuEvent(QContextMenuEvent* e) {
    QMenu menu(this);
    if (more) more(menu);
    menu.exec(e->globalPos());
}
