#pragma once
#include "tiles.h"

// Four overlapping windows of the plaster sample meet in a soft transition.
// Each contributes at full strength in its middle and vanishes before its edge.
RGB lime(const Sample &source, double x, double y) {
    double u = x / (N / 2), v = y / (N / 2);
    int i = floor(u), j = floor(v);
    u -= i;
    v -= j;
    RGB sum{};
    for (int a = 0; a < 2; a++)
        for (int b = 0; b < 2; b++) {
            double dx = u - a, dy = v - b;
            double weight = smooth((.94 - abs(dx)) / .88) * smooth((.94 - abs(dy)) / .88);
            int key = ((i + a) & 1) + 2 * ((j + b) & 1);
            RGB patch = source.at(source.w * .5 + dx * 556 + 60 * randomValue(44 + key),
                                  source.h * .5 + dy * 556 + 60 * randomValue(93 + key));
            for (int c = 0; c < 3; c++)
                sum[c] += weight * patch[c];
        }
    return sum;
}

Material plaster(const Sample &s, double x, double y) {
    auto n = [=](int period, int key) { return noise(x, y, period, key); };
    auto color = lime(s, x, y);
    double trowel = (color[1] - 211) / 23.;
    double wash = n(128, 103) + .47 * n(64, 123) + .2 * n(16, 42);
    double grain = .55 * n(4, 69) + .7 * n(2, 68) + .8 * n(1, 122);
    // A few broken hairlines follow contours of slow, slightly warped noise.
    double fault = n(256, 53) * 146 + n(64, 21) * 20 + n(16, 14) * 6 + n(4, 33) * 2 + n(2, 7) * .65;
    double crack = smooth(1 - abs(fault) / 1.4) * smooth((n(256, 94) + .3 * n(64, 96) - .31) / .36);
    for (double &c : color)
        c += wash * 4 + grain * 6 - 62 * crack;
    double mm = 3 + .7 * n(256, 51) + .42 * wash + .32 * trowel + .11 * grain - .54 * crack;
    return {color, mm, .84 - .045 * trowel - .027 * grain - .015 * wash + .075 * crack};
}

// Plain clay tiles, staggered by half a width, image top toward the ridge.
// Lower edges overlap the next course. Only the exposed face has a label.
Material clay(const Sample &s, double x, double y) {
    auto n = [=](int step, int seed) { return noise(x, y, step, seed); };
    constexpr double w = N / 10., h = N / 16.;
    double v = y + 2.1 * n(64, 38) + .8 * n(8, 6) + .37 * n(2, 4);
    int row = floor(v / h);
    double u = x + ((row & 1) ? w * .5 : 0) + 1.4 * n(64, 33) + .57 * n(8, 11) + .36 * n(2, 12);
    int col = floor(u / w);
    int id = 1 + ((row + 16) % 16) * 10 + (col + 10) % 10;
    auto rand = [=](int k) { return randomValue(987 * id + k); };
    double dx = u - col * w, dy = v - row * h;
    double side = min(dx, w - dx), end = min(dy, h - dy);
    double chip = max(0., n(8, 84) + .7 * n(4, 25) - .5);
    double corner = max(0., 10 - side);
    double edge =
        min(side - 2.1, end - 1.6 - .066 * corner * corner) - 3 * chip * chip - .48 * n(2, 93);
    double mask = smooth(.5 + edge / 1.5), rounding = smooth((edge + 2) / 6);
    RGB sample = s.at(s.w * .5 + 460 * rand(1) + (dx - w / 2) * (rand(5) < 0 ? -1 : 1),
                      s.h * .5 + 475 * rand(2) + (dy - h / 2));
    double fleck = (sample[1] - 98) / 36.;
    double kiln = n(32, 82) + .53 * n(16, 3) + .31 * n(4, 6), grit = n(2, 5) + .7 * n(1, 98);
    double heat = rand(7), tone = rand(8);
    RGB body = {173 + 12 * tone + 7 * heat, 94 + 9 * tone - 2 * heat, 61 + 8 * tone - 6 * heat};
    RGB mean = {188, 98, 58}, joint = {105, 61, 42};
    for (int c = 0; c < 3; c++) {
        double fired = body[c] + .76 * (sample[c] - mean[c]) + 6 * kiln + 3 * grit;
        sample[c] = mix(joint[c] + 5 * grit + 3 * kiln, fired, mask);
    }
    double rise = 10.4 * dy / h, bow = 1.7 * sin(3.14159265 * dx / w);
    double mm = 2 + rounding * (3 + rise + bow + rand(6) + .35 * kiln + .2 * fleck) + .078 * grit;
    return {sample, mm,
            mix(.91, .77 + .04 * kiln - .05 * fleck + .022 * grit + .028 * rand(4), mask),
            edge > 0 ? id : 0};
}

// The same limestone without joints, for what a mason cuts from one piece, such
// as sills, ribs and shafts: the grain, a soft wear and the marks of a chisel.
Material cut(const Sample &s, double x, double y) {
    auto n = [=](int period, int key) { return noise(x, y, period, key); };
    auto color = lime(s, x, y);
    const double grain = (color[1] - 202) / 40., pit = max(0., -grain - .48);
    const double cloud = n(128, 139) + .62 * n(64, 131) + .38 * n(32, 132);
    const double wear = n(16, 137) + .64 * n(8, 102) + .46 * n(4, 111), grit = n(2, 148) + .65 * n(1, 151);
    constexpr RGB tint = {211, 199, 178}, mean = {218, 202, 176};
    for (int c = 0; c < 3; c++)
        color[c] = tint[c] + 4.5 * cloud + 2.2 * wear + .82 * (color[c] - mean[c]) + 3 * grit;
    const double mm = 1.9 + .3 * cloud + .24 * wear + .14 * grain - .53 * pit + .055 * grit;
    return {color, mm, .762 - .065 * grain + .023 * wear + .019 * grit};
}

// Large blocks with thin joints and a face worn smooth: slabs of a floor, or the
// courses of a pillar when made smaller. Four courses of three.
Material slabs(const Sample &s, double x, double y) {
    auto n = [=](int period, int key) { return noise(x, y, period, key); };
    constexpr double tall = N / 4.;
    static const int joints[4][3] = {{120, 830, 1440}, {460, 1110, 1790}, {210, 780, 1530}, {520, 1240, 1880}};
    const double v = y + .9 * n(128, 209) + .5 * n(16, 204), u = x + .9 * n(128, 208) + .5 * n(16, 205);
    const int row = int(floor(v / tall)) & 3;
    const auto &r = joints[row];
    const double w = u - N * floor((u - r[0]) / N);
    const int col = w >= r[2] ? 2 : w >= r[1] ? 1 : 0, id = row * 3 + col + 1;
    const double right = col == 2 ? r[0] + N : r[col + 1], down = v - tall * floor(v / tall);
    const double edge = min(min(w - r[col], right - w), min(down, tall - down)) - .8 * max(0., n(8, 71) + .5 * n(4, 17) - .5);
    // Worn round toward the joints, with a face of its own cut from the grain.
    const double face = smooth((edge - 2.2) / 1.6), wear = smooth(edge / 60), rnd = randomValue(71 * id + 5);
    auto color = lime(s, x + 331 * id, y + 577 * id);
    const double grain = (color[1] - 202) / 40., cloud = n(256, 239) + .6 * n(128, 231) + .3 * n(32, 232), grit = n(2, 248);
    constexpr RGB tint = {204, 192, 171}, mean = {218, 202, 176}, joint = {132, 122, 106};
    for (int c = 0; c < 3; c++)
        color[c] = mix(joint[c] + 6 * grit, tint[c] + 5 * rnd + 5 * cloud + .6 * (color[c] - mean[c]) + 2 * grit, face);
    const double mm = mix(1.2, 3.6 + .3 * wear + .25 * rnd + .25 * cloud + .05 * grain, face);
    return {color, mm, mix(.9, .52 - .04 * cloud - .05 * grain + .1 * (1 - wear), face), face >= .5 ? id : 0};
}

// Oiled oak with its grain along the picture's width.
Material oak(const Sample &, double x, double y) {
    // Noise drawn out along the board. The lattice still repeats with the picture.
    auto drawn = [=](int period, int times, int key) { return noise(x, y * times, period, key); };
    // Rings of uneven width, nearly straight, cut at a slant here and there.
    const double lane = 32 * y / N + .9 * drawn(1024, 8, 301) + .5 * drawn(512, 16, 302) + 1.3 * noise(0, y, 256, 308);
    const double rings = .7 * sin(2 * 3.14159265 * lane) + .3 * sin(2 * 3.14159265 * (3 * lane + drawn(512, 8, 309)));
    const double fiber = .6 * drawn(512, 16, 303) + .5 * drawn(256, 32, 304) + .35 * drawn(128, 64, 305);
    const double pore = max(0., drawn(64, 32, 306) + .4 * drawn(32, 32, 307) - .62);
    RGB color = {128, 91, 58};
    constexpr RGB dark = {30, 26, 20};
    for (int c = 0; c < 3; c++)
        color[c] += dark[c] * (.3 * rings + .75 * fiber + .5 * noise(0, y, 512, 310)) - 2.2 * dark[c] * pore;
    return {color, .7 + .06 * rings + .1 * fiber - .5 * pore, .5 - .05 * fiber + .25 * pore};
}
