#include "command_palette.h"
#include "commands.h"
#include "viewer_link.h"
#include "scene_session.h"
#include <QApplication>
#include <QDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLineEdit>
#include <QLocalSocket>
#include <QPlainTextEdit>
#include <QScopedValueRollback>
#include <algorithm>
#include <QVBoxLayout>
#include <QWindow>

namespace {
class Palette final : public QObject {
    QWindow& view;
    SceneSession& session;
    QDialog panel;
    QPlainTextEdit past;
    QLineEdit line;
    QLocalSocket& socket;
    const QString endpoint;
    QJsonObject bindings{{"`",":compact"},{"~",":expand"}};
    QStringList history;
    int pos = 0;
    QString draft;

    void interrupt() {
        line.clear();
        draft.clear();
        pos = history.size();
        if (socket.state() == QLocalSocket::ConnectedState) socket.write("\x1b\n");
    }
    void remember(const QString& text) {
        if (text.isEmpty() || (!history.isEmpty() && history.last() == text)) return;
        // A command from another window must not move a reader through history.
        const bool current = pos == history.size();
        history << text;
        if (history.size() > 100) {
            history.removeFirst();
            if (pos) --pos;
        }
        if (current) pos = history.size();
    }
    bool large = false;

    void show(bool expanded) {
        if (panel.isVisible() && expanded == large) return panel.hide();
        large = expanded;
        const int h = line.sizeHint().height() + 30 + past.fontMetrics().lineSpacing()*3;
        panel.resize(std::max(180,view.width()-32), std::min(view.height(),large ? std::max(h,view.height()/2) : h));
        panel.move(view.mapToGlobal(QPoint(16,16)));
        panel.show();
        panel.raise();
        panel.activateWindow();
        line.setFocus();
        if (!endpoint.isEmpty() && socket.state() == QLocalSocket::UnconnectedState)
            socket.connectToServer(endpoint);
    }
    void hear(const QJsonObject& o) {
        if (o.contains("now")) {
            const auto now = o["now"].toObject();
            if (now["bindings"].isObject()) bindings = now["bindings"].toObject();
            history = now["history"].toVariant().toStringList().mid(std::max(0, int(now["history"].toArray().size())-100));
            pos = history.size();
        }
        const auto entry = o["entry"].toObject();
        if (!entry.isEmpty() && !entry["done"].toBool() && entry["by"].toString().isEmpty())
            remember(entry[entry.contains("typed") ? "typed" : "command"].toString());
        if (o["changed"] == "bindings") bindings = o["to"].toObject();
        if (o.contains("completed") && o["of"] == line.text()) {
            line.setText(o["completed"].toString());
            const auto offers = o["offers"].toVariant().toStringList();
            if (!offers.isEmpty()) past.appendPlainText(offers.join("  "));
        }
        for (const auto* field : {"refused","said","prompt","diagnostic"})
            if (!o[field].toString().isEmpty()) past.appendPlainText(o[field].toString());
    }
    void submit(bool tab) {
        // A pasted newline must never turn a completion into a second command.
        auto text = line.text();
        text.replace('\r',' ').replace('\n',' ');
        if (line.text() != text) line.setText(text);
        if (!tab && text.trimmed().isEmpty()) return;
        if (!endpoint.isEmpty() && socket.state() != QLocalSocket::ConnectedState)
            return past.appendPlainText("Session unavailable. Close and reopen to reconnect.");
        if (!tab) {
            past.appendPlainText("> " + text);
            if (endpoint.isEmpty()) remember(text);
            draft.clear();
            pos = history.size();
            line.clear();
        }
        if (!endpoint.isEmpty()) {
            socket.write((tab ? "\t" + text : text.trimmed()).toUtf8() + "\n");
        } else if (tab) {
            const auto [completed, names] = commands::complete(text.toStdString());
            line.setText(QString::fromStdString(completed));
            QStringList offers;
            for (const auto& name : names) offers << QString::fromStdString(name);
            if (!offers.isEmpty()) past.appendPlainText(offers.join("  "));
        } else {
            // Capture the same replies as the terminal for this dispatch only.
            QScopedValueRollback restore(session.told);
            session.told = [this](const QString& reply) { past.appendPlainText(reply.trimmed()); };
            const auto reply = commands::answer(text, 80, [this](const QString& command) { return session.run(command); });
            if (!reply.isEmpty()) past.appendPlainText(reply.trimmed());
        }
    }
    bool eventFilter(QObject* on, QEvent* e) override {
        if (e->type() != QEvent::KeyPress) return false;
        // The renderer receives input through a window container. Its child
        // window changes on scene loads. Only intercept the active viewer.
        if (on != &line) {
            if (QApplication::activeModalWidget()) return false;
            auto* focus = QApplication::focusWindow();
            while (focus && focus != &view) focus = focus->parent();
            if (!focus) return false;
        }
        auto* key = static_cast<QKeyEvent*>(e);
        const auto k = key->key();
        auto chord = QKeySequence(key->keyCombination()).toString(QKeySequence::PortableText);
        if ((k == Qt::Key_QuoteLeft || k == Qt::Key_AsciiTilde) && key->modifiers() == Qt::ShiftModifier)
            chord = "~";
        const auto action = bindings.value(chord).toString();
        const bool palette = action == ":expand" || action == ":compact";
        if (palette || (on != &line && !action.isEmpty() && socket.state() == QLocalSocket::ConnectedState)) {
            if (!key->isAutoRepeat()) {
                if (palette) show(action == ":expand");
                else socket.write("@key " + chord.toUtf8() + "\n");
            }
            return true;
        }
        if (on != &line) return false;
        if (key->matches(QKeySequence::Copy) && !line.hasSelectedText())
            return interrupt(), true;
        if (k == Qt::Key_Tab) return submit(true), true;
        if (k == Qt::Key_Up || k == Qt::Key_Down) {
            if (pos == history.size()) draft = line.text();
            pos = std::clamp(pos+(k == Qt::Key_Up ? -1 : 1),0,int(history.size()));
            return line.setText(history.value(pos, draft)), true;
        }
        return false;
    }
public:
    Palette(QWindow& window, SceneSession& owner, ViewerLink& link)
        : QObject(&link), view(window), session(owner), socket(link.socket), endpoint(link.endpoint) {
        connect(&link,&ViewerLink::received,this,&Palette::hear);
        connect(&panel,&QDialog::rejected,this,&Palette::interrupt);
        panel.setWindowFlags(Qt::Tool | Qt::FramelessWindowHint);
        panel.setWindowModality(Qt::WindowModal);
        panel.setAttribute(Qt::WA_QuitOnClose,false);
        panel.winId();
        panel.windowHandle()->setTransientParent(&view);
        panel.setStyleSheet("QDialog {background:#141e27} QPlainTextEdit,QLineEdit {background:#141e27;color:#dee8ee;border:0;font-family:monospace} QLineEdit {border-top:1px solid #d59953;padding:4px;color:#ffcb85}");
        auto* layout = new QVBoxLayout(&panel);
        layout->addWidget(&past,1);
        layout->addWidget(&line);
        past.setReadOnly(true);
        past.setMaximumBlockCount(300);
        past.setFocusPolicy(Qt::NoFocus);
        line.setPlaceholderText(endpoint.isEmpty() ? "Ray command   ·   Tab completes   ·   Esc closes" :
                                                    "Splativerse command   ·   Tab completes   ·   Esc closes");
        connect(&line,&QLineEdit::returnPressed,this,[this] { submit(false); });
        qApp->installEventFilter(this);
    }
};
}

void installPalette(QWindow& window, SceneSession& session, ViewerLink& viewer) { new Palette(window,session,viewer); }
