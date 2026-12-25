#include "edits.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSaveFile>
#include <algorithm>

namespace {
const QStringList verbs{"copy", "save", "rename", "remove"};

std::optional<QByteArray> bytes(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return {};
    return file.readAll();
}
// Whole or not at all. Without bytes the file goes.
QString put(const QString& path, const std::optional<QByteArray>& to) {
    if (!to) {
        QFile file(path);
        return !file.exists() || file.remove() ? QString() : path + " cannot be removed: " + file.errorString();
    }
    QDir().mkpath(QFileInfo(path).path());
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(*to) != to->size() || !file.commit()) return path + " cannot be written: " + file.errorString();
    return {};
}
QString change(std::vector<MappingEdits::File>& files, const QString& path, const std::optional<QByteArray>& to) {
    MappingEdits::File one{path, bytes(path), to};
    if (const auto why = put(path, to); !why.isEmpty()) return why;
    files.push_back(one);
    return {};
}

// The text of a file, with one mapping in it that somebody wants to replace. A reason why nobody should.
struct Read { QString text; std::vector<Mapping> all; Mapping one; };
QString open(const Mapping& m, const QString& form, Read& to) {
    const auto raw = bytes(m.file);
    if (!raw) return m.file + " is not there any more.";
    to.text = QString::fromUtf8(*raw);
    if (to.text.toUtf8() != *raw) return m.file + " is no text in UTF-8, so it stays as it is.";
    QStringList faults;
    to.all = readMappings(to.text, m.file, faults);
    if (!faults.isEmpty()) return faults[0] + " So the file stays as it is.";
    const auto it = std::find_if(to.all.begin(), to.all.end(), [&](const auto& o) { return o.name == m.name; });
    if (it == to.all.end()) return m.name + " is not in " + m.file + " any more.";
    to.one = *it;
    if (!form.isEmpty() && to.text.mid(it->begin, it->end - it->begin) != form) return "Somebody has changed " + m.name + " in " + m.file + " meanwhile, so it stays as it is.";
    return {};
}
// A draft as a file: the mapping, and what stood in the mapping's own file when the edit began.
const QString origin = "; It changes this one, in ";
QByteArray draftText(const MappingEdits::Draft& d) {
    auto text = "; Not saved yet. mapping save " + d.mapping.name + " makes a mapping of it.\n" + written(d.mapping) + "\n";
    if (!d.form.isEmpty()) text += origin + d.mapping.file + "\n" + d.form;
    return text.toUtf8();
}
QString nm(double v) { return QString::number(v, 'g', 9) + " nm"; }
} // namespace

QStringList MappingEdits::load() {
    QStringList faults;
    for (const auto& file : QDir(folder).entryInfoList({"*.draft"}, QDir::Files, QDir::Name)) {
        const auto name = file.completeBaseName(), path = file.filePath();
        const auto raw = bytes(path).value_or(QByteArray());
        const auto text = QString::fromUtf8(raw);
        const auto cut = text.indexOf("\n" + origin);
        QStringList wrong;
        const auto all = readMappings(cut < 0 ? text : text.left(cut), path, wrong);
        if (wrong.isEmpty() && (all.size() != 1 || all[0].name != name)) wrong << path + ": it does not hold the mapping " + name + ".";
        if (!wrong.isEmpty()) {
            faults << wrong[0], broken << name;
            continue;
        }
        Draft d{all[0], {}};
        d.mapping.own = d.mapping.unsaved = true, d.mapping.file.clear();
        if (cut >= 0) {
            const auto rest = text.mid(cut + 1 + origin.size());
            d.mapping.file = rest.section('\n', 0, 0), d.form = rest.section('\n', 1);
        }
        drafts[name] = d, kept[name] = raw;
    }
    return faults;
}

void MappingEdits::keep() {
    problem.clear();
    for (const auto& name : kept.keys())
        if (!drafts.contains(name)) {
            if (const auto why = put(folder + "/" + name + ".draft", {}); !why.isEmpty()) problem = why;
            else kept.remove(name);
        }
    for (auto it = drafts.begin(); it != drafts.end(); ++it) {
        const auto path = folder + "/" + it.key() + ".draft";
        const auto text = draftText(*it);
        if (kept.value(it.key()) == text) continue;
        if (broken.contains(it.key())) problem = path + " has a fault and stays as it is, so " + it.key() + " is not kept for the next time.";
        else if (const auto why = put(path, text); !why.isEmpty()) problem = why + " So " + it.key() + " is not kept for the next time.";
        else kept[it.key()] = text;
    }
}

void MappingEdits::over(Mappings& read) const {
    for (const auto& d : drafts) {
        std::erase_if(read.all, [&](const auto& m) { return m.name == d.mapping.name; });
        read.all.push_back(d.mapping);
    }
    std::sort(read.all.begin(), read.all.end(), [](const auto& a, const auto& b) { return a.name < b.name; });
}

QString MappingEdits::fresh(const QString& name, const Mappings& now) const {
    static const QRegularExpression form("^[a-z0-9][a-z0-9-]*$");
    if (!form.match(name).hasMatch()) return "A name has small letters, digits and -.";
    if (verbs.contains(name) || name == "none") return name + " cannot be a name, since it is a word here.";
    if (now.find(name)) return "There is a mapping " + name + " already.";
    for (const char* kind : {".mapping", ".draft"})
        if (const auto path = folder + "/" + name + kind; QFileInfo::exists(path)) return "There is a file " + path + " already, and it stays as it is.";
    return {};
}
QString MappingEdits::free(const QString& name, const Mappings& now) const {
    static const QRegularExpression number("-\\d+$");
    const auto stem = QString(name).remove(number);
    int k = 2;
    while (!fresh(stem + "-" + QString::number(k), now).isEmpty()) ++k;
    return stem + "-" + QString::number(k);
}

// The mapping to change: what is there unsaved, one of the user's, or a copy of one that comes along.
QString MappingEdits::begin(const QString& name, const Mappings& now, Draft& draft) const {
    const auto* m = now.find(name);
    if (!m) return "There is no mapping " + name + ". There are " + now.names().join(", ") + ".";
    if (const auto it = drafts.find(name); it != drafts.end()) return draft = *it, QString();
    draft.mapping = *m, draft.mapping.unsaved = draft.mapping.own = true;
    if (!m->own) {
        draft.mapping.name = draft.mapping.title = free(name, now);
        draft.mapping.note = "Made from " + name + ".", draft.mapping.file.clear();
        return {};
    }
    Read file;
    if (const auto why = open(*m, {}, file); !why.isEmpty()) return why;
    draft.form = file.text.mid(file.one.begin, file.one.end - file.one.begin);
    return {};
}

QString MappingEdits::run(const QStringList& w, const Mappings& now, QString& chosen, QString& said, Step& step) {
    step.drafts = drafts, step.chosen = chosen;
    if (w.isEmpty()) return "Which mapping?";
    const auto verb = w.value(0), name = w.value(1), to = w.value(2);
    QString why;
    if (verb == "copy" && (w.size() == 2 || w.size() == 3)) why = copy(name, to, now, chosen, said);
    else if (verb == "save" && w.size() < 3) why = save(name.isEmpty() ? chosen.isEmpty() ? "eye" : chosen : name, now, said, step);
    else if (verb == "rename" && w.size() == 3) why = rename(name, to, now, chosen, said, step);
    else if (verb == "remove" && w.size() == 2) why = remove(name, now, chosen, said, step);
    else if (verbs.contains(verb)) why = "mapping " + verb + " takes " + (verb == "copy" ? "NAME, and a new name if you like." : verb == "save" ? "NAME, or nothing for the chosen one." : verb == "rename" ? "NAME and the new name." : "NAME.");
    else why = edit(w, now, chosen, said);
    step.then = chosen, step.what = said.section('\n', 0, 0);
    if (why.isEmpty()) return keep(), QString();
    // Half of a change to several files is none.
    for (auto it = step.files.rbegin(); it != step.files.rend(); ++it) put(it->path, it->was);
    drafts = step.drafts, chosen = step.chosen, step.files.clear();
    return why;
}

QString MappingEdits::back(const Step& step) {
    for (const auto& f : step.files)
        if (bytes(f.path) != f.is) return f.path + " has changed since, so it stays as it is.";
    std::vector<File> done;
    for (auto it = step.files.rbegin(); it != step.files.rend(); ++it)
        if (const auto why = change(done, it->path, it->was); !why.isEmpty()) {
            for (auto d = done.rbegin(); d != done.rend(); ++d) put(d->path, d->was);
            return why;
        }
    drafts = step.drafts, keep();
    return {};
}

QString MappingEdits::copy(const QString& name, const QString& wanted, const Mappings& now, QString& chosen, QString& said) {
    const auto* m = now.find(name);
    if (!m) return "There is no mapping " + name + ". There are " + now.names().join(", ") + ".";
    const auto to = wanted.isEmpty() ? free(name, now) : wanted;
    if (const auto why = fresh(to, now); !why.isEmpty()) return why;
    Draft d{*m, {}};
    d.mapping.name = d.mapping.title = to, d.mapping.note = "Made from " + name + ".", d.mapping.file.clear();
    d.mapping.own = d.mapping.unsaved = true;
    drafts[to] = d, chosen = to;
    said = to + " is a copy of " + name + ", not saved yet.";
    return {};
}

QString MappingEdits::edit(const QStringList& w, const Mappings& now, QString& chosen, QString& said) {
    Draft d;
    if (const auto why = begin(w[0], now, d); !why.isEmpty()) return why;
    auto& m = d.mapping;
    static const QString usage = "It takes band N at NM, or width, falloff and to; range N from NM NM, or to; add band AT WIDTH FALLOFF TO; add range FROM FROM TO TO; drop band N, or range.";
    const auto what = w.value(1);
    const auto kind = what == "add" || what == "drop" ? w.value(2) : what;
    const bool band = kind == "band";
    if (!band && kind != "range") return usage;
    const auto number = [&](int k, double& to) {
        bool good = false;
        to = w.value(k).toDouble(&good);
        return good;
    };
    QStringList says;
    double v[4];
    if (what == "add") {
        if (w.size() != 7) return usage;
        for (int k = 0; k < 4; ++k)
            if (!number(3 + k, v[k])) return w[3 + k] + " is no number.";
        if (band) m.bands.push_back({v[0], v[1], v[2], v[3]}), says << QString("band %1 more, at ").arg(m.bands.size()) + nm(v[0]);
        else m.ranges.push_back({{v[0], v[1]}, {v[2], v[3]}}), says << QString("range %1 more, from %2 to ").arg(m.ranges.size()).arg(v[0]) + nm(v[1]);
    } else {
        const int at = what == "drop" ? 3 : 2, count = band ? int(m.bands.size()) : int(m.ranges.size());
        const int one = w.value(at).toInt();
        if (one < 1 || one > count) return count ? QString("%1 has %2 %3%4, and the first is 1.").arg(w[0]).arg(count).arg(kind, count > 1 ? "s" : "") : w[0] + " has no " + kind + ".";
        const auto which = kind + QString(" %1").arg(one);
        if (what == "drop") {
            if (w.size() != 4) return usage;
            if (m.bands.size() + m.ranges.size() == 1) return "It is the last one, and a mapping needs one. mapping remove " + w[0] + " takes all of it away.";
            if (band) m.bands.erase(m.bands.begin() + one - 1);
            else m.ranges.erase(m.ranges.begin() + one - 1);
            says << "without " + which;
        } else if (band) {
            auto& b = m.bands[one - 1];
            if (w.size() < 5 || w.size() % 2 == 0) return usage;
            for (int k = 3; k < w.size(); k += 2) {
                auto* to = w[k] == "at" ? &b.at : w[k] == "width" ? &b.width : w[k] == "falloff" ? &b.falloff : w[k] == "to" ? &b.to : nullptr;
                if (!to) return usage;
                if (!number(k + 1, *to)) return w[k + 1] + " is no number.";
                says << which + " " + w[k] + " " + nm(*to);
            }
        } else {
            auto& r = m.ranges[one - 1];
            if (w.size() < 6 || w.size() % 3) return usage;
            for (int k = 3; k < w.size(); k += 3) {
                auto* to = w[k] == "from" ? r.from : w[k] == "to" ? r.to : nullptr;
                if (!to) return usage;
                for (int i = 0; i < 2; ++i)
                    if (!number(k + 1 + i, to[i])) return w[k + 1 + i] + " is no number.";
                says << which + " " + w[k] + QString(" %1 to ").arg(to[0]) + nm(to[1]);
            }
        }
    }
    // Whoever reads a file knows what goes, so it is asked here too.
    QStringList faults;
    if (readMappings(written(m), {}, faults); !faults.isEmpty()) {
        const auto why = faults[0].section(": ", 1);
        return why.left(1).toUpper() + why.mid(1);
    }
    drafts[m.name] = d;
    if (m.name != w[0]) chosen = m.name, said = m.name + " is a copy of " + w[0] + " with " + says.join(", ") + ". " + w[0] + " stays as it is.";
    else said = m.name + ": " + says.join(", ");
    return {};
}

QString MappingEdits::save(const QString& name, const Mappings& now, QString& said, Step& step) {
    const auto* m = now.find(name);
    if (!m) return "There is no mapping " + name + ". There are " + now.names().join(", ") + ".";
    const auto it = drafts.find(name);
    if (it == drafts.end()) return m->own ? name + " is saved already." : name + " comes along, and nobody can change it. mapping copy " + name + " makes one of your own.";
    const auto form = written(it->mapping);
    auto path = it->mapping.file;
    QByteArray text;
    if (path.isEmpty() || !QFileInfo::exists(path)) {
        path = folder + "/" + name + ".mapping", text = (form + "\n").toUtf8();
        if (QFileInfo::exists(path)) return "There is a file " + path + " already, and it stays as it is. mapping rename " + name + " " + free(name, now) + ", then mapping save.";
    } else {
        const auto otherwise = " mapping copy " + name + " " + free(name, now) + ", then mapping save, writes another file.";
        Read file;
        if (const auto why = open(it->mapping, it->form, file); !why.isEmpty()) return why + otherwise;
        if (hasRemarks(it->form)) return path + " has remarks in " + name + " that would get lost." + otherwise;
        text = (file.text.left(file.one.begin) + form + file.text.mid(file.one.end)).toUtf8();
    }
    if (const auto why = change(step.files, path, text); !why.isEmpty()) return why;
    drafts.erase(it);
    said = name + " is saved in " + path;
    return {};
}

QString MappingEdits::rename(const QString& name, const QString& to, const Mappings& now, QString& chosen, QString& said, Step& step) {
    const auto* m = now.find(name);
    if (!m) return "There is no mapping " + name + ". There are " + now.names().join(", ") + ".";
    if (!m->own) return name + " comes along and keeps its name. mapping copy " + name + " " + to + " makes one of your own.";
    if (const auto why = fresh(to, now); !why.isEmpty()) return why;
    const auto draft = drafts.contains(name) ? std::optional(drafts[name]) : std::nullopt;
    auto path = m->file;
    QString form;
    if (!path.isEmpty()) {
        Read file;
        if (const auto why = open(*m, draft ? draft->form : QString(), file); !why.isEmpty()) return why;
        const auto text = QString(file.text).replace(file.one.named, name.size(), to);
        form = text.mid(file.one.begin, file.one.end - file.one.begin + to.size() - name.size());
        // The file goes by the name of its only mapping, if it did so before.
        if (file.all.size() == 1 && QFileInfo(path).completeBaseName() == name) path = QFileInfo(path).path() + "/" + to + ".mapping";
        if (path != m->file && QFileInfo::exists(path)) return "There is a file " + path + " already, and it stays as it is.";
        if (const auto why = change(step.files, path, text.toUtf8()); !why.isEmpty()) return why;
        if (path != m->file)
            if (const auto why = change(step.files, m->file, {}); !why.isEmpty()) return why;
    }
    if (draft) {
        auto d = *draft;
        if (d.mapping.title == name) d.mapping.title = to;
        d.mapping.name = to, d.mapping.file = path, d.form = form;
        drafts.remove(name), drafts[to] = d;
    }
    if (chosen == name) chosen = to;
    said = name + " is " + to + " now.";
    return {};
}

QString MappingEdits::remove(const QString& name, const Mappings& now, QString& chosen, QString& said, Step& step) {
    const auto* m = now.find(name);
    if (!m) return "There is no mapping " + name + ". There are " + now.names().join(", ") + ".";
    if (!m->own) return name + " comes along, and stays.";
    if (!m->file.isEmpty() && QFileInfo::exists(m->file)) {
        Read file;
        if (const auto why = open(*m, drafts.contains(name) ? drafts[name].form : QString(), file); !why.isEmpty()) return why;
        const bool only = file.all.size() == 1;
        if (hasRemarks(only ? file.text : file.text.mid(file.one.begin, file.one.end - file.one.begin))) return m->file + " has remarks that would get lost, so it stays. Remove it by hand if you do not need them.";
        auto end = file.one.end;
        if (end < file.text.size() && file.text[end] == '\n') ++end;
        if (const auto why = change(step.files, m->file, only ? std::optional<QByteArray>() : (file.text.left(file.one.begin) + file.text.mid(end)).toUtf8()); !why.isEmpty()) return why;
    }
    drafts.remove(name);
    if (chosen == name) chosen.clear();
    said = name + " is gone. undo brings it back.";
    return {};
}

MappingEdits::Next MappingEdits::next(const QStringList& w, const Mappings& now) {
    QStringList own;
    for (const auto& m : now.all)
        if (m.own) own << m.name;
    if (w.isEmpty()) return {"mapping: change which one, or copy, save, rename, remove?", now.names() + verbs};
    if (w[0] == "copy" || w[0] == "rename" || w[0] == "remove") {
        if (w.size() == 1) return {w[0] + " which mapping?", w[0] == "copy" ? now.names() : own};
        return w.size() == 2 && w[0] == "rename" ? Next{"what shall " + w[1] + " be called?", {}} : Next{};
    }
    if (w[0] == "save") return {};
    const auto* m = now.find(w[0]);
    if (!m) return {};
    const auto numbers = [&](const QString& kind) {
        QStringList all;
        for (size_t k = 1; k <= (kind == "band" ? m->bands.size() : kind == "range" ? m->ranges.size() : 0); ++k) all << QString::number(k);
        return all;
    };
    QStringList kinds;
    if (!m->bands.empty()) kinds << "band";
    if (!m->ranges.empty()) kinds << "range";
    if (w.size() == 1) return {"change what in " + w[0] + "?", kinds + QStringList{"add", "drop"}};
    if (w.size() == 2) return w[1] == "add" ? Next{"add what?", {"band", "range"}} : w[1] == "drop" ? Next{"drop what?", kinds} : kinds.contains(w[1]) ? Next{w[1] + " of which number?", numbers(w[1])} : Next{};
    if (w.size() == 3) return w[1] == "drop" ? Next{w[2] + " of which number?", numbers(w[2])} : w[1] == "band" ? Next{"change what in it?", {"at", "width", "falloff", "to"}} : w[1] == "range" ? Next{"change what in it?", {"from", "to"}} : Next{};
    return {};
}
