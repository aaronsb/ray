#pragma once
#include "panes.h"
#include <QPainter>
#include <QRectF>
#include <QString>
#include <vector>

// A small card with what one asks for first about a body, and with the places
// to go to. The figure and the orbits show the same one.
namespace card {
constexpr double kilometers = 149597870.7; // in an au
// Numbers as in the figure (tools/navigator/bodies.py).
QString digits(double v);
QString rounded(double v);   // without digits that it does not need
QString distance(double au); // in km, if that is nearer

struct Way { QString name, line; QRectF box; }; // a word to click, and what it sends
struct Drawn { QRectF box; std::vector<Way> ways; };
// Where one can go from a body, as `go` knows it.
// With a place that somebody clicked, `surface` and `orbit` go there.
std::vector<Way> waysOf(const Link& link, const QString& id, const QString& spot = {});
// Beside a body that is drawn `at` a place and `size` large, inside of `room`, or below it if the room begins there.
Drawn draw(QPainter& g, const Look& look, const QColor& accent, const QJsonObject& body, QPointF at, double size, const QRectF& room, std::vector<Way> ways = {}, const std::vector<std::pair<QString, QString>>& more = {}); // more: rows about the place that was clicked
} // namespace card
