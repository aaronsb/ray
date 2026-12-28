#pragma once
#include "../../parametric/scene/scene_loader.h"
#include "commands.h"
#include "physics.h"
#include "spot.h"
#include <QJsonArray>
#include <QMainWindow>
#include <functional>
#include <memory>
#include <optional>

class QTimer;
class QTabBar;
class QTextDocument;
class SceneEditor;
class QComboBox;
class QDoubleSpinBox;
class QPushButton;
class QTreeWidget;
class QLineEdit;
class QDockWidget;
class QMenu;
class QLabel;
class QVBoxLayout;
class QSocketNotifier;
class QWindow;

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
    // A direct viewer can enqueue a new scene in its existing window.
    // Declining leaves the scene untouched for createWindow.
    std::function<bool(std::unique_ptr<Scene>&)> reuseWindow;
    Handler dispatch;
    std::function<commands::Here()> here; // what the viewer has now
    std::function<bool()> busy; // whether the viewer cannot close now without a long wait
    std::function<bool(int key)> steering; // whether this key moves somebody just now
    std::function<QString()> address; // of the camera on a planet, or nothing
    // From dispatch: why a command did nothing, when it knows better than the
    // table, or what to know about one that worked.
    QString remark;
    QString path;
    QString untitledSource, untitledFolder; // the text of a scene without a file, and where names in it count from
    QString shownSource, shownFolder;       // the same of the scene that shows, which stays if the next one fails
    bool guest = false; // in the window of another program, whose keys are not for us
    std::function<void(const QString&)> told; // takes what would go to the terminal
    const QString& whyNot() const { return refused; } // the last command or scene did not work
    bool open(QString file, QString token = {});
    QString launchRestore; // only while creating the requested scene
    bool preview(const Values& overrides = {});
    bool save(bool saveAs = false);
    void reportFrame(const QString& title);
    bool command(const QJsonArray& args);
    // The same from a key in the window. If it does nothing for a reason that
    // only this scene has, the terminal and the status bar tell it.
    bool press(const QJsonArray& args);
    // A command as typed, such as "exposure -1". Returns why it did nothing.
    QString run(const QString& line);
    void ready();
    void viewRestored(bool completed);
    void awaitEpoch(qint64 request);
    void epochApplied(qint64 request, const QJsonObject& view);
    void arrived(); // where goto has sent the camera
    std::function<int()> columns; // of the terminal, for lists
    int patience = 5000; // milliseconds that commands from scripts and the prompt wait for that
    bool waiting() const; // for that, or for a scene to show
    std::function<void()> resumed; // the wait is over
    void exportProgress(int view, int views);
    void exportFinished(const QString& file, bool ok);
    void updateSplatOverlay(bool geometry, bool caustics);
    void updateLightMemory(bool on);
    void updateShadowCache(bool on);
    void updateLiveSplats(bool on, int count, float size);
    void updateExposure(float stops, bool adapts, std::optional<bool> centered = {});
    void updateStats(bool shown); // on the picture
    bool statsShown() const { return statsOnPicture; }
    float exposure() const { return exposureStops; }
    bool adapts() const { return eyesAdapt; }
    bool centered() const { return meterCentered; }
    void updateContacts(size_t tiles, size_t capacity, size_t faces, size_t evictions);
    void updateOrbit(float x, float y, float z, float distance, float degreesPerSecond);
    std::function<std::optional<Spot>()> spot; // where the camera is on a planet. Costs too much for every frame
    void moved(); // the camera, on a planet
    void updateWalk(bool on);
    void updateBodies(const std::vector<PhysicsWorld::Instance>& bodies, int selected, bool paused);

  private:
    void buildWorkspace();
    void showCommands();
    void setupCommands();
    void refreshProject();
    void refreshGraphs();
    QTreeWidget *sceneFiles = nullptr, *relationships = nullptr;
    QTimer* graphTimer = nullptr;
    void lintSource();
    void addCaptureControls(QVBoxLayout*, const Scene&);
    void saveRender(bool splats, bool sweep = false);
    class QProgressDialog* exportDialog = nullptr;
    QLabel* contactInfo = nullptr;
    QLabel* spotInfo = nullptr;
    QTimer* spotRest = nullptr; // runs for a while after the label has changed
    bool spotIsNew = true; // the label does not show it yet
    bool arriving() const;
    void showSpot();
    void addTargets(QVBoxLayout*, const parametric::PhysicsScene&);
    void addOrbitControls(QVBoxLayout*);
    void addLiveSplatControls(QVBoxLayout* layout);
    void addExposureControls(QVBoxLayout* layout);
    void addPlace(QVBoxLayout* layout);
    float exposureStops = 0;
    bool eyesAdapt = true, meterCentered = false;
    bool statsOnPicture = false;
    bool followingLens = false; // the fields show what a command has set, and send nothing
    bool splatsShown = false;
    bool cachedShadows = qEnvironmentVariable("RAY_SHADOW_CACHE") != "0";
    int splatCount = 1000000;
    float splatSize = 1;
    QPushButton* orbitButton = nullptr;
    QAction* walkAction = nullptr;
    QDoubleSpinBox *orbitSpeed = nullptr, *orbitDistance = nullptr;
    std::array<QDoubleSpinBox*, 3> orbitTarget{};
    QComboBox* targets = nullptr;
    QLabel* coordinates = nullptr;
    int positionTarget = -1;
    std::array<QDoubleSpinBox*, 3> positionFields{};
    QPushButton* impulse = nullptr;
    QPushButton* moveBody = nullptr;
    QPushButton* pauseBody = nullptr;
    QTreeWidget* project = nullptr;
    QString projectRoot;
    QLineEdit* commandLine = nullptr;
    void closeEvent(QCloseEvent*) override;
    bool confirmDiscard();
    void updateTitle();
    bool render(const QString& file, const QString& source, const Values& overrides, bool drafts = false);
    bool error(const QString& message);
    bool refuse(const QString& why);
    void say(const QString& text); // in the terminal, and in the status bar of the editor
    QString refused; // why the last command did nothing
    bool direct;
    SceneEditor* editor = nullptr;
    struct SourceTab {
        QString file;
        QTextDocument* document;
        int cursor = 0;
    };
    std::vector<SourceTab> sources;
    QTabBar* tabs = nullptr;
    int activeSource = 0;
    void resetSources(const QString& text);
    void followSource(const QString& file, int line);
    void addDrafts(Scene& scene) const;
    bool confirmSource(int index);
    QWidget* sourcePane = nullptr;
    QVBoxLayout* viewer = nullptr;
    QLabel* frameInfo = nullptr;
    QLabel* position = nullptr;
    QLabel* diagnostics = nullptr;
    QDockWidget* inspectorDock = nullptr;
    QString renderedSource;
    bool eventFilter(QObject*, QEvent*) override;
    void browse(int offset);
    void showInspector(const Scene& scene);
    void readInput();
    void drainInput();
    void resumeInput();
    bool inspect, accepting = false;
    Values values;
    Window window;
    void appear(QWindow& fresh);
    QSize windowed; // the last size of the bare window that was neither maximized nor full screen
    std::unique_ptr<QWidget> panel;
    QSocketNotifier* input = nullptr;
    QTimer* epochTimer = nullptr;
    qint64 epochRequest = 0;
    QTimer* arrival = nullptr; // runs while others wait for the end of a goto
    QTimer* later = nullptr;   // runs while a wish for another scene waits
    std::function<void()> postponed;
    bool postpone(std::function<void()> wish);
    QByteArray pending;
    bool discardingLine = false;
};
