// The numerical inputs to fetch.py. Sample Ray's own terrain and spectrum.
#include "../../src/apps/ray/place.h"
#include "land/waves.h"
#include <QByteArray>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <charconv>
#include <thread>
#include <iostream>
#include <stdexcept>

using namespace parametric;

// Invert PlanetSpec::name for built-in terrain. Never guess what an
// unrecognised option or an external height map would have done.
static PlanetSpec terrain(std::string_view name) {
    PlanetSpec spec;
    auto tail = name;
    auto number = [&](auto& value) {
        auto end = std::from_chars(tail.data(), tail.data() + tail.size(), value);
        if (end.ec != std::errc()) throw std::runtime_error("Expected a number in the planet name");
        tail.remove_prefix(end.ptr - tail.data());
    };
    auto take = [&](std::string_view prefix) {
        if (tail.substr(0, prefix.size()) != prefix) return false;
        tail.remove_prefix(prefix.size());
        return true;
    };
    number(spec.seed);
    const auto* kind = &landformsKinds().front();
    for (const auto& k : landformsKinds()) {
        if (take(std::string("-") + k.name)) {
            kind = &k;
            break;
        }
    }
    spec.landforms = kind->name;
    spec.sea = kind->sea;
    for (const auto& p : kind->parameters) {
        if (!take(std::string("-") + p.name)) continue;
        int value;
        number(value);
        if (value < p.low || value > p.high) throw std::runtime_error("Landform parameter out of range");
        spec.values[p.name] = value;
    }
    if (take("-sea")) {
        number(spec.sea);
    }
    if (!tail.empty() || spec.name() != name || !(spec.sea >= 0 && spec.sea <= PlanetSpec::mostSea))
        throw std::runtime_error("Use a copied address on a built-in Ray planet");
    if (!spec.sea) throw std::runtime_error("This planet has no sea. Addresses do not encode individual lakes");
    return spec;
}

static QJsonArray spectrum(double speed) {
    QJsonArray table;
    for (double fetch : {100., 250., 500., 1000., 2000., 4000., 8000., 16000., 64000., 500000.}) {
        const Waves waves(speed, 0, fetch, 9.81, Liquid{});
        double total = waves.alongRest + waves.acrossRest, longWaves = 0, height = 0;
        for (const auto& wave : waves.list) {
            const double k = std::hypot(wave.kx, wave.kz), variance = .5 * wave.slope * wave.slope;
            total += variance;
            if (k < M_PI) longWaves += variance; // wavelengths over two metres
            height += variance / (k * k);
        }
        table.append(QJsonArray{fetch, total, longWaves, std::sqrt(height)});
    }
    return table;
}

int main(int argc, char** argv) try {
    if (argc != 3) throw std::runtime_error("Use tools/liquid/fetch.py ADDRESS");
    std::string why;
    const auto place = Place::read(argv[1], &why);
    if (!place) throw std::runtime_error(why);
    bool ok;
    const double speed = QByteArray(argv[2]).toDouble(&ok);
    if (!ok || !(speed >= 0 && speed <= 60)) throw std::runtime_error("Wind speed must be between 0 and 60 m/s");
    const auto planet = planetOf(terrain(place->body));
    const place_math::Axes axes(*place);
    constexpr int side = 320, step = 32;
    QByteArray map(side * side, 0);
    char* cells = map.data();
    constexpr int workers = 4;
    auto sample = [&](int start) {
        for (int row = start; row < side; row += workers) {
            for (int col = 0; col < side; ++col) {
                const double x = (col - side / 2) * step, y = (side / 2 - row) * step;
                Place::Vec p;
                for (int i = 0; i < 3; ++i)
                    p[i] = axes.up[i] * Planet::radius + axes.east[i] * x + axes.north[i] * y;
                const double h = planet.height(land_math::unit(p), step / 2) - planet.seaLevel();
                // Zero is water. Positive bytes shade the relief on land.
                if (h > 0) cells[row * side + col] = static_cast<unsigned char>(std::min(255., 1 + 2 * h));
            }
        }
    };
    std::thread rows[workers];
    for (int i = 0; i < workers; ++i) rows[i] = std::thread(sample, i);
    for (auto& worker : rows) worker.join();
    QJsonObject data{{"map", QString::fromLatin1(map.toBase64())}, {"side", side}, {"step", step},
                     {"heading", place->heading}, {"speed", speed}, {"waves", spectrum(speed)}};
    std::cout << QJsonDocument(data).toJson(QJsonDocument::Compact).constData() << '\n';
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
