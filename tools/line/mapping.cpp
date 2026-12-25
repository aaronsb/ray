#include "mapping.h"
#include <QDir>
#include <QFile>
#include <QJsonObject>
#include <QRegularExpression>
#include <algorithm>
#include <stdexcept>

namespace {
struct Word { QString text; int line = 0; bool quoted = false; qsizetype begin = 0, end = 0; };
struct Fault : std::runtime_error {
    Fault(const Word& at, const QString& what) : std::runtime_error(QString("line %1, %2: %3").arg(at.line).arg(at.text.isEmpty() ? "the end" : at.text.left(40), what).toStdString()) {}
};

std::vector<Word> split(const QString& text) {
    std::vector<Word> all;
    int line = 1;
    for (qsizetype k = 0; k < text.size();) {
        const auto c = text[k];
        if (c == '\n') ++line;
        if (c.isSpace()) { ++k; continue; }
        if (c == ';') { while (k < text.size() && text[k] != '\n') ++k; continue; }
        if (c == '(' || c == ')') { all.push_back({QString(c), line, false, k, k + 1}), ++k; continue; }
        const qsizetype begin = k;
        if (c == '"') {
            while (++k < text.size() && text[k] != '"' && text[k] != '\n') {}
            if (k == text.size() || text[k] == '\n') throw Fault({text.mid(begin, k - begin), line}, "the quote does not end on its line.");
            all.push_back({text.mid(begin + 1, k - begin - 1), line, true, begin, k + 1}), ++k;
            continue;
        }
        while (k < text.size() && !text[k].isSpace() && !QString("();\"").contains(text[k])) ++k;
        all.push_back({text.mid(begin, k - begin), line, false, begin, k});
    }
    all.push_back({{}, line});
    return all;
}

class Reader {
  public:
    explicit Reader(std::vector<Word> words) : words(std::move(words)) {}
    bool over() const { return at + 1 == words.size(); }
    const Word& peek() const { return words[at]; }
    Mapping mapping() {
        const auto start = peek().begin;
        open();
        word("mapping", "a file of mappings begins each with (mapping NAME \"TITLE\".");
        Mapping m;
        static const QRegularExpression form("^[a-z0-9][a-z0-9-]*$");
        if (const auto& name = next(); name.quoted || !form.match(name.text).hasMatch()) throw Fault(name, "a name has small letters, digits and -.");
        else m.name = m.title = name.text, m.named = name.begin, begin = name;
        if (peek().quoted) m.title = next().text;
        while (peek().text == "(") {
            open();
            const auto& what = next();
            if (what.text == "range") m.ranges.push_back(range(what));
            else if (what.text == "band") m.bands.push_back(band(what));
            else if (what.text == "note" && m.note.isEmpty()) {
                if (!peek().quoted) throw Fault(peek(), "a note stands in quotes.");
                m.note = next().text, close();
            } else throw Fault(what, "a mapping has range, band, and one note.");
        }
        m.begin = start, m.end = peek().end;
        close();
        if (m.ranges.empty() && m.bands.empty()) throw Fault(begin, "it needs a range or a band.");
        return m;
    }

  private:
    std::vector<Word> words;
    size_t at = 0;
    Word begin;
    const Word& next() { return over() ? words[at] : words[at++]; }
    void open() { if (const auto& w = next(); w.text != "(" || w.quoted) throw Fault(w, "a ( is missing before it."); }
    void close() { if (const auto& w = next(); w.text != ")" || w.quoted) throw Fault(w, "a ) is missing before it."); }
    void word(const QString& wanted, const QString& why) { if (const auto& w = next(); w.text != wanted) throw Fault(w, why); }
    // Light from hard ultraviolet to far infrared, or a color of the screen.
    double number(double least, double most, const QString& what) {
        const auto& w = next();
        bool good = false;
        const double x = w.text.toDouble(&good);
        if (!good || w.quoted) throw Fault(w, "a number is missing.");
        if (!(x >= least && x <= most)) throw Fault(w, QString("%1 lies from %2 to %3 nm.").arg(what).arg(least).arg(most));
        return x;
    }
    double light() { return number(10, 1000000, "light"); }
    double color() { return number(380, 780, "a color of the screen"); }
    Mapping::Range range(const Word& of) {
        Mapping::Range r{};
        bool from = false, to = false;
        while (peek().text == "(") {
            open();
            const auto name = next();
            if (name.text == "from" && !from) from = true, r.from[0] = light(), r.from[1] = light();
            else if (name.text == "to" && !to) to = true, r.to[0] = color(), r.to[1] = color();
            else throw Fault(name, "a range has from and to, each once.");
            if (name.text == "from" ? r.from[0] >= r.from[1] : r.to[0] == r.to[1]) throw Fault(name, name.text == "from" ? "the shorter wave comes first." : "the two ends are the same color.");
            close();
        }
        if (!from || !to) throw Fault(of, from ? "it lacks to." : "it lacks from.");
        close();
        return r;
    }
    Mapping::Band band(const Word& of) {
        Mapping::Band b{0, 0, 0, 0};
        QStringList had;
        while (peek().text == "(") {
            open();
            const auto name = next();
            if (had.contains(name.text)) throw Fault(name, "it stands there twice.");
            had << name.text;
            if (name.text == "at") b.at = light();
            else if (name.text == "width") b.width = number(0, 1000000, "a width");
            else if (name.text == "falloff") b.falloff = number(0, 1000000, "a falloff");
            else if (name.text == "to") b.to = color();
            else throw Fault(name, "a band has at, width, falloff and to.");
            close();
        }
        for (const char* needed : {"at", "width", "to"})
            if (!had.contains(needed)) throw Fault(of, QString("it lacks %1.").arg(needed));
        close();
        return b;
    }
};
QJsonArray pair(const double (&two)[2]) { return {two[0], two[1]}; }
} // namespace

std::vector<Mapping> readMappings(const QString& text, const QString& file, QStringList& faults) {
    std::vector<Mapping> all;
    try {
        Reader reader(split(text));
        if (reader.over()) throw Fault(reader.peek(), "there is no mapping in it.");
        while (!reader.over()) {
            const auto first = reader.peek();
            auto m = reader.mapping();
            if (std::any_of(all.begin(), all.end(), [&](const auto& o) { return o.name == m.name; })) throw Fault({m.name, first.line}, "the file has two of this name.");
            m.file = file;
            all.push_back(std::move(m));
        }
    } catch (const Fault& f) { faults << file + ", " + QString::fromStdString(f.what()); }
    return all;
}

QString written(const Mapping& m) {
    const auto nm = [](double v) { return QString::number(v, 'g', 9); };
    QStringList rows{"(mapping " + m.name + (m.title == m.name ? QString() : " \"" + m.title + "\"")};
    if (!m.note.isEmpty()) rows << "(note \"" + m.note + "\")";
    for (const auto& r : m.ranges) rows << "(range (from " + nm(r.from[0]) + " " + nm(r.from[1]) + ") (to " + nm(r.to[0]) + " " + nm(r.to[1]) + "))";
    for (const auto& b : m.bands) rows << "(band (at " + nm(b.at) + ") (width " + nm(b.width) + ") (falloff " + nm(b.falloff) + ") (to " + nm(b.to) + "))";
    return rows.join("\n  ") + ")";
}
bool hasRemarks(const QString& text) {
    bool quoted = false;
    for (const auto c : text) {
        if (c == '"') quoted = !quoted;
        else if (c == '\n') quoted = false;
        else if (c == ';' && !quoted) return true;
    }
    return false;
}

Mappings::Mappings(const QString& ours, const QString& own) {
    for (const auto& [folder, mine] : {std::pair{own, true}, {ours, false}}) {
        std::vector<Mapping> here;
        for (const auto& name : QDir(folder).entryList({"*.mapping"}, QDir::Files, QDir::Name)) {
            const auto path = QDir(folder).absoluteFilePath(name);
            QFile file(path);
            if (!file.open(QIODevice::ReadOnly)) { faults << path + ": " + file.errorString(); continue; }
            for (auto& m : readMappings(QString::fromUtf8(file.read(1000000)), path, faults)) {
                m.own = mine;
                if (std::any_of(here.begin(), here.end(), [&](const auto& o) { return o.name == m.name; })) faults << path + ", " + m.name + ": another file has this name already.";
                else here.push_back(std::move(m));
            }
        }
        for (auto& m : here)
            if (!find(m.name)) all.push_back(std::move(m));
    }
    std::sort(all.begin(), all.end(), [](const auto& a, const auto& b) { return a.name < b.name; });
}
const Mapping* Mappings::find(const QString& name) const {
    const auto it = std::find_if(all.begin(), all.end(), [&](const auto& m) { return m.name == name; });
    return it == all.end() ? nullptr : &*it;
}
QStringList Mappings::names() const {
    QStringList names;
    for (const auto& m : all) names << m.name;
    return names;
}
QJsonArray Mappings::json() const {
    QJsonArray list;
    for (const auto& m : all) {
        QJsonArray ranges, bands;
        for (const auto& r : m.ranges) ranges << QJsonObject{{"from", pair(r.from)}, {"to", pair(r.to)}};
        for (const auto& b : m.bands) bands << QJsonObject{{"at", b.at}, {"width", b.width}, {"falloff", b.falloff}, {"to", b.to}};
        list << QJsonObject{{"name", m.name}, {"title", m.title}, {"note", m.note}, {"own", m.own}, {"unsaved", m.unsaved}, {"file", m.file}, {"ranges", ranges}, {"bands", bands}};
    }
    return list;
}
