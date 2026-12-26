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
    b.faces = !a.value("sun-day").is(), b.star = a.root("temperature"), b.dimmest = a.root("water-cold");
    const bool air = a.value("pressure").is();
    b.pressure = air ? a("pressure") : 0;
    if (air) b.nitrogen = a("nitrogen"), b.carbonDioxide = a("carbon-dioxide"), b.methane = a("methane"), b.airWeight = a("air-weight");
    b.sea = a("sea"), b.volcanoes = a("volcanoes"), b.warm = a.value("start").text == "warm";
    if (a.value("sea-of").is()) b.falls = a.value("sea-of").text;
    auto all = std::make_shared<climate::Climate>(climate::climateFacing(b));
    if (!all->outside.empty()) return Value::nothing(all->outside);
    a.note(!all->note.empty(), all->note);
    Value v = all->settled ? "yes" : "no";
    v.whole = std::move(all);
    return v;
}
// What the model gives for a body that turns under its star, for one that always faces it, or for both. The other gets the reason.
enum Holds { Turning, Facing, Both };
constexpr const char* byAngle = "one side always faces the star, so nothing goes by latitude. The row from-noon has the warmth by angle";
template <typename Read> std::function<Value(Ask&)> from(Read read, Holds holds = Both, const char* why = byAngle) {
    return [=](Ask& a) -> Value {
        const Value& v = a.value("settled");
        if (!v.is()) return Value::nothing(v.none);
        if (!v.whole) return Value::nothing("settled was stated, so nothing was worked out");
        const auto& c = *static_cast<const climate::Climate*>(v.whole.get());
        if (holds == (c.faces() ? Turning : Facing)) return Value::nothing(why);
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
    const double air = a("climate-pressure"), warmth = a("warmth"), boils = 1 / (1 / 373.15 - 8.314 * std::log(air / 1.01325) / 40700); // the heat that turns water into vapor, J/mol
    if (air < climate::water.pressure / 1e5) return a.say("by the climate: under so little air ice turns into vapor and never into water"), "frozen";
    if (warmth > boils && !c.faces()) return a.say("by the climate: under this air water boils above " + std::to_string(int(boils)) + " K"), "boils away";
    if (c.faces()) {
        if (c.fromNoon[0] <= climate::water.triple) return a.say("by the climate: even under the star the mean lies below freezing"), "frozen";
        if (std::isnan(c.thawed)) return a.say("by the climate: in an eye under the star. How large it is, is not known"), "may be liquid";
        char text[120]; std::snprintf(text, sizeof text, "by the climate: in an eye under the star, on %.2g of the ground", c.thawed);
        return a.say(text), "may be liquid";
    }
    if (c.warmest <= 273.15) return a.say("by the climate: it freezes the whole year, at every latitude"), "frozen";
    char text[120]; const double white = a("white");
    if (white > .9) return std::snprintf(text, sizeof text, "by the climate: %.2g of it is white in the mean of the year", white), a.say(text), "frozen";
    if (*std::max_element(c.latitudes.begin(), c.latitudes.end()) > 273.15) return a.say("by the climate: at some latitudes the mean of the year lies above freezing"), "may be liquid";
    std::snprintf(text, sizeof text, "by the climate: the mean of the year lies below freezing, but summers thaw it. %.2g of it is white in the mean", white);
    return a.say(text), "may be liquid";
}
Value known(const climate::Climate& c, double share) { return c.noEye.empty() ? Value(share) : Value::nothing(c.noEye); }
template <size_t n> std::vector<double> list(const std::array<double, n>& a) { return {a.begin(), a.end()}; }

} // namespace

void addClimate(Module& to, Kinds kinds) {
    using climate::Climate;
    constexpr const char* underStar = "one side always faces the star. Clouds gather under it, and the model does not know how many";
    const auto add = [&](const char* name, const char* unit, const char* origin, std::function<Value(Ask&)> work) { to.rules.push_back({name, unit, kinds, origin, std::move(work), {}, "climate"}); };
    add("start", "", "odds: warm or white, evenly, a free choice. For the same light and air both may last. Where carbon dioxide follows the warmth it does not matter", [](Ask& a) { return a.dice() < .5 ? "warm" : "white"; });
    add("settled", "", "do the years repeat: light by latitude and season in balance with warmth, ice and air (tools/climate)", workedOut);
    add("warmth", "K", "of the ground at the height of the sea, the mean of ball and year", from([](const Climate& c) { return c.warmth; }));
    add("latitudes", "K", "the same for 19 latitudes, each 10 degrees from the south pole to the north", from([](const Climate& c) { return list(c.latitudes); }, Turning));
    add("from-noon", "K", "the same where one side always faces the star, for 19 angles, each 10 degrees from the point under the star to the one opposite", from([](const Climate& c) { return list(c.fromNoon); }, Facing, "it turns under its star. The row latitudes has the warmth"));
    add("thawed", "", "where one side always faces the star: share of the ground where the mean lies above freezing, an eye under the star", from([](const Climate& c) { return known(c, c.thawed); }, Facing, "it turns under its star. The row latitudes has the warmth"));
    add("snow-line", "m", "above it snow outlasts the year, for the same latitudes. null if that is over 12 km", from([](const Climate& c) { return list(c.snowLine); }, Turning));
    add("white", "", "share under snow or ice, the mean of the year", from([](const Climate& c) { return known(c, c.white); }));
    add("cloud", "", "share under cloud", from([](const Climate& c) { return c.cloud; }, Turning, underStar));
    add("freezes", "", "what lies frozen somewhere in the year", from([](const Climate& c) { return Value(c.freezes); }, Turning, "one side always faces the star, and for such a body this is not worked out yet"));
    add("climate-albedo", "", "the light sent back, with this ice and cloud. The row albedo is what is guessed without a climate", from([](const Climate& c) { return c.albedo; }, Turning, underStar));
    add("climate-carbon-dioxide", "bar", "where sea, land and volcanoes are there it follows the warmth, and the row carbon-dioxide is only where it began (Walker, Hays and Kasting 1981)", from([](const Climate& c) { return c.carbonDioxide; }));
    add("climate-pressure", "bar", "of the air with that carbon dioxide", from([](const Climate& c) { return c.pressure; }));
    for (Rule& r : to.rules) if (r.name == "water" && r.kinds & kinds) r.work = [byLight = r.work](Ask& a) {
        const Value v = byLight(a);
        return a.wants("climate") ? waterThen(a, v) : v;
    };
    const auto column = [&](const char* name, const char* unit) { to.columns.push_back({name, unit, false, [=](Graph& g, Entry& e) { return e.kind & kinds && g.get(e, name).is() ? cell(g, e, name) : ""; }, "climate"}); };
    column("warmth", "K"), column("white", ""), column("cloud", "");
}
