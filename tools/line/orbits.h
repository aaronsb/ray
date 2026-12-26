#pragma once
#include "panes.h"
#include <QElapsedTimer>
#include <QHash>
#include <QPointF>
#include <array>
#include <cmath>
#include <optional>

// Orbits in space, and an eye that looks at them. Axes as in Ray: x to the right, y up,
// z toward the viewer. The plane of reference is y = 0.
namespace orbits {
constexpr double pi = 3.14159265358979323846;
using Vec = std::array<double, 3>;
inline Vec operator+(const Vec& a, const Vec& b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
inline Vec operator-(const Vec& a, const Vec& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
inline Vec operator*(const Vec& a, double s) { return {a[0] * s, a[1] * s, a[2] * s}; }
inline double dot(const Vec& a, const Vec& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
inline Vec cross(const Vec& a, const Vec& b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }
inline double length(const Vec& a) { return std::sqrt(dot(a, a)); }
inline Vec unit(const Vec& a) { return a * (1 / length(a)); }

// An ellipse with what it goes around in one focus, at the origin, and half of its long axis as
// the unit of length. Where it lies, where the body is and how that leans, the bodies say: the
// generator prints it (tools/system/README.md, "Where the bodies stand"). Here nothing is made up.
struct Path {
    double eccentricity = 0;
    Vec nearest{1, 0, 0}, ahead{0, 0, -1}; // the ways to its nearest point and onward from there, of length 1
    Vec body{1, 0, 0};                     // where the body stands
    Vec axis{0, 1, 0};                     // around which it turns itself, toward its north
    bool known = true;                     // without it nobody knows where the body stands
    Vec at(double turn) const { return nearest * (std::cos(turn) - eccentricity) + ahead * (std::sqrt(1 - eccentricity * eccentricity) * std::sin(turn)); }
};
Path pathOf(const QJsonObject& body); // as the data have it
std::vector<Vec> around(const Vec& axis, double radius, double up, int pieces = 48); // a circle of latitude, or a ring, from the middle of the body

struct View {
    double yaw = 0, pitch = 0; // of the eye around the target
    Vec target{};
    double scale = 100;        // pixels for a length of 1 at the target
    double depth = 0;          // 0 without perspective, 1 with it
    double width = 1, height = 1, above = 0, below = 0; // above, below: pixels that are not for the drawing
    Vec right() const, up() const, toward() const;
    std::optional<QPointF> project(const Vec& p) const; // nothing for what lies behind the eye
    View from(const Vec& p) const;                      // how the eye sees a small thing at this place
    void spin(double x, double y);                 // by a move of the mouse in pixels, as all of these
    void zoom(double by, QPointF at);              // what lies at this point of the picture stays there
    void slide(double x, double y);                // in the plane of the picture
    void push(double x, double y);                 // to the side, and away or closer, along the plane of reference
};
struct Side { const char* name; double yaw, pitch; };
extern const std::array<Side, 7> sides;
} // namespace orbits

// The orbits of the system in three dimensions, to spin and to travel in. The
// pointer brings up a card with what one asks for first, a click keeps it and
// offers the places to go to. Each is a word of the line, and the view goes to
// wherever the line is.
class OrbitsPane : public QWidget {
  public:
    OrbitsPane(Link& link, const Look& look);
    std::function<void(QMenu&)> more;
    std::function<void(const QString&)> send; // a line. As long as nobody says otherwise, to the command line
    void front(bool is);
    void active(bool is) { awake = is, update(); } // only the pane that gets the keys has its accent

  private:
    struct Body {
        QString id, parent, kind;
        double radius = 1, even = 0, truly = 0; // the size of its orbit in both scales, 1 for the outermost of the star
        double au = 0;
        QJsonObject data;
        orbits::Path path;
        bool air = false;
    };
    // Countless bodies around a star. Some dots stand for them, each on a path of its own.
    struct Belt {
        struct Dot { orbits::Vec way; double even, truly; }; // where it stands on an orbit of size 1, and the size in both scales
        QString id, parent, kind;
        double from = 0, to = 0; // au
        QJsonObject data;
        std::vector<Dot> dots;
        std::vector<QPointF> drawn; // where they were in the last picture
    };
    enum Step { Alone, Main, All, Cloud }; // how much of a body shows: itself with its rings, the main group of what circles it, all of that, or up to the end of a belt
    struct State { orbits::View view; orbits::Vec away{}; double mix = 0; };
    struct Sign { QString name, far, kind; orbits::Vec way; bool made; }; // made: up, as the stars around are
    struct Spot { QString id, word, line; QPointF middle; double size = 0; QRectF box; }; // line: what a click sends
    Link& link;
    const Look& look;
    QTimer soon, moving;
    bool seen = false, fresh = true; // fresh: another system, or none so far
    std::vector<Body> bodies;
    QHash<QString, size_t> index;
    struct Ring { double from, to; QString kind; }; // in radii of the Earth
    QHash<QString, std::vector<Ring>> rings;        // by the body they lie around
    std::vector<Belt> belts;
    QString cloud;   // the belt that the view shows
    double most = 1; // au for a length of 1 in the true scale
    QHash<QString, std::vector<std::pair<double, double>>> steps; // au and the even size, for what circles a body
    // The view stands at a body, and `away` from it once somebody has moved it.
    // That is the one where the line is, until somebody zooms to another. mix: 0 for even orbits, 1 for the true scale.
    QString at, stand;
    State now, from, to;
    bool fitted = true; // as `fit` says, until somebody zooms or moves it
    Step shows = Main;
    QElapsedTimer clock;
    int lasts = 300;
    std::vector<Spot> spots;
    std::optional<QPointF> pressed, last;
    bool dragging = false, awake = true;
    QString under, held, told; // the body below the mouse, and the one whose card stays
    QElapsedTimer closing;     // of the reticle

    void read();   // the bodies, from what the line says
    void scatter(Belt& belt) const; // the dots of a belt, the same each time
    const Belt* beltAt(const QString& id) const;
    std::vector<std::pair<double, double>> sizesOf(const QString& id, double mix) const; // of the orbits and belts around a body, and the farthest point of each
    void follow(); // the line is somewhere, or knows something new
    double sizeOf(const Body& b, double mix) const;
    orbits::Vec placeOf(const QString& id, double mix) const;
    double lengthOf(const QString& parent, double au, double mix) const; // a distance from a body, as orbits of that size are drawn
    double ownSize(const Body& b, double mix) const; // the radius of the body itself, as orbits close to it are drawn
    double reachOf(const QString& id, double mix, bool all) const;       // of the orbits around it, or of the main group of them
    double postsAt(const QString& id, double mix) const;                 // how far from a body the signs stand: just outside of the main group
    std::vector<Sign> signsOf(const QString& id) const;
    QJsonArray drawSigns(QPainter& g, const std::vector<Sign>& signs) const; // and what it drew, for the test
    mutable QHash<QString, bool> turned; // the signs whose words run against the arrow
    double extents(const State& s) const;                                // the scale that shows the whole system
    double scaleFor(double reach, double pitch, bool ball = false) const;
    int strip() const { return 14 + int(std::lround(48 * letters::unit(look.small, look.scale))); } // for the words at the top
    int foot() const { return 8 + int(std::lround(17 * letters::unit(look.small, look.scale))); }   // and for the line below
    double fit(const State& s, const QString& id, Step step) const; // the scale that shows so much of a body
    void visit(const QString& id, Step step = Main);
    QString inView(const Spot* spot) const; // the body that one means: below the pointer, or nearest to the middle of a moved view
    void stepOut(const QString& body);
    void glide(const State& there, int milliseconds);
    void step();
    void act(const QString& word);
    const Spot* hit(QPointF p) const;
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void keyPressEvent(QKeyEvent*) override; // Esc closes the card
    void wheelEvent(QWheelEvent*) override;
    void leaveEvent(QEvent*) override;
    void resizeEvent(QResizeEvent*) override;
    void contextMenuEvent(QContextMenuEvent*) override;
};
