#include "scene_session.h"
#include "scene_editor.h"
#include <QCloseEvent>
#include <QDockWidget>
#include <QFileDialog>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMenuBar>
#include <QMessageBox>
#include <QPushButton>
#include <QSaveFile>
#include <QSplitter>
#include <QStatusBar>
#include <QVBoxLayout>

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
    auto* run = new QPushButton(tr("Preview  Ctrl+Enter"));
    run->setObjectName("preview");
    header->addWidget(run);
    sourceLayout->addLayout(header);
    editor = new SceneEditor;
    sourceLayout->addWidget(editor);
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
    connect(editor->document(), &QTextDocument::modificationChanged, this, [this] { updateTitle(); });
    connect(editor, &QPlainTextEdit::textChanged, this, [this] {
        diagnostics->hide();
        statusBar()->showMessage(tr("Edited   ·   Ctrl+Enter to preview"));
    });
    connect(run, &QPushButton::clicked, this, [this] { preview(); });

    auto* file = menuBar()->addMenu(tr("&File"));
    file->addAction(tr("&New scene"), QKeySequence::New, this, [this] { open({}); });
    file->addAction(tr("&Open…"), QKeySequence::Open, this, [this] { browse(0); });
    file->addAction(tr("&Save"), QKeySequence::Save, this, [this] { save(); });
    file->addAction(tr("Save &as…"), QKeySequence::SaveAs, this, [this] { save(true); });
    file->addSeparator();
    file->addAction(tr("&Quit"), QKeySequence::Quit, this, &QWidget::close);

    auto* edit = menuBar()->addMenu(tr("&Edit"));
    edit->addAction(tr("Undo"), QKeySequence::Undo, editor, &QPlainTextEdit::undo);
    edit->addAction(tr("Redo"), QKeySequence::Redo, editor, &QPlainTextEdit::redo);
    edit->addSeparator();
    edit->addAction(tr("Cut"), QKeySequence::Cut, editor, &QPlainTextEdit::cut);
    edit->addAction(tr("Copy"), QKeySequence::Copy, editor, &QPlainTextEdit::copy);
    edit->addAction(tr("Paste"), QKeySequence::Paste, editor, &QPlainTextEdit::paste);
    edit->addAction(tr("Select all"), QKeySequence::SelectAll, editor, &QPlainTextEdit::selectAll);
    edit->addAction(tr("Find…"), QKeySequence::Find, this, [this] {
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

    auto* scene = menuBar()->addMenu(tr("&Scene"));
    auto* apply = scene->addAction(tr("Preview edits"), this, [this] { preview(); });
    apply->setShortcuts({QKeySequence("Ctrl+Return"), QKeySequence("Ctrl+Enter")});
    scene->addAction(tr("Browse collection…"), Qt::Key_F4, this, [this] { browse(2); });
    scene->addAction(tr("Reload from disk"), Qt::Key_F5, this, [this] { open(path); });
    scene->addAction(tr("Previous scene"), Qt::Key_F6, this, [this] { browse(-1); });
    scene->addAction(tr("Next scene"), Qt::Key_F7, this, [this] { browse(1); });

    renderMenu = menuBar()->addMenu(tr("&Render"));
    renderMenu->addAction(tr("Auto"), Qt::Key_F1, this, [this] { command({"mode", "auto"}); });
    renderMenu->addAction(tr("Immediate"), Qt::Key_F2, this, [this] { command({"mode", "immediate"}); });
    renderMenu->addAction(tr("Quality"), Qt::Key_F3, this, [this] { command({"mode", "quality"}); });
    physicsMenu = menuBar()->addMenu(tr("&Simulation"));
    physicsMenu->addAction(tr("Pause / resume"), this, [this] { command({"pause"}); });
    physicsMenu->addAction(tr("Restart simulation"), this, [this] { command({"restart"}); });
    physicsMenu->addAction(tr("Clear objects"), this, [this] { command({"clear"}); });

    auto* view = menuBar()->addMenu(tr("&View"));
    auto* source = view->addAction(tr("Scene source"));
    source->setCheckable(true);
    source->setChecked(true);
    source->setShortcut(QKeySequence("Ctrl+E"));
    connect(source, &QAction::toggled, sourcePane, &QWidget::setVisible);
    if (inspect) {
        inspectorDock = new QDockWidget(tr("Scene inspector"), this);
        addDockWidget(Qt::RightDockWidgetArea, inspectorDock);
        auto* action = inspectorDock->toggleViewAction();
        action->setShortcut(Qt::Key_F8);
        view->addAction(action);
    }
    view->addAction(tr("Toggle full screen"), Qt::Key_F11, this,
                    [this] { isFullScreen() ? showNormal() : showFullScreen(); });
    updateTitle();
}

void SceneSession::reportFrame(const QString& title) {
    if (frameInfo)
        frameInfo->setText(title.section(" — ", -1));
}

void SceneSession::updateTitle() {
    setWindowModified(editor->document()->isModified());
    setWindowTitle((path.isEmpty() ? tr("Untitled.scene") : QFileInfo(path).fileName()) +
                   "[*] — Ray's Bouncy Castle");
}

bool SceneSession::error(const QString& message) {
    qWarning().noquote() << message;
    if (diagnostics) {
        diagnostics->setText(message);
        diagnostics->show();
        statusBar()->showMessage(message);
    }
    return false;
}

bool SceneSession::save(bool saveAs) {
    QString file = path;
    if (saveAs || file.isEmpty()) {
        file = QFileDialog::getSaveFileName(this, tr("Save scene"), path, tr("Ray scenes (*.scene)"));
        if (file.isEmpty())
            return false;
        if (QFileInfo(file).suffix().isEmpty())
            file += ".scene";
    }
    QSaveFile output(file);
    const auto bytes = editor->toPlainText().toUtf8();
    if (!output.open(QIODevice::WriteOnly) || output.write(bytes) != bytes.size() || !output.commit())
        return error(output.errorString());
    path = file;
    editor->document()->setModified(false);
    updateTitle();
    statusBar()->showMessage(tr("Saved %1").arg(file), 4000);
    return true;
}

bool SceneSession::confirmDiscard() {
    if (!editor || !editor->document()->isModified())
        return true;
    const auto choice = QMessageBox::question(
        this, tr("Unsaved scene"),
        tr("Save your changes to %1?")
            .arg(path.isEmpty() ? tr("Untitled.scene") : QFileInfo(path).fileName()),
        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
    return choice == QMessageBox::Discard || (choice == QMessageBox::Save && save());
}

void SceneSession::closeEvent(QCloseEvent* event) {
    if (confirmDiscard())
        event->accept();
    else
        event->ignore();
}
