// Use the same scalar functions as field/facets.glsl. The independent
// reference integrates a collimated light over the outgoing hemisphere.
#include <algorithm>
#include <cmath>
#include <cstdio>

using std::exp, std::max;
#include "../shaders/includes/field/facet_mask.glsl"

constexpr double pi = 3.14159265358979323846;
static double excess(double mu, double width) {
    const double z = mu / width;
    return width * std::exp(-.5*z*z) / std::sqrt(2*pi) - .5*mu*std::erfc(z/std::sqrt(2.));
}

struct Energy { double viewOnly = 0, reference = 0, shader = 0; };
static Energy reflectance(double degrees, double index, double sx, double sy) {
    const double sun = std::sin(degrees*pi/180), side = std::cos(degrees*pi/180);
    const double sunWidth = side*sx, shadow = excess(sun,sunWidth)/sun;
    Energy sum;
    // Half-normal coordinates keep very narrow highlights resolved. Under
    // reflection dOmega_view = 4 (L.H) dOmega_H and D(H) dOmega_H is
    // Gaussian slope probability divided by N.H. Normalize by incident flux.
    constexpr double step = .05;
    for (int i = -100; i <= 100; ++i) for (int j = -100; j <= 100; ++j) {
        const double x = i*step, y = j*step;
        const double hz = 1/std::sqrt(1+x*x*sx*sx+y*y*sy*sy), hx = x*sx*hz, hy = y*sy*hz;
        const double c = side*hx + sun*hz, view = 2*c*hz-sun;
        if (view <= 0) continue;
        const double width = std::hypot(sx*(2*c*hx-side),sy*(2*c*hy));
        const double g = std::sqrt(index*index-1+c*c);
        const double rs = (c-g)/(c+g), rp = (index*index*c-g)/(index*index*c+g);
        const double fresnel = .5*(rs*rs+rp*rp);
        const double probability = (step*step/(2*pi))*std::exp(-.5*(x*x+y*y));
        const double weight = probability*fresnel*c/(sun*hz);
        const double mask = excess(view,width)/view;
        sum.viewOnly += weight/(1+mask);
        sum.reference += weight/(1+mask+shadow);
        sum.shader += weight*view*facetVisibility(view,width,sun,sunWidth);
    }
    return sum;
}

int main() {
    for (int i = 0; i <= 1000; ++i) {
        const float z = .01f*i;
        if (std::abs(facetExcess(z,1)-excess(z,1)) > .00011) return 1;
    }
    if (facetVisibility(.7f,.15f,-.1f,.5f) || facetVisibility(0,.1f,.2f,.3f)) return 2;
    for (const float v : {.001f,.03f,.25f,.95f}) {
        const float l = .017f;
        const float a = v*facetVisibility(v,.085f,l,.21f), b = l*facetVisibility(l,.21f,v,.085f);
        if (!(a > 0 && a <= 1 && std::abs(a-b) < 1.e-6f)) return 3;
    }
    for (const auto index : {1.309,1.333}) {
        const bool uniform = index == 1.309;
        for (const auto degrees : {.1,.5,1.,2.,5.,10.4,30.,75.}) {
            const auto e = reflectance(degrees,index,uniform ? .06 : .15,uniform ? .06 : .09);
            std::printf("n=%.3f, %5.1f deg, view only %.5f, Smith %.5f, shader %.5f\n",
                        index,degrees,e.viewOnly,e.reference,e.shader);
            if (!(e.shader > 0 && e.shader <= 1 && std::abs(e.shader-e.reference) < .0002)) return 4;
            if (uniform && degrees == 1 && !(e.viewOnly > 1 && std::abs(e.shader-.5803) < .001)) return 5;
            if (uniform && degrees == 10.4 && std::abs(e.shader-e.viewOnly) > .001) return 6;
        }
    }
}
