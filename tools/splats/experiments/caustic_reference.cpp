// Independent CPU reference for sunlight focused onto the floor of
// scenes/optics/caustics-box.scene. It follows the glass rules documented in
// docs/materials.md but shares no code with Ray: every photon is traced and
// counted on its own, with no light sheet, hash grid or gather kernel.
// Build: c++ -O3 -march=native -std=c++17 -pthread caustic_reference.cpp -o caustic_reference
// Usage: caustic_reference out.bin photons-in-millions [seed]
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <thread>
#include <vector>
struct V { double x, y, z; };
static V operator+(V a, V b) { return {a.x+b.x, a.y+b.y, a.z+b.z}; }
static V operator-(V a, V b) { return {a.x-b.x, a.y-b.y, a.z-b.z}; }
static V operator*(V a, double s) { return {a.x*s, a.y*s, a.z*s}; }
static double dot(V a, V b) { return a.x*b.x + a.y*b.y + a.z*b.z; }
static V unit(V a) { return a * (1/std::sqrt(dot(a,a))); }
static V cross(V a, V b) { return {a.y*b.z-a.z*b.y, a.z*b.x-a.x*b.z, a.x*b.y-a.y*b.x}; }
struct Glass { bool box; V c; double r; double tint[3]; double ior; };
static const Glass glass[] = {
    {false, {0,2,0}, 1.0, {.98,.98,1}, 1.5}, {false, {-3,1.5,2}, .8, {1,.3,.3}, 1.8},
    {false, {3,1.5,2}, .8, {.3,.4,1}, 1.8},  {true, {0,1.5,4}, .6, {.98,.98,1}, 1.5}};
static bool refract(V d, V n, double eta, V& out) { // n opposes d
    const double c = -dot(d,n), k = 1 - eta*eta*(1-c*c);
    if (k < 0) return false;
    out = unit(d*eta + n*(eta*c - std::sqrt(k)));
    return true;
}
static bool enter(const Glass& g, V o, V d, double& t, V& n) {
    const V q = o - g.c;
    if (!g.box) {
        const double b = dot(q,d), h = b*b - dot(q,q) + g.r*g.r;
        if (h < 0) return false;
        t = -b - std::sqrt(h);
        n = (q + d*t) * (1/g.r);
        return t > 1e-3;
    }
    const double qs[3] = {q.x,q.y,q.z}, ds[3] = {d.x,d.y,d.z};
    double lo = -1e30, hi = 1e30; int axis = 0;
    for (int i=0; i<3; ++i) {
        const double a = (-g.r-qs[i])/ds[i], b = (g.r-qs[i])/ds[i];
        if (std::min(a,b) > lo) { lo = std::min(a,b); axis = i; }
        hi = std::min(hi,std::max(a,b));
    }
    if (lo > hi || lo < 1e-3) return false;
    t = lo;
    n = {0,0,0};
    (axis==0 ? n.x : axis==1 ? n.y : n.z) = ds[axis] > 0 ? -1 : 1;
    return true;
}
static double fresnel(double c, double ior) {
    const double r = (1-ior)/(1+ior), r0 = r*r;
    return r0 + (1-r0)*std::pow(1-std::abs(c),5);
}
// Returns the weight of one color channel, or zero if the photon is lost.
static double trace(V o, V d, int channel, V& hit) {
    double w = 1;
    for (int hop=0; hop<4; ++hop) {
        double t = d.y < 0 ? -o.y/d.y : 1e30; const Glass* g = nullptr; V n{};
        for (const auto& s : glass) {
            double ts; V ns;
            if (enter(s,o,d,ts,ns) && ts < t) { t = ts; n = ns; g = &s; }
        }
        if (!g) {
            if (!hop || t > 1e29) return 0; // direct sunlight is not a caustic
            hit = o + d*t;
            return w;
        }
        const double ior = g->ior + (channel-1)*.012;
        V p = o + d*t, in, out;
        if (!refract(d,n,1/ior,in)) return 0;
        V m;
        double length;
        if (!g->box) {
            length = -2*dot(p-g->c,in);
            const V e = p + in*length;
            m = (e-g->c) * (1/g->r);
            const double f = 1 - fresnel(dot(d,n),ior);
            w *= f*f*std::pow(g->tint[channel],length);
            p = e;
        } else {
            const V q = p - g->c; const double qs[3]={q.x,q.y,q.z}, is[3]={in.x,in.y,in.z};
            length = 1e30; int axis = 0;
            for (int i=0; i<3; ++i) {
                const double a = ((is[i]>0 ? g->r : -g->r)-qs[i])/is[i];
                if (a < length) { length = a; axis = i; }
            }
            m = {0,0,0};
            (axis==0 ? m.x : axis==1 ? m.y : m.z) = is[axis] > 0 ? 1 : -1;
            p = p + in*length;
            w *= g->tint[channel]*g->tint[channel];
        }
        if (!refract(in,m*-1,ior,out)) return 0; // Ray drops internal reflections here
        o = p + out*1e-6;
        d = out;
    }
    return 0;
}
int main(int argc, char** argv) {
    if (argc < 3) return 2;
    // Bins of 0.01 units over x -6..4 and z -7..5 (away from the slabs).
    constexpr double x0=-6, z0=-7, cell=.01; constexpr int nx=1000, nz=1200;
    const double photons = atof(argv[2])*1e6;
    const unsigned threads = std::max(1u,std::thread::hardware_concurrency()/2);
    const double az = 45*M_PI/180, el = 50*M_PI/180, disk = std::tan(.53*M_PI/180);
    const V sun = {std::sin(az)*std::cos(el), std::sin(el), std::cos(az)*std::cos(el)};
    const V u = unit(cross(sun,{0,1,0})), v = cross(sun,u), middle = {0,1.7,2};
    const double extent = 5;
    std::vector<std::vector<double>> parts(threads,std::vector<double>(size_t(nx)*nz*3));
    std::vector<std::thread> pool;
    for (unsigned k=0; k<threads; ++k) pool.emplace_back([&,k] {
        // Hash the start of each stream. Starting them a fixed step apart would
        // make every thread repeat its neighbor's photons.
        auto mix = [](uint64_t z) { z=(z^(z>>33))*0xff51afd7ed558ccdull; z=(z^(z>>33))*0xc4ceb9fe1a85ec53ull; return z^(z>>33); };
        uint64_t s = mix(mix(k+1) ^ (0xD1B54A32D192ED03ull*(1+(argc>3?atoi(argv[3]):0))));
        auto rnd = [&] { s += 0x9E3779B97F4A7C15ull; uint64_t z=s; z=(z^(z>>30))*0xBF58476D1CE4E5B9ull;
                         z=(z^(z>>27))*0x94D049BB133111EBull; return ((z^(z>>31))>>11)*0x1p-53; };
        for (uint64_t i=0, n=photons/threads; i<n; ++i) {
            const double r = disk*std::sqrt(rnd()), a = 2*M_PI*rnd();
            const V dir = unit(sun + u*(r*std::cos(a)) + v*(r*std::sin(a)));
            const V o = middle + u*(extent*(2*rnd()-1)) + v*(extent*(2*rnd()-1)) + dir*40;
            for (int c=0; c<3; ++c) {
                V p; const double w = trace(o,dir*-1,c,p);
                if (w <= 0) continue;
                const int ix = std::floor((p.x-x0)/cell), iz = std::floor((p.z-z0)/cell);
                if (ix>=0 && ix<nx && iz>=0 && iz<nz) parts[k][3*(size_t(iz)*nx+ix)+c] += w;
            }
        }
    });
    for (auto& t : pool) t.join();
    // Same intensity, sun color and 0.85 diffuse scale as the scene.
    const double tone[3] = {1.,.98,.92};
    std::vector<float> out(size_t(nx)*nz*3);
    const double scale = 1.5*.85*(2*extent)*(2*extent)/photons/(cell*cell);
    for (size_t i=0; i<out.size(); ++i) { double sum=0; for (auto& p : parts) sum += p[i]; out[i] = sum*scale*tone[i%3]; }
    FILE* f = fopen(argv[1],"wb");
    return f && fwrite(out.data(),4,out.size(),f)==out.size() && !fclose(f) ? 0 : 1;
}
