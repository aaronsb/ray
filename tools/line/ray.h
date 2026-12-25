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
    std::function<void(bool)> runs;                                       // it has started or ended

    ~Ray();
    bool running() const { return process && process->state() != QProcess::NotRunning; }
    // Both start it if it does not run, and return a reason or nothing.
    QString run(const QString& typed);
    QString go(const QString& place); // to one of the places of its scene
    // A scene file that somebody else wrote, and the place in it. With `stay`
    // the camera comes back to where it was, if Ray can say where that is.
    // While Ray loads, only the last of several counts.
    void show(const QString& file, const QString& place, bool stay);
    bool shows(const QString& file) const { return running() && !file.isEmpty() && (next.file.isEmpty() ? scene : next.file) == file; }
    void leave(); // end it, without a word
    // Ray remembers nothing. These commands are said to it again whenever it starts or
    // opens a scene, and now.
    std::function<std::vector<QStringList>()> standing;
    void tellAgain();
    // A setting in the words of Ray, or nothing if it has none for it.
    static std::vector<QStringList> words(const QString& setting, const QString& value);
    static QString lacks(const QString& setting, const QString& value); // what it cannot do of it yet

    static QString scenes(); // the folder with its scenes
    static QStringList places(const QString& text); // of a scene
    static bool knows(const QString& word);
    static QStringList words(); // that can be typed
    static QString help(const QString& about = {});
    static std::pair<std::string, std::vector<std::string>> complete(const std::string& typed);

  private:
    QString scene, trouble; // trouble: the last error that it printed
    std::unique_ptr<QProcess> process;
    bool ready = false; // its scene shows, so it does what one asks
    struct Next { QString file, place; bool stay = false; } next; // waits until Ray has loaded, or has said where the camera is
    bool locating = false; // Ray was asked for the address of its camera
    void open(const QString& address = {});
    void write(const QStringList& words);
    void probe();
    QStringList repeated; // words said again, whose refusal is no news: a room has no exposure to set
    QElapsedTimer asked; // since the last command that can have an answer
    void hear(const QString& text);
    void start();
};
