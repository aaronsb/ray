#pragma once
#include <QMap>
#include <QString>
#include <QStringList>
#include <functional>
#include <vector>

// What the navigator remembers from one time to the next, in one text file: a name
// and its value on each line. Somebody may edit it by hand, so whatever this program
// does not understand stays in it, word for word, and so do remarks after #.
class Settings {
  public:
    struct Known {
        QString name, usage, help;
        QStringList options; // of its first word, for Tab
        bool quiet = false;  // a window sets it by itself, so it is no command that somebody gave
        std::function<QString(const QStringList& words)> wrong; // a reason, or nothing
        QString usual;       // what holds as long as nobody has set it
    };
    static const std::vector<Known>& known();
    static const Known* find(const QString& name);
    static QString holds(const QString& name, const QString& value); // the value, or the usual one
    static QString text(const QString& name, const QString& value); // a short line for people
    // $SPLATIVERSE_SETTINGS, or splativerse in the user's folder for settings.
    static QString usual();

    explicit Settings(const QString& folder);
    QString folder() const { return at; }
    QString file() const { return at + "/navigator"; }
    // Reads the file. What it says it could not use, and why, by line.
    QStringList read();
    QString value(const QString& name) const { return values.value(name); }
    const QMap<QString, QString>& all() const { return values; }
    // A reason why not, or nothing. An empty value forgets it.
    QString set(const QString& name, const QString& value);
    bool waits() const { return !changed.isEmpty(); }
    // Takes in what somebody else has written meanwhile, puts the changes there, and
    // writes the file whole or not at all. A reason, or nothing.
    QString write();

  private:
    struct Line { QString raw, name; }; // name: of a setting that counts, or empty
    QString at;
    std::vector<Line> lines;
    QMap<QString, QString> values;
    QStringList changed; // since the last writing
    QStringList parse(const QString& text);
};
