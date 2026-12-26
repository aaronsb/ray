#pragma once
#include <QColor>
#include <QImage>
#include <QJsonObject>
#include <QPainter>
#include <QPointF>
#include <array>
#include <optional>
#include <vector>

// A body as a ball that turns, and its whole surface beside it as a map in the
// Equal Earth projection, which keeps areas true. Places are longitude and
// latitude in degrees, east and north. It knows no window and no bodies, only
// what it is given, so any pane can use it.
namespace globe {

QPointF flat(QPointF place, double middle = 0);                 // on the map: across from -1 to 1, up from -height to height
std::optional<QPointF> unflat(QPointF at, double middle = 0);   // the place there, or nothing beside the map
constexpr double height = .486717;                              // half of the map's height, for half its width

// How one looks at the ball: at which place, and how far its north leans to the right.
struct View {
    QPointF at{0, 17.5};
    double lean = 0;
    std::array<double, 3> seen(QPointF place) const; // to the right, up and toward the eye, in radii
    std::optional<QPointF> place(QPointF at) const;  // below a point of the disc, in radii to the right and up
    void turn(QPointF by);                           // by a pull of the hand in radii, right and up
};

struct Line { QString left, right; std::vector<QPointF> points; };
struct Region { QString letters, words; double share = 0; std::optional<double> warmth; }; // warmth: from -1, the coldest there is, to 1. The sea has none

// What the program tools/regions says about a body.
struct Surface {
    std::vector<Line> coasts, borders, snow;
    std::vector<Region> regions;
    QStringList says;
    bool known() const { return !regions.empty(); }
    static Surface read(const QJsonObject& o, bool fine);
    const Region* at(QPointF place) const; // nullptr if nothing is known there
    static constexpr int wide = 720, high = 360;
    std::vector<short> cells; // which region, by half degrees from the south pole up and from -180 on
};

// A ring above the equator, from one distance to another in radii of the body.
struct Ring { QString id; double inner = 0, outer = 0; QColor color; };

struct Colors { QColor page, ink, thin, faint, accent, body; };

class Globe {
  public:
    View view;
    Surface surface;
    std::vector<Ring> rings;
    bool bands = false;  // a giant shows circles of latitude and no ground
    bool air = false;    // a second line around it
    bool turns = false;  // an arrow at the axis for the way the near side goes
    bool locked = false; // always one side toward what it circles
    void draw(QPainter& g, const Colors& c, QPointF middle, double radius, double line, bool smooth);
    QColor paint(const Colors& c, const Region& r) const { return tint(c, &r); } // of a region, for a legend
    void map(QPainter& g, const Colors& c, const QRectF& in, double line, bool smooth);
    // The place below a point, on either of the two.
    std::optional<QPointF> onBall(QPointF p, QPointF middle, double radius) const;
    std::optional<QPointF> onMap(QPointF p, const QRectF& in) const;
    std::optional<QPointF> pointed; // shows on both
    // The ring below a point, if none of the ball lies before it, and how far out it is, in radii.
    std::optional<std::pair<const Ring*, double>> onRing(QPointF p, QPointF middle, double radius) const;

  private:
    QColor tint(const Colors& c, const Region* r) const;
    void half(QPainter& g, const Colors& c, QPointF middle, double radius, double line, bool front) const; // of the rings and of the axis
    QImage atlas;    // the map without what moves on it, since it takes a while
    QString made;    // for what
};

QString written(QPointF place); // 12.3 N, 45.6 W
} // namespace globe
