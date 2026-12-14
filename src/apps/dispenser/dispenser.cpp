#include "scene_json.h"
#include "../ray/scene_session.h"
#include <QWebEnginePage>
#include <QVBoxLayout>
#include <QBuffer>
#include <QApplication>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QWebEngineProfile>
#include <QWebEngineUrlRequestJob>
#include <QWebEngineUrlScheme>
#include <QWebEngineUrlSchemeHandler>
#include <QWebEngineView>

// A single local origin supports ES modules and fetch without opening a port.
void registerDispenserScheme() {
    QWebEngineUrlScheme scheme("ray");
    scheme.setSyntax(QWebEngineUrlScheme::Syntax::Host);
    scheme.setFlags(QWebEngineUrlScheme::SecureScheme | QWebEngineUrlScheme::CorsEnabled |
                    QWebEngineUrlScheme::FetchApiAllowed);
    QWebEngineUrlScheme::registerScheme(scheme);
}

class DispenserAssets final : public QWebEngineUrlSchemeHandler {
  public:
    explicit DispenserAssets(const parametric::PhysicsScene& scene) : config(physicsJson(scene)) {}

  private:
    QByteArray config;
    void requestStarted(QWebEngineUrlRequestJob* job) override {
        static const QHash<QString, QByteArray> types{{"/index.html", "text/html"},
                                                      {"/demo.js", "text/javascript"},
                                                      {"/vendor/rapier.mjs", "text/javascript"},
                                                      {"/meshes.json", "application/json"},
                                                      {"/meshes.bin", "application/octet-stream"}};
        const auto url = job->requestUrl();
        if (url.host() == "dispenser" && url.path() == "/scene.json") {
            auto* buffer = new QBuffer(job);
            buffer->setData(config);
            buffer->open(QIODevice::ReadOnly);
            job->reply("application/json", buffer);
            return;
        }
        const auto mime = types.value(url.path());
        if (url.host() != "dispenser" || mime.isEmpty()) {
            job->fail(QWebEngineUrlRequestJob::UrlNotFound);
            return;
        }
        auto* file = new QFile(QCoreApplication::applicationDirPath() + "/dispenser" + url.path(), job);
        if (!file->open(QIODevice::ReadOnly)) {
            qWarning() << file->fileName() << file->errorString();
            job->fail(QWebEngineUrlRequestJob::UrlNotFound);
            return;
        }
        job->reply(mime, file);
    }
};

// Keep the profile alive until the page and view have been destroyed.
struct DispenserWindow : QWidget {
    DispenserAssets assets;
    QWebEngineProfile profile;
    QWebEngineView view;
    explicit DispenserWindow(const parametric::PhysicsScene& scene) : assets(scene), view(&profile) {
        auto* layout = new QVBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->addWidget(&view);
        profile.installUrlSchemeHandler("ray", &assets);
    }
};

SceneSession::Window createDispenser(SceneSession& session, const parametric::PhysicsScene& scene) {
    auto owner = std::make_unique<DispenserWindow>(scene);
    auto& view = owner->view;
    const auto title =
        session.path.isEmpty() ? QString("Gumball Dispenser") : QFileInfo(session.path).fileName();
    owner->setWindowTitle("Ray's Bouncy Castle — " + title);
    owner->resize(1100, 980);
    QObject::connect(&view, &QWebEngineView::titleChanged, &view, [&session](const QString& title) {
        if (title == "Ray ready")
            session.ready();
    });
    session.dispatch = [&view](const QJsonArray& args) {
        const auto json = QJsonDocument(args).toJson(QJsonDocument::Compact);
        view.page()->runJavaScript("globalThis.rayCommand(" + QString::fromUtf8(json) + ")",
                                   [](const QVariant& result) {
                                       if (!result.toBool())
                                           qWarning("Rejected physics command");
                                   });
        return true;
    };
    view.load(QUrl("ray://dispenser/index.html"));
    return owner;
}
