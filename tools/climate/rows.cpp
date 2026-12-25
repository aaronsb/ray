#include "rows.h"
#include "climate.h"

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
    const auto column = [&](const char* name, const char* unit) { a.columns.push_back({name, unit, false, [=](Graph& g, Entry& e) { return e.kind & kinds && g.get(e, name).is() ? cell(g, e, name) : ""; }, "climate"}); };
    column("warmth", "K"), column("white", ""), column("cloud", "");
    to.join(std::move(a));
}
