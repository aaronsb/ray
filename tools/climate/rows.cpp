#include "rows.h"
#include "climate.h"
#include <cstdio>

using namespace graph;
namespace {

// The climate is worked out once for a body, by the first row that needs it. That is
// `settled`, which hands the whole of it on.
Value workedOut(Ask& a) {
    if (!a.value("sea").is()) return Value::nothing(a.value("sea").none);
    climate::Body b;
    // A moon has the year of its planet, and light comes from the star.
    const Entry* planet = &a.self();
    while (planet->parent->parent) planet = planet->parent;
    b.period = a.of(*planet, "period");
    b.light = a("light"), b.eccentricity = a.of(*planet, "eccentricity"), b.tilt = a("tilt"), b.day = a("day"), b.gravity = a("gravity");
    b.faces = !a.value("sun-day").is();
    const bool air = a.value("pressure").is();
    b.pressure = air ? a("pressure") : 0;
    if (air) b.nitrogen = a("nitrogen"), b.carbonDioxide = a("carbon-dioxide"), b.methane = a("methane"), b.airWeight = a("air-weight");
    b.sea = a("sea"), b.volcanoes = a("volcanoes"), b.warm = a.value("start").text == "warm";
    if (a.value("sea-of").is()) b.falls = a.value("sea-of").text;
    auto all = std::make_shared<climate::Climate>(climate::climateOf(b));
    if (!all->outside.empty()) return Value::nothing(all->outside);
    a.note(!all->note.empty(), all->note);
    Value v = all->settled ? "yes" : "no";
    v.whole = std::move(all);
    return v;
}
template <typename Read> std::function<Value(Ask&)> from(Read read) {
    return [read](Ask& a) -> Value {
        const Value& v = a.value("settled");
        if (!v.is()) return Value::nothing(v.none);
        if (!v.whole) return Value::nothing("settled was stated, so nothing was worked out");
        const auto& c = *static_cast<const climate::Climate*>(v.whole.get());
        a.note(!v.note.empty(), v.note);
        return read(c);
    };
}
// The word for water, where a climate is known. Without one, the word by light stays.
Value waterThen(Ask& a, const Value& byLight) {
    const Value& settled = a.value("settled");
    if (!byLight.is() || !settled.is() || !settled.whole) { if (byLight.is() && !settled.is()) a.say("by light alone, since there is no climate: " + settled.none); return byLight; }
    a.note(false, "");
    if (byLight.text == "boils away") { a.say("this light boils a sea away, so the climate is that of dry ground"); return byLight; }
    const auto& c = *static_cast<const climate::Climate*>(settled.whole.get());
    const double air = a("climate-pressure"), warmth = a("warmth"), white = a("white"), boils = 1 / (1 / 373.15 - 8.314 * std::log(air / 1.01325) / 40700); // the heat that turns water into vapor, J/mol
    if (air < climate::water.pressure / 1e5) return a.say("by the climate: under so little air ice turns into vapor and never into water"), "frozen";
    if (warmth > boils) return a.say("by the climate: under this air water boils above " + std::to_string(int(boils)) + " K"), "boils away";
    if (c.warmest <= 273.15) return a.say("by the climate: it freezes the whole year, at every latitude"), "frozen";
    char text[120];
    if (white > .9) return std::snprintf(text, sizeof text, "by the climate: %.2g of it is white in the mean of the year", white), a.say(text), "frozen";
    if (*std::max_element(c.latitudes.begin(), c.latitudes.end()) > 273.15) return a.say("by the climate: at some latitudes the mean of the year lies above freezing"), "may be liquid";
    std::snprintf(text, sizeof text, "by the climate: the mean of the year lies below freezing, but summers thaw it. %.2g of it is white in the mean", white);
    return a.say(text), "may be liquid";
}
template <size_t n> std::vector<double> list(const std::array<double, n>& a) { return {a.begin(), a.end()}; }

} // namespace

void addClimate(Module& to, Kinds kinds) {
    using climate::Climate;
    Addon a;
    a.name = "climate";
    a.needs = {{"light", "earth", kinds}, {"eccentricity", "", kinds}, {"period", "day", kinds}, {"tilt", "degree", kinds}, {"day", "hour", kinds}, {"sun-day", "hour", kinds}, {"gravity", "m/s2", kinds}, {"pressure", "bar", kinds},
               {"nitrogen", "", kinds}, {"carbon-dioxide", "", kinds}, {"methane", "", kinds}, {"air-weight", "g/mol", kinds}, {"sea", "", kinds}, {"sea-of", "", kinds}, {"volcanoes", "", kinds}};
    const auto add = [&](const char* name, const char* unit, const char* origin, std::function<Value(Ask&)> work) { a.rules.push_back({name, unit, kinds, origin, std::move(work), {}, "climate"}); };
    add("start", "", "odds: warm or white, evenly, a free choice. For the same light and air both may last. Where carbon dioxide follows the warmth it does not matter", [](Ask& a) { return a.dice() < .5 ? "warm" : "white"; });
    add("settled", "", "do the years repeat: light by latitude and season in balance with warmth, ice and air (tools/climate)", workedOut);
    add("warmth", "K", "of the ground at the height of the sea, the mean of ball and year", from([](const Climate& c) { return c.warmth; }));
    add("latitudes", "K", "the same for 19 latitudes, each 10 degrees from the south pole to the north", from([](const Climate& c) { return list(c.latitudes); }));
    add("snow-line", "m", "above it snow outlasts the year, for the same latitudes. null if that is over 12 km", from([](const Climate& c) { return list(c.snowLine); }));
    add("white", "", "share under snow or ice, the mean of the year", from([](const Climate& c) { return c.white; }));
    add("cloud", "", "share under cloud", from([](const Climate& c) { return c.cloud; }));
    add("freezes", "", "what lies frozen somewhere in the year", from([](const Climate& c) { return Value(c.freezes); }));
    add("climate-albedo", "", "the light sent back, with this ice and cloud. The row albedo is what is guessed without a climate", from([](const Climate& c) { return c.albedo; }));
    add("climate-carbon-dioxide", "bar", "where sea, land and volcanoes are there it follows the warmth, and the row carbon-dioxide is only where it began (Walker, Hays and Kasting 1981)", from([](const Climate& c) { return c.carbonDioxide; }));
    add("climate-pressure", "bar", "of the air with that carbon dioxide", from([](const Climate& c) { return c.pressure; }));
    a.betters = {{"water", kinds, "climate", waterThen}};
    const auto column = [&](const char* name, const char* unit) { a.columns.push_back({name, unit, false, [=](Graph& g, Entry& e) { return e.kind & kinds && g.get(e, name).is() ? cell(g, e, name) : ""; }, "climate"}); };
    column("warmth", "K"), column("white", ""), column("cloud", "");
    to.join(std::move(a));
}
