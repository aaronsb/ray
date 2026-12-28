// An absorbing column can dim a beam without returning light to the ground.
#include "../src/apps/ray/air_tables.h"
#include <cstdio>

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
    std::printf("Diffuse sky at 30 degrees, vacuum %g, trace %g, air %g\n",
                vacuum.sky(.5),trace.sky(.5),air.sky(.5));
}
