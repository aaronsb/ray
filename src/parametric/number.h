#pragma once
// A number as files hold it: with a point, whatever the language of the system.
// strtod and stod go by that language, and in German or French they stop at the
// point.
#include <charconv>
#include <optional>
#include <string_view>

namespace parametric {

// All of the text, or nothing. .5, 7. and +3 are numbers.
inline std::optional<double> readNumber(std::string_view text, std::chars_format format = std::chars_format::fixed) {
    if (text.size() > 1 && text[0] == '+' && text[1] != '-') text.remove_prefix(1);
    double value;
    const auto end = std::from_chars(text.data(), text.data() + text.size(), value, format);
    if (end.ec != std::errc() || end.ptr != text.data() + text.size()) return {};
    return value;
}

} // namespace parametric
