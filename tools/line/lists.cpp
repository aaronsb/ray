// What `list` answers: rows that can be clicked. The names in the first column are
// those that Tab offers where one of them is asked for, since both come from offered().
#include "line.h"
#include "known.h"
#include <QFileInfo>
#include <QLocale>
#include <algorithm>
#include <cmath>
#include <functional>
#include <utility>

namespace {
QString number(int n, const QString& one, const QString& many = {}) { return QString::number(n) + " " + (n == 1 ? one : many.isEmpty() ? one + "s" : many); }
// Moons are close, so their orbits are better in km.
QString distance(const QJsonObject& body) {
    const auto orbit = body["orbit"].toObject();
    const double v = orbit["value"].toDouble();
    if (const double from = body["inner"].toObject()["value"].toDouble(), to = body["outer"].toObject()["value"].toDouble(); body["kind"] == "belt" && from > 0) return QString::number(from / 149597870.7, 'g', 3) + " to " + QString::number(to / 149597870.7, 'g', 3) + " au";
    if (!orbit["value"].isDouble()) return {};
    return orbit["unit"] == "au" && v < .01 ? QLocale(QLocale::English, QLocale::UnitedStates).toString(std::round(v * 149597.8707) * 1000, 'f', 0) + " km" : QString::number(v, 'g', 3) + " " + orbit["unit"].toString();
}
} // namespace

const std::vector<std::pair<QString, QString>>& Line::lists() {
    static const std::vector<std::pair<QString, QString>> all{
        {"places", "where one can go here"}, {"systems", "what load can take"}, {"settings", "with their values and choices"}, {"mappings", "which light becomes which color"},
        {"changes", "what has been stated"}, {"scenes", "those of Ray"}, {"history", "what was typed or clicked, as a script"}, {"commands", "all words"}};
    return all;
}

QStringList Line::offered(const QString& what, const QString& at) const {
    if (what == "places") return worlds[at].toVariant().toStringList() + been.value(state.seed + " " + at);
    if (what == "systems") return kept().keys();
    if (what == "mappings") return mappings.names();
    if (what == "changes") return state.stated.keys();
    if (what == "history") return history;
    if (what == "scenes") return Ray::scenesHere();
    if (what == "commands") return names();
    QStringList all;
    if (what == "settings")
        for (const auto& k : Settings::known())
            if (!k.quiet) all << k.name;
    return all;
}

QStringList Line::listsHere() const {
    QStringList all, others;
    for (const auto& [name, help] : lists()) (name == "places" || name == "changes" || name == "history" ? !offered(name, state.at).isEmpty() : true) ? all << name : others << name;
    return all + others;
}

void Line::rowsAre(const QString& summary, const QStringList& columns, const std::vector<QStringList>& rows, const QStringList& clicks, int first, QString& said) {
    QJsonArray all;
    for (const auto& r : rows) all << QJsonArray::fromStringList(r);
    answer.summary = summary, answer.open = true;
    if (!rows.empty()) answer.details = {{"columns", QJsonArray::fromStringList(columns)}, {"rows", all}, {"clicks", QJsonArray::fromStringList(clicks)}};
    if (first < int(rows.size())) answer.details["first"] = first;
    said = Entries::text(QJsonObject{{"summary", summary}, {"details", answer.details}});
}

QString Line::what(const Body& b) const {
    const auto is = b.data["class"].toObject()["value"].toString(); // of rock, ice and rock, or how hot a star is
    return b.kind == "star" ? "star of class " + is : b.kind == "ring" || is.isEmpty() ? b.kind : is + " " + b.kind;
}

QString Line::around(const QString& id, QString& said) {
    std::vector<QStringList> rows;
    QStringList clicks;
    QMap<QString, int> count;
    int air = 0, back = 0;
    const auto shorts = near(id);
    int k = -1;
    for (const auto& b : bodies) {
        if (b.parent != id) continue;
        ++k;
        if (!filter.empty() && !passing.contains(b.id)) { ++back; continue; }
        const auto sky = b.data["air"].toObject()["value"].toString();
        const auto inside = near(b.id).size();
        ++count[b.kind], air += sky == "can stay";
        rows.push_back({id == state.at ? shorts[k] : b.id, what(b), distance(b.data), sky, inside ? QString::number(inside) : QString(), worlds[b.id].toVariant().toStringList().join(", ")});
        clicks << "at " + b.id;
    }
    QStringList says;
    for (const char* kind : {"planet", "moon", "ring", "belt"})
        if (const int n = count.take(kind)) says << number(n, kind);
    for (auto it = count.begin(); it != count.end(); ++it) says << number(it.value(), it.key());
    auto summary = says.isEmpty() ? back ? "None of the " + number(back, "body", "bodies") + " around " + id + " passes the filter " + filter.text() + "." : "Nothing circles " + id + "." : says.join(", ");
    if (air) summary += QString(", %1 with air").arg(air);
    if (back && !says.isEmpty()) summary += ", " + QString::number(back) + " held back by the filter " + filter.text();
    rowsAre(summary, {"body", "kind", "distance", "air", "around it", "go there"}, rows, clicks, int(rows.size()), said);
    return {};
}

// The large moons of the Sun begin at 1,350 km, and the next smaller one has 790. A ring
// that takes less light than this is drawn by its edges alone (tools/navigator/scope.py).
bool Line::major(const Body& b) {
    const auto of = [&](const char* name) { return b.data[name].toObject()["value"].toDouble(); };
    return b.kind == "moon" ? of("radius") * 6371 >= 1000 : b.kind == "ring" ? of("lets-through") < .9 : true;
}

QString Line::tree(const QString& id, bool whole, QString& said) {
    if (!body(id)) return "There is no body " + id + ". There are " + ids().join(", ") + ".";
    std::vector<QStringList> rows;
    QStringList clicks;
    int own = 0, counted = 0;
    const auto passes = [&](const Body& b) { return filter.empty() || passing.contains(b.id); };
    std::function<bool(const QString&)> below = [&](const QString& of) { return std::any_of(bodies.begin(), bodies.end(), [&](const auto& b) { return b.parent == of && (passes(b) || below(b.id)); }); };
    std::function<void(const Body&, int)> add = [&](const Body& b, int deep) {
        rows.push_back({QString(3 * deep, ' ') + (deep && b.id.startsWith(b.parent + ".") ? b.id.mid(b.parent.size() + 1) : b.id), what(b), distance(b.data)}), clicks << "at " + b.id, ++own;
        QMap<QString, int> small;
        for (const auto& c : bodies) {
            if (c.parent != b.id || !(passes(c) || below(c.id))) continue;
            if (whole || major(c)) add(c, deep + 1);
            else ++small[c.kind], ++counted;
        }
        QStringList says;
        for (auto it = small.begin(); it != small.end(); ++it) says << number(it.value(), (it.key() == "ring" ? "thin " : "small ") + it.key());
        if (!says.isEmpty()) rows.push_back({QString(3 * deep + 3, ' ') + says.join(", "), "", ""}), clicks << "tree -a " + b.id;
    };
    add(*body(id), 0);
    rowsAre((own + counted == 1 ? "Nothing circles " + id : number(own + counted, "body", "bodies") + (counted ? QString(", %1 of them small and only counted").arg(counted) : QString())) + (filter.empty() ? "" : ", with the filter " + filter.text()), {"body", "kind", "distance"}, rows, clicks, int(rows.size()), said);
    return {};
}

// Names, then what a body is and has. Tags would be one more place to look.
QString Line::search(const QString& text, QString& said) {
    std::vector<QStringList> rows;
    QStringList clicks;
    const auto fits = [&](const QString& in) { return in.contains(text, Qt::CaseInsensitive); };
    for (const auto& b : bodies) {
        QStringList where;
        if (fits(b.id)) where << "name";
        if (fits(b.kind)) where << "kind";
        // Every body has some mass and a trace of ice, so only what is said in words counts, and a sea.
        for (const auto& name : knownFirst(b.data.keys())) {
            const QJsonValue v = b.data[name].toObject()["value"];
            const bool has = name.compare(text, Qt::CaseInsensitive) == 0 && Filter::some(v);
            if (name == "sea" ? has : known.contains(name) && v.isString() && (has || fits(v.toString()))) where << name + ": " + shownValue(b.data, name);
        }
        for (const auto& c : bodies)
            if (c.parent == b.id && c.kind == "ring" && fits("ring")) where << "ring: " + c.id;
        if (!where.isEmpty()) rows.push_back({b.id, what(b), where.join(", ")}), clicks << "at " + b.id;
    }
    rowsAre(rows.empty() ? "Nothing here has \"" + text + "\" in its name, its kind or its values." : number(int(rows.size()), "body", "bodies") + " for \"" + text + "\"", {"body", "kind", "found in"}, rows, clicks, int(rows.size()), said);
    return {};
}

QString Line::allValues(const QString& id, QString& said) {
    const auto* b = body(id);
    if (!b) return "There is no body " + id + ". There are " + ids().join(", ") + ".";
    std::vector<QStringList> rows;
    QStringList clicks;
    int stated = 0;
    for (const auto& name : properties[b->kind]) {
        const auto v = b->data[name].toObject();
        if (v.isEmpty()) continue;
        const auto origin = v["origin"].toString();
        stated += origin == "stated";
        rows.push_back({name, shownValue(b->data, name), origin}), clicks << "why " + id + "." + name;
    }
    rowsAre(number(int(rows.size()), "value") + " of " + id + (stated ? QString(", %1 stated").arg(stated) : QString()), {"value", "is", "where from"}, rows, clicks, int(rows.size()), said);
    return {};
}

QString Line::list(const QString& of, QString& said) {
    if (of.isEmpty() || body(of)) return around(of.isEmpty() ? state.at : of, said);
    const auto names = offered(of, state.at);
    std::vector<QStringList> rows;
    QStringList clicks;
    const auto row = [&](const QStringList& cells, const QString& click) { rows.push_back(cells), clicks << click; };
    const auto done = [&](const QString& summary, const QStringList& columns, int first = 1 << 30) { return rowsAre(summary, columns, rows, clicks, std::min(first, int(rows.size())), said), QString(); };
    if (of == "places") {
        auto others = ids();
        others.removeIf([&](const QString& id) { return !worlds.contains(id); });
        if (names.isEmpty()) return done("Ray cannot show " + state.at + (others.isEmpty() ? "." : ". It can show " + others.join(", ") + "."), {});
        for (const auto& n : names) row({n, n == "coast" ? "on a shore" : n == "orbit" ? "above it" : n == "night" ? "on a shore, with other bodies in the sky" : n == "home" ? "where the scene starts" : n.endsWith(" orbit") ? "high above it" : "where you were"}, "go " + state.at + " " + n);
        return done(number(int(names.size()), "place") + " on " + state.at + ", or any by latitude and longitude, such as 31.5 N 14 W", {"place", "where"});
    }
    if (of == "systems") {
        const auto files = kept();
        for (const auto& n : names) row({n, files[n], QFileInfo(files[n]) == QFileInfo(state.seed) && !state.file.isEmpty() ? "here" : ""}, "load " + n);
        return done(number(int(names.size()), "kept system") + ". seed NUMBER makes any other", {"system", "file", ""});
    }
    if (of == "settings") {
        for (const auto& n : names) {
            const auto value = settings ? settings->value(n) : QString();
            row({n, Settings::holds(n, value) + (value.isEmpty() ? " (default)" : ""), n == "mapping" ? mappings.names().join(" | ") : Settings::find(n)->usage.section(' ', 1)}, "set " + n);
        }
        return done(number(int(names.size()), "setting"), {"setting", "now", "choices"});
    }
    if (of == "mappings") {
        const auto now = settings ? settings->value("mapping") : QString();
        for (const auto& n : names) row({n, mappings.find(n)->title, n == (now.isEmpty() ? "eye" : now) ? "chosen" : ""}, "set mapping " + n);
        return done(number(int(names.size()), "mapping"), {"mapping", "what it shows", ""});
    }
    if (of == "changes") {
        for (const auto& n : names) row({n, state.stated[n]}, "why " + n);
        return done((names.isEmpty() ? QString("Nothing has been stated") : number(int(names.size()), "stated value")) + (before.empty() ? "." : ". undo takes back the last of " + number(int(before.size()), "step") + "."), {"value", "stated as"});
    }
    if (of == "history") {
        const auto older = names.mid(0, names.size() - 1); // without this one
        for (const auto& n : older.mid(std::max<qsizetype>(0, older.size() - 100))) row({n}, n);
        return done(number(int(rows.size()), "command"), {"command"});
    }
    if (of == "scenes") {
        for (const auto& n : names) row({n}, "scene " + n);
        return done(number(int(names.size()), "scene") + " of Ray", {"scene"}, 12);
    }
    if (of == "commands") {
        for (const auto& n : names) {
            const auto* w = find(n);
            row({n, w ? w->usage.section(' ', 1) : "", w ? helpOf(*w) : Ray::help(n).section('\n', 1).simplified().section(". ", 0, 0)}, "help " + n);
        }
        return done(number(int(words.size()), "word") + ", and " + QString::number(names.size() - words.size()) + " of Ray", {"word", "takes", "what it does"}, int(words.size()));
    }
    QStringList all;
    for (const auto& [name, help] : lists()) all << name;
    return "There is no list of " + of + ". There are " + all.join(", ") + ", and what circles a body: list, or list BODY.";
}
