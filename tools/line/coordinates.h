#pragma once
#include <QRegularExpression>
#include <QString>
#include <cmath>
#include <optional>

// Any place on a body, as people write it: 31.5 N 14 W, or 31.5 -14, with north
// and east positive. With orbit behind it, it is high above that place.
struct Coordinates {
    double latitude = 0, longitude = 0; // degrees
    bool orbit = false;

    QString text() const {
        const auto one = [](double v, char plus, char minus) {
            auto digits = QString::number(std::abs(v), 'f', 4);
            while (digits.endsWith('0')) digits.chop(1);
            if (digits.endsWith('.')) digits.chop(1);
            return digits + " " + (v < 0 && digits != "0" ? minus : plus);
        };
        return one(latitude, 'N', 'S') + " " + one(longitude, 'E', 'W') + (orbit ? " orbit" : "");
    }
    // No name of a body or of a place begins like that.
    static bool begins(const QString& word) {
        static const QRegularExpression number(R"(^[-+]?\.?\d)");
        return number.match(word).hasMatch();
    }
    static std::optional<Coordinates> read(const QString& text, QString* why = nullptr) {
        const auto no = [&](const char* reason) { if (why) *why = reason; return std::nullopt; };
        static const QRegularExpression form(R"(^([-+]?(?:\d+\.?\d*|\.\d+))\s*°?\s*([NSEW]?)(?:\s*,\s*|\s+|(?<=[NSEW]))([-+]?(?:\d+\.?\d*|\.\d+))\s*°?\s*([NSEW]?)(?:\s+(\S+))?$)", QRegularExpression::CaseInsensitiveOption);
        const auto m = form.match(text.trimmed());
        const auto first = m.captured(2).toUpper(), second = m.captured(4).toUpper(), more = m.captured(5).toLower();
        const auto north = [](const QString& letter) { return letter == "N" || letter == "S"; };
        const bool bare = first.isEmpty() && second.isEmpty();
        if (!m.hasMatch() || first.isEmpty() != second.isEmpty() || (!bare && north(first) == north(second)) || (!bare && (m.captured(1) + m.captured(3)).contains(QRegularExpression("[-+]"))))
            return no("A place needs latitude and longitude, such as 31.5 N 14 W.");
        if (!more.isEmpty() && !QString("orbit").startsWith(more) && !QString("surface").startsWith(more)) return no("Behind latitude and longitude there can be orbit, and nothing else.");
        const auto value = [&](int number, const QString& letter) { return m.captured(number).toDouble() * (letter == "S" || letter == "W" ? -1 : 1); };
        Coordinates s{value(1, first), value(3, second), !more.isEmpty() && QString("orbit").startsWith(more)};
        if (!bare && !north(first)) std::swap(s.latitude, s.longitude);
        if (std::abs(s.latitude) > 90) return no("Latitude ends at 90 degrees, north or south.");
        if (std::abs(s.longitude) > 360) return no("Longitude ends at 180 degrees, east or west.");
        if (std::abs(s.longitude) > 180) s.longitude = std::remainder(s.longitude, 360);
        return s;
    }
};
