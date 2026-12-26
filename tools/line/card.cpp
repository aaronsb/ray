#include "card.h"
#include <QLocale>
#include <algorithm>
#include <cmath>

namespace card {
static const QLocale& english() {
    static const QLocale one(QLocale::English, QLocale::UnitedStates); // with commas between thousands
    return one;
}
QString digits(double v) {
    const double size = std::abs(v);
    if (v == 0) return "0";
    if (size >= 1e6 || size < 1e-3) return QString::number(v, 'e', 2);
    return size >= 100 ? english().toString(v, 'f', 0) : QString::number(v, 'f', std::max(0, 2 - int(std::floor(std::log10(size)))));
}
QString rounded(double v) { return v >= 1 ? english().toString(v, 'f', 0) : QString::number(v, 'g', 3); }
QString distance(double au) { return au < .01 ? digits(au * kilometers) + " km" : digits(au) + " au"; }

// With the signs of the figure: * for drawn, = for what follows.
static QString said(const QJsonObject& of, const char* name, const std::function<QString(double)>& write = digits) {
    const auto o = of[name].toObject();
    const QJsonValue v = o["value"];
    if (v.isNull() || v.isUndefined()) return {};
    const auto from = o["origin"].toString();
    return (from == "drawn" ? "*" : from == "follows" ? "=" : "") + (v.isDouble() ? write(v.toDouble()) : v.toString()) + (o.contains("note") ? "?" : "");
}

std::vector<Way> waysOf(const Link& link, const QString& id, const QString& spot) {
    std::vector<Way> ways{{"near", "at " + id, {}}};
    for (const auto& p : link.now["worlds"].toObject()[id].toArray())
        if (const auto name = p.toString(); name != "home") {
            const auto to = spot.isEmpty() || (name != "coast" && name != "orbit") ? name : name == "orbit" ? spot + " orbit" : spot;
            ways.push_back({name == "coast" ? "surface" : name, "go " + id + " " + to, {}});
        }
    if (link.now["paints"].toBool()) ways.push_back({"picture", "picture " + id, {}});
    return ways;
}

Drawn draw(QPainter& g, const Look& look, const QColor& accent, const QJsonObject& body, QPointF at, double size, const QRectF& room, std::vector<Way> ways, const std::vector<std::pair<QString, QString>>& more) {
    g.setFont(letters::font(look.small, look.scale));
    const QFontMetrics letter(g.font());
    const auto u = [&](double figure) { return figure * letters::unit(look.small, look.scale); }; // all lengths follow the letters
    std::vector<std::pair<QString, QString>> rows;
    const auto row = [&](const QString& name, const QString& value) { if (!value.isEmpty()) rows.push_back({name, value}); };
    row(body["kind"].toString(), said(body, "class"));
    if (body["kind"] == "belt") {
        const auto au = [](double km) { return digits(km / kilometers) + " au"; };
        row("from", said(body, "inner", au)), row("to", said(body, "outer", au)), row("mass, Earth 1", said(body, "mass"));
        row("above 1 km", said(body, "bodies", [](double n) { return n < 1e6 ? digits(n) : digits(n / 1e6) + " million"; }));
    } else row("distance", said(body, "orbit", distance));
    row("period", said(body, "period", [](double days) { return days < 2 ? digits(days * 24) + " h" : days < 1000 ? digits(days) + " d" : digits(days / 365.25) + " y"; }));
    row("radius", said(body, "radius", [](double earths) { return digits(std::round(earths * 6371)) + " km"; }));
    if (body["parent"].toString().isEmpty()) row("temperature", said(body, "temperature", [](double k) { return digits(k) + " K"; }));
    row("light, Earth 1", said(body, "light")), row("air", said(body, "air")), row("water", said(body, "water"));
    rows.insert(rows.end(), more.begin(), more.end());

    const auto name = body["id"].toString();
    int left = 0, right = 0;
    double all = 0;
    for (const auto& [of, value] : rows) left = std::max(left, letter.horizontalAdvance(of)), right = std::max(right, letter.horizontalAdvance(value));
    for (const auto& way : ways) all += letter.horizontalAdvance(way.name) + u(16);
    const double line = u(letters::line), wide = std::max({left + u(14) + right, all - u(16), double(letter.horizontalAdvance(name))}) + u(20), high = line * (double(rows.size()) + 1 + (ways.empty() ? 0 : 1.4)) + u(14);
    QRectF box(std::round(at.x() + size + u(12)), std::round(at.y() - u(20)), wide, high);
    if (box.right() > room.right()) box.moveRight(std::round(at.x() - size - u(12)));
    if (box.left() < room.left() || room.top() > at.y() + size) box.moveLeft(room.left());
    box.moveTop(std::clamp(box.top(), room.top(), std::max(room.top(), room.bottom() - high)));
    g.setPen(QColor(look.faint)), g.setBrush(QColor(look.page)), g.drawRect(box), g.setBrush(Qt::NoBrush);
    double y = box.top() + u(6) + letter.ascent();
    const double x = box.left() + u(10);
    g.setPen(QColor(look.ink)), g.drawText(QPointF(x, y), name);
    for (const auto& [of, value] : rows) {
        y += line;
        g.setPen(QColor(look.thin)), g.drawText(QPointF(x, y), of);
        g.setPen(QColor(look.ink)), g.drawText(QPointF(x + left + u(14), y), value);
    }
    y += line * 1.4;
    double from = x;
    for (auto& way : ways) {
        const double end = from + letter.horizontalAdvance(way.name);
        g.setPen(QColor(look.ink)), g.drawText(QPointF(from, y), way.name);
        g.setPen(accent), g.drawLine(QPointF(from, y + u(4)), QPointF(end - 1, y + u(4)));
        way.box = QRectF(from - u(7), y - letter.ascent() - u(5), end - from + u(14), letter.height() + u(10));
        from = end + u(16);
    }
    return {box, std::move(ways)};
}
} // namespace card
