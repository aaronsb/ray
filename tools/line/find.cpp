// What `find` answers: bodies from many seeds that hold all conditions, or how many of
// each kind there are. The generator looks through them (tools/graph/find.cpp).
#include "line.h"
#include <QFile>
#include <QJsonDocument>
#include <QLocale>
#include <QRegularExpression>
#include <algorithm>
#include <cmath>

namespace {
QString many(double n) { return QLocale(QLocale::English, QLocale::UnitedStates).toString(n, 'f', 0); }
QString written(const QJsonValue& v) { return v.isDouble() ? QString::number(v.toDouble(), 'g', 3) : v.toString(); }
constexpr int usual = 1000, most = 20000, listed = 200; // systems, and bodies in the list
} // namespace

// Each line of kinds.txt is a name with its conditions.
std::vector<std::pair<QString, QString>> Line::kinds() const {
    std::vector<std::pair<QString, QString>> all;
    QFile file(systems + "/kinds.txt");
    if (systems.isEmpty() || !file.open(QIODevice::ReadOnly)) return all;
    for (const auto& line : QString::fromUtf8(file.readAll()).split('\n'))
        if (const auto text = line.section('#', 0, 0); text.contains(':')) all.push_back({text.section(':', 0, 0).trimmed(), text.section(':', 1).simplified()});
    return all;
}

QString Line::findBodies(QStringList asked, QString& said) {
    int count = usual;
    bool number = false;
    if (const int n = asked.value(0).toInt(&number); number) {
        if (n < 1 || n > most) return "find looks through 1 to " + many(most) + " systems.";
        count = n, asked.removeFirst();
    }
    const auto known = kinds();
    const bool all = asked == QStringList{"kinds"};
    if (asked.isEmpty() || (all && known.empty())) return asked.isEmpty() ? "find needs a kind or a condition." : "There are no kinds here.";
    QStringList arguments{"--seeds", QString::number(count), "--most", QString::number(all ? 0 : listed)};
    QString of;
    if (all)
        for (const auto& [name, conditions] : known) arguments << "--find" << name + ": " + conditions;
    else {
        const auto kind = std::find_if(known.begin(), known.end(), [&](const auto& k) { return asked.size() == 1 && k.first == asked[0]; });
        of = kind == known.end() ? QString() : kind->first;
        arguments << "--find" << (kind == known.end() ? asked.join(' ') : kind->second);
    }
    const auto ran = generate(arguments, {});
    if (ran.code) return QString::fromUtf8(ran.error).trimmed() + ".";
    std::vector<QStringList> rows;
    QStringList clicks, columns;
    QJsonObject counts;
    const auto systems_ = count == 1 ? QString("1 system") : many(count) + " systems";
    for (const auto& line : ran.out.split('\n')) {
        const auto o = QJsonDocument::fromJson(line).object();
        if (o.contains("query")) {
            counts = o;
            if (all) rows.push_back({o["query"].toString(), many(o["bodies"].toDouble()), many(o["systems"].toDouble()), o["conditions"].toString()}), clicks << "find " + (count == usual ? QString() : QString::number(count) + " ") + o["query"].toString();
        } else if (o.contains("found")) {
            const auto values = o["values"].toObject();
            if (columns.isEmpty()) {
                columns = {"seed", "body", "kind"};
                // What was asked for comes first, then what is always told.
                for (const auto& word : (of.isEmpty() ? asked : split(known[size_t(std::find_if(known.begin(), known.end(), [&](const auto& k) { return k.first == of; }) - known.begin())].second)) + QStringList{"mass", "light"})
                    if (const auto name = word.section(QRegularExpression("[!=<>]"), 0, 0); name != "class" && name != "kind" && !columns.contains(name)) columns << name;
            }
            const auto id = o["id"].toString(), seed = QString::number(o["seed"].toVariant().toULongLong()), kind = o["kind"].toString(), is = values["class"].toString();
            QStringList row{seed, id, kind == "star" ? "star of class " + is : is.isEmpty() || kind == "ring" ? kind : is + " " + kind};
            for (const auto& name : columns.mid(3)) row << written(values[name]);
            rows.push_back(row), clicks << "seed " + seed + " " + id;
        }
    }
    if (all) return rowsAre(many(double(known.size())) + " kinds in " + systems_, {"kind", "bodies", "systems", "conditions"}, rows, clicks, int(rows.size()), said), QString();
    const double bodies_ = counts["bodies"].toDouble();
    const auto name = of.isEmpty() ? QString() : " of the kind " + of;
    rowsAre(bodies_ ? many(bodies_) + (bodies_ == 1 ? " body" : " bodies") + name + " in " + many(counts["systems"].toDouble()) + " of " + systems_ + (bodies_ > listed ? ", the first " + many(listed) + " in the list" : "") : "No body" + name + " in " + systems_ + ".", columns, rows, clicks, 12, said);
    return {};
}
