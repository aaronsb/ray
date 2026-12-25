#pragma once
#include <algorithm>
#include <cmath>
#include <istream>
#include <locale>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace parametric {

// How long in a year snow lies, by latitude and height: plain numbers from a
// file. Why it lies there is known only to whoever wrote them.
//
// The first line has the word snow, how many latitudes there are, evenly from
// the south pole to the north, how many heights, and the meters between two of
// them, from the sea up. Then comes a line for each latitude with shares of the
// year from 0 to 1. What follows a # is left out.
class Snow {
public:
    // Meters above the sea from where snow lies, on open ground and in a forest.
    struct From { double open, forest; };

    // A picture shows one day, so open ground has snow where it lies for more
    // than half of the year. A forest gives way only where snow stays all year.
    static constexpr double shown = .5, always = .995;

    explicit Snow(std::istream& file) {
        std::string line, all;
        while (std::getline(file, line)) all += line.substr(0, line.find('#')) + "\n";
        std::istringstream in(all);
        in.imbue(std::locale::classic());
        std::string word;
        int latitudes = 0, heights = 0;
        double rise = 0;
        if (!(in >> word >> latitudes >> heights >> rise) || word != "snow" || latitudes < 2 || latitudes > 1000 || heights < 2 || heights > 1000 || !(rise > 0 && rise < 1e5))
            throw std::runtime_error("a table of snow begins with: snow LATITUDES HEIGHTS METERS");
        std::vector<double> share(heights);
        for (int i = 0; i < latitudes; ++i) {
            for (double& s : share)
                if (!(in >> s) || !(s >= 0 && s <= 1)) throw std::runtime_error("a table of snow needs " + std::to_string(heights) + " shares from 0 to 1 for each of its " + std::to_string(latitudes) + " latitudes");
            from.push_back({first(share, rise, shown), first(share, rise, always)});
        }
        if (in >> word) throw std::runtime_error("a table of snow has more numbers than it says");
    }

    From at(double latitude) const { // in radians
        const double x = std::clamp(latitude / M_PI + .5, 0., 1.) * double(from.size() - 1);
        const size_t i = std::min(size_t(x), from.size() - 2);
        const double t = x - double(i);
        return {(1 - t) * from[i].open + t * from[i + 1].open, (1 - t) * from[i].forest + t * from[i + 1].forest};
    }

private:
    std::vector<From> from;

    // The lowest height with that share. If even the sea has it, a little below,
    // so that no unevenness of the ground leaves a gap. If no height has it, far up.
    static double first(const std::vector<double>& share, double rise, double least) {
        if (share[0] >= least) return -500;
        for (size_t k = 1; k < share.size(); ++k)
            if (share[k] >= least) return rise * (double(k) - 1 + (least - share[k - 1]) / (share[k] - share[k - 1]));
        return 20000;
    }
};

} // namespace parametric
