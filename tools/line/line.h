#pragma once
#include "edits.h"
#include "entries.h"
#include "filter.h"
#include "mapping.h"
#include "ray.h"
#include "settings.h"
#include <QJsonArray>
#include <QJsonObject>
#include <QMap>
#include <QStringList>
#include <functional>
#include <optional>
#include <vector>

// The command line over a generated system. It holds all there is to know: the
// seed, what somebody stated, the body one looks at, the history. Everybody who
// sends a line is equal, and everybody hears what changed. It opens no window
// and starts no program, that is up to whoever owns it.
class Line {
  public:
    struct Ran { int code = 0; QByteArray out, error; };
    std::function<Ran(const QStringList&, const QByteArray&)> generate; // tools/system with these arguments and this input
    Ray* ray = nullptr;                                 // without it, its words are refused
    std::function<void()> quit;                         // ends all
    std::function<QString()> openNavigator;             // the same for another window
    std::function<void(const QJsonObject&)> tell;       // one change
    // What lies beyond the system of an invented star, by its seed: names, directions, distances.
    std::function<QJsonArray(quint64 seed)> beyond;
    Settings* settings = nullptr;                       // what lasts. Without it, set is refused
    std::function<Mappings()> readMappings;             // the files as they are now
    void keepMappings(const QString& folder) { edits.folder = folder, news << edits.load(); } // where the user's own ones stand
    std::function<void()> keep;                         // the settings have changed
    std::function<bool()> watched;                      // whether a window says that Ray loads
    void showing();                                     // Ray shows something else, or nothing
    QString systems;                                    // the folder with the kept ones, for load
    QString shown;                                      // the body that Ray shows, or will show first
    // What Ray can show of a body, as a file for it that is new whenever something in it is.
    struct Scene {
        QString file, ground; // ground: is the same as long as somebody can stay where they stand
        QStringList places, said;
        QString refused; // why there is nothing to see
        std::optional<Ray::Goal> spot = {}; // if the place is not one of these
    };
    std::function<Scene(const QJsonArray& bodies, const QString& of, const QString& place)> scene; // the hour can depend on the place
    std::function<QStringList(const QJsonArray& bodies, const QString& of)> places; // the same without a file: where one can go there, or nothing
    // A folder with pictures of the bodies that have one now, as ID.png, or
    // nothing. same: those that are as they were before anybody stated anything.
    std::function<QString(const QString& seed, const QJsonArray& bodies, const QStringList& same)> pictures;
    // Draws the figure of a body from all that is known now. A reason, or nothing and the file.
    std::function<QString(const QJsonObject& now, const QString& of, QString& png)> snapshot;
    // What the map of a surface is based on, in sentences. A reason why there is none, or nothing.
    std::function<QString(const QJsonArray& bodies, const QString& of, QString& said)> surface;
    // Draws a body large, and tells when it is there. A reason, or nothing.
    std::function<QString(const QJsonArray& bodies, const QString& of)> paint;

    Line();
    QString begin(const QString& system); // a seed or a file. Returns a reason, or nothing
    // A line from somebody. True unless it was refused. pane: which one sent it, if nobody typed it.
    bool take(const QString& text, const QString& from, const QString& pane = {});
    void cancel(const QString& from); // the command that waits for an answer
    void aside(const QString& text) { if (runs) asides << text; } // what Ray says while a command runs belongs to its entry
    QString here() const { return bodies.empty() || state.at == bodies[0].id ? QString() : state.at; } // where one is, but for the star
    QString prompt() const; // the question of the command that waits, with its options
    // What Tab makes of a line, and the names that are possible if there are several.
    std::pair<std::string, std::vector<std::string>> complete(const std::string& text) const;
    QJsonObject everything() const; // for somebody who has just come
    void renew(); // more pictures of bodies are there
    QJsonObject remembered() const; // the settings
    void remember(const QStringList& remarks); // the settings have been read, and this was wrong with them

  private:
    struct State {
        QString seed = "1", at, sort = "well"; // seed: or the name of a file
        QByteArray file; // what stood in it
        QMap<QString, QString> stated; // "p3.mass" and "2 jupiter"
        bool operator==(const State&) const = default;
    };
    struct Body { QString id, parent, kind; QJsonObject data; };
    QString what(const Body& body) const; // rock planet, star of class G
    struct Ask { QString question, kind; QStringList options; }; // kind: body, property, value, place, or nothing
    enum class Takes { Nothing, Body, Value, Place }; // what a name after it can be
    struct Word {
        QString name, usage, help;
        // What is missing from the words so far, or a question that is empty.
        std::function<Ask(const QStringList&)> missing;
        std::function<QString(const QStringList&, QString& said)> run; // a reason, or nothing
        // What Tab offers though nothing is missing, after these words and the beginning of the next.
        std::function<QStringList(const QStringList&, const QString& start)> more = {};
        Takes takes = Takes::Nothing;
    };
    // Names that people know from a shell, each for words of ours. They are put in before
    // anything else reads a line, and never hide a word of Ray's.
    struct Alias { QString name, words, alone; }; // alone: what follows if nobody says more
    static const std::vector<Alias>& aliases();
    static void unalias(QStringList& all);
    static QString helpOf(const Word& word);  // with its other names
    std::vector<Word> words;
    const Word* find(const QString& name) const;
    State state;
    // What undo takes back: another state, or what somebody did with a mapping.
    struct Past { State state; std::optional<MappingEdits::Step> mapping = {}; };
    std::vector<Past> before;
    // How everybody looks at it. It changes nothing, so undo leaves it alone.
    Filter filter;
    QStringList passing; // the bodies that the filter lets through
    double from = 0;     // columns of the figure before the ones that show
    QString look(const std::function<void()>& other, QString& said); // change it, and tell what is new
    void letThrough();
    QString table(const State& of, const QString& at) const;
    QStringList allProperties() const;
    std::vector<Body> bodies;
    QJsonArray about;                      // lines of the data that speak of the whole system
    QMap<QString, QMap<QString, QJsonObject>> first; // by seed: the bodies before anybody stated anything
    QJsonArray signs;                      // toward what lies beyond it, or nothing
    std::optional<quint64> signsOf;        // the seed that they belong to
    QJsonObject worlds;                    // where Ray can go: the places by body
    QString plates;
    QString told;  // the body that Ray shows, as everybody has heard
    Scene world;   // of the body that Ray can show
    QString place; // the last one that somebody went to
    Ray::Goal goal() const; // that place in the scene
    QMap<QString, QStringList> been; // by seed and body: the spots that somebody went to, the last one first
    Mappings mappings; // also those that are not saved
    MappingEdits edits;
    void choose(const QString& mapping);
    void findMappings();
    QStringList explained; // what was said about it
    QStringList news;      // for people, once a command is done
    void explain();        // what is new about it
    void follow();         // Ray shows the world as it is now
    void findPlates();
    QMap<QString, QStringList> properties; // by kind
    QStringList history, waiting; // waiting: the words of a command that lacks something
    QString question, last;
    Ask asked;

    const Body* body(const QString& id) const;
    QStringList ids() const;
    QStringList near(const QString& of) const; // what circles it, by short names
    QStringList idsFromHere() const;      // and then all
    QStringList reachable() const;        // the bodies that Ray can show
    // One lookup for all words, and for Tab. A whole name (p4.m1, p12.water) means the same
    // everywhere. Any other goes from the body one looks at: a value of it, what circles it,
    // a place there. "." is the body itself, ".." what it circles, and / goes on from there.
    QString step(const QString& from, const QString& name) const;
    QString reach(const QString& name) const; // the body, or nothing
    bool has(const QString& id, const QString& property) const;
    bool mapped(const QString& id) const; // it has a map, so why BODY.map has an answer
    QString whole(QStringList& all) const;    // puts the whole names in. A reason, or nothing
    QStringList offers(Takes takes, const QString& start) const;
    QStringList names() const;            // of all commands, those of Ray too
    QMap<QString, QString> kept() const;  // the files in systems, by a short name
    std::vector<QJsonObject> values() const;
    // Lists (lists.cpp). offered: the names of a kind, for the list and for Tab alike.
    static const std::vector<std::pair<QString, QString>>& lists(); // each with what it is
    QStringList offered(const QString& what, const QString& at = {}) const;
    QStringList listsHere() const;        // those first that have something here
    QString list(const QString& of, QString& said);
    std::vector<std::pair<QString, QString>> kinds() const; // find.cpp: names for conditions
    QString findBodies(QStringList asked, QString& said);
    QString around(const QString& id, QString& said);
    QString allValues(const QString& id, QString& said);
    QString tree(const QString& id, bool all, QString& said);
    QString search(const QString& text, QString& said);
    static bool major(const Body& body); // has a line of its own in a tree
    // Rows as the answer. A click on one sends the command of the same place in clicks.
    void rowsAre(const QString& summary, const QStringList& columns, const std::vector<QStringList>& rows, const QStringList& clicks, int first, QString& said);
    QString change(const State& next, QString& said); // works it out, and keeps it if that went well
    Ran make(const State& of, const QStringList& more = {}) const;
    static QString read(State& to, const QString& file);
    static QStringList split(const QString& text);
    QJsonArray data() const;
    static QString text(const Body& of, const QString& property);
    QString now(const QString& id, const QString& property) const;
    // What one asks for first, where these bodies have another value than before.
    QStringList differences(const std::vector<Body>& old, const QStringList& of, const QString& without = {}) const;
    QStringList causes(const QString& id, const QString& property) const;
    QJsonObject json() const;
    void ask(const Ask& next);
    // typed: what somebody wrote, unless it answered a question. trouble: why it cannot be done.
    bool finish(const QStringList& all, const QString& from, const QString& pane, const QString& typed, const QString& trouble);
    Entries entries;
    Answer answer; // of the command that runs
    bool runs = false;
    QStringList asides;
    QString outline() const; // the system in a few words
    QString help(const QStringList& about) const;
};
