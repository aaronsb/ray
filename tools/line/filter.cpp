#include "filter.h"
#include <QJsonValue>
#include <QRegularExpression>
#include <algorithm>

namespace {
// The kind and the id stand beside the values, which are objects.
QJsonValue valueOf(const QJsonObject& body, const QString& name) {
    const auto v = body[name];
    return v.isObject() ? v.toObject()["value"] : v;
}
} // namespace

bool Filter::some(const QJsonValue& v) {
    if (v.isDouble()) return v.toDouble() != 0;
    if (v.isBool()) return v.toBool();
    static const QStringList nothing{"", "no", "none", "lost"};
    return v.isString() && !nothing.contains(v.toString());
}

QString Filter::read(const QStringList& words, const QStringList& names) {
    static const QRegularExpression form("^([a-z][a-z0-9-]*)(?:(<=|>=|!=|=|<|>)(.+))?$");
    std::vector<Condition> all;
    for (const auto& word : words) {
        const auto m = form.match(word);
        if (!m.hasMatch()) return word + " is no condition. Write it as class=ice, mass>1 or air.";
        const Condition c{m.captured(1), m.captured(2), m.captured(3)};
        if (!names.contains(c.name)) return "No body has " + c.name + ". There are " + names.join(", ") + ".";
        bool number = false;
        c.value.toDouble(&number);
        if ((c.sign.startsWith('<') || c.sign.startsWith('>')) && !number) return c.name + c.sign + " needs a number.";
        all.push_back(c);
    }
    conditions = std::move(all);
    return {};
}

QString Filter::text() const {
    QStringList words;
    for (const auto& c : conditions) words << c.name + c.sign + c.value;
    return words.join(' ');
}

QStringList Filter::passing(const std::vector<QJsonObject>& bodies) const {
    std::vector<bool> stays(bodies.size(), true);
    for (const auto& c : conditions) {
        bool number = false;
        const double limit = c.value.toDouble(&number);
        const bool exact = std::any_of(bodies.begin(), bodies.end(), [&](const auto& b) { return valueOf(b, c.name).toString().compare(c.value, Qt::CaseInsensitive) == 0; });
        for (size_t k = 0; k < bodies.size(); ++k) {
            const auto v = valueOf(bodies[k], c.name);
            bool holds = false;
            if (c.sign.isEmpty()) holds = some(v);
            else if (v.isDouble() && number) {
                const double x = v.toDouble();
                holds = c.sign == "<" ? x < limit : c.sign == ">" ? x > limit : c.sign == "<=" ? x <= limit : c.sign == ">=" ? x >= limit : (x == limit) == (c.sign == "=");
            } else if (v.isString() && (c.sign == "=" || c.sign == "!=")) {
                const auto text = v.toString();
                holds = (exact ? text.compare(c.value, Qt::CaseInsensitive) == 0 : text.contains(c.value, Qt::CaseInsensitive)) == (c.sign == "=");
            }
            if (!holds) stays[k] = false;
        }
    }
    QStringList ids;
    for (size_t k = 0; k < bodies.size(); ++k)
        if (stays[k]) ids << bodies[k]["id"].toString();
    return ids;
}

QStringList Filter::offers(const QString& start, const QStringList& names, const std::vector<QJsonObject>& bodies) {
    const auto name = start.section(QRegularExpression("[!=<>]"), 0, 0), sign = start.contains("!=") ? QString("!=") : QString("=");
    if (!names.contains(name)) return names;
    QStringList values, all = names;
    for (const auto& b : bodies)
        if (const auto v = valueOf(b, name); v.isString() && !v.toString().isEmpty() && !values.contains(v.toString())) values << v.toString();
    for (const auto& value : values) {
        // A condition is one word, so a value of several goes by the longest that no other value has.
        QString best;
        for (const auto& word : value.split(' ', Qt::SkipEmptyParts))
            if (word.size() > best.size() && (word == value || values.filter(word, Qt::CaseInsensitive).size() == 1)) best = word;
        if (!best.isEmpty()) all << name + sign + best;
    }
    return all;
}
