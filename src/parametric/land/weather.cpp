#include <algorithm>
#include <stdexcept>
#include "air.h"
#include "landforms.h"

namespace parametric {

// Inspect the entire decoded snapshot once at scene load. A clear
// anchor may still have banks in the inset or a distant upper layer.
bool WeatherGrid::hasClouds() const {
    return !storms.empty() || std::any_of(rows.begin(), rows.end(), [this](const Row& row) {
        return row[0] > 0 || (layered && row[3] > 0 && row[UpperTau] > 0);
    }) || std::any_of(detail.begin(), detail.end(), [](const auto& row) { return row[0] > 0; });
}

// One spherical interpolation stencil for weather columns and the
// cheaper phase-only lookup at inundated mesh vertices.
WeatherGrid::Stencil WeatherGrid::stencil(const std::array<double,3>& up) {
    Stencil out;
    constexpr double scale = 64 / M_PI;
    const double u = std::atan2(up[0],up[2])*scale+128;
    const double v = std::atan2(up[1],std::hypot(up[0],up[2]))*scale+32;
    const int i = int(u), j = std::clamp(int(v),0,63);
    for (int y = 0; y <= 1; ++y)
        for (int x = 0; x <= 1; ++x) {
            const float weight = float((x ? u-i : 1-(u-i))*(y ? v-j : 1-(v-j)));
            out[2*y+x] = {(j+y)*128+(i+x)%128, weight};
        }
    return out;
}

float WeatherGrid::iceFraction(const std::array<double,3>& up) const {
    if (seaIce.empty()) return 0;
    float wet = 0, ice = 0;
    for (auto [i,weight] : stencil(up)) {
        wet += weight*rows[i][15];
        ice += weight*seaIce[i];
    }
    return wet > 0 ? std::min(1.f,ice/wet) : 0.f;
}

WeatherGrid::Row WeatherGrid::at(const std::array<double,3>& up) const {
    if (rows.size() == 1) return rows.front(); // uniform authored sounding
    constexpr double scale = 64 / M_PI;
    Row out{};
    // Interpolate base and thickness over cloud area only. At a coast,
    // interpolate energy and flux over the liquid fraction.
    for (auto [i,weight] : stencil(up)) {
        const auto& a = rows[i];
        for (size_t k = 0; k < out.size(); ++k) {
            const bool lower = k==1 || k==2 || (k>=Tau && k<=Spread);
            const bool upper = k>=UpperBase && k<=UpperTau;
            out[k] += weight*a[k]*(lower ? a[0] : upper ? a[3] : 1.f);
        }
    }
    // Tangent-plane inset, with a quadratic spacing ramp beyond the
    // central 32 cells. Blend radially, independently of the cube faces.
    const double facing = detail.empty() ? 0. : dot(center,up);
    if (facing > .97) {
        const auto offset = [&](const auto& axis) {
            const double q = dot(axis,up)*scale*64/facing;
            const double x = std::abs(q);
            return x <= 16 ? q : std::copysign(14 + 2*std::sqrt(x-15),q);
        };
        const double dx = offset(east), dy = offset(north);
        const double d = std::sqrt(dx*dx + dy*dy);
        if (d < 48) {
            const float t = float(std::min(1., (48-d)/16));
            const float blend = t*t*(3-2*t);
            for (int k=0; k<3; ++k) out[k] *= 1-blend;
            for (int k=Tau; k<=Spread; ++k) out[k] *= 1-blend;
            const int x0 = std::min(95,int(dx+48)), y0 = std::min(95,int(dy+48));
            const double fx = dx+48-x0, fy = dy+48-y0;
            for (int y=0; y<=1; ++y)
                for (int x=0; x<=1; ++x) {
                    const auto& c = detail[(y0+y)*97+x0+x];
                    const float w = blend*c[0]*float((x ? fx : 1-fx)*(y ? fy : 1-fy));
                    out[0] += w;
                    out[1] += w*c[1];
                    out[2] += w*c[2];
                    for (int k=Tau; k<=Spread; ++k) out[k] += w*c[3+k-Tau];
                }
        }
    }
    if (out[0]>0) {
        out[1] /= out[0];
        out[2] /= out[0];
        for (int k=Tau; k<=Spread; ++k) out[k] /= out[0];
    }
    if (out[3]>0) for (int k=UpperBase; k<=UpperTau; ++k) out[k] /= out[3];
    if (out[15]>=.5f) for (int k=10; k<=14; ++k) out[k] /= out[15];
    return out;
}

Weather::Air::Air(int64_t seed, std::shared_ptr<const WeatherGrid> grid, const Planet& planet)
    : seed(seed), planet(planet), grid(std::move(grid)) {
    if (!this->grid || (this->grid->rows.size() != 1 && this->grid->rows.size() != 128 * 65) ||
        (!this->grid->detail.empty() && this->grid->detail.size() != 97 * 97) ||
        (!this->grid->seaIce.empty() && this->grid->seaIce.size() != 128 * 65) ||
        this->grid->storms.size() > 128)
        throw std::invalid_argument("weather requires a complete field");
    for (double wave : {44000., 13500., 4200.}) puffs.emplace_back(seed, wave, 3);
}

Vec Weather::Air::along(const Vec& up) const {
    const auto a = grid->at(up);
    const Vec v{a[4],a[5],a[6]};
    return v-up*dot(up,v);
}

double Weather::Air::wind(int face, const Vec& up) const {
    const auto axes = Planet::axes(face, {0, {}, small3(up), 1, 0});
    const Vec w = along(up);
    return std::atan2(-dot(w, wide(axes[2])), dot(w, wide(axes[0]))) * 180 / M_PI;
}

void Weather::Air::sky(const std::vector<Vec>& up, float* cover, float* thick) const {
    for (size_t k = 0; k < up.size(); ++k) {
        const auto a = grid->at(up[k]);
        cover[k] = a[0];
        if (thick) thick[k] = std::max(1.f, a[2]);
    }
}

// ---- Models

namespace {
// clouds.py explains how a cloud grows: columns of bubbles, with smaller ones
// on their sides. A flat one has many low columns, all alike.
struct Kind { double wide, tall; bool flat; };
constexpr Kind kindsOfCloud[] = {
    {140, 110, false}, {180, 170, false}, {230, 150, false}, {290, 260, false}, {340, 210, false}, {420, 260, false}, {480, 430, false}, {600, 420, false},
    {520, 640, false}, {700, 520, false}, {900, 620, false}, {760, 900, false}, {1000, 760, false}, {1150, 1050, false}, {1300, 800, false}, {900, 1500, false},
    {1150, 1900, false}, {1100, 2500, false}, {1400, 3000, false}, {700, 230, true}, {1000, 270, true}, {1300, 330, true}, {1600, 400, true}, {1900, 480, true}};
constexpr int mostPuffs = 9000, fewestPuffs = 1500;

// What each model hides from above, on a square around its middle.
struct Footprint {
    static constexpr int side = 48;
    float reach = 0;
    std::vector<float> hides = std::vector<float>(side * side);
};
struct Grown {
    std::vector<Weather::Model> models;
    std::vector<Footprint> footprints;
};

// A sampled column has an independent vertical extent and horizontal cover.
// Keep a range of aspect ratios even for broken layers. Stretch the Gaussian
// centers and covariances together before measuring projected extinction.
void shapeColumn(Weather::Model& model, int index, double width, double height) {
    Random rng{tupleHash({index, 157})};
    const double layer = 1 - rules::step(5, 17, index);
    const double stretch = 1 + layer * rng.uniform(.24, .85);
    const double depth = rules::step(13, 21, index);
    const double bend = rng.uniform(-.6, .6);
    const double phase = rng.uniform(0, 2 * M_PI);
    const double spread = rng.uniform(1.1, 2.1);
    model.wide = model.tall = 0;
    for (auto& p : model.puffs) {
        const double x = p.at[0] / width, y = p.at[1] / height, z = p.at[2] / width;
        // Torn edges downwind, with coherent folds through the layer.
        const double ripple = std::sin(5*x + 3*z + phase) + .5*std::sin(11*z - 8*y + phase);
        // Spread the upper lobes downwind and compress their spacing
        // towards the top. Use the same local stretch for their covariance.
        const double outflow = depth * rules::step(.38, .94, y);
        const double cap = 1 + depth*y;
        const double scale[] = {stretch * (1 + spread*outflow), 1 / cap, (1 + outflow) / stretch};
        p.at[0] += float(width * (bend * y + .16*ripple + .26*outflow));
        p.at[1] *= float(1 + (.21 - .12*depth)*ripple);
        p.at[2] += float(width * .14*std::sin(4*x + phase + 2*y));
        for (int i = 0, k = 0; i < 3; ++i) {
            p.at[i] *= float(scale[i]);
            for (int j = i; j < 3; ++j) p.shape[k++] *= float(scale[i]*scale[j]);
        }
        // Avoid an opaque wall where many flattened bubbles overlap.
        p.area *= float((.42 - .34*layer) * (1 + .45*ripple));
        const float radius = 2 * std::sqrt(std::max(p.shape[0], p.shape[5]));
        model.wide = std::max(model.wide, std::hypot(p.at[0], p.at[2]) + radius);
        model.tall = std::max(model.tall, p.at[1] + 2*std::sqrt(p.shape[3]));
    }
}

Weather::Model grow(int index, Footprint& foot) {
    // Put layered forms at the thin end and rising columns at the tall end.
    const auto [wide, tall, flat] = kindsOfCloud[(index + 19) % std::size(kindsOfCloud)];
    Random random{tupleHash({index, 31})};
    struct Bubble { float x, y, z, r; };
    std::vector<Bubble> all, last;
    const auto add = [&](double x, double y, double z, double r) { last.push_back({float(x), float(y), float(z), float(r)}); };
    const int count = flat ? int(1.5 * wide * wide / (.3 * tall * tall)) : 16 + int(random.uniform(0, 8));
    for (int k = 0; k < count; ++k) {
        // A few strong columns share a foot of many low ones.
        const bool strong = !flat && k < 3 + count / 6;
        const double r = wide * std::sqrt(random.uniform()) * (strong ? .42 : .74), around = random.uniform(0, 2 * M_PI);
        const double x = 1.35 * r * std::cos(around), z = .8 * r * std::sin(around), low = 1.15 - .7 * r / wide;
        const double top = tall * (strong ? random.uniform(.6, 1.05) : flat ? random.uniform(.55, 1.1) * low : random.uniform(.16, .42) * low);
        const double size = std::min(wide * random.uniform(.17, .27), (flat ? .8 : .62) * top);
        for (double y = .55 * size; y < top;) {
            const double now = size * (.85 + .45 * y / std::max(top, 1.)) * std::sqrt(std::max(.12, 1 - std::pow(y / top, 3)));
            const double toZ = random.normal(.12 * now), toX = random.normal(.12 * now); // in this order with every compiler
            add(x + y * .22 + toX, y, z + toZ, now);
            y += .62 * now;
        }
    }
    all = last;
    std::vector<Bubble> bodies = last;
    // Buds down to a size that small clouds need to look like clouds.
    const float least = float(std::min(9., wide / 50));
    for (int level = 0; level < 3; ++level) {
        const auto parents = std::move(last);
        last.clear();
        const size_t n = bodies.size();
        std::vector<float> x(n), y(n), z(n), r(n);
        for (size_t k = 0; k < n; ++k) x[k] = bodies[k].x, y[k] = bodies[k].y, z[k] = bodies[k].z, r[k] = .72f * .72f * bodies[k].r * bodies[k].r;
        for (const auto& p : parents)
            for (int k = 0; k < 13 - 4 * level + (level == 2 ? 2 : 0); ++k) {
                // They sit on their parent, more of them above than below.
                const Vec d = unit({random.normal(1), random.normal(1) + .45, random.normal(1)});
                const double out = p.r * random.uniform(.75, 1), small = p.r * random.uniform(.34, .56);
                const float a = float(p.x + d[0] * out), b = float(p.y + d[1] * out), c = float(p.z + d[2] * out);
                if (b <= .25 * small || small <= least) continue;
                // Those deep inside another bubble would not show.
                int inside = 0;
                for (size_t i = 0; i < n; ++i) inside |= (a - x[i]) * (a - x[i]) + (b - y[i]) * (b - y[i]) + (c - z[i]) * (c - z[i]) < r[i];
                if (!inside) add(a, b, c, small);
            }
        all.insert(all.end(), last.begin(), last.end());
        if (!level) bodies.insert(bodies.end(), last.begin(), last.end());
    }
    if (all.size() > mostPuffs) {
        std::stable_sort(all.begin(), all.end(), [](const Bubble& a, const Bubble& b) { return a.r > b.r; });
        all.resize(mostPuffs);
    }
    double middle[2]{}, weight = 0;
    for (const auto& b : all) middle[0] += b.x * b.r * b.r, middle[1] += b.z * b.r * b.r, weight += b.r * b.r;
    Weather::Model out{{}, 0, 0, 0, 0, flat};
    for (auto& b : all) {
        b.x -= float(middle[0] / weight), b.z -= float(middle[1] / weight);
        // Puffs are a little flat, along the surface they roll over. None
        // hangs far below the base.
        const Vec n = unit({b.x + 1e-6, b.y - .3 * tall, b.z + 1e-6});
        const double s = .5 * b.r, low = rules::clip(b.y / (1.9 * s), .35, 1), squash[3] = {1, low, 1};
        const double thick = .028 + .05 * std::exp(-b.r / 40);
        Weather::Puff p{{b.x, b.y, b.z}, {}, float(thick * std::pow(2 * M_PI, 1.5) * s * s * s * low * 1.25 * std::sqrt(.7))};
        for (int k = 0, i = 0; i < 3; ++i)
            for (int j = i; j < 3; ++j) p.shape[k++] = float(s * s * ((i == j ? 1.25 : 0) - .55 * n[i] * n[j]) * squash[i] * squash[j]);
        out.puffs.push_back(p);
        out.wide = std::max(out.wide, std::hypot(b.x, b.z) + b.r), out.tall = std::max(out.tall, b.y + b.r);
    }
    shapeColumn(out, index, wide, tall);
    // The optical depth straight down, then what gets through.
    constexpr int side = Footprint::side;
    const float cell = 2 * out.wide / side;
    std::vector<float> depth(side * side), high(side * side);
    foot.reach = out.wide;
    for (const auto& p : out.puffs) {
        const float a = p.shape[0] + cell * cell / 12, b = p.shape[2], c = p.shape[5] + cell * cell / 12, det = a * c - b * b;
        const float x = (p.at[0] + out.wide) / cell - .5f, z = (p.at[2] + out.wide) / cell - .5f, far = 3 * std::sqrt(std::max(a, c)) / cell;
        for (int j = std::max(0, int(std::ceil(z - far))); j <= std::min(side - 1, int(z + far)); ++j)
            for (int i = std::max(0, int(std::ceil(x - far))); i <= std::min(side - 1, int(x + far)); ++i) {
                const float u = (float(i) - x) * cell, v = (float(j) - z) * cell;
                depth[j * side + i] += p.area / (6.2831853f * std::sqrt(det)) * std::exp(-.5f * (c * u * u - 2 * b * u * v + a * v * v) / det);
                high[j * side + i] = std::max(high[j * side + i], p.at[1] + std::sqrt(p.shape[3]));
            }
    }
    for (int k = 0; k < side * side; ++k) {
        const float hides = foot.hides[k] = 1 - std::exp(-depth[k]);
        out.hidden += hides * cell * cell, out.mean += hides * cell * cell * high[k];
    }
    out.mean /= out.hidden;
    // Space the models logarithmically by measured depth / footprint width.
    // Vertical scaling leaves top-down extinction and coverage unchanged.
    const float ratio = .055f * std::exp2(index * .172f);
    const float y = ratio * std::sqrt(out.hidden) / out.mean;
    for (auto& p : out.puffs) {
        p.at[1] *= y;
        p.shape[1] *= y;
        p.shape[3] *= y*y;
        p.shape[4] *= y;
    }
    out.tall *= y;
    out.mean *= y;
    return out;
}

const Grown& grown() {
    static const Grown all = [] {
        constexpr int count = int(std::size(kindsOfCloud));
        Grown out{std::vector<Weather::Model>(count), std::vector<Footprint>(count)};
        // The large ones first, so that none is left for the end.
        parallel(count, [&](int k) { out.models[count - 1 - k] = grow(count - 1 - k, out.footprints[count - 1 - k]); });
        return out;
    }();
    return all;
}
} // namespace

const std::vector<Weather::Model>& Weather::models() { return grown().models; }

// ---- Single clouds

// Slots along x and z of a tile, each with one cloud at most.
namespace {
constexpr int slotsX = 8, slotsZ = 6;
static_assert(slotsX * slotsZ == Weather::mostClouds);
// They overlap by chance, but less than Poisson says, since each has a slot.
double crowd(double c) { return 1 / (1 + .45 * c); }

// A faint cloud can cover a wide area. Representing its integrated
// extinction with a few opaque banks makes holes and bright pinpoints.
// Cross over to banks around unit through-cloud optical depth. All three
// representations (instances, deck, sheet) use this same partition.
float bankCover(const WeatherGrid::Row& a) {
    return a[0] * float(rules::step(.35, 1.5, a[WeatherGrid::Tau]));
}

// Fade each detail band as a cell approaches its wavelength. Cartesian
// sampling keeps a bank together across cube faces, including at a pole.
std::vector<float> bankContrast(const std::vector<Wave>& waves, const std::vector<Vec>& up, double cell) {
    std::vector<float> weights(up.size());
    for (size_t i = 0; i < up.size(); i += lanes) {
        F3 p{};
        const size_t count = std::min(size_t(lanes), up.size() - i);
        for (size_t j = 0; j < count; ++j) {
            p.x[j] = float(up[i+j][0]);
            p.y[j] = float(up[i+j][1]);
            p.z[j] = float(up[i+j][2]);
        }
        F n{};
        for (const auto& w : waves)
            if (cell < .5*w.wave)
                n += w(p) * float(.68 * (1 - rules::step(.2,.5,cell/w.wave)));
        for (size_t j = 0; j < count; ++j)
            weights[i+j] = n[j] / std::sqrt(.5f + n[j]*n[j]);
    }
    return weights;
}
}

std::vector<Weather::Air::Placed> Weather::Air::placed(const std::vector<Tile>& tiles) const {
    struct Slot { double x, z, area; float size, pick, turn; };
    std::vector<Slot> slots;
    std::vector<Vec> up;
    std::vector<double> winds;
    for (const Tile& t : tiles) {
        Random random{tupleHash({seed, t.face, t.x, t.z, 53})};
        const double n = double(t.count()) / 2, x = (double(t.x) + .5) / n - 1, z = (double(t.z) + .5) / n - 1;
        const auto [e, f] = edges(t.face, x, z, planet.referenceRadius());
        const double area = std::sqrt(dot(cross(e, f), cross(e, f))) / (n * n) / mostClouds;
        winds.push_back(wind(t.face, towards(t.face, x, z)));
        for (int k = 0; k < mostClouds; ++k) {
            const double a = (k % slotsX + random.uniform()) / slotsX, b = (k / slotsX + random.uniform()) / slotsZ;
            slots.push_back({(double(t.x) + a) / n - 1, (double(t.z) + b) / n - 1, area, float(random.uniform()), float(random.uniform()), float(random.normal(14))});
            up.push_back(towards(t.face, slots.back().x, slots.back().z));
        }
    }
    std::vector<float> cover(up.size()), thick(up.size());
    const bool layered = grid->layered;
    if (layered) {
        for (size_t k=0; k<up.size(); ++k) {
            const auto a = grid->at(up[k]);
            cover[k] = bankCover(a);
            // Target an extinction-weighted height. Freed updrafts retain
            // taller lobes while broader crowns occupy the same area budget.
            const float rise = a[WeatherGrid::Free], spread = a[WeatherGrid::Spread];
            const float mean = a[WeatherGrid::Center] * (1 + .25f*rise) / (1 + spread);
            thick[k] = a[2]*mean;
        }
    } else sky(up, cover.data(), thick.data());
    // Redistribute the projected area within each tile before selecting a
    // model. Never move a cloud into a clear column. Larger banks take the
    // place of many small ones even where the requested cover is near one.
    std::vector<double> areas(slots.size());
    const auto contrast = bankContrast(puffs, up, 600);
    for (size_t first = 0; first < slots.size(); first += mostClouds) {
        double budget = 0, total = 0;
        for (size_t k = first; k < first + mostClouds; ++k) {
            const double c = std::min(.985f, cover[k]);
            const double wanted = slots[k].area * -std::log1p(-c) * crowd(c);
            const double size = std::exp(6*(slots[k].size - 1));
            budget += wanted;
            areas[k] = wanted * size * (1 + .95*contrast[k]);
            total += areas[k];
        }
        if (total > 0)
            for (size_t k = first; k < first + mostClouds; ++k)
                areas[k] *= budget / total;
    }
    const auto& models = grown().models;
    std::vector<Placed> out;
    for (size_t k = 0; k < slots.size(); ++k) {
        const Slot& s = slots[k];
        const double smallest = 6e4;
        double area = areas[k];
        float pick = s.pick;
        if (area < smallest) {
            if (area <= 0 || pick * smallest > area) continue;
            pick = float(pick * smallest / area), area = smallest;
        }
        // Of the models that can have this size, those as high as the weather
        // wants them are the most likely.
        float like[std::size(kindsOfCloud)], sum = 0;
        // Column depth specifies the upper envelope. Smaller fragments
        // share its base but need not reach the top of the updraft.
        const float variation = layered ? (.50f + s.size*s.size) : (.18f + .64f*s.size*s.size);
        const float target = std::clamp(thick[k] * variation, 25.f, .90f * std::sqrt(float(area)));
        for (size_t m = 0; m < models.size(); ++m) {
            const float scale = std::sqrt(float(area) / models[m].hidden);
            const float fit = std::log(models[m].mean * scale / target) / .45f;
            const float excess = std::max(0.f, scale * models[m].wide / 5700.f - 1);
            like[m] = sum += std::exp(-fit*fit - 12*excess*excess);
        }
        size_t m = 0;
        if (sum > 0) while (m + 1 < models.size() && like[m] <= pick * sum) ++m;
        else m = area < models[0].hidden ? 0 : models.size() - 1;
        const Tile& t = tiles[k / mostClouds];
        // Clouds lie along the wind, one way or the other.
        float scale = float(std::sqrt(area / models[m].hidden));
        const double clearance = std::max(0., Weather::highest - base(up[k]));
        scale = std::min(scale, float(std::min(7900. / models[m].wide, clearance / models[m].tall)));
        if (scale <= 0) continue;
        out.push_back({int(k / mostClouds), t.face, uint32_t(m), s.x, s.z, up[k], scale,
                       float(winds[k / mostClouds] + s.turn + (s.size > .5 ? 180 : 0))});
    }
    return out;
}

namespace {
// Where the ground ends below a cloud, from some of its heights. It may rise
// higher between them, and more so where they differ much.
struct Ridge {
    double low = 1e30, high = -1e30;
    void add(double y) { low = std::min(low, y), high = std::max(high, y); }
    double top() const { return high + .5 * (high - low) + 100; }
};
} // namespace

std::vector<Weather::Cloud> Weather::clouds(const Tile& tile) const {
    std::vector<Cloud> out;
    if (tile.level != cloudLevel) return out;
    const Vec origin = tile.origin(air->planet.referenceRadius());
    // A whole tile of heights costs as much as a hundred single ones.
    const auto ground = air->planet.surface(tile);
    const auto height = [&](double x, double z) { return ground.heightAt(std::clamp(x - tile.west(), 0., tile.size()), std::clamp(z - tile.north(), 0., tile.size())); };
    for (const auto& p : air->placed({tile})) {
        const double reach = .6 * models()[p.model].wide * p.scale / air->planet.metresPerNominal();
        Ridge ridge;
        for (int k = 0; k < 9; ++k) ridge.add(height(p.x * Planet::side / 2 + (k % 3 - 1) * reach, p.z * Planet::side / 2 + (k / 3 - 1) * reach));
        const double base = std::max(air->base(p.up), ridge.top());
        const float scale = std::min(p.scale, float((highest - base) / models()[p.model].tall));
        if (scale > 0) out.push_back({p.model, small3(p.up * (air->planet.referenceRadius() + base) - origin), small3(p.up), scale, p.turn});
    }
    return out;
}

// ---- Fields of cloud

namespace {
constexpr int rim = 4, broad = Planet::cells + 2 * rim; // cells around a tile that shine into it
using Cells = std::vector<float>;

// A Gaussian of the depth d in its middle hides 2 pi wide^2 times the integral of
// (1 - exp(-t)) / t up to d. This is the other way round: the depth for a share.
double deepOf(double share) {
    static const auto table = [] {
        std::array<double, 512> hides{};
        double sum = 0;
        for (int k = 1; k < 512; ++k) {
            const double t = (k - .5) / 32;
            hides[size_t(k)] = sum += -std::expm1(-t) / t / 32;
        }
        return hides;
    }();
    const auto at = std::lower_bound(table.begin() + 1, table.end() - 1, share);
    const double low = *(at - 1), high = *at;
    return (double(at - table.begin()) - 1 + std::clamp((share - low) / (high - low), 0., 1.)) / 32;
}

// Soft clouds spread over the sides of their cells and would hide more than
// they should. This finds the optical depths that hide as much as wanted.
Cells depthsOf(const Cells& cover) {
    // What reaches two places in each cell from the five around it.
    float share[2][5];
    for (int s = 0; s < 2; ++s)
        for (int d = 0; d < 5; ++d) share[s][d] = std::exp(-.5f * std::pow((d - 2 - (s ? .25f : -.25f)) / softness, 2.f)) / (softness * 2.5066283f);
    Cells depth(cover.size()), rows(2 * cover.size()), hides(cover.size());
    for (size_t k = 0; k < cover.size(); ++k) depth[k] = -std::log(1 - std::min(cover[k], .985f));
    for (int round = 0; round < 2; ++round) {
        for (int j = 0; j < broad; ++j)
            for (int s = 0; s < 2; ++s)
                for (int i = 2; i < broad - 2; ++i) {
                    float sum = 0;
                    for (int d = 0; d < 5; ++d) sum += share[s][d] * depth[j * broad + i + d - 2];
                    rows[(2 * j + s) * broad + i] = sum;
                }
        for (int j = 2; j < broad - 2; ++j)
            for (int i = 2; i < broad - 2; ++i) {
                float sum = 0;
                for (int s = 0; s < 4; ++s) {
                    float t = 0;
                    for (int d = 0; d < 5; ++d) t += share[s >> 1][d] * rows[(2 * (j + d - 2) + (s & 1)) * broad + i];
                    t = std::max(0.f, 1 - t / 256); // exp(-t)
                    for (int k = 0; k < 8; ++k) t *= t;
                    sum += 1 - t;
                }
                hides[j * broad + i] = sum / 4;
            }
        const int in = 3;
        for (int j = in; j < broad - in; ++j)
            for (int i = in; i < broad - in; ++i) {
                float a = 1e-6f, b = 1e-6f;
                for (int v = -1; v < 2; ++v)
                    for (int u = -1; u < 2; ++u) {
                        const int k = (j + v) * broad + i + u;
                        const float w = (u ? 1 : 2) * (v ? 1 : 2);
                        a += w * std::min(cover[k], .985f), b += w * hides[k];
                    }
                depth[j * broad + i] *= std::min(1.5f, a / b * (a / b));
            }
    }
    return depth;
}
} // namespace

// What single clouds hide of the cells of a tile and those around it.
void Weather::Air::paint(const Tile& tile, std::vector<float>& cover, std::vector<float>& thick) const {
    const int span = 1 << (tile.level - cloudLevel), per = tile.level - firstDeck + 2, n = broad * per;
    const int64_t count = Tile{0, cloudLevel}.count();
    std::vector<Tile> tiles;
    for (int64_t z = tile.z * span - 1; z <= (tile.z + 1) * span; ++z)
        for (int64_t x = tile.x * span - 1; x <= (tile.x + 1) * span; ++x) {
            const int64_t a = std::clamp(x, int64_t(0), count - 1), b = std::clamp(z, int64_t(0), count - 1);
            const Tile t{tile.face, cloudLevel, a, b};
            if (a != x && b != z) continue; // three tiles meet at a corner of the cube
            tiles.push_back(a != x ? t.neighbor(x < 0 ? 0 : 1) : b != z ? t.neighbor(z < 0 ? 2 : 3) : t);
        }
    std::vector<float> through(size_t(n) * n, 1), high(size_t(n) * n), sum(size_t(n) * n);
    const double cells = double(tile.count()) * Planet::cells / 2 * per; // for one step across the face
    const double west = (double(tile.x * Planet::cells - rim) * per - cells), north = (double(tile.z * Planet::cells - rim) * per - cells);
    for (const auto& p : placed(tiles)) {
        const auto [x, z] = p.face == tile.face ? std::array{p.x, p.z} : on(tile.face, p.up);
        const auto [e, f] = edges(tile.face, x, z, planet.referenceRadius());
        const auto axes = Planet::axes(p.face, {p.model, {}, small3(p.up), p.scale, p.turn});
        const auto& bank = grown();
        const auto& foot = bank.footprints[p.model];
        const auto& model = bank.models[p.model];
        // Steps through the footprint for one step along x and z.
        const double size = Footprint::side / (2. * foot.reach * p.scale * cells), reach = foot.reach * p.scale * cells;
        const float ux = float(dot(wide(axes[0]), e) * size), uz = float(dot(wide(axes[2]), e) * size), vx = float(dot(wide(axes[0]), f) * size), vz = float(dot(wide(axes[2]), f) * size);
        const double u = x * cells - west - .5, v = z * cells - north - .5, a = reach / std::sqrt(dot(e, e)) * 1.2, b = reach / std::sqrt(dot(f, f)) * 1.2;
        const float tall = model.mean * p.scale;
        for (int j = std::max(0, int(std::ceil(v - b))); j <= std::min(n - 1, int(std::floor(v + b))); ++j)
            for (int i = std::max(0, int(std::ceil(u - a))); i <= std::min(n - 1, int(std::floor(u + a))); ++i) {
                const float du = float(i - u), dv = float(j - v), s = ux * du + vx * dv + Footprint::side / 2, t = uz * du + vz * dv + Footprint::side / 2;
                if (s < 0 || t < 0 || s >= Footprint::side || t >= Footprint::side) continue;
                const float hides = foot.hides[int(t) * Footprint::side + int(s)];
                const size_t k = size_t(j) * n + i;
                through[k] *= 1 - hides, high[k] += hides * tall, sum[k] += hides;
            }
    }
    for (int j = 0; j < broad; ++j)
        for (int i = 0; i < broad; ++i) {
            float hides = 0, top = 0, all = 1e-6f;
            for (int k = 0; k < per * per; ++k) {
                const size_t at = size_t(j * per + k / per) * n + i * per + k % per;
                hides += 1 - through[at], top += high[at], all += sum[at];
            }
            cover[size_t(j) * broad + i] = hides / float(per * per), thick[size_t(j) * broad + i] = top / all;
        }
}

std::vector<Weather::Puff> Weather::deck(const Tile& tile) const {
    std::vector<Puff> out;
    if (tile.level < firstDeck) return out;
    constexpr int cells = Planet::cells;
    Cells cover(size_t(broad) * broad), thick(cover.size());
    const double half = double(tile.count()) * cells / 2; // cells for one step across the face
    const auto middle = [&](double i, double j) { return std::array{(double(tile.x) * cells + i) / half - 1, (double(tile.z) * cells + j) / half - 1}; };
    // At the handoff use the projected footprint of the very same models.
    if (tile.level < 8) air->paint(tile, cover, thick);
    else {
        std::vector<Vec> up;
        for (int j = 0; j < broad; ++j)
            for (int i = 0; i < broad; ++i) {
                const auto [x, z] = middle(i - rim + .5, j - rim + .5);
                up.push_back(towards(tile.face, x, z));
            }
        if (air->grid->layered) {
            for (size_t k = 0; k < up.size(); ++k) {
                const auto a = air->grid->at(up[k]);
                cover[k] = bankCover(a);
                thick[k] = std::max(1.f, a[2]);
            }
        } else air->sky(up, cover.data(), thick.data());
        // Blend projected coverage into the filtered field after the first deck.
        const auto contrast = bankContrast(air->puffs, up, tile.cell());
        Cells nearCover, nearHeight;
        if (tile.level == 8) {
            nearCover.resize(up.size());
            nearHeight.resize(up.size());
            air->paint(tile, nearCover, nearHeight);
        }
        for (size_t k = 0; k < up.size(); ++k) {
            const float c = std::min(.985f, cover[k]);
            // The field already measures projected area. Only individual
            // banks need a correction for overlaps when allocating slots.
            // Vary coverage symmetrically within the available headroom.
            cover[k] = c + .35f*c*(1-c)*contrast[k];
            thick[k] *= .65f + .26f*contrast[k];
            if (!nearCover.empty()) {
                // Each cell now covers four cells of the footprint deck.
                // Keep one cell's worth of detail in the filtered estimate.
                const float a = .25f*nearCover[k], b = .75f*cover[k];
                cover[k] = a + b;
                thick[k] = (a*nearHeight[k] + b*thick[k])/std::max(1e-6f,cover[k]);
            }
        }
    }
    if (*std::max_element(cover.begin(), cover.end()) < clear) return out;
    const Cells depth = depthsOf(cover);
    // How high the bases lie, on a coarser grid. Mountains lift the clouds
    // around them too.
    constexpr int grid = 16, wider = grid + 3;
    std::array<double, wider * wider> ground, base;
    const auto inside = air->planet.surface(tile);
    for (int k = 0; k < wider * wider; ++k) {
        const auto [x, z] = middle((k % wider - 1) * double(cells / grid), (k / wider - 1) * double(cells / grid));
        const Vec up = towards(tile.face, x, z);
        const int i = k % wider - 1, j = k / wider - 1, step = cells / grid;
        ground[k] = i >= 0 && j >= 0 && i <= grid && j <= grid ? inside.height[size_t(j * step) * (cells + 1) + i * step] : air->planet.surface(up, tile.cell());
        base[k] = air->base(up);
    }
    for (int j = 1; j < wider - 1; ++j)
        for (int i = 1; i < wider - 1; ++i) {
            Ridge ridge;
            for (int k = 0; k < 9; ++k) ridge.add(ground[(j + k / 3 - 1) * wider + i + k % 3 - 1]);
            base[j * wider + i] = std::max(base[j * wider + i], ridge.top());
        }
    const Vec origin = tile.origin(air->planet.referenceRadius());
    for (int j = 0; j < cells; ++j)
        for (int i = 0; i < cells; ++i) {
            const size_t k = size_t(j + rim) * broad + i + rim;
            if (cover[k] < clear) continue;
            // In a closed deck each cell is as wide as its distance to the next.
            // Where the sky is broken it is a smaller and denser piece that hides
            // as much, near its neighbors with more cloud, so that fields of cloud
            // have edges. Its place differs from cell to cell, or the grid would
            // show from far away. The cell decides that, whatever tile it is in.
            const float c = std::min(cover[k], .985f), closed = float(rules::step(.60, .95, c));
            const double wide = (1 - closed) * std::clamp(std::sqrt(c / 7.), .16, .45) + closed * softness, room = 2 * M_PI * wide * wide;
            Random own{tupleHash({air->seed, tile.face, tile.x * cells + i, tile.z * cells + j, tile.level, 71})};
            const double loose = 1 - .75 * closed, sideX = own.uniform(-.5, .5) * loose, sideZ = own.uniform(-.5, .5) * loose; // over the whole cell, or its period would stay
            const double toX = std::clamp(.35 * double(cover[k + 1] - cover[k - 1]), -.25, .25) * loose, toZ = std::clamp(.35 * double(cover[k + broad] - cover[k - broad]), -.25, .25) * loose;
            const double off = i + .5 + sideX + toX, down = j + .5 + sideZ + toZ;
            const auto [x, z] = middle(off, down);
            auto [e, f] = edges(tile.face, x, z, air->planet.referenceRadius());
            e = e * (1 / half), f = f * (1 / half);
            const Vec up = towards(tile.face, x, z), n = cross(e, f);
            const double amount = (1 - closed) * room * deepOf(c / room) + closed * depth[k];
            const double u = (i + .5) * grid / cells, v = (j + .5) * grid / cells, a = u - int(u), b = v - int(v);
            const double* h = &base[(int(v) + 1) * wider + int(u) + 1];
            const double interpolated = (h[0] * (1 - a) + h[1] * a) * (1 - b) + (h[wider] * (1 - a) + h[wider + 1] * a) * b;
            // A narrow summit can fall between coarse ridge samples.
            // Reuse the resident mesh at the actual jittered centre.
            const double low = std::max(interpolated, 100 + inside.heightAt(
                std::clamp(off, 0., double(cells)) * tile.cell(),
                std::clamp(down, 0., double(cells)) * tile.cell()));
            // A slab of cloud is as thick as a bell curve that is .29 as wide.
            const double tall = std::min(double(thick[k]), highest - low);
            if (tall <= 0) continue;
            const double s = wide * wide * std::exp(own.normal(.12) * loose);
            Puff p{{}, {}, float(amount * std::sqrt(dot(n, n)))};
            const Small at = small3(up * (air->planet.referenceRadius() + low + tall / 2) - origin);
            for (int q = 0, c = 0; c < 3; ++c) {
                p.at[c] = at[c];
                for (int d = c; d < 3; ++d) p.shape[q++] = float(s * (e[c] * e[d] + f[c] * f[d]) + .29 * .29 * tall * tall * up[c] * up[d]);
            }
            out.push_back(p);
        }
    return out;
}

// ---- Weather

Weather::Weather(int64_t seed, std::shared_ptr<const WeatherGrid> grid, const Planet& planet)
    : air(std::make_shared<const Air>(seed, std::move(grid), planet)) {}

const char* Weather::name(Genus g) {
    constexpr const char* names[genera] = {"cirrus", "cirrocumulus", "cirrostratus", "altocumulus", "altostratus", "nimbostratus", "stratocumulus", "stratus", "cumulus", "cumulonimbus"};
    return names[g];
}

Weather::Vec Weather::along(const Vec& direction) const {
    const Vec up = unit(direction);
    if (const auto& grid = air->grid; grid->layered) {
        const auto a = grid->at(up);
        const Vec v{a[WeatherGrid::WindX],a[WeatherGrid::WindY],a[WeatherGrid::WindZ]};
        const Vec tangent = v - up * dot(up, v);
        if (dot(tangent, tangent) > 1e-12) return unit(tangent);
        return unit(cross(up, std::abs(up[1]) < .9 ? Vec{0,1,0} : Vec{1,0,0}));
    }
    const Vec v = air->along(up);
    return v * (1 / std::sqrt(dot(v, v) + 1e-30));
}
void Weather::columns(const std::vector<Vec>& up, double, Column* out, unsigned wanted) const {
    const auto& grid = *air->grid;
    for (size_t k = 0; k < up.size(); ++k) {
        out[k] = {};
        if (!grid.layered || !(wanted & ((1u<<Upper) | (1u<<Lower)))) continue;
        const auto a = grid.at(up[k]);
        if (wanted & (1u<<Lower)) {
            const float banks = bankCover(a);
            if (banks < a[0] && a[2] > 0) {
                // Projected cover was weighted once on input. Split the
                // transmission so (1-banks)*exp(-depth) equals 1-cover.
                const float depth = -std::log1p(-(a[0]-banks)/(1-banks));
                out[k].layers[Lower] = {Stratus,1,a[1],a[1]+a[2],depth,grid.substances[0]};
            }
        }
        if (!(wanted & (1u<<Upper))) continue;
        const float base = a[WeatherGrid::UpperBase];
        out[k].layers[Upper] = {Cirrus,a[3],base,base+a[WeatherGrid::UpperDepth],
                                a[WeatherGrid::UpperTau],grid.substances[1]};
    }
}


double Weather::cover(const Vec& place, double cell) const {
    // A wide cell is the mean of smaller ones.
    const Vec up = unit(place), e = unit(cross(up, std::abs(up[1]) < .9 ? Vec{0, 1, 0} : Vec{1, 0, 0})), f = cross(up, e);
    const int n = int(rules::clip(std::ceil(cell / 10000), 1, 16));
    std::vector<Vec> places;
    for (int k = 0; k < n * n; ++k)
        places.push_back(unit(up + (e * ((k % n + .5) / n - .5) + f * ((k / n + .5) / n - .5)) * (cell / air->planet.referenceRadius())));
    std::vector<float> all(places.size());
    air->sky(places, all.data(), nullptr);
    double sum = 0;
    for (float c : all) sum += c;
    return sum / double(n * n);
}

void Weather::covers(const std::vector<Vec>& up, double, float* cover, float* thick) const { air->sky(up, cover, thick); }

} // namespace parametric
