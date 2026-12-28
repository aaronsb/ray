#include "viewer_link.h"
#include "viewer.h"
#include <QJsonDocument>

ViewerLink::ViewerLink(Viewer& source, QObject& owner) : QObject(&owner), viewer(source) {
    observer.setInterval(160);
    connect(&observer,&QTimer::timeout,this,[this]{ publish(); });
    connect(&socket,&QLocalSocket::connected,this,[this]{ socket.write("hello ray-viewer\n"); });
    connect(&socket,&QLocalSocket::disconnected,this,[this] {
        viewer.setMappingRequest({});
        observer.stop();
        lastPose.clear();
        actions = {};
        shown.clear();
        mapped = false;
    });
    connect(&socket,&QLocalSocket::readyRead,this,&ViewerLink::hear);
    if (!endpoint.isEmpty()) socket.connectToServer(endpoint);
}

void ViewerLink::applySettings(const QJsonObject& settings) {
    if (settings["follow"] == "on") {
        if (!observer.isActive()) observer.start();
    } else {
        observer.stop();
        lastPose.clear();
    }
}

void ViewerLink::publish() {
    auto* w = viewer.window();
    if (!w || !w->showingScene() || socket.state() != QLocalSocket::ConnectedState || socket.bytesToWrite()) return;
    const auto live = w->renderer()->cameraReport();
    if (live["scene"].toString().isEmpty()) return;
    QJsonObject pose;
    for (auto k : {"scene","latitudeDeg","longitudeDeg","heightM","headingDeg","pitchDeg","navigation"})
        if (live.contains(k)) pose[k] = live[k];
    const auto bytes = QJsonDocument(pose).toJson(QJsonDocument::Compact);
    if (bytes != lastPose) {
        lastPose = bytes;
        socket.write("@observer " + bytes + "\n");
    }
}

// A saved user profile can shadow the bundled eye without changing Ray's display.
static QString requestName(const QJsonObject& profile) {
    const auto name = profile["name"].toString();
    return name == "eye" && profile["own"].toBool() ? QStringLiteral("eye (custom)") : name;
}

void ViewerLink::hear() {
    while (socket.canReadLine()) {
        const auto o = QJsonDocument::fromJson(socket.readLine()).object();
        if (o.contains("now")) {
            const auto now = o["now"].toObject();
            actions = now["guideActions"].toObject();
            shown = now["shown"].toString();
            mapped = now["canStandpoint"].toBool();
            viewer.setMappingRequest(requestName(now["spectralProfile"].toObject()));
            applySettings(now["settings"].toObject());
        }
        if (o["changed"] == "spectralProfile") viewer.setMappingRequest(requestName(o["to"].toObject()));
        if (o["changed"] == "settings") applySettings(o["to"].toObject());
        if (o["changed"] == "guideActions") actions = o["to"].toObject();
        if (o["changed"] == "shown") shown = o["to"].toString(), lastPose.clear();
        if (o["changed"] == "canStandpoint") mapped = o["to"].toBool(), lastPose.clear();
        if (o["changed"] == "loading") lastPose.clear();
        emit received(o);
    }
}
