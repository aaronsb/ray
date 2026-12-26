#include "settings.h"
#include <QDir>
#include <QFile>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <algorithm>
#include <cmath>
#include <utility>

namespace {
std::function<QString(const QStringList&)> one(const QStringList& of) {
    return [of](const QStringList& w) { return w.size() == 1 && of.contains(w[0]) ? QString() : "it takes " + of.join(", ") + "."; };
}
QString exposure(const QStringList& w) {
    static const QStringList modes{"eye", "camera", "fixed"};
    bool number = true;
    const double stops = w.size() > 1 ? w[1].toDouble(&number) : 0;
    return !w.isEmpty() && w.size() < 3 && modes.contains(w[0]) && number && std::abs(stops) <= 10 ? QString() : "it takes eye, camera or fixed, and stops from -10 to 10.";
}
QString name(const QStringList& w) {
    static const QRegularExpression form("^[a-z0-9][a-z0-9-]*$");
    return w.size() == 1 && form.match(w[0]).hasMatch() ? QString() : "it takes the name of a mapping.";
}
const QStringList sizes{"1", "1.25", "1.5", "1.75", "2", "2.25", "2.5", "2.75", "3"};
QString bytes(const QStringList& w) {
    static const QRegularExpression form("^[A-Za-z0-9+/=]+$");
    return w.size() == 1 && w[0].size() < 100000 && form.match(w[0]).hasMatch() ? QString() : "a window writes it, and nobody else can.";
}
} // namespace

const std::vector<Settings::Known>& Settings::known() {
    static const std::vector<Known> all{
        {"mode", "mode dark | light | desktop", "The colors of the window. desktop follows the settings there.", {"dark", "light", "desktop"}, false, one({"dark", "light", "desktop"}), "desktop"},
        {"size", "size 1 ... 3", "How large the letters and the figures of the window are, in steps of a quarter. Without it, as the screen needs it.", sizes, false, one(sizes), "as the screen needs it"},
        {"lines", "lines quiet | summary | all", "How much the command line prints.", {"quiet", "summary", "all"}, false, one({"quiet", "summary", "all"}), "summary"},
        {"atlas", "atlas open | closed", "Whether the map of the whole surface shows beside a body that nothing circles.", {"open", "closed"}, false, one({"open", "closed"}), "open"},
        {"atlas-with-others", "atlas-with-others open | closed", "The same for a body that others circle, where the map takes room from them.", {"open", "closed"}, false, one({"open", "closed"}), "closed"},
        {"exposure", "exposure eye | camera | fixed [STOPS]", "How bright Ray's picture is, and what sets it. Each stop doubles or halves the light.", {"eye", "camera", "fixed"}, false, exposure, "eye"},
        {"mapping", "mapping NAME", "Which light becomes which color, a file in the folder mappings.", {}, false, name, "eye"},
        {"panes", "panes NAME ...", "The panes that are open.", {}, true, [](const QStringList& w) { return w.isEmpty() ? QString("it takes the names of panes.") : QString(); }},
        {"arrangement", "arrangement", "Where the panes are, as the window says it. Without it they stand as at first.", {}, true, bytes},
        {"window", "window", "Where the window is, as the desktop says it.", {}, true, bytes},
    };
    return all;
}
const Settings::Known* Settings::find(const QString& name) {
    const auto& all = known();
    const auto it = std::find_if(all.begin(), all.end(), [&](const auto& k) { return k.name == name; });
    return it == all.end() ? nullptr : &*it;
}

QString Settings::holds(const QString& name, const QString& value) {
    const auto* k = find(name);
    return value.isEmpty() && k ? k->usual : value;
}
QString Settings::text(const QString& name, const QString& value) {
    const auto stops = name == "exposure" ? value.section(' ', 1) : QString();
    return name.left(1).toUpper() + name.mid(1) + ": " + (value.isEmpty() ? holds(name, value) : value.section(' ', 0, 0)) + (stops.isEmpty() ? "" : ", " + stops + (std::abs(stops.toDouble()) == 1 ? " stop" : " stops"));
}

QString Settings::usual() {
    if (const auto own = qEnvironmentVariable("SPLATIVERSE_SETTINGS"); !own.isEmpty()) return own;
    return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + "/splativerse";
}
Settings::Settings(const QString& folder) : at(QDir(folder).absolutePath()) {}

// "mode dark  # by day" is the name mode and the value dark.
QStringList Settings::parse(const QString& text) {
    lines.clear(), values.clear();
    QStringList remarks;
    auto rows = text.split('\n');
    if (rows.last().isEmpty()) rows.removeLast();
    for (int k = 0; k < rows.size(); ++k) {
        lines.push_back({rows[k], {}});
        const auto words = rows[k].section('#', 0, 0).simplified().split(' ', Qt::SkipEmptyParts);
        if (words.isEmpty()) continue;
        const auto is = [&](const QString& why) { remarks << QString("%1, line %2: %3. The line stays, and does not count.").arg(file()).arg(k + 1).arg(why); };
        const auto* k_ = find(words[0]);
        if (!k_) is("there is no setting " + words[0].left(40));
        else if (values.contains(words[0])) is(words[0] + " stands there twice, and the first one counts");
        else if (auto why = k_->wrong(words.mid(1)); !why.isEmpty()) why.chop(1), is(words[0] + " is " + (words.size() > 1 ? words.mid(1).join(' ').left(40) : "empty") + ", but " + why);
        else lines.back().name = words[0], values[words[0]] = words.mid(1).join(' ');
    }
    return remarks;
}

QStringList Settings::read() {
    QFile from(file());
    changed.clear();
    if (!from.exists()) return parse({});
    if (!from.open(QIODevice::ReadOnly)) return parse({}), QStringList{file() + ": " + from.errorString()};
    const auto bytes = from.readAll();
    auto remarks = parse(QString::fromUtf8(bytes));
    if (QString::fromUtf8(bytes).toUtf8() != bytes) remarks << file() + " is no text in UTF-8, so nothing will be written there.";
    return remarks;
}

QString Settings::set(const QString& name, const QString& value) {
    const auto* k = find(name);
    if (!k) return "There is no setting " + name + ".";
    const auto words = value.simplified().split(' ', Qt::SkipEmptyParts);
    if (!words.isEmpty())
        if (const auto why = k->wrong(words); !why.isEmpty()) return name + ": " + why;
    const auto next = words.join(' ');
    if (values.value(name) == next) return {};
    next.isEmpty() ? void(values.remove(name)) : void(values[name] = next);
    if (!changed.contains(name)) changed << name;
    return {};
}

QString Settings::write() {
    if (changed.isEmpty()) return {};
    const auto mine = values;
    const auto names = changed;
    QFile from(file());
    if (from.exists()) { // somebody may have edited it, or another navigator is open
        if (!from.open(QIODevice::ReadOnly)) return file() + ": " + from.errorString();
        const auto bytes = from.readAll();
        const auto text = QString::fromUtf8(bytes);
        if (text.toUtf8() != bytes) return file() + " is no text in UTF-8, so nothing is written there.";
        parse(text);
    } else parse("# What the navigator remembers. A line that it does not understand stays as it is.\n");
    for (const auto& name : names) {
        const auto value = mine.value(name);
        const auto it = std::find_if(lines.begin(), lines.end(), [&](const Line& l) { return l.name == name; });
        if (value.isEmpty()) {
            if (it != lines.end()) lines.erase(it);
            values.remove(name);
            continue;
        }
        values[name] = value;
        if (it == lines.end()) lines.push_back({name + " " + value, name});
        else { // a remark behind it stays
            const auto remark = it->raw.indexOf('#');
            it->raw = name + " " + value + (remark < 0 ? QString() : "  " + it->raw.mid(remark));
        }
    }
    QString text;
    for (const auto& l : lines) text += l.raw + "\n";
    QSaveFile to(file());
    if (!QDir().mkpath(at) || !to.open(QIODevice::WriteOnly) || to.write(text.toUtf8()) < 0 || !to.commit()) return file() + ": " + to.errorString();
    changed.clear();
    return {};
}
