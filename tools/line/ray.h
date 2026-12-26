#pragma once
#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QProcess>
#include <QStringList>
#include <functional>
#include <memory>
#include <optional>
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
    // Where to go in a scene: to one of its places, or to a spot of its planet. Then `name` is a place near it with the right lens.
    struct Goal {
        struct Spot {
            QString planet; // as its addresses begin
            double latitude = 0, longitude = 0, heading = 0, pitch = 0; // degrees
            std::optional<double> height; // meters above the zero level of the planet, or nothing for on the ground
        };
        QString name;
        std::optional<Spot> spot = {};
    };
    QString program;
    std::function<void(const QString&)> printed;                          // any line of its output
    std::function<void(const QString&)> said;                             // what somebody at the line wants to know: an answer, or that it ended
    std::function<void(const QString&)> refused;                          // a command
    std::function<void(bool)> runs;                                       // it has started or ended
    std::function<void(const QJsonObject&)> loads;                        // it begins to load a scene, or that is over

    ~Ray();
    bool running() const { return process && process->state() != QProcess::NotRunning; }
    // Both start it if it does not run, and return a reason or nothing.
    QString run(const QString& typed);
    QString go(const Goal& to);
    // A scene file that somebody else wrote, and where in it. With `stay`
    // the camera comes back to where it was, if Ray can say where that is.
    // While Ray loads, only the last of several counts.
    void show(const QString& file, const Goal& to, bool stay);
    bool shows(const QString& file) const { return running() && !file.isEmpty() && (next.file.isEmpty() ? scene : next.file) == file; }
    // Nothing, or what it loads and for how many milliseconds: {"of": "p12", "for": 4000}. At the end
    // {"of": "p12", "done": "shows"}, or "refused", or in what way it ended. Several in a row are one.
    QJsonObject loading() const;
    void leave(); // end it, without a word
    // Ray remembers nothing. It hears this again whenever it starts or opens a scene:
    // eye, camera or fixed, and stops, or nothing if nobody has chosen.
    std::function<QString()> exposure;
    void expose(bool asked = false); // asked: somebody wants it now, so a refusal is news
    // What Ray cannot do at all yet.
    static QString lacks(const QString& setting, const QString& value);

    // What the scenes of this program can hold. It says so itself, and an older one does not know the question.
    struct Forms {
        bool sky = false;  // other bodies, each in the light of its own star, and stars
        bool toward = false; // the way to the sun along the axes of the planet
        bool bare = false; // ground of one color where nothing grows, and a frozen sea
        bool air = false;  // a planet without air
    };
    static Forms forms(const QString& program);
    // Whether one can walk and fly there from the start. Such a Ray has to be told, since a program steers it.
    static bool walks(const QString& program);
    static QString scenes(); // the folder with its scenes
    static QStringList places(const QString& text); // of a scene
    static bool knows(const QString& word);
    static QStringList words(); // that can be typed
    static QString help(const QString& about = {});
    static QStringList scenesHere(); // by the names that scene takes
    static std::pair<std::string, std::vector<std::string>> complete(const std::string& typed);

  private:
    std::optional<bool> walking;
    QString scene, trouble; // trouble: the last error that it printed
    bool stays = false;     // it has refused the scene, and shows the one before
    int unanswered = 0;     // questions whether the scene is there
    QElapsedTimer since;    // it loads
    void begin(const QString& file);
    void finish(const QString& how);
    std::unique_ptr<QProcess> process;
    bool ready = false; // its scene shows, so it does what one asks
    struct Next { QString file; Goal to; bool stay = false; } next; // waits until Ray has loaded, or has said where the camera is
    bool locating = false; // Ray was asked for the address of its camera
    void open(const QString& address = {});
    // Only Ray knows how high the ground is at a spot. It says how far an address lies below
    // the ground, so the camera goes there from below: once deep, once closer, then onto it.
    struct Landing { Goal::Spot at; double probe = 0, rough = 0; std::optional<double> surface = {}; bool sea = false; };
    std::optional<Landing> landing;
    int probing = 0; // questions about the ground that have no answer yet
    void arrive(const Goal& to);
    void feel(double height); // for the ground
    void land();
    bool felt(const QString& text); // whether this line of Ray belongs to it
    void write(const QStringList& words);
    void probe();
    // How far Ray has understood the exposure. One without the three modes gets it in the
    // older words, which know only whether it adapts.
    enum { Nothing, Modes, Older } said_ = Nothing;
    bool aloud = false;
    bool exposed(const QString& text); // whether this line of Ray answers it
    void tell(const QJsonArray& command);
    QElapsedTimer asked; // since the last command that can have an answer
    void hear(const QString& text);
    void start();
};
