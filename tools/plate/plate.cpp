// plate: a small picture of one body, nearly full, from the data that `system`
// prints. No window, no graphics card, no file but the picture.
//
//   system 190 | plate p4 [192] > p4.png
//
// What a look rests on stands beside it: a known formula, or plain odds. Odds
// are a function of the star's seed, the body's name and a word, so a body
// always looks the same and nothing is set by hand for one of them.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <map>
#include <string>
#include <vector>

using V = std::array<double, 3>;
static V operator+(V a, const V& b) { for (int k = 0; k < 3; ++k) a[k] += b[k]; return a; }
static V operator-(V a, const V& b) { for (int k = 0; k < 3; ++k) a[k] -= b[k]; return a; }
static V operator*(V a, const V& b) { for (int k = 0; k < 3; ++k) a[k] *= b[k]; return a; }
static V operator*(V a, double s) { for (double& x : a) x *= s; return a; }
static double dot(const V& a, const V& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
static V unit(const V& a) { return a * (1 / std::sqrt(dot(a, a))); }
static V mix(const V& a, const V& b, double t) { return a * (1 - t) + b * t; }
static double ramp(double a, double b, double x) { const double t = std::clamp((x - a) / (b - a), 0., 1.); return t * t * (3 - 2 * t); }

// ---- The data. A line is a flat object, and a property is bare or an object
// whose "value" counts. That is all this has to read.
struct Body {
    std::map<std::string, std::string> words;
    std::string word(const std::string& key) const { const auto i = words.find(key); return i == words.end() ? "" : i->second; }
    double number(const std::string& key, double other) const {
        const std::string w = word(key);
        char* end = nullptr;
        const double x = std::strtod(w.c_str(), &end);
        return w.empty() || end == w.c_str() || !std::isfinite(x) ? other : x;
    }
    std::vector<double> list(const std::string& key) const { // [260, 263, ...], or nothing if it is anything else
        const std::string w = word(key);
        std::vector<double> out;
        for (size_t at = 1; w.size() > 1 && w[0] == '[' && at < w.size();) {
            char* end = nullptr;
            const double x = std::strtod(w.c_str() + at, &end);
            if (end == w.c_str() + at || !std::isfinite(x)) return {};
            out.push_back(x), at = size_t(end - w.c_str());
            while (at < w.size() && (w[at] == ' ' || w[at] == ',')) ++at;
            if (at < w.size() && w[at] == ']') return out;
        }
        return {};
    }
};
static Body read(const std::string& line) {
    Body body;
    size_t at = 0;
    const auto skip = [&] { while (at < line.size() && (line[at] == ' ' || line[at] == ',' || line[at] == ':' || line[at] == '\t')) ++at; };
    const auto token = [&] {
        std::string out;
        if (at < line.size() && line[at] == '[') {
            // A list comes as it stands, see list(). Most are not needed here.
            const size_t begins = at;
            bool quoted = false;
            for (int deep = 0; at < line.size();) {
                const char c = line[at++];
                if (quoted && c == '\\') ++at;
                else if (c == '"') quoted = !quoted;
                else if (!quoted && c == '[') ++deep;
                else if (!quoted && c == ']' && !--deep) break;
            }
            at = std::min(at, line.size());
            out = line.substr(begins, at - begins);
        } else if (at < line.size() && line[at] == '"') {
            for (++at; at < line.size() && line[at] != '"'; ++at) out += line[at] == '\\' && at + 1 < line.size() ? line[++at] : line[at];
            ++at;
        } else while (at < line.size() && line[at] != ',' && line[at] != '}' && line[at] != ' ') out += line[at++];
        return out == "null" ? std::string() : out;
    };
    std::string outer;
    int depth = 0;
    while (skip(), at < line.size()) {
        if (line[at] == '{') { ++depth, ++at; continue; }
        if (line[at] == '}') { --depth, ++at; continue; }
        const std::string key = token();
        skip();
        if (at < line.size() && line[at] == '{') { outer = key; continue; }
        const size_t before = at;
        const std::string value = token();
        if (at == before) break; // not what this can read
        if (depth == 1) body.words[key] = value;
        else if (key == "value") body.words[outer] = value;
        else if (key == "unit") body.words[outer + " unit"] = value;
    }
    return body;
}

// ---- Odds and noise
static uint64_t stir(uint64_t x) { x += 0x9e3779b97f4a7c15; x = (x ^ x >> 30) * 0xbf58476d1ce4e5b9; x = (x ^ x >> 27) * 0x94d049bb133111eb; return x ^ x >> 31; }
struct Odds {
    uint64_t seed;
    double operator()(const std::string& what, int which = 0) const { // from 0 to 1
        uint64_t h = seed;
        for (const char c : what) h = stir(h ^ uint8_t(c));
        return double(stir(h ^ uint64_t(which) * 0x9e37) >> 11) / 9007199254740992.;
    }
    V way(const std::string& what, int which) const { // evenly over the ball
        const double z = 2 * (*this)(what + ".z", which) - 1, a = 2 * M_PI * (*this)(what + ".a", which), r = std::sqrt(1 - z * z);
        return {r * std::cos(a), z, r * std::sin(a)};
    }
};
static double noise(const V& p, uint64_t seed) {
    const int64_t i[3] = {int64_t(std::floor(p[0])), int64_t(std::floor(p[1])), int64_t(std::floor(p[2]))};
    double f[3], sum = 0;
    for (int k = 0; k < 3; ++k) { const double t = p[k] - double(i[k]); f[k] = t * t * (3 - 2 * t); }
    for (int c = 0; c < 8; ++c) {
        uint64_t h = seed;
        double w = 1;
        for (int k = 0; k < 3; ++k) h = (h ^ uint64_t(i[k] + (c >> k & 1))) * 0x9e3779b97f4a7c15, h ^= h >> 29, w *= c >> k & 1 ? f[k] : 1 - f[k];
        sum += w * double(h * 0xbf58476d1ce4e5b9 >> 11) / 4503599627370496.;
    }
    return sum - 1; // from -1 to 1
}
static double rough(V p, int octaves, uint64_t seed) {
    double sum = 0, part = .5;
    for (int k = 0; k < octaves; ++k, part *= .5, p = p * 2.03) sum += part * noise(p, seed + k);
    return sum;
}

// ---- Light
static V fromHex(const std::string& s) {
    unsigned c = 0xffffff;
    if (s.size() == 7) std::sscanf(s.c_str() + 1, "%x", &c);
    V out;
    for (int k = 0; k < 3; ++k) out[k] = std::pow(double(c >> (16 - 8 * k) & 255) / 255, 2.2);
    return out;
}
// The mean light over a year at a latitude, 1 for the mean of the ball. Beyond
// a tilt of 54 degrees the poles get more than the equator (Ward 1974).
static double yearly(double height, double tilt) {
    double sum = 0;
    const double cosine = std::sqrt(std::max(0., 1 - height * height));
    constexpr int seasons = 24;
    for (int s = 0; s < seasons; ++s) {
        const double sine = std::sin(tilt) * std::sin(2 * M_PI * (s + .5) / seasons), side = std::sqrt(1 - sine * sine);
        const double a = height * sine, b = cosine * side, t = b < 1e-9 ? (a > 0 ? 2. : -2.) : a / b;
        const double half = t >= 1 ? M_PI : t <= -1 ? 0 : std::acos(-t);
        sum += (half * a + std::sin(half) * b) / M_PI;
    }
    return 4 * sum / seasons;
}

// Air holds back some warmth. How much is not known without its mix, so this
// stands for all, as on Earth.
constexpr double fromAir = 33;

struct Crater { V at; double wide, deep, bright; };
struct Look {
    const Body& body;
    Odds odds;
    uint64_t grain;
    std::string made, state; // state: what the data says of water
    double warmth, tilt, flat = 0, age, water = 0, level = -9, bands = 0;
    bool air, hot, icy; // icy: ice lies outside
    bool veiled = false; // clouds all around
    double thick = 1;    // how much the edge of the air shows, 1 for ours
    // From the climate, if the data have one: warmth in K from the south pole to the
    // north, both included, and the shares of the ball under ice and cloud.
    std::vector<double> warm;
    double white = 0, cloud = 0, freezes = 271, thins = 9, haze = 0, meters = 1, lapse = 0;
    bool known = false, loose = false; // loose: its years do not repeat
    std::vector<Crater> craters;
    std::vector<V> cracks; // the axes of the great circles that they follow
    V pale{}, dark{};

    Look(const Body& b, const Body& star, uint64_t seed) : body(b), odds{seed}, grain(stir(seed)), made(b.word("class")) {
        warmth = b.number("balance", 250), tilt = b.number("tilt", 0) * M_PI / 180, age = star.number("age", 4.5);
        air = b.word("air") == "can stay", hot = std::abs(b.number("day", 0) / 24 / b.number("period", 1e9) - 1) < .01;
        // Ice is light and rises. A few parts in a hundred cover a cold body of
        // rock, as on Europa.
        const double ice = b.number("ice", 0);
        icy = made != "rock" || (ice > .02 && warmth < 170);
        // Flattened by its turning: Radau and Darwin, with the share of the
        // moment of inertia of Jupiter for hulls of gas and of Earth for the rest.
        const double radius = b.number("radius", 1) * 6.371e6, turn = 2 * M_PI / (3600 * std::max(1., b.number("day", 1e6))), pull = turn * turn * radius / std::max(.01, b.number("gravity", 9.8));
        // A thick air of carbon dioxide has clouds all around, if Venus is a rule.
        // One case is no rule, so this counts as a guess.
        const double pressure = b.number("pressure", 1);
        veiled = air && !icy && pressure > 10 && b.number("carbon-dioxide", 0) > .5;
        // Above clouds all around about a tenth of a bar is left, as over Venus.
        thick = air ? std::min(1.3, std::pow(std::max(0., veiled ? .1 : pressure), .25)) : 0;
        // Where the model of the climate does not hold there are no numbers, and the
        // guess for a body without a climate stays.
        known = air && !veiled && b.list("latitudes").size() > 1;
        if (known) warm = b.list("latitudes"), white = b.number("white", 0), cloud = std::clamp(b.number("cloud", 0), 0., 1.);
        loose = known && (b.word("settled") == "false" || b.word("settled") == "no");
        lapse = .0065 * b.number("gravity", 9.8) / 9.8; // K per meter: grows with the pull
        // Sunlight makes orange haze from methane, if there is more than a tenth as
        // much of it as of carbon dioxide (Trainer and others 2006).
        const double methane = b.number("methane", 0);
        if (air && !veiled) haze = std::min(1., pressure) * ramp(.1, 1, methane / std::max(1e-9, b.number("carbon-dioxide", 0))) * ramp(1e-4, 1e-2, methane);
        const bool gas = made == "giant" || made == "hulled";
        flat = std::min(.4, 2.5 * pull / (1 + 6.25 * std::pow(1 - 1.5 * (gas ? .26 : .33), 2)));
        // Jets as wide as eddies grow on a turning ball (Rhines 1975). The wind
        // is drawn between 20 and 150 m/s, as measured on the giants of the Sun.
        if (gas) bands = std::clamp(radius * std::sqrt(2 * turn * .7 / radius / (2 * 20 * std::pow(7.5, odds("wind")))), 1.5, 30.);
        if (gas) gasColors();
        else solid();
    }

    // What one sees, but no data says. Odds for single craters or clouds do not
    // count, only what decides about the whole look.
    std::string guessed() const {
        if (bands > 0) return "wind";
        std::string out;
        const auto add = [&](bool so, const char* what) { if (so) out += (out.empty() ? "" : ", ") + std::string(what); };
        add(air && icy && !known, "frost");
        add(loose, "climate");
        if (air && !icy && !veiled) {
            add(!known && (state.empty() || state == "may be liquid"), "warmth from air");
            add(state != "boils away" && body.word("sea").empty() && (water > 1 || body.word("ice").empty()), "depth of the water");
        }
        add(veiled || (air && !icy && !known), "clouds");
        add(haze > .05, "haze");
        return out;
    }

    void gasColors() {
        // By what clouds at that warmth: ammonia, water, nothing, dust of rock
        // (Sudarsky and others 2000). Methane takes the red away where it
        // is colder than on Saturn, with 81 K, as on Uranus with 58.
        const struct { double warm; V pale, dark; } row[] = {
            {45, {.30, .52, .72}, {.20, .42, .68}}, {62, {.55, .72, .74}, {.44, .64, .70}}, {82, {.86, .76, .56}, {.70, .54, .33}}, {125, {.88, .80, .66}, {.56, .36, .20}},
            {170, {.86, .84, .78}, {.62, .50, .36}}, {260, {.90, .91, .92}, {.70, .74, .78}}, {400, {.30, .40, .58}, {.17, .26, .45}}, {800, {.20, .22, .30}, {.12, .13, .19}}, {1400, {.25, .20, .19}, {.14, .10, .10}}, {2000, {.42, .32, .26}, {.28, .19, .15}}};
        constexpr int count = sizeof row / sizeof *row;
        int k = 0;
        while (k < count - 2 && warmth > row[k + 1].warm) ++k;
        const double t = std::clamp((warmth - row[k].warm) / (row[k + 1].warm - row[k].warm), 0., 1.);
        pale = mix(row[k].pale, row[k + 1].pale, t), dark = mix(row[k].dark, row[k + 1].dark, t);
        // A thin hull below a haze shows little of what moves in it.
        if (made == "hulled") pale = mix(pale, {.74, .74, .72}, warmth > 75 ? .45 : .15), dark = mix(pale, dark, .35);
    }

    void solid() {
        const double iron = body.number("iron", .3), mine = odds("hue");
        if (!icy) {
            // Basalt and dust, darker with more iron, brown where air has let it rust.
            const V gray = mix(V{.20, .185, .17}, V{.12, .11, .10}, std::clamp(iron * 1.5, 0., 1.)), brown{.21, .155, .11};
            pale = mix(gray, brown, air ? .5 + .4 * mine : .6 * mine), dark = pale * .55;
            if (air) pale = mix(pale, {.36, .24, .14}, .5);
        } else {
            // Ice with the dark dust of its rock. Old ice in strong cold turns red
            // under the light of its star, as on Pluto.
            const double clean = std::clamp(1.3 * (made == "rock" ? .5 : body.number("ice", .4)) + .35 * (mine - .5), .1, 1.);
            pale = mix(V{.36, .33, .30}, V{.74, .76, .78}, clean), dark = mix(pale * .5, V{.42, .24, .15}, warmth < 70 ? .6 * odds("red") : .12);
        }
        // Craters: as many as the age has left. Air and a young surface wipe them away.
        const double worn = air ? .12 : 1, fresh = !icy ? 1 : .25 + .75 * odds("old ice");
        const int count = int(260 * std::clamp(age / 4.5, .1, 2.) * worn * fresh);
        for (int k = 0; k < count; ++k) {
            // The number above a size falls with its square.
            const double wide = std::min(.33, .022 / std::sqrt(std::max(1e-4, odds("crater", k))));
            craters.push_back({odds.way("crater", k), wide, wide > .12 ? .14 : .27, odds("rays", k) < .035 && wide < .1 ? .5 : 0});
        }
        if (icy && !air) for (int k = 0; k < int(3 + 16 * odds("cracks") * (body.word("kind") == "moon" ? 1 : .5)); ++k) cracks.push_back(odds.way("crack", k));
        // What water does on the ground the data may say, by the light alone. A
        // climate knows more, so it goes before the word `frozen`. If not, the light and
        // the warmth of the air tell. Held as steam it covers no ground.
        state = body.word("water");
        if (state.empty() && warmth + fromAir > 373) state = "boils away";
        std::vector<double> heights;
        if (air && !veiled) {
            for (int k = 0; k < 3000; ++k) heights.push_back(land(odds.way("sound", k)));
            std::sort(heights.begin(), heights.end());
            // From the lowest to the highest ground of the ball there are about 12 km.
            meters = 12000 / std::max(.1, heights.back() - heights.front());
        }
        // Water as deep as its share of the body makes it, in the lowest places.
        // No data says how much of it lies outside, so all of it does here.
        if (!icy && !heights.empty() && state != "boils away") {
            water = body.number("ice", 0) * body.number("mass", 1) * 5.97e24 / (4 * M_PI * std::pow(body.number("radius", 1) * 6.371e6, 2) * 1000); // meters
            double held = 0;
            size_t k = 0;
            while (k + 1 < heights.size() && held < water) ++k, held += double(k) / double(heights.size()) * (heights[k] - heights[k - 1]) * meters;
            level = water > 1 ? heights[k] : -9;
            const double sea = body.number("sea", -1);
            if (sea >= 0) level = sea <= 0 ? -9 : heights[std::min(heights.size() - 1, size_t(sea * double(heights.size())))], water = sea > 0 ? std::max(water, 2.) : 0;
        }
        // The limits of ice and cloud are set so that they cover the share that the
        // climate gives them. Where they lie follows from the warmth and from odds.
        const auto limit = [&](double share, auto value) {
            std::vector<double> all;
            for (int k = 0; k < 3000; ++k) all.push_back(value(odds.way("sound", k)));
            std::sort(all.begin(), all.end());
            return share <= 0 ? all.front() - 1 : share >= 1 ? all.back() + 1 : all[size_t(share * 2999)];
        };
        if (known) freezes = limit(white, [&](const V& p) { return cold(p, land(p)); });
        if (cloud > 0) thins = -limit(cloud, [&](const V& p) { return -sky(p); });
    }
    // How warm a place is for ice: lower on heights, and water freezes later.
    double cold(const V& p, double rock) const {
        const double at = std::clamp((std::asin(std::clamp(p[1], -1., 1.)) / M_PI + .5) * double(warm.size() - 1), 0., double(warm.size()) - 1.001);
        const double t = warm[size_t(at)] + (at - std::floor(at)) * (warm[size_t(at) + 1] - warm[size_t(at)]);
        return t + 9 * rough(p * 4, 4, grain + 50) + (rock < level ? 4 : -lapse * std::max(0., rock - std::max(level, -2.)) * meters);
    }
    // Where clouds are likely: drawn out along the turning, and wound up.
    double sky(const V& p) const {
        const V q{p[0], p[1] * 1.9, p[2]}, bend{noise(q * 2.3, grain + 110), noise(q * 2.3, grain + 111), noise(q * 2.3, grain + 112)};
        return rough(q * 2.1 + bend * .8, 6, grain + 113);
    }
    double clouded(const V& p) const { return cloud > 0 ? .95 * ramp(thins - .10, thins + .14, sky(p)) : 0; }

    double land(const V& p) const {
        const V bend{noise(p * 1.7, grain + 90), noise(p * 1.7, grain + 91), noise(p * 1.7, grain + 92)};
        return rough(p * 1.6 + bend * .2, 6, grain); // more would fold the ground over itself
    }

    // How deep a place lies in craters, below 0, or how high on their edges.
    double cratered(const V& p) const {
        double h = 0;
        for (const auto& c : craters) {
            const double near = dot(p, c.at);
            if (near < 1 - 1.3 * c.wide * c.wide) continue;
            const double r = std::sqrt(std::max(0., 2 - 2 * near)) / c.wide;
            h += c.deep * c.wide * (r < 1 ? 1.6 * (r * r - 1) + .35 : .35 * std::exp(-9 * (r - 1) * (r - 1) - 3 * (r - 1)));
        }
        return h;
    }
    double height(const V& p) const { return cratered(p) + (air ? .10 * std::max(land(p), level) : !icy ? .05 * rough(p * 2.2, 6, grain + 20) : .035 * rough(p * 3, 6, grain + 20)); }

    // What a place sends back of the light. The axis of the ball is its y.
    V color(const V& p, double toStar, double& smooth) const {
        smooth = 0;
        if (veiled) {
            // Drops of acid, pale yellow, drawn out along the turning.
            smooth = 1;
            return V{.80, .72, .53} * (1 + .16 * rough({p[0] * 1.6, p[1] * 5 + .8 * std::abs(p[0]), p[2] * 1.6}, 4, grain + 95));
        }
        return bands > 0 ? gas(p) : ground(p, toStar, smooth);
    }

    V gas(const V& p) const {
        const double angle = std::asin(std::clamp(p[1], -1., 1.)), swirl = made == "giant" ? 1 : .4;
        const double turned = angle + swirl * (.7 / bands) * rough({p[0] * 2.5, p[1] * 9, p[2] * 2.5}, 5, grain);
        double tone = .5 + .5 * std::sin(turned * bands + 6 * odds("phase")) * std::cos(turned * bands * .43 + 6 * odds("beat"));
        tone = std::clamp(tone + .35 * swirl * rough({p[0] * 3, p[1] * bands * 2.2, p[2] * 3}, 4, grain + 7), 0., 1.);
        V c = mix(dark, pale, tone) * (1 - .22 * ramp(.75, 1.4, std::abs(angle)));
        // A storm that lasts, on about one giant in two.
        if (made == "giant" && odds("storm") < .5) {
            const double at = (odds("storm.y") - .5) * 1.2, x = std::atan2(p[0], p[2]) - (odds("storm.x") - .5) * 1.4, wide = 1.1 / bands, r = std::hypot(x * std::cos(angle) / (1.9 * wide), (angle - at) / wide);
            // Pale from fresh cloud, or dark. Why the one on Jupiter is red nobody knows.
            c = mix(c, odds("storm.pale") < .6 ? pale * 1.15 : dark * .75, .8 * (1 - ramp(.55, 1., r)));
        }
        return c;
    }

    V ground(const V& p, double toStar, double& smooth) const {
        const double patch = .5 + 1.1 * rough(p * 1.8, 5, grain + 40);
        V c = mix(dark, pale, std::clamp(.25 + .75 * patch + .5 * rough(p * 9, 3, grain + 41), 0., 1.));
        for (const auto& k : craters) {
            if (k.bright == 0) continue;
            const double r = std::sqrt(std::max(0., 2 - 2 * dot(p, k.at))) / k.wide;
            if (r < 7 && r > 1e-6) c = mix(c, pale * 1.5, k.bright * std::clamp(1.1 - r / 6 + (r > 1.2 ? 1.3 * noise(unit(p - k.at) * 5, grain + 60) - .2 : 0), 0., 1.));
        }
        for (const auto& axis : cracks) {
            const double off = std::abs(dot(p, axis) + .05 * rough(p * 4, 3, grain + 70)), far = noise(p * 1.3 + axis * 5, grain + 71);
            c = mix(c, dark * .75, .7 * ramp(-.1, .3, far) * (1 - ramp(.004, .016, off)));
        }
        if (!icy && hot) {
            // One side always faces the star. Where the light alone keeps rock
            // above 1400 K it is melted, dark and smooth. It glows, but at 1700 K
            // with less than a hundredth of the light that falls on it.
            smooth = ramp(1330, 1470, warmth * std::sqrt(2.) * std::pow(std::max(0., toStar), .25) + 60 * rough(p * 5, 3, grain + 80));
            // Rafts of crust that has cooled a little, with darker melt between.
            const double raft = std::abs(noise(p * 6, grain + 81) + .5 * noise(p * 13, grain + 82));
            c = mix(c, V{.075, .062, .057} * (.5 + ramp(.02, .3, raft)), smooth);
        }
        if (!air) return c;
        const double sunny = std::pow(std::max(.02, yearly(p[1], tilt)), .25);
        const V ice{.72, .75, .78};
        // Frost of the air itself, where the climate has it or the year is darkest.
        if (icy) return mix(c, ice * 1.1, .75 * (known ? 1 - ramp(269.5, 272.5, 271 + cold(p, land(p)) - freezes) : 1 - ramp(.94, 1.02, sunny + .08 * rough(p * 3, 4, grain + 51))));
        // Without a climate in the data: air carries warmth to the poles.
        const double rock = land(p), here = known ? 271 + cold(p, rock) - freezes : (warmth + fromAir) * (1 + .6 * (sunny - 1)) + 9 * rough(p * 4, 4, grain + 50);
        if (rock < level) {
            smooth = 1;
            const double shelf = ramp(.12, 0, level - rock); // paler where the ground is near
            if (here > 271 && (known ? cold(p, rock) > 250 : state != "frozen")) return mix(V{.022, .045, .08}, V{.05, .11, .13}, shelf);
            // A sea that is frozen over, as any is in a mean of 250 K, however much
            // ground the climate leaves bare: old ice, and long leads where it broke.
            const double lead = std::abs(noise(p * 2.6 + V{noise(p * 5, grain + 53), 0, noise(p * 5, grain + 54)} * .35, grain + 52));
            return ice * (.86 + .22 * rough(p * 5, 4, grain + 55)) * (1 - .38 * (1 - ramp(.006, .03, lead)));
        }
        if (known) return mix(c, ice, .92 * (1 - ramp(269.5, 272.5, here)));
        return water > 1 ? mix(c, ice, .9 * (1 - ramp(255, 266, here + 12 * (level - rock)))) : c;
    }
};

// ---- A ring: countless pieces in the plane of the equator, kept as one thing.
// Lengths are in radii of the planet at its equator.
struct Ring {
    struct Gap { double at, half, soft; };
    double from, to, deep, dust; // dust: 0 for balls, 1 for dust
    bool rock, drawn;                    // drawn: its bands and gaps are
    Odds odds;
    double place;
    std::vector<Gap> gaps;

    // `equator` in km. Alone means that no other ring of this planet is in the
    // data, so its bands are not known.
    Ring(const Body& b, double equator, bool alone, uint64_t seed) : drawn(alone), odds{seed} {
        for (const char c : b.word("id")) odds.seed = stir(odds.seed ^ uint8_t(c));
        place = 1000 * odds("place");
        from = b.number("inner", 0) / equator, to = b.number("outer", 0) / equator;
        deep = -std::log(std::clamp(b.number("lets-through", .4), .001, 1.));
        rock = b.word("class") == "rock";
        // One size stands for all, the middle one by its power of ten.
        const double size = std::sqrt(b.number("smallest", .1) * b.number("largest", 1));
        dust = 1 - ramp(-5, -2, std::log10(std::max(1e-9, size)));
        // Gaps that the data name, where moons pull in step with the pieces.
        for (const double at : b.list("gaps")) gaps.push_back({at / equator, .012 * (to - from), .3});
        if (!drawn) return;
        // Others are odds, as the paths of small moons in it would be.
        for (int k = 0; k < int(1 + 4 * odds("gaps")); ++k)
            gaps.push_back({from + (to - from) * (.1 + .85 * odds("gap", k)), (to - from) * .004 * std::pow(9, odds("gap.wide", k)), odds("gap.soft", k)});
    }
    // How deep it is at a radius, straight through. A ring thinner than a pixel is
    // drawn as wide as one, or nobody would see it. `step` is how far the radius
    // goes on from one look to the next: a narrow ring is spread over that, and the
    // bands of a broad one are averaged, or they would break into dashes.
    double at(double r, double pixel, double step) const {
        if (to <= from) return 0;
        const double wide = std::max(pixel, to - from), spread = std::max(wide, step);
        if (to - from < 2 * pixel) return std::abs(r - (from + to) / 2) < spread / 2 ? deep * wide / spread : 0;
        constexpr int looks = 6;
        double sum = 0;
        for (int k = 0; k < looks; ++k) sum += band(r + step * ((k + .5) / looks - .5));
        return sum / looks;
    }
    double band(double r) const {
        if (r < from || r > to) return 0;
        // Many fine bands in a few broad ones.
        const double x = (r - from) / (to - from);
        double d = deep * std::exp(.8 * rough({r * 30, place, .5}, 3, 77) + (drawn ? 4 * rough({x * 5, place, 7.5}, 3, 78) : 0));
        // Each edge is sharp or fades, and so are those of the gaps.
        if (drawn) d *= ramp(0, .004 + .25 * std::pow(odds("inner edge"), 3), x) * ramp(0, .004 + .12 * std::pow(odds("outer edge"), 3), 1 - x);
        for (const Gap& g : gaps) d *= .04 + .96 * ramp(g.half * (1 - .5 * g.soft), g.half * (1 + 2 * g.soft) + 1e-4, std::abs(r - g.at));
        return d;
    }
    // Balls of ice send light back to where it came from, dust sends most of it
    // on (Henyey and Greenstein 1941). `turn` is the cosine of the way it turns.
    double phase(double turn) const {
        constexpr double g = .6;
        return (1 - dust) * 1.75 * (1 - turn) / 2 + dust * .5 * (1 - g * g) / std::pow(1 + g * g - 2 * g * turn, 1.5);
    }
    // The light that a layer sends to the eye after one bounce (Chandrasekhar
    // 1960), on the side of the star or through it.
    static double sent(double deep, double sun, double eye, bool lit) {
        sun = std::max(.01, sun), eye = std::max(.01, eye);
        if (lit) return sun / (sun + eye) * (1 - std::exp(-deep * (1 / sun + 1 / eye)));
        if (std::abs(sun - eye) < 1e-3) sun = eye + 2e-3;
        return sun / (sun - eye) * (std::exp(-deep / sun) - std::exp(-deep / eye));
    }
    // Clean ice is white, that of Saturn a little brown, and more so in some bands
    // than in others. Rock there is like soot.
    V tint(double r) const {
        const double clean = std::clamp(.55 + 1.5 * rough({r * 11, place, 3.5}, 5, 79), 0., 1.);
        return rock ? V{.10, .095, .09} * (.7 + .6 * clean) : mix(V{.50, .42, .33}, V{.86, .80, .70}, clean);
    }
};

// ---- PNG, not packed, so that no library is needed
static std::string picture(const std::vector<unsigned char>& pixels, int size, int high, const std::string& guessed, const std::string& ball) {
    std::string out("\x89PNG\r\n\x1a\n", 8);
    std::array<uint32_t, 256> table;
    for (uint32_t n = 0; n < 256; ++n) {
        uint32_t c = n;
        for (int k = 0; k < 8; ++k) c = c & 1 ? 0xedb88320u ^ c >> 1 : c >> 1;
        table[n] = c;
    }
    const auto big = [](uint32_t v) { return std::string{char(v >> 24), char(v >> 16), char(v >> 8), char(v)}; };
    const auto chunk = [&](const std::string& name, const std::string& data) {
        const std::string body = name + data;
        uint32_t c = ~0u;
        for (const char b : body) c = table[(c ^ uint8_t(b)) & 255] ^ c >> 8;
        out += big(uint32_t(data.size())) + body + big(~c);
    };
    chunk("IHDR", big(uint32_t(size)) + big(uint32_t(high)) + std::string("\x08\x06\0\0\0", 5));
    if (!guessed.empty()) chunk("tEXt", std::string("guessed") + '\0' + guessed);
    if (!ball.empty()) chunk("tEXt", std::string("ball") + '\0' + ball);
    std::string raw, packed("\x78\x01", 2);
    for (int y = 0; y < high; ++y) raw += '\0', raw.append(reinterpret_cast<const char*>(&pixels[size_t(y) * size * 4]), size_t(size) * 4);
    uint32_t a = 1, b = 0;
    for (const char c : raw) a = (a + uint8_t(c)) % 65521, b = (b + a) % 65521;
    for (size_t at = 0; at < raw.size(); at += 65535) {
        const auto part = uint16_t(std::min<size_t>(65535, raw.size() - at)), other = uint16_t(~part);
        packed += {char(at + part == raw.size()), char(part), char(part >> 8), char(other), char(other >> 8)};
        packed.append(raw, at, part);
    }
    chunk("IDAT", packed + big(b << 16 | a));
    chunk("IEND", "");
    return out;
}

// The seed of all odds of a body.
static uint64_t seedOf(const Body& star, const Body& body) {
    uint64_t seed = stir(uint64_t(star.number("seed", 0)));
    for (const char c : body.word("id")) seed = stir(seed ^ uint8_t(c));
    return seed;
}
static unsigned char byteOf(double share) { return (unsigned char)std::lround(255 * std::pow(std::clamp(share, 0., 1.), 1 / 2.2)); }

// All sides of a body at once, for a program that lights it by itself: longitude to
// the right from 180 degrees west to 180 east, latitude up, equal steps in both.
// Each value is the share of light that a place sends back, and its mean over the ball is the
// albedo in the data. One that always turns the same side to its star has that at longitude 0.
// Of a ring it is a strip from the inner edge to the outer one, and alpha is what it holds
// back straight from above.
static std::string unrolled(const std::vector<Body>& all, const std::string& wanted, int wide, std::string& said) {
    Body star, body, planet;
    int rings = 0;
    for (const Body& b : all) {
        if (b.word("kind") == "star") star = b;
        if (b.word("id") == wanted) body = b;
    }
    if (body.word("id").empty()) return said = "no body with the id " + wanted, "";
    if (body.word("kind") == "ring") {
        for (const Body& b : all) {
            if (b.word("id") == body.word("parent")) planet = b;
            rings += b.word("kind") == "ring" && b.word("parent") == body.word("parent");
        }
        if (planet.word("class").empty()) return said = wanted + " lies around nothing that is known", "";
        for (const char* side : {"inner", "outer"}) if (body.word(std::string(side) + " unit") != "km") return said = std::string(side) + " of " + wanted + " has to be in km", "";
        const uint64_t seed = seedOf(star, planet);
        const Ring ring(body, planet.number("radius", 1) * 6371 / std::cbrt(1 - Look(planet, star, seed).flat), rings == 1, seed);
        constexpr int high = 4; // the same line, since some programs want more than one
        std::vector<unsigned char> pixels;
        for (int y = 0; y < high; ++y) for (int x = 0; x < wide; ++x) {
            const double step = (ring.to - ring.from) / wide, r = ring.from + (x + .5) * step;
            const V c = ring.tint(r);
            for (const double part : c) pixels.push_back(byteOf(part));
            pixels.push_back((unsigned char)std::lround(255 * (1 - std::exp(-ring.at(r, step, step)))));
        }
        return picture(pixels, wide, high, said = ring.drawn ? "bands of the ring" : "", "");
    }
    if (body.word("kind") == "star") return said = "a star has light of its own, and no map", "";
    if (body.word("class").empty()) return said = wanted + " has no class, so nothing says how it looks", "";
    const Look look(body, star, seedOf(star, body));
    const int high = wide / 2;
    std::vector<V> seen(size_t(wide) * size_t(high));
    V sum{};
    double weight = 0;
    for (int y = 0; y < high; ++y) {
        const double north = M_PI * (.5 - (y + .5) / high), around = std::cos(north);
        for (int x = 0; x < wide; ++x) {
            const double east = 2 * M_PI * ((x + .5) / wide - .5);
            const V p{around * std::sin(east), std::sin(north), around * std::cos(east)};
            double smooth = 0;
            // A moon turns away from the star and back, and gets the mean of that.
            V c = look.color(p, body.word("kind") == "moon" ? .25 : p[2], smooth);
            // A map has no slopes to light, so craters are painted: dark floors and bright edges.
            if (look.bands == 0) c = c * std::clamp(1 + 9 * (1 - smooth) * look.cratered(p), .55, 1.35);
            if (look.air) c = mix(mix(c, V{.80, .81, .83}, look.clouded(p)), V{.60, .37, .13}, .93 * look.haze);
            seen[size_t(y) * size_t(wide) + size_t(x)] = c, sum = sum + c * around, weight += around;
        }
    }
    const double mean = (sum[0] + sum[1] + sum[2]) / 3 / weight, gain = body.number("albedo", mean) / std::max(1e-9, mean);
    std::vector<unsigned char> pixels;
    pixels.reserve(seen.size() * 4);
    for (const V& c : seen) {
        for (const double part : c) pixels.push_back(byteOf(part * gain));
        pixels.push_back(255);
    }
    return picture(pixels, wide, high, said = look.guessed(), "");
}

// Draws one body of the data. Without a picture `said` gives the reason, else
// what is guessed.
static std::string draw(const std::vector<Body>& all, const std::string& wanted, int size, std::string& said) {
    Body star, body;
    std::vector<Body> others;
    bool found = false;
    for (const Body& b : all) {
        if (b.word("kind") == "star") star = b;
        if (b.word("kind") == "ring") others.push_back(b);
        else if (!b.word("id").empty() && (wanted.empty() || b.word("id") == wanted)) body = b, found = true;
    }
    if (!found) return said = "no body " + (wanted.empty() ? "in the data" : "with the id " + wanted), "";
    const bool shines = body.word("kind") == "star";
    if (!shines && body.word("class").empty()) return said = body.word("id") + " has no class, so nothing says how it looks", "";

    const uint64_t seed = seedOf(star, body);
    const Odds odds{seed};
    // An eye gets used to the color of its light, though not wholly. Else ice under
    // a red star would look like a desert.
    V glow = fromHex(shines ? body.word("color") : star.word("color"));
    if (!shines) for (double& c : glow) c = std::pow(c, .4);
    const Look look(body, star, seed);
    const bool air = !shines && look.air;

    // Seen from nearly where the star stands, 20 degrees beside it: a wide night
    // side would look like a second ball behind the first. The
    // tilt leans to the right, and the northern end of the axis nods to the viewer.
    const V sun = unit({-.28, .20, .94});
    const double tilt = shines ? 0 : look.tilt, nod = .22, k = shines ? 0 : 1 / (1 - look.flat) - 1;
    const V up{std::sin(tilt) * std::cos(nod), std::cos(tilt) * std::cos(nod), std::sin(nod)};
    const V right = unit(std::abs(up[0]) + std::abs(up[1]) < 1e-6 ? V{1, 0, 0} : V{up[1], -up[0], 0});
    const V toward{right[1] * up[2] - right[2] * up[1], right[2] * up[0] - right[0] * up[2], right[0] * up[1] - right[1] * up[0]};
    const auto turned = [&](const V& p) { return V{dot(p, right), dot(p, up), dot(p, toward)}; };
    const auto back = [&](const V& p) { return right * p[0] + up * p[1] + toward * p[2]; };

    constexpr int each = 3;
    // The ball fills .92 of the picture at its equator. With a ring both have to
    // fit, so the ball gets smaller, and the file says by how much.
    double edge = .92;
    std::vector<Ring> rings;
    if (!shines) {
        std::vector<const Body*> own;
        for (const Body& b : others) {
            if (b.word("kind") == "ring" && b.word("parent") == body.word("id")) own.push_back(&b);
        }
        // The radius is that of a ball of the same volume. A flat one is wider.
        const double equator = body.number("radius", 1) * 6371 / std::cbrt(1 - look.flat);
        for (const Body* b : own) {
            for (const char* side : {"inner", "outer"}) if (b->word(std::string(side) + " unit") != "km") 
                return said = std::string(side) + " of " + b->word("id") + " has to be in km", "";
            rings.emplace_back(*b, equator, own.size() == 1, seed);
            // One that holds back less than a tenth even at this slant would not be
            // seen, and only make the ball small. That of Jupiter is such a one.
            if (1 - std::exp(-rings.back().deep / up[2]) < .1) { rings.pop_back(); continue; }
            const double far = rings.back().to, low = far * up[2];
            edge = std::min(edge, .92 / std::max({1., std::hypot(far * right[0], low * right[1]), std::hypot(far * right[1], low * right[0])}));
        }
    }
    const double pixel = 2 / (size * edge);
    const double onto = dot(sun, up); // how steeply the light falls on the plane of the rings
    std::vector<V> seen(size_t(size) * size, V{});
    std::vector<double> cover(seen.size());
    double bright = 0, parts = 0;
    for (int y = 0; y < size; ++y) for (int x = 0; x < size; ++x) for (int s = 0; s < each * each; ++s) {
        const double px = (2 * (x + (s % each + .5) / each) / size - 1) / edge, py = (1 - 2 * (y + (s / each + .5) / each) / size) / edge;
        // The ball is flattened along its axis. Stretch it back to a round one,
        // and the look with it.
        const V from = V{px, py, 0} + up * (k * (px * up[0] + py * up[1])), along = V{0, 0, 1} + up * (k * up[2]);
        const double a = dot(along, along), b = dot(from, along), c = dot(from, from) - 1, q = b * b - a * c;
        V light{};
        double opaque = q > 0, front = -1e9;
        if (q > 0) {
            front = (-b + std::sqrt(q)) / a;
            const V round = from + along * front, normal = unit(round + up * (k * dot(round, up))), p = turned(round);
            if (shines) {
                // Darker to the edge, blue more than red: one looks less deep there.
                const double low = 1 - std::max(0., normal[2]);
                light = V{1 - .48 * low, 1 - .66 * low, 1 - .82 * low} * glow * (1 + .05 * noise(p * 34, seed) + .05 * noise(p * 13, seed + 1));
                for (int n = 0; n < int(7 * odds("spots")); ++n) {
                    V at = odds.way("spot", n);
                    at[1] *= .45; // spots stay near the equator
                    const double r = std::acos(std::clamp(dot(p, unit(at)), -1., 1.)) / (.02 + .035 * odds("spot.size", n));
                    light = light * (1 - .45 * (1 - ramp(.8, 1.2, r)) - .35 * (1 - ramp(.35, .6, r)));
                }
            } else {
                const double facing = dot(normal, sun);
                double smooth = 0;
                const V tint = look.color(p, facing, smooth);
                V n = normal;
                if (look.bands == 0 && smooth < 1) {
                    // Relief, from the slope of the height along two ways on the ball.
                    const V e = unit(std::abs(p[1]) < .9 ? V{p[2], 0, -p[0]} : V{0, -p[2], p[1]}), f{p[1] * e[2] - p[2] * e[1], p[2] * e[0] - p[0] * e[2], p[0] * e[1] - p[1] * e[0]};
                    constexpr double d = .006;
                    const double h = look.height(p), he = look.height(unit(p + e * d)), hf = look.height(unit(p + f * d));
                    n = unit(normal - back(e * ((he - h) / d) + f * ((hf - h) / d)) * (2.2 * (1 - smooth)));
                }
                double lit = std::max(0., dot(n, sun)) * ramp(-.05, .12, facing);
                if (look.bands > 0) lit = std::pow(lit, .85) * (.55 + .45 * std::max(0., normal[2])); // light goes into gas and comes out again
                light = tint * glow * (lit + .012);
                if (smooth > 0 && air && tint[2] < .3) light = light + glow * (.05 * smooth * std::pow(std::max(0., dot(unit(sun + V{0, 0, 1}), normal)), 45)); // the glint, weak enough not to pass for ice
                if (air) {
                    const double even = std::max(0., facing) * ramp(-.05, .12, facing) + .012, over = look.clouded(p);
                    if (over > 0) light = mix(light, V{.80, .81, .83} * glow * even, over);
                    if (look.haze > 0) light = mix(light, V{.60, .37, .13} * glow * even, .93 * look.haze);
                }
            }
        }
        if (air) {
            // Any clear gas throws blue light around most (Rayleigh). The edge is
            // wider than true, or nobody would see it, and fades with the pressure.
            // r: how near the look passes the middle, 1 at the outline of a flat ball too.
            const double r = std::sqrt(std::max(0., dot(from, from) - b * b / a)), day = ramp(-.35, .5, (px * sun[0] + py * sun[1]) / std::max(.01, r) * .6 + sun[2] * std::sqrt(std::max(0., 1 - r * r)));
            const V blue = mix(V{.20, .38, .80}, V{.62, .40, .20}, look.haze) * glow;
            const double haze = q > 0 ? .10 + .55 * std::pow(std::min(1., r), 14) : .75 * std::exp(-(r - 1) / .014);
            if (q > 0) light = light + blue * (.30 * haze * day * look.thick);
            else opaque = std::min(1., haze * day * look.thick), light = blue * (.6 * opaque);
        }
        if (q > 0) for (const Ring& ring : rings) { // its shadow on the ball
            const V p{px, py, front};
            const double way = -dot(p, up) / onto;
            const V hit = p + sun * way;
            if (way > 0) light = light * std::exp(-ring.at(std::sqrt(dot(hit, hit)), pixel, pixel / each / std::max(.05, std::abs(onto))) / std::max(.01, std::abs(onto)));
        }
        if (q > 0) bright += dot(light, {.25, .65, .10}), ++parts;
        for (const Ring& ring : rings) {
            const V p{px, py, -(px * up[0] + py * up[1]) / up[2]};
            const double r = std::sqrt(std::max(1e-9, dot(p, p))), step = std::hypot(px - p[2] * up[0] / up[2], py - p[2] * up[1] / up[2]) / r;
            const double deep = ring.at(r, pixel, 1.5 * step * pixel / each);
            if (deep <= 0) continue;
            // The shadow of the ball on it: does the way to the star meet the ball?
            const V o = p + up * (k * dot(p, up)), w = sun + up * (k * onto);
            const double wo = dot(w, o), ww = dot(w, w);
            const bool dark = wo < 0 && wo * wo - ww * (dot(o, o) - 1) > 0;
            const double holds = 1 - std::exp(-deep / up[2]);
            const V back = ring.tint(r) * glow * ((dark ? 0 : ring.phase(-sun[2]) * Ring::sent(deep, std::abs(onto), up[2], onto > 0)) + .012 * holds);
            if (p[2] > front) light = back + light * (1 - holds), opaque = holds + opaque * (1 - holds);
            else light = light + back * (1 - opaque), opaque = opaque + holds * (1 - opaque);
        }
        const size_t at = size_t(y) * size + x;
        seen[at] = seen[at] + light, cover[at] += opaque;
    }
    // A dark body stays darker than a pale one, but both can be read.
    const double gain = shines ? 1 : 1.15 * std::pow(std::max(1e-6, bright / std::max(1., parts)) / .2, -.62);
    std::vector<unsigned char> pixels(seen.size() * 4);
    for (size_t at = 0; at < seen.size(); ++at) {
        for (int c = 0; c < 3; ++c) {
            double v = cover[at] > 0 ? seen[at][c] / cover[at] * gain : 0;
            if (v > .7) v = 1 - .3 * std::exp(-(v - .7) / .3); // toward white, never past it
            pixels[4 * at + c] = (unsigned char)std::lround(255 * std::pow(std::clamp(v, 0., 1.), 1 / 2.2));
        }
        pixels[4 * at + 3] = (unsigned char)std::lround(255 * std::clamp(cover[at] / (each * each), 0., 1.));
    }
    std::string guessed = shines ? "" : look.guessed();
    if (rings.size() == 1 && rings[0].drawn) guessed += (guessed.empty() ? "" : ", ") + std::string("bands of the ring");
    said = guessed;
    char ball[16] = "";
    if (!rings.empty()) std::snprintf(ball, sizeof ball, "%.3f", edge);
    return picture(pixels, size, size, guessed, ball);
}

int main(int count, char** words) {
    // --fill FOLDER ID...: many at once, each in its place as soon as it is done.
    const bool fill = count > 3 && !std::strcmp(words[1], "--fill"), map = count == 4 && !std::strcmp(words[1], "--map");
    const std::string wanted = map ? words[2] : count > 1 ? words[1] : "";
    const int size = map ? std::atoi(words[3]) : !fill && count > 2 ? std::atoi(words[2]) : 192;
    if (!fill && ((count > 3 && !map) || size < 8 || size > (map ? 4096 : 2048) || (map && size % 2) || wanted.rfind("--", 0) == 0)) {
        std::fprintf(stderr, "system SEED | plate [BODY] [SIZE] > picture.png\nsystem SEED | plate --fill FOLDER BODY...\nsystem SEED | plate --map BODY WIDTH > map.png\nReads bodies, one a line, and draws the one with this id, or the last. Without a star in the data the light is white.\n--fill draws each of the named bodies into FOLDER/BODY.png and prints its id when the file is there.\n--map draws all sides of a body, longitude to the right and latitude up, half as high as wide, or a ring from its inner edge to the outer one.\n");
        return 2;
    }
    std::vector<Body> all;
    for (std::string line; std::getline(std::cin, line);) all.push_back(read(line));
    std::string said;
    if (!fill) {
        const std::string png = map ? unrolled(all, wanted, size, said) : draw(all, wanted, size, said);
        if (png.empty()) return std::fprintf(stderr, "plate: %s\n", said.c_str()), 1;
        if (!said.empty()) std::fprintf(stderr, "guessed: %s\n", said.c_str());
        return std::fwrite(png.data(), 1, png.size(), stdout) != png.size();
    }
    int failed = 0;
    for (int k = 3; k < count; ++k) {
        const std::string id = words[k], to = std::string(words[2]) + "/" + id + ".png", part = to + ".part";
        const std::string png = id.find('/') == std::string::npos ? draw(all, id, size, said) : (said = "an id has no /", "");
        // Nobody sees half a file: it gets its name when it is whole.
        bool good = false;
        if (!png.empty()) {
            if (std::FILE* f = std::fopen(part.c_str(), "wb")) {
                good = std::fwrite(png.data(), 1, png.size(), f) == png.size();
                good = !std::fclose(f) && good && !std::rename(part.c_str(), to.c_str());
            }
            if (!good) said = to + " cannot be written";
        }
        if (good) std::printf("%s\n", id.c_str()), std::fflush(stdout);
        else std::fprintf(stderr, "plate: %s\n", said.c_str()), failed = 1;
    }
    return failed;
}
