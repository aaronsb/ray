#pragma once
#include <fstream>
#include <iomanip>
#include <string>

// Anchor a wrapped region at its first texel and unwrap the remaining texels
// around it. Each piece spans less than half the texture in either dimension.
struct Region {
    RGB sum{}, gain{1, 1, 1};
    int count = 0, x0 = 0, y0 = 0;
    double x = 0, y = 0;
    void add(int i, const RGB &color) {
        if (!count) {
            x0 = i % N;
            y0 = i / N;
        }
        ++count;
        x += x0 + remainder(i % N - x0, N) + .5;
        y += y0 + remainder(i / N - y0, N) + .5;
        for (int c = 0; c < 3; c++)
            sum[c] += color[c];
    }
    double center(double total) const {
        double u = total / (count * N);
        return u - floor(u);
    }
};

struct Maps {
    vector<uint8_t> color, height, rough, label;
    double span;
    explicit Maps(double range)
        : color(3 * N * N), height(2 * N * N), rough(N * N), label(N * N), span(range) {}
    void put(int i, Material m) {
        for (int c = 0; c < 3; c++)
            color[3 * i + c] = round(clamp(m.color[c], 0., 255.));
        int z = round(clamp(m.mm / span, 0., 1.) * 65535);
        height[i * 2] = z >> 8;
        height[i * 2 + 1] = z & 255;
        rough[i] = round(clamp(m.rough, 0., 1.) * 255);
        label[i] = m.id;
    }
    void write(const string &folder, bool labels) const {
        save(folder + "/color.png", color, 3, 8);
        save(folder + "/height.png", height, 1, 16);
        save(folder + "/rough.png", rough, 1, 8);
        if (labels)
            save(folder + "/block.png", label, 1, 8);
    }
    // The palette records each piece's original linear mean and location.
    // Flatten only that mean, retaining the variation within each piece.
    void neutralize(string folder, int count) {
        vector<Region> regions(count + 1);
        // Each channel starts with only 256 possible values. Decode each once
        // and keep the original bytes until the last adjustment pass.
        array<double, 256> decoded;
        for (int v = 0; v < 256; v++)
            decoded[v] = linear(v / 255.);
        using Codes = array<array<double, 256>, 3>;
        vector<Codes> adjusted(count + 1);
        RGB target{};
        int total = 0;
        for (int i = 0; i < N * N; i++)
            if (label[i]) {
                const auto *p = &color[3 * i];
                regions.at(label[i]).add(i, {decoded[p[0]], decoded[p[1]], decoded[p[2]]});
            }
        ofstream palette(folder + "/palette.csv");
        palette.exceptions(ios::failbit | ios::badbit);
        palette << "id,center_u,center_v,red,green,blue\n" << fixed << setprecision(8);
        for (int id = 1; id <= count; id++) {
            Region &r = regions[id];
            if (!r.count)
                throw runtime_error("Missing label");
            palette << id << ',' << r.center(r.x) << ',' << r.center(r.y);
            total += r.count;
            for (int c = 0; c < 3; c++) {
                target[c] += r.sum[c];
                palette << ',' << r.sum[c] / r.count;
            }
            palette << '\n';
        }
        palette.close();
        for (double &v : target)
            v /= total;
        // Correct the residual from 8-bit rounding and highlight clipping.
        for (int pass = 0; pass < 3; pass++) {
            for (int id = 1; id <= count; id++) {
                auto &r = regions[id];
                for (int c = 0; c < 3; c++) {
                    r.gain[c] *= target[c] * r.count / r.sum[c];
                    r.sum[c] = 0;
                    for (int v = 0; v < 256; v++) {
                        double t = clamp(decoded[v] * r.gain[c], 0., 1.);
                        double s = t <= .0031308 ? 12.92 * t : 1.055 * pow(t, 1. / 2.4) - .055;
                        adjusted[id][c][v] = 255 * s + .5;
                    }
                }
            }
            for (int i = 0; i < N * N; i++)
                if (label[i]) {
                    Region &r = regions[label[i]];
                    for (int c = 0; c < 3; c++) {
                        const double code = adjusted[label[i]][c][color[i * 3 + c]];
                        // Dither to avoid bias when a mean correction is less than one code.
                        uint8_t b = floor(code + .499999 * randomValue(3 * i + c));
                        if (pass == 2)
                            color[i * 3 + c] = b;
                        r.sum[c] += decoded[b];
                    }
                }
        }
    }
};
