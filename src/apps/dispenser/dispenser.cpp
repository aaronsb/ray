#include <QApplication>
#include <QFile>
#include <QHash>
#include <QWebEngineProfile>
#include <QWebEngineUrlRequestJob>
#include <QWebEngineUrlScheme>
#include <QWebEngineUrlSchemeHandler>
#include <QWebEngineView>

// A single local origin supports ES modules and fetch without opening a port.
void registerDispenserScheme() {
    QWebEngineUrlScheme scheme("ray2");
    scheme.setSyntax(QWebEngineUrlScheme::Syntax::Host);
    scheme.setFlags(QWebEngineUrlScheme::SecureScheme | QWebEngineUrlScheme::CorsEnabled |
                    QWebEngineUrlScheme::FetchApiAllowed);
    QWebEngineUrlScheme::registerScheme(scheme);
}

class DispenserAssets final : public QWebEngineUrlSchemeHandler {
    void requestStarted(QWebEngineUrlRequestJob *job) override {
        static const QHash<QString, QByteArray> types {
            {"/index.html", "text/html"}, {"/demo.js", "text/javascript"},
            {"/vendor/rapier.mjs", "text/javascript"}, {"/meshes.json", "application/json"},
            {"/meshes.bin", "application/octet-stream"}
        };
        const auto url = job->requestUrl();
        const auto mime = types.value(url.path());
        if (url.host() != "dispenser" || mime.isEmpty()) {
            job->fail(QWebEngineUrlRequestJob::UrlNotFound);
            return;
        }
        auto *file = new QFile(QCoreApplication::applicationDirPath() + "/dispenser" + url.path(), job);
        if (!file->open(QIODevice::ReadOnly)) {
            qWarning() << file->fileName() << file->errorString();
            job->fail(QWebEngineUrlRequestJob::UrlNotFound);
            return;
        }
        job->reply(mime, file);
    }
};

int runDispenser() {
    DispenserAssets assets;
    QWebEngineProfile profile;
    profile.installUrlSchemeHandler("ray2", &assets);
    QWebEngineView view(&profile);
    view.setWindowTitle("Ray's Bouncy Castle 2 — Gumball Dispenser");
    view.resize(1100, 980);
    view.load(QUrl("ray2://dispenser/index.html"));
    view.show();
    return QApplication::exec();
}
