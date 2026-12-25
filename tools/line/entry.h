#pragma once
#include <QApplication>
#include <QKeyEvent>
#include <QLineEdit>
#include <QPainter>
#include <algorithm>
#include <functional>
#include <utility>

// Where one types in the window. Up and Down go through the history of everybody,
// Escape ends a word that asks. The line knows what can come next, so each change
// asks it. If only one word can, its rest stands in gray behind the cursor, and Tab
// takes it. Otherwise Tab shows what there is.
struct Entry : QLineEdit {
    QStringList* history = nullptr;
    qsizetype back = 0;
    QString begun;        // what one was typing, before Up
    bool resting = false; // another pane gets the keys
    std::function<QColor()> cursor;
    std::function<void()> escape;
    std::function<void()> tidy; // Ctrl+L: an empty view of the history, and nothing else changes
    std::function<void(const QString& text)> ask;
    std::function<void(const QStringList& names)> offer; // after Tab

    Entry() {
        connect(this, &QLineEdit::textChanged, this, [this](const QString& text) {
            wanted = false;
            if (!whole.startsWith(text) || !text.startsWith(of)) whole.clear(); // or it holds for this text too
            if (!text.isEmpty() && ask) ask(text);
        });
    }
    // What the line makes of a text. By then there can be another one.
    void answer(const QString& to, const QString& completed, const QStringList& names) {
        if (to != text()) return;
        of = to, whole = names.isEmpty() && completed.startsWith(to) ? completed : QString();
        update();
        if (!std::exchange(wanted, false)) return;
        setText(completed), offer(names);
    }
    QString rest() const { return whole.isEmpty() || text().isEmpty() || hasSelectedText() || cursorPosition() < text().size() ? QString() : whole.mid(text().size()); }

    // Keys always go to the line, also after a click into the history. Up and Down
    // recall what was typed there, too, and Page Up and Page Down scroll.
    bool eventFilter(QObject*, QEvent* e) override {
        if (e->type() != QEvent::KeyPress) return false;
        const auto* key = static_cast<QKeyEvent*>(e);
        const bool recalls = key->key() == Qt::Key_Up || key->key() == Qt::Key_Down;
        if ((key->text().isEmpty() && !recalls) || (key->modifiers() & Qt::ControlModifier && key->key() != Qt::Key_L)) return false;
        setFocus();
        return QApplication::sendEvent(this, e);
    }

  protected:
    bool focusNextPrevChild(bool) override { return false; } // Tab completes
    void keyPressEvent(QKeyEvent* e) override {
        if (e->key() == Qt::Key_Escape) return clear(), back = 0, escape();
        if (e->key() == Qt::Key_L && e->modifiers() & Qt::ControlModifier) return tidy();
        if (e->key() == Qt::Key_Tab) {
            if (const auto more = rest(); !more.isEmpty()) return setText(text() + more), offer({});
            wanted = true;
            return ask(text());
        }
        if (e->key() != Qt::Key_Up && e->key() != Qt::Key_Down) return QLineEdit::keyPressEvent(e);
        if (!back) begun = text(); // it comes back at the end
        back = std::clamp<qsizetype>(back + (e->key() == Qt::Key_Up ? 1 : -1), 0, history->size());
        setText(back ? (*history)[history->size() - back] : begun);
    }
    void paintEvent(QPaintEvent* e) override {
        QLineEdit::paintEvent(e);
        QPainter p(this);
        // The cursor of Qt has the color of the text, and is not there without the keys.
        if (const auto at = cursorRect(); cursor) p.fillRect(QRect(at.center().x() - 1, at.top(), 2, at.height()), cursor());
        const auto more = rest();
        if (more.isEmpty()) return;
        p.setFont(font()), p.setPen(palette().color(QPalette::PlaceholderText));
        const int high = fontMetrics().height(), x = cursorRect().center().x() + 1;
        p.drawText(QRect(x, contentsRect().top() + (contentsRect().height() - high + 1) / 2, width() - x, high), Qt::AlignLeft | Qt::AlignTop, more);
    }

  private:
    QString of, whole;   // whole: the only thing that `of` can become
    bool wanted = false; // Tab waits for the answer
};
