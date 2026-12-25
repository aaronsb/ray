// The place where a moving eye will be when a tile asked for now can show.
#include "../src/apps/ray/look_ahead.h"
#include <cstdio>

using namespace land_math;
static int failures = 0;
static void check(bool ok, const char* what) {
    if (!ok) ++failures, printf("FAILED: %s\n", what);
}
static double apart(const Vec& a, const Vec& b) { return std::sqrt(dot({a[0] - b[0], a[1] - b[1], a[2] - b[2]}, {a[0] - b[0], a[1] - b[1], a[2] - b[2]})); }

int main() {
    const double frame = 1 / 60.;
    const Vec up{0, 1, 0};
    int asked = 0; // how often it wanted to know the height
    // Level flight at 900 m with 200 m/s, seen from far out on the ball, where
    // numbers are large.
    LookAhead level;
    Vec eye{3e6, 5.6e6, 100};
    for (int k = 0; k < 60; ++k) eye[0] += 200 * frame, level.move(eye, frame, [&] { return ++asked, 900.; });
    auto there = level.place(up);
    check(there && apart(*there, {eye[0] + 200 * level.seconds, eye[1], eye[2]}) < .5, "it goes on along the way");
    // At rest it asks for nothing after a moment.
    int frames = 0;
    asked = 0;
    while (level.place(up) && frames < 600) level.move(eye, frame, [&] { return ++asked, 900.; }), ++frames;
    check(frames < 60, "an eye that stopped looks ahead no longer than a second");
    check(asked == 0, "at rest it does not ask for the height");
    // Walking changes no tiles within that time.
    LookAhead walker;
    Vec foot{0, 1.8, 0};
    for (int k = 0; k < 60; ++k) foot[0] += 1.4 * frame, walker.move(foot, frame, [] { return 1.8; });
    check(!walker.place(up), "a walker asks for nothing early");
    // A turn is followed within .3 seconds.
    for (int k = 0; k < 20; ++k) eye[2] -= 200 * frame, level.move(eye, frame, [&] { return ++asked, 900.; });
    there = level.place(up);
    check(there && there->at(2) < eye[2] - 160 * level.seconds, "a turn is followed");
    // Neither a jump nor a long wait is movement.
    eye[0] += 1e6;
    level.move(eye, frame, [&] { return ++asked, 900.; });
    check(!level.place(up), "a jump is no movement");
    for (int k = 0; k < 30; ++k) eye[0] += 200 * frame, level.move(eye, frame, [&] { return ++asked, 900.; });
    check(level.place(up).has_value(), "after a jump it begins again");
    eye[0] += 200;
    level.move(eye, 1, [&] { return ++asked, 900.; });
    check(!level.place(up), "a second without a frame is no movement");
    // How long tiles take is told only by a flight of more than a second.
    LookAhead flight;
    Vec at{0, 900, 0};
    int frames2 = 0;
    for (; !flight.cruises() && frames2 < 300; ++frames2) at[0] += 200 * frame, flight.move(at, frame, [] { return 900.; });
    check(frames2 > 55 && frames2 < 70, "it cruises after a second on its way");
    at[0] += 1e6, flight.move(at, frame, [] { return 900.; });
    check(!flight.cruises(), "and not after a jump");
    for (int k = 0; k < 90; ++k) flight.move(at, frame, [] { return 900.; });
    check(!flight.cruises(), "nor at rest");
    // A dive ends above the ground.
    LookAhead dive;
    eye = {0, 100, 0};
    for (int k = 0; k < 30; ++k) eye[1] -= 1000 * frame, eye[0] += 100 * frame, dive.move(eye, frame, [&] { return ++asked, 200.; });
    there = dive.place(up);
    check(there && there->at(1) > eye[1] - 200 && there->at(1) < eye[1] - 100, "a dive ends above the ground");
    // Four of five tiles make it in time, and the limits hold.
    LookAhead slow;
    for (int k = 0; k < 4000; ++k) slow.took(k % 10 < 7 ? .2 : k % 10 < 9 ? .4 : 3);
    printf("Seven tiles that take .2 s, two that take .4 and one that takes 3 give %.2f s\n", slow.seconds);
    check(std::abs(slow.seconds - .4) < .03, "the time ahead is what four of five tiles need");
    for (int k = 0; k < 4000; ++k) slow.took(5);
    check(slow.seconds == LookAhead::most, "it has an upper limit");
    for (int k = 0; k < 4000; ++k) slow.took(.01);
    check(slow.seconds == LookAhead::least, "and a lower one");
    if (failures) return printf("%d failed\n", failures), 1;
    printf("look ahead ok\n");
}
