#pragma once
#include "fall.h"
#include "../../parametric/land/planet.h"
#include <QVector3D>
#include <cmath>
#include <optional>

// Whether the cell of ground between four corners is cut from its second to
// its third corner, which is so where that way is the more level one. A crest
// that crosses the cuts would show as a zigzag. The picture and all that falls
// go by this, so that they agree where the ground is.
inline bool cutOther(const QVector3D& a, const QVector3D& b, const QVector3D& c, const QVector3D& d, const QVector3D& up) {
    const auto rise = [&](const QVector3D& p, const QVector3D& q) { return std::abs(QVector3D::dotProduct(p - q, up)); };
    return rise(b, c) < rise(a, d);
}

// The ground of a land and the trunks on it, in pieces 32 m wide. Threads make
// them from the same source as the tiles on the screen, and need none of those.
// Up close, where the screen shows cells of 2 m, both are the same triangles.
class LandSolids : public Solids {
  public:
    // A flat land is bent like the Earth, as in the picture.
    LandSolids(const parametric::Land& land, const std::optional<parametric::Planet>& planet, double gravity = 9.81,
               std::optional<double> seaDensity = {});
    // Called synchronously on the simulation thread, with radial up, Gaussian
    // sigma, signed height above mean level (metres) and the liquid
    // index (lake in scene order, or -1 for the sea).
    std::function<std::optional<Wave>(const Vec&, double, double, int)> waves;
    std::function<double(int)> liquidDensity;
    ~LandSolids() override;
    void near(const Vec& at, double reach, double size, std::vector<Key>& out) const override;
    std::shared_ptr<const Piece> piece(Key key, bool wait, double far) const override;
    Vec gravity(const Vec& at) const override;
    std::optional<Fluid> fluid(const Vec& at) const override { return fluid(at,0); }
    std::optional<Fluid> fluid(const Vec& at, double sigma) const override;

  private:
    const double pull;
    struct Impl;
    std::unique_ptr<Impl> impl;
};
