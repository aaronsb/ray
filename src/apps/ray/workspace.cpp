#include "scene_editor.h"
#include "panel_dock.h"
#include "scene_session.h"
#include <QApplication>
#include <QCloseEvent>
#include <QDir>
#include <QDockWidget>
#include <QFileDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QProgressDialog>
#include <QSpinBox>
#include <QInputDialog>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenuBar>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QSaveFile>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSplitter>
#include <QStatusBar>
#include <QTabBar>
#include <QTextBlock>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

// The key of a menu entry. Esc quits only from the viewer.
static QKeySequence keyOf(const char* name) {
    const auto keys = commands::shortcuts(name);
    return !qstrcmp(name, "quit") ? keys.last() : keys.first();
}

void SceneSession::buildWorkspace() {
    resize(1440, 900);
    auto* split = new QSplitter(Qt::Horizontal, this);
    split->setChildrenCollapsible(false);
    split->setHandleWidth(5);
    setCentralWidget(split);
    auto* viewport = new QWidget(split);
    viewport->setMinimumWidth(280);
    viewer = new QVBoxLayout(viewport);
    viewer->setContentsMargins(0, 0, 0, 0);
    sourcePane = new QWidget(split);
    auto* sourceLayout = new QVBoxLayout(sourcePane);
    sourceLayout->setContentsMargins(0, 0, 0, 0);
    sourceLayout->setSpacing(0);
    auto* header = new QHBoxLayout;
    header->setContentsMargins(12, 6, 8, 6);
    header->addWidget(new QLabel(tr("Scene source")));
    header->addStretch();
    auto* run = new QPushButton(tr("Preview  Ctrl+B"));
    run->setObjectName("preview");
    header->addWidget(run);
    sourceLayout->addLayout(header);
    tabs = new QTabBar;
    tabs->setObjectName("sourceTabs");
    tabs->setExpanding(false);
    tabs->setTabsClosable(true);
    sourceLayout->addWidget(tabs);
    editor = new SceneEditor(sourcePane);
    sourceLayout->addWidget(editor);
    sources.push_back({{}, editor->document()});
    tabs->addTab(tr("Untitled.scene"));
    tabs->setTabButton(0, QTabBar::RightSide, nullptr);
    tabs->setTabButton(0, QTabBar::LeftSide, nullptr);
    connect(tabs, &QTabBar::currentChanged, this, [this](int index) {
        if (index < 0 || activeSource == index)
            return;
        sources[activeSource].cursor = editor->textCursor().position();
        activeSource = index;
        auto& tab = sources[index];
        editor->setDocument(tab.document);
        QTextCursor cursor(tab.document);
        cursor.setPosition(std::min(tab.cursor, tab.document->characterCount() - 1));
        editor->setTextCursor(cursor);
        updateTitle();
    });
    connect(tabs, &QTabBar::tabCloseRequested, this, [this](int i) {
        if (i <= 0 || !confirmSource(i))
            return;
        tabs->setCurrentIndex(0);
        QSignalBlocker guard(tabs);
        sources[i].document->deleteLater();
        sources.erase(sources.begin() + i);
        tabs->removeTab(i);
        updateTitle();
        refreshGraphs();
    });
    diagnostics = new QLabel;
    diagnostics->setObjectName("diagnostics");
    diagnostics->setTextFormat(Qt::PlainText);
    diagnostics->setTextInteractionFlags(Qt::TextSelectableByMouse);
    diagnostics->setWordWrap(true);
    diagnostics->setStyleSheet("background:#542d28; color:#ffded6; padding:10px");
    diagnostics->hide();
    sourceLayout->addWidget(diagnostics);
    split->setSizes({900, 540});
    split->setStretchFactor(0, 1);
    split->setStretchFactor(1, 1);

    frameInfo = new QLabel;
    statusBar()->addPermanentWidget(frameInfo);
    position = new QLabel;
    statusBar()->addPermanentWidget(position);
    connect(editor, &QPlainTextEdit::cursorPositionChanged, this, [this] {
        const auto c = editor->textCursor();
        position->setText(tr("Line %1   Col %2").arg(c.blockNumber() + 1).arg(c.positionInBlock() + 1));
    });
    connect(editor, &QPlainTextEdit::modificationChanged, this, [this] { updateTitle(); });
    connect(editor, &QPlainTextEdit::textChanged, this, [this] {
        diagnostics->hide();
        statusBar()->showMessage(tr("Edited   ·   Ctrl+B to preview"));
    });
    connect(run, &QPushButton::clicked, this, [this] { preview(); });

    auto* files = new QDockWidget(tr("Explorer"), this);
    files->setObjectName("projectDock");
    auto* sidebar = new QWidget;
    auto* sections = new QVBoxLayout(sidebar);
    sections->setContentsMargins(0, 0, 0, 0);
    sections->setSpacing(1);
    auto section = [&](QString title, QString id, QTreeWidget*& tree) {
        auto* header = new QToolButton;
        header->setObjectName(id + "Toggle");
        header->setText(title);
        header->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        header->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        header->setCheckable(true);
        sections->addWidget(header);
        tree = new QTreeWidget;
        tree->setObjectName(id + "Tree");
        tree->setHeaderHidden(true);
        tree->setMinimumWidth(210);
        tree->setMinimumHeight(48);
        tree->setIndentation(14);
        tree->setUniformRowHeights(true);
        tree->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        sections->addWidget(tree, 1);
        connect(header, &QToolButton::toggled, tree, [header, tree](bool expanded) {
            header->setArrowType(expanded ? Qt::DownArrow : Qt::RightArrow);
            tree->setVisible(expanded);
        });
        header->setChecked(true);
        return header;
    };
    auto* projectHeader = section(tr("Project"), "project", project);
    section(tr("Scene"), "sceneFiles", sceneFiles);
    section(tr("Relationships"), "relationships", relationships);
    sceneFiles->setExpandsOnDoubleClick(false);
    relationships->setExpandsOnDoubleClick(false);
    sections->addStretch(0);
    files->setWidget(sidebar);
    graphTimer = new QTimer(this);
    graphTimer->setSingleShot(true);
    connect(editor, &QPlainTextEdit::textChanged, this, [this] { graphTimer->start(250); });
    connect(graphTimer, &QTimer::timeout, this, &SceneSession::refreshGraphs);
    addDockWidget(Qt::LeftDockWidgetArea, files);
    auto* source = new QAction(tr("Scene source"), this);
    auto activate = [this, source](QTreeWidgetItem* item) {
        const auto target = item->data(0, Qt::UserRole + 1);
        if (target.isValid()) {
            auto* tree = item->treeWidget();
            for (QTreeWidgetItemIterator it(tree); *it; ++it) {
                if ((*it)->data(0, Qt::UserRole + 2) == target) {
                    tree->setCurrentItem(*it);
                    tree->scrollToItem(*it);
                    item = *it;
                    break;
                }
            }
        }
        auto file = item->data(0, Qt::UserRole).toString();
        if (file.isEmpty())
            return;
        if (item->treeWidget() == project) {
            if (file != QFileInfo(path).absoluteFilePath())
                QTimer::singleShot(0, this, [this, file] { open(file); });
            return;
        }
        source->setChecked(true);
        followSource(file, item->data(0, Qt::UserRole + 3).toInt());
    };
    for (auto* tree : {project, sceneFiles, relationships})
        connect(tree, &QTreeWidget::itemActivated, this, activate);
    auto* file = menuBar()->addMenu(tr("&File"));
    file->addAction(tr("&New scene"), keyOf("new"), this, [this] { open({}); });
    file->addAction(tr("&Open…"), keyOf("open"), this, [this] { browse(0); });
    file->addAction(tr("Open folder…"), keyOf("open-folder"), this, [this, files, projectHeader] {
        auto directory = QFileDialog::getExistingDirectory(this, tr("Open folder"), projectRoot);
        if (!directory.isEmpty()) {
            projectRoot = directory;
            refreshProject();
            files->show();
            projectHeader->setChecked(true);
        }
    });
    file->addAction(tr("Reload from disk"), keyOf("reload"), this, [this] { open(path); });
    file->addSeparator();
    file->addAction(tr("&Save"), keyOf("save"), this, [this] { save(); });
    file->addAction(tr("Save &as…"), keyOf("save-as"), this, [this] { save(true); });
    file->addSeparator();
    file->addAction(tr("&Quit"), keyOf("quit"), this, &QWidget::close);

    auto* edit = menuBar()->addMenu(tr("&Edit"));
    edit->addAction(tr("Undo"), QKeySequence::Undo, editor, &QPlainTextEdit::undo);
    edit->addAction(tr("Redo"), QKeySequence::Redo, editor, &QPlainTextEdit::redo);
    edit->addSeparator();
    edit->addAction(tr("Cut"), QKeySequence::Cut, editor, &QPlainTextEdit::cut);
    edit->addAction(tr("Copy"), QKeySequence::Copy, editor, &QPlainTextEdit::copy);
    edit->addAction(tr("Paste"), QKeySequence::Paste, editor, &QPlainTextEdit::paste);
    edit->addAction(tr("Select all"), QKeySequence::SelectAll, editor, &QPlainTextEdit::selectAll);
    edit->addAction(tr("Find…"), keyOf("find"), this, [this] {
        const auto text = QInputDialog::getText(this, tr("Find in scene"), tr("Text"), QLineEdit::Normal,
                                                editor->textCursor().selectedText());
        if (text.isEmpty())
            return;
        const auto saved = editor->textCursor();
        if (!editor->find(text)) {
            editor->moveCursor(QTextCursor::Start);
            if (!editor->find(text)) {
                editor->setTextCursor(saved);
                statusBar()->showMessage(tr("Text not found"), 3000);
            }
        }
        editor->setFocus();
    });

    auto* view = menuBar()->addMenu(tr("&View"));
    auto* navigate = menuBar()->addMenu(tr("&Go"));
    navigate->addAction(tr("Quick open…"), keyOf("quick-open"), this, [this] {
        showCommands();
        commandLine->setText("@");
    });
    navigate->addAction(tr("Go to line…"), keyOf("go-to-line"), this, [this] {
        bool ok;
        int row =
            QInputDialog::getInt(this, tr("Go to line"), tr("Line number"),
                                 editor->textCursor().blockNumber() + 1, 1, editor->blockCount(), 1, &ok);
        if (ok) {
            editor->setTextCursor(QTextCursor(editor->document()->findBlockByNumber(row - 1)));
            editor->centerCursor();
            editor->setFocus();
        }
    });
    navigate->addAction(tr("Previous file"), keyOf("previous"), this, [this] { browse(-1); });
    navigate->addAction(tr("Next file"), keyOf("next"), this, [this] { browse(1); });
    auto* scene = menuBar()->addMenu(tr("R&un"));
    scene->addAction(tr("Check scene"), keyOf("check"), this, &SceneSession::lintSource);
    auto* apply = scene->addAction(tr("Preview edits"), this, [this] { preview(); });
    apply->setShortcut(keyOf("preview"));
    auto* renderMenu = menuBar()->addMenu(tr("Re&nder"));
    renderMenu->addAction(tr("Save image…"), this, [this] { saveRender(false); });
    renderMenu->addAction(tr("Export Gaussian PLY…"), this, [this] { saveRender(true); });
    renderMenu->addAction(tr("Export Gaussian sweep…"), this, [this] { saveRender(true, true); });
    renderMenu->addAction(tr("Quick screenshot"), keyOf("screenshot"), this,
                          [this] { command({"screenshot"}); });
    auto* palette = edit->addAction(tr("Command palette…"), this, &SceneSession::showCommands);
    palette->setObjectName("commandPalette");
    palette->setShortcuts(commands::shortcuts("command-line"));
    files->toggleViewAction()->setShortcut(keyOf("explorer"));
    view->addAction(files->toggleViewAction());
    view->addAction(source);
    source->setCheckable(true);
    source->setChecked(true);
    source->setShortcut(keyOf("source"));
    connect(source, &QAction::toggled, sourcePane, &QWidget::setVisible);
    inspectorDock = new QDockWidget(tr("Developer controls"), this);
    inspectorDock->setObjectName("developerDock");
    addDockWidget(Qt::RightDockWidgetArea, inspectorDock);
    inspectorDock->setVisible(inspect);
    auto* action = inspectorDock->toggleViewAction();
    action->setShortcut(keyOf("controls"));
    view->addAction(action);
    addPanels(this, view, [this] { return address ? address() : QString(); });
    walkAction = view->addAction(commands::get("walk").label);
    walkAction->setObjectName("walkAction");
    walkAction->setCheckable(true);
    walkAction->setShortcut(keyOf("walk"));
    walkAction->setAutoRepeat(false);
    connect(walkAction, &QAction::triggered, this, [this](bool on) {
        if (!command({"walk", on})) updateWalk(!on);
    });
    auto* full = view->addAction(tr("Toggle full screen"), this,
                                 [this] { isFullScreen() ? showNormal() : showFullScreen(); });
    full->setShortcuts(commands::shortcuts("full-screen"));
    setupCommands();
    updateTitle();
}

void SceneSession::saveRender(bool splats, bool sweep) {
    int views = 1, frames = 1;
    if (sweep) {
        QDialog options(this);
        options.setWindowTitle(tr("Gaussian sweep"));
        auto* form = new QFormLayout(&options);
        form->addRow(new QLabel(tr("Orbit the current target and hold the scene still.\n"
                                   "More frames per view give lighting time to settle.")));
        auto* count = new QSpinBox;
        count->setRange(2, 64);
        count->setValue(24);
        form->addRow(tr("Views"), count);
        auto* wait = new QSpinBox;
        wait->setRange(1, 4096);
        wait->setValue(64);
        form->addRow(tr("Frames per view"), wait);
        auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
        connect(buttons, &QDialogButtonBox::accepted, &options, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, &options, &QDialog::reject);
        form->addRow(buttons);
        if (!options.exec()) return;
        views = count->value();
        frames = wait->value();
    }
    const QString extension = splats ? "ply" : "png";
    QString base = QFileInfo(path).completeBaseName();
    if (base.isEmpty()) base = "ray";
    QFileDialog dialog(this, sweep ? tr("Export Gaussian sweep") :
                       splats ? tr("Export current view as Gaussian PLY") : tr("Save image"),
                       base + (sweep ? "-sweep." : "-view.") + extension,
                       splats ? tr("Gaussian splats (*.ply)") : tr("PNG image (*.png)"));
    dialog.setAcceptMode(QFileDialog::AcceptSave);
    dialog.setDefaultSuffix(extension);
    if (!dialog.exec()) return;
    const QString output = dialog.selectedFiles().first();
    QJsonArray args{splats ? "export-ply" : "save-image", output};
    if (sweep) {
        args.append(views);
        args.append(frames);
    }
    if (!command(args)) {
        exportFinished(output, false);
    } else if (sweep) {
        exportDialog = new QProgressDialog(tr("Preparing first view…"), tr("Cancel"), 0, views, this);
        exportDialog->setWindowTitle(tr("Gaussian sweep"));
        exportDialog->setWindowModality(Qt::WindowModal);
        connect(exportDialog, &QProgressDialog::canceled, this, [this] {
            command({"cancel-export"});
            exportDialog->deleteLater();
            exportDialog = nullptr;
        });
        exportDialog->setValue(0);
        exportDialog->show();
    }
}

void SceneSession::exportProgress(int view, int views) {
    if (!exportDialog) return;
    exportDialog->setLabelText(tr("Settling view %1 of %2").arg(view+1).arg(views));
    exportDialog->setValue(view);
}

void SceneSession::exportFinished(const QString& file, bool ok) {
    if (exportDialog) {
        exportDialog->hide();
        exportDialog->deleteLater();
        exportDialog = nullptr;
    }
    if (ok) {
        statusBar()->showMessage(tr("Saved %1").arg(file), 8000);
    } else {
        QMessageBox::warning(this, tr("Render export"),
            tr("Could not save %1. Choose a writable file with the correct extension, distinct from the source PLY.").arg(file));
    }
}

void SceneSession::reportFrame(const QString& title) {
    if (frameInfo)
        frameInfo->setText(title.section(" — ", -1));
}

void SceneSession::resetSources(const QString& text) {
    tabs->setCurrentIndex(0);
    QSignalBlocker guard(tabs);
    while (sources.size() > 1) {
        sources.back().document->deleteLater();
        sources.pop_back();
        tabs->removeTab(tabs->count() - 1);
    }
    sources.front().file = path;
    editor->setPlainText(text);
    updateTitle();
}

void SceneSession::followSource(const QString& file, int line) {
    int index = 0;
    if (file != sceneFiles->topLevelItem(0)->data(0, Qt::UserRole).toString()) {
        index = 1;
        while (index < int(sources.size()) && sources[index].file != file)
            ++index;
        if (index == int(sources.size())) {
            QFile input(file);
            if (!QFileInfo(file).isFile() || !input.open(QIODevice::ReadOnly)) {
                error(tr("Cannot read %1").arg(file));
                return;
            }
            auto* document = SceneEditor::createSourceDocument(sourcePane);
            document->setPlainText(QString::fromUtf8(input.readAll()));
            document->setModified(false);
            sources.push_back({file, document});
            tabs->addTab(QFileInfo(file).fileName());
        }
    }
    tabs->setCurrentIndex(index);
    const auto block = editor->document()->findBlockByNumber(line);
    if (block.isValid())
        editor->setTextCursor(QTextCursor(block));
    editor->centerCursor();
    editor->setFocus();
}

void SceneSession::addDrafts(Scene& scene) const {
    for (size_t i = 1; i < sources.size(); ++i)
        scene.includeSources[sources[i].file.toStdString()] =
            sources[i].document->toPlainText().toStdString();
}

void SceneSession::updateTitle() {
    for (int i = 0; i < int(sources.size()); ++i) {
        const auto& tab = sources[i];
        const auto label = tab.file.isEmpty() ? tr("Untitled.scene") : QFileInfo(tab.file).fileName();
        tabs->setTabText(i, label + (tab.document->isModified() ? "*" : ""));
        tabs->setTabToolTip(i, tab.file);
        if (i == activeSource) {
            setWindowModified(tab.document->isModified());
            setWindowTitle(label + "[*] — Ray's Bouncy Castle");
        }
    }
}

bool SceneSession::error(const QString& message) {
    refused = message;
    qWarning().noquote() << message;
    if (guest) {
        untitledSource = shownSource, untitledFolder = shownFolder;
        if (told) told(message); // it may come long after the call, once shaders were ready
    }
    if (diagnostics) {
        diagnostics->setText(message);
        diagnostics->show();
        statusBar()->showMessage(message);
    }
    return false;
}

bool SceneSession::save(bool saveAs) {
    auto& tab = sources[activeSource];
    QString file = tab.file;
    if (saveAs || file.isEmpty()) {
        file = QFileDialog::getSaveFileName(this, tr("Save source"), file, tr("Ray sources (*.scene *.inc)"));
        if (file.isEmpty())
            return false;
        if (QFileInfo(file).suffix().isEmpty())
            file += activeSource ? ".inc" : ".scene";
    }
    for (const auto& other : sources)
        if (&other != &tab && QFileInfo(other.file) == QFileInfo(file))
            return error(tr("That file is open in another tab."));
    QSaveFile output(file);
    const auto bytes = editor->toPlainText().toUtf8();
    if (!output.open(QIODevice::WriteOnly) || output.write(bytes) != bytes.size() || !output.commit())
        return error(output.errorString());
    if (!activeSource)
        path = file;
    tab.file = activeSource ? QFileInfo(file).canonicalFilePath() : file;
    refreshProject();
    refreshGraphs();
    editor->document()->setModified(false);
    updateTitle();
    statusBar()->showMessage(tr("Saved %1").arg(file), 4000);
    return true;
}

bool SceneSession::confirmSource(int index) {
    if (!sources[index].document->isModified())
        return true;
    tabs->setCurrentIndex(index);
    const auto& file = sources[index].file;
    const auto choice = QMessageBox::question(
        this, tr("Unsaved source"),
        tr("Save your changes to %1?").arg(file.isEmpty() ? tr("Untitled.scene") : file),
        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
    return choice == QMessageBox::Discard || (choice == QMessageBox::Save && save());
}

bool SceneSession::confirmDiscard() {
    for (int i = 0; i < int(sources.size()); ++i)
        if (!confirmSource(i))
            return false;
    return true;
}

void SceneSession::closeEvent(QCloseEvent* event) {
    if (confirmDiscard())
        event->accept();
    else
        event->ignore();
}

void SceneSession::refreshProject() {
    if (!project)
        return;
    if (projectRoot.isEmpty())
        projectRoot = QStringLiteral(RAY_SCENE_DIR);
    project->clear();
    auto addFiles = [this](QTreeWidgetItem* parent, const QDir& dir) {
        for (const auto& name : dir.entryList({"*.scene", "*.inc"}, QDir::Files, QDir::Name)) {
            auto* row = new QTreeWidgetItem(parent, {name});
            auto absolute = dir.absoluteFilePath(name);
            row->setData(0, Qt::UserRole, absolute);
            row->setToolTip(0, absolute);
            if (absolute == QFileInfo(path).absoluteFilePath())
                project->setCurrentItem(row);
        }
    };
    const QDir root(projectRoot);
    auto* folder = new QTreeWidgetItem(project, {root.dirName()});
    folder->setToolTip(0, projectRoot);
    for (const auto& dir : root.entryList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks, QDir::Name)) {
        QDir sub(root.filePath(dir));
        if (sub.entryList({"*.scene", "*.inc"}, QDir::Files).isEmpty())
            continue;
        auto* child = new QTreeWidgetItem(folder, {dir});
        addFiles(child, sub);
        child->setExpanded(sub.absolutePath() == QFileInfo(path).absolutePath());
    }
    addFiles(folder, root);
    folder->setExpanded(true);
}

void SceneSession::lintSource() {
    Scene data;
    std::string reason;
    const auto base = path.isEmpty() ? QDir::currentPath() : QFileInfo(path).absolutePath();
    try {
        addDrafts(data);
        auto tree = parametric::parseSExp(sources.front().document->toPlainText().toStdString());
        if (!parametric::SceneLoader::lint(tree, data, (base + "/").toStdString(), &reason)) {
            error(QString::fromStdString(reason));
            return;
        }
    } catch (const std::exception& e) {
        error(QString::fromUtf8(e.what()));
        return;
    }
    diagnostics->hide();
    statusBar()->showMessage(tr("Scene check passed   ·   %1 materials").arg(data.materials.count()), 4000);
}

namespace {
class CommandLine final : public QLineEdit {
  public:
    QListWidget* results = new QListWidget;
    QPointer<QWidget> previous;
    std::function<void()> refresh;
    std::vector<std::function<void()>> actions;
    void dismiss() {
        results->hide();
        clearFocus();
        clear();
        if (previous)
            previous->setFocus();
    }
    void execute() {
        if (!results->currentItem())
            return;
        // A command that lacks something stays here.
        const auto rest = results->currentItem()->data(Qt::UserRole + 2);
        if (rest.isValid()) {
            if (text() != rest.toString()) setText(rest.toString());
            return;
        }
        auto run = actions.at(results->currentItem()->data(Qt::UserRole + 1).toInt());
        dismiss();
        run();
    }
    void focusInEvent(QFocusEvent* e) override {
        QLineEdit::focusInEvent(e);
        refresh();
    }
    void focusOutEvent(QFocusEvent* e) override {
        results->hide();
        QLineEdit::focusOutEvent(e);
    }
    bool event(QEvent* event) override {
        if (event->type() == QEvent::KeyPress) {
            auto key = static_cast<QKeyEvent*>(event)->key();
            if (key == Qt::Key_Escape) {
                dismiss();
                return true;
            }
            if (key == Qt::Key_Tab && results->currentItem()) {
                setText(results->currentItem()->data(Qt::UserRole).toString());
                return true;
            }
            if (key == Qt::Key_Up || key == Qt::Key_Down) {
                if (results->count())
                    results->setCurrentRow(std::clamp(results->currentRow() + (key == Qt::Key_Up ? -1 : 1), 0,
                                                      results->count() - 1));
                return true;
            }
        }
        return QLineEdit::event(event);
    }
};
} // namespace

void SceneSession::showCommands() {
    findChild<QToolBar*>("commandBar")->show();
    auto* line = static_cast<CommandLine*>(commandLine);
    if (!line->hasFocus())
        line->previous = QApplication::focusWidget();
    line->clear();
    line->setFocus(Qt::ShortcutFocusReason);
    line->refresh();
}

void SceneSession::setupCommands() {
    auto* bar = new QToolBar(tr("Command line"), this);
    bar->toggleViewAction()->setVisible(false);
    bar->setObjectName("commandBar");
    bar->setMovable(false);
    bar->setFloatable(false);
    addToolBar(bar);
    auto* drawer = new QWidget;
    auto* layout = new QVBoxLayout(drawer);
    layout->setContentsMargins(5, 2, 5, 2);
    layout->setSpacing(1);
    auto* line = new CommandLine;
    commandLine = line;
    line->setObjectName("commandLine");
    line->setAccessibleName(tr("Command line"));
    line->setPlaceholderText(
        tr("Search commands and controls   Ctrl+Enter      ·      Open a file   Ctrl+P"));
    line->setClearButtonEnabled(true);
    line->setFocusPolicy(Qt::ClickFocus);
    auto* list = line->results;
    list->setObjectName("commandMatches");
    list->setFocusPolicy(Qt::NoFocus);
    list->hide();
    layout->addWidget(line);
    layout->addWidget(list);
    bar->addWidget(drawer);
    line->refresh = [this, line, list] {
        if (!line->hasFocus())
            return;
        list->clear();
        line->actions.clear();
        bool files = line->text().startsWith('@');
        auto query = line->text().mid(files ? 1 : 0).trimmed();
        auto words = query.split(' ', Qt::SkipEmptyParts);
        auto add = [&](QString name, QString context, std::function<void()> action) {
            const auto label = name + "     ·     " + context;
            for (const auto& word : words)
                if (!label.contains(word, Qt::CaseInsensitive))
                    return;
            auto* row = new QListWidgetItem(label);
            row->setData(Qt::UserRole, files ? "@" + name : name);
            row->setData(Qt::UserRole + 1, int(line->actions.size()));
            line->actions.push_back(std::move(action));
            if (!query.isEmpty() && name.compare(query, Qt::CaseInsensitive) == 0)
                list->insertItem(0, row);
            else
                list->addItem(row);
        };
        if (files) {
            for (QTreeWidgetItemIterator it(project); *it; ++it) {
                auto path = (*it)->data(0, Qt::UserRole).toString();
                if (!path.isEmpty())
                    add(QDir(projectRoot).relativeFilePath(path), tr("Project"),
                        [this, path] { open(path); });
            }
        } else {
            // Let a matching menu or control take over from a command that
            // needs more input or cannot run in the current scene.
            QListWidgetItem* unfinished = nullptr;
            const auto* typed = words.isEmpty() ? nullptr : commands::find(words[0]);
            if (typed && typed->example) {
                const auto parsed = commands::parse(query);
                const auto now = here ? here() : commands::Here{};
                const bool elsewhere = parsed.error.isEmpty() && typed->where && !typed->where->here(now);
                const auto wrong = elsewhere ? commands::noEffect(parsed.args, now) : parsed.error;
                auto* row = new QListWidgetItem(commands::usage(*typed) + "     ·     " + (wrong.isEmpty() ? commands::tooltip(typed->name) : wrong));
                row->setData(Qt::UserRole, words.size() > 1 || typed->arguments.empty() ? query : query + " ");
                row->setData(Qt::UserRole + 1, int(line->actions.size()));
                if (!wrong.isEmpty()) unfinished = row;
                if (!parsed.error.isEmpty()) row->setData(Qt::UserRole + 2, row->data(Qt::UserRole));
                line->actions.push_back([this, query] {
                    if (const auto why = run(query); !why.isEmpty()) statusBar()->showMessage(why, 8000);
                });
                if (!unfinished) list->addItem(row);
            }
            for (auto* group : menuBar()->actions()) {
                if (!group->menu() || !group->isEnabled())
                    continue;
                for (auto* a : group->menu()->actions()) {
                    if (!a->isEnabled() || a->isSeparator() || a->objectName() == "commandPalette")
                        continue;
                    auto context =
                        group->text().remove('&') + "   " + a->shortcut().toString(QKeySequence::NativeText);
                    add(a->text().remove('&'), context, [a] { a->trigger(); });
                }
            }
            if (panel && panel->isEnabled())
                for (auto* w : panel->findChildren<QWidget*>()) {
                    auto name = w->property("commandName").toString();
                    if (auto* b = qobject_cast<QPushButton*>(w))
                        name = b->text();
                    if (name.isEmpty() || !w->isEnabled())
                        continue;
                    add(name, tr("Scene controls"), [this, target = QPointer<QWidget>(w)] {
                        if (!target)
                            return;
                        if (auto* b = qobject_cast<QPushButton*>(target.data()))
                            b->click();
                        else {
                            inspectorDock->show();
                            inspectorDock->raise();
                            static_cast<QScrollArea*>(panel.get())->ensureWidgetVisible(target);
                            target->setFocus();
                        }
                    });
                }
            // Without such a match, show the exact command's explanation
            // ahead of suggestions. Enter on "fly" must not become "fly-to".
            const bool hasControl = list->count() != 0;
            for (const auto& name : commands::names()) {
                const auto& c = *commands::find(name);
                if (&c == typed) continue;
                add(name, tr("Command") + "   " + (c.keys.empty() ? QString() : QString(c.keys[0].key)), [this, name] {
                    if (const auto why = run(name); !why.isEmpty()) statusBar()->showMessage(why, 8000);
                });
                auto* row = list->item(list->count() - 1);
                if (row && row->data(Qt::UserRole).toString() == name && !c.arguments.empty()) row->setData(Qt::UserRole + 2, name + " ");
            }
            if (unfinished) list->insertItem(hasControl ? list->count() : 0, unfinished);
        }
        list->setCurrentRow(0);
        list->setFixedHeight(std::min(7, list->count()) * list->sizeHintForRow(0) + 4);
        list->setVisible(!line->actions.empty());
    };
    connect(line, &QLineEdit::textChanged, line, [line] { line->refresh(); });
    connect(line, &QLineEdit::returnPressed, line, [line] { line->execute(); });
    connect(list, &QListWidget::itemClicked, line, [line] { line->execute(); });
}
