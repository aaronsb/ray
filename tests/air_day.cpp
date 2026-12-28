// An absorbing column can dim a beam without returning light to the ground.
#include "../src/apps/ray/air_tables.h"
#include <cstdio>

// Independent quadrature on a tangent ray. No lookup coordinates or rise().
static double tangentColumn(double radius, double height) {
    constexpr int samples = 16384;
    const double distance = std::sqrt(AirTables::top * (2 * radius + AirTables::top));
    double sum = 0;
    for (int i = 0; i < samples; ++i) {
        const double h = std::hypot(radius, distance * (i + .5) / samples) - radius;
        sum += std::exp(-h / height);
    }
    return sum * distance / (samples * height);
}

int main() {
    const AirTables vacuum(5.e-6,0.), trace(5.e-6,1.e-6), air(5.e-6);
    const AirTables absorber(parametric::GasColumn{8000,{},{.1,.2,.3}});
    const AirTables colored(parametric::GasColumn{8000,{.1,0.,.3},{0.,.1,0.}});
    for (int c = 0; c < 3; ++c) {
        const double expected = std::exp(-(.1 + .1*c) * (1 - std::exp(-AirTables::top / 8000)));
        if (vacuum.sunlight(1,0)[c] != 1 || std::abs(absorber.sunlight(1,0)[c] - expected) > .001) return 1;
        if (air.sky(-1.01,c) != air.sky(-1,c) || air.sky(1.01,c) != air.sky(1,c)) return 6;
        for (double mu : {-1., -.05, 0., .5, 1.}) {
            if (vacuum.sky(mu,c) != 0 || absorber.sky(mu,c) != 0 || colored.sky(mu,1) != 0) return 2;
        }
        if (!(trace.sky(.5,c) > 0 && trace.sky(.5,c) < air.sky(.5,c)*1.e-4)) return 3;
        if (c != 1 && !(colored.sky(.5,c) > 0)) return 4;
        // Ground reflection is still incident on the volume, even with no air.
        if (!(vacuum.cells[AirTables::wide*AirTables::high+AirTables::bounce-1][c] > 0)) return 5;
    }
    const double radius = 10090199;
    const parametric::GasColumn gas{3159.57,{.018281,.0338442,.0843869},{}};
    const AirTables custom(gas,radius), legacy(gas), dry(5.e-6,0.,radius);
    if (legacy.cells != AirTables(gas,6371000).cells || air.cells != AirTables(5.e-6,1.,6371000).cells) return 7;
    const double tangent = tangentColumn(radius,gas.height);
    for (int c = 0; c < 3; ++c) {
        if (custom.sunlight(1,0)[c] != legacy.sunlight(1,0)[c]) return 8;
        const double expected = std::exp(-gas.depth(c) * tangent);
        const double measured = custom.sunlight(0,0)[c];
        std::printf("Tangent band %d: table %.7g, quadrature %.7g\n",c,measured,expected);
        if (!(std::abs(measured-expected) < .001 && measured < legacy.sunlight(0,0)[c])) return 9;
        // At 2.5 km this beam clears the legacy sphere but hits the larger one.
        if (vacuum.sunlight(-.024,2500)[c] != 1 || dry.sunlight(-.024,2500)[c] != 0 ||
            custom.sunlight(-.024,2500)[c] != 0 || dry.sunlight(0,0)[c] != 1 || dry.sky(.5,c) != 0) return 10;
    }
    std::printf("Diffuse sky at 30 degrees, vacuum %g, trace %g, air %g\n",
                vacuum.sky(.5),trace.sky(.5),air.sky(.5));
}
