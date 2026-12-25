#include "orbits.h"
#include <QContextMenuEvent>
#include <QJsonDocument>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>

namespace orbits {
constexpr double pi = 3.14159265358979323846;

const std::array<Side, 7> sides{{{"front", 0, 0}, {"back", pi, 0}, {"left", -pi / 2, 0}, {"right", pi / 2, 0}, {"top", 0, pi / 2}, {"bottom", 0, -pi / 2}, {"slanted", -pi / 6, pi / 6}}};

Vec Path::at(double turn) const {
    const double far = size * (std::cos(turn) - eccentricity), aside = size * std::sqrt(1 - eccentricity * eccentricity) * std::sin(turn);
    // In the plane of the orbit, from the line where it rises.
    const double c = std::cos(nearest), s = std::sin(nearest), u = c * far - s * aside, v = s * far + c * aside;
    // Leaned around that line, and turned. North is up, so ahead is -z.
    const double x = std::cos(node) * u - std::sin(node) * v * std::cos(lean), y = std::sin(node) * u + std::cos(node) * v * std::cos(lean);
    return {x, v * std::sin(lean), -y};
}

void invent(Path& path, const QString& id) {
    quint64 h = 14695981039346656037ull;
    for (const char c : id.toUtf8()) h = (h ^ quint8(c)) * 1099511628211ull;
    const auto dice = [&] { // splitmix64
        quint64 z = h += 0x9e3779b97f4a7c15ull;
        z = (z ^ z >> 30) * 0xbf58476d1ce4e5b9ull, z = (z ^ z >> 27) * 0x94d049bb133111ebull;
        return 2 * pi * double((z ^ z >> 31) >> 11) / 9007199254740992.;
    };
    path.node = dice(), path.nearest = dice();
    const double mean = dice(); // evenly in time, so more often far out
    path.place = mean;
    for (int k = 0; k < 30; ++k) path.place -= (path.place - path.eccentricity * std::sin(path.place) - mean) / (1 - path.eccentricity * std::cos(path.place));
}

Vec View::toward() const { return {std::sin(yaw) * std::cos(pitch), std::sin(pitch), std::cos(yaw) * std::cos(pitch)}; }
Vec View::right() const { return {std::cos(yaw), 0, -std::sin(yaw)}; }
Vec View::up() const { return {-std::sin(pitch) * std::sin(yaw), std::cos(pitch), -std::sin(pitch) * std::cos(yaw)}; }

std::optional<QPointF> View::project(const Vec& p) const {
    const auto q = p - target;
    // The eye sees 40 degrees from top to bottom.
    const double far = height / scale / (2 * std::tan(pi / 9)), less = 1 - depth * dot(q, toward()) / far;
    if (less < .05) return {};
    return QPointF(width / 2 + scale * dot(q, right()) / less, height / 2 - scale * dot(q, up()) / less);
}
void View::spin(double x, double y) { yaw = std::remainder(yaw - x * .008, 2 * pi), pitch = std::clamp(pitch + y * .008, -pi / 2, pi / 2); }
void View::zoom(double by, QPointF at) {
    const double x = at.x() - width / 2, y = height / 2 - at.y(), change = 1 / scale - 1 / (scale * by);
    target = target + right() * (x * change) + up() * (y * change);
    scale *= by;
}
void View::slide(double x, double y) { target = target - right() * (x / scale) + up() * (y / scale); }
void View::push(double x, double y) { target = target - right() * (x / scale) + Vec{-std::sin(yaw), 0, -std::cos(yaw)} * (y / scale); }
} // namespace orbits

using namespace orbits;

namespace {
double value(const QJsonObject& of, const char* name, double otherwise) {
    const QJsonValue v = of[name].toObject()["value"]; // not auto, which would point into an object that is gone
    return v.isDouble() ? v.toDouble() : otherwise;
}
QColor mixed(const QColor& a, const QColor& b, double share) { return QColor::fromRgbF(float(a.redF() * share + b.redF() * (1 - share)), float(a.greenF() * share + b.greenF() * (1 - share)), float(a.blueF() * share + b.blueF() * (1 - share))); }

// Colors and hatching by kind, as in the figure (tools/navigator/scope.py).
QColor colorOf(const QString& kind, bool light) {
    static const QHash<QString, std::pair<const char*, const char*>> all{{"star", {"#f2a600", "#d28e05"}}, {"rock", {"#f47230", "#e76624"}}, {"air", {"#008a17", "#0aac23"}}, {"ice", {"#257de0", "#338ced"}}, {"hull", {"#6a4ce2", "#9887ef"}}, {"giant", {"#d6508a", "#e24d8b"}}, {"none", {"#707070", "#8b939e"}}};
    const auto both = all.value(kind, all["none"]);
    return QColor(light ? both.first : both.second);
}
QString kindOf(const QJsonObject& b) {
    if (b["kind"] == "star") return "star";
    const auto is = b["class"].toObject()["value"].toString();
    if (is == "rock") return b["air"].toObject()["value"] == "can stay" ? "air" : "rock";
    return is == "ice and rock" ? "ice" : is == "hulled" ? "hull" : is == "giant" ? "giant" : "none";
}
void slanted(QPainter& g, double r, int way, int step) {
    for (int c = -int(1.5 * r) / step * step; c <= 1.5 * r; c += step)
        if (const double half = r * r / 2 - c * c / 4.; half > 1) {
            const double h = std::sqrt(half);
            g.drawLine(QPointF(c / 2. - h, way * (c / 2. + h)), QPointF(c / 2. + h, way * (c / 2. - h)));
        }
}
void marker(QPainter& g, QPointF at, double r, const QString& kind, bool air, bool pale, const Look& look) {
    const bool light = look.mode == "light";
    const auto color = pale ? QColor(look.faint) : colorOf(kind, light);
    g.save();
    g.translate(QPointF(std::round(at.x()), std::round(at.y())));
    g.setPen(color), g.setBrush(mixed(color, QColor(look.page), light ? .16 : .24));
    g.drawEllipse(QPointF(0, 0), r, r);
    g.setBrush(Qt::NoBrush);
    if (r >= 5 && !pale) {
        const int gap = r > 12 ? 6 : 4;
        if (kind == "rock" || kind == "air") slanted(g, r - 1, 1, gap);
        if (kind == "ice") slanted(g, r - 1, 1, gap + 2), slanted(g, r - 1, -1, gap + 2);
        if (kind == "hull") g.drawEllipse(QPointF(0, 0), r * .6, r * .6), slanted(g, r * .6 - 1, 1, gap);
        if (kind == "giant")
            for (int v = -int(r) / gap * gap; v < r; v += gap)
                if (const double half = (r - 1) * (r - 1) - v * v; half > 1) g.drawLine(QPointF(-std::sqrt(half), v), QPointF(std::sqrt(half), v));
        if (air) g.drawEllipse(QPointF(0, 0), r + 3, r + 3);
        if (kind == "star") {
            for (int v = -int(r) / 6 * 6; v < r; v += 6)
                for (int u = -int(r) / 6 * 6; u < r; u += 6)
                    if (const int w = u + (v / 6 % 2 ? 3 : 0); w * w + v * v <= (r - 3) * (r - 3)) g.drawPoint(w, v);
            for (int i = 0; i < 24; ++i) {
                const QPointF ray(std::cos(i * pi / 12), std::sin(i * pi / 12));
                g.drawLine(ray * (r + 3), ray * (r + 7));
            }
        }
    }
    g.restore();
}
} // namespace

OrbitsPane::OrbitsPane(Link& link, const Look& look) : link(link), look(look) {
    setMouseTracking(true), setMinimumHeight(160);
    send = [this](const QString& text) { this->link.send(text, "orbits"); };
    now.view.yaw = sides.back().yaw, now.view.pitch = sides.back().pitch;
    soon.setSingleShot(true), soon.setInterval(0);
    soon.callOnTimeout(this, [this] { follow(); });
    moving.setInterval(16);
    moving.callOnTimeout(this, [this] { step(); });
    link.listeners.push_back([this](const QJsonObject& o) {
        const auto key = o["changed"].toString();
        if (key == "seed") fresh = true;
        if (o.contains("now") || key == "at" || key == "bodies" || key == "seed") soon.start();
        if (key == "passing" || key == "settings") update();
    });
}

void OrbitsPane::front(bool is) {
    seen = is;
    if (is) soon.start();
    else moving.stop();
}

void OrbitsPane::read() {
    bodies.clear(), index.clear();
    QHash<QString, std::vector<size_t>> around;
    for (const auto& v : link.now["bodies"].toArray()) {
        const auto o = v.toObject();
        Body b{o["id"].toString(), o["parent"].toString(), kindOf(o), 1, 0, 0, {}, false};
        if (o["kind"] == "ring" || (b.kind == "none" && o["class"].toObject()["value"].isNull())) continue; // or it has no room
        b.radius = value(o, "radius", 1), b.air = o["air"].toObject()["value"] == "can stay";
        b.path.eccentricity = std::clamp(value(o, "eccentricity", 0), 0., .99), b.path.lean = value(o, "inclination", 0) * pi / 180;
        b.truly = value(o, "orbit", 0);
        if (!b.parent.isEmpty() && b.truly <= 0) continue;
        invent(b.path, b.id);
        if (!b.parent.isEmpty()) around[b.parent].push_back(bodies.size());
        index[b.id] = bodies.size(), bodies.push_back(b);
    }
    // Even: in equal steps, and the moons of a planet inside of its step.
    double most = 0;
    for (const auto& b : bodies)
        if (index.contains(b.parent) && bodies[index[b.parent]].parent.isEmpty()) most = std::max(most, b.truly);
    const std::function<void(const QString&, double)> spread = [&](const QString& id, double room) {
        auto all = around.value(id);
        std::sort(all.begin(), all.end(), [&](size_t a, size_t b) { return bodies[a].truly < bodies[b].truly; });
        const double first = all.size() > 1 ? .22 : .7, gap = all.size() > 1 ? (1 - first) / double(all.size() - 1) : .5;
        for (size_t k = 0; k < all.size(); ++k) bodies[all[k]].even = room * (first + gap * double(k)), spread(bodies[all[k]].id, room * gap * .4);
    };
    for (const auto& b : std::vector(bodies))
        if (b.parent.isEmpty()) spread(b.id, 1);
    for (auto& b : bodies) b.truly /= most > 0 ? most : 1;
}

double OrbitsPane::sizeOf(const Body& b, double mix) const { return b.even > 0 && b.truly > 0 ? std::exp((1 - mix) * std::log(b.even) + mix * std::log(b.truly)) : 0; }

Vec OrbitsPane::placeOf(const QString& id, double mix) const {
    Vec p{};
    QString of = id;
    for (int k = 0; k < 8 && index.contains(of); ++k) {
        const auto& b = bodies[index[of]];
        if (b.parent.isEmpty()) break;
        p = p + b.path.body() * sizeOf(b, mix), of = b.parent;
    }
    return p;
}

double OrbitsPane::fit(const State& s) const {
    double reach = 0;
    const auto& id = at;
    const double mix = s.mix;
    for (const auto& b : bodies)
        if (b.parent == id) reach = std::max(reach, sizeOf(b, mix) * (1 + b.path.eccentricity));
    if (reach <= 0 && index.contains(id)) reach = .5 * sizeOf(bodies[index[id]], mix); // nothing circles it, so its neighborhood
    // Orbits lie almost in one plane, so from the side they are not high.
    const double high = std::max(.3, std::abs(std::sin(s.view.pitch)));
    return .46 * std::max(100., std::min(width() - 80., (height() - 90) / high)) / (reach > 0 ? reach : 1);
}

void OrbitsPane::follow() {
    if (!seen || !link.now.contains("bodies")) return;
    read();
    const auto next = link.now["at"].toString();
    if (std::exchange(fresh, false)) {
        moving.stop();
        at = next, now.away = {}, now.view.scale = fit(now), fitted = true;
        return update();
    }
    if (next == at) return update();
    // The same place, told from the body where the view will stand.
    const auto was = placeOf(at, now.mix) + now.away;
    at = next, now.away = was - placeOf(at, now.mix);
    auto there = now;
    if (moving.isActive()) there.mix = to.mix, there.view.yaw = to.view.yaw, there.view.pitch = to.view.pitch, there.view.depth = to.view.depth;
    there.away = {}, there.view.scale = fit(there), fitted = true;
    glide(there, 700);
}

void OrbitsPane::glide(const State& there, int milliseconds) {
    from = now, to = there, lasts = milliseconds;
    to.view.yaw = from.view.yaw + std::remainder(to.view.yaw - from.view.yaw, 2 * pi); // the short way around
    clock.start(), moving.start();
}

void OrbitsPane::step() {
    const double part = std::min(1., double(clock.elapsed()) / lasts), t = part * part * (3 - 2 * part);
    const auto between = [t](double a, double b) { return a + (b - a) * t; };
    now.view.yaw = between(from.view.yaw, to.view.yaw), now.view.pitch = between(from.view.pitch, to.view.pitch), now.view.depth = between(from.view.depth, to.view.depth);
    now.mix = between(from.mix, to.mix);
    now.view.scale = from.view.scale * std::pow(to.view.scale / from.view.scale, t);
    // So that the goal moves straight to the middle of the picture, however far the view goes in.
    const double a = 1 / from.view.scale, b = 1 / to.view.scale, share = std::abs(a / b - 1) > 1e-6 ? (1 / now.view.scale - b) / (a - b) : 1 - t;
    now.away = to.away + (from.away - to.away) * share;
    if (part >= 1) now.away = to.away, now.view.yaw = std::remainder(now.view.yaw, 2 * pi), moving.stop();
    update();
}

void OrbitsPane::act(const QString& word) {
    auto there = moving.isActive() ? to : now;
    if (word == "ortho" || word == "perspective") there.view.depth = word == "perspective";
    else if (word == "even scale" || word == "true scale") there.mix = word == "true scale", there.away = {}, fitted = true;
    else
        for (const auto& side : sides)
            if (word == side.name) there.view.yaw = side.yaw, there.view.pitch = side.pitch;
    if (fitted) there.view.scale = fit(there);
    glide(there, 300);
}

void OrbitsPane::paintEvent(QPaintEvent*) {
    QPainter g(this);
    const bool light = look.mode == "light";
    const QColor page(look.page), ink(look.ink), thin(look.thin), faint(look.faint), accent(look.accent), quiet = mixed(faint, page, .5);
    g.fillRect(rect(), page);
    g.setRenderHint(QPainter::Antialiasing, light); // the dark figure is made of whole pixels
    g.setFont(letters::font(look.small, look.scale));
    const QFontMetrics letter(g.font());
    spots.clear();
    auto& view = now.view;
    view.width = width(), view.height = height(), view.target = placeOf(at, now.mix) + now.away;

    // A line in space, broken where it goes behind the eye.
    const auto trace = [&](int pieces, const std::function<Vec(double)>& where, const std::function<QColor(const Vec&)>& color) {
        std::optional<QPointF> before;
        for (int k = 0; k <= pieces; ++k) {
            const auto p = where(double(k) / pieces);
            const auto next = view.project(p);
            const QRectF room = QRectF(rect()).adjusted(-4e3, -4e3, 4e3, 4e3);
            const auto bare = before && next ? QRectF(*before, *next).normalized().adjusted(0, 0, 1, 1) : QRectF();
            if (before && next && bare.intersects(rect()) && room.contains(*before) && room.contains(*next)) g.setPen(color(p)), g.drawLine(*before, *next);
            before = next;
        }
    };

    // The plane of reference of what one looks at, in steps of 1, 2 or 5.
    const auto scope = index.contains(at) ? bodies[index[at]] : Body{};
    const bool center = std::any_of(bodies.begin(), bodies.end(), [&](const Body& b) { return b.parent == at; });
    const double level = placeOf(center ? at : scope.parent, now.mix)[1];
    const double wide = 1.2 * std::max(width(), height()) / view.scale, rough = wide / 12, ten = std::pow(10, std::floor(std::log10(rough)));
    const double cell = ten * (rough / ten < 2 ? 2 : rough / ten < 5 ? 5 : 10);
    const double x0 = std::round(view.target[0] / cell) * cell, z0 = std::round(view.target[2] / cell) * cell;
    for (int k = -20; k <= 20; ++k)
        for (const bool along : {true, false})
            trace(40, [&](double t) { const double s = (2 * t - 1) * 20 * cell; return along ? Vec{x0 + s, level, z0 + k * cell} : Vec{x0 + k * cell, level, z0 + s}; }, [&](const Vec&) { return quiet; });

    const auto passing = link.now["passing"];
    const auto pale = [&](const QString& id) { return passing.isArray() && id != at && !passing.toArray().contains(id); };
    // Moons show once there is room for them, or when one looks at their planet.
    constexpr double least = 30;  // pixels to the outermost moon
    QHash<QString, double> room; // and to the innermost
    QHash<QString, double> reach;
    for (const auto& b : bodies) {
        const double r = sizeOf(b, now.mix) * view.scale;
        room[b.parent] = room.contains(b.parent) ? std::min(room[b.parent], r) : r, reach[b.parent] = std::max(reach.value(b.parent), r);
    }
    struct Shown { const Body* body; Vec place; QPointF at; double depth, size; };
    std::vector<Shown> all;
    for (const auto& b : bodies) {
        if (!b.parent.isEmpty() && index.contains(b.parent) && !bodies[index[b.parent]].parent.isEmpty() && reach[b.parent] < least) continue;
        const auto middle = b.parent.isEmpty() ? Vec{} : placeOf(b.parent, now.mix);
        const double size = sizeOf(b, now.mix);
        const auto place = placeOf(b.id, now.mix);
        if (size > 0) {
            const auto over = b.id == at ? accent : pale(b.id) ? faint : thin;
            // What lies below the plane is fainter.
            // From close up a large orbit needs more pieces, or it shows corners.
            trace(std::clamp(int(size * view.scale * .6), 180, 6000), [&](double t) { return middle + b.path.at(2 * pi * t) * size; }, [&](const Vec& p) { return p[1] < middle[1] ? mixed(over, page, .55) : over; });
            trace(1, [&](double t) { return Vec{place[0], place[1] + t * (middle[1] - place[1]), place[2]}; }, [&](const Vec&) { return faint; });
        }
        const auto spot = view.project(place);
        if (!spot) continue;
        double r = std::clamp(5 * std::pow(b.radius, .4), 4., 22.);
        if (room.contains(b.id) && (b.parent.isEmpty() || reach[b.id] >= least)) r = std::min(r, std::max(3., .45 * room[b.id])); // it leaves room for what shows around it
        if (size > 0) r = std::min(r, std::max(3., .3 * size * view.scale));
        all.push_back({&b, place, *spot, dot(place - view.target, view.toward()), r});
    }
    std::stable_sort(all.begin(), all.end(), [](const Shown& a, const Shown& b) { return a.depth < b.depth; });
    for (const auto& s : all) {
        marker(g, s.at, s.size, s.body->kind, s.body->air, pale(s.body->id), look);
        spots.push_back({s.body->id, {}, s.at, s.size, {}});
    }
    // Names, those nearer to the eye first. One without room is left out.
    std::vector<QRectF> taken;
    std::stable_sort(all.begin(), all.end(), [&](const Shown& a, const Shown& b) { return (a.body->id == at) + (a.body->id == under) != (b.body->id == at) + (b.body->id == under) ? (a.body->id == at) + (a.body->id == under) > (b.body->id == at) + (b.body->id == under) : a.depth > b.depth; });
    for (const auto& s : all) {
        const auto name = s.body->parent.isEmpty() || !s.body->id.startsWith(s.body->parent + ".") ? s.body->id : s.body->id.mid(s.body->parent.size() + 1);
        const double gap = s.size + (s.body->kind == "star" ? 10 : 6);
        // To the right of it, or to the left if somebody else is there.
        QRectF box(s.at.x() + gap, s.at.y() - letter.height() / 2., letter.horizontalAdvance(name), letter.height());
        const auto full = [&] {
            const auto wide = box.adjusted(-2, 0, 2, 0);
            return std::any_of(taken.begin(), taken.end(), [&](const QRectF& t) { return t.intersects(wide); }) || std::any_of(all.begin(), all.end(), [&](const Shown& o) { return o.body != s.body && wide.intersects(QRectF(o.at.x() - o.size, o.at.y() - o.size, 2 * o.size, 2 * o.size)); });
        };
        if (full()) box.moveRight(s.at.x() - gap);
        if (full()) continue;
        taken.push_back(box);
        g.setPen(s.body->id == at || s.body->id == under ? ink : pale(s.body->id) ? faint : thin);
        g.drawText(QPointF(std::round(box.left()), std::round(box.top()) + letter.ascent()), name);
    }

    // Words to click. The ones that hold are underlined, as in the figure.
    const auto write = [&](double x, double y, const QString& text, const QString& id, const QString& word, bool on) {
        const QRectF box(x, y - letter.ascent(), letter.horizontalAdvance(text), letter.height());
        g.fillRect(box.adjusted(-3, -1, 3, 3), page);
        g.setPen(on ? ink : thin), g.drawText(QPointF(x, y), text);
        if (on) g.setPen(accent), g.drawLine(QPointF(x, y + 5), QPointF(x + box.width() - 1, y + 5));
        spots.push_back({id, word, {}, 0, box.adjusted(-6, -5, 6, 7)});
        return box.right();
    };
    QStringList path;
    for (QString id = at; index.contains(id) && path.size() < 8; id = bodies[index[id]].parent) path.prepend(id);
    double x = 24;
    for (const auto& id : path) {
        if (x > 24) g.setPen(faint), g.drawText(QPointF(x, 24), ">"), x += 16;
        x = write(x, 24, id, id, {}, id == at) + 10;
    }
    x = 24;
    const auto& goal = moving.isActive() ? to : now;
    for (const auto& side : sides) {
        const bool on = std::abs(std::remainder(goal.view.yaw - side.yaw, 2 * pi)) < 1e-6 && std::abs(goal.view.pitch - side.pitch) < 1e-6;
        x = write(x, 48, side.name, {}, side.name, on) + 16;
    }
    double right = width() - 24;
    for (const auto& [word, on] : {std::pair{"true scale", goal.mix > .5}, {"even scale", goal.mix < .5}, {"perspective", goal.view.depth > .5}, {"ortho", goal.view.depth < .5}}) {
        right -= letter.horizontalAdvance(word);
        write(right, 24, word, {}, word, on), right -= QString(word) == "even scale" ? 32 : 16;
    }
    g.setPen(thin), g.drawText(QPointF(24, height() - 16), "Made up: where each body stands, and which way its orbit leans and points.");
    // The axes, as they lie in the picture.
    const QPointF corner(width() - 52, height() - 46);
    const std::pair<const char*, Vec> axes[] = {{"x", {1, 0, 0}}, {"y", {0, 1, 0}}, {"z", {0, 0, 1}}};
    for (const auto& [name, axis] : axes) {
        const QPointF tip(26 * dot(axis, view.right()), -26 * dot(axis, view.up()));
        const bool away = dot(axis, view.toward()) < -.02;
        g.setPen(away ? faint : ink), g.drawLine(corner, corner + tip);
        if (std::hypot(tip.x(), tip.y()) > 8) g.drawText(corner + tip * 1.4 + QPointF(-3, 4), name);
    }
    if (!link.tell) return;
    QJsonArray places;
    for (const auto& s : spots) places << (s.box.isNull() ? QJsonObject{{"body", s.id}, {"x", s.middle.x()}, {"y", s.middle.y()}} : QJsonObject{{s.word.isEmpty() ? "path" : "word", s.word.isEmpty() ? s.id : s.word}, {"x", s.box.center().x()}, {"y", s.box.center().y()}});
    const auto text = QJsonDocument(QJsonObject{{"orbits", at}, {"moving", moving.isActive()}, {"yaw", view.yaw}, {"pitch", view.pitch}, {"depth", view.depth}, {"scale", view.scale}, {"true", now.mix}, {"mode", look.mode}, {"places", places}}).toJson(QJsonDocument::Compact);
    if (std::exchange(told, QString::fromUtf8(text)) != QString::fromUtf8(text)) link.tell(told);
}

// A word where there is one, or else the nearest body.
const OrbitsPane::Spot* OrbitsPane::hit(QPointF p) const {
    const Spot* found = nullptr;
    double least = 1e9;
    for (const auto& s : spots) {
        if (!s.box.isNull()) {
            if (s.box.contains(p)) return &s;
            continue;
        }
        const double far = std::hypot(p.x() - s.middle.x(), p.y() - s.middle.y());
        if (far <= std::max(9., s.size + 5) && far <= least) found = &s, least = far;
    }
    return found;
}

void OrbitsPane::mousePressEvent(QMouseEvent* e) {
    if (e->button() == Qt::LeftButton) pressed = last = e->position(), dragging = false;
}
void OrbitsPane::mouseMoveEvent(QMouseEvent* e) {
    if (!pressed) {
        const auto* spot = hit(e->position());
        const auto id = spot && spot->box.isNull() ? spot->id : QString();
        setCursor(spot ? Qt::PointingHandCursor : Qt::ArrowCursor);
        if (std::exchange(under, id) != id) update();
        return;
    }
    const auto far = e->position() - *pressed;
    if (!dragging && std::hypot(far.x(), far.y()) <= 4) return;
    if (!dragging) dragging = true, moving.stop(), setCursor(Qt::ClosedHandCursor);
    const auto by = e->position() - *last;
    last = e->position();
    const auto stood = now.view.target = placeOf(at, now.mix) + now.away;
    if (e->modifiers() & (Qt::ShiftModifier | Qt::ControlModifier)) fitted = false;
    if (e->modifiers() & Qt::ShiftModifier) now.view.slide(by.x(), by.y());
    else if (e->modifiers() & Qt::ControlModifier) now.view.push(by.x(), by.y());
    else now.view.spin(by.x(), by.y());
    now.away = now.away + (now.view.target - stood);
    update();
}
void OrbitsPane::mouseReleaseEvent(QMouseEvent* e) {
    if (e->button() != Qt::LeftButton || !std::exchange(pressed, {})) return;
    setCursor(Qt::ArrowCursor);
    if (std::exchange(dragging, false)) return;
    const auto* spot = hit(e->position());
    if (!spot) return;
    if (!spot->word.isEmpty()) return act(QString(spot->word));
    under = spot->id;
    send(link.now["asks"].toString() == "body" ? under : "at " + under);
}
// Its first click has sent the view there. The body stays in `under`, wherever it is by now.
void OrbitsPane::mouseDoubleClickEvent(QMouseEvent* e) {
    if (e->button() == Qt::LeftButton && !under.isEmpty()) send("go " + under);
}
void OrbitsPane::wheelEvent(QWheelEvent* e) {
    const double notches = e->angleDelta().y() / 120.;
    if (!notches) return e->ignore();
    moving.stop();
    const auto stood = now.view.target = placeOf(at, now.mix) + now.away;
    now.view.zoom(std::pow(1.2, notches), e->position()), fitted = false;
    now.away = now.away + (now.view.target - stood);
    update();
}
void OrbitsPane::leaveEvent(QEvent*) {
    if (!std::exchange(under, {}).isEmpty()) update();
}
void OrbitsPane::resizeEvent(QResizeEvent* e) {
    if (fresh || e->oldSize().height() <= 0) return;
    if (moving.isActive()) now = to, moving.stop();
    if (fitted) now.view.scale = fit(now);
}
void OrbitsPane::contextMenuEvent(QContextMenuEvent* e) {
    QMenu menu(this);
    if (const auto* spot = hit(e->pos()); spot && !spot->id.isEmpty()) link.menu(menu, spot->id), menu.addSeparator();
    if (more) more(menu);
    menu.exec(e->globalPos());
}
