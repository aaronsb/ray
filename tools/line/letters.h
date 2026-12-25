#pragma once
#include "../../src/apps/ray/picture_text.h"
#include <QFont>
#include <QFontDatabase>
#include <QString>

// The letters of the figure as a font, so that Qt can write with them. They
// come from Ray's stats plate, as those of tools/navigator do.
namespace letters {
constexpr int line = 17; // pixels from one line of the figure to the next

// In the form of an X11 bitmap font (BDF), each pixel as a square of `by`.
inline QByteArray bitmap(int by) {
    using namespace picture_text;
    const int width = cellWidth * by, height = glyphRows * by, below = 2 * by, high = (line - 5) * by;
    QString out = QString("STARTFONT 2.1\nFONT -ray-plate-medium-r-normal--%1-%2-72-72-c-%3-iso10646-1\nSIZE %1 72 72\nFONTBOUNDINGBOX %4 %5 0 %6\nSTARTPROPERTIES 7\n"
                          "FAMILY_NAME \"Ray Plate\"\nPIXEL_SIZE %1\nFONT_ASCENT %7\nFONT_DESCENT %8\nSPACING \"C\"\nCHARSET_REGISTRY \"ISO10646\"\nCHARSET_ENCODING \"1\"\nENDPROPERTIES\nCHARS 95\n")
                      .arg(10 * by).arg(100 * by).arg(10 * width).arg(width).arg(height).arg(-below).arg(high).arg(line * by - high);
    for (char c = ' '; c <= '~'; ++c) {
        out += QString("STARTCHAR u%1\nENCODING %1\nSWIDTH 600 0\nDWIDTH %2 0\nBBX %2 %3 0 %4\nBITMAP\n").arg(int(c)).arg(width).arg(height).arg(-below);
        const int bytes = (width + 7) / 8;
        for (int y = 0; y < height; ++y) {
            const int bits = glyphRow(c, y / by);
            unsigned row = 0;
            for (int x = 0; x < width; ++x) row = row << 1 | unsigned(x / by < glyphColumns && bits >> (glyphColumns - 1 - x / by) & 1);
            out += QString::number(row << (8 * bytes - width), 16).rightJustified(2 * bytes, '0') + "\n";
        }
        out += "ENDCHAR\n";
    }
    return (out + "ENDFONT\n").toLatin1();
}

inline QFont font(int by) {
    static const bool known = [] {
        bool all = true;
        for (const int size : {1, 2, 4}) all &= QFontDatabase::addApplicationFontFromData(bitmap(size)) >= 0; // the larger ones also for screens with small pixels
        return all;
    }();
    auto font = known ? QFont("Ray Plate") : QFontDatabase::systemFont(QFontDatabase::FixedFont);
    font.setPixelSize(known ? 10 * by : 13);
    if (known) font.setStyleStrategy(QFont::NoAntialias);
    return font;
}
} // namespace letters
