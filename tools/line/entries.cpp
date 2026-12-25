#include "entries.h"
#include "known.h"
#include "settings.h"
#include <QHash>
#include <QLocale>
#include <algorithm>
#include <cmath>

namespace {
constexpr int most = 400;

QString figures(double v) {
    const double size = std::abs(v);
    if (size >= 1000 && size < 1e7) return QLocale(QLocale::English, QLocale::UnitedStates).toString(v, 'f', 0); // 690,948
    return QString::number(v, 'g', size < 1000 && size >= 1 ? 4 : 3);
}
QString shown(const QJsonObject& body, const QString& name) {
    const auto v = body[name].toObject();
    const QJsonValue value = v.value("value");
    if (value.isUndefined() || value.isNull()) return "none";
    if (value.isString()) return value.toString();
    if (value.isArray()) return QString("%1 values").arg(value.toArray().size());
    const auto unit = v["unit"].toString();
    if (body["kind"] == "star" && unit == "earth" && name == "mass") return figures(value.toDouble() / 332946) + " sun";
    if (body["kind"] == "star" && unit == "earth" && name == "radius") return figures(value.toDouble() * 6371) + " km";
    return figures(value.toDouble()) + (unit.isEmpty() ? unit : " " + unit);
}
bool differs(const QJsonObject& a, const QJsonObject& b, const QString& name) {
    const QJsonValue x = a[name].toObject().value("value"), y = b[name].toObject().value("value");
    return x.isArray() || y.isArray() ? x != y : shown(a, name) != shown(b, name);
}
// "class G to K" says too much, and "water may be liquid to frozen" as well.
QString phrase(const QJsonObject& a, const QJsonObject& b, const QString& name) {
    const QJsonValue x = a[name].toObject().value("value"), y = b[name].toObject().value("value");
    if (name == "class") return shown(a, name) + " to " + shown(b, name);
    if (name == "light" && x.isDouble() && y.isDouble()) return name + " " + QString::number(x.toDouble(), 'g', 2) + " to " + QString::number(y.toDouble(), 'g', 2); // that of the Earth is 1
    if (shown(b, name) == "none") return "no " + name;
    return name + " " + (x.isDouble() ? shown(a, name) + " to " : QString()) + shown(b, name);
}
} // namespace

QString shownValue(const QJsonObject& body, const QString& name) { return shown(body, name); }

void Answer::read(const QString& said) {
    if (said.isEmpty() || !summary.isEmpty()) return;
    const auto rows = said.split('\n');
    if (rows.size() <= 3 && said.size() < 200) return void(summary = said);
    const auto head = rows[0].section(": ", 0, 0);
    if (rows.size() == 1) summary = head.size() < rows[0].size() ? head : rows[0].left(100) + " ...";
    else summary = rows[0].simplified();
    details["text"] = rows.size() == 1 ? said : rows.mid(1).join('\n');
}

QJsonObject Entries::begin(const QStringList& words, const QString& command, const QString& pane, const QString& typed) {
    word = words.value(0);
    const bool view = !pane.isEmpty() && QStringList{"at", "up", "pan"}.contains(word);
    // What a hand does in one go is one entry: the settings of one pane in a row, also
    // if it moved the view meanwhile, and the ways along a strip.
    at = -1;
    if (!pane.isEmpty() && (view || word == "set"))
        for (int k = int(kept.size()) - 1; k >= 0; --k) {
            const auto e = kept[k].toObject();
            if (word == "set" && e["view"].toBool()) continue;
            if (e["by"] == pane && e["command"].toString().section(' ', 0, 0) == word) at = k;
            break;
        }
    if (at < 0) {
        kept.append(QJsonObject{{"id", ++count}, {"by", pane}});
        if (kept.size() > most) kept.removeFirst();
        at = int(kept.size()) - 1;
    }
    auto e = kept[at].toObject();
    e["command"] = command, e["done"] = false;
    if (view) e["view"] = true;
    if (pane.isEmpty() && !typed.isEmpty() && typed != command) e["typed"] = typed;
    kept[at] = e;
    return e;
}

QJsonObject Entries::end(const Answer& a) {
    auto e = kept[at].toObject();
    e["done"] = true;
    const auto put = [&](const char* key, const QJsonValue& v, bool there) { there ? void(e[key] = v) : e.remove(key); };
    auto summary = a.summary;
    auto details = a.details;
    int more = a.more;
    const auto pane = e["by"].toString();
    if (!pane.isEmpty() && a.refused.isEmpty()) {
        const auto command = e["command"].toString();
        if (word == "set") {
            // One row for each setting, from what it was before the hand came.
            auto rows = e["details"].toObject()["rows"].toArray();
            if (a.setting.size() == 3) {
                int k = 0;
                while (k < rows.size() && rows[k].toArray()[0] != a.setting[0]) ++k;
                const QJsonArray row{a.setting[0], k < rows.size() ? rows[k].toArray()[1] : QJsonValue(Settings::holds(a.setting[0], a.setting[1])), Settings::holds(a.setting[0], a.setting[2])};
                if (k < rows.size()) rows[k] = row;
                else rows.append(row);
            }
            QStringList all;
            QJsonArray commands;
            for (const auto& r : rows) {
                const auto name = r.toArray()[0].toString(), now = r.toArray()[2].toString();
                auto says = Settings::text(name, now); // "Exposure: camera", and here several in a row
                says[0] = says[0].toLower();
                all << says.remove(says.indexOf(':'), 1);
                const auto* k = Settings::find(name); // what usually holds can be no word that set takes
                commands.append("set " + name + " " + (k && k->wrong(now.split(' ')).isEmpty() ? now : "none"));
            }
            summary = all.size() > 3 ? QString("%1 settings").arg(all.size()) : all.join(", ");
            details = {{"columns", QJsonArray{"setting", "before", "now"}}, {"rows", rows}, {"commands", commands}};
        } else {
            if (summary.isEmpty()) summary = command;
            if (details.isEmpty()) details = {{"commands", QJsonArray{command}}};
        }
    }
    put("summary", summary, !summary.isEmpty());
    put("details", details, !details.isEmpty());
    put("more", more, more > 0);
    put("notes", QJsonArray::fromStringList(a.notes), !a.notes.isEmpty());
    put("refused", a.refused, !a.refused.isEmpty());
    put("open", true, a.open);
    kept[at] = e;
    return e;
}

QString Entries::line(const QJsonObject& e) {
    if (e.contains("refused")) return e["refused"].toString();
    return e["summary"].toString() + (e.contains("more") ? QString("   %1 more").arg(e["more"].toInt()) : QString());
}

QString Entries::text(const QJsonObject& e) {
    const auto d = e["details"].toObject();
    QStringList out;
    if (e.contains("summary")) out << e["summary"].toString();
    if (d.contains("text")) out << d["text"].toString();
    if (d.contains("rows")) {
        std::vector<QStringList> rows{d["columns"].toVariant().toStringList()};
        for (const auto& r : d["rows"].toArray()) rows.push_back(r.toVariant().toStringList());
        std::vector<qsizetype> wide(rows[0].size());
        for (const auto& r : rows)
            for (int k = 0; k < r.size() && k < int(wide.size()); ++k) wide[k] = std::max(wide[k], r[k].size());
        for (const auto& r : rows) {
            QString text;
            for (int k = 0; k < r.size(); ++k) text += k + 1 < r.size() ? r[k].leftJustified(wide[k] + 2) : r[k];
            out << text;
        }
    }
    for (const auto& c : d["commands"].toArray()) out << c.toString();
    return out.join('\n');
}

QString Entries::text(int id) const {
    for (int k = int(kept.size()) - 1; k >= 0; --k)
        if (const auto e = kept[k].toObject(); id ? e["id"] == id : e.contains("details")) return e.contains("details") ? text(e) : line(e);
    return {};
}

Answer compared(const QJsonArray& before, const QJsonArray& now, const QStringList& first, const QString& stated) {
    Answer a;
    QHash<QString, QJsonObject> is;
    for (const auto& b : now) is[b.toObject()["id"].toString()] = b.toObject();
    QStringList says, gone;
    QJsonArray ahead, behind;
    QHash<QString, QJsonObject> was;
    int said = 0;
    // Those that matter come first and in their order, the others as they stand.
    QStringList order;
    for (const auto& id : first)
        if (!id.isEmpty() && !order.contains(id)) order << id;
    const auto matter = int(order.size());
    for (const auto& b : before) {
        const auto o = b.toObject();
        const auto id = o["id"].toString();
        was[id] = o;
        if (!is.contains(id)) gone << id;
        else if (!order.contains(id)) order << id;
    }
    int bodies = 0;
    for (int k = 0; k < order.size(); ++k) {
        const auto& id = order[k];
        if (!was.contains(id) || !is.contains(id)) continue;
        const auto &x = was[id], &y = is[id];
        QStringList changed;
        for (const auto& name : knownFirst(y.keys()))
            if ((x[name].isObject() || y[name].isObject()) && differs(x, y, name)) changed << name;
        const bool matters = k < matter;
        int others = 0;
        for (const auto& name : changed) {
            const QJsonArray row{id, name, shown(x, name), shown(y, name)};
            if (matters && known.contains(name)) ahead.append(row);
            else behind.append(row), ++others;
        }
        bodies += others > 0;
        if (!matters) continue;
        // In a few words: what it is, how much light it gets, and what becomes of air and water.
        QStringList tells;
        for (const char* name : {"class", "light", "air", "water"})
            if (changed.contains(name) && id + "." + name != stated && tells.size() < 3) tells << phrase(x, y, name);
        if (tells.isEmpty() && changed.contains("mass") && stated.isEmpty()) tells << phrase(x, y, "mass");
        said += int(tells.size());
        if (!tells.isEmpty()) says << id + " " + tells.join(", ");
    }
    if (!gone.isEmpty()) says << gone.join(", ") + (gone.size() > 1 ? " have" : " has") + " no room any more";
    const int all = int(ahead.size() + behind.size());
    a.summary = says.isEmpty() ? all > 1 ? QString("%1 values follow").arg(all - !stated.isEmpty()) : "nothing else follows" : says.join(", ");
    if (!all) return a;
    a.more = says.isEmpty() ? 0 : std::max(0, all - said - !stated.isEmpty());
    const int count = int(ahead.size());
    for (const auto& r : std::as_const(behind)) ahead.append(r);
    a.details = {{"columns", QJsonArray{"body", "value", "before", "after"}}, {"rows", ahead}, {"first", count}, {"bodies", bodies}};
    return a;
}
