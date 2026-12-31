#pragma once
#include <QJsonArray>
#include <QSize>
#include <algorithm>

namespace view_resolution {
inline QJsonArray pair(QSize size) { return {size.width(), size.height()}; }

inline QSize requested(QSize pixels, const QJsonArray& args) {
    const int width = args[1].toInt();
    return {width, args.size() >= 3 ? args[2].toInt() :
        std::max(1, qRound(double(width) * pixels.height() / pixels.width()))};
}

inline QSize renderSize(QSize display, double scale) {
    return display.isEmpty() ? QSize{} : (display / scale).expandedTo(QSize(1, 1));
}

inline bool supported(QSize size, unsigned limit) {
    return !size.isEmpty() && unsigned(std::max(size.width(), size.height())) <= std::min(8192u, limit);
}

// The resolve pass uses 16 by 16 groups. Suggest nearby sizes without
// imposing the group dimensions on an explicit request.
inline QJsonArray choices(QSize pixels) {
    QJsonArray out;
    for (double ratio : {.5, .75, .8, 1., 1.25, 1.5}) {
        const auto align = [=](int n){ return 16 * qRound(n * ratio / 16); };
        const QSize size(align(pixels.width()), align(pixels.height()));
        if (size != pixels && supported(size, 8192) && !out.contains(pair(size)))
            out.append(pair(size));
    }
    return out;
}
} // namespace view_resolution
