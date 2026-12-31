#pragma once
// The camera of the viewer. In a scene it circles a target, and its angles
// count from the y of the scene. On a planet it has a place and a direction of
// its own, in doubles and in the frame of the planet. The scene is only the
// origin for drawing there, so it may move without a change in the picture.
#include "land_frame.h"
#include <QtMath>
#include <optional>

// A turn in doubles. It takes x, y and z to three directions that are square
// to each other.
struct Attitude {
    using Vec = LandFrame::Vec;
    double x = 0, y = 0, z = 0, w = 1;

    static Attitude to(const Vec& a, const Vec& b, const Vec& c) {
        const auto q = land_math::turnOf(a, b, c);
        return Attitude{q[0], q[1], q[2], q[3]}.unit();
    }
    static Attitude about(const Vec& axis, double angle) {
        const double s = std::sin(angle / 2);
        return {axis[0] * s, axis[1] * s, axis[2] * s, std::cos(angle / 2)};
    }
    Attitude unit() const {
        const double n = std::sqrt(x * x + y * y + z * z + w * w);
        return {x / n, y / n, z / n, w / n};
    }
    // This turn after the other one.
    Attitude operator*(const Attitude& o) const {
        return {w * o.x + x * o.w + y * o.z - z * o.y, w * o.y - x * o.z + y * o.w + z * o.x,
                w * o.z + x * o.y - y * o.x + z * o.w, w * o.w - x * o.x - y * o.y - z * o.z};
    }
    Vec operator()(const Vec& v) const {
        using namespace land_math;
        const Vec q{x, y, z}, a = cross(q, v), b = cross(q, a);
        return {v[0] + 2 * (w * a[0] + b[0]), v[1] + 2 * (w * a[1] + b[1]), v[2] + 2 * (w * a[2] + b[2])};
    }
    bool operator==(const Attitude& o) const { return x == o.x && y == o.y && z == o.z && w == o.w; }
};

class RayCamera {
  public:
    using Vec = LandFrame::Vec;
    float filmScale = .8f;

    // Below the first height the horizon stays level and the view stops short
    // of straight up and down. Above the second the camera is free, as in space:
    // the mouse turns it around the axes of its own picture, with no stop. In
    // between one goes over into the other. Meters above the ball.
    static constexpr double levelBelow = 1e5, freeAbove = 1e6;
    static double freedom(double height) {
        const double t = std::clamp(std::log(std::max(height, 1.) / levelBelow) / std::log(freeAbove / levelBelow), 0., 1.);
        return t * t * (3 - 2 * t);
    }

    // ---- Where it is and how it looks, in the scene

    QVector3D forward() const {
        if (m_body) return m_body->frame.turned(m_body->turn({0, 0, -1}));
        return {-std::sin(m_azimuth) * std::cos(m_elevation), -std::sin(m_elevation),
                -std::cos(m_azimuth) * std::cos(m_elevation)};
    }
    QVector3D right() const {
        if (m_body) return m_body->frame.turned(m_body->turn({1, 0, 0}));
        return {std::cos(m_azimuth), 0, -std::sin(m_azimuth)};
    }
    QVector3D up() const { return QVector3D::crossProduct(right(), forward()); }
    // What the shaders take as up. Together with the direction it gives the
    // same right and top of the picture as here.
    QVector3D over() const { return m_body ? up() : QVector3D(0, 1, 0); }
    void getPosition(float& x, float& y, float& z) const {
        if (m_body) {
            const auto at = m_body->frame.toScene(m_body->at);
            x = at.x(), y = at.y(), z = at.z();
            return;
        }
        x = m_target.x() + m_distance * std::cos(m_elevation) * std::sin(m_azimuth);
        y = m_target.y() + m_distance * std::sin(m_elevation);
        z = m_target.z() + m_distance * std::cos(m_elevation) * std::cos(m_azimuth);
    }
    QVector3D position() const {
        QVector3D eye;
        getPosition(eye[0], eye[1], eye[2]);
        return eye;
    }
    float azimuth() const { return m_azimuth; }
    float elevation() const { return m_elevation; }
    float distance() const { return m_distance; } // to the target
    QVector3D target() const { return m_body ? position() + forward() * m_distance : m_target; }
    // The point that tells the shaders where the camera looks. They subtract
    // the eye from it. Thousands of kilometers out a float only knows meters,
    // so a target a few steps ahead would turn the view by degrees, and it
    // has to lie further away.
    QVector3D aim() const {
        const auto eye = position();
        const float out = eye.length();
        return out > 1000 * m_distance ? eye + forward() * out : target();
    }

    // ---- On a planet

    const LandFrame* frame() const { return m_body ? &m_body->frame : nullptr; }
    const Vec& world() const { return m_body->at; }
    Vec worldForward() const { return m_body->turn({0, 0, -1}); }
    Vec worldUp() const { return m_body->turn({0, 1, 0}); }
    // The scene moves, and the camera stays where it is.
    void follow(const LandFrame& to) { m_body->frame = to; }
    // Goes to a place, and looks along `forward` with `right` to the right.
    void stand(const LandFrame& frame, const Vec& at, const Vec& forward, const Vec& right, bool rolled = false) {
        using namespace land_math;
        const Vec ahead = unit(forward), top = unit(cross(right, ahead));
        m_body = Body{at, Attitude::to(cross(ahead, top), top, {-ahead[0], -ahead[1], -ahead[2]}), frame, rolled};
    }
    // A camera of the scene file stands in the frame of the start. It looks
    // where the file says, with a level horizon. A view straight up or down has
    // none, and there the y of the scene is up. `eye` is its place as the file
    // has it: worked out from a target as far away as a moon, it would be off by meters.
    void onPlanet(const LandFrame& start, const LandFrame& now, const Vec* eye = nullptr) {
        if (!m_body) {
            const auto side = right(), look = forward();
            Vec at = start.toWorld(position());
            if (eye)
                for (int k = 0; k < 3; ++k) at[k] = start.at[k] + (*eye)[0] * start.axis[0][k] + (*eye)[1] * start.axis[1][k] + (*eye)[2] * start.axis[2][k];
            stand(start, at, outward(start, look), outward(start, side));
            level(1, 1);
        }
        follow(now);
    }
    // Goes on by so much in the scene. `share` says how far a leaning horizon
    // levels itself on the way.
    void move(QVector3D by, double share) {
        const Vec d = outward(m_body->frame, by);
        for (int k = 0; k < 3; ++k) m_body->at[k] += d[k];
        level(share, 1 - looseness());
    }
    double height() const { return std::sqrt(land_math::dot(m_body->at, m_body->at)) - m_body->frame.radius; }

    // ---- Turning and moving it

    // Places it on a sphere around the target. This ends a stay on a planet.
    void circle(QVector3D target, float distance, float azimuth, float elevation) {
        m_body.reset();
        m_target = target, m_distance = distance, m_azimuth = azimuth, m_elevation = elevation;
    }
    // On the spot, to the left and down.
    void look(float left, float down) {
        if (m_body) return turnBy(left, down);
        const auto eye = position();
        rotate(left, down), standAt(eye);
    }
    // The same around the target.
    // Rolls the view, as a pilot does. From then on it turns as in space, and
    // no horizon levels it, until it is rolled back to level or righted. A
    // camera that circles a target cannot lean, and turns instead.
    void roll(float left) {
        if (!m_body) return look(left, 0);
        const double before = lean();
        m_body->turn = (Attitude::about(worldForward(), -left) * m_body->turn).unit();
        const double now = lean();
        // Far out nothing is level, and the way down shall find its horizon.
        m_body->rolled = freedom(height()) < 1 && (std::abs(now) > .02 || std::abs(now) > std::abs(before));
    }
    // Leans the head to the left for a moment. Whoever does it takes it back, and nothing remembers it.
    void tilt(float left) {
        if (m_body) m_body->turn = (Attitude::about(worldForward(), -left) * m_body->turn).unit();
    }
    // Lets the horizon level itself again while the camera moves.
    void righten() { if (m_body) m_body->rolled = false; }
    bool rolled() const { return m_body && m_body->rolled; }
    void rotate(float left, float down) {
        if (m_body) {
            const Vec around = ahead(m_distance);
            turnBy(left, down);
            return backFrom(around);
        }
        m_azimuth += left;
        m_elevation += down;
        m_elevation = std::clamp(m_elevation, -1.5f, 1.5f);
    }
    // Turn the eye and its axes together. An off-centre pick stays at its
    // original pixel, even across a pole or a change of local scene frame.
    void orbitAround(const Vec& pivot, double left, double down) {
        if (!m_body) return rotate(float(left),float(down));
        const Attitude delta = Attitude::about(worldUp(),left) *
                               Attitude::about(m_body->turn({1,0,0}),-down);
        Vec offset = m_body->at;
        for (int i = 0; i < 3; ++i) offset[i] -= pivot[i];
        offset = delta(offset);
        for (int i = 0; i < 3; ++i) m_body->at[i] = pivot[i] + offset[i];
        m_body->turn = (delta * m_body->turn).unit();
    }
    // By less than a pixel to the left and down in the picture, on the spot.
    void nudge(float left, float down) {
        if (m_body) {
            m_body->turn = (m_body->turn * Attitude::about({0, 1, 0}, left) * Attitude::about({1, 0, 0}, -down)).unit();
            return;
        }
        const auto eye = position();
        m_azimuth += left / std::max(.05f, std::cos(m_elevation));
        m_elevation += down;
        standAt(eye);
    }
    // Only azimuth changes. Even steep authored views keep their exact elevation.
    void orbit(float degrees) {
        if (m_body) return rotate(qDegreesToRadians(degrees), 0);
        m_azimuth = std::remainder(m_azimuth + qDegreesToRadians(degrees), qDegreesToRadians(360.f));
    }
    void turn(float degrees) {
        if (m_body) return turnBy(qDegreesToRadians(degrees), 0);
        const auto eye = position();
        m_azimuth += degrees * 3.14159265f / 180;
        standAt(eye);
    }
    // Compare in the coordinates that actually store the walk. On a planet
    // the last local eye survives between steps. In a room standAt stores
    // the rounded target instead. Each axis gets its own float precision.
    bool walkChanged(QVector3D previousEye, QVector3D eye) const {
        return m_body ? eye != previousEye : eye + forward() * m_distance != m_target;
    }
    // Keeps the distance, so that orbiting resumes around a point ahead.
    void standAt(QVector3D eye) {
        if (m_body) m_body->at = m_body->frame.toWorld(eye);
        else m_target = eye + forward() * m_distance;
    }
    void setTarget(QVector3D target) {
        if (m_body) move(target - this->target(), 0);
        else m_target = target;
    }
    void setDistance(float distance) {
        if (!m_body) return void(m_distance = distance);
        const Vec around = ahead(m_distance);
        m_distance = distance;
        backFrom(around);
    }
    void screenPan(float dx, float dy, float height) {
        const auto delta = (up() * dy - right() * dx) * (filmScale * m_distance / height);
        if (m_body) return move(delta, 0);
        m_target += delta;
    }
    // No nearer than that. On a planet one may also circle something as far away
    // as another planet.
    void zoom(float delta, float nearest = 1, float surface = 0) {
        const float distance = surface + (m_distance - surface) * std::exp(-delta * .1f);
        setDistance(std::clamp(distance, nearest, m_body ? 1e15f : std::max(nearest, 50.f)));
    }
    // Goes there and looks on in the same direction.
    void place(const Vec& at) { m_body->at = at; }
    Vec worldTarget() const { return ahead(m_distance); }

    // Drag in the ground plane or constrain movement to world Y.
    void pan(float dx, float dy, bool vertical = false) {
        const float speed = m_distance * 0.01f;
        if (m_body) {
            const Vec up = land_math::unit(m_body->at);
            const auto over = m_body->frame.turned(up), side = right();
            return move(vertical ? -dy * speed * over : (dx * side - dy * QVector3D::crossProduct(over, side)) * speed, 0);
        }
        if (vertical) {
            m_target[1] -= dy * speed;
            return;
        }
        // Forward vector (from camera to target, in XZ plane)
        float forwardX = -std::sin(m_azimuth);
        float forwardZ = -std::cos(m_azimuth);

        // Right vector (perpendicular to forward, in XZ plane)
        float rightX = std::cos(m_azimuth);
        float rightZ = -std::sin(m_azimuth);

        m_target[0] += (rightX * dx - forwardX * dy) * speed;
        m_target[2] += (rightZ * dx - forwardZ * dy) * speed;
    }

    // Sample the same closed path by index so a slow frame cannot change
    // the next camera. Short sweeps use one revolution to avoid aliasing.
    RayCamera sweep(int index, int count) const {
        if (!index) return *this;
        RayCamera pose = *this;
        const float phase = 2.f * float(M_PI) * index / count;
        const bool full = count >= 16;
        const float down = qDegreesToRadians(25.f) * std::sin((full ? 5 : 1) * phase), away = 1.f + .15f * std::sin((full ? 7 : 1) * phase);
        pose.orbit(360.f * (full ? 3 : 1) * index / count);
        if (m_body) pose.rotate(0, down);
        else pose.m_elevation = std::clamp(m_elevation + down, -1.48f, 1.48f);
        pose.setDistance(m_distance * away);
        return pose;
    }
    // Keep an above-ground orbit above an authored ground plane.
    void stayAbove(float floor, const RayCamera& origin) {
        if (m_body || origin.m_target.y() + origin.m_distance * std::sin(origin.m_elevation) <= floor) return;
        const float minSin = (floor + .01f - m_target.y()) / m_distance;
        m_elevation = std::max(m_elevation, std::asin(std::clamp(minSin, -1.f, .999f)));
    }

    // The same place and direction, whatever the lens.
    bool stands(const RayCamera& o) const {
        if (m_distance != o.m_distance || bool(m_body) != bool(o.m_body)) return false;
        if (m_body) return m_body->at == o.m_body->at && m_body->turn == o.m_body->turn;
        return m_azimuth == o.m_azimuth && m_elevation == o.m_elevation && m_target.x() == o.m_target.x() &&
               m_target.y() == o.m_target.y() && m_target.z() == o.m_target.z();
    }
    // Also the numbers in the scene are the same.
    bool operator==(const RayCamera& o) const {
        return filmScale == o.filmScale && stands(o) && (!m_body || (m_body->frame.at == o.m_body->frame.at && std::equal(m_body->frame.axis, m_body->frame.axis + 3, o.m_body->frame.axis)));
    }
    bool operator!=(const RayCamera& o) const { return !(*this == o); }

    // Which way leads ahead, to the right and up for someone who moves.
    struct Ways { QVector3D level, ahead, side, over; }; // the first one along the ground
    Ways ways() const {
        const auto look = forward();
        if (!m_body) return {{-std::sin(m_azimuth), 0, -std::cos(m_azimuth)}, look, right(), {0, 1, 0}};
        const auto side = right();
        QVector3D level(side.z(), 0, -side.x());
        level = level.length() > 1e-3f ? level.normalized() : QVector3D(0, 0, -1);
        const float free = float(looseness());
        const auto over = (1 - free) * QVector3D(0, 1, 0) + free * up();
        return {level, look, side, over.length() > 1e-3f ? over.normalized() : up()};
    }

  private:
    struct Body {
        Vec at;        // meters from the center of the planet
        Attitude turn; // from the picture, with x right, y up and z toward the viewer
        LandFrame frame;
        bool rolled = false; // by hand, so that nothing levels it
    };
    // 0 where the horizon holds the camera level, 1 where nothing does.
    double looseness() const { return m_body->rolled ? 1 : freedom(height()); }
    // How far the picture leans against the horizon, in radians.
    double lean() const {
        using namespace land_math;
        const Vec side = m_body->turn({1, 0, 0}), look = worldForward(), wanted = cross(look, unit(m_body->at));
        return std::atan2(dot(look, cross(side, wanted)), dot(side, wanted));
    }
    std::optional<Body> m_body;
    float m_distance = 18.0f;
    float m_azimuth = 0.3f; // these three only without a planet
    float m_elevation = 0.5f;
    QVector3D m_target{0, 1, 0};

    static Vec outward(const LandFrame& f, const QVector3D& d) {
        Vec out{};
        for (int k = 0; k < 3; ++k)
            for (int j = 0; j < 3; ++j) out[k] += f.axis[j][k] * d[j];
        return out;
    }
    Vec ahead(double far) const {
        const Vec look = worldForward();
        return {m_body->at[0] + far * look[0], m_body->at[1] + far * look[1], m_body->at[2] + far * look[2]};
    }
    void backFrom(const Vec& around) { m_body->at = around, m_body->at = ahead(-double(m_distance)); }

    void turnBy(double left, double down) {
        using namespace land_math;
        const double free = looseness();
        const Vec up = unit(m_body->at), top = worldUp(), side = m_body->turn({1, 0, 0});
        const bool upright = dot(top, up) >= -1e-6; // straight down it is 0, but for rounding
        // Near the ground the view turns around the vertical, and stops short
        // of it. A view that came down steeper than that may stay, not go on.
        if (upright) {
            const double now = -std::asin(std::clamp(dot(worldForward(), up), -1., 1.));
            const double stopped = std::clamp(now + down, std::min(-1.5, now), std::max(1.5, now)) - now;
            down = free * down + (1 - free) * stopped;
        }
        Vec around;
        for (int k = 0; k < 3; ++k) around[k] = (upright ? 1 : -1) * (1 - free) * up[k] + free * top[k];
        m_body->turn = (Attitude::about(unit(around), left) * Attitude::about(side, -down) * m_body->turn).unit();
        level(1 - std::exp(-2 * std::hypot(left, down)), 1 - free);
    }

    // Turns a leaning horizon back by a share of the way, or all of it where it
    // leans by next to nothing. `hold` is 0 far out, where nothing is level. A
    // steep view has hardly a horizon, and levelling would spin it.
    void level(double share, double hold) {
        using namespace land_math;
        const Vec up = unit(m_body->at), look = worldForward(), wanted = cross(look, up);
        const double steep = std::sqrt(dot(wanted, wanted));
        if (hold <= 0 || steep < 1e-6) return;
        const double lean = this->lean();
        // All at once it happens or not. A part of the way would lean, and on
        // the far side of the ball a part of 180 degrees is one way or the other.
        const double held = share < 1 ? std::clamp((steep - .07) / .2, 0., 1.) : steep > .01;
        // While the camera moves, no faster than about 33 degrees a second, also
        // from upside down. The mouse levels it by a share of its own turn.
        const double gentle = share < 1 ? std::clamp(lean, -.35, .35) * share * held : lean * held;
        const double by = (std::abs(lean) < 1e-3 && steep > .07 ? lean : gentle) * hold;
        if (by != 0) m_body->turn = (Attitude::about(look, by) * m_body->turn).unit();
    }
};
