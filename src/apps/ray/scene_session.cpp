#include "scene_session.h"
#include <QCheckBox>
#include <QClipboard>
#include "scene_files.h"
#include "scene_editor.h"
#include <QApplication>
#include <QComboBox>
#include <QDir>
#include <QDockWidget>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QInputDialog>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QScrollArea>
#include <QScopedValueRollback>
#include <QSignalBlocker>
#include <QSlider>
#include <QSocketNotifier>
#include <QStatusBar>
#include <QTimer>
#include <QTreeWidget>
#include <QWindow>
#include <utility>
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
SceneSession::~SceneSession() {
    qApp->removeEventFilter(this);
}

void SceneSession::ready() {
    accepting = true;
    if (arrival) arrival->stop();
    if (input)
        input->setEnabled(true);
    if (panel)
        panel->setEnabled(true);
    if (pending.contains('\n'))
        QTimer::singleShot(0, this, [this] { drainInput(); });
    if (resumed) resumed();
}

// Closing a viewer waits for the driver to finish its shaders, with a window
// that no longer answers. So a wish for another scene waits instead, the last
// one if there are several.
bool SceneSession::postpone(std::function<void()> wish) {
    if (!window || !busy || !busy()) return false;
    postponed = std::move(wish);
    if (!later) {
        later = new QTimer(this);
        connect(later, &QTimer::timeout, this, [this] {
            if (busy && busy()) return;
            later->stop();
            if (const auto wish = std::exchange(postponed, {})) wish();
        });
    }
    later->start(100);
    say(tr("The scene changes when the shaders are ready."));
    return true;
}

bool SceneSession::open(QString file, QString token) {
    if (postpone([this, file, token] { open(file,token); })) return true;
    if (!confirmDiscard())
        return false;
    QString text = untitledSource;
    if (!file.isEmpty()) {
        file = QString::fromStdString(parametric::SceneLoader::resolvePath(file.toStdString()));
        QFile source(file);
        if (!source.open(QIODevice::ReadOnly))
            return error(source.errorString());
        text = QString::fromUtf8(source.readAll());
    }
    QScopedValueRollback<QString> opening(launchRestore, std::move(token));
    if (!render(file, text, {})) {
        // Keep the source editable when a broken file is opened at startup.
        if (!editor || window)
            return false;
        path = file;
        const auto message = diagnostics->text();
        if (!file.isEmpty() &&
            (projectRoot.isEmpty() || !QFileInfo(file).absoluteFilePath().startsWith(projectRoot + "/")))
            projectRoot = sceneRoot(file).absolutePath();
        refreshProject();
        resetSources(text);
        refreshGraphs();
        updateTitle();
        diagnostics->setText(message);
        diagnostics->show();
        statusBar()->showMessage(tr("Fix the scene and press Ctrl+B to preview"));
        return true;
    }
    if (editor) {
        if (!file.isEmpty() &&
            (projectRoot.isEmpty() || !QFileInfo(file).absoluteFilePath().startsWith(projectRoot + "/")))
            projectRoot = sceneRoot(file).absolutePath();
        refreshProject();
        resetSources(text);
        refreshGraphs();
        editor->document()->setModified(false);
        updateTitle();
        statusBar()->showMessage(path.isEmpty() ? tr("New scene") : path, 4000);
    }
    return true;
}

bool SceneSession::preview(const Values& overrides) {
    if (postpone([this, overrides] { preview(overrides); })) return true;
    if (editor)
        refreshGraphs();
    return render(path, editor ? sources.front().document->toPlainText() : renderedSource, overrides, true);
}

bool SceneSession::render(const QString& file, const QString& source, const Values& overrides, bool drafts) {
    auto scene = std::make_unique<Scene>();
    scene->overrides = overrides;
    if (drafts)
        addDrafts(*scene);
    const auto base = !file.isEmpty() ? QFileInfo(file).absolutePath() : untitledFolder.isEmpty() ? QDir::currentPath() : untitledFolder;
    std::string reason;
    if (!SceneLoader::loadString(source.toStdString(), *scene, (base + "/").toStdString(), &reason))
        return error(tr("Scene error — %1").arg(QString::fromStdString(reason)));
    if (auto& map = scene->planetSpec.heightMap) {
        try {
            map->loaded = map->read();
        } catch (const std::exception& e) {
            return error(tr("Cannot load terrain %1 — %2").arg(QString::fromStdString(map->id), QString::fromUtf8(e.what())));
        }
    }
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
    Scene info;
    if (scene->animated.empty())
        info.definitions = std::move(scene->definitions);
    else
        info.definitions = scene->definitions;
    info.animated = scene->animated;
    info.variables = scene->variables;
    info.controls = scene->controls;
    info.physics = scene->physics;
    info.splats = scene->splats;
    info.viewpoints = scene->viewpoints;
    info.render = scene->render;
    info.lights.sun = scene->lights.sun;
    info.planet = scene->planet;
    const bool retained = direct && !guest && window && wasReady && reuseWindow && reuseWindow(scene);
    Window next;
    if (retained) dispatch = std::move(oldHandler);
    else next = createWindow(std::move(scene));
    if (!retained && !next) {
        path = oldPath;
        dispatch = std::move(oldHandler);
        if (wasReady)
            ready();
        return error(tr("Could not initialize the renderer"));
    }
    values = std::move(nextValues);
    renderedSource = source;
    shownSource = untitledSource, shownFolder = untitledFolder;
    showInspector(info);
    if (retained) return true;
    if (auto* fresh = direct ? qobject_cast<QWindow*>(next.get()) : nullptr) appear(*fresh);
    window = std::move(next);
    if (!direct) {
        auto* widget = qobject_cast<QWidget*>(window.get());
        Q_ASSERT(widget);
        viewer->addWidget(widget);
        widget->show();
        diagnostics->hide();
        frameInfo->clear();
        statusBar()->showMessage(tr("Preview updated"), 2500);
    }
    return true;
}

// If a direct view needs a replacement window, it takes over the size
// of the one before, and whether that is maximized or fills the screen. The
// place on the screen is not included: Wayland does not let a program set it.
void SceneSession::appear(QWindow& fresh) {
    const auto* before = qobject_cast<QWindow*>(window.get());
    const auto states = before ? before->windowStates() & ~Qt::WindowStates(Qt::WindowMinimized) : Qt::WindowNoState;
    if (!windowed.isEmpty()) fresh.resize(windowed);
    if (states == Qt::WindowNoState) return fresh.show();
    fresh.setWindowStates(states);
    fresh.setVisible(true); // show() would reset them
}

void SceneSession::browse(int offset) {
    QDir dir = path.isEmpty() ? QDir("scenes") : sceneRoot(path);
    if (path.isEmpty() && !dir.exists())
        dir = QDir(QCoreApplication::applicationDirPath() + "/../scenes");
    if (offset == 2) {
        const auto files = playableScenes(dir);
        const int current = files.indexOf(dir.relativeFilePath(QFileInfo(path).absoluteFilePath()));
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
    const auto files = playableScenes(dir);
    if (files.isEmpty())
        return;
    const int index = files.indexOf(dir.relativeFilePath(QFileInfo(path).absoluteFilePath()));
    const int current = index < 0 && offset < 0 ? 0 : index;
    open(dir.absoluteFilePath(files[(current + offset + files.size()) % files.size()]));
}

bool SceneSession::eventFilter(QObject* object, QEvent* event) {
    // When the desktop maximizes the window, its size changes before its state.
    // So look once both are there.
    if (direct && window && object == window.get() && (event->type() == QEvent::Resize || event->type() == QEvent::WindowStateChange))
        QTimer::singleShot(0, object, [this, object] {
            const auto* now = qobject_cast<QWindow*>(object);
            if (now && object == window.get() && now->windowStates() == Qt::WindowNoState) windowed = now->size();
        });
    if (event->type() != QEvent::KeyPress || QApplication::activeModalWidget())
        return false;
    auto* key = static_cast<QKeyEvent*>(event);
    if (steering && steering(key->key())) return false; // Ctrl leads down, and D to the right
    // Workspace actions own their shortcuts. A standalone viewer has no menu bar.
    if (!direct || guest)
        return false;
    const auto press = commands::pressed(QKeySequence(key->keyCombination()), {});
    const QString name = press ? press.command->name : "";
    if (name == "open")
        QTimer::singleShot(0, this, [this] { browse(0); });
    else if (name == "quick-open")
        QTimer::singleShot(0, this, [this] { browse(2); });
    else if (name == "reload")
        QTimer::singleShot(0, this, [this] { open(path); });
    else if (name == "previous" || name == "next") {
        int step = name == "previous" ? -1 : 1;
        QTimer::singleShot(0, this, [this, step] { browse(step); });
    } else if (name == "controls" && panel)
        panel->setVisible(!panel->isVisible());
    else if (name == "screenshot")
        command({"screenshot"});
    else
        return false;
    return true;
}

bool SceneSession::refuse(const QString& why) {
    refused = why;
    return false;
}

bool SceneSession::press(const QJsonArray& args) {
    remark.clear();
    const bool done = command(args);
    if (!done && !remark.isEmpty()) say(remark);
    return done;
}

void SceneSession::say(const QString& text) {
    if (told) return told(text);
    printf("%s\n", qPrintable(text));
    fflush(stdout);
    if (!direct) statusBar()->showMessage(text, 8000);
}

QString SceneSession::run(const QString& line) {
    const auto [args, wrong] = commands::parse(line);
    if (!wrong.isEmpty()) return wrong;
    return command(args) ? QString() : refused;
}

bool SceneSession::command(const QJsonArray& args) {
    if (epochRequest) return refuse(tr("Waiting for the primary light preview."));
    if (!accepting) return refuse(tr("The scene is not ready yet. Try again when it shows."));
    // A forwarded command preserves "2x" as a string. Normalize only
    // the optional display scale, then apply the usual numeric bounds.
    if (args.size() == 4 && args[0] == "resolution" && args[3].toString().endsWith('x', Qt::CaseInsensitive)) {
        auto numeric = args;
        numeric[3] = args[3].toString().chopped(1).toDouble();
        return command(numeric);
    }
    if (const auto why = commands::refusal(args); !why.isEmpty()) return refuse(why);
    const auto op = args[0].toString();
    if (op == "set") {
        auto next = values;
        const auto name = args[1].toString().toStdString();
        if (!next.count(name)) {
            QStringList names;
            for (const auto& [n, value] : values) names.append(QString::fromStdString(n));
            return refuse(names.isEmpty() ? tr("The scene has no variables.")
                                          : tr("The scene has no variable %1. It has %2.").arg(args[1].toString(), names.join(", ")));
        }
        next[name] = args[2].toDouble();
        return preview(next) || refuse(tr("The scene does not work with that value and stays as it was."));
    }
    if (op == "reload")
        return open(path) || refuse(tr("The scene could not be loaded and stays as it was."));
    if (op == "scene" || op == "scene-view") {
        const QDir root(QStringLiteral(RAY_SCENE_DIR));
        if (args.size() == 1) {
            const auto list = sceneList(root, path, columns ? columns() : 100);
            if (told) return told(list), true;
            printf("%s", qPrintable(list));
            fflush(stdout);
            if (!direct) statusBar()->showMessage(tr("The terminal lists the scenes"), 8000);
            return true;
        }
        if (const auto now = here ? here() : commands::Here{}; now.exporting) return refuse(commands::noEffect(args, now));
        const auto found = findScene(args[1].toString(), root, tr("Type scene for the list."));
        if (found.file.isEmpty()) return refuse(found.problem);
        const auto token = op == "scene-view" ? args[2].toString() : QString();
        return open(found.file, token) || refuse(tr("%1 did not open, and the scene stays as it was.").arg(found.file));
    }
    if (op == "copy-address") {
        const auto text = address ? address() : QString();
        if (text.isEmpty()) return refuse(commands::noEffect(args, here ? here() : commands::Here{}));
        QApplication::clipboard()->setText(text);
        // Wayland lets only the window with the focus set the clipboard, and
        // tells nobody. From the terminal the address itself has to do.
        const bool copied = QGuiApplication::platformName() != "wayland" || QGuiApplication::focusWindow();
        say(copied ? tr("Copied %1").arg(text) : tr("The address is %1").arg(text));
        return true;
    }
    remark.clear();
    if (!dispatch || !dispatch(args)) return refuse(!remark.isEmpty() ? remark : commands::noEffect(args, here ? here() : commands::Here{}));
    if (!remark.isEmpty()) say(remark);
    if (op == "goto" || op == "restore-view") {
        // The camera moves with the next frame, and would undo what other
        // commands do to it before. A hidden window may never draw that frame.
        if (!arrival) {
            arrival = new QTimer(this);
            arrival->setSingleShot(true);
            arrival->callOnTimeout([this] {
                qWarning("The camera has not arrived yet, so the pending move may undo the commands that follow. Is the window hidden?");
                resumeInput();
            });
        }
        if (input) input->setEnabled(false);
        arrival->start(patience);
    }
    if (op == "antialias")
        if (auto* box = panel->findChild<QCheckBox*>("antialias")) {
            QSignalBlocker block(box);
            box->setChecked(args[1].toBool());
        }
    if (op == "lens" && panel) {
        followingLens = true;
        int i = 0;
        for (const char* name : {"focal-length", "focus-distance", "aperture"}) {
            ++i;
            if (auto* box = panel->findChild<QDoubleSpinBox*>(name)) box->setValue(args[i].toDouble());
        }
        followingLens = false;
    }
    return true;
}

bool SceneSession::arriving() const { return arrival && arrival->isActive(); }
bool SceneSession::waiting() const { return epochRequest || arriving() || (window && !accepting); }

void SceneSession::awaitEpoch(qint64 request) {
    if (!epochTimer) {
        epochTimer = new QTimer(this);
        epochTimer->setTimerType(Qt::PreciseTimer);
        epochTimer->setSingleShot(true);
        epochTimer->callOnTimeout([this] { epochApplied(epochRequest, {}); });
    }
    epochRequest = request;
    if (input) input->setEnabled(false);
    epochTimer->start(patience);
}

void SceneSession::epochApplied(qint64 request, const QJsonObject& view) {
    if (!epochRequest || request != epochRequest) return;
    epochTimer->stop();
    epochRequest = 0;
    QJsonObject result{{"requestId", request}, {"ok", !view.isEmpty()}};
    if (view.isEmpty()) result["reason"] = "No completed preview frame. Check the current scene before retrying.";
    else result["view"] = view;
    say("Ray epoch " + QString::fromUtf8(QJsonDocument(result).toJson(QJsonDocument::Compact)));
    resumeInput();
}

void SceneSession::viewRestored(bool completed) {
    if (completed) say("Ray restored view");
    else qWarning("Rejected scene command: No rendered view.");
    arrived();
}

void SceneSession::arrived() {
    if (!arriving()) return;
    arrival->stop();
    resumeInput();
}

void SceneSession::resumeInput() {
    if (!accepting) return; // ready() does it later
    if (input) {
        input->setEnabled(true);
        drainInput();
    }
    if (resumed) resumed();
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
    // Only sphere updates have a larger envelope. Bound each record,
    // including one arriving over many reads, independently of its neighbours.
    constexpr int ordinaryLimit = 65536, sphereLimit = commands::epochTokenLimit + 256;
    while (accepting && !waiting() && !pending.isEmpty()) {
        const auto end = pending.indexOf('\n');
        const auto bytes = end < 0 ? pending.size() : end;
        if (!discardingLine && bytes > ordinaryLimit) {
            const auto line = QByteArrayView(pending).first(bytes).trimmed();
            if (bytes > sphereLimit || !line.startsWith('[') ||
                !line.sliced(1).trimmed().startsWith("\"epoch-spheres\"")) {
                qWarning("Scene command too long");
                discardingLine = true;
            }
        }
        if (end < 0) {
            if (discardingLine) pending.clear();
            return;
        }
        if (discardingLine) {
            // A valid-looking suffix of an oversized record is still its data.
            pending.remove(0, end + 1);
            discardingLine = false;
            continue;
        }
        const auto line = pending.left(end);
        pending.remove(0, end + 1);
        if (!command(QJsonDocument::fromJson(line).array()))
            qWarning("Rejected scene command: %s", qPrintable(refused));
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

namespace {
// Only directly bound numeric scene variables become live lens controls.
// Projector aperture and expressions remain ordinary scene settings.
using LensFields = std::map<std::string, QDoubleSpinBox*>;
LensFields addLensControls(QVBoxLayout* layout, const SceneSession::Scene& scene,
                           std::function<void(QJsonArray)> send) {
    std::map<std::string, std::string> bindings;
    for (const auto& form : scene.definitions) {
        if (form.head() != "render")
            continue;
        for (size_t i = 1; i < form.size(); ++i) {
            const auto& p = form[i];
            bindings.erase(p.head());
            if (p.size() != 2 || !p[1].isSymbol() || p[1].asSymbol().rfind("$", 0) != 0)
                continue;
            auto name = p[1].asSymbol().substr(1);
            auto it = scene.variables.find(name);
            if (it != scene.variables.end() && it->second.options.empty())
                bindings[p.head()] = name;
        }
    }
    if (!bindings.count("aperture") && !bindings.count("focus-distance") && !bindings.count("focal-length"))
        return {};

    auto* group = new QGroupBox(QObject::tr("Camera focus · live"));
    layout->insertWidget(0, group);
    auto* form = new QFormLayout(group);
    LensFields fields;
    auto add = [&](const char* key, QString label, double low, double high, double step) -> QDoubleSpinBox* {
        if (!bindings.count(key))
            return nullptr;
        const auto& name = bindings.at(key);
        const auto& v = scene.variables.at(name);
        auto* row = new QHBoxLayout;
        auto* slider = new QSlider(Qt::Horizontal);
        auto* field = new QDoubleSpinBox;
        fields[name] = field;
        field->setObjectName(key);
        field->setProperty("commandName", QString::fromStdString(name));
        field->setAccessibleName(label);
        field->setDecimals(4);
        field->setRange(std::max(v.minimum, low), std::min(v.maximum, high));
        field->setSingleStep(step);
        field->setKeyboardTracking(false);
        field->setValue(v.value);
        slider->setAccessibleName(label);
        slider->setRange(0, 1000);
        const double start = field->minimum(), span = field->maximum() - start;
        auto sync = [=](double value) {
            QSignalBlocker guard(slider);
            slider->setValue(span > 0 ? qRound((value - start) * 1000 / span) : 0);
        };
        sync(v.value);
        QObject::connect(slider, &QSlider::valueChanged, field,
                         [=](int i) { field->setValue(start + span * i / 1000.); });
        QObject::connect(field, &QDoubleSpinBox::valueChanged, slider, sync);
        row->addWidget(slider, 1);
        row->addWidget(field);
        form->addRow(label, row);
        return field;
    };
    auto* aperture = add("aperture", QObject::tr("Aperture"), 0, 100, .005);
    auto* focus = add("focus-distance", QObject::tr("Focus distance"), .001, 1e6, .05);
    auto* focal = add("focal-length", QObject::tr("Focal length (mm)"), 5, 500, 1);
    auto* depth = new QLabel;
    depth->setObjectName("focusRange");
    depth->setToolTip(
        QObject::tr("Approximate range in scene units for a blur diameter below 0.1% of image height."));
    form->addRow(depth);
    const auto lens = scene.render;
    constexpr double blurLimit = .001 * 24; // 0.1% of the film gate height
    if (aperture) {
        auto* stops = new QHBoxLayout;
        auto button = [&](QString name, auto change) {
            auto* b = new QPushButton(name);
            stops->addWidget(b);
            QObject::connect(b, &QPushButton::clicked, aperture,
                             [=] { aperture->setValue(change(aperture->value())); });
        };
        button(QObject::tr("Stop down"), [](double a) { return a / std::sqrt(2.); });
        button(QObject::tr("Open up"),
               [=](double a) { return a > 0 ? a * std::sqrt(2.) : aperture->singleStep(); });
        form->addRow(stops);
        stops = new QHBoxLayout;
        button(QObject::tr("Deep focus"), [=](double) {
            // Set the near and far limits to 3/4 and 3/2 of the focus distance.
            const double distance = focus ? focus->value() : lens.focusDistance;
            const double length = focal ? focal->value() : lens.focalLength;
            return 3 * blurLimit * distance / length;
        });
        if (aperture->minimum() == 0)
            button(QObject::tr("Pinhole"), [](double) { return 0.; });
        auto* reset = new QPushButton(QObject::tr("Reset lens"));
        stops->addWidget(reset);
        QObject::connect(reset, &QPushButton::clicked, group, [=] {
            if (focus)
                focus->setValue(lens.focusDistance);
            if (focal)
                focal->setValue(lens.focalLength);
            aperture->setValue(lens.aperture);
        });
        form->addRow(stops);
        auto* hint = new QLabel(QObject::tr("Smaller aperture keeps more of the scene in focus."));
        hint->setWordWrap(true);
        form->addRow(hint);
    }
    auto update = [=](bool apply) {
        const double d = focus ? focus->value() : lens.focusDistance;
        const double a = aperture ? aperture->value() : lens.aperture;
        const double f = focal ? focal->value() : lens.focalLength;
        // Projected blur as a fraction of frame height: A * |1/z - 1/d| * f / 24.
        if (a == 0)
            depth->setText(QObject::tr("Pinhole · all distances in focus"));
        else {
            const double tolerance = blurLimit / (a * f);
            const auto near = QString::number(1 / (1 / d + tolerance), 'f', 2);
            const auto far =
                tolerance >= 1 / d ? QStringLiteral("∞") : QString::number(1 / (1 / d - tolerance), 'f', 2);
            depth->setText(QObject::tr("In focus ≈ %1 to %2 scene units").arg(near, far));
        }
        if (apply)
            send({"lens", f, d, a});
    };
    update(false);
    for (auto* field : {aperture, focus, focal})
        if (field)
            QObject::connect(field, &QDoubleSpinBox::valueChanged, group, [update] { update(true); });
    return fields;
}
} // namespace

void SceneSession::addOrbitControls(QVBoxLayout* layout) {
    auto* group = new QGroupBox(tr("Camera orbit · live"));
    layout->insertWidget(0, group);
    auto* form = new QFormLayout(group);
    auto field = [](QString name, double low, double high, double step) {
        auto* box = new QDoubleSpinBox;
        box->setProperty("commandName", name);
        box->setAccessibleName(name);
        box->setDecimals(3);
        box->setRange(low, high);
        box->setSingleStep(step);
        box->setKeyboardTracking(false);
        return box;
    };
    orbitButton = new QPushButton(tr("Start orbit"));
    orbitButton->setCheckable(true);
    const auto& speeds = commands::argument("orbit", 0);
    orbitSpeed = field(commands::get("orbit").label, speeds.least, speeds.most, 1);
    orbitSpeed->setDecimals(2);
    orbitSpeed->setValue(20);
    orbitSpeed->setSuffix(tr(" °/s"));
    orbitSpeed->setToolTip(commands::tooltip("orbit"));
    form->addRow(orbitButton, orbitSpeed);
    connect(orbitButton, &QPushButton::toggled, group, [this](bool running) {
        orbitButton->setText(running ? tr("Stop orbit") : tr("Start orbit"));
        if (running && orbitSpeed->value() == 0) {
            QSignalBlocker block(orbitSpeed);
            orbitSpeed->setValue(20);
        }
        command({"orbit", running ? orbitSpeed->value() : 0.});
    });
    connect(orbitSpeed, &QDoubleSpinBox::valueChanged, group, [this](double speed) {
        if (orbitButton->isChecked())
            command({"orbit", speed});
    });
    const auto& distances = commands::argument("distance", 0);
    orbitDistance = field(tr("Orbit distance"), distances.least, distances.most, .1);
    orbitDistance->setToolTip(commands::tooltip("distance"));
    form->addRow(commands::title("distance"), orbitDistance);
    connect(orbitDistance, &QDoubleSpinBox::valueChanged, group, [this](double value) {
        command({"distance", value});
    });
    auto* row = new QHBoxLayout;
    for (int i = 0; i < 3; ++i) {
        const auto axis = QString("XYZ").mid(i, 1);
        auto* box = orbitTarget[i] = field(tr("Orbit target %1").arg(axis), -1e6, 1e6, .1);
        box->setPrefix(axis + " ");
        box->setToolTip(commands::tooltip("target"));
        box->setMinimumWidth(0);
        box->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        row->addWidget(box);
        connect(box, &QDoubleSpinBox::valueChanged, group, [this] {
            command({"target", orbitTarget[0]->value(), orbitTarget[1]->value(), orbitTarget[2]->value()});
        });
    }
    form->addRow(row);
}

void SceneSession::updateWalk(bool on) {
    if (auto* box = panel ? panel->findChild<QCheckBox*>("walk") : nullptr) box->setChecked(on);
    if (walkAction) walkAction->setChecked(on);
}

void SceneSession::updateOrbit(float x, float y, float z, float distance, float degreesPerSecond) {
    if (!orbitButton) return;
    auto sync = [](QDoubleSpinBox* box, float value) {
        QSignalBlocker block(box);
        box->setValue(value);
    };
    sync(orbitTarget[0], x);
    sync(orbitTarget[1], y);
    sync(orbitTarget[2], z);
    sync(orbitDistance, distance);
    QSignalBlocker block(orbitButton);
    orbitButton->setChecked(degreesPerSecond != 0);
    orbitButton->setText(degreesPerSecond ? tr("Stop orbit") : tr("Start orbit"));
    if (degreesPerSecond) sync(orbitSpeed, degreesPerSecond);
}

// A switch with the words of its command.
static QCheckBox* switchFor(const char* name) {
    auto* box = new QCheckBox(commands::title(name));
    box->setObjectName(name);
    box->setToolTip(commands::tooltip(name));
    return box;
}

void SceneSession::showInspector(const Scene& scene) {
    const bool visible = panel ? panel->isVisible() : inspect;
    auto* scroll = new QScrollArea(nullptr);
    panel.reset(scroll);
    panel->setWindowFlag(Qt::Tool, direct);
    panel->setAttribute(Qt::WA_QuitOnClose, false);
    panel->setWindowTitle("Developer controls — " + QFileInfo(path).fileName());
    auto* content = new QWidget;
    scroll->setWidget(content);
    scroll->setWidgetResizable(true);
    auto* layout = new QVBoxLayout(content);
    contactInfo = nullptr, spotInfo = nullptr, spotIsNew = true;
    if (scene.planet) addPlace(layout);
    if (scene.splats || !scene.viewpoints.empty()) addCaptureControls(layout, scene);
    targets = nullptr;
    pauseBody = nullptr;
    if (scene.physics.active())
        addTargets(layout, scene.physics);
    if (!scene.animated.empty()) {
        for (const char* name : {"pause-tracks", "restart-tracks"}) {
            auto* button = new QPushButton(commands::title(name));
            button->setToolTip(commands::tooltip(name));
            layout->addWidget(button);
            connect(button, &QPushButton::clicked, panel.get(), [this, name] { command({name}); });
        }
    }
    if (!scene.variables.empty()) {
        auto lens = addLensControls(layout, scene, [this](const QJsonArray& args) {
            if (!followingLens) command(args);
        });
        auto* form = new QFormLayout;
        layout->addLayout(form);
        std::map<std::string, std::function<double()>> editors;
        for (const auto& [name, v] : scene.variables) {
            if (auto found = lens.find(name); found != lens.end()) {
                connect(found->second, &QDoubleSpinBox::valueChanged, panel.get(),
                        [this, name](double v) { values[name] = v; });
                editors[name] = [field = found->second] { return field->value(); };
                continue;
            }
            auto label = QString::fromStdString(name);
            if (!v.options.empty()) {
                auto* field = new QComboBox;
                for (const auto& option : v.options)
                    field->addItem(atom(option));
                field->setCurrentIndex(int(v.value));
                field->setProperty("commandName", label);
                form->addRow(label, field);
                editors[name] = [field] { return field->currentIndex(); };
            } else {
                auto* field = new QDoubleSpinBox;
                field->setDecimals(6);
                field->setRange(v.minimum, v.maximum);
                field->setValue(v.value);
                field->setSingleStep((v.maximum - v.minimum) / 100.);
                field->setProperty("commandName", label);
                form->addRow(label, field);
                editors[name] = [field] { return field->value(); };
            }
        }
        auto* apply = new QPushButton("Apply and restart scene");
        layout->addWidget(apply);
        connect(apply, &QPushButton::clicked, panel.get(), [this, editors] {
            Values next;
            for (const auto& [name, read] : editors)
                next[name] = read();
            QTimer::singleShot(0, panel.get(), [this, next] { preview(next); });
        });
    }
    for (const auto& b : scene.controls.buttons) {
        auto* button = new QPushButton(QString::fromStdString(b.label));
        if (b.op == "pause") {
            pauseBody = button;
            layout->insertWidget(1, button);
        } else
            layout->addWidget(button);
        QJsonArray args{QString::fromStdString(b.op)};
        if (!b.target.empty())
            args.append(QString::fromStdString(b.target));
        connect(button, &QPushButton::clicked, panel.get(), [this, args] { command(args); });
    }
    if (targets && !pauseBody) {
        pauseBody = new QPushButton(tr("Pause"));
        pauseBody->setProperty("automaticLabel", true);
        connect(pauseBody, &QPushButton::clicked, this, [this] { command({"pause"}); });
        layout->insertWidget(1, pauseBody);
    }
    auto* antialias = switchFor("antialias");
    antialias->setChecked(true);
    connect(antialias, &QCheckBox::toggled, this, [this](bool on) { command({"antialias",on}); });
    layout->addWidget(antialias);
    auto* figures = switchFor("stats");
    figures->setChecked(statsOnPicture);
    connect(figures, &QCheckBox::clicked, this, [this, figures](bool on) {
        if (!command({"stats", on})) figures->setChecked(!on);
    });
    layout->addWidget(figures);
    auto* shadows = switchFor("shadow-cache");
    shadows->setChecked(cachedShadows);
    connect(shadows, &QCheckBox::clicked, this, [this, shadows](bool on) {
        if (!command({"shadow-cache", on})) shadows->setChecked(!on);
    });
    layout->addWidget(shadows);
    auto* memory = switchFor("light-memory");
    connect(memory, &QCheckBox::clicked, this, [this, memory](bool on) {
        if (!command({"light-memory", on})) memory->setChecked(!on);
    });
    layout->addWidget(memory);
    if (scene.lights.haze() > 0) addExposureControls(layout);
    if (!scene.splats) {
        addLiveSplatControls(layout);
        updateLiveSplats(false, 1000000, 1); // a new scene starts traced
    }
    auto* walk = switchFor("walk");
    connect(walk, &QCheckBox::clicked, this, [this](bool on) {
        if (!command({"walk", on})) updateWalk(!on);
    });
    layout->addWidget(walk);
    if (walkAction) walkAction->setChecked(false); // a new scene starts on its path
    addOrbitControls(layout);
    auto* tree = new QTreeWidget;
    tree->setHeaderLabels({"Definition", "Arguments"});
    layout->addWidget(tree);
    tree->setMinimumHeight(160);
    tree->setColumnWidth(0, 145);
    for (const auto& form : scene.definitions)
        describe(tree->invisibleRootItem(), form);
    panel->resize(410, 620);
    panel->setEnabled(accepting);
    if (inspectorDock)
        inspectorDock->setWidget(panel.get());
    else
        panel->setVisible(visible);
}

void SceneSession::addCaptureControls(QVBoxLayout* layout, const Scene& scene) {
    auto* group = new QGroupBox(scene.splats ? tr("Gaussian capture") : tr("Viewpoints"));
    layout->addWidget(group);
    auto* form = new QVBoxLayout(group);
    if (!scene.viewpoints.empty()) {
        auto* row = new QHBoxLayout;
        form->addLayout(row);
        auto add = [&](QString name, QString label) {
            auto* button = new QPushButton(label);
            row->addWidget(button);
            connect(button, &QPushButton::clicked, group, [this, name] { command({"viewpoint", name}); });
        };
        add("home", commands::get("viewpoint").keys[0].key);
        for (const auto& [id, view] : scene.viewpoints) {
            if (row->count() == 3) {
                row = new QHBoxLayout;
                form->addLayout(row);
            }
            auto name = QString::fromStdString(id);
            add(name, name.left(1).toUpper() + name.mid(1) + " (" + QChar(view.key).toUpper() + ")");
        }
    }
    if (!scene.splats) return;
    const auto& set = *scene.splats;
    if (!set.count) {
        auto* missing = new QLabel(tr("Optional capture missing · %1").arg(
            QFileInfo(QString::fromStdString(set.path.string())).fileName()));
        missing->setWordWrap(true);
        form->addWidget(missing);
        return;
    }
    auto toggle = [&](const char* op) {
        auto* box = switchFor(op);
        form->addWidget(box);
        connect(box, &QCheckBox::clicked, group, [this, box, op](bool on) {
            if (!command({op, on})) box->setChecked(!on);
        });
    };
    if (set.surface || scene.physics.active()) {
        toggle("splat-geometry");
        auto* legend = new QLabel(set.surface ? tr("Teal · surface     Gold · active faces")
                                              : tr("Gold · active faces from splats"));
        form->addWidget(legend);
    }
    if (set.surface && scene.physics.active() && scene.physics.caustics)
        toggle("splat-caustics");
    if (scene.physics.active()) {
        contactInfo = new QLabel;
        contactInfo->setWordWrap(true);
        form->addWidget(contactInfo);
    }
}

// Swap the traced meshes for Gaussians placed on them, in any scene.
void SceneSession::addLiveSplatControls(QVBoxLayout* layout) {
    auto* box = switchFor("show-splats");
    connect(box, &QCheckBox::clicked, this, [this, box](bool on) {
        if (!command({"show-splats", on})) box->setChecked(!on);
    });
    layout->addWidget(box);
    auto* row = new QHBoxLayout;
    auto* count = new QComboBox;
    count->setObjectName("splat-count");
    for (const auto& [label, value] : {std::pair{tr("300k"), 300000}, {tr("1M"), 1000000}, {tr("3M"), 3000000}})
        count->addItem(label, value);
    count->setCurrentIndex(1);
    count->setToolTip(commands::tooltip("splat-count"));
    connect(count, &QComboBox::currentIndexChanged, this,
            [this, count] { if (!command({"splat-count", count->currentData().toInt()})) updateLiveSplats(splatsShown, splatCount, splatSize); });
    row->addWidget(new QLabel(commands::title("splat-count")));
    row->addWidget(count);
    auto* size = new QSlider(Qt::Horizontal);
    size->setObjectName("splat-size");
    const auto& sizes = commands::argument("splat-size", 0);
    size->setRange(qRound(sizes.least * 100), qRound(sizes.most * 100));
    size->setValue(100);
    size->setToolTip(commands::tooltip("splat-size"));
    connect(size, &QSlider::valueChanged, this, [this](int percent) {
        if (!command({"splat-size", percent / 100.})) updateLiveSplats(splatsShown, splatCount, splatSize);
    });
    row->addWidget(new QLabel(commands::title("splat-size")));
    row->addWidget(size);
    layout->addLayout(row);
}

void SceneSession::updateShadowCache(bool on) {
    cachedShadows = on;
    if (auto* box = panel ? panel->findChild<QCheckBox*>("shadow-cache") : nullptr) box->setChecked(on);
}

void SceneSession::updateLightMemory(bool on) {
    if (auto* box = panel ? panel->findChild<QCheckBox*>("light-memory") : nullptr) box->setChecked(on);
}

namespace {
struct SpotLabel : QLabel {
    std::function<void()> shown;
    void showEvent(QShowEvent* event) override {
        QLabel::showEvent(event);
        shown();
    }
};
} // namespace

// Where the camera is on a planet.
void SceneSession::addPlace(QVBoxLayout* layout) {
    auto* group = new QGroupBox(tr("Place on the planet"));
    layout->addWidget(group);
    auto* form = new QVBoxLayout(group);
    auto* label = new SpotLabel;
    label->shown = [this] { showSpot(); };
    spotInfo = label;
    spotInfo->setObjectName("spot");
    spotInfo->setTextInteractionFlags(Qt::TextSelectableByMouse);
    form->addWidget(spotInfo);
    auto* copy = new QPushButton(commands::title("copy-address"));
    copy->setToolTip(commands::tooltip("copy-address"));
    connect(copy, &QPushButton::clicked, group, [this] { command({"copy-address"}); });
    form->addWidget(copy);
}

// Every frame of a moving camera has another place. The label shows ten of them
// a second at most, the last one always, and none while nobody sees it.
void SceneSession::moved() {
    spotIsNew = true;
    showSpot();
}

void SceneSession::showSpot() {
    if (!spotRest) {
        spotRest = new QTimer(this);
        spotRest->setSingleShot(true);
        spotRest->setInterval(100);
        spotRest->callOnTimeout([this] { showSpot(); });
    }
    if (!spotInfo || !spotIsNew || !spotInfo->isVisible() || spotRest->isActive()) return;
    const auto now = spot ? spot() : std::nullopt;
    if (!now) return;
    spotIsNew = false;
    spotRest->start();
    const auto degrees = [](double v) { return QString::number(v, 'f', 5) + QString::fromUtf8("°"); };
    spotInfo->setText(tr("Latitude %1    Longitude %2\nHeight %3    %4")
                          .arg(degrees(now->latitude), degrees(now->longitude), QString::fromStdString(Spot::length(now->height)), QString::fromStdString(now->overGround())));
}

// How bright a landscape looks: by eyes that adapt, by hand, or both.
void SceneSession::addExposureControls(QVBoxLayout* layout) {
    auto* box = new QCheckBox(commands::title("exposure", 1));
    box->setObjectName("eye-adapts");
    box->setToolTip(commands::tooltip("exposure", 1));
    auto* stops = new QDoubleSpinBox;
    stops->setObjectName("exposure");
    const auto& most = commands::argument("exposure", 0);
    stops->setRange(most.least, most.most);
    stops->setSingleStep(.5);
    stops->setDecimals(1);
    stops->setKeyboardTracking(false); // not while somebody types
    stops->setToolTip(commands::tooltip("exposure", 0));
    const auto send = [this, box, stops] {
        if (!command({"exposure", stops->value(), box->isChecked()})) updateExposure(exposureStops, eyesAdapt);
    };
    connect(box, &QCheckBox::clicked, this, send);
    connect(stops, &QDoubleSpinBox::valueChanged, this, send);
    layout->addWidget(box);
    auto* row = new QHBoxLayout;
    row->addWidget(new QLabel(commands::title("exposure", 0)));
    row->addWidget(stops);
    layout->addLayout(row);
    updateExposure(exposureStops, eyesAdapt);
}

void SceneSession::updateExposure(float stops, bool adapts, std::optional<bool> centered) {
    exposureStops = stops, eyesAdapt = adapts, meterCentered = centered.value_or(meterCentered);
    if (!panel) return;
    if (auto* box = panel->findChild<QCheckBox*>("eye-adapts")) box->setChecked(adapts);
    if (auto* value = panel->findChild<QDoubleSpinBox*>("exposure")) {
        QSignalBlocker block(value);
        value->setValue(stops);
    }
}

void SceneSession::updateStats(bool shown) {
    statsOnPicture = shown;
    if (auto* box = panel ? panel->findChild<QCheckBox*>("stats") : nullptr) box->setChecked(shown);
}

// The controls follow the renderer, whoever sent the command.
void SceneSession::updateLiveSplats(bool on, int count, float size) {
    splatsShown = on;
    splatCount = count;
    splatSize = size;
    if (!panel) return;
    if (auto* box = panel->findChild<QCheckBox*>("show-splats")) box->setChecked(on);
    if (auto* choice = panel->findChild<QComboBox*>("splat-count")) {
        QSignalBlocker block(choice);
        if (choice->findData(count) < 0) choice->addItem(QString::number(count), count);
        choice->setCurrentIndex(choice->findData(count));
    }
    if (auto* slider = panel->findChild<QSlider*>("splat-size")) {
        QSignalBlocker block(slider);
        slider->setValue(qRound(size * 100));
    }
}

void SceneSession::updateSplatOverlay(bool geometry, bool caustics) {
    if (!panel) return;
    if (auto* box = panel->findChild<QCheckBox*>("splat-geometry")) box->setChecked(geometry);
    if (auto* box = panel->findChild<QCheckBox*>("splat-caustics")) box->setChecked(caustics);
}

void SceneSession::updateContacts(size_t tiles, size_t capacity, size_t faces, size_t evictions) {
    if (contactInfo)
        contactInfo->setText(tr("%1/%2 tiles · %3 faces · %4 evictions")
                                 .arg(tiles).arg(capacity).arg(faces).arg(evictions));
}

void SceneSession::addTargets(QVBoxLayout* layout, const PhysicsScene& physics) {
    auto* group = new QGroupBox(tr("Physics target"));
    layout->addWidget(group);
    auto* form = new QVBoxLayout(group);
    targets = new QComboBox;
    targets->setObjectName("physicsTargets");
    targets->setProperty("commandName", "Physics target");
    targets->addItem(tr("Pick a body in the viewer"));
    form->addWidget(targets);
    coordinates = new QLabel;
    form->addWidget(coordinates);
    connect(targets, &QComboBox::currentIndexChanged, group, [this](int i) { command({"select", i - 1}); });
    positionTarget = -1;
    auto addVector = [&](const char* op, double bound) {
        const auto label = commands::title(op);
        const bool place = !qstrcmp(op, "move");
        auto* axes = new QHBoxLayout;
        form->addLayout(axes);
        std::array<QDoubleSpinBox*, 3> fields{};
        for (int i = 0; i < 3; ++i) {
            auto* field = fields[i] = new QDoubleSpinBox;
            if (place)
                field->setRange(physics.lower(i), physics.upper(i));
            else
                field->setRange(-bound, bound);
            field->setSingleStep(.1);
            field->setPrefix(QString("XYZ").mid(i, 1) + " ");
            field->setAccessibleName(label + " " + QString("XYZ").mid(i, 1));
            axes->addWidget(field);
        }
        if (place)
            positionFields = fields;
        auto* button = new QPushButton(label);
        button->setToolTip(commands::tooltip(op));
        button->setEnabled(false);
        form->addWidget(button);
        connect(button, &QPushButton::clicked, group, [this, op, fields] {
            command({op, targets->currentIndex() - 1, fields[0]->value(), fields[1]->value(),
                     fields[2]->value()});
        });
        return button;
    };
    moveBody = addVector("move", 0);
    impulse = addVector("impulse", 50);
}

void SceneSession::updateBodies(const std::vector<PhysicsWorld::Instance>& bodies, int selected,
                                bool paused) {
    if (!targets)
        return;
    QSignalBlocker guard(targets);
    // Restart can replace a body at the same index, even within a single frame.
    while (targets->count() > int(bodies.size()) + 1)
        targets->removeItem(targets->count() - 1);
    for (int i = 0; i < int(bodies.size()); ++i) {
        const auto& b = bodies[i];
        auto label = QString("#%1   %2   ·   %3%4")
                         .arg(i)
                         .arg(QString::fromStdString(b.shape), QString::fromStdString(b.material),
                              b.fixed ? tr(" (fixed)") : QString());
        if (i + 1 == targets->count())
            targets->addItem(label);
        else if (targets->itemText(i + 1) != label)
            targets->setItemText(i + 1, label);
    }
    targets->setCurrentIndex(selected + 1);
    const bool active = selected >= 0 && selected < int(bodies.size());
    if (active && positionTarget != selected) {
        auto& t = bodies[selected].transform;
        positionFields[0]->setValue(t.px);
        positionFields[1]->setValue(t.py);
        positionFields[2]->setValue(t.pz);
    }
    positionTarget = selected;
    moveBody->setEnabled(active);
    impulse->setEnabled(active && !bodies[selected].fixed);
    if (pauseBody && pauseBody->property("automaticLabel").toBool())
        pauseBody->setText(paused ? tr("Resume") : tr("Pause"));
    QString info = tr("%1 bodies").arg(bodies.size());
    if (active) {
        auto& t = bodies[selected].transform;
        info = QString("X %1    Y %2    Z %3").arg(t.px, 0, 'f', 2).arg(t.py, 0, 'f', 2).arg(t.pz, 0, 'f', 2);
    }
    coordinates->setText(paused ? tr("Paused · ") + info : info);
}
