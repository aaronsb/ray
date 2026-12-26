#include "line.h"
#include "known.h"
#include "coordinates.h"
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QRegularExpression>
#include <algorithm>
#include <cmath>
#include <utility>

namespace {
QString choices(const QStringList& options) {
    constexpr int most = 12;
    if (options.isEmpty()) return {};
    return " (" + options.mid(0, most).join("  ") + (options.size() > most ? QString("  and %1 more, Tab shows them").arg(options.size() - most) : QString()) + ")";
}
// A whole option, or the only one that begins like this.
QString pick(const QString& text, const QStringList& options) {
    if (options.contains(text)) return text;
    const auto like = options.filter(QRegularExpression("^" + QRegularExpression::escape(text), QRegularExpression::CaseInsensitiveOption));
    return like.size() == 1 ? like[0] : QString();
}
// The folders and systems that a path can go on with, one folder at a time.
QStringList files(const QString& start) {
    const auto folder = start.left(start.lastIndexOf('/') + 1), begun = start.mid(folder.size());
    const auto hidden = begun.startsWith('.') ? QDir::Hidden : QDir::Filters();
    const QDir in(folder.isEmpty() ? "." : folder);
    QStringList all;
    for (const auto& name : in.entryList(QDir::Dirs | QDir::NoDotAndDotDot | hidden, QDir::Name)) all << folder + name + "/";
    for (const auto& name : in.entryList({"*.jsonl"}, QDir::Files | hidden, QDir::Name)) all << folder + name;
    return all;
}
} // namespace

Line::Line() {
    const auto none = [](const QStringList&) { return Ask{}; };
    const auto which = [this](const QStringList& w) { return w.size() < 2 ? Ask{w[0] == "why" ? "why which body?" : w[0] + " which body?", "body", idsFromHere()} : Ask{}; };
    const auto value = [this, which](const QStringList& w) {
        if (const auto first = which(w); !first.question.isEmpty()) return first;
        if (const auto* b = body(w[1]); b && w.size() < 3) return Ask{w[0] + " which value of " + w[1] + "?", "property", properties[b->kind] + (w[0] == "why" && mapped(w[1]) ? QStringList{"map"} : QStringList())};
        return Ask{};
    };
    words = {
        {"at", "at BODY", "Look at a body: it stands at the left, and what circles it beside it.", which,
         [this](const QStringList& w, QString& said) {
             if (!body(w[1])) return "There is no body " + w[1] + ". There are " + ids().join(", ") + ".";
             auto next = state;
             next.at = w[1];
             return change(next, said);
         }},
        {"up", "up", "Look at what the present body circles.", none,
         [this](const QStringList&, QString& said) -> QString {
             const auto* here = body(state.at);
             if (!here || here->parent.isEmpty()) return state.at + " circles nothing here.";
             auto next = state;
             next.at = here->parent;
             return change(next, said);
         }},
        {"list", "list [WHAT]", "What is here: what circles the body. Or places, systems, settings, mappings, changes, scenes, history, commands. With a body, what circles that one.", none,
         [this](const QStringList& w, QString& said) { return list(w.value(1), said); },
         [this](const QStringList& w, const QString& start) { return w.size() > 1 ? QStringList() : start.isEmpty() ? listsHere() : listsHere() + idsFromHere(); }},
        {"tree", "tree [-a] [BODY]", "All that is below a body, indented by what circles what. A moon from 1,000 km in radius and a ring that takes a tenth of the light have a line each, smaller ones are counted. -a gives each its line.", none,
         [this](const QStringList& w, QString& said) -> QString {
             auto rest = w.mid(1);
             const bool all = rest.removeAll("-a") > 0;
             if (rest.size() > 1 || (!rest.isEmpty() && rest[0].startsWith('-'))) return "tree takes -a and one body.";
             return tree(rest.value(0, state.at), all, said);
         },
         [this](const QStringList& w, const QString& start) { return w.size() < 2 ? (start.startsWith('-') ? QStringList{"-a"} : idsFromHere()) : w.size() == 2 && w[1] == "-a" ? idsFromHere() : QStringList(); }},
        {"grep", "grep TEXT", "Find bodies by a part of their name, kind or class, or by what they have: ice, moon, water, ring, belt, liquid. It hides nothing, filter does that.",
         [](const QStringList& w) { return w.size() < 2 ? Ask{"grep for what?", "", {}} : Ask{}; },
         [this](const QStringList& w, QString& said) { return search(w.mid(1).join(' '), said); }},
        {"find", "find [SYSTEMS] KIND | CONDITION ...", "Look through the systems of the seeds from 1 on, 1,000 of them if no number says otherwise, for bodies of a kind, such as lakes, or that meet all conditions, as for filter: class=rock air sea<.2. star.class=G asks about the star. find kinds counts all kinds.",
         [this](const QStringList& w) {
             QStringList names{"kinds"};
             for (const auto& k : kinds()) names << k.first;
             bool number = false;
             w.value(1).toInt(&number);
             return w.size() < (number ? 3 : 2) ? Ask{"find what?", "kind", names} : Ask{};
         },
         [this](const QStringList& w, QString& said) { return findBodies(w.mid(1), said); },
         [this](const QStringList& w, const QString& start) {
             bool number = false;
             w.value(1).toInt(&number);
             QStringList all = Filter::offers(start, allProperties(), values());
             if (w.size() == (number ? 2 : 1)) {
                 all.prepend("kinds");
                 for (const auto& k : kinds()) all << k.first;
             }
             return all;
         }},
        {"go", "go BODY PLACE", "Send Ray to a place on a body: one of those in list places, or any by latitude and longitude, such as go p12 31.5 N 14 W. With orbit behind it, high above that place.",
         [this](const QStringList& w) {
             if (w.size() < 2) return Ask{"go to which body?", "body", reachable()}; // Tab offers the places here too
             const auto there = offered("places", w[1]);
             return w.size() < 3 && !there.isEmpty() ? Ask{"go where on " + w[1] + "?", "place", there} : Ask{};
         },
         [this](const QStringList& w, QString& said) -> QString {
             if (!body(w[1])) return "There is no body " + w[1] + ".";
             if (!ray || !scene) return "Ray is not here.";
             auto to = pick(w.value(2), offered("places", w[1]));
             const bool spot = Coordinates::begins(w.value(2));
             if (spot) {
                 QString why;
                 const auto at = Coordinates::read(w.mid(2).join(' '), &why);
                 if (!at) return why;
                 to = at->text();
             }
             const auto next = scene(data(), w[1], to);
             if (!next.refused.isEmpty()) return next.refused;
             if (to.isEmpty()) return "There is no place " + w.value(2) + " on " + w[1] + ". There are " + next.places.join(", ") + ".";
             if (spot) {
                 auto& last = been[state.seed + " " + w[1]];
                 last.removeAll(to), last.prepend(to), last = last.mid(0, 8);
             }
             shown = w[1], world = next, place = to;
             explain();
             if (ray->shows(world.file)) return ray->go(goal());
             if (ray->running() && !(watched && watched())) news << "Ray loads " + shown + ".";
             ray->show(world.file, goal(), false);
             return {};
         },
         // What a spot goes on with: the rest of one where somebody was, or above it.
         [this](const QStringList& w, const QString&) {
             QStringList all;
             const auto so = w.mid(2).join(' ');
             if (so.isEmpty()) return all;
             for (const auto& s : offered("places", w[1])) if (s.startsWith(so + " ")) all << s.mid(so.size() + 1);
             if (const auto s = Coordinates::read(so); s && !s->orbit && w.size() == 6) all << "orbit";
             return all;
         }},
        {"snapshot", "snapshot [BODY] [> FILE]", "Put the figure of a body into the history, as things are now. It stays as it was. > FILE keeps the picture.", none,
         [this](const QStringList& w, QString&) -> QString {
             auto rest = w.mid(1);
             QString file;
             if (const auto to = rest.indexOf(">"); to >= 0) {
                 file = rest.mid(to + 1).join(' '), rest = rest.mid(0, to);
                 if (file.isEmpty()) return "snapshot > needs the name of a file.";
                 if (!file.endsWith(".png", Qt::CaseInsensitive)) return "A snapshot is a .png file.";
                 if (QFile::exists(file)) return file + " exists already.";
             }
             const auto of = rest.value(0, state.at);
             if (!body(of)) return "There is no body " + of + ".";
             if (!snapshot) return "Nothing here can draw.";
             QString png;
             if (const auto why = snapshot(everything()["now"].toObject(), of, png); !why.isEmpty()) return why;
             if (!file.isEmpty() && !QFile::copy(png, file)) return file + " cannot be written.";
             if (tell) tell({{"picture", png}, {"of", of}, {"text", table(state, of)}});
             return {};
         },
         [this](const QStringList& w, const QString&) { return w.size() < 2 ? idsFromHere() : QStringList(); }},
        {"picture", "picture [BODY]", "Draw a body large, as it looks from space. It comes into the history after a few seconds.", none,
         [this](const QStringList& w, QString& said) -> QString {
             const auto of = w.value(1, state.at);
             if (!body(of)) return "There is no body " + of + ".";
             if (!paint) return "Nothing here can draw a body.";
             if (const auto why = paint(data(), of); !why.isEmpty()) return why;
             said = "The picture of " + of + " comes in a few seconds.";
             return {};
         },
         [this](const QStringList& w, const QString&) { return w.size() < 2 ? idsFromHere() : QStringList(); }},
        {"filter", "filter [CONDITION ...]", "Let the bodies step back that do not meet all of these: class=ice, mass>1, air. Alone, it takes the filter away.", none,
         [this](const QStringList& w, QString& said) -> QString {
             Filter next;
             if (const auto why = next.read(w.mid(1), allProperties()); !why.isEmpty()) return why;
             return look([&] { filter = next; }, said);
         },
         [this](const QStringList&, const QString& start) { return Filter::offers(start, allProperties(), values()); }},
        {"pan", "pan COLUMNS", "Move along a figure that does not fit, to so many columns from its beginning, or on by +3 or -3.",
         [this](const QStringList& w) { return w.size() < 2 ? Ask{"pan to which column, now " + QString::number(from) + "?", "", {}} : Ask{}; },
         [this](const QStringList& w, QString& said) -> QString {
             bool number = false;
             const double to = w[1].toDouble(&number);
             if (!number || !std::isfinite(to)) return w[1] + " is no number.";
             const bool on = w[1].startsWith('+') || w[1].startsWith('-');
             return look([&] { from = std::clamp(on ? from + to : to, 0., double(bodies.size())); }, said);
         }},
        {"set", "set [NAME VALUE]", "How the navigator looks and what it tells Ray, kept for the next time. Alone, it shows all. A name with none forgets its value.",
         [this](const QStringList& w) {
             if (w.size() != 2) return Ask{};
             const auto* k = Settings::find(w[1]);
             if (!k || k->quiet) return Ask{};
             const auto is = settings ? settings->value(w[1]) : QString();
             return Ask{"set " + w[1] + ", now " + Settings::holds(w[1], is) + ". To what?", "setting", w[1] == "mapping" ? offered("mappings") : k->options};
         },
         [this](const QStringList& w, QString& said) -> QString {
             if (!settings) return "Nothing here keeps settings.";
             if (w.size() < 2) {
                 for (const auto& k : Settings::known())
                     if (!k.quiet) said += k.usage.leftJustified(40) + Settings::holds(k.name, settings->value(k.name)) + "\n";
                 said += "They stand in " + settings->file();
                 return {};
             }
             const auto to = w.mid(2).join(' ');
             if (w[1] == "mapping" && to != "none") {
                 findMappings();
                 if (Settings::find(w[1])->wrong(w.mid(2)).isEmpty() && !mappings.find(to)) return "There is no mapping " + to + ". There are " + mappings.names().join(", ") + ".";
             }
             const auto was = settings->value(w[1]);
             if (const auto why = settings->set(w[1], to == "none" ? QString() : to); !why.isEmpty()) return why;
             const auto is = settings->value(w[1]);
             if (is == was) return {};
             if (keep) keep();
             if (tell) tell({{"changed", "settings"}, {"to", remembered()}});
             if (Settings::find(w[1])->quiet) return {};
             answer.setting = {w[1], was, is};
             said = Settings::text(w[1], is);
             if (const auto lacks = Ray::lacks(w[1], is); !lacks.isEmpty()) said += "\n" + lacks;
             if (w[1] == "exposure" && ray) ray->expose(true);
             return {};
         },
         [this](const QStringList& w, const QString&) { return w.size() < 2 ? offered("settings") : QStringList(); }},
        {"mapping", "mapping NAME CHANGE", "Change which light becomes which color: band 1 at 860, range 1 to 450 640, add band 700 40 10 610, drop band 2. Or mapping copy, save, rename, remove NAME. One that comes along stays as it is, and a copy of it changes.",
         [this](const QStringList& w) {
             const auto next = MappingEdits::next(w.mid(1), mappings);
             return Ask{next.question, "mapping", next.options};
         },
         [this](const QStringList& w, QString& said) -> QString {
             if (!settings) return "Nothing here keeps mappings.";
             findMappings();
             auto chosen = settings->value("mapping");
             MappingEdits::Step step;
             if (const auto why = edits.run(w.mid(1), mappings, chosen, said, step); !why.isEmpty()) return why;
             if (!edits.problem.isEmpty()) news << edits.problem;
             findMappings();
             choose(chosen);
             before.push_back({state, step});
             return {};
         }},
        {"seed", "seed NUMBER [BODY]", "Make another system, and look at a body in it. What was stated about the old one is gone, and undo brings it back.",
         [this](const QStringList& w) { return w.size() < 2 ? Ask{"seed, now " + state.seed + "?", "", {}} : Ask{}; },
         [this](const QStringList& w, QString& said) -> QString {
             bool number = false;
             const auto seed = w[1].toULongLong(&number);
             if (!number) return w[1] + " is no whole number.";
             State next;
             next.seed = QString::number(seed), next.sort = state.sort, next.at = w.value(2);
             if (const auto why = change(next, said); !why.isEmpty()) return why;
             if (!next.at.isEmpty() && state.at != next.at) news << "There is no body " + next.at + " in this system.";
             return {};
         }},
        {"state", "state BODY.PROPERTY VALUE", "State one value, with a unit if it is not the usual one. What depends on it follows.",
         [this, value](const QStringList& w) {
             if (const auto first = value(w); !first.question.isEmpty()) return first;
             return w.size() < 4 ? Ask{w[2] + " of " + w[1] + ", now " + now(w[1], w[2]) + ". New value?", "value", {}} : Ask{};
         },
         [this](const QStringList& w, QString& said) -> QString {
             const auto* b = body(w[1]);
             if (!b) return "There is no body " + w[1] + ".";
             if (!properties[b->kind].contains(w[2])) return "A " + b->kind + " has no " + w[2] + ". It has " + properties[b->kind].join(", ") + ".";
             if (const auto old = b->data[w[2]].toObject(); old["value"].isDouble() && w[3] != "none" && !w[3].contains(QRegularExpression("^[-+]?\\.?\\d")))
                 return w[2] + " wants a number" + (old.contains("unit") ? " and a unit" : "") + ", such as " + (QString::number(old["value"].toDouble(), 'g', 2) + " " + old["unit"].toString()).trimmed() + ".";
             auto next = state;
             next.stated[w[1] + "." + w[2]] = w.mid(3).join(' ');
             const auto was = now(w[1], w[2]);
             const auto from = causes(w[1], w[2]);
             const auto old = bodies;
             const auto were = data();
             QString table;
             if (const auto why = change(next, table); !why.isEmpty()) return why;
             said = w[1] + "." + w[2] + ": " + was + " -> " + now(w[1], w[2]);
             if (!from.isEmpty()) said += "\nIt no longer follows from " + from.join(", ") + ", so the two can contradict each other. undo lets it follow again.";
             if (!body(w[1])) said = w[1] + " has no room any more.";
             answer = compared(were, data(), {w[1], shown}, w[1] + "." + w[2]);
             if (!from.isEmpty()) answer.details["text"] = "It no longer follows from " + from.join(", ") + ". undo lets it follow again.";
             for (const auto& row : differences(old, {w[1], shown}, w[1] + "." + w[2])) said += "\n" + row;
             return {};
         }},
        {"why", "why BODY.PROPERTY", "Where a value comes from. why BODY.map says what its map is based on.", value,
         [this](const QStringList& w, QString& said) -> QString {
             if (!body(w[1])) return "There is no body " + w[1] + ".";
             if (w[2] == "map" && mapped(w[1])) return surface(data(), w[1], said);
             const auto ran = make(state, {"--why", w[1] + "." + w[2]});
             said = QString::fromUtf8(ran.out).trimmed();
             return ran.code ? QString::fromUtf8(ran.error).trimmed() : QString();
         }},
        {"load", "load FILE", "Look at a system from a file, one body on a line as JSON. The kept ones have short names, such as 1797.",
         [this](const QStringList& w) { return w.size() < 2 ? Ask{"load which file?", "", offered("systems")} : Ask{}; },
         [this](const QStringList& w, QString& said) -> QString {
             State next;
             next.sort = state.sort;
             const auto name = w.mid(1).join(' ');
             if (const auto why = read(next, QFile::exists(name) ? name : kept().value(name, name)); !why.isEmpty()) return why;
             return change(next, said);
         },
         [](const QStringList& w, const QString& start) { return w.size() < 2 && !start.isEmpty() ? files(start) : QStringList(); }},
        {"keep", "keep FILE", "Write this system into a new file, so that it stays as it is when the generator changes.",
         [](const QStringList& w) { return w.size() < 2 ? Ask{"keep in which file?", "", {}} : Ask{}; },
         [this](const QStringList& w, QString& said) -> QString {
             const auto ran = make(state, {"--keep"});
             if (ran.code) return QString::fromUtf8(ran.error).trimmed();
             QFile file(w.mid(1).join(' '));
             if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly) || file.write(ran.out) != ran.out.size() || !file.flush()) return file.fileName() + ": " + file.errorString();
             said = "Kept in " + file.fileName();
             return {};
         }},
        {"sort", "sort well | orbit", "Order the table by the depth of the gravity well, or from the star outward.",
         [](const QStringList& w) { return w.size() < 2 ? Ask{"sort by what?", "", {"well", "orbit"}} : Ask{}; },
         [this](const QStringList& w, QString& said) -> QString {
             auto next = state;
             next.sort = pick(w[1], {"well", "orbit"});
             return next.sort.isEmpty() ? "sort takes well or orbit." : change(next, said);
         }},
        {"undo", "undo", "Take back the last change.", none,
         [this](const QStringList&, QString& said) -> QString {
             if (before.empty()) return "There is nothing to take back.";
             if (const auto step = before.back().mapping) {
                 if (const auto why = edits.back(*step); !why.isEmpty()) return why;
                 if (!edits.problem.isEmpty()) news << edits.problem;
                 findMappings();
                 // Whoever looks at another one meanwhile goes on looking at it.
                 if (const auto is = settings->value("mapping"); is == step->then || (!is.isEmpty() && !mappings.find(is))) choose(step->chosen);
                 before.pop_back();
                 said = "taken back: " + step->what;
                 return {};
             }
             const auto old = before.back().state;
             const auto kept = before;
             const auto now = state;
             const auto were = bodies;
             const auto had = data();
             if (const auto why = change(old, said); !why.isEmpty()) return why;
             if (old.seed == now.seed && old.stated != now.stated) { // the same bodies, so what differs says more than the table
                 QStringList of{shown};
                 for (const auto& stated : {old.stated, now.stated})
                     for (auto it = stated.begin(); it != stated.end(); ++it)
                         if (old.stated.value(it.key()) != now.stated.value(it.key())) of.prepend(it.key().section('.', 0, -2));
                 if (const auto rows = differences(were, of); !rows.isEmpty()) said = rows.join('\n');
                 answer = compared(had, data(), of);
             }
             before = kept;
             before.pop_back();
             return {};
         }},
        {"where", "where", "The body that one looks at, from where short names go, with the way to it.", none,
         [this](const QStringList&, QString& said) -> QString {
             QString way;
             for (const auto* b = body(state.at); b && !b->parent.isEmpty(); b = body(b->parent)) way = "/" + b->id.section('.', -1) + way;
             said = (way.isEmpty() ? "/" : way) + "   " + state.at + ", " + what(*body(state.at)) + (state.file.isEmpty() ? ", seed " : ", ") + state.seed.section('/', -1);
             return {};
         }},
        {"values", "values [BODY]", "All values of a body, and where each comes from.", none,
         [this](const QStringList& w, QString& said) { return allValues(w.value(1, state.at), said); },
         [this](const QStringList& w, const QString&) { return w.size() < 2 ? idsFromHere() : QStringList(); }},
        {"navigator", "navigator", "Open a window with the figure. There can be several.", none,
         [this](const QStringList&, QString&) { return openNavigator ? openNavigator() : "There is no display here."; }},
        {"ray", "ray COMMAND", "A command of Ray, whatever its word. A word that is not one of these goes there by itself.",
         [](const QStringList& w) { return w.size() < 2 ? Ask{"ray which command?", "", Ray::words()} : Ask{}; },
         [this](const QStringList& w, QString&) -> QString {
             if (!Ray::knows(w[1])) return "Ray has no word " + w[1] + ". help ray lists them.";
             return ray ? ray->run(w.mid(1).join(' ')) : "Ray is not here.";
         }},
        {"show", "show [NUMBER]", "All that an answer holds, by the number behind it. Alone, it takes the last one that has more to say.", none,
         [this](const QStringList& w, QString& said) -> QString {
             bool number = w.size() < 2;
             const int id = w.value(1).toInt(&number) * (w.size() > 1);
             if (w.size() > 1 && !number) return w[1] + " is no number.";
             said = entries.text(id);
             answer.open = true;
             return said.isEmpty() ? w.size() > 1 ? "There is no answer " + w[1] + "." : "No answer has more to say." : QString();
         }},
        {"quit", "quit", "End the program and its windows.", none,
         [this](const QStringList&, QString&) { return quit ? quit(), QString() : "Nothing here can end."; }},
        {"help", "help [WORD]", "All words, or one of them. help ray lists those of Ray.", none,
         [this](const QStringList& w, QString& said) -> QString {
             said = help(w.mid(1));
             return said.isEmpty() ? "There is no word " + w.mid(1).join(' ') + "." : QString();
         },
         [this](const QStringList& w, const QString&) { return w.size() < 2 ? offered("commands") : QStringList(); }},
    };
    for (auto& w : words) w.takes = QStringList{"at", "snapshot", "picture", "list", "values", "tree"}.contains(w.name) ? Takes::Body : QStringList{"state", "why"}.contains(w.name) ? Takes::Value : w.name == "go" ? Takes::Place : Takes::Nothing;
}

QString Line::prompt() const { return question.isEmpty() ? question : question + choices(asked.options); }

const Line::Word* Line::find(const QString& name) const {
    const auto it = std::find_if(words.begin(), words.end(), [&](const auto& w) { return w.name == name; });
    return it == words.end() ? nullptr : &*it;
}
const Line::Body* Line::body(const QString& id) const {
    const auto it = std::find_if(bodies.begin(), bodies.end(), [&](const auto& b) { return b.id == id; });
    return it == bodies.end() ? nullptr : &*it;
}
QStringList Line::ids() const {
    QStringList all;
    for (const auto& b : bodies) all << b.id;
    return all;
}

QStringList Line::idsFromHere() const {
    auto all = near(state.at) + ids();
    return all.removeDuplicates(), all;
}
QStringList Line::reachable() const {
    auto all = idsFromHere();
    if (places) all.removeIf([&](const QString& id) { return !worlds.contains(reach(id)); });
    return all;
}
QStringList Line::names() const {
    QStringList all;
    for (const auto& w : words) all << w.name;
    all += Ray::words();
    return all.removeDuplicates(), all; // a word of Ray's that is one here too goes through `ray`
}
std::vector<QJsonObject> Line::values() const {
    std::vector<QJsonObject> all;
    for (const auto& b : bodies) all.push_back(b.data);
    return all;
}
// kept-1797.jsonl is 1797. The path is as somebody would type it from here.
QMap<QString, QString> Line::kept() const {
    QMap<QString, QString> all;
    if (systems.isEmpty()) return all;
    for (const auto& file : QDir(systems).entryInfoList({"*.jsonl"}, QDir::Files, QDir::Name)) {
        const auto name = file.completeBaseName(), near = QDir::current().relativeFilePath(file.absoluteFilePath());
        all[name.startsWith("kept-") ? name.mid(5) : name] = near.startsWith("..") ? file.absoluteFilePath() : near;
    }
    return all;
}

QString Line::read(State& to, const QString& name) {
    QFile file(name);
    if (!file.open(QIODevice::ReadOnly)) return name + ": " + file.errorString();
    to.seed = name, to.file = file.read(20000001);
    return to.file.size() > 20000000 ? name + " is too large." : to.file.isEmpty() ? name + " is empty." : QString();
}

QString Line::begin(const QString& system) {
    const auto rules = generate({"--rules"}, {});
    if (rules.code) return "The generator does not answer: " + QString::fromUtf8(rules.error).trimmed();
    for (const auto& row : QString::fromUtf8(rules.out).split('\n', Qt::SkipEmptyParts)) {
        const auto cells = row.split('\t');
        for (const auto& kind : cells.value(1).split(',')) properties[kind] << cells[0];
    }
    for (auto& names : properties) names = knownFirst(names);
    State first;
    first.seed = system;
    bool number = false;
    system.toULongLong(&number);
    if (!number)
        if (const auto why = read(first, system); !why.isEmpty()) return why;
    QString said;
    const auto why = change(first, said);
    before.clear();
    return why;
}

Line::Ran Line::make(const State& of, const QStringList& more) const {
    QStringList all{of.file.isEmpty() ? of.seed : "-"};
    for (auto it = of.stated.begin(); it != of.stated.end(); ++it) all << "--set" << it.key() + "=" + it.value();
    return generate(all + more, of.file);
}

QString Line::change(const State& wanted, QString& said) {
    auto next = wanted;
    const auto ran = make(next);
    if (ran.code) return QString::fromUtf8(ran.error).trimmed();
    std::vector<Body> made;
    QJsonArray speaks;
    for (const auto& line : ran.out.split('\n')) {
        const auto o = QJsonDocument::fromJson(line).object();
        if (o.contains("id")) made.push_back({o["id"].toString(), o["parent"].toString(), o["kind"].toString(), o});
        else if (!o.isEmpty()) speaks << o;
    }
    if (made.empty()) return "The generator made nothing.";
    // A statement can push away the body that one looks at.
    if (std::none_of(made.begin(), made.end(), [&](const auto& b) { return b.id == next.at; })) next.at = made[0].id;
    const auto was = json();
    if (!(next == state)) before.push_back({state});
    if (next.at != state.at || next.seed != state.seed) from = 0;
    // The same name is another body in another system. Ray goes on showing the old one.
    if (next.seed != state.seed && !bodies.empty()) {
        if (ray && ray->shows(world.file)) news << "Ray still shows " + shown + " of the system before.";
        shown.clear(), world = {};
        showing();
    }
    state = next, bodies = std::move(made), about = speaks;
    if (state.stated.isEmpty() && !first.contains(state.seed))
        for (const auto& b : bodies) first[state.seed][b.id] = b.data;
    // A star that a file states is a real one, and nobody makes up its neighbors.
    const auto star = first[state.seed].value(bodies[0].id, bodies[0].data);
    const auto seed = star["seed"].isDouble() && (state.file.isEmpty() || star["mass"].toObject()["origin"] != "stated") ? std::optional(star["seed"].toVariant().toULongLong()) : std::nullopt;
    if (std::exchange(signsOf, seed) != seed) signs = seed && beyond ? beyond(*seed) : QJsonArray();
    worlds = {};
    if (places)
        for (const auto all = data(); const auto& b : bodies)
            if (const auto there = places(all, b.id); !there.isEmpty()) worlds[b.id] = QJsonArray::fromStringList(there);
    findPlates();
    letThrough();
    said = table(state, state.at);
    follow();
    // One line for each thing that is not as it was.
    const auto is = json();
    for (const auto& key : is.keys())
        if (is[key] != was[key] && tell) tell({{"changed", key}, {"to", is[key]}});
    if (const auto remarks = QString::fromUtf8(ran.error).trimmed(); !remarks.isEmpty()) said += "\n" + remarks;
    return {};
}

void Line::explain() {
    for (const auto& s : world.said)
        if (!explained.contains(s)) news << s;
    explained = world.said;
}

Ray::Goal Line::goal() const { return world.spot ? *world.spot : Ray::Goal{world.places.contains(place) ? place : world.places.value(0)}; }

// The body that Ray shows or loads, since somebody may look at another one.
void Line::showing() {
    const auto is = ray && ray->shows(world.file) ? shown : QString();
    if (std::exchange(told, is) != is && tell) tell({{"changed", "shown"}, {"to", is}});
}

void Line::follow() {
    if (!scene || shown.isEmpty()) return;
    const auto was = world;
    world = body(shown) ? scene(data(), shown, place) : Scene{{}, {}, {}, {}, "There is no " + shown + " any more."};
    if (!ray || !ray->shows(was.file)) return;
    if (!world.refused.isEmpty()) {
        const auto why = std::exchange(world.refused, {});
        world = was, world.refused = why; // Ray still shows it
        news << why + " Ray stays as it is.";
        return;
    }
    if (world.file == was.file) return;
    const bool stay = world.ground == was.ground;
    ray->show(world.file, goal(), stay);
    explain();
    // A window shows by itself that Ray loads.
    if (!watched || !watched()) news << "Ray loads it again.";
    if (!stay) news << "The ground is another one, so you begin at " + place + ".";
}

QJsonArray Line::data() const {
    QJsonArray all;
    for (const auto& b : bodies) all << b.data;
    return all;
}

void Line::letThrough() {
    passing = filter.passing(values());
}

QString Line::look(const std::function<void()>& other, QString& said) {
    const auto was = json();
    const auto text = filter.text();
    other();
    letThrough();
    const auto is = json();
    for (const char* key : {"filter", "passing", "from"})
        if (is[key] != was[key] && tell) tell({{"changed", key}, {"to", is[key]}});
    if (filter.text() != text) said = filter.empty() ? "All " + QString::number(bodies.size()) + " bodies show." : QString("%1 of %2 bodies%3%4").arg(passing.size()).arg(bodies.size()).arg(passing.isEmpty() ? "." : ": ", passing.join(", "));
    return {};
}

// The generator's table for people, without the bodies that the filter holds back.
QString Line::table(const State& of, const QString& at) const {
    QStringList show{"--table", "--at", at};
    if (of.sort == "orbit") show << "--orbit";
    auto rows = QString::fromUtf8(make(of, show).out).split('\n');
    if (!filter.empty())
        rows.removeIf([&](const QString& row) {
            const auto id = row.section(' ', 0, 0);
            return id != at && body(id) && !passing.contains(id);
        });
    while (!rows.isEmpty() && rows.last().isEmpty()) rows.removeLast();
    return rows.join('\n');
}

QStringList Line::allProperties() const {
    QStringList all{"kind"};
    for (const auto& names : properties)
        for (const auto& name : names)
            if (!all.contains(name)) all << name;
    return knownFirst(all);
}

void Line::findPlates() {
    QStringList same;
    for (const auto& b : bodies)
        if (first[state.seed].value(b.id) == b.data) same << b.id;
    if (pictures) plates = pictures(state.seed, data(), same);
}
void Line::findMappings() {
    const auto was = mappings;
    if (readMappings) mappings = readMappings(), edits.over(mappings);
    if (mappings.json() != was.json() && tell) tell({{"changed", "mappings"}, {"to", mappings.json()}});
    for (const auto& f : mappings.faults)
        if (!was.faults.contains(f)) news << f;
}
void Line::choose(const QString& mapping) {
    if (settings->value("mapping") == mapping || !settings->set("mapping", mapping).isEmpty()) return;
    if (keep) keep();
    if (tell) tell({{"changed", "settings"}, {"to", remembered()}});
}
QJsonObject Line::remembered() const {
    QJsonObject all;
    if (settings)
        for (auto it = settings->all().begin(); it != settings->all().end(); ++it) all[it.key()] = it.value();
    return all;
}
void Line::remember(const QStringList& remarks) {
    news << remarks;
    findMappings();
    if (const auto name = settings ? settings->value("mapping") : QString(); !name.isEmpty() && !mappings.find(name)) news << "The mapping " + name + " of the settings is not there any more.";
    if (const auto all = std::exchange(news, {}); !all.isEmpty() && tell) tell({{"said", all.join('\n')}, {"from", "settings"}});
}
void Line::renew() {
    findPlates();
    if (tell) tell({{"changed", "plates"}, {"to", plates}});
}

QStringList Line::differences(const std::vector<Body>& old, const QStringList& of, const QString& without) const {
    QStringList rows;
    const auto bare = [](const QString& v) { return v == "none" ? v : v.section(", ", 0, -2); };
    for (const auto& b : old) {
        const auto* is = body(b.id);
        if (!is || !of.contains(b.id)) continue;
        for (const auto& name : known)
            if (const auto from = bare(text(b, name)), to = bare(text(*is, name)); from != to && b.id + "." + name != without) rows << b.id + "." + name + ": " + from + " -> " + to;
    }
    return rows;
}

// What a value follows from, or nothing if somebody stated it or it was drawn.
QStringList Line::causes(const QString& id, const QString& property) const {
    QStringList names;
    const auto* b = body(id);
    if (!b || b->data[property].toObject()["origin"] != "follows") return names;
    static const QRegularExpression asked("^  asked (\\S+) =", QRegularExpression::MultilineOption);
    for (auto all = asked.globalMatch(QString::fromUtf8(make(state, {"--why", id + "." + property}).out)); all.hasNext();) names << all.next().captured(1);
    return names;
}

QJsonObject Line::json() const {
    QJsonObject stated;
    for (auto it = state.stated.begin(); it != state.stated.end(); ++it) stated[it.key()] = it.value();
    return {{"seed", state.seed}, {"at", state.at}, {"sort", state.sort}, {"stated", stated}, {"about", about}, {"bodies", data()}, {"filter", filter.text()}, {"passing", filter.empty() ? QJsonValue() : QJsonArray::fromStringList(passing)}, {"from", from}, {"worlds", worlds}, {"signs", signs}, {"paints", bool(paint)}};
}
QJsonObject Line::everything() const {
    auto o = json();
    o["history"] = QJsonArray::fromStringList(history);
    o["prompt"] = question, o["asks"] = asked.kind, o["options"] = QJsonArray::fromStringList(asked.options);
    o["running"] = ray && ray->running(), o["loading"] = ray ? ray->loading() : QJsonObject(), o["shown"] = told, o["plates"] = plates, o["settings"] = remembered(), o["entries"] = entries.all(), o["mappings"] = mappings.json();
    return {{"now", o}};
}

QString Line::now(const QString& id, const QString& property) const {
    const auto* b = body(id);
    return b ? text(*b, property) : "none";
}
QString Line::text(const Body& of, const QString& property) {
    const auto v = of.data[property].toObject();
    if (v["value"].isUndefined() || v["value"].isNull()) return "none";
    return (v["value"].isString() ? v["value"].toString() : QString::number(v["value"].toDouble(), 'g', 4)) + (v.contains("unit") ? " " + v["unit"].toString() : QString()) + ", " + v["origin"].toString();
}

const std::vector<Line::Alias>& Line::aliases() {
    static const std::vector<Alias> all{{"ls", "list", ""}, {"cd", "at", "/"}, {"pwd", "where", ""}, {"cat", "values", ""}, {"man", "help", ""}, {"history", "list history", ""}, {"exit", "quit", ""}};
    return all;
}
void Line::unalias(QStringList& all) {
    if (all.isEmpty()) return;
    for (const auto& a : aliases())
        if (a.name == all[0] && !Ray::knows(a.name)) {
            auto rest = all.mid(1);
            if (a.name == "ls") rest.removeIf([](const QString& w) { return w.startsWith('-'); }); // the hand types ls -l by itself
            if (rest.isEmpty() && !a.alone.isEmpty()) rest << a.alone;
            all = split(a.words) + rest;
            return;
        }
}
QString Line::helpOf(const Word& word) {
    QStringList also;
    for (const auto& a : aliases())
        if (a.words.section(' ', 0, 0) == word.name) also << a.name + (a.words == word.name ? QString() : " for " + a.words);
    return word.help + (also.isEmpty() ? QString() : " Also: " + also.join(", ") + ".");
}

QStringList Line::split(const QString& text) { return text.simplified().split(' ', Qt::SkipEmptyParts); }

// ---- Names, from the body that one looks at

QString Line::step(const QString& from, const QString& name) const {
    if (name == ".") return from;
    if (name == "..") return body(from) ? body(from)->parent : QString();
    const auto it = std::find_if(bodies.begin(), bodies.end(), [&](const auto& b) { return b.parent == from && (b.id == name || b.id == from + "." + name); });
    return it == bodies.end() ? QString() : it->id;
}
QString Line::reach(const QString& name) const {
    if (body(name)) return name; // the same from everywhere
    if (!name.contains('/')) return step(state.at, name);
    const bool top = name.startsWith('/');
    auto here = top ? bodies[0].id : state.at;
    const auto parts = name.split('/', Qt::SkipEmptyParts);
    for (int k = 0; k < parts.size() && !here.isEmpty(); ++k) here = !k && !top && body(parts[k]) ? parts[k] : step(here, parts[k]);
    return here;
}
bool Line::has(const QString& id, const QString& property) const { return body(id) && (properties[body(id)->kind].contains(property) || (property == "map" && mapped(id))); }
bool Line::mapped(const QString& id) const { return surface && body(id) && (body(id)->kind == "planet" || body(id)->kind == "moon"); }

QString Line::whole(QStringList& all) const {
    const auto* word = all.size() > 1 ? find(all[0]) : nullptr;
    // A spot is several words, and always the same ones.
    if (word && word->takes == Takes::Place)
        for (const int from : {1, 2}) {
            if (!Coordinates::begins(all.value(from)) || body(all[from])) continue;
            if (from == 1 && !worlds.contains(state.at)) return "go " + all.mid(1).join(' ') + " needs a body that Ray can show, and " + state.at + " is none.";
            if (from == 1) all.insert(1, state.at);
            if (const auto spot = Coordinates::read(all.mid(2).join(' '))) all = all.mid(0, 2) + split(spot->text());
            break;
        }
    const int k = word && all.size() > 2 && all[1] == "-a" ? 2 : 1; // tree -a BODY
    if (!word || word->takes == Takes::Nothing || body(all[k])) return {};
    const auto name = all[k];
    if (name == ".." && step(state.at, name).isEmpty()) return state.at + " circles nothing here.";
    const auto dot = name.lastIndexOf('.'), slash = name.lastIndexOf('/');
    if (word->takes == Takes::Body) {
        if (const auto id = reach(name); !id.isEmpty()) all[k] = id;
        return {};
    }
    // "p4.m1.mass" means the same from everywhere, and what one is at comes after that.
    if (word->takes == Takes::Value && dot > 0 && has(name.left(dot), name.mid(dot + 1))) return all[1] = name.left(dot), all.insert(2, name.mid(dot + 1)), QString();
    std::vector<QStringList> fit;
    const auto add = [&](const QStringList& one) { if (std::find(fit.begin(), fit.end(), one) == fit.end()) fit.push_back(one); };
    if (const auto id = reach(name); !id.isEmpty()) add({id});
    if (word->takes == Takes::Place) {
        if (const auto place = pick(name, worlds[state.at].toVariant().toStringList()); !place.isEmpty() && all.size() == 2) add({state.at, place});
        if (fit.empty() && std::any_of(worlds.begin(), worlds.end(), [&](const auto& there) { return there.toArray().contains(name); })) return "go " + name + " needs a body that Ray can show, and " + state.at + " is none.";
    } else {
        if (has(state.at, name)) add({state.at, name});
        for (const auto cut : {dot, slash})
            if (cut > 0 || (cut == 0 && cut == slash))
                if (const auto id = reach(name.left(cut + (cut == slash))); has(id, name.mid(cut + 1))) add({id, name.mid(cut + 1)});
        if (fit.empty()) {
            if (dot <= 0) return "There is no body " + name + ", and " + state.at + " has no value of that name.";
            all[1] = name.left(dot), all.insert(2, name.mid(dot + 1)); // so that the word can say what is wrong
        }
    }
    if (fit.size() > 1) {
        QStringList both;
        for (const auto& one : fit) both << (one.size() < 2 ? "the body " + one[0] : word->takes == Takes::Value ? "the value " + one.join('.') : "the place " + one[1] + " on " + one[0]);
        return name + " can be " + both.join(" or ") + ". Write more of the name.";
    }
    if (fit.size() == 1) all = all.mid(0, 1) + fit[0] + all.mid(2);
    return {};
}

// The short names come first, since one is there.
QStringList Line::near(const QString& of) const {
    QStringList all;
    for (const auto& b : bodies)
        if (b.parent == of) all << (b.id.startsWith(of + ".") ? b.id.mid(of.size() + 1) : b.id);
    return all;
}
QStringList Line::offers(Takes takes, const QString& start) const {
    const auto slash = start.lastIndexOf('/'), dot = start.lastIndexOf('.');
    const auto here = slash < 0 ? state.at : reach(start.left(slash + 1));
    QStringList all;
    const auto add = [&](const QStringList& names, const QString& before) { for (const auto& n : names) all << before + n; };
    if (slash >= 0) add(near(here), start.left(slash + 1));
    else if (takes == Takes::Place) add(offered("places", here), {});
    if (takes == Takes::Value && body(here)) add(properties[body(here)->kind], start.left(slash + 1));
    if (takes == Takes::Value && dot > 0)
        if (const auto* b = body(reach(start.left(dot)))) add(properties[b->kind], start.left(dot + 1));
    return all;
}

void Line::ask(const Ask& next) {
    const bool same = next.question == question;
    asked = next, question = next.question;
    if (!same && tell) tell({{"prompt", question}, {"asks", asked.kind}, {"options", QJsonArray::fromStringList(asked.options)}});
}

void Line::cancel(const QString& from) {
    if (waiting.isEmpty()) return;
    if (tell) tell({{"said", waiting[0] + " ended, and nothing changed."}, {"from", from}});
    waiting.clear();
    ask({});
}

bool Line::take(const QString& line, const QString& from, const QString& pane) {
    auto text = line.simplified(); // as somebody typed it, if it is a whole command
    auto all = split(text);
    if (!waiting.isEmpty()) {
        if (all.isEmpty()) return cancel(from), true;
        // A whole command ends the one that waits. Anything else is the answer.
        if (!asked.options.contains(all[0])) unalias(all);
        if (!asked.options.contains(all[0]) && (find(all[0]) || Ray::knows(all[0]))) cancel(from);
        else {
            if (all.size() == 1 && !asked.options.isEmpty())
                if (const auto option = pick(all[0], asked.options); !option.isEmpty()) all[0] = option;
            all = waiting + all;
            text.clear();
        }
    } else if (all.isEmpty()) {
        if (last.isEmpty()) return true;
        text = last, all = split(last);
    }
    unalias(all);
    const auto trouble = whole(all);
    if (const auto* word = find(all[0]); word && trouble.isEmpty())
        if (const auto next = word->missing(all); !next.question.isEmpty()) {
            waiting = all;
            ask(next);
            return true;
        }
    waiting.clear();
    ask({});
    return finish(all, from, pane, text, trouble);
}

QString Line::outline() const {
    const auto star = bodies.empty() ? QString() : now(bodies[0].id, "class").section(',', 0, 0);
    return (state.file.isEmpty() ? "system " + state.seed : state.seed.section('/', -1)) + ", " + (star.isEmpty() || star == "none" ? QString() : "star " + star + ", ") + QString("%1 bodies").arg(bodies.size());
}

bool Line::finish(const QStringList& all, const QString& from, const QString& pane, const QString& typed, const QString& trouble) {
    const auto* word = find(all[0]);
    // As one would type it, so that the history is a script.
    auto written = all;
    // What a window sets by itself is no command that somebody gave.
    if (const auto* k = all[0] == "set" ? Settings::find(all.value(1)) : nullptr; k && k->quiet && all.size() > 2) {
        QString said;
        const auto why = word->run(all, said);
        if (!why.isEmpty() && tell) tell({{"refused", why}, {"from", from}});
        return why.isEmpty();
    }
    if ((all[0] == "state" || all[0] == "why") && all.size() > 2) written[1] += "." + written.takeAt(2);
    const auto command = written.join(' ');
    if (pane.isEmpty()) last = command; // an empty line repeats what somebody typed
    // Many small moves are one.
    if (all[0] == "pan" && !history.isEmpty() && history.last().startsWith("pan ") && !command.contains('+') && !command.contains('-')) history.last() = command;
    else if (all[0] == "set" && all.size() > 2 && !history.isEmpty() && history.last().startsWith("set " + all[1] + " ")) history.last() = command;
    else history << command;
    // Between the two states of its entry stands all that a command says, as text for
    // scripts. Who draws entries leaves that out.
    const auto hear = [&](const char* key, const QString& text) {
        if (!text.isEmpty() && tell) tell({{key, text}, {"from", from}});
    };
    answer = {};
    if (const auto e = entries.begin(all, command, pane, typed); tell) tell({{"entry", e}, {"from", from}});
    hear("line", command);
    runs = true, asides.clear();
    QString said, why;
    if (!trouble.isEmpty()) why = trouble;
    else if (word) why = word->run(all, said);
    else if (!Ray::knows(all[0])) why = "There is no word " + all[0] + ". help lists them.";
    else why = ray ? ray->run(command) : "Ray is not here.";
    hear("refused", why), hear("said", said);
    answer.refused = why, answer.notes = std::exchange(news, {});
    hear("said", answer.notes.join('\n'));
    runs = false, answer.notes = asides + answer.notes; // these have been heard already
    const auto kind = all[0];
    if (why.isEmpty() && answer.summary.isEmpty()) {
        if (kind != "show" && said.contains("\nbody ")) { // the figure shows what this table says
            if (kind == "at" || kind == "up") {
                const auto around = std::count_if(bodies.begin(), bodies.end(), [&](const auto& b) { return b.parent == state.at; });
                answer.summary = "looks at " + state.at + (around ? QString(", with %1 around it").arg(around) : QString());
            } else answer.summary = kind == "sort" ? "by " + QString(state.sort == "orbit" ? "orbit" : "gravity well") : outline();
            answer.details["text"] = said;
        } else if (kind == "help" && all.size() < 2) answer.summary = "all words", answer.details["text"] = said, answer.open = true;
        else if (kind == "set" && all.size() < 2) answer.summary = "all settings", answer.details["text"] = said, answer.open = true;
        else if (kind == "set") answer.summary = said.section('\n', 0, 0), answer.notes = said.section('\n', 1).split('\n', Qt::SkipEmptyParts) + answer.notes;
        else {
            answer.read(said);
            if (kind == "help" || kind == "why" || kind == "show") answer.open = true;
        }
        if (kind == "pan") {
            QMap<double, QString> around;
            for (const auto& b : bodies)
                if (b.parent == state.at) around[b.data["orbit"].toObject()["value"].toDouble()] = b.id;
            const auto names = around.values();
            if (!names.isEmpty()) answer.summary = "strip moved to " + names[std::clamp(int(this->from), 0, int(names.size()) - 1)];
        }
    }
    if (const auto e = entries.end(answer); tell) tell({{"entry", e}, {"from", from}});
    return why.isEmpty();
}

QString Line::help(const QStringList& about) const {
    if (about.isEmpty()) {
        QString text;
        for (const auto& w : words) text += w.usage.leftJustified(28) + helpOf(w) + "\n";
        return text + "\nA word that lacks something asks for it. An empty line repeats the last command, or ends one that asks. Tab completes.\nhelp ray lists the commands of Ray, which work here too.";
    }
    if (about[0] == "ray") return Ray::help();
    auto full = about;
    unalias(full);
    if (const auto* w = find(full[0])) return w->usage + "\n" + helpOf(*w);
    return Ray::knows(about[0]) ? Ray::help(about.join(' ')) : QString();
}

std::pair<std::string, std::vector<std::string>> Line::complete(const std::string& typed) const {
    const auto text = QString::fromStdString(typed);
    const auto cut = text.lastIndexOf(' ') + 1;
    const auto head = text.left(cut), start = text.mid(cut);
    // An answer goes on with the command that waits, unless a whole one begins.
    auto done = split(head);
    if (done.size() == 1 && done[0] != "cd") unalias(done);
    else if (!done.isEmpty()) { // cd alone goes to the star, and here somebody goes on
        auto word = done.mid(0, 1);
        unalias(word), done = word.mid(0, word[0] == "at" ? 1 : word.size()) + done.mid(1);
    }
    if (!waiting.isEmpty() && (done.isEmpty() || !(find(done[0]) || Ray::knows(done[0])))) done = waiting + done;
    whole(done);
    const auto ofRay = [](const QString& what) {
        auto [all, offers] = Ray::complete(what.toStdString());
        if (offers.empty() && all != what.toStdString()) offers = Ray::complete(all).second; // the way ends here, but not at one name
        return std::pair{all, offers};
    };
    QStringList options;
    const auto* word = done.isEmpty() ? nullptr : find(done[0]);
    if (done.isEmpty()) options = names();
    else if (!word) return ofRay(text);
    else if (done[0] == "ray" && done.size() > 1) {
        const auto before = text.left(text.indexOf(done[1]));
        const auto [all, offers] = ofRay(text.mid(before.size()));
        return {before.toStdString() + all, offers};
    } else {
        const auto missing = word->missing(done).options;
        if (done.size() == 1 && word->takes != Takes::Nothing) options = offers(word->takes, start);
        options = word->takes == Takes::Place ? options + missing : missing + options; // where one is, a place is nearer than another body
        if (word->more) options << word->more(done, start);
        if (const auto dot = start.lastIndexOf('.'); word->name == "why" && done.size() == 1 && mapped(dot > 0 ? reach(start.left(dot)) : state.at)) options << start.left(dot + 1) + "map";
    }
    options.removeDuplicates();
    std::vector<std::string> like;
    QString common;
    for (const auto& o : options)
        if (o.startsWith(start)) {
            if (like.empty()) common = o;
            while (!o.startsWith(common)) common.chop(1);
            like.push_back(o.toStdString());
        }
    if (like.empty() && done.isEmpty() && !start.isEmpty())
        for (const auto& a : aliases())
            if (a.name.startsWith(start)) return {(a.name + (a.name == "cd" || a.name == "cat" || a.name == "man" ? " " : "")).toStdString(), {}};
    if (like.empty()) return {typed, {}};
    if (like.size() > 1) return {(head + common).toStdString(), like};
    // A space, if something has to come next, or can come after the word itself.
    bool on = false;
    if (done.isEmpty()) {
        const auto* w = find(common);
        on = w ? w->more || !w->missing({common}).question.isEmpty() : Ray::complete(common.toStdString()).first.ends_with(' ');
    } else if (!common.endsWith('/')) {
        auto next = done + QStringList{common};
        on = whole(next).isEmpty() && !word->missing(next).question.isEmpty();
    }
    return {(head + common + (on ? " " : "")).toStdString(), {}};
}
