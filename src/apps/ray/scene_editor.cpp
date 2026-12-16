#include "scene_editor.h"
#include <QFontDatabase>
#include <QPainter>
#include <QPlainTextDocumentLayout>
#include <QRegularExpression>
#include <QSyntaxHighlighter>
#include <QTextBlock>

namespace {
class SceneHighlighter final : public QSyntaxHighlighter {
  public:
    explicit SceneHighlighter(QTextDocument* doc) : QSyntaxHighlighter(doc) {}

  private:
    void highlightBlock(const QString& line) override {
        // Match strings first so a semicolon inside a quoted path stays literal.
        static const QRegularExpression token(R"re("(?:\\.|[^"\\])*"?|;.*|[()]|[^\s();"\n]+)re");
        bool head = false;
        auto it = token.globalMatch(line);
        while (it.hasNext()) {
            const auto match = it.next();
            const auto text = match.capturedView();
            QColor color;
            if (text.startsWith(';'))
                color = QColor("#8999aa");
            else if (text.startsWith('"'))
                color = QColor("#aed89a");
            else if (text == "(" || text == ")")
                color = QColor("#73859c");
            else if (text.startsWith('$'))
                color = QColor("#e5a9f0");
            else if (head)
                color = QColor("#76dfcb");
            else {
                bool numeric;
                (void)text.toDouble(&numeric);
                if (numeric)
                    color = QColor("#ffbd80");
            }
            if (color.isValid())
                setFormat(match.capturedStart(), match.capturedLength(), color);
            head = text == "(";
        }
    }
};
} // namespace

QTextDocument* SceneEditor::createSourceDocument(QObject* owner) {
    auto* doc = new QTextDocument(owner);
    doc->setDocumentLayout(new QPlainTextDocumentLayout(doc));
    doc->setDocumentMargin(10);
    new SceneHighlighter(doc);
    return doc;
}

SceneEditor::SceneEditor(QWidget* parent) : QPlainTextEdit(parent), gutter(new QWidget(this)) {
    setObjectName("sceneEditor");
    setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    setLineWrapMode(NoWrap);
    setTabStopDistance(4 * fontMetrics().horizontalAdvance(' '));
    setStyleSheet("QPlainTextEdit { background: #151b23; color: #e2e8f1; border: 0; "
                  "selection-background-color: #345578; }");
    setDocument(createSourceDocument(parent ? parent : this));
    gutter->installEventFilter(this);
    connect(this, &QPlainTextEdit::blockCountChanged, this, &SceneEditor::layoutGutter);
    connect(this, &QPlainTextEdit::updateRequest, this, [this] { gutter->update(); });
    connect(this, &QPlainTextEdit::cursorPositionChanged, this, [this] {
        QTextEdit::ExtraSelection line;
        line.cursor = textCursor();
        line.cursor.clearSelection();
        line.format.setProperty(QTextFormat::FullWidthSelection, true);
        line.format.setBackground(QColor("#202b37"));
        setExtraSelections({line});
        gutter->update();
    });
    layoutGutter();
    document()->setModified(false);
}

void SceneEditor::layoutGutter() {
    int width =
        18 + fontMetrics().horizontalAdvance('0') * std::max(3, int(QString::number(blockCount()).size()));
    if (viewportMargins().left() != width)
        setViewportMargins(width, 0, 0, 0);
    gutter->setGeometry(0, viewport()->y(), width, viewport()->height());
}
void SceneEditor::resizeEvent(QResizeEvent* event) {
    QPlainTextEdit::resizeEvent(event);
    layoutGutter();
}
bool SceneEditor::eventFilter(QObject* obj, QEvent* event) {
    if (obj != gutter || event->type() != QEvent::Paint)
        return QPlainTextEdit::eventFilter(obj, event);
    QPainter painter(gutter);
    painter.fillRect(gutter->rect(), QColor("#11171e"));
    for (auto block = firstVisibleBlock(); block.isValid(); block = block.next()) {
        const auto y = blockBoundingGeometry(block).translated(contentOffset()).top();
        if (y >= gutter->height())
            break;
        painter.setPen(block == textCursor().block() ? QColor("#76dfcb") : QColor("#788799"));
        painter.drawText(0, int(y), gutter->width() - 9, fontMetrics().height(),
                         Qt::AlignRight | Qt::AlignVCenter, QString::number(block.blockNumber() + 1));
    }
    return true;
}
