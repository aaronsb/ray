#include "viewer_link.h"
#include "viewer.h"
#include <QJsonDocument>

ViewerLink::ViewerLink(Viewer& source, QObject& owner) : QObject(&owner), viewer(source) {
    observer.setInterval(160);
    connect(&observer,&QTimer::timeout,this,[this]{ publish(); });
    connect(&socket,&QLocalSocket::connected,this,[this]{ socket.write("hello ray-viewer\n"); observer.start(); });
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

// The session can observe the live pose even with the map marker hidden.
// This stream is separate from render-completion samples used for saving.
void ViewerLink::publish() {
    auto* w = viewer.window();
    if (!w || !w->showingScene() || socket.state() != QLocalSocket::ConnectedState || socket.bytesToWrite()) return;
    const auto bytes = w->renderer()->observerReport();
    if (bytes.isEmpty()) return;
    if (bytes != lastPose) {
        lastPose = bytes;
        socket.write("@observer " + bytes + "\n");
    }
}

void ViewerLink::hear() {
    while (socket.canReadLine()) {
        const auto o = QJsonDocument::fromJson(socket.readLine()).object();
        if (o.contains("now")) {
            const auto now = o["now"].toObject();
            actions = now["guideActions"].toObject();
            shown = now["shown"].toString();
            mapped = now["canStandpoint"].toBool();
            viewer.setMappingRequest(SpectralRequest::read(now["spectralProfile"].toObject()));
            lastPose.clear();
        }
        if (o["changed"] == "spectralProfile") viewer.setMappingRequest(SpectralRequest::read(o["to"].toObject()));
        if (o["changed"] == "settings") lastPose.clear();
        if (o["changed"] == "guideActions") actions = o["to"].toObject();
        if (o["changed"] == "shown") shown = o["to"].toString(), lastPose.clear();
        if (o["changed"] == "canStandpoint") mapped = o["to"].toBool(), lastPose.clear();
        if (o["changed"] == "loading") lastPose.clear();
        emit received(o);
    }
}
