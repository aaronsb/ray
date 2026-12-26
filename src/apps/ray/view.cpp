#include <rbc/rbc.h>
#include "viewer.h"
#include <QTimer>
#include <QVBoxLayout>
#include <clocale>

namespace rbc {
namespace {
// Tells when it goes, while the widgets inside are still there.
struct Host : QWidget {
    using QWidget::QWidget;
    ~Host() override { if (leaving) leaving(); }
    std::function<void()> leaving;
};
} // namespace

struct View::Inside {
    View& outside;
    Host* host;
    // The viewer holds the instance of Vulkan, so it goes after the session.
    std::unique_ptr<Viewer> viewer;
    std::unique_ptr<SceneSession> session;
    bool shows = false;
    QStringList* answer = nullptr; // of the call at work

    Inside(View& outside, QWidget* parent) : outside(outside), host(new Host(parent)) {
        auto* room = new QVBoxLayout(host);
        room->setContentsMargins(0, 0, 0, 0);
        host->leaving = [this] { host = nullptr, clear(); };
    }
    ~Inside() {
        clear();
        if (!host) return;
        host->leaving = {};
        delete host;
    }
    void clear() {
        shows = false;
        session.reset();
        viewer.reset();
    }
    void begin() {
        viewer = std::make_unique<Viewer>(Viewer::Settings());
        session = std::make_unique<SceneSession>(false, false, true);
        session->guest = true;
        session->told = [this](const QString& text) {
            if (answer) *answer << text;
            else if (outside.onText) outside.onText(text.toStdString());
        };
        // This comes from inside of a frame, and the program may open another
        // scene, which ends the window that draws it. So it hears a moment later.
        session->resumed = [this] {
            QTimer::singleShot(0, session.get(), [this] { if (outside.ready() && outside.onReady) outside.onReady(); });
        };
        viewer->serve(*session, [this](QWidget& window) { Viewer::replace(*host->layout(), window); });
    }
    template <class Work> Answer ask(const Work& work) {
        QStringList texts;
        auto* const before = std::exchange(answer, &texts);
        const QString wrong = work();
        answer = before;
        return {wrong.isEmpty(), (wrong.isEmpty() ? texts.join('\n') : wrong).toStdString()};
    }
    Answer open(const QString& file, const QString& text, const QString& folder) {
        if (!host) return {false, "The widget is gone."};
        if (!session) begin();
        return ask([&]() -> QString {
            session->untitledSource = text, session->untitledFolder = folder;
            if (!session->open(file)) return session->whyNot();
            shows = true;
            return {};
        });
    }
};

View::View(QWidget* parent) {
    // Qt takes over the language of the system. In German or French, printf would
    // then write 0,5 where scenes and scripts expect 0.5.
    std::setlocale(LC_NUMERIC, "C");
    inside = std::make_unique<Inside>(*this, parent);
}
View::~View() = default;
QWidget* View::widget() const { return inside->host; }
Answer View::open(const std::string& file) {
    if (file.empty()) return {false, "Name a scene file."};
    return inside->open(QString::fromStdString(file), {}, {});
}
Answer View::show(const std::string& scene, const std::string& folder) { return inside->open({}, QString::fromStdString(scene), QString::fromStdString(folder)); }
void View::close() { inside->clear(); }
bool View::ready() const { return inside->shows && !inside->session->waiting(); }
Answer View::run(const std::string& line) {
    if (!inside->shows) return {false, "No scene is open."};
    if (!ready()) return {false, "Ray is not ready yet. Try again when it is."};
    return inside->ask([&] { return inside->session->run(QString::fromStdString(line)); });
}
} // namespace rbc
