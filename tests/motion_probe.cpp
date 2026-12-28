// Test-only, local to this window. No cursor warp, OS injection or remote control.
#include "../src/apps/ray/viewer.h"
#include <QApplication>
#include <QFile>
#include <QTimer>
#include <QTemporaryDir>
#include <cstdio>

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    if (argc < 2 || argc > 3)
        return std::fprintf(stderr, "Usage: motion_probe SCENE [RENDERED-CAMERA.json]\n"), 2;
    QString token;
    if (argc == 3) {
        QFile sample(argv[2]);
        if (!sample.open(QIODevice::ReadOnly)) return 2;
        token = QString::fromLatin1(sample.readAll().toBase64(QByteArray::Base64UrlEncoding));
        if (token.isEmpty()) return 2;
    }
    std::printf("motion-probe synthetic backend %s\n", qPrintable(app.platformName()));
    // Even restoring a flight must leave the desktop pointer alone.
    QTemporaryDir profile;
    QFile settings(profile.filePath("config.json"));
    if (!profile.isValid() || !settings.open(QIODevice::WriteOnly)) return 2;
    settings.write(R"({"ray":{"pointer":{"start":"picker"}}})");
    settings.close();
    qputenv("SPLATIVERSE_SETTINGS", profile.path().toUtf8());
    Viewer viewer({});
    SceneSession session(false, false, true);
    viewer.serve(session);
    if (!session.open(QString::fromLocal8Bit(argv[1]))) return 2;
    auto* window = viewer.window();
    window->resize(1120,700);
    QTimer timer;
    timer.setTimerType(Qt::PreciseTimer);
    int step = 0;
    QObject::connect(&timer, &QTimer::timeout, window, [&] {
        auto* renderer = window->renderer();
        if (!renderer || !renderer->walking()) return app.exit(3);
        renderer->queuePointer({step < 200 ? 1.f : -1.f, 0}, {});
        if (++step == 400) {
            timer.stop();
            QTimer::singleShot(700, &app, &QCoreApplication::quit);
        }
    });
    const auto begin = [&] { QTimer::singleShot(800, window, [&] { timer.start(4); }); };
    QObject::connect(window, &RayWindow::viewRestored, window,
                     [&](bool done) { if (done) begin(); else app.exit(3); }, Qt::QueuedConnection);
    QObject::connect(window, &RayWindow::firstFrame, window, [&] {
        auto* renderer = window->renderer();
        if (token.isEmpty()) {
            if (!renderer->setWalking(true)) return app.exit(3);
            begin();
        } else {
            QString reason;
            if (!renderer->restoreView(token, reason)) {
                std::fprintf(stderr, "%s\n", qPrintable(reason));
                app.exit(3);
            }
        }
    }, Qt::QueuedConnection);
    return app.exec();
}
