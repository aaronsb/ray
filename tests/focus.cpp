// The Gaussian over the picture that says where detail goes.
#include "../src/apps/ray/focus.h"

#include <cstdio>

int main() {
    int bad = 0;
    const auto check = [&](bool ok, const char* what) {
        if (!ok) printf("wrong: %s\n", what), ++bad;
    };
    const float wide = .8f, high = .45f;
    Focus f{{1, 0, 0}, {0, 0, -1}, {0, 1, 0}, std::hypot(wide, high), .5f};
    const auto near = [](float a, float b) { return std::abs(a - b) < 1e-4f; };
    check(near(f.at({0, 100, 0}, 1), 1), "all in the middle");
    check(near(f.at({wide * 100, 100, high * 100}, 0), .5f), "the edge value in a corner");
    check(near(f.at({-wide * 100, 100, -high * 100}, 0), .5f), "corners are alike");
    check(near(f.at({wide * 50, 100, high * 50}, 0), std::pow(.5f, .25f)), "a Gaussian on the way");
    check(near(f.at({wide * 900, 100, 0}, 0), .5f), "no less outside of the picture");
    check(near(f.at({5, -100, 0}, 1), .5f), "behind the eye as at the edge");
    check(near(f.at({3, -2, 0}, 10), 1), "all around the eye");
    check(near(f.at({30, 100, 0}, 40), 1), "a wide thing counts by its nearest point");
    check(f.covers({wide * 100, 100, high * 100}, .1f) && !f.covers({wide * 130, 100, high * 130}, 1), "the cone ends at the corners");
    check(f.covers({200, 100, 0}, 130) && f.covers({0, -5, 0}, 10) && !f.covers({0, -100, 0}, 10), "a ball reaches into the cone");
    float last = 2;
    for (float x = 0; x < 200; x += 1) {
        const float now = f.at({x, 100, 0}, 0);
        check(now <= last, "never more further out");
        last = now;
    }
    // A turn to the right leads to the right, by no more than 20 degrees.
    const QVector3D before = QVector3D(-.05f, 1, 0).normalized();
    const auto next = f.leading(before, 2);
    check(next.forward.x() > .09f && next.forward.x() < .11f && near(next.forward.length(), 1), "leads the turn");
    check(near(QVector3D::dotProduct(next.right, next.forward), 0) && next.right.x() > .9f && next.down.z() < -.9f, "stays a picture");
    check(f.leading({-1, 0, 0}, 9).forward.x() < .36f, "never far ahead");
    check(f.leading(f.forward, 2).forward == f.forward, "stays when the view rests");
    f.edge = 1;
    check(f.at({wide * 100, 100, 0}, 0) == 1, "no focus treats all alike");
    return bad != 0;
}
