#include "ball.h"
#include "letters.h"
#include "coordinates.h"
#include <QCoreApplication>
#include <QFileInfo>
#include <QJsonDocument>
#include <cmath>
#include <utility>

// Sea, or land without a known climate, needs one word only.
static QString named(const globe::Region& r) { return r.letters == "sea" || r.letters == r.words ? r.letters : r.letters + " " + r.words; }

Ball::Ball(QWidget* on, const Look& look) : on(on), look(look) {
    QObject::connect(&regions, &QProcess::finished, on, [this] { answer(); });
    QObject::connect(&regions, &QProcess::errorOccurred, on, [this](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart) globe.surface.says = QStringList{"What is known of the surface cannot be read: " + regions.errorString() + "."}, changed();
    });
}
Ball::~Ball() {
    regions.disconnect();
    if (regions.state() != QProcess::NotRunning) regions.kill(), regions.waitForFinished(1000);
}

void Ball::put(const QJsonArray& places, double fine) {
    at = map = legend = handle = {};
    const auto area = [&](const QJsonObject& o) { return QRectF(o["x"].toDouble() / fine, o["y"].toDouble() / fine, o["width"].toDouble() / fine, o["height"].toDouble() / fine); };
    for (const auto& v : places) {
        const auto o = v.toObject();
        const auto what = o["what"].toString();
        if (what == "globe") at = area(o), about = o;
        if (what == "atlas") map = area(o);
        if (what == "legend") legend = area(o);
        if (what == "drawer") handle = area(o), open = o["open"].toBool(), others = o["others"].toBool();
    }
    if (at.isNull()) return;
    globe.air = about["kind"] == "air", globe.bands = about["kind"] == "giant" || about["kind"] == "hull";
    globe.turns = about["turns"].toBool(), globe.locked = about["locked"].toBool();
    globe.rings.clear();
    for (const auto& v : about["rings"].toArray()) {
        const auto r = v.toObject();
        globe.rings.push_back({r["body"].toString(), r["inner"].toDouble(), r["outer"].toDouble(), QColor(r["color"].toObject()[look.mode == "dark" ? "dark" : "light"].toString())});
    }
    if (std::exchange(of, about["of"].toString()) == of) return;
    // Another body begins as the figure shows bodies: a little from above the equator, on the side where the front of a ring lies below.
    const double tilt = about["tilt"].toDouble();
    globe.view = {{20, std::cos(tilt * M_PI / 180) < 0 ? -17.5 : 17.5}, tilt};
    globe.pointed.reset(), clicked.reset(), below.clear();
}

void Ball::ask(const QString& body, const QString& file) {
    asked = body;
    if (regions.state() != QProcess::NotRunning) return void(regions.setProperty("again", file)); // the answer would be of before
    regions.setStandardInputFile(file);
    regions.start(QCoreApplication::applicationDirPath() + "/regions", {body}, QIODevice::ReadOnly);
}

void Ball::answer() {
    const auto file = regions.property("again").toString();
    const auto o = QJsonDocument::fromJson(regions.readAllStandardOutput()).object();
    if (!file.isEmpty()) return regions.setProperty("again", {}), ask(asked, file);
    globe.surface = globe::Surface::read(o, true);
    if (o.isEmpty()) globe.surface.says = QStringList{"What is known of the surface cannot be read: " + QString::fromUtf8(regions.readAllStandardError()).trimmed()};
    if (tell) {
        QJsonArray letters;
        for (const auto& r : globe.surface.regions) letters << r.letters;
        tell(QJsonDocument(QJsonObject{{"surface", o["body"]}, {"regions", letters}, {"says", o["says"]}}).toJson(QJsonDocument::Compact));
    }
    changed();
}

std::optional<QPointF> Ball::place(QPointF p) const {
    if (at.isNull()) return {};
    if (const auto on = globe.onBall(p, at.center(), at.width() / 2)) return on;
    return map.isNull() ? std::nullopt : globe.onMap(p, map);
}

QString Ball::words(QPointF p) const {
    const auto* region = globe.surface.at(p);
    return globe::written(p) + (region ? "  " + named(*region) : QString());
}

bool Ball::press(QPointF p) {
    if (at.isNull() || (!place(p) && !handle.contains(p))) return false;
    held = before = p, turned = false;
    return true;
}
bool Ball::move(QPointF p) {
    if (held && handle.contains(*held)) return true;
    if (held) {
        if (!turned && std::hypot(p.x() - held->x(), p.y() - held->y()) <= 4) return true;
        turned = true, below.clear(), globe.pointed.reset();
        const auto by = p - std::exchange(before, p);
        // On the map the hand moves the frame of what the ball shows, on the ball the ball itself.
        if (!map.isNull() && map.contains(*held)) {
            if (const auto to = globe.onMap(p, map)) globe.view.at = *to;
        } else globe.view.turn(QPointF(by.x(), -by.y()) / (at.width() / 2));
        on->setCursor(Qt::ClosedHandCursor), on->update();
        return true;
    }
    const auto ring = at.isNull() ? std::nullopt : globe.onRing(p, at.center(), at.width() / 2);
    const auto now = ring ? std::nullopt : place(p);
    const auto text = ring ? ring->first->id + "  " + QString::number(ring->second, 'f', 2) + " radii" : now ? words(*now) : QString();
    if (handle.contains(p)) return leave(), on->setCursor(Qt::PointingHandCursor), true;
    if (text.isEmpty() && below.isEmpty()) return false;
    globe.pointed = now, below = text, pointer = p, on->update();
    if (now) on->setCursor(Qt::OpenHandCursor);
    return now.has_value();
}
bool Ball::release(QPointF p) {
    const auto from = std::exchange(held, {});
    if (!from) return false;
    if (handle.contains(*from)) return handle.contains(p) ? send(QString("set atlas%1 %2").arg(others ? "-with-others" : "", open ? "closed" : "open")) : void(), true;
    if (!turned) {
        clicked = place(p);
        if (!map.isNull() && map.contains(p) && clicked) { // a click on the map turns the ball there
            globe.view.at = *clicked, on->update();
            return chosen ? chosen(of) : void(), true;
        }
    }
    on->setCursor(Qt::OpenHandCursor);
    if (tell) tell(QString("{\"turned\":[%1,%2]}").arg(globe.view.at.x(), 0, 'f', 1).arg(globe.view.at.y(), 0, 'f', 1));
    return turned;
}
void Ball::leave() {
    if (!below.isEmpty()) below.clear(), globe.pointed.reset(), on->update();
}

QRectF Ball::beside(const QString& body, const QRectF& room) const {
    if (body != of || at.isNull()) return room;
    const double below = at.bottom() + 34 * letters::unit(look.small, look.scale); // under its name
    return QRectF(QPointF(std::max(room.left(), at.left()), std::min(below, room.bottom())), room.bottomRight());
}

QString Ball::spot(const QString& body) const {
    if (body != of || !clicked) return {};
    const auto tenth = [](double v) { return std::round(v * 10) / 10; }; // as the card writes it
    return Coordinates{tenth(clicked->y()), tenth(clicked->x())}.text();
}

std::vector<std::pair<QString, QString>> Ball::rows(const QString& body) const {
    if (body != of || !clicked) return {};
    std::vector<std::pair<QString, QString>> out{{"here", globe::written(*clicked)}};
    if (const auto* region = globe.surface.at(*clicked)) out.push_back({"region", named(*region)});
    return out;
}

void Ball::paint(QPainter& g, bool resting) {
    if (at.isNull()) return;
    const bool dark = look.mode == "dark";
    const globe::Colors c{look.page, look.ink, look.thin, look.faint, resting ? look.thin : look.accent, QColor(about["color"].toObject()[dark ? "dark" : "light"].toString())};
    const double u = letters::unit(look.small, look.scale), line = std::max(1., std::floor(letters::size));
    globe.draw(g, c, at.center(), at.width() / 2, line, !dark);
    if (!map.isNull()) globe.map(g, c, map, line, !dark);
    g.setFont(letters::font(look.small, look.scale));
    const QFontMetricsF size(g.font());
    if (!legend.isNull()) {
        // The regions with their share of the surface, and then what all this is based on.
        double x = legend.left(), y = legend.top() + size.ascent();
        for (const auto& r : globe.surface.regions) {
            const auto text = named(r) + " " + (r.share < .001 ? "<.1" : QString::number(100 * r.share, 'f', r.share < .1 ? 1 : 0)) + " %";
            const double wide = 14 * u + size.horizontalAdvance(text);
            if (x + wide > legend.right() && x > legend.left()) x = legend.left(), y += letters::line * u;
            g.fillRect(QRectF(x, y - 7 * u, 8 * u, 8 * u), globe.paint(c, r)), g.setPen(QPen(c.ink, line)), g.drawRect(QRectF(x, y - 7 * u, 8 * u, 8 * u));
            g.drawText(QPointF(x + 14 * u, y), text), x += wide + 18 * u;
        }
        if (x > legend.left()) y += (letters::line + 4) * u;
        g.setPen(c.thin);
        const int most = std::max(20, int(legend.width() / size.horizontalAdvance('m')));
        QString row;
        const auto put = [&] { g.drawText(QPointF(legend.left(), y), row), y += letters::line * u, row.clear(); };
        for (const auto& word : globe.surface.says.join(' ').split(' ', Qt::SkipEmptyParts)) {
            if (!row.isEmpty() && row.size() + 1 + word.size() > most) put();
            row += (row.isEmpty() ? "" : " ") + word;
        }
        put();
    }
    if (below.isEmpty()) return;
    QRectF box(pointer.x() + 14 * u, pointer.y() - 26 * u, size.horizontalAdvance(below) + 12 * u, size.height() + 6 * u);
    if (box.right() > on->width()) box.moveRight(pointer.x() - 14 * u);
    if (box.top() < 0) box.moveTop(pointer.y() + 14 * u);
    g.setPen(c.faint), g.setBrush(c.page), g.drawRect(box), g.setBrush(Qt::NoBrush);
    g.setPen(c.ink), g.drawText(box, Qt::AlignCenter, below);
}
