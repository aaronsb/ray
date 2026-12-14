#pragma once
#include "../../parametric/scene/scene_loader.h"
#include <QJsonArray>
#include <QObject>
#include <functional>
#include <memory>

class QWidget;
class QSocketNotifier;

// A session owns the current window. Scene files, the inspector, and a parent
// process share the same validated definitions and runtime command interface.
class SceneSession : public QObject {
  public:
    using Scene = parametric::SceneData;
    using Values = std::map<std::string, double>;
    using Window = std::unique_ptr<QObject>;
    using Handler = std::function<bool(const QJsonArray&)>;
    explicit SceneSession(bool inspect, bool input);
    ~SceneSession() override;
    std::function<Window(std::unique_ptr<Scene>)> createWindow;
    Handler dispatch;
    QString path;
    bool open(QString file, const Values& overrides = {});
    bool command(const QJsonArray& args);
    void ready();

  private:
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
