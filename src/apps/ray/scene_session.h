#pragma once
#include "../../parametric/scene/scene_loader.h"
#include <QJsonArray>
#include <QMainWindow>
#include <functional>
#include <memory>

class SceneEditor;
class QDockWidget;
class QMenu;
class QLabel;
class QVBoxLayout;
class QSocketNotifier;

// A session owns the current window. Scene files, the inspector, and a parent
// process share the same validated definitions and runtime command interface.
class SceneSession : public QMainWindow {
  public:
    using Scene = parametric::SceneData;
    using Values = std::map<std::string, double>;
    using Window = std::unique_ptr<QObject>;
    using Handler = std::function<bool(const QJsonArray&)>;
    explicit SceneSession(bool inspect, bool input, bool direct = false);
    ~SceneSession() override;
    std::function<Window(std::unique_ptr<Scene>)> createWindow;
    Handler dispatch;
    QString path;
    QString untitledSource;
    bool open(QString file);
    bool preview(const Values& overrides = {});
    bool save(bool saveAs = false);
    void reportFrame(const QString& title);
    bool command(const QJsonArray& args);
    void ready();

  private:
    void buildWorkspace();
    void closeEvent(QCloseEvent*) override;
    bool confirmDiscard();
    void updateTitle();
    bool render(const QString& file, const QString& source, const Values& overrides);
    bool error(const QString& message);
    bool direct;
    SceneEditor* editor = nullptr;
    QWidget* sourcePane = nullptr;
    QVBoxLayout* viewer = nullptr;
    QLabel* frameInfo = nullptr;
    QLabel* position = nullptr;
    QLabel* diagnostics = nullptr;
    QMenu* renderMenu = nullptr;
    QMenu* physicsMenu = nullptr;
    QDockWidget* inspectorDock = nullptr;
    QString renderedSource;
    bool eventFilter(QObject*, QEvent*) override;
    void browse(int offset);
    void showInspector(const Scene& scene);
    void readInput();
    void drainInput();
    bool inspect, accepting = false;
    Values values;
    Window window;
    std::unique_ptr<QWidget> panel;
    QSocketNotifier* input = nullptr;
    QByteArray pending;
};
