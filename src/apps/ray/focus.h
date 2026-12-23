#pragma once

#include <QVector3D>
#include <algorithm>
#include <cmath>

// Where a view wants its detail: most in the middle, less toward the edges,
// along a Gaussian over the picture.
struct Focus {
    QVector3D right, down, forward;
    float corner = 1; // from the middle of the picture to a corner, at distance 1
    float edge = 1;   // what is left in a corner; 1 treats the whole picture alike

    // 1 in the middle, `edge` in a corner and outside of the picture. A thing
    // counts by its point nearest to the middle; `d` leads to it from the eye.
    float at(const QVector3D& d, float radius) const {
        if (edge >= 1 || d.lengthSquared() <= radius * radius) return 1;
        const float z = QVector3D::dotProduct(d, forward);
        if (z <= 0) return edge;
        const float off = std::hypot(QVector3D::dotProduct(d, right), QVector3D::dotProduct(d, down));
        const float past = std::clamp((off - radius) / (z * corner), 0.f, 1.f);
        return std::pow(edge, past * past);
    }

    // Whether a ball of this radius reaches into the cone around the picture.
    bool covers(const QVector3D& d, float radius) const {
        const float z = QVector3D::dotProduct(d, forward);
        const float off = std::hypot(QVector3D::dotProduct(d, right), QVector3D::dotProduct(d, down));
        return off <= z * corner + radius * std::hypot(1.f, corner);
    }

    // The same view, turned on by as much again as from `before`, times `ahead`,
    // but no more than about 20 degrees. What takes a while can start there.
    Focus leading(const QVector3D& before, float ahead) const {
        QVector3D step = (forward - before) * ahead;
        if (const float far = step.length(); far > .35f) step *= .35f / far;
        Focus to = *this;
        to.forward = (forward + step).normalized();
        to.right = (right - QVector3D::dotProduct(right, to.forward) * to.forward).normalized();
        to.down = QVector3D::crossProduct(to.forward, to.right);
        return to;
    }
};
