#pragma once
#include "sexp.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <random>

namespace parametric {

// Load-time scalar expressions. Only random advances the stream. Coordinate
// noise uses the same integer hash and interpolation as the Vulkan shader.
class SceneMath {
    uint32_t seed_ = 0;
    std::mt19937 stream_{0};

    static uint32_t hash(uint32_t n) {
        n ^= n >> 16;
        n *= 0x7feb352du;
        n ^= n >> 15;
        n *= 0x846ca68bu;
        return n ^ (n >> 16);
    }

    double noise(double x, double y, double z) const {
        auto cell = [](double v) {
            if (std::abs(v) > 2147483646.)
                throw std::runtime_error("Noise coordinate out of range");
            return uint32_t(int32_t(std::floor(v)));
        };
        auto i = cell(x), j = cell(y), k = cell(z);
        auto sample = [&](uint32_t a, uint32_t b, uint32_t c) {
            return double(hash(hash(hash(a ^ seed_) + b) + c) >> 8) / 16777216.;
        };
        auto fade = [](double p) {
            double t = p - std::floor(p);
            return t * t * (3 - 2 * t);
        };
        auto mix = [](double a, double b, double t) { return a + (b - a) * t; };
        auto row = [&](uint32_t b, uint32_t c) { return mix(sample(i, b, c), sample(i + 1, b, c), fade(x)); };
        auto plane = [&](uint32_t c) { return mix(row(j, c), row(j + 1, c), fade(y)); };
        return mix(plane(k), plane(k + 1), fade(z));
    }

  public:
    uint32_t seed() const { return seed_; }
    void seed(double n) {
        if (!(n >= 0 && n <= UINT32_MAX && n == std::floor(n)))
            throw std::runtime_error("Expected an unsigned 32-bit integer seed");
        seed_ = uint32_t(n);
        stream_.seed(seed_);
    }

    // Children have already been evaluated. Structural lists pass through.
    void fold(SExp& form, std::optional<size_t> index) {
        if (!form.size() || !form[0].isSymbol())
            return;
        const auto& op = form.head();
        size_t count = form.size() - 1;
        auto require = [&](bool condition) {
            if (!condition)
                throw std::runtime_error("Invalid arguments for " + op);
        };
        auto arg = [&](size_t i) {
            require(i <= count);
            const double n = form[i].asNumber();
            require(std::isfinite(n));
            return n;
        };
        double result;
        if (op == "if-eq") {
            require(count == 4 && form[1].isSymbol() && form[2].isSymbol());
            const bool match = form[1].asSymbol() == form[2].asSymbol();
            if (form[3].isSymbol() && form[4].isSymbol()) {
                form = SExp(form[match ? 3 : 4].asSymbol());
                return;
            }
            const double yes = arg(3), no = arg(4);
            result = match ? yes : no;
        } else if (op == "pi") {
            require(count == 0);
            result = std::acos(-1.);
        } else if (op == "index") {
            require(count == 0 && index.has_value());
            result = *index;
        } else if (op == "random") {
            require(count <= 2);
            double lo = count == 2 ? arg(1) : 0, hi = count ? arg(count) : 1;
            require(lo <= hi && std::isfinite(hi - lo));
            result = lo + (hi - lo) * (double(stream_()) / 4294967296.);
        } else if (op == "noise" || op == "fbm") {
            require(count >= 1 && count <= 3);
            double x = arg(1), y = count > 1 ? arg(2) : 0, z = count > 2 ? arg(3) : 0;
            double weight = 1, sum = 0;
            result = 0;
            for (int i = 0; i < (op == "noise" ? 1 : 5); ++i) {
                result += weight * noise(x, y, z);
                sum += weight;
                weight *= .5;
                x *= 2;
                y *= 2;
                z *= 2;
            }
            result /= sum;
        } else if (op == "+" || op == "-" || op == "*" || op == "/" || op == "min" || op == "max") {
            require(count >= 2 || (op == "-" && count == 1));
            result = arg(1);
            if (count == 1)
                result = -result;
            for (size_t i = 2; i <= count; ++i) {
                double b = arg(i);
                if (op == "+")
                    result += b;
                else if (op == "-")
                    result -= b;
                else if (op == "*")
                    result *= b;
                else if (op == "/") {
                    require(b != 0);
                    result /= b;
                } else if (op == "min")
                    result = std::min(result, b);
                else
                    result = std::max(result, b);
            }
        } else if (op == "mix" || op == "clamp" || op == "smoothstep") {
            require(count == 3);
            double a = arg(1), b = arg(2), c = arg(3);
            if (op == "mix")
                result = a + (b - a) * c;
            else if (op == "clamp") {
                require(b <= c);
                result = std::clamp(a, b, c);
            } else {
                require(a < b);
                double t = std::clamp((c - a) / (b - a), 0., 1.);
                result = t * t * (3 - 2 * t);
            }
        } else if (op == "pow" || op == "mod" || op == "atan2") {
            require(count == 2);
            double a = arg(1), b = arg(2);
            if (op == "pow")
                result = std::pow(a, b);
            else if (op == "atan2")
                result = std::atan2(a, b);
            else {
                require(b != 0);
                result = a - b * std::floor(a / b);
            }
        } else {
            using Unary = double (*)(double);
            static const std::pair<const char*, Unary> functions[] = {
                {"sin", std::sin},
                {"cos", std::cos},
                {"tan", std::tan},
                {"sqrt", std::sqrt},
                {"abs", std::fabs},
                {"floor", std::floor},
                {"ceil", std::ceil},
                {"round", std::round},
                {"log", std::log},
                {"exp", std::exp},
                {"fract", [](double x) { return x - std::floor(x); }}};
            auto fn = std::find_if(std::begin(functions), std::end(functions),
                                   [&](auto& f) { return op == f.first; });
            if (fn == std::end(functions))
                return;
            require(count == 1);
            result = fn->second(arg(1));
        }
        require(std::isfinite(result));
        form = SExp(result);
    }
};
} // namespace parametric
