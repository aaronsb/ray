#include "globe.h"
#include <QJsonArray>
#include <algorithm>
#include <cmath>
#include <map>
#include <utility>

namespace globe {
namespace {
constexpr double pi = 3.14159265358979323846, degree = pi / 180;
// B. Savric, T. Patterson and B. Jenny, The Equal Earth map projection, 2018.
constexpr double a1 = 1.340264, a2 = -.081106, a3 = .000893, a4 = .003796;
double rise(double t) { const double s = t * t, p = s * s * s; return t * (a1 + a2 * s + p * (a3 + a4 * s)); }
double slope(double t) { const double s = t * t, p = s * s * s; return a1 + 3 * a2 * s + p * (7 * a3 + 9 * a4 * s); }
const double root = std::sqrt(3.), half = 2 * root * pi / (3 * a1); // half the width at the equator
double around(double east) { return std::remainder(east, 360.); }
} // namespace

QPointF flat(QPointF place, double middle) {
    const double t = std::asin(root / 2 * std::sin(place.y() * degree));
    return {2 * root * around(place.x() - middle) * degree * std::cos(t) / (3 * slope(t)) / half, rise(t) / half};
}

std::optional<QPointF> unflat(QPointF at, double middle) {
    if (std::abs(at.y()) > height) return {};
    double t = at.y() * half / a1;
    for (int k = 0; k < 8; ++k) t -= (rise(t) - at.y() * half) / slope(t);
    const double north = std::asin(std::clamp(2 * std::sin(t) / root, -1., 1.)) / degree, east = at.x() * half * 3 * slope(t) / (2 * root * std::cos(t)) / degree;
    if (std::abs(east) > 180) return {};
    return QPointF(around(east + middle), north);
}

std::array<double, 3> View::seen(QPointF p) const {
    const double e = (p.x() - at.x()) * degree, n = p.y() * degree, m = at.y() * degree, l = lean * degree;
    const double x = std::cos(n) * std::sin(e), y = std::cos(m) * std::sin(n) - std::sin(m) * std::cos(n) * std::cos(e);
    return {x * std::cos(l) + y * std::sin(l), y * std::cos(l) - x * std::sin(l), std::sin(m) * std::sin(n) + std::cos(m) * std::cos(n) * std::cos(e)};
}

std::optional<QPointF> View::place(QPointF p) const {
    const double r = p.x() * p.x() + p.y() * p.y(), l = lean * degree, m = at.y() * degree;
    if (r > 1) return {};
    const double x = p.x() * std::cos(l) - p.y() * std::sin(l), y = p.y() * std::cos(l) + p.x() * std::sin(l), z = std::sqrt(1 - r);
    return QPointF(around(at.x() + std::atan2(x, z * std::cos(m) - y * std::sin(m)) / degree), std::asin(std::clamp(y * std::cos(m) + z * std::sin(m), -1., 1.)) / degree);
}

void View::turn(QPointF by) {
    const double l = lean * degree, x = by.x() * std::cos(l) - by.y() * std::sin(l), y = by.y() * std::cos(l) + by.x() * std::sin(l);
    // Near a pole the same way of the hand is a longer way around it.
    at = {around(at.x() - x / degree / std::max(.2, std::cos(at.y() * degree))), std::clamp(at.y() - y / degree, -90., 90.)};
}

QString written(QPointF p) {
    const auto one = [](double v, char plus, char minus) { return QString::number(std::abs(v), 'f', 1) + " " + (v < 0 ? minus : plus); };
    return one(p.y(), 'N', 'S') + ", " + one(p.x(), 'E', 'W');
}

// ---- What is known of a surface

Surface Surface::read(const QJsonObject& o, bool fine) {
    Surface out;
    const char* set = fine ? "fine" : "coarse";
    for (const auto& [name, to] : {std::pair{"coasts", &out.coasts}, {"outlines", &out.borders}, {"snow", &out.snow}})
        for (const auto& v : o[name].toObject()[set].toArray()) {
            const auto l = v.toObject();
            Line line{l["left"].toString(), l["right"].toString(), {}};
            for (const auto& p : l["points"].toArray()) line.points.push_back({p.toArray()[0].toDouble(), p.toArray()[1].toDouble()});
            to->push_back(line);
        }
    std::map<QString, short> number;
    for (const auto& v : o["classes"].toArray()) {
        const auto c = v.toObject();
        number[c["letters"].toString()] = short(out.regions.size());
        out.regions.push_back({c["letters"].toString(), c["words"].toString(), c["share"].toDouble(), c.contains("warmth") ? std::optional(c["warmth"].toDouble()) : std::nullopt});
    }
    for (const auto& s : o["says"].toArray()) out.says << s.toString();
    if (!out.known()) return out;
    // Up along each meridian from the south pole: every line it crosses says what comes next. With north
    // above, that is what lies on the left of a line that runs east, and on the right of one that runs west.
    struct Crossing { double north; short below, above; };
    std::vector<std::vector<Crossing>> crossed(wide);
    for (const auto* lines : {&out.coasts, &out.borders})
        for (const auto& l : *lines)
            for (size_t k = 1; k < l.points.size(); ++k) {
                const auto a = l.points[k - 1], b = l.points[k];
                const double from = std::min(a.x(), b.x()), to = std::max(a.x(), b.x());
                for (int i = std::max(0, int(std::ceil((from + 180) * wide / 360 - .5))); i < wide && (i + .5) * 360 / wide - 180 < to; ++i)
                    crossed[i].push_back({a.y() + (b.y() - a.y()) * ((i + .5) * 360 / wide - 180 - a.x()) / (b.x() - a.x()), number[b.x() > a.x() ? l.right : l.left], number[b.x() > a.x() ? l.left : l.right]});
            }
    out.cells.resize(size_t(wide) * high);
    const short south = number[o["poles"].toObject()[set].toObject()["south"].toString()];
    for (int i = 0; i < wide; ++i) {
        auto& c = crossed[i];
        std::sort(c.begin(), c.end(), [](const auto& a, const auto& b) { return a.north < b.north; });
        // The lines are simpler than the cells they come from, so two that run close may cross. Then the
        // next one is the one that begins with what is here, or a whole meridian gets the wrong region.
        short here = south;
        for (size_t k = 0; k < c.size(); here = c[k++].above)
            for (size_t n = k; n < c.size() && c[n].north < c[k].north + 3; ++n)
                if (c[n].below == here) {
                    std::rotate(c.begin() + k, c.begin() + n, c.begin() + n + 1);
                    break;
                }
        for (size_t k = 1; k < c.size(); ++k) c[k].north = std::max(c[k].north, c[k - 1].north);
        here = south;
        size_t k = 0;
        for (int j = 0; j < high; ++j) {
            while (k < c.size() && c[k].north <= (j + .5) * 180 / high - 90) here = c[k++].above;
            out.cells[size_t(j) * wide + i] = here;
        }
    }
    return out;
}

const Region* Surface::at(QPointF p) const {
    if (cells.empty()) return nullptr;
    const int i = std::clamp(int((p.x() + 180) * wide / 360), 0, wide - 1), j = std::clamp(int((p.y() + 90) * high / 180), 0, high - 1);
    return &regions[cells[size_t(j) * wide + i]];
}

// ---- Drawing

namespace {
QColor mixed(const QColor& a, const QColor& b, double part) {
    const auto one = [part](int x, int y) { return int(std::lround(x + part * (y - x))); };
    return QColor(one(a.red(), b.red()), one(a.green(), b.green()), one(a.blue(), b.blue()));
}
// The lines of latitude and longitude, at steps that leave room between them.
int stepFor(double radius) {
    for (const int s : {1, 2, 5, 10, 15})
        if (radius * s * degree >= 34) return s;
    return 30;
}
std::vector<std::vector<QPointF>> parallels(int step) {
    std::vector<std::vector<QPointF>> out;
    for (int north = -90 + step; north < 90; north += step) {
        out.emplace_back();
        for (int e = -180; e <= 180; e += 3) out.back().push_back({double(e), double(north)});
    }
    return out;
}
std::vector<std::vector<QPointF>> grid(int step, bool bands) { // bands take the place of the circles of latitude
    auto out = bands ? std::vector<std::vector<QPointF>>() : parallels(step);
    for (int east = -180; east < 180; east += step) {
        out.emplace_back();
        // Near the poles only each 90 degrees go on, or they run together.
        const int most = east % 90 ? 90 - std::max(step, 10) : 90;
        for (int n = -most; n <= most; n += 2) out.back().push_back({double(east), double(n)});
    }
    return out;
}
} // namespace

QColor Globe::tint(const Colors& c, const Region* r) const {
    const bool dark = c.page.lightness() < 128;
    if (!r) return mixed(c.page, c.body, dark ? .2 : .14);
    // From cold to warm there are two hues with gray between them, on both pages. So the sea cannot be blue: it
    // steps back toward the page, and only land has a color.
    if (!r->warmth) return dark ? "#131c28" : "#eaf0f6";
    return mixed(dark ? "#3f4246" : "#cdccc8", *r->warmth < 0 ? (dark ? "#30639c" : "#82aee8") : (dark ? "#a05c37" : "#f0a67c"), std::abs(*r->warmth));
}

std::optional<QPointF> Globe::onBall(QPointF p, QPointF middle, double radius) const { return view.place({(p.x() - middle.x()) / radius, (middle.y() - p.y()) / radius}); }
std::optional<QPointF> Globe::onMap(QPointF p, const QRectF& in) const {
    const double wide = in.width() / 2;
    return unflat({(p.x() - in.center().x()) / wide, (in.center().y() - p.y()) / wide});
}

std::optional<std::pair<const Ring*, double>> Globe::onRing(QPointF p, QPointF middle, double radius) const {
    const double x = (p.x() - middle.x()) / radius, y = (middle.y() - p.y()) / radius;
    const auto north = view.seen({0, 90});
    if (std::abs(north[2]) < 1e-3) return {}; // from the side it is a line
    const double z = -(north[0] * x + north[1] * y) / north[2], far = std::sqrt(x * x + y * y + z * z), flat = x * x + y * y;
    if (flat < 1 && z < std::sqrt(1 - flat)) return {};
    for (const auto& r : rings)
        if (far >= r.inner && far <= r.outer) return std::pair{&r, far};
    return {};
}

void Globe::half(QPainter& g, const Colors& c, QPointF middle, double radius, double line, bool front) const {
    const auto to = [&](const std::array<double, 3>& p, double size) { return middle + QPointF(p[0], -p[1]) * size * radius; };
    const auto north = view.seen({0, 90});
    for (const double end : {1., -1.}) {
        const double long_ = std::hypot(north[0], north[1]);
        if ((north[2] * end >= 0) != front || long_ < .05) continue;
        const QPointF up = QPointF(north[0], -north[1]) / long_ * end, along(-up.y(), up.x()), from = middle + up * radius * long_;
        g.setPen(QPen(c.ink, line)), g.drawLine(from, from + up * (end > 0 ? 22 : 12) * line);
        if (end < 0 || !turns) continue;
        const QPointF at = from + up * 16 * line;
        g.drawLine(at - along * 7 * line, at + along * 8 * line);
        g.drawPolyline(QPolygonF{at + along * 5 * line + up * 3 * line, at + along * 8 * line, at + along * 5 * line - up * 3 * line});
    }
    for (const auto& r : rings) {
        const auto arc = [&](double size) {
            QPolygonF out;
            for (int e = -90; e <= 90; e += 3) out << to(view.seen({view.at.x() + e + (front ? 0 : 180), 0}), size);
            return out;
        };
        QPolygonF all = arc(r.outer), inside = arc(r.inner);
        std::reverse(inside.begin(), inside.end());
        g.setPen(Qt::NoPen), g.setBrush(mixed(c.page, r.color, c.page.lightness() < 128 ? .3 : .2)), g.drawPolygon(all + inside), g.setBrush(Qt::NoBrush);
        const int parts = std::max(1, int((r.outer - r.inner) * radius / (6 * line)));
        for (int k = 0; k <= parts; ++k) {
            g.setPen(QPen(k % parts ? mixed(c.page, r.color, .6) : r.color, line));
            g.drawPolyline(arc(r.inner + (r.outer - r.inner) * k / parts));
        }
    }
}

void Globe::draw(QPainter& g, const Colors& c, QPointF middle, double radius, double line, bool smooth) {
    g.save();
    g.setRenderHint(QPainter::Antialiasing, smooth);
    half(g, c, middle, radius, line, false);
    const double fine = g.device()->devicePixelRatioF();
    const int side = int(std::ceil(2 * radius * fine));
    QImage ball(side, side, QImage::Format_ARGB32_Premultiplied);
    std::vector<QRgb> paints;
    for (const auto& r : surface.regions) paints.push_back(tint(c, &r).rgb());
    const QRgb plain = tint(c, nullptr).rgb();
    for (int y = 0; y < side; ++y) {
        auto* row = reinterpret_cast<QRgb*>(ball.scanLine(y));
        for (int x = 0; x < side; ++x) {
            const QPointF p((x + .5) * 2 / side - 1, 1 - (y + .5) * 2 / side);
            if (p.x() * p.x() + p.y() * p.y() > 1) { row[x] = 0; continue; }
            if (surface.cells.empty()) { row[x] = plain; continue; }
            row[x] = paints[size_t(surface.at(*view.place(p)) - surface.regions.data())];
        }
    }
    ball.setDevicePixelRatio(fine);
    g.drawImage(middle - QPointF(radius, radius), ball);
    // Only the part of a line before the edge of the ball shows.
    const auto path = [&](const std::vector<QPointF>& points) {
        QPolygonF run;
        std::array<double, 3> last{};
        const auto put = [&](double x, double y) { run << middle + QPointF(x, -y) * radius; };
        const auto done = [&] { if (run.size() > 1) g.drawPolyline(run); run.clear(); };
        for (size_t k = 0; k < points.size(); ++k) {
            const auto now = view.seen(points[k]);
            if (k && (now[2] >= 0) != (last[2] >= 0)) {
                const double t = last[2] / (last[2] - now[2]), x = last[0] + t * (now[0] - last[0]), y = last[1] + t * (now[1] - last[1]), r = std::max(1e-9, std::hypot(x, y));
                put(x / r, y / r);
                if (now[2] < 0) done();
            }
            if (now[2] >= 0) put(now[0], now[1]);
            last = now;
        }
        done();
    };
    g.setBrush(Qt::NoBrush);
    if (bands) {
        g.setPen(QPen(mixed(c.page, c.body, .85), line));
        for (const auto& l : parallels(15)) path(l);
    }
    const auto lines = grid(stepFor(radius), bands);
    g.setPen(QPen(mixed(c.page, c.thin, bands ? .35 : .45), line));
    for (const auto& l : lines) path(l);
    g.setPen(QPen(mixed(tint(c, nullptr), QColor("#58b4ff"), .9), line));
    for (const auto& l : surface.snow) path(l.points);
    g.setPen(QPen(c.thin, line));
    for (const auto& l : surface.borders) path(l.points);
    g.setPen(QPen(c.ink, line));
    for (const auto& l : surface.coasts) path(l.points);
    g.setPen(QPen(c.body, line)), g.drawEllipse(middle, radius, radius);
    if (air) g.drawEllipse(middle, radius + 4 * line, radius + 4 * line);
    if (locked) {
        const QPointF tip = middle - QPointF(radius + 12 * line, 0);
        g.setPen(Qt::NoPen), g.setBrush(c.ink), g.drawPolygon(QPolygonF{tip, tip + QPointF(5, -5) * line, tip + QPointF(5, 5) * line}), g.setBrush(Qt::NoBrush);
    }
    half(g, c, middle, radius, line, true);
    if (pointed)
        if (const auto p = view.seen(*pointed); p[2] >= 0) {
            const auto at = middle + QPointF(p[0], -p[1]) * radius;
            g.setPen(QPen(c.accent, line)), g.drawEllipse(at, 5 * line + 2, 5 * line + 2);
        }
    g.restore();
}

void Globe::map(QPainter& g, const Colors& c, const QRectF& in, double line, bool smooth) {
    g.save();
    g.setRenderHint(QPainter::Antialiasing, smooth);
    const double wide = in.width() / 2;
    const auto to = [&](QPointF p) { return in.center() + QPointF(p.x(), -p.y()) * wide; };
    QPolygonF edge;
    for (int n = -90; n <= 90; n += 2) edge << to(flat({179.9999, double(n)}));
    for (int n = 90; n >= -90; n -= 2) edge << to(flat({-179.9999, double(n)}));
    const double fine = g.device()->devicePixelRatioF();
    const auto key = QString("%1 %2 %3 %4 %5 %6").arg(in.width()).arg(fine).arg(c.page.name(), c.body.name()).arg(quintptr(surface.cells.data())).arg(line);
    if (std::exchange(made, key) != key) { // the colors below the lines
    QImage all(int(std::ceil(in.width() * fine)), int(std::ceil(in.width() * height * fine)), QImage::Format_ARGB32_Premultiplied);
    std::vector<QRgb> paints;
    for (const auto& r : surface.regions) paints.push_back(tint(c, &r).rgb());
    const QRgb plain = tint(c, nullptr).rgb();
    for (int y = 0; y < all.height(); ++y) {
        auto* row = reinterpret_cast<QRgb*>(all.scanLine(y));
        for (int x = 0; x < all.width(); ++x) {
            const auto p = unflat({(x + .5) * 2 / all.width() - 1, height * (1 - (y + .5) * 2 / all.height())});
            row[x] = !p ? 0 : surface.cells.empty() ? plain : paints[size_t(surface.at(*p) - surface.regions.data())];
        }
    }
    all.setDevicePixelRatio(fine), atlas = all;
    }
    g.drawImage(in.center() - QPointF(wide, wide * height), atlas);
    const auto path = [&](const std::vector<QPointF>& points) {
        QPolygonF run;
        for (size_t k = 0; k < points.size(); ++k) {
            // A point at 180 degrees lies on both sides of the map: on that of its neighbor.
            const double beside = points[k ? k - 1 : std::min<size_t>(1, points.size() - 1)].x();
            const QPointF p(std::abs(points[k].x()) > 179.9999 ? std::copysign(179.9999, beside) : points[k].x(), points[k].y());
            run << to(flat(p));
        }
        g.drawPolyline(run);
    };
    g.setBrush(Qt::NoBrush);
    g.setPen(QPen(mixed(c.page, c.thin, .45), line));
    for (const auto& l : grid(30, bands)) path(l);
    if (bands) {
        g.setPen(QPen(mixed(c.page, c.body, .85), line));
        for (const auto& l : parallels(15)) path(l);
    }
    g.setPen(QPen(mixed(tint(c, nullptr), QColor("#58b4ff"), .9), line));
    for (const auto& l : surface.snow) path(l.points);
    g.setPen(QPen(c.thin, line));
    for (const auto& l : surface.borders) path(l.points);
    g.setPen(QPen(c.ink, line));
    for (const auto& l : surface.coasts) path(l.points);
    g.setPen(QPen(c.body, line)), g.drawPolygon(edge);
    // What the ball shows ends at this line.
    g.setPen(QPen(c.accent, line));
    QPolygonF run;
    QPointF last;
    for (int k = 0; k <= 360; ++k) {
        const auto p = view.place(QPointF(std::cos(k * degree), std::sin(k * degree)) * .99999);
        if (k && std::abs(p->x() - last.x()) > 90 && std::abs(p->y()) < 89) g.drawPolyline(run), run.clear();
        run << to(flat(*p)), last = *p;
    }
    g.drawPolyline(run);
    if (pointed) g.drawEllipse(to(flat(*pointed)), 5 * line + 2, 5 * line + 2);
    g.restore();
}
} // namespace globe
