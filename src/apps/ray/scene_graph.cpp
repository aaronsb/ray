#include "scene_editor.h"
#include "scene_session.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSet>
#include <QTimer>
#include <QTreeWidget>

namespace {
using parametric::SExp;
using Row = QTreeWidgetItem;

// Index source forms before following references. This also works on drafts
// which cannot yet be resolved by SceneLoader.
QString atom(const SExp& e) {
    if (e.isSymbol())
        return QString::fromStdString(e.asSymbol());
    if (e.isNumber())
        return QString::number(e.asNumber());
    return {};
}
QString head(const SExp& e) {
    return e.size() ? atom(e[0]) : QString();
}
QString canonical(const QFileInfo& file) {
    auto path = file.canonicalFilePath();
    return path.isEmpty() ? file.absoluteFilePath() : path;
}

struct Definition {
    QString label, file;
    int line = 0;
    QStringList refs;
};

class Graph {
    QSet<QString> files, stack, materialChoices;
    QMap<QString, QByteArray> drafts;
    QMap<QString, Definition> nodes;
    QStringList order;
    int remainingFiles = 256, remainingForms = 4096, remainingEdges = 8192;
    qint64 bytes = 4 * 1024 * 1024;
    bool truncated = false;

    void index(const SExp& form, const QString& file, int line) {
        const auto kind = head(form);
        if (kind.isEmpty())
            return;
        const auto name = form.size() > 1 ? atom(form[1]) : QString();
        const auto number = QString::number(order.size());
        auto id = "#" + number;
        auto label = kind;
        static const QSet<QString> named{"material", "materials",    "palette", "body",    "buffer",
                                         "emitter",  "action",       "var",     "let",     "choice",
                                         "track", "control", "viewpoint", "newell-patch", "patches", "obj-mesh"};
        if (named.contains(kind) && !name.isEmpty()) {
            auto category = kind;
            if (kind == "var" || kind == "let" || kind == "choice" || kind == "track")
                category = "value";
            if (kind == "palette" || kind == "materials")
                category = "material";
            if (kind == "newell-patch" || kind == "patches" || kind == "obj-mesh")
                category = "mesh";
            id = category + " " + name;
            label += " " + name;
            if (nodes.contains(id)) {
                id = "#" + number;
                label += " (duplicate)";
            }
        } else if (kind == "on" && form.size() > 1) {
            label += " " + name;
            if (form[1].isList())
                for (const auto& part : form[1].asList())
                    label += " " + atom(part);
        } else if (kind == "shape" && form.size() > 1)
            label += " " + head(form[1]);
        else if (kind == "instance" || kind == "smooth-mesh" || kind == "splat-set")
            label += " " + name;
        order << id;
        auto& node = nodes[id];
        node.label = label;
        node.file = file;
        node.line = line;
        QSet<QString> seen;
        auto link = [&](QString category, const SExp& arg) {
            auto target = atom(arg);
            if (target.isEmpty() || target.size() > 512)
                return;
            const auto key = target.startsWith('$') ? "value " + target.mid(1) : category + " " + target;
            if (category == "material" && target.startsWith('$'))
                materialChoices.insert(key);
            if (seen.contains(key))
                return;
            if (remainingEdges <= 0) {
                truncated = true;
                return;
            }
            --remainingEdges;
            seen.insert(key);
            node.refs << key;
        };
        if (kind == "floor")
            for (size_t i = 1; i < form.size(); ++i)
                if (form[i].isSymbol())
                    link("material", form[i]);
        if ((kind == "shape" || kind == "instance") && form.size() > 1)
            link("material", form[form.size() - 1]);
        if ((kind == "instance" || kind == "smooth-mesh") && form.size() > 1)
            link("mesh", form[1]);
        static const QMap<QString, QString> targets{
            {"source", "material"}, {"base", "material"}, {"material", "material"}, {"buffer", "buffer"},
            {"for-each", "buffer"}, {"spawn", "body"},    {"delay", "body"},        {"call", "action"},
            {"repeat", "emitter"},  {"emit", "emitter"}};
        if (kind == "pendulum")
            for (size_t i = 1; i < form.size(); ++i) {
                const auto& p = form[i];
                if (p.size() == 2 && (head(p) == "body" || head(p) == "chain"))
                    link(head(p) == "body" ? "body" : "material", p[1]);
            }
        auto walk = [&](auto&& self, const SExp& e) -> void {
            if (e.isSymbol() && atom(e).startsWith('$'))
                link("value", e);
            if (!e.size())
                return;
            const auto op = head(e);
            if (targets.contains(op) && e.size() > 1)
                link(targets.value(op), e[1]);
            if (op == "bodies" || (kind == "palette" && (op == "metal" || op == "glass" || op == "pick")))
                for (size_t j = 1; j < e.size(); ++j)
                    link(op == "bodies" ? "body" : "material", e[j]);
            for (const auto& child : e.asList())
                self(self, child);
        };
        for (size_t i = 1; i < form.size(); ++i)
            walk(walk, form[i]);
        if (kind == "choice")
            for (size_t i = 2; i < form.size(); ++i)
                link("option", form[i]);
    }

    void read(Row* parent, const QString& file, QString label, const QByteArray* draft = nullptr) {
        auto* row = new Row(parent, {label});
        row->setToolTip(0, file);
        if (files.contains(file)) {
            row->setText(0, label + (stack.contains(file) ? " (cycle)" : " (shared)"));
            row->setData(0, Qt::UserRole + 1, file);
            return;
        }
        if (stack.size() >= 64) {
            row->setText(0, label + " (depth limit)");
            return;
        }
        files.insert(file);
        row->setData(0, Qt::UserRole + 2, file);
        QByteArray contents;
        if (draft)
            contents = *draft;
        else if (drafts.contains(file))
            contents = drafts.value(file);
        else {
            QFile input(file);
            if (!QFileInfo(file).isFile() || !input.open(QIODevice::ReadOnly)) {
                row->setText(0, label + " (unavailable)");
                return;
            }
            contents = input.read(bytes + 1);
        }
        if (contents.size() > bytes) {
            row->setText(0, label + " (size limit)");
            return;
        }
        bytes -= contents.size();
        row->setData(0, Qt::UserRole, file);
        stack.insert(file);
        try {
            std::vector<size_t> offsets;
            const auto forms = parametric::SExpParser(contents.toStdString()).parseAll(&offsets);
            const auto base = QFileInfo(file).absoluteDir();
            size_t pos = 0;
            int line = 0;
            for (size_t i = 0; i < forms.size(); ++i) {
                while (pos < offsets[i])
                    if (contents[pos++] == '\n')
                        ++line;
                const auto& form = forms[i];
                if (--remainingForms < 0) {
                    truncated = true;
                    break;
                }
                if (head(form) == "include" && form.size() == 2 && form[1].isSymbol()) {
                    if (--remainingFiles < 0) {
                        truncated = true;
                        break;
                    }
                    auto name = atom(form[1]);
                    read(row, canonical(QFileInfo(base, name)), name);
                } else
                    index(form, file, line);
            }
        } catch (const std::exception& e) {
            new Row(row, {QString::fromUtf8(e.what())});
        }
        stack.remove(file);
        row->setExpanded(true);
    }

    QSet<QString> drawn;
    void draw(Row* parent, const QString& id) {
        auto it = nodes.constFind(id);
        if (it == nodes.cend()) {
            new Row(parent, {id});
            return;
        }
        auto* row = new Row(parent, {it->label});
        row->setToolTip(0, it->file + ":" + QString::number(it->line + 1));
        row->setData(0, Qt::UserRole + 3, it->line);
        if (drawn.contains(id) || stack.size() >= 64) {
            row->setText(0, it->label + (stack.contains(id) ? " (cycle)" : " ↗"));
            if (stack.contains(id))
                for (auto* ancestor = row->parent(); ancestor; ancestor = ancestor->parent())
                    ancestor->setExpanded(true);
            row->setData(0, Qt::UserRole + 1, id);
            return;
        }
        row->setData(0, Qt::UserRole + 2, id);
        row->setData(0, Qt::UserRole, it->file);
        drawn.insert(id);
        stack.insert(id);
        for (const auto& key : it->refs)
            draw(row, key);
        stack.remove(id);
    }

  public:
    void addDraft(const QString& file, const QByteArray& text) { drafts.insert(file, text); }
    void build(QTreeWidget* scene, QTreeWidget* relationships, const QString& path, const QByteArray& text) {
        const QFileInfo file(path.isEmpty() ? "Untitled.scene" : path);
        read(scene->invisibleRootItem(), canonical(file), file.fileName(), &text);
        QSet<QString> used;
        for (auto it = nodes.begin(); it != nodes.end(); ++it) {
            auto& node = it.value();
            for (auto& ref : node.refs) {
                if (ref.startsWith("value ") && !nodes.contains(ref) && ref.size() > 8 &&
                    ref.at(ref.size() - 2) == '.' && QString("xyz").contains(ref.back())) {
                    const auto track = ref.chopped(2);
                    if (nodes.value(track).label.startsWith("track ")) ref = track;
                }
                if (ref.startsWith("option ")) {
                    const auto material = "material " + ref.mid(7);
                    if (!materialChoices.contains(it.key()) || !nodes.contains(material))
                        continue;
                    ref = material;
                }
                if (ref.startsWith("material ") && !nodes.contains(ref)) {
                    const auto suffix = ref.lastIndexOf('-');
                    if (suffix < 0 || ref.mid(suffix + 1).toUInt() == 0)
                        continue;
                    auto prefix = ref.left(suffix);
                    if (nodes.value(prefix).label.startsWith("materials "))
                        ref = prefix;
                }
                used.insert(ref);
            }
            node.refs.removeIf([](const QString& s) { return s.startsWith("option "); });
            node.refs.removeDuplicates();
        }
        auto* root = relationships->invisibleRootItem();
        // Put connected components before standalone declarations.
        for (bool isolated : {false, true})
            for (const auto& key : order)
                if (!used.contains(key) && nodes.constFind(key)->refs.isEmpty() == isolated)
                    draw(root, key);
        // Components made entirely of cycles have no root.
        for (const auto& key : order)
            if (!drawn.contains(key))
                draw(root, key);
        if (truncated) {
            new Row(root, {"Graph limit reached"});
            new Row(scene->invisibleRootItem(), {"Graph limit reached"});
        }
    }
};
} // namespace

void SceneSession::refreshGraphs() {
    graphTimer->stop();
    QSet<QString> expanded;
    for (QTreeWidgetItemIterator it(relationships); *it; ++it)
        if ((*it)->isExpanded())
            expanded.insert((*it)->data(0, Qt::UserRole + 2).toString());
    sceneFiles->clear();
    relationships->clear();
    Graph graph;
    for (size_t i = 1; i < sources.size(); ++i)
        graph.addDraft(sources[i].file, sources[i].document->toPlainText().toUtf8());
    graph.build(sceneFiles, relationships, path, sources.front().document->toPlainText().toUtf8());
    for (QTreeWidgetItemIterator it(relationships); *it; ++it)
        if (expanded.contains((*it)->data(0, Qt::UserRole + 2).toString()))
            (*it)->setExpanded(true);
}
