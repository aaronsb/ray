#include "scene_session.h"
#include "place.h"
#include <QCheckBox>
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
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSlider>
#include <QSocketNotifier>
#include <QStatusBar>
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
SceneSession::~SceneSession() {
    qApp->removeEventFilter(this);
}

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
        file = QString::fromStdString(parametric::SceneLoader::resolvePath(file.toStdString()));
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
    if (editor)
        refreshGraphs();
    return render(path, editor ? sources.front().document->toPlainText() : renderedSource, overrides, true);
}

bool SceneSession::render(const QString& file, const QString& source, const Values& overrides, bool drafts) {
    auto scene = std::make_unique<Scene>();
    scene->overrides = overrides;
    if (drafts)
        addDrafts(*scene);
    const auto base = file.isEmpty() ? QDir::currentPath() : QFileInfo(file).absolutePath();
    std::string reason;
    if (!SceneLoader::loadString(source.toStdString(), *scene, (base + "/").toStdString(), &reason))
        return error(tr("Scene error — %1").arg(QString::fromStdString(reason)));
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
    showInspector(info);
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

bool SceneSession::eventFilter(QObject*, QEvent* event) {
    if (event->type() != QEvent::KeyPress || QApplication::activeModalWidget())
        return false;
    auto* key = static_cast<QKeyEvent*>(event);
    // Workspace actions own their shortcuts. A standalone viewer has no menu bar.
    if (!direct)
        return false;
    const auto shortcut = QKeySequence(key->keyCombination());
    if (key->matches(QKeySequence::Open))
        QTimer::singleShot(0, this, [this] { browse(0); });
    else if (shortcut == QKeySequence("Ctrl+P"))
        QTimer::singleShot(0, this, [this] { browse(2); });
    else if (shortcut == QKeySequence("Ctrl+R"))
        QTimer::singleShot(0, this, [this] { open(path); });
    else if (shortcut == QKeySequence("Ctrl+PgUp") || shortcut == QKeySequence("Ctrl+PgDown")) {
        int step = key->key() == Qt::Key_PageUp ? -1 : 1;
        QTimer::singleShot(0, this, [this, step] { browse(step); });
    } else if (shortcut == QKeySequence("Ctrl+D") && panel)
        panel->setVisible(!panel->isVisible());
    else if (shortcut == QKeySequence("Ctrl+Shift+P"))
        command({"screenshot"});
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
    if (op == "call" || op == "spawn" || op == "emit" || op == "repeat") {
        if (args.size() != 2 || !args[1].isString())
            return false;
    } else if (op == "pause-tracks" || op == "restart-tracks" || op == "screenshot" || op == "clear" || op == "pause" || op == "restart" || op == "reset") {
        if (args.size() != 1)
            return false;
    } else if (op == "save-image" || op == "export-ply") {
        if (args.size() == 4 && op == "export-ply") {
            if (args[2].toInt() < 2 || args[2].toInt() > 64 ||
                args[3].toInt() < 1 || args[3].toInt() > 4096) return false;
        } else if (args.size() != 2) return false;
        if (!args[1].toString().endsWith(op == "save-image" ? ".png" : ".ply", Qt::CaseInsensitive))
            return false;
    } else if (op == "cancel-export") {
        if (args.size() != 1) return false;
    } else if (op == "viewpoint") {
        if (args.size() != 2 || args[1].toString().isEmpty()) return false;
    } else if (op == "seek-tracks") {
        if (args.size() != 2 || !(args[1].toDouble(-1) >= 0 && args[1].toDouble() < 1e9)) return false;
    } else if (op == "splat-count") {
        if (args.size() != 2 || args[1].toInt() < 1000 || args[1].toInt() > 4000000) return false;
    } else if (op == "level-pixels") {
        if (args.size() < 3 || args.size() > 6 || args[1].toDouble() < 0 || !(args[2].toDouble() > 0)) return false;
        if (args.size() == 6 && !(args[5].toDouble() > 0 && args[5].toDouble() <= 1)) return false;
    } else if (op == "goto") {
        if (args.size() != 2 || !args[1].isString() || !Place::read(args[1].toString().toStdString())) return false;
    } else if (op == "exposure") {
        if (args.size() < 2 || args.size() > 3 || !args[1].isDouble() || !(std::abs(args[1].toDouble()) <= 10) || (args.size() == 3 && !args[2].isBool())) return false;
    } else if (op == "splat-size") {
        if (args.size() != 2 || !(args[1].toDouble() >= .05 && args[1].toDouble() <= 1)) return false;
    } else if (op == "walk" || op == "splat-geometry" || op == "splat-caustics" || op == "show-splats" || op == "light-memory" || op == "shadow-cache" || op == "splat-levels") {
        if (args.size() != 2 || !args[1].isBool()) return false;
    } else if (op == "fly") {
        if (args.size() != 1) return false;
    } else if (op == "stride") {
        if (args.size() != 5 || !args[4].isBool()) return false;
        for (int i = 1; i < 4; ++i)
            if (!args[i].isDouble() || std::abs(args[i].toDouble()) > 1) return false;
    } else if (op == "antialias") {
        if (args.size() != 2 || !args[1].isBool() || !dispatch || !dispatch(args)) return false;
        if (auto* box = panel->findChild<QCheckBox*>("antialias")) {
            QSignalBlocker block(box);
            box->setChecked(args[1].toBool());
        }
        return true;
    } else if (op == "orbit" || op == "distance" || op == "turn") {
        if (args.size() != 2 || !args[1].isDouble())
            return false;
        const double value = args[1].toDouble();
        if (!std::isfinite(value) || (op == "orbit" || op == "turn" ? std::abs(value) > 360 : value < .001 || value > 1e6))
            return false;
    } else if (op == "select") {
        if (args.size() != 2 || args[1].toInt(-2) < -1)
            return false;
    } else if (op == "move" || op == "impulse" || op == "target") {
        if (op != "target" && (args.size() != 5 || args[1].toInt(-1) < 0))
            return false;
        if (op == "target" && args.size() != 4)
            return false;
        for (int i = args.size() - 3; i < args.size(); i++)
            if (!args[i].isDouble() || std::abs(args[i].toDouble()) > 1e8) // a planet from far away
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
    orbitSpeed = field(tr("Orbit speed"), -360, 360, 1);
    orbitSpeed->setDecimals(2);
    orbitSpeed->setValue(20);
    orbitSpeed->setSuffix(tr(" °/s"));
    orbitSpeed->setToolTip(tr("Negative speed reverses direction. Zero stops the orbit."));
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
    orbitDistance = field(tr("Orbit distance"), .001, 1e6, .1);
    form->addRow(tr("Distance"), orbitDistance);
    connect(orbitDistance, &QDoubleSpinBox::valueChanged, group, [this](double value) {
        command({"distance", value});
    });
    auto* row = new QHBoxLayout;
    for (int i = 0; i < 3; ++i) {
        const auto axis = QString("XYZ").mid(i, 1);
        auto* box = orbitTarget[i] = field(tr("Orbit target %1").arg(axis), -1e6, 1e6, .1);
        box->setPrefix(axis + " ");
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
    contactInfo = nullptr;
    if (scene.splats || !scene.viewpoints.empty()) addCaptureControls(layout, scene);
    targets = nullptr;
    pauseBody = nullptr;
    if (scene.physics.active())
        addTargets(layout, scene.physics);
    if (!scene.animated.empty()) {
        auto* pause = new QPushButton(tr("Pause / resume tracks"));
        auto* restart = new QPushButton(tr("Restart tracks"));
        layout->addWidget(pause);
        layout->addWidget(restart);
        connect(pause, &QPushButton::clicked, panel.get(), [this] { command({"pause-tracks"}); });
        connect(restart, &QPushButton::clicked, panel.get(), [this] { command({"restart-tracks"}); });
    }
    if (!scene.variables.empty()) {
        auto lens = addLensControls(layout, scene, [this](const QJsonArray& args) {
            if (accepting && dispatch)
                dispatch(args);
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
    auto* antialias = new QCheckBox(tr("Antialias when settled"));
    antialias->setObjectName("antialias");
    antialias->setChecked(true);
    antialias->setToolTip(tr("Refine high-contrast edges and divergent glass paths while the pinhole camera and scene are still."));
    connect(antialias, &QCheckBox::toggled, this, [this](bool on) { command({"antialias",on}); });
    layout->addWidget(antialias);
    auto* shadows = new QCheckBox(tr("Share shadows between pixels (F4)"));
    shadows->setObjectName("shadow-cache");
    shadows->setChecked(cachedShadows);
    shadows->setToolTip(tr("Test each lamp from small pieces of surface and trace only near shadow edges. "
                           "Untick to trace every lamp for every pixel. Exports always do."));
    connect(shadows, &QCheckBox::clicked, this, [this, shadows](bool on) {
        if (!command({"shadow-cache", on})) shadows->setChecked(!on);
    });
    layout->addWidget(shadows);
    auto* memory = new QCheckBox(tr("Remember light by lamp place (F5)"));
    memory->setObjectName("light-memory");
    memory->setToolTip(tr("Keep the bounce light a lamp causes from each place it has been, and blend it as lamps move. "
                          "Needs glowing spheres and no physics."));
    connect(memory, &QCheckBox::clicked, this, [this, memory](bool on) {
        if (!command({"light-memory", on})) memory->setChecked(!on);
    });
    layout->addWidget(memory);
    if (scene.lights.haze() > 0) addExposureControls(layout);
    if (!scene.splats) {
        addLiveSplatControls(layout);
        updateLiveSplats(false, 1000000, 1); // a new scene starts traced
    }
    auto* walk = new QCheckBox(tr("Walk through the scene (F7)"));
    walk->setObjectName("walk");
    walk->setToolTip(tr("W, A, S and D walk, the mouse looks around, Space jumps and Shift runs. "
                        "Lamps and other tracks keep moving. F7 or Esc returns to the camera path."));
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
        add("home", tr("Home"));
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
    auto toggle = [&](QString op, QString label) {
        auto* box = new QCheckBox(label);
        box->setObjectName(op);
        form->addWidget(box);
        connect(box, &QCheckBox::clicked, group, [this, box, op](bool on) {
            if (!command({op, on})) box->setChecked(!on);
        });
    };
    if (set.surface || scene.physics.active()) {
        toggle("splat-geometry", tr("Show collision geometry (G)"));
        auto* legend = new QLabel(set.surface ? tr("Teal · surface     Gold · active faces")
                                              : tr("Gold · active faces from splats"));
        form->addWidget(legend);
    }
    if (set.surface && scene.physics.active() && scene.physics.caustics)
        toggle("splat-caustics", tr("Show added caustics (V)"));
    if (scene.physics.active()) {
        contactInfo = new QLabel;
        contactInfo->setWordWrap(true);
        form->addWidget(contactInfo);
    }
}

// Swap the traced meshes for Gaussians placed on them, in any scene.
void SceneSession::addLiveSplatControls(QVBoxLayout* layout) {
    auto* box = new QCheckBox(tr("Show meshes as splats (F6)"));
    box->setObjectName("show-splats");
    box->setToolTip(tr("Place a million Gaussians on the matte meshes and light them every frame. "
                       "Glass, metal, lamps and simple shapes stay traced. Placing them takes a few seconds."));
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
    count->setToolTip(tr("More splats show finer pictures and take longer to place, light and draw."));
    connect(count, &QComboBox::currentIndexChanged, this,
            [this, count] { if (!command({"splat-count", count->currentData().toInt()})) updateLiveSplats(splatsShown, splatCount, splatSize); });
    row->addWidget(new QLabel(tr("Splats")));
    row->addWidget(count);
    auto* size = new QSlider(Qt::Horizontal);
    size->setObjectName("splat-size");
    size->setRange(5, 100);
    size->setValue(100);
    size->setToolTip(tr("Shrink the splats to see each one."));
    connect(size, &QSlider::valueChanged, this, [this](int percent) {
        if (!command({"splat-size", percent / 100.})) updateLiveSplats(splatsShown, splatCount, splatSize);
    });
    row->addWidget(new QLabel(tr("Size")));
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

// How bright a landscape looks: by eyes that adapt, by hand, or both.
void SceneSession::addExposureControls(QVBoxLayout* layout) {
    auto* box = new QCheckBox(tr("Eyes adapt to the light (F10)"));
    box->setObjectName("eye-adapts");
    box->setToolTip(tr("Open up under trees and at night, and close in the glare of noon. "
                       "Without it the exposure stays at ordinary daylight."));
    auto* stops = new QDoubleSpinBox;
    stops->setObjectName("exposure");
    stops->setRange(-10, 10);
    stops->setSingleStep(.5);
    stops->setDecimals(1);
    stops->setKeyboardTracking(false); // not while somebody types
    stops->setToolTip(tr("Darker or brighter by hand. Each stop halves or doubles the light. Keys [ and ]."));
    const auto send = [this, box, stops] {
        if (!command({"exposure", stops->value(), box->isChecked()})) updateExposure(exposureStops, eyesAdapt);
    };
    connect(box, &QCheckBox::clicked, this, send);
    connect(stops, &QDoubleSpinBox::valueChanged, this, send);
    layout->addWidget(box);
    auto* row = new QHBoxLayout;
    row->addWidget(new QLabel(tr("Exposure in stops")));
    row->addWidget(stops);
    layout->addLayout(row);
    updateExposure(exposureStops, eyesAdapt);
}

void SceneSession::updateExposure(float stops, bool adapts) {
    exposureStops = stops, eyesAdapt = adapts;
    if (!panel) return;
    if (auto* box = panel->findChild<QCheckBox*>("eye-adapts")) box->setChecked(adapts);
    if (auto* value = panel->findChild<QDoubleSpinBox*>("exposure")) {
        QSignalBlocker block(value);
        value->setValue(stops);
    }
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
    auto addVector = [&](const QString& label, const QString& op, double bound) {
        auto* axes = new QHBoxLayout;
        form->addLayout(axes);
        std::array<QDoubleSpinBox*, 3> fields{};
        for (int i = 0; i < 3; ++i) {
            auto* field = fields[i] = new QDoubleSpinBox;
            if (op == "move")
                field->setRange(physics.lower(i), physics.upper(i));
            else
                field->setRange(-bound, bound);
            field->setSingleStep(.1);
            field->setPrefix(QString("XYZ").mid(i, 1) + " ");
            field->setAccessibleName(label + " " + QString("XYZ").mid(i, 1));
            axes->addWidget(field);
        }
        if (op == "move")
            positionFields = fields;
        auto* button = new QPushButton(label);
        button->setEnabled(false);
        form->addWidget(button);
        connect(button, &QPushButton::clicked, group, [this, op, fields] {
            command({op, targets->currentIndex() - 1, fields[0]->value(), fields[1]->value(),
                     fields[2]->value()});
        });
        return button;
    };
    moveBody = addVector(tr("Set position"), "move", 0);
    impulse = addVector(tr("Apply impulse"), "impulse", 50);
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
