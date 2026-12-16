#pragma once
#include <QPlainTextEdit>

// A small S-expression editor using Qt's native text document and undo stack.
class SceneEditor final : public QPlainTextEdit {
  public:
    static QTextDocument* createSourceDocument(QObject* owner);
    explicit SceneEditor(QWidget* parent = nullptr);

  private:
    bool eventFilter(QObject*, QEvent*) override;
    void resizeEvent(QResizeEvent*) override;
    void layoutGutter();
    QWidget* gutter;
};
