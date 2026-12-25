#include "light.h"
#include "figure.h"
#include <QContextMenuEvent>
#include <QApplication>
#include <QDir>
#include <QHash>
#include <QFileInfo>
#include <QJsonDocument>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPointer>
#include <QRegularExpression>
#include <QScrollArea>
#include <QScrollBar>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

static const QString plain = "eye"; // what Ray draws, and what counts as long as nobody has chosen

// The picture, what one can take hold of in it, and what follows the hand.
struct LightPane::Page : QWidget {
    const Look& look;
    QPixmap picture, gray;
    bool resting = false;
    QJsonArray places, scales; // scales: the two spectra, from the left to the right in nm
    std::function<void(const QJsonObject& place)> clicked;
    std::function<void(double stops, bool over)> dragged;
    // Somebody moves a part of a pin by so many nm. Returns what it is now, for the label.
    std::function<QString(const QJsonObject& pin, double by, bool over)> moved;
    std::function<QString(const QJsonObject& pin)> says; // what a part is, before somebody moves it
    std::function<void(const QJsonObject& place, const QString& text)> typed;
    QJsonObject scale, pin; // that somebody holds
    QPointF began, hand;
    QString label;
    QLineEdit* field = nullptr;
    QPointer<QWidget> before; // had the keyboard

    explicit Page(const Look& look) : look(look) { setMouseTracking(true); }
    static QRectF area(const QJsonObject& o) { return {o["x"].toDouble(), o["y"].toDouble(), o["width"].toDouble(), o["height"].toDouble()}; }
    // The map counts the pixels of the picture.
    QPointF in(QPointF p) const { return p * picture.devicePixelRatio(); }
    QRectF out(QRectF r) const { return {r.topLeft() / picture.devicePixelRatio(), r.size() / picture.devicePixelRatio()}; }
    // The last place counts, as in the figure.
    QJsonObject at(QPointF p) const {
        p = in(p);
        for (qsizetype i = places.size(); i-- > 0;)
            if (const auto o = places[i].toObject(); area(o).contains(p)) return o;
        return {};
    }
    // Along a scale from its left edge to its right one.
    static double along(const QJsonObject& s, double x) { return s["from"].toDouble() + (x - s["x"].toDouble()) / std::max(1., s["width"].toDouble()) * (s["to"].toDouble() - s["from"].toDouble()); }
    // Half stops, since nobody sees less.
    double stops(QPointF p) const {
        const double from = scale["from"].toDouble(), to = scale["to"].toDouble();
        return std::round(2 * std::clamp(along(scale, in(p).x()), std::min(from, to), std::max(from, to))) / 2;
    }
    QJsonObject spectrum(const QJsonObject& of) const { return scales[of["to"].toString().startsWith("to") ? 0 : 1].toObject(); }
    double by(QPointF p) const { return along(spectrum(pin), in(p).x()) - along(spectrum(pin), in(began).x()); }

    void follow(QPointF p) {
        hand = p;
        const auto place = at(p);
        label.clear();
        if (!pin.isEmpty()) label = moved(pin, by(p), false);
        else if (scale.isEmpty()) {
            if (place["what"] == "pin") label = says(place);
            else
                for (const auto& s : scales)
                    if (area(s.toObject()).contains(in(p))) label = QString::number(std::round(along(s.toObject(), in(p).x()))) + " nm";
            setCursor(place.isEmpty() ? Qt::ArrowCursor : place["what"] == "pin" ? Qt::SizeHorCursor : place["what"] == "number" ? Qt::IBeamCursor : Qt::PointingHandCursor);
        }
        update();
    }
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.drawPixmap(0, 0, resting ? gray : picture);
        if (label.isEmpty()) return;
        QRectF within;
        for (const auto& s : scales)
            if (const auto o = s.toObject(); pin.isEmpty() ? area(o).contains(in(hand)) : o == spectrum(pin)) within = out(area(o));
        if (within.isNull()) return;
        const double x = std::round(std::clamp(hand.x(), within.left(), within.right()));
        p.fillRect(QRectF(x, within.top(), 1, within.height()), QColor(look.accent));
        p.setFont(letters::font(look.small, look.scale));
        const QFontMetricsF size(p.font(), this);
        const double u = letters::unit(look.small, look.scale), high = size.height() + 4 * u;
        QRectF box(x + 6 * u, std::clamp(hand.y() - high - 4 * u, within.top(), within.bottom() - high), size.horizontalAdvance(label) + 10 * u, high);
        if (box.right() > width()) box.moveRight(x - 6 * u);
        p.fillRect(box, QColor(look.page)), p.setPen(QColor(look.ink));
        p.drawText(box, Qt::AlignCenter, label);
    }
    void leaveEvent(QEvent*) override { label.clear(), update(); }
    void mousePressEvent(QMouseEvent* e) override {
        shut();
        if (e->button() != Qt::LeftButton) return;
        const auto place = at(e->position());
        if (place["what"] == "stops") scale = place, dragged(stops(e->position()), false);
        if (place["what"] == "pin") pin = place, began = e->position();
    }
    void mouseMoveEvent(QMouseEvent* e) override {
        if (!scale.isEmpty()) return dragged(stops(e->position()), false);
        follow(e->position());
    }
    void mouseReleaseEvent(QMouseEvent* e) override {
        if (e->button() != Qt::LeftButton) return;
        if (!scale.isEmpty()) {
            const double to = stops(e->position());
            scale = {};
            return dragged(to, true);
        }
        if (!pin.isEmpty()) {
            const auto held = std::exchange(pin, {});
            const double way = along(spectrum(held), in(e->position()).x()) - along(spectrum(held), in(began).x());
            moved(held, way, true);
            return follow(e->position());
        }
        if (const auto place = at(e->position()); !place.isEmpty()) clicked(place);
    }
    // A field over a place, for somebody who would rather type.
    void open(const QJsonObject& place, const QString& text) {
        shut();
        before = QApplication::focusWidget();
        field = new QLineEdit(text, this);
        field->setFont(letters::font(look.small, look.scale)), field->setAlignment(Qt::AlignCenter);
        field->setStyleSheet(QString("QLineEdit { background: %1; color: %2; border: 1px solid %3 }").arg(look.page, look.ink, look.accent));
        auto room = out(area(place)).toAlignedRect();
        const int wide = std::max(room.width(), int(120 * letters::unit(look.small, look.scale))), high = field->sizeHint().height();
        field->setGeometry(std::min(room.center().x() - wide / 2, width() - wide), room.center().y() - high / 2, wide, high);
        QObject::connect(field, &QLineEdit::returnPressed, this, [this, place] {
            const auto text = field->text().trimmed();
            shut();
            typed(place, text);
        });
        field->installEventFilter(this);
        field->show(), field->selectAll(), field->setFocus();
    }
    void shut() {
        if (!field) return;
        std::exchange(field, nullptr)->deleteLater();
        if (before) before->setFocus();
    }
    bool eventFilter(QObject*, QEvent* e) override {
        const bool escape = (e->type() == QEvent::KeyPress || e->type() == QEvent::ShortcutOverride) && static_cast<QKeyEvent*>(e)->key() == Qt::Key_Escape;
        if (escape && e->type() == QEvent::KeyPress) QTimer::singleShot(0, this, [this] { shut(); });
        return escape && e->type() == QEvent::KeyPress;
    }
};

LightPane::LightPane(Link& link, const Look& look, const QString& program) : link(link), look(look), program(program), page(new Page(look)), scroll(new QScrollArea),
      folder((QFileInfo("/dev/shm").isWritable() ? QString("/dev/shm") : QDir::tempPath()) + "/navigator-light-XXXXXX") {
    auto* all = new QVBoxLayout(this);
    all->setContentsMargins(0, 0, 0, 0), all->addWidget(scroll);
    scroll->setWidget(page), scroll->setFrameShape(QFrame::NoFrame), scroll->setAlignment(Qt::AlignCenter), scroll->setFocusPolicy(Qt::NoFocus);
    setFocusProxy(scroll);
    page->clicked = [this](const QJsonObject& place) {
        const auto what = place["what"].toString(), to = place["to"].toString();
        if (what == "mapping") this->link.send("set mapping " + to, "light");
        if (what == "exposure") this->link.send("set exposure " + to + " " + QString::number(exposure().second), "light");
        const auto name = question()["mapping"].toString();
        if (what == "do") this->link.send("mapping " + name + " " + to, "light");
        if (what == "verb" && to != "rename") this->link.send("mapping " + to + " " + name, "light");
        if (what == "number") page->open(place, place["says"].toString());
        if (what == "verb" && to == "rename")
            for (const auto& p : page->places)
                if (auto o = p.toObject(); o["what"] == "mapping" && o["to"] == name) o["what"] = "name", page->open(o, name);
    };
    page->typed = [this](const QJsonObject& place, const QString& text) {
        const auto name = question()["mapping"].toString();
        if (place["what"] == "name") {
            if (const auto to = text.toLower().replace(QRegularExpression("\\s+"), "-"); !to.isEmpty() && to != name) this->link.send("mapping rename " + name + " " + to, "light");
        } else if (!text.isEmpty() && text != place["says"].toString()) // 1,000-1,600 are two numbers
            this->link.send("mapping " + name + " " + place["kind"].toString() + QString(" %1 ").arg(place["number"].toInt()) + place["to"].toString() + " " + QString(text).remove(',').replace(QRegularExpression("(?<=\\d)\\s*(-|to)\\s*(?=\\d)"), " "), "light");
    };
    page->says = [this](const QJsonObject& pin) { return changed(pin, 0).second; };
    page->moved = [this](const QJsonObject& pin, double by, bool over) {
        if (began.isEmpty()) began = mapping();
        auto [tail, label] = changed(pin, by);
        if (!over) return draw(), label;
        const auto from = std::exchange(began, {});
        if (from == *edited) return edited.reset(), draw(), label;
        // Until the line has answered, or the old one would come up once more.
        this->link.send("mapping " + from["name"].toString() + " " + tail, "light");
        waits.start(1000);
        return label;
    };
    waits.setSingleShot(true), waits.callOnTimeout(this, [this] { if (began.isEmpty() && edited) edited.reset(), draw(); });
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
        if (const auto e = o["entry"].toObject(); e["by"] == "light" && e["done"].toBool() && began.isEmpty() && edited) edited.reset(), QTimer::singleShot(0, this, [this] { draw(); });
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

// The chosen one, as the line knows it, or as the hand has it now.
QJsonObject LightPane::mapping() const {
    const auto all = question();
    for (const auto& m : all["mappings"].toArray())
        if (m.toObject()["name"] == all["mapping"]) return m.toObject();
    return {};
}

// A part of a pin, so many nm further. Returns the words for the line, and for a label.
std::pair<QString, QString> LightPane::changed(const QJsonObject& pin, double by) {
    auto m = began.isEmpty() ? mapping() : began;
    const auto kind = pin["kind"].toString(), part = pin["to"].toString();
    const auto key = kind + "s";
    const int k = pin["number"].toInt() - 1;
    auto all = m[key].toArray();
    auto one = all[k].toObject();
    const auto nm = [](double v) { return QString::number(v, 'g', 7); };
    const auto moved = [&](double from, double way, double least, double most) { return way ? std::clamp(std::round(from + way), std::min(from, least), std::max(from, most)) : from; };
    QString tail = kind + " " + QString::number(k + 1) + " ", label;
    if (kind == "band") {
        const double from = one[part].toDouble(), side = pin["side"].toDouble();
        const double to = part == "at" ? moved(from, by, 300, 2500) : part == "to" ? moved(from, by, 400, 700) : part == "width" ? moved(from, 2 * side * by, 1, 2000) : moved(from, side * by, 0, 1000);
        one[part] = to, tail += part + " " + nm(to);
        label = part == "width" ? nm(to) + " nm wide" : part == "falloff" ? "falloff " + nm(to) + " nm" : nm(to) + " nm";
    } else {
        const auto which = part.section(' ', 0, 0);
        auto ends = one[which].toArray();
        double a = ends[0].toDouble(), b = ends[1].toDouble();
        const bool light = which == "from";
        if (!part.contains(' ')) { // all of it
            const double way = std::clamp(std::round(by), std::min(0., 300 - a), std::max(0., 2500 - b));
            a += way, b += way, label = nm(a) + " to " + nm(b) + " nm";
        } else {
            auto& end = part.endsWith('0') ? a : b;
            const double other = part.endsWith('0') ? b : a;
            double to = moved(end, by, light ? 300 : 400, light ? 2500 : 700);
            if (light && by) to = part.endsWith('0') ? std::min(to, other - 5) : std::max(to, other + 5);
            if (!light && to == other) to += to < 700 ? 1 : -1;
            end = to, label = nm(to) + " nm";
        }
        one[which] = QJsonArray{a, b}, tail += which + " " + nm(a) + " " + nm(b);
    }
    all[k] = one, m[key] = all;
    if (!began.isEmpty()) edited = m;
    return {tail, label};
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
    // One that is gone is as good as none.
    auto mapping = chosen("mapping", plain);
    if (std::none_of(mappings.begin(), mappings.end(), [&](const auto& m) { return m.toObject()["name"] == mapping; })) mapping = plain;
    if (edited)
        for (auto m : mappings)
            if (m.toObject()["name"] == edited->value("name")) m = *edited;
    const auto [mode, stops] = exposure();
    return {{"body", alone ? QJsonValue("") : body["id"]}, {"star", star["id"]}, {"kelvin", value(star, "temperature")}, {"light", alone ? QJsonValue() : value(body, "light")}, {"air", air},
            {"mapping", mapping}, {"mappings", mappings}, {"drawn", plain}, {"exposure", mode}, {"stops", held.value_or(stops)}};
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
    asked = all, asked.remove("mappings");
    all["width"] = std::max(int(std::ceil(figure::least * letters::size)), width), all["mode"] = look.mode, all["size"] = letters::size;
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
    page->places = what["places"].toArray(), page->scales = what["scales"].toArray();
    page->picture.setDevicePixelRatio(devicePixelRatioF() / letters::whole(devicePixelRatioF()));
    page->gray = rested(page->picture, what["accents"].toArray(), look);
    page->resize(page->picture.deviceIndependentSize().toSize());
    page->update();
    if (drawn) drawn(page->size());
    if (!link.tell) return;
    link.tell(QJsonDocument(QJsonObject{{"light", asked}, {"mode", look.mode}, {"places", page->places}, {"scales", page->scales}}).toJson(QJsonDocument::Compact));
}

void LightPane::contextMenuEvent(QContextMenuEvent* e) {
    QMenu menu(this);
    if (more) more(menu);
    menu.exec(e->globalPos());
}
