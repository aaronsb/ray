#pragma once
#include <QJsonObject>
#include <QLocalSocket>
#include <QTimer>
#include <functional>
class Viewer;

// One connection for the whole viewer. The palette and HUD are optional
// consumers, neither owns the observer stream.
class ViewerLink final : public QObject {
    Q_OBJECT
public:
    ViewerLink(Viewer& source, QObject& owner);
    const QString endpoint = qEnvironmentVariable("SPLATIVERSE_CONTROL");
    QLocalSocket socket;
    QJsonObject actions;
    bool attached() const { return !shown.isEmpty() && socket.state() == QLocalSocket::ConnectedState; }
    bool mapped = false;
signals:
    void received(const QJsonObject& message);
private:
    Viewer& viewer;
    QTimer observer;
    QByteArray lastPose;
    QString shown;
    void hear();
    void publish();
    void applySettings(const QJsonObject& settings);
};

void installViewerMenu(Viewer& viewer, ViewerLink& link);
