#include "orbits.h"
#include "card.h"
#include <QContextMenuEvent>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QLineF>
#include <QLocale>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>

namespace orbits {
const std::array<Side, 7> sides{{{"front", 0, 0}, {"back", pi, 0}, {"left", -pi / 2, 0}, {"right", pi / 2, 0}, {"top", 0, pi / 2}, {"bottom", 0, -pi / 2}, {"slanted", -pi / 6, pi / 6}}};

Vec View::toward() const { return {std::sin(yaw) * std::cos(pitch), std::sin(pitch), std::cos(yaw) * std::cos(pitch)}; }
Vec View::right() const { return {std::cos(yaw), 0, -std::sin(yaw)}; }
Vec View::up() const { return {-std::sin(pitch) * std::sin(yaw), std::cos(pitch), -std::sin(pitch) * std::cos(yaw)}; }

std::vector<Vec> around(const Vec& axis, double radius, double up, int pieces) {
    const auto u = unit(cross(axis, std::abs(axis[1]) < .9 ? Vec{0, 1, 0} : Vec{1, 0, 0})), v = cross(axis, u);
    std::vector<Vec> all;
    for (int k = 0; k <= pieces; ++k) all.push_back(axis * up + u * (radius * std::cos(2 * pi * k / pieces)) + v * (radius * std::sin(2 * pi * k / pieces)));
    return all;
}

Path pathOf(const QJsonObject& body) {
    Path path;
    path.eccentricity = std::clamp(body["eccentricity"].toObject()["value"].toDouble(), 0., .99);
    const double size = body["orbit"].toObject()["value"].toDouble();
    const auto list = [&](const char* name, Vec& to, double by) {
        const auto v = body[name].toObject()["value"].toArray();
        const Vec read{v[0].toDouble(), v[1].toDouble(), v[2].toDouble()};
        const bool good = v.size() == 3 && length(read) > 0 && by > 0;
        if (good) to = read * by;
        return good;
    };
    const bool lies = list("to-nearest", path.nearest, 1) && list("ahead", path.ahead, 1);
    if (!lies) path.nearest = {1, 0, 0}, path.ahead = {0, 0, -1};
    path.known = list("place", path.body, size > 0 ? 1 / size : 0) && lies;
    if (!path.known) path.body = path.at(0);
    list("axis", path.axis, 1);
    return path;
}

// With perspective the eye looks at a body beside the middle from another side.
View View::from(const Vec& p) const {
    if (depth <= 0) return *this;
    const auto way = toward() * (height / scale / (2 * std::tan(pi / 9)) / depth) - (p - target);
    View one = *this;
    one.yaw = std::atan2(way[0], way[2]), one.pitch = std::asin(way[1] / std::sqrt(dot(way, way)));
    return one;
}

std::optional<QPointF> View::project(const Vec& p) const {
    const auto q = p - target;
    // The eye sees 40 degrees from top to bottom.
    const double far = height / scale / (2 * std::tan(pi / 9)), less = 1 - depth * dot(q, toward()) / far;
    if (less < .05) return {};
    return QPointF(width / 2 + scale * dot(q, right()) / less, (height + above - below) / 2 - scale * dot(q, up()) / less);
}
void View::spin(double x, double y) { yaw = std::remainder(yaw - x * .008, 2 * pi), pitch = std::clamp(pitch + y * .008, -pi / 2, pi / 2); }
void View::zoom(double by, QPointF at) {
    const double x = at.x() - width / 2, y = (height + above - below) / 2 - at.y(), change = 1 / scale - 1 / (scale * by);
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
// What of a line lies in a room, since a painter takes no line of a million pixels.
bool cut(QLineF& line, const QRectF& room) {
    double from = 0, to = 1;
    const auto side = [&](double way, double left) { // left: how far the first point is inside of this side
        if (way == 0) return left >= 0;
        const double t = left / way;
        way > 0 ? to = std::min(to, t) : from = std::max(from, t);
        return from <= to;
    };
    const auto a = line.p1(), way = line.p2() - a;
    if (!side(-way.x(), a.x() - room.left()) || !side(way.x(), room.right() - a.x()) || !side(-way.y(), a.y() - room.top()) || !side(way.y(), room.bottom() - a.y())) return false;
    return line = QLineF(a + way * from, a + way * to), true;
}
void slanted(QPainter& g, double r, int way, int step) {
    for (int c = -int(1.5 * r) / step * step; c <= 1.5 * r; c += step)
        if (const double half = r * r / 2 - c * c / 4.; half > 1) {
            const double h = std::sqrt(half);
            g.drawLine(QPointF(c / 2. - h, way * (c / 2. + h)), QPointF(c / 2. + h, way * (c / 2. - h)));
        }
}
// A band or a ring around an axis, `up` along it from the middle, as the eye sees it.
void circle(QPainter& g, const Vec& axis, const View& eye, double radius, double up, int side) {
    std::optional<QPointF> before;
    bool shown = false;
    for (const auto& p : around(axis, radius, up, std::clamp(int(6 * std::sqrt(radius)), 48, 720))) {
        const QPointF next(dot(p, eye.right()), -dot(p, eye.up()));
        const bool shows = dot(p, eye.toward()) * side >= -1e-6;
        // The piece across the edge belongs to the far half, or a ring has a gap there.
        if (before && (side < 0 ? shows || shown : shows && shown)) g.drawLine(*before, next);
        before = next, shown = shows;
    }
}
void marker(QPainter& g, QPointF at, double r, const QString& kind, bool air, bool pale, const Look& look, const Vec& axis, const View& eye) {
    const bool light = look.mode == "light";
    const auto color = pale ? QColor(look.faint) : colorOf(kind, light);
    g.save();
    g.translate(QPointF(std::round(at.x()), std::round(at.y())));
    g.setPen(color), g.setBrush(mixed(color, QColor(look.page), light ? .16 : .24));
    g.drawEllipse(QPointF(0, 0), r, r);
    g.setBrush(Qt::NoBrush);
    if (r >= 5 && !pale) {
        const int gap = r > 12 ? std::max(6, int(r / 13)) : 4; // no more lines on a large body than on a small one
        if (kind == "rock" || kind == "air") slanted(g, r - 1, 1, gap);
        if (kind == "ice") slanted(g, r - 1, 1, gap + 2), slanted(g, r - 1, -1, gap + 2);
        if (kind == "hull") g.drawEllipse(QPointF(0, 0), r * .6, r * .6), slanted(g, r * .6 - 1, 1, gap);
        if (kind == "giant") // bands, along the equator
            for (const double north : r > 12 ? std::vector{-.72, -.36, 0., .36, .72} : std::vector{-.6, 0., .6}) circle(g, axis, eye, r * std::sqrt(1 - north * north), r * north, 1);
        if (air) g.drawEllipse(QPointF(0, 0), r + 3, r + 3);
        if (kind == "star") {
            for (int v = -int(r) / gap * gap; v < r; v += gap)
                for (int u = -int(r) / gap * gap; u < r; u += gap)
                    if (const int w = u + (v / gap % 2 ? gap / 2 : 0); w * w + v * v <= (r - 3) * (r - 3)) g.drawPoint(w, v);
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
    setFocusPolicy(Qt::ClickFocus);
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
    bodies.clear(), index.clear(), steps.clear(), rings.clear(), belts.clear();
    QHash<QString, std::vector<size_t>> around;
    for (const auto& v : link.now["bodies"].toArray()) {
        const auto o = v.toObject();
        if (o["kind"] == "ring") {
            const auto from = value(o, "inner", 0), to = value(o, "outer", 0);
            if (from > 0 && to > from) rings[o["parent"].toString()].push_back({from / 6371, to / 6371, kindOf(o)});
            continue;
        }
        if (o["kind"] == "belt") {
            const Belt b{o["id"].toString(), o["parent"].toString(), kindOf(o), value(o, "inner", 0) / card::kilometers, value(o, "outer", 0) / card::kilometers, o, {}, {}};
            if (b.from > 0 && b.to > b.from && !o["room"].toObject()["value"].isNull()) belts.push_back(b);
            continue;
        }
        Body b{o["id"].toString(), o["parent"].toString(), kindOf(o), 1, 0, 0, 0, o, {}, false};
        if (b.kind == "none" && o["class"].toObject()["value"].isNull()) continue; // or it has no room
        b.radius = value(o, "radius", 1), b.air = o["air"].toObject()["value"] == "can stay";
        b.truly = b.au = value(o, "orbit", 0);
        if (!b.parent.isEmpty() && b.truly <= 0) continue;
        b.path = pathOf(o);
        if (!b.parent.isEmpty()) around[b.parent].push_back(bodies.size());
        index[b.id] = bodies.size(), bodies.push_back(b);
    }
    // Even: in equal steps, and the moons of a planet inside of its step.
    most = 0;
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
    if (most <= 0) most = 1;
    for (auto& b : bodies) {
        b.truly /= most;
        if (b.even > 0) steps[b.parent].push_back({b.au, b.even});
    }
    for (auto& all : steps) std::sort(all.begin(), all.end());
    std::erase_if(belts, [&](const Belt& b) { return !index.contains(b.parent); });
    for (auto& b : belts) scatter(b);
    if (!index.contains(held) && !beltAt(held)) held.clear();
}

// A sample that follows from the seed of the star and the name of the belt: paths evenly spread between
// its edges, in the logarithm, which are bent and lean as much as the data say of the mean.
void OrbitsPane::scatter(Belt& belt) const {
    std::uint64_t h = 14695981039346656037ull;
    for (const char c : (QString::number(bodies[index[belt.parent]].data["seed"].toVariant().toULongLong()) + "/" + belt.id).toUtf8()) h = (h ^ std::uint8_t(c)) * 1099511628211ull;
    const auto dice = [&] { // splitmix64
        std::uint64_t z = h += 0x9e3779b97f4a7c15ull;
        z = (z ^ z >> 30) * 0xbf58476d1ce4e5b9ull, z = (z ^ z >> 27) * 0x94d049bb133111ebull;
        return double((z ^ z >> 31) >> 11) / 9007199254740992.;
    };
    const auto spread = [&](double mean) { return mean * std::sqrt(4 / pi) * std::sqrt(-std::log(1 - dice())); }; // a Rayleigh curve with this mean
    const double bent = value(belt.data, "eccentricity", .07), leans = value(belt.data, "inclination", 2) * pi / 180;
    for (int k = 0; k < 600; ++k) {
        const double au = belt.from * std::pow(belt.to / belt.from, dice()), node = 2 * pi * dice(), lean = std::min(spread(leans), pi / 2), turn = 2 * pi * dice(), c = std::cos(turn), s = std::sin(turn);
        const Vec rises{std::cos(node), 0, -std::sin(node)}, over{-std::sin(node) * std::cos(lean), std::sin(lean), -std::cos(node) * std::cos(lean)};
        Path path;
        path.eccentricity = std::min(spread(bent), .9), path.nearest = rises * c + over * s, path.ahead = over * c - rises * s;
        const double mean = 2 * pi * dice(); // evenly in time
        double at = mean;
        for (int i = 0; i < 30; ++i) at -= (at - path.eccentricity * std::sin(at) - mean) / (1 - path.eccentricity * std::cos(at));
        belt.dots.push_back({path.at(at), lengthOf(belt.parent, au, 0), lengthOf(belt.parent, au, 1)});
    }
}
const OrbitsPane::Belt* OrbitsPane::beltAt(const QString& id) const {
    const auto found = std::find_if(belts.begin(), belts.end(), [&](const Belt& b) { return b.id == id; });
    return found == belts.end() ? nullptr : &*found;
}

double OrbitsPane::sizeOf(const Body& b, double mix) const { return b.even > 0 && b.truly > 0 ? std::exp((1 - mix) * std::log(b.even) + mix * std::log(b.truly)) : 0; }

Vec OrbitsPane::placeOf(const QString& id, double mix) const {
    Vec p{};
    QString of = id;
    for (int k = 0; k < 8 && index.contains(of); ++k) {
        const auto& b = bodies[index[of]];
        if (b.parent.isEmpty()) break;
        p = p + b.path.body * sizeOf(b, mix), of = b.parent;
    }
    return p;
}

// Between two orbits an even length goes from the one to the other, evenly in
// the logarithm. Further in it shrinks with the distance, further out it goes on.
double OrbitsPane::lengthOf(const QString& parent, double au, double mix) const {
    const auto all = steps.value(parent);
    double even = au / most;
    if (!all.empty()) {
        const auto next = std::find_if(all.begin(), all.end(), [&](const auto& s) { return s.first >= au; });
        if (next == all.begin() || all.size() == 1) even = all[0].second * au / all[0].first;
        else {
            const auto& b = next == all.end() ? all.back() : *next;
            const auto& a = next == all.end() ? all[all.size() - 2] : *(next - 1);
            const double wide = std::log(b.first / a.first);
            even = wide > 0 ? a.second * std::pow(b.second / a.second, std::log(au / a.first) / wide) : b.second;
        }
    }
    return std::exp((1 - mix) * std::log(even) + mix * std::log(au / most));
}

// The main group: the orbits up to the one that holds 80 % of them, and further
// while the next is less than 3 times as far. One body very far out does not count.
namespace {
size_t lastOf(const std::vector<std::pair<double, double>>& sizes) {
    size_t last = size_t(std::ceil(.8 * double(sizes.size()))) - 1;
    while (last + 1 < sizes.size() && sizes[last + 1].first < 3 * sizes[last].first) ++last;
    return last;
}
constexpr double beyond = 1.3; // the room around the orbits, for the signs
} // namespace
std::vector<std::pair<double, double>> OrbitsPane::sizesOf(const QString& id, double mix) const {
    std::vector<std::pair<double, double>> sizes;
    for (const auto& b : bodies)
        if (b.parent == id) sizes.push_back({sizeOf(b, mix), sizeOf(b, mix) * (1 + b.path.eccentricity)});
    for (const auto& b : belts)
        if (b.parent == id) sizes.push_back({lengthOf(id, b.to, mix), lengthOf(id, b.to, mix) * (1 + value(b.data, "eccentricity", .07))});
    std::sort(sizes.begin(), sizes.end());
    return sizes;
}
double OrbitsPane::reachOf(const QString& id, double mix, bool all) const {
    const auto sizes = sizesOf(id, mix);
    if (sizes.empty()) return 0;
    const size_t last = all ? sizes.size() - 1 : lastOf(sizes);
    double reach = 0;
    for (size_t k = 0; k <= last; ++k) reach = std::max(reach, sizes[k].second);
    return reach;
}

// A body has its true size beside the orbits that are closest to it: its own, or the first one around it.
double OrbitsPane::ownSize(const Body& b, double mix) const {
    const double au = b.radius * 6371 / card::kilometers;
    if (steps.contains(b.id)) return lengthOf(b.id, au, mix);
    return b.au > 0 ? sizeOf(b, mix) * au / b.au : au / most;
}

// A fifth beyond the main group, but nearer to it than to a body that is very far out.
double OrbitsPane::postsAt(const QString& id, double mix) const {
    const auto sizes = sizesOf(id, mix);
    if (sizes.empty()) return 0;
    const auto last = lastOf(sizes);
    const double at = 1.2 * reachOf(id, mix, false);
    return last + 1 < sizes.size() ? std::min(at, std::sqrt(sizes[last].first * sizes[last + 1].first)) : at;
}

double OrbitsPane::scaleFor(double reach, double pitch, bool ball) const {
    // Orbits lie almost in one plane, so from the side they are not high.
    const double high = ball ? 1 : std::max(.3, std::abs(std::sin(pitch)));
    return .5 * std::max(100., std::min(width() - 40., (height() - strip() - foot() - 12 * letters::unit(look.small, look.scale)) / high)) / (reach > 0 ? reach : 1);
}
double OrbitsPane::fit(const State& s, const QString& id, Step step) const {
    if (step == Alone && index.contains(id)) {
        const auto& b = bodies[index[id]];
        double wide = 1.15;
        for (const auto& one : rings.value(id)) wide = std::max(wide, one.to < 4 * b.radius ? 1.1 * one.to / b.radius : 0);
        return std::max(scaleFor(wide * ownSize(b, s.mix), s.view.pitch, true), extents(s));
    }
    if (const auto* belt = beltAt(cloud); step == Cloud && belt) return std::max(scaleFor(beyond * lengthOf(id, belt->to, s.mix), s.view.pitch), extents(s));
    double reach = beyond * reachOf(id, s.mix, step == All);
    if (reach <= 0 && index.contains(id)) reach = .55 * sizeOf(bodies[index[id]], s.mix); // nothing circles it, so its neighborhood
    return std::max(scaleFor(reach, s.view.pitch), extents(s));
}
double OrbitsPane::extents(const State& s) const {
    for (const auto& b : bodies)
        if (b.parent.isEmpty()) return scaleFor(beyond * reachOf(b.id, s.mix, true), s.view.pitch);
    return 100;
}

void OrbitsPane::follow() {
    if (!seen || !link.now.contains("bodies")) return;
    read();
    const auto next = link.now["at"].toString();
    if (std::exchange(fresh, false)) {
        moving.stop();
        at = stand = next, now.away = {}, shows = Main;
        if (const auto* belt = beltAt(next)) stand = belt->parent, cloud = next, shows = Cloud;
        now.view.scale = fit(now, stand, shows), fitted = true;
        return update();
    }
    if (!index.contains(stand)) stand = beltAt(next) ? beltAt(next)->parent : next;
    if (std::exchange(at, next) == next) return update();
    visit(at);
}

// The view goes to a body, and shows so much of it. At a belt it is the star that stands in the middle.
void OrbitsPane::visit(const QString& to_, Step step) {
    const auto* belt = beltAt(to_);
    const auto id = belt ? belt->parent : to_;
    if (belt) cloud = to_, step = Cloud;
    // The same place, told from the body where the view will stand.
    const auto was = placeOf(stand, now.mix) + now.away;
    auto there = moving.isActive() ? to : now;
    stand = id, now.away = was - placeOf(stand, now.mix);
    there.away = {}, there.view.scale = fit(there, stand, shows = step), fitted = true;
    // Short, and a little longer for a long way.
    glide(there, int(std::clamp(450 + 60 * std::abs(std::log(there.view.scale / now.view.scale)), 500., 1100.)));
}

QString OrbitsPane::inView(const Spot* spot) const {
    if (spot && spot->box.isNull()) return spot->id;
    if (fitted) return stand;
    QString found = stand;
    double least = std::hypot(width(), height()) / 4;
    for (const auto& s : spots)
        if (const double far = std::hypot(s.middle.x() - width() / 2., s.middle.y() - (height() + strip() - foot()) / 2.); s.box.isNull() && far < least) found = s.id, least = far;
    return found;
}

// One step further out from a body: itself, then what circles it, then what
// circles its parent, and so on. It asks for parents only, and not what they are.
void OrbitsPane::stepOut(const QString& body) {
    const auto& goal = moving.isActive() ? to : now;
    QString last;
    for (QString id = beltAt(body) ? beltAt(body)->parent : body; index.contains(id); last = id, id = bodies[index[id]].parent)
        for (const auto step : {Alone, Main, All})
            if ((step == Alone ? id == body && index.contains(body) : steps.contains(id)) && fit(goal, id, step) < .97 * goal.view.scale) return visit(id, step);
    if (!last.isEmpty()) visit(last, All); // there is nothing beyond, but it may have been moved
}

void OrbitsPane::glide(const State& there, int milliseconds) {
    from = now, to = there, lasts = milliseconds;
    to.view.yaw = from.view.yaw + std::remainder(to.view.yaw - from.view.yaw, 2 * pi); // the short way around
    clock.start(), moving.start();
    under.clear(); // it moves away from the pointer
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
    if (fitted) there.view.scale = fit(there, stand, shows);
    glide(there, 300);
}

// From the moons of a planet toward the star, and from a star toward others.
std::vector<OrbitsPane::Sign> OrbitsPane::signsOf(const QString& id) const {
    if (!index.contains(id)) return {};
    const auto& b = bodies[index[id]];
    if (!b.parent.isEmpty()) return {{b.parent, card::distance(b.au * length(b.path.body)), index.contains(b.parent) ? bodies[index[b.parent]].kind : "none", b.path.body * -1, false}};
    std::vector<Sign> all;
    for (const auto& v : link.now["signs"].toArray()) {
        const auto o = v.toObject();
        const auto to = o["toward"].toArray();
        const double years = o["distance"].toDouble() * 3.26156, ten = years >= 100 ? std::pow(10, std::floor(std::log10(years)) - 1) : .1; // light years, to two digits
        all.push_back({o["name"].toString(), QLocale(QLocale::English, QLocale::UnitedStates).toString(std::round(years / ten) * ten, 'f', years >= 100 ? 0 : 1) + " light years", o["kind"].toString(), {to[0].toDouble(), to[1].toDouble(), to[2].toDouble()}, true});
    }
    return all;
}

// They stand around the orbits, like the marks of a compass, and point where they lead, up or down
// too. One that would cover something, as from the side, moves away from it. Without room it is left out.
QJsonArray OrbitsPane::drawSigns(QPainter& g, const std::vector<Sign>& signs, std::vector<QRectF>& taken) const {
    const bool light = look.mode == "light";
    const QFontMetrics letter(g.font());
    const auto& view = now.view;
    const double big = letters::unit(look.small, look.scale), step = letter.height() / 2.;
    const double out = std::exp((1 - now.mix) * std::log(std::max(1e-12, postsAt(stand, 0))) + now.mix * std::log(std::max(1e-12, postsAt(stand, 1)))); // the main group may be another one in the other scale
    const auto here = placeOf(stand, now.mix);
    const auto middle = view.project(here);
    const QRectF room(8, strip() + 4, width() - 16, height() - strip() - foot() - 12);
    QJsonArray posts;
    if (!middle) return posts;
    std::vector<QPointF> lines; // the orbits, which a sign rather leaves whole
    for (const auto& b : bodies)
        for (int k = 0; b.parent == stand && k < 240; ++k)
            if (const auto p = view.project(here + b.path.at(k * pi / 120) * sizeOf(b, now.mix)); p && room.contains(*p)) lines.push_back(*p);
    for (const auto& b : belts)
        if (b.parent == stand) lines.insert(lines.end(), b.drawn.begin(), b.drawn.end());
    for (const auto& s : signs) {
        const double flat = std::hypot(s.way[0], s.way[2]);
        const Vec foot = here + (flat > 1e-9 ? Vec{s.way[0] / flat, 0, s.way[2] / flat} : Vec{1, 0, 0}) * out;
        auto spot = view.project(foot);
        if (!spot) continue;
        // A little outside of the picture, as after a turn, it waits at the edge. From close up there are none.
        QLineF inside(*middle, *spot);
        if (!room.contains(*middle) || !cut(inside, room.adjusted(6 * big, 6 * big, -6 * big, -6 * big)) || inside.length() < .5 * QLineF(*middle, *spot).length()) continue;
        spot = inside.p2();
        // The arrow, long or short as it lies to the viewer, but always as if at the middle: perspective would stretch it.
        const auto way = unit(s.way);
        const QPointF along(dot(way, view.right()) * 26 * big, -dot(way, view.up()) * 26 * big), off = *spot - *middle;
        const double far = std::hypot(off.x(), off.y()), shown = std::hypot(along.x(), along.y());
        const QPointF outward = far > 1 ? off / far : QPointF(0, -1), one = shown > 0 ? along / shown : QPointF(), aside(-one.y(), one.x());
        const bool straight = shown < 7 * big; // toward the viewer or away
        const double wide = std::max(letter.horizontalAdvance(s.name), letter.horizontalAdvance(s.far)), high = 2 * letter.height();
        const auto clear = [&](const QRectF& box) { return room.contains(box) && std::none_of(taken.begin(), taken.end(), [&](const QRectF& t) { return t.intersects(box); }); };
        const auto whole = [&](const QRectF& box) { return std::none_of(lines.begin(), lines.end(), [&](QPointF p) { return box.contains(p); }); };
        // It does not move in among the orbits, by the distance in their plane. At the edge an arrow needs some room.
        const double steep = std::max(.05, std::abs(std::sin(view.pitch)));
        const bool edge = QLineF(*middle, *view.project(foot)).length() > far + 1;
        const auto inward = [&](QPointF p) {
            const QPointF to = p - *middle;
            return edge ? std::hypot(to.x(), to.y()) < far - 36 * big : std::hypot(to.x(), to.y() / steep) < .9 * std::hypot(off.x(), off.y() / steep);
        };
        const auto place = [&](QPointF foot_, bool strict) {
            const QRectF arrow = (straight ? QRectF(foot_ - QPointF(5, 5) * big, foot_ + QPointF(5, 5) * big) : QRectF(foot_, foot_ + along).normalized().adjusted(-4 * big, -4 * big, 4 * big, 4 * big));
            if (inward(foot_) || !clear(arrow) || (strict && !whole(arrow))) return false;
            // The board stands beside the arrow: on the side that leads away from the orbits, or on another one.
            const QRectF right(arrow.right() + 4 * big, arrow.center().y() - high / 2, wide, high), left(arrow.left() - 4 * big - wide, right.top(), wide, high);
            const QRectF below(arrow.center().x() - wide / 2, arrow.bottom() + 2 * big, wide, high), above(below.left(), arrow.top() - 2 * big - high, wide, high);
            const bool toRight = outward.x() >= 0, down = outward.y() >= 0, beside = std::abs(outward.x()) > .3;
            const QRectF first = beside ? (toRight ? right : left) : down ? below : above, second = beside ? (down ? below : above) : toRight ? right : left;
            for (const auto& box : {first, second, beside ? (down ? above : below) : (toRight ? left : right), beside ? (toRight ? left : right) : (down ? above : below)}) {
                if (!clear(box.adjusted(-4, 0, 4, 0)) || (strict && !whole(box))) continue;
                g.setPen(s.kind == "galaxy" ? QColor(look.ink) : colorOf(s.kind, light)), g.setBrush(Qt::NoBrush);
                if (straight) { // as physics draws it: the point of the arrow, or its feathers
                    g.drawEllipse(foot_, 4 * big, 4 * big);
                    const double c = 4 * big * std::sqrt(.5);
                    if (dot(way, view.toward()) > 0) g.drawEllipse(foot_, .5 * big, .5 * big);
                    else g.drawLine(foot_ - QPointF(c, c), foot_ + QPointF(c, c)), g.drawLine(foot_ - QPointF(c, -c), foot_ + QPointF(c, -c));
                } else {
                    const auto tip = foot_ + along;
                    g.drawEllipse(foot_, 1.5 * big, 1.5 * big), g.drawLine(foot_, tip), g.drawLine(tip, tip - one * 6 * big + aside * 3.5 * big), g.drawLine(tip, tip - one * 6 * big - aside * 3.5 * big);
                }
                g.fillRect(box.adjusted(-2, 0, 2, 0), QColor(look.page)), g.setPen(QColor(look.thin));
                for (const bool under_ : {false, true}) { // against the arrow
                    const auto& text = under_ ? s.far : s.name;
                    const double w = letter.horizontalAdvance(text), x = box == left ? box.right() - w : box == right ? box.left() : box.center().x() - w / 2;
                    g.drawText(QPointF(std::round(x), std::round(box.top()) + letter.ascent() + under_ * letter.height()), text);
                }
                taken.push_back(arrow), taken.push_back(box.adjusted(-4, 0, 4, 0));
                const auto four = [](const QRectF& r) { return QJsonArray{r.x(), r.y(), r.width(), r.height()}; };
                posts << QJsonObject{{"name", s.name}, {"far", s.far}, {"foot", QJsonArray{spot->x(), spot->y()}}, {"way", QJsonArray{along.x(), along.y()}}, {"arrow", four(arrow)}, {"board", four(box)}};
                return true;
            }
            return false;
        };
        // Where it belongs, and else as near to that as there is room. Far from it, it would mislead.
        bool stands = false;
        for (const bool strict : {true, false})
            for (int k = 0; k * step < (strict ? 50 : 90) * big && !stands; ++k)
                for (const auto& by : {outward, QPointF(0, -1), QPointF(0, 1), QPointF(-1, 0), QPointF(1, 0)})
                    if ((stands = place(*spot + by * (k * step), strict))) break;
    }
    return posts;
}

void OrbitsPane::paintEvent(QPaintEvent*) {
    QPainter g(this);
    const bool light = look.mode == "light";
    const QColor page(look.page), ink(look.ink), thin(look.thin), faint(look.faint), accent(awake ? look.accent : look.thin), quiet = mixed(faint, page, .5);
    g.fillRect(rect(), page);
    g.setRenderHint(QPainter::Antialiasing, light); // the dark figure is made of whole pixels
    g.setFont(letters::font(look.small, look.scale));
    const QFontMetrics letter(g.font());
    const double big = letters::unit(look.small, look.scale);
    spots.clear();
    auto& view = now.view;
    view.width = width(), view.height = height(), view.above = strip(), view.below = foot(), view.target = placeOf(stand, now.mix) + now.away;

    // A line in space, broken where it goes behind the eye.
    const auto trace = [&](int pieces, const std::function<Vec(double)>& where, const std::function<QColor(const Vec&)>& color, bool dashed = false) {
        std::optional<QPointF> before;
        for (int k = 0; k <= pieces; ++k) {
            const auto p = where(double(k) / pieces);
            const auto next = view.project(p);
            const QRectF room = QRectF(rect()).adjusted(-4e3, -4e3, 4e3, 4e3);
            const auto bare = before && next ? QRectF(*before, *next).normalized().adjusted(0, 0, 1, 1) : QRectF();
            if (before && next && !(dashed && k % 2) && bare.intersects(rect()) && room.contains(*before) && room.contains(*next)) g.setPen(color(p)), g.drawLine(*before, *next);
            before = next;
        }
    };

    // An orbit, of so many pixels. From close up it is a long way, of which little shows, so it is cut
    // into pieces where it shows, until each is as good as straight.
    const auto curve = [&](double pixels, const std::function<Vec(double)>& where, const std::function<QColor(const Vec&)>& color) {
        const QRectF room = QRectF(rect()).adjusted(-20, -20, 20, 20);
        const std::function<void(double, double, const Vec&, const Vec&, int)> piece = [&](double t0, double t1, const Vec& p0, const Vec& p1, int deep) {
            const auto a = view.project(p0), b = view.project(p1);
            const double turn = 2 * pi * (t1 - t0), bent = pixels * turn * turn / 8 * (view.depth > 0 ? 3 : 1);
            if (a && b) {
                if (!QRectF(*a, *b).normalized().adjusted(-bent - 1, -bent - 1, bent + 1, bent + 1).intersects(room)) return;
                if (bent < .15 || deep > 40) {
                    auto line = QLineF(*a, *b);
                    if (cut(line, room)) g.setPen(color(p1)), g.drawLine(line);
                    return;
                }
            } else if (deep > 8) return; // behind the eye
            const double t = (t0 + t1) / 2;
            const auto p = where(t);
            piece(t0, t, p0, p, deep + 1), piece(t, t1, p, p1, deep + 1);
        };
        for (int k = 0; k < 90; ++k) piece(k / 90., (k + 1) / 90., where(k / 90.), where((k + 1) / 90.), 0);
    };

    // The plane of reference of what one looks at, in steps of 1, 2 or 5.
    const auto scope = index.contains(stand) ? bodies[index[stand]] : Body{};
    const bool center = std::any_of(bodies.begin(), bodies.end(), [&](const Body& b) { return b.parent == stand; });
    const double level = placeOf(center ? stand : scope.parent, now.mix)[1];
    // Its cells are round in au, or in km around a planet, as long as the scale is the true one.
    const bool planet = center ? !scope.parent.isEmpty() : index.contains(scope.parent) && !bodies[index[scope.parent]].parent.isEmpty();
    const double unit = planet ? 1 / (most * card::kilometers) : 1 / most; // a length of one km or au
    const double rough = 1.2 * std::max(width(), height()) / view.scale / 12 / unit, ten = std::pow(10, std::floor(std::log10(rough)));
    const double real = ten * (rough / ten < 2 ? 2 : rough / ten < 5 ? 5 : 10), cell = real * unit;
    const QString around = center ? stand : scope.parent;
    const double x0 = std::round(view.target[0] / cell) * cell, z0 = std::round(view.target[2] / cell) * cell;
    for (int k = -20; k <= 20; ++k)
        for (const bool along : {true, false})
            trace(40, [&](double t) { const double s = (2 * t - 1) * 20 * cell; return along ? Vec{x0 + s, level, z0 + k * cell} : Vec{x0 + k * cell, level, z0 + s}; }, [&](const Vec&) { return now.mix > .99 ? quiet : mixed(faint, page, .3); });
    // In the even scale distances are bent, so rings say how far it is.
    struct Label { QPointF at; QString text; };
    std::vector<Label> labels;
    QJsonObject marked;
    if (const auto all = steps.value(around); now.mix < .99 && !all.empty()) {
        const double one = planet ? 1 / card::kilometers : 1, from = .6 * all.front().first / one, up = 1.25 * all.back().first / one;
        std::vector<double> marks;
        for (const bool fine : {false, true}) {
            if (marks.size() > 2) break;
            marks.clear();
            for (double d = std::pow(10, std::floor(std::log10(from))); d <= up; d *= 10)
                for (const double by : {1., 2., 5.})
                    if ((fine || by == 1) && d * by >= from && d * by <= up) marks.push_back(d * by);
        }
        const auto middle = placeOf(around, now.mix);
        for (const double d : marks) {
            const double r = lengthOf(around, d * one, now.mix);
            trace(std::clamp(int(r * view.scale * .5), 180, 4000), [&](double t) { return middle + Vec{r * std::cos(2 * pi * t), 0, r * std::sin(2 * pi * t)}; }, [&](const Vec&) { return mixed(thin, page, .6 * (1 - now.mix)); }, true);
            // Its name stands where the ring is near to the viewer, to the right.
            const Vec side = view.right() * .8 + Vec{std::sin(view.yaw), 0, std::cos(view.yaw)} * .6;
            if (const auto spot = view.project(middle + side * r); spot && std::abs(std::sin(view.pitch)) > .15) labels.push_back({*spot, card::rounded(d) + (planet ? " km" : " au")});
            marked[card::rounded(d)] = r;
        }
    }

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
    // A belt is a cloud of dots, a sample of its bodies, behind all else.
    QJsonArray clouds;
    for (auto& b : belts) {
        const auto middle = placeOf(b.parent, now.mix);
        const bool chosen = b.id == at || b.id == under || b.id == held;
        const auto strong = pale(b.id) ? faint : chosen ? colorOf(b.kind, light) : mixed(colorOf(b.kind, light), page, .9), weak = mixed(strong, page, .6);
        const double wide = std::round(big * std::clamp(std::min(double(width()), 1.6 * height()) / 1000, 1.5, 2.5)); // with the letters and with the pane, or they vanish on a large screen
        double least = 1e9, most_ = 0;
        b.drawn.clear();
        for (const auto& d : b.dots) {
            const auto off = d.way * std::exp((1 - now.mix) * std::log(d.even) + now.mix * std::log(d.truly));
            least = std::min(least, length(off)), most_ = std::max(most_, length(off));
            const auto spot = view.project(middle + off);
            if (!spot || !rect().contains(spot->toPoint())) continue;
            b.drawn.push_back(*spot), g.fillRect(QRectF(std::round(spot->x()), std::round(spot->y()), wide, wide), off[1] < 0 ? weak : strong);
        }
        // Its name stands where it is near to the viewer, to the left, away from the names of the rings.
        const Vec side = view.right() * -.8 + Vec{std::sin(view.yaw), 0, std::cos(view.yaw)} * .6;
        if (const auto spot = view.project(middle + side * lengthOf(b.parent, std::sqrt(b.from * b.to), now.mix))) {
            if (b.drawn.size() > 20) labels.push_back({*spot, b.id});
            spots.push_back({b.id, {}, {}, *spot, 0, {}});
        }
        if (link.tell) clouds << QJsonObject{{"belt", b.id}, {"dots", int(b.drawn.size())}, {"from", least}, {"to", most_}, {"first", b.drawn.empty() ? QJsonArray() : QJsonArray{b.drawn[0].x(), b.drawn[0].y()}}};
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
            curve(size * view.scale, [&](double t) { return middle + b.path.at(2 * pi * t) * size; }, [&](const Vec& p) { return p[1] < middle[1] ? mixed(over, page, .55) : over; });
            trace(1, [&](double t) { return Vec{place[0], place[1] + t * (middle[1] - place[1]), place[2]}; }, [&](const Vec&) { return faint; });
        }
        const auto spot = view.project(place);
        if (!spot) continue;
        double r = std::clamp(5 * std::pow(b.radius, .4), 4., 22.);
        if (room.contains(b.id) && (b.parent.isEmpty() || reach[b.id] >= least)) r = std::min(r, std::max(3., .45 * room[b.id])); // it leaves room for what shows around it
        if (size > 0) r = std::min(r, std::max(3., .3 * size * view.scale));
        r = std::max(r, ownSize(b, now.mix) * view.scale); // a sign for it, until it is large enough itself
        all.push_back({&b, place, *spot, dot(place - view.target, view.toward()), r});
    }
    std::stable_sort(all.begin(), all.end(), [](const Shown& a, const Shown& b) { return a.depth < b.depth; });
    // The one below the pointer comes to the front, so that another cannot hide it.
    std::stable_partition(all.begin(), all.end(), [&](const Shown& s) { return s.body->id != under && s.body->id != held && s.body->id != stand; });
    for (const auto& s : all) {
        spots.push_back({s.body->id, {}, {}, s.at, s.size, {}});
        if (!QRectF(rect()).intersects(QRectF(s.at.x() - 5 * s.size, s.at.y() - 5 * s.size, 10 * s.size, 10 * s.size))) continue;
        // A ring lies above the equator: half of it behind the body, and half before it.
        const auto axis = s.body->path.axis;
        const auto ring = [&](int side) {
            for (const auto& one : rings.value(s.body->id)) {
                g.save(), g.translate(QPointF(std::round(s.at.x()), std::round(s.at.y())));
                g.setPen(pale(s.body->id) ? faint : colorOf(one.kind, light));
                if (one.to < 4 * s.body->radius) // one that reaches further is not drawn, as in the figure
                    for (const double edge : {one.from, one.to}) circle(g, axis, view.from(s.place), s.size * edge / s.body->radius, 0, side);
                g.restore();
            }
        };
        ring(-1);
        marker(g, s.at, s.size, s.body->kind, s.body->air, pale(s.body->id), look, axis, view.from(s.place));
        ring(1);
    }
    // Names, those nearer to the eye first. One without room is left out.
    std::vector<QRectF> taken;
    QJsonArray names; // where they are, for the test
    std::stable_sort(all.begin(), all.end(), [&](const Shown& a, const Shown& b) { return (a.body->id == at) + (a.body->id == under) != (b.body->id == at) + (b.body->id == under) ? (a.body->id == at) + (a.body->id == under) > (b.body->id == at) + (b.body->id == under) : a.depth > b.depth; });
    for (const auto& s : all) {
        const auto name = s.body->parent.isEmpty() || !s.body->id.startsWith(s.body->parent + ".") ? s.body->id : s.body->id.mid(s.body->parent.size() + 1);
        if (s.body->id == held || (held.isEmpty() && s.body->id == under)) continue; // its card says it
        double gap = s.size + (s.body->kind == "star" ? 10 : 6);
        for (const auto& one : rings.value(s.body->id)) // the name stands beside the ring, as far as that reaches to the side
            if (one.to < 4 * s.body->radius)
                for (const auto& p : orbits::around(s.body->path.axis, s.size * one.to / s.body->radius, 0)) gap = std::max(gap, dot(p, view.right()) + 5);
        // To the right of it, or to another side if somebody is there. In a crowd it is left out, and the pointer says it.
        QRectF box(s.at.x() + gap, s.at.y() - letter.height() / 2., letter.horizontalAdvance(name), letter.height());
        const auto full = [&] {
            const auto wide = box.adjusted(-2, 0, 2, 0);
            return std::any_of(taken.begin(), taken.end(), [&](const QRectF& t) { return t.intersects(wide); }) || std::any_of(all.begin(), all.end(), [&](const Shown& o) { return o.body != s.body && wide.intersects(QRectF(o.at.x() - o.size, o.at.y() - o.size, 2 * o.size, 2 * o.size)); });
        };
        if (full()) box.moveRight(s.at.x() - gap);
        if (full()) box.moveCenter(s.at - QPointF(0, gap + letter.height() / 2.));
        if (full()) box.moveCenter(s.at + QPointF(0, gap + letter.height() / 2.));
        if (full()) continue;
        taken.push_back(box);
        if (link.tell) names << QJsonArray{box.x(), box.y(), box.width(), box.height()};
        g.setPen(s.body->id == at || s.body->id == under ? ink : pale(s.body->id) ? faint : thin);
        g.drawText(QPointF(std::round(box.left()), std::round(box.top()) + letter.ascent()), name);
    }

    for (const auto& l : labels) {
        const QRectF box(l.at.x() - letter.horizontalAdvance(l.text) / 2., l.at.y() - letter.height() / 2., letter.horizontalAdvance(l.text), letter.height());
        if (std::any_of(taken.begin(), taken.end(), [&](const QRectF& t) { return t.intersects(box); })) continue;
        taken.push_back(box), g.fillRect(box.adjusted(-2, 0, 2, 0), page);
        if (link.tell) names << QJsonArray{box.x(), box.y(), box.width(), box.height()};
        g.setPen(mixed(thin, page, .8)), g.drawText(QPointF(std::round(box.left()), std::round(box.top()) + letter.ascent()), l.text);
    }
    // Words to click, on a strip of their own, so that no orbit runs through them.
    // The ones that hold are underlined, as in the figure.
    g.fillRect(QRect(0, 0, width(), strip()), page);
    const auto write = [&](double x, double y, const QString& text, const QString& id, const QString& word, bool on) {
        const QRectF box(x, y - letter.ascent(), letter.horizontalAdvance(text), letter.height());
        g.fillRect(box.adjusted(-3, -1, 3, 3), page);
        g.setPen(on ? ink : thin), g.drawText(QPointF(x, y), text);
        if (on) g.setPen(accent), g.drawLine(QPointF(x, y + 3 + std::round(2 * big)), QPointF(x + box.width() - 1, y + 3 + std::round(2 * big)));
        spots.push_back({id, word, {}, {}, 0, box.adjusted(-6, -5, 6, 7)});
        return box.right();
    };
    QStringList path;
    if (beltAt(at)) path << at;
    for (QString id = beltAt(at) ? beltAt(at)->parent : at; index.contains(id) && path.size() < 8; id = bodies[index[id]].parent) path.prepend(id);
    double x = 24;
    for (const auto& id : path) {
        if (x > 24) g.setPen(faint), g.drawText(QPointF(x, 7 + std::round(17 * big)), ">"), x += std::round(16 * big);
        x = write(x, 7 + std::round(17 * big), id, id, {}, id == at) + std::round(10 * big);
    }
    x = 24;
    const auto& goal = moving.isActive() ? to : now;
    for (const auto& side : sides) {
        const bool on = std::abs(std::remainder(goal.view.yaw - side.yaw, 2 * pi)) < 1e-6 && std::abs(goal.view.pitch - side.pitch) < 1e-6;
        x = write(x, 7 + std::round(41 * big), side.name, {}, side.name, on) + std::round(16 * big);
    }
    double right = width() - 24;
    for (const auto& [word, on] : {std::pair{"true scale", goal.mix > .5}, {"even scale", goal.mix < .5}, {"perspective", goal.view.depth > .5}, {"ortho", goal.view.depth < .5}}) {
        right -= letter.horizontalAdvance(word);
        write(right, 7 + std::round(17 * big), word, {}, word, on), right -= (QString(word) == "even scale" ? 32 : 16) * big;
    }
    const auto signs = signsOf(stand);
    const bool stars = std::any_of(signs.begin(), signs.end(), [](const Sign& s) { return s.made; });
    const bool known = std::all_of(bodies.begin(), bodies.end(), [](const Body& b) { return b.parent.isEmpty() || b.path.known; });
    const QString lie = "where bodies stand, which way orbits and axes lean.", made = !known ? "Not known: " + lie : QString("Made up: ") + (stars ? "the stars around, " : "") + lie;
    g.setPen(thin), g.drawText(QPointF(24, height() - 16), made);
    const auto measure = now.mix > .99 ? "cell " + card::rounded(real) + (planet ? " km" : " au") : QString();
    const double from_ = width() - 20 - 90. * big - letter.horizontalAdvance(measure);
    const QPointF cell_(from_, height() - 16 - (from_ < 44 + letter.horizontalAdvance(made) ? std::round(17 * big) : 0));
    g.drawText(cell_, measure);
    // The axes, as they lie in the picture.
    const QPointF corner(std::round(width() - 12 - 40 * big), std::round(height() - 6 - 40 * big));
    const std::pair<const char*, Vec> axes[] = {{"x", {1, 0, 0}}, {"y", {0, 1, 0}}, {"z", {0, 0, 1}}};
    for (const auto& [name, axis] : axes) {
        const QPointF tip(26 * dot(axis, view.right()), -26 * dot(axis, view.up()));
        const bool away = dot(axis, view.toward()) < -.02;
        g.setPen(away ? faint : ink), g.drawLine(corner, corner + tip);
        if (std::hypot(tip.x(), tip.y()) > 8) g.drawText(corner + tip * 1.4 + QPointF(-3, 4), name);
    }
    // The signs come last and keep clear of all that is there. A ring counts as far as it reaches.
    for (const auto& s : all) {
        double r = s.size;
        for (const auto& one : rings.value(s.body->id))
            if (one.to < 4 * s.body->radius) r = std::max(r, s.size * one.to / s.body->radius);
        taken.push_back(QRectF(s.at.x() - r, s.at.y() - r, 2 * r, 2 * r));
    }
    taken.push_back(QRectF(corner.x() - 40 * big, corner.y() - 40 * big, 80 * big, 80 * big));
    taken.push_back(QRectF(cell_.x(), cell_.y() - letter.height(), letter.horizontalAdvance(measure), letter.height()));
    const auto posts = center ? drawSigns(g, signs, taken) : QJsonArray();
    // The reticle closes around the body below the pointer, and its card stands beside it.
    for (const auto& s : all) {
        const bool stays = s.body->id == held;
        if (s.body->id != under && !stays) continue;
        const double part = stays && s.body->id != under ? 1 : std::min(1., double(closing.elapsed()) / 130), r = std::max(9., s.size + 5) + 14 * (1 - part) * (1 - part);
        g.setPen(accent);
        for (const double x_ : {-1., 1.})
            for (const double y_ : {-1., 1.}) {
                const QPointF corner_(std::round(s.at.x() + x_ * r), std::round(s.at.y() + y_ * r));
                g.drawLine(corner_, corner_ - QPointF(x_ * 5, 0)), g.drawLine(corner_, corner_ - QPointF(0, y_ * 5));
            }
        if (part < 1) QTimer::singleShot(16, this, [this] { update(); });
        if (!stays && !held.isEmpty()) continue;
        const auto drawn = card::draw(g, look, accent, s.body->data, s.at, r, QRectF(8, strip() + 2, width() - 16, height() - strip() - 30), stays ? card::waysOf(link, s.body->id) : std::vector<card::Way>());
        if (!stays) continue;
        spots.push_back({{}, {}, {}, {}, 0, drawn.box}); // nobody clicks through it
        for (const auto& way : drawn.ways) spots.push_back({{}, way.name, way.line, {}, 0, way.box});
    }
    for (const auto& b : belts) {
        const auto spot = std::find_if(spots.begin(), spots.end(), [&](const Spot& s) { return s.id == b.id && s.box.isNull(); });
        const bool stays = b.id == held;
        if (spot == spots.end() || (b.id != under && !stays) || (!stays && !held.isEmpty())) continue;
        const auto drawn = card::draw(g, look, accent, b.data, spot->middle, 9, QRectF(8, strip() + 2, width() - 16, height() - strip() - 30), stays ? std::vector<card::Way>{{"near", "at " + b.id, {}}} : std::vector<card::Way>());
        if (!stays) continue;
        spots.push_back({{}, {}, {}, {}, 0, drawn.box});
        for (const auto& way : drawn.ways) spots.push_back({{}, way.name, way.line, {}, 0, way.box});
        break;
    }
    if (!link.tell) return;
    QJsonArray places;
    for (const auto& s : spots) places << (s.box.isNull() ? QJsonObject{{"body", s.id}, {"size", s.size}, {"x", s.middle.x()}, {"y", s.middle.y()}} : QJsonObject{{s.word.isEmpty() ? "path" : "word", s.word.isEmpty() ? s.id : s.word}, {"x", s.box.center().x()}, {"y", s.box.center().y()}});
    const auto text = QJsonDocument(QJsonObject{{"orbits", at}, {"stands", stand}, {"moving", moving.isActive()}, {"yaw", view.yaw}, {"pitch", view.pitch}, {"depth", view.depth}, {"scale", view.scale}, {"true", now.mix}, {"mode", look.mode}, {"held", held}, {"under", under}, {"rings", marked}, {"cell", measure}, {"extents", extents(now)}, {"posts", posts}, {"belts", clouds}, {"names", names}, {"places", places}}).toJson(QJsonDocument::Compact);
    if (std::exchange(told, QString::fromUtf8(text)) != QString::fromUtf8(text)) link.tell(told);
}

// A word where there is one, the last one drawn first. Or else the nearest body.
const OrbitsPane::Spot* OrbitsPane::hit(QPointF p) const {
    for (auto s = spots.rbegin(); s != spots.rend(); ++s)
        if (!s->box.isNull() && s->box.contains(p)) return &*s;
    const Spot* found = nullptr;
    double least = 1e9;
    for (const auto& s : spots) {
        const double far = std::hypot(p.x() - s.middle.x(), p.y() - s.middle.y());
        if (s.box.isNull() && s.middle.y() > strip() && far <= std::max(16., s.size + 10) && far <= least) found = &s, least = far;
    }
    // Or a dot of a belt.
    for (const auto& b : belts)
        if (!found && p.y() > strip() && std::any_of(b.drawn.begin(), b.drawn.end(), [&](QPointF dot) { return std::hypot(p.x() - dot.x(), p.y() - dot.y()) < 8; }))
            for (const auto& s : spots)
                if (s.id == b.id && s.box.isNull()) found = &s;
    return found;
}

void OrbitsPane::keyPressEvent(QKeyEvent* e) {
    if (e->key() != Qt::Key_Escape || held.isEmpty()) return e->ignore();
    held.clear(), under.clear(), update(); // also where the pointer still is, until it moves
}

void OrbitsPane::mousePressEvent(QMouseEvent* e) {
    if (e->button() == Qt::LeftButton) pressed = last = e->position(), dragging = false;
}
void OrbitsPane::mouseMoveEvent(QMouseEvent* e) {
    if (!pressed) {
        const auto* spot = hit(e->position());
        const auto id = spot && spot->box.isNull() ? spot->id : QString();
        setCursor(spot && !(spot->id.isEmpty() && spot->word.isEmpty()) ? Qt::PointingHandCursor : Qt::ArrowCursor);
        if (std::exchange(under, id) != id) closing.start(), update();
        return;
    }
    const auto far = e->position() - *pressed;
    if (!dragging && std::hypot(far.x(), far.y()) <= 4) return;
    if (!dragging) dragging = true, moving.stop(), setCursor(Qt::ClosedHandCursor);
    const auto by = e->position() - *last;
    last = e->position();
    const auto stood = now.view.target = placeOf(stand, now.mix) + now.away;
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
    if (e->modifiers() & Qt::ShiftModifier) return held.clear(), stepOut(QString(inView(spot)));
    if (e->modifiers() & Qt::ControlModifier) {
        if (!spot || !spot->box.isNull()) return;
        // With what circles it, and then itself.
        const auto id = spot->id;
        const bool near = fitted && stand == id && shows != All;
        return held.clear(), visit(id, near || !steps.contains(id) ? Alone : Main);
    }
    if (!spot) return held.clear(), update();
    const auto one = *spot; // sending may draw anew
    if (one.box.isNull()) {
        if (link.now["asks"].toString() == "body") {
            send(one.id);
            if (link.typing) link.typing(); // the next answer may be a word to type
            return;
        }
        held = under = one.id;
        return update();
    }
    // The line says nothing if it is there already, but the view may be somewhere else.
    if (one.line == "at " + at || (one.word.isEmpty() && one.id == at)) held.clear(), visit(at);
    else if (!one.line.isEmpty()) held.clear(), update(), send(one.line);
    else if (!one.word.isEmpty()) act(one.word);
    else if (!one.id.isEmpty()) send("at " + one.id);
}
void OrbitsPane::wheelEvent(QWheelEvent* e) {
    const double notches = e->angleDelta().y() / 120.;
    if (!notches) return e->ignore();
    moving.stop();
    const auto stood = now.view.target = placeOf(stand, now.mix) + now.away;
    fitted = false;
    if (notches > 0) now.view.zoom(std::pow(1.2, notches), e->position());
    else {
        // Back until all of the system shows, and then no further, with the star in the middle.
        const double least = extents(now), next = std::max(least, now.view.scale * std::pow(1.2, notches));
        const double share = now.view.scale > least * (1 + 1e-9) ? (1 / next - 1 / least) / (1 / now.view.scale - 1 / least) : 0;
        now.view.target = now.view.target * share, now.view.scale = next;
    }
    now.away = now.away + (now.view.target - stood);
    update();
}
void OrbitsPane::leaveEvent(QEvent*) {
    if (!std::exchange(under, {}).isEmpty()) update();
}
void OrbitsPane::resizeEvent(QResizeEvent* e) {
    if (fresh || e->oldSize().height() <= 0) return;
    if (moving.isActive()) now = to, moving.stop();
    if (fitted) now.view.scale = fit(now, stand, shows);
}
void OrbitsPane::contextMenuEvent(QContextMenuEvent* e) {
    QMenu menu(this);
    if (const auto* spot = hit(e->pos()); spot && !spot->id.isEmpty()) link.menu(menu, spot->id), menu.addSeparator();
    if (more) more(menu);
    menu.exec(e->globalPos());
}
