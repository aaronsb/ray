#pragma once
#include "../navigator/picture_text.h"
#include <QByteArray>
#include <QFont>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QScreen>
#include <algorithm>
#include <cmath>
#include <vector>

// The letters of the figure as a font, so that Qt can write with them. They
// come from Ray's stats plate, as those of tools/navigator do.
namespace letters {
constexpr int line = 17; // pixels from one line of the figure to the next

// A TrueType font in which each pixel is a square of 100 units, and 10 pixels
// are the size of the font. Only its tables are written here, and only what
// FreeType needs of them: https://learn.microsoft.com/typography/opentype/spec
inline QByteArray trueType() {
    using namespace picture_text;
    constexpr int unit = 100, count = 96; // a box for what is missing, and then the space to ~
    const auto word = [](QByteArray& to, std::initializer_list<int> values) {
        for (const int v : values) to.append(char(v >> 8)), to.append(char(v));
    };
    const auto wide = [](QByteArray& to, std::initializer_list<quint32> values) {
        for (const quint32 v : values)
            for (int shift = 24; shift >= 0; shift -= 8) to.append(char(v >> shift));
    };
    QByteArray shapes, places, widths;
    int most = 0; // contours of one letter
    for (int k = 0; k < count; ++k) {
        wide(places, {quint32(shapes.size())});
        word(widths, {cellWidth * unit, 0});
        std::vector<std::array<int, 4>> bars; // of lit pixels beside each other: left, right, below, above
        for (int y = 0; y < glyphRows; ++y)
            for (int x = 0; x < glyphColumns; ++x) {
                const auto lit = [&](int at) { return at < glyphColumns && glyphRow(k ? char(' ' + k - 1) : '\x7f', y) >> (glyphColumns - 1 - at) & 1; };
                if (!lit(x)) continue;
                const int from = x;
                while (lit(x + 1)) ++x;
                bars.push_back({from * unit, (x + 1) * unit, (6 - y) * unit, (7 - y) * unit}); // 7 rows stand on the line
            }
        if (bars.empty()) continue;
        most = std::max(most, int(bars.size()));
        QByteArray flags, xs, ys, ends;
        int lastX = 0, lastY = 0, points = 0;
        for (const auto& [left, right, below, above] : bars) {
            for (const auto& [x, y] : {std::pair{left, below}, {left, above}, {right, above}, {right, below}})
                flags.append('\x01'), word(xs, {x - lastX}), word(ys, {y - lastY}), lastX = x, lastY = y, ++points;
            word(ends, {points - 1});
        }
        word(shapes, {int(bars.size()), 0, -2 * unit, glyphColumns * unit, 7 * unit});
        shapes += ends;
        word(shapes, {0}); // no instructions
        shapes += flags + xs + ys;
        while (shapes.size() % 4) shapes.append('\0');
    }
    wide(places, {quint32(shapes.size())});
    const int high = (line - 5) * unit, low = 5 * unit;
    QByteArray head, hhea, maxp, os2, cmap, post, name, texts;
    wide(head, {0x10000, 0x10000, 0, 0x5f0f3cf5}), word(head, {0x000b, 10 * unit}), wide(head, {0, 0, 0, 0}), word(head, {0, -2 * unit, glyphColumns * unit, 7 * unit, 0, 6, 2, 1, 0});
    wide(hhea, {0x10000}), word(hhea, {high, -low, 0, cellWidth * unit, 0, 0, glyphColumns * unit, 1, 0, 0, 0, 0, 0, 0, 0, count});
    wide(maxp, {0x10000}), word(maxp, {count, 4 * most, most, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0});
    word(os2, {4, cellWidth * unit, 400, 5, 0, 500, 500, 0, 0, 500, 500, 0, 0, 50, 250, 0}), os2 += QByteArray::fromHex("02000509000000000000"); // fixed width
    wide(os2, {1, 0, 0, 0}), os2 += "RAY ", word(os2, {0x40, ' ', '~', high, -low, 0, high, low}), wide(os2, {1, 0}), word(os2, {5 * unit, 7 * unit, 0, ' ', 1});
    // One range of letters, and the last one that every such table has.
    word(cmap, {0, 1, 3, 1}), wide(cmap, {12}), word(cmap, {4, 32, 0, 4, 4, 1, 0, '~', 0xffff, 0, ' ', 0xffff, 1 - ' ', 1, 0, 0});
    wide(post, {0x30000, 0}), word(post, {-unit, unit / 2}), wide(post, {1, 0, 0, 0, 0});
    const std::pair<int, const char*> names[] = {{1, "Ray Plate"}, {2, "Regular"}, {4, "Ray Plate"}, {6, "RayPlate"}};
    word(name, {0, int(std::size(names)), 6 + 12 * int(std::size(names))});
    for (const auto& [id, text] : names) {
        const int from = int(texts.size());
        for (const char* c = text; *c; ++c) word(texts, {*c});
        word(name, {3, 1, 0x409, id, int(texts.size()) - from, from});
    }
    name += texts;
    const std::pair<const char*, QByteArray> tables[] = {{"OS/2", os2}, {"cmap", cmap}, {"glyf", shapes}, {"head", head}, {"hhea", hhea}, {"hmtx", widths}, {"loca", places}, {"maxp", maxp}, {"name", name}, {"post", post}};
    QByteArray font, all;
    wide(font, {0x10000}), word(font, {int(std::size(tables)), 128, 3, 32});
    for (const auto& [tag, table] : tables) {
        while (all.size() % 4) all.append('\0');
        font += tag, wide(font, {0, quint32(12 + 16 * std::size(tables) + all.size()), quint32(table.size())});
        all += table;
    }
    return font + all;
}

// How many pixels of the screen one pixel of the figure takes. It is a whole
// number also where the scale of the screen is not, or the letters get uneven.
inline int whole(double scale) { return std::max(1, int(std::ceil(scale - .3))); }

// How large everything in the window is, 1 to 3 in quarters. It is the setting
// `size`, and only window.cpp changes it. Ray's own window has nothing to do
// with it. font() and unit() know it, so a pane that asks them while it
// paints follows by itself. One that keeps a font asks again in resized().
inline double size = 1;
// Pixels of Qt for one pixel of the figure.
inline double unit(int by, double scale) { return by * whole(scale) * size / scale; }

inline QFont font(int by, double scale) {
    static const bool known = QFontDatabase::addApplicationFontFromData(trueType()) >= 0;
    if (!known) {
        auto other = QFontDatabase::systemFont(QFontDatabase::FixedFont);
        return other.setPixelSize(int(13 * size)), other;
    }
    QFont font("Ray Plate");
    font.setPointSizeF(10. * unit(by, scale) * 72 / QGuiApplication::primaryScreen()->logicalDotsPerInchY());
    // Between two whole sizes the edges of the letters have to be smooth, or some stems get thicker than others.
    const double pixels = by * whole(scale) * size;
    font.setStyleStrategy(pixels == std::floor(pixels) ? QFont::NoAntialias : QFont::PreferAntialias), font.setHintingPreference(QFont::PreferNoHinting);
    return font;
}
} // namespace letters
