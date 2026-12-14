#include "scene_session.h"
#include "scene_editor.h"
#include <QDockWidget>
#include <QStatusBar>
#include <QApplication>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QInputDialog>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QSocketNotifier>
#include <QTimer>
#include <QTreeWidget>
#ifdef Q_OS_UNIX
#include <unistd.h>
#endif

using namespace parametric;

SceneSession::SceneSession(bool inspect, bool listen, bool direct) : direct(direct), inspect(inspect) {
    if (!direct)
        buildWorkspace();
    qApp->installEventFilter(this);
#ifdef Q_OS_UNIX
    if (listen) {
        input = new QSocketNotifier(STDIN_FILENO, QSocketNotifier::Read, this);
        input->setEnabled(false);
        connect(input, &QSocketNotifier::activated, this, [this] { readInput(); });
    }
#else
    if (listen)
        qWarning("--control-stdin requires a Unix pipe");
#endif
}
SceneSession::~SceneSession() { qApp->removeEventFilter(this); }

void SceneSession::ready() {
    accepting = true;
    if (input)
        input->setEnabled(true);
    if (panel)
        panel->setEnabled(true);
    if (pending.contains('\n'))
        QTimer::singleShot(0, this, [this] { drainInput(); });
}

bool SceneSession::open(QString file) {
    if (!confirmDiscard())
        return false;
    QString text = untitledSource;
    if (!file.isEmpty()) {
        QFile source(file);
        if (!source.open(QIODevice::ReadOnly))
            return error(source.errorString());
        text = QString::fromUtf8(source.readAll());
    }
    if (!render(file, text, {})) {
        // Keep the source editable when a broken file is opened at startup.
        if (!editor || window)
            return false;
        path = file;
        const auto message = diagnostics->text();
        editor->setPlainText(text);
        updateTitle();
        diagnostics->setText(message);
        diagnostics->show();
        statusBar()->showMessage(tr("Fix the scene and press Ctrl+Enter to preview"));
        return true;
    }
    if (editor) {
        editor->setPlainText(text);
        editor->document()->setModified(false);
        updateTitle();
        statusBar()->showMessage(path.isEmpty() ? tr("New scene") : path, 4000);
    }
    return true;
}

bool SceneSession::preview(const Values& overrides) {
    return render(path, editor ? editor->toPlainText() : renderedSource, overrides);
}

bool SceneSession::render(const QString& file, const QString& source, const Values& overrides) {
    auto scene = std::make_unique<Scene>();
    scene->overrides = overrides;
    const auto base = file.isEmpty() ? QDir::currentPath() : QFileInfo(file).absolutePath();
    std::string reason;
    if (!SceneLoader::loadString(source.toStdString(), *scene, (base + "/").toStdString(), &reason))
        return error(tr("Scene error — %1").arg(QString::fromStdString(reason)));
#ifndef RAY_DISPENSER
    if (scene->physics.active())
        return error(tr("Physics scenes require RAY_DISPENSER=ON"));
#endif
    auto oldPath = path;
    auto oldHandler = std::move(dispatch);
    const bool wasReady = accepting;
    accepting = false;
    if (input)
        input->setEnabled(false);
    path = file;
    // Keep the old viewer alive until its replacement has been constructed.
    Values nextValues;
    for (const auto& [name, v] : scene->variables)
        nextValues[name] = v.value;
    auto info = inspect ? std::make_unique<Scene>() : nullptr;
    if (info) {
        info->definitions = std::move(scene->definitions);
        info->variables = scene->variables;
        info->physics = scene->physics;
    }
    const bool physics = scene->physics.active();
    auto next = createWindow(std::move(scene));
    if (!next) {
        path = oldPath;
        dispatch = std::move(oldHandler);
        if (wasReady)
            ready();
        return error(tr("Could not initialize the renderer"));
    }
    values = std::move(nextValues);
    renderedSource = source;
    if (info)
        showInspector(*info);
    window = std::move(next);
    if (!direct) {
        auto* widget = qobject_cast<QWidget*>(window.get());
        Q_ASSERT(widget);
        physicsMenu->menuAction()->setVisible(physics);
        renderMenu->menuAction()->setVisible(!physics);
        viewer->addWidget(widget);
        widget->show();
        diagnostics->hide();
        frameInfo->clear();
        statusBar()->showMessage(tr("Preview updated"), 2500);
    }
    return true;
}

void SceneSession::browse(int offset) {
    QDir dir = path.isEmpty() ? QDir("scenes") : QFileInfo(path).absoluteDir();
    if (path.isEmpty() && !dir.exists())
        dir = QDir(QCoreApplication::applicationDirPath() + "/../scenes");
    if (offset == 2) {
        const auto files = dir.entryList({"*.scene"}, QDir::Files, QDir::Name);
        const int current = files.indexOf(QFileInfo(path).fileName());
        if (!files.isEmpty()) {
            const auto file = QInputDialog::getItem(nullptr, "Scene collection", dir.absolutePath(), files,
                                                    std::max(0, current), false);
            if (!file.isEmpty())
                open(dir.absoluteFilePath(file));
            return;
        }
        offset = 0;
    }
    if (!offset) {
        const auto file =
            QFileDialog::getOpenFileName(nullptr, "Open scene", dir.absolutePath(), "Scenes (*.scene)");
        if (!file.isEmpty())
            open(file);
        return;
    }
    const auto files = dir.entryList({"*.scene"}, QDir::Files, QDir::Name);
    if (files.isEmpty())
        return;
    const int index = files.indexOf(QFileInfo(path).fileName());
    const int current = index < 0 && offset < 0 ? 0 : index;
    open(dir.absoluteFilePath(files[(current + offset + files.size()) % files.size()]));
}

bool SceneSession::eventFilter(QObject*, QEvent* event) {
    if (event->type() != QEvent::KeyPress || QApplication::activeModalWidget())
        return false;
    auto* key = static_cast<QKeyEvent*>(event);
    if (key->matches(QKeySequence::Open))
        QTimer::singleShot(0, this, [this] { browse(0); });
    else if (key->key() == Qt::Key_F4)
        QTimer::singleShot(0, this, [this] { browse(2); });
    else if (key->key() == Qt::Key_F5)
        QTimer::singleShot(0, this, [this] { open(path); });
    else if (key->key() == Qt::Key_F6 || key->key() == Qt::Key_F7) {
        const int step = key->key() == Qt::Key_F6 ? -1 : 1;
        QTimer::singleShot(0, this, [this, step] { browse(step); });
    } else if (key->key() == Qt::Key_F8 && panel)
        (inspectorDock ? static_cast<QWidget*>(inspectorDock) : panel.get())
            ->setVisible(inspectorDock ? !inspectorDock->isVisible() : !panel->isVisible());
    else
        return false;
    return true;
}

bool SceneSession::command(const QJsonArray& args) {
    if (!accepting || args.isEmpty() || !args[0].isString())
        return false;
    const auto op = args[0].toString();
    if (op == "set" && args.size() == 3 && args[1].isString() && args[2].isDouble()) {
        auto next = values;
        const auto name = args[1].toString().toStdString();
        if (!next.count(name))
            return false;
        next[name] = args[2].toDouble();
        return preview(next);
    }
    if (op == "reload" && args.size() == 1)
        return open(path);
    if (op == "mode") {
        if (args.size() != 2 || (args[1] != "auto" && args[1] != "immediate" && args[1] != "quality"))
            return false;
    } else if (op == "call" || op == "spawn" || op == "emit") {
        if (args.size() != 2 || !args[1].isString())
            return false;
    } else if (op == "clear" || op == "pause" || op == "restart") {
        if (args.size() != 1)
            return false;
    } else if (op == "move" || op == "target") {
        if (op == "move" && (args.size() != 5 || args[1].toInt(-1) < 0))
            return false;
        if (op == "target" && args.size() != 4)
            return false;
        for (int i = args.size() - 3; i < args.size(); i++)
            if (!args[i].isDouble() || std::abs(args[i].toDouble()) > 1e6)
                return false;
    } else
        return false;
    return dispatch && dispatch(args);
}

void SceneSession::readInput() {
#ifdef Q_OS_UNIX
    char bytes[4096];
    const auto n = ::read(STDIN_FILENO, bytes, sizeof(bytes));
    if (n <= 0) {
        input->setEnabled(false);
        return;
    }
    pending.append(bytes, n);
    drainInput();
#endif
}

void SceneSession::drainInput() {
    int end;
    while (accepting && (end = pending.indexOf('\n')) >= 0) {
        const auto line = pending.left(end);
        pending.remove(0, end + 1);
        if (!command(QJsonDocument::fromJson(line).array()))
            qWarning("Rejected scene command");
    }
    if (pending.size() > 65536) {
        pending.clear();
        qWarning("Scene command too long");
    }
}

static QString atom(const SExp& v) {
    return v.isNumber() ? QString::number(v.asNumber()) : QString::fromStdString(v.asSymbol());
}
static void describe(QTreeWidgetItem* parent, const SExp& form) {
    auto* row = new QTreeWidgetItem(parent);
    QStringList atoms;
    for (const auto& v : form.asList()) {
        if (v.isList())
            describe(row, v);
        else
            atoms.append(atom(v));
    }
    if (!atoms.isEmpty())
        row->setText(0, atoms.takeFirst());
    row->setText(1, atoms.join(' '));
}

void SceneSession::showInspector(const Scene& scene) {
    panel = std::make_unique<QWidget>(nullptr, direct ? Qt::Tool : Qt::Widget);
    panel->setAttribute(Qt::WA_QuitOnClose, false);
    panel->setWindowTitle("Scene inspector — " + QFileInfo(path).fileName());
    auto* layout = new QVBoxLayout(panel.get());
    auto* tree = new QTreeWidget;
    tree->setHeaderLabels({"Definition", "Arguments"});
    layout->addWidget(tree);
    tree->setColumnWidth(0, 165);
    for (const auto& form : scene.definitions) {
        describe(tree->invisibleRootItem(), form);
        const auto& type = form.head();
        QString op;
        if (type == "body")
            op = "spawn";
        if (type == "emitter")
            op = "emit";
        if (type == "action")
            op = "call";
        if (op.isEmpty())
            continue;
        auto* row = tree->topLevelItem(tree->topLevelItemCount() - 1);
        const auto id = atom(form[1]);
        auto* button = new QPushButton(op + " " + id);
        tree->setItemWidget(row, 1, button);
        connect(button, &QPushButton::clicked, this, [this, op, id] { command({op, id}); });
    }
    if (scene.physics.active()) {
        auto* controls = new QHBoxLayout;
        layout->addLayout(controls);
        for (auto op : {"pause", "clear", "restart"}) {
            auto* button = new QPushButton(op);
            controls->addWidget(button);
            connect(button, &QPushButton::clicked, panel.get(), [this, op] { command({op}); });
        }
    }
    if (!scene.variables.empty()) {
        auto* form = new QFormLayout;
        layout->addLayout(form);
        std::map<std::string, QDoubleSpinBox*> editors;
        for (const auto& [name, v] : scene.variables) {
            auto* field = new QDoubleSpinBox;
            field->setDecimals(6);
            field->setRange(v.minimum, v.maximum);
            field->setValue(v.value);
            field->setSingleStep((v.maximum - v.minimum) / 100.);
            form->addRow(QString::fromStdString(name), field);
            editors[name] = field;
        }
        auto* apply = new QPushButton("Apply and restart scene");
        layout->addWidget(apply);
        connect(apply, &QPushButton::clicked, panel.get(), [this, editors] {
            Values next;
            for (const auto& [name, field] : editors)
                next[name] = field->value();
            QTimer::singleShot(0, this, [this, next] { preview(next); });
        });
    }
    layout->addWidget(new QLabel("F5  Reload     F6  Previous     F7  Next"));
    panel->resize(410, 620);
    panel->setEnabled(accepting);
    if (inspectorDock)
        inspectorDock->setWidget(panel.get());
    else
        panel->show();
}
