#pragma once
#include <QElapsedTimer>
#include <QJsonValue>
#include <QProcess>
#include <QStringList>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

// A program with a window, started by this one. What it prints goes to `heard`,
// or to the terminal. If this program is killed, it goes too.
std::unique_ptr<QProcess> child(std::function<void(const QString&)> heard, std::function<void(const QString&)> ended);
void end(QProcess& process);

// Ray as a program to talk to. Everything that is known about it stands in
// ray.cpp: its words, its scenes, and how a command is written for it.
class Ray {
  public:
    QString program;
    std::function<void(const QString&)> printed;                          // any line of its output
    std::function<void(const QString&)> said;                             // what somebody at the line wants to know: an answer, or that it ended
    std::function<void(const QString&)> refused;                          // a command
    std::function<void(const QString& what, const QJsonValue& to)> changed; // "running" and "places"

    ~Ray();
    bool running() const { return process && process->state() != QProcess::NotRunning; }
    QStringList places() const { return names; } // of the scene that it shows
    // Both start it if it does not run, and return a reason or nothing.
    QString run(const QString& typed);
    QString go(const QString& place); // to one of its places
    void leave(); // end it, without a word

    static bool knows(const QString& word);
    static QStringList words(); // that can be typed
    static QString help(const QString& about = {});
    static std::pair<std::string, std::vector<std::string>> complete(const std::string& typed);

  private:
    QString scene;
    QStringList names;
    std::unique_ptr<QProcess> process;
    bool ready = false; // its scene shows, so it does what one asks
    void probe();
    QElapsedTimer asked; // since the last command that can have an answer
    void hear(const QString& text);
    void start();
};
