#pragma once
#include <QJsonArray>
#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <vector>

// The history for people: one entry for each command, with a summary, and with
// details that somebody can open. What a control in a pane does is an entry as
// well, and while a hand moves it, the same entry changes.
//
// As JSON: id, by (the name of a pane, or nothing if it was typed), command,
// typed (what somebody wrote, if the command says it with whole names),
// summary, more (how many values the summary leaves out), notes, refused, details,
// open (it is read rather than looked up), view (it changes nothing but what one
// looks at, so only `lines all` shows it) and done (false while it still runs).
// details: text, or columns and rows, of which the `first` ones matter most,
// clicks, the command that a click on each row sends, and commands, to copy.
struct Answer {
    QString summary, refused;
    QStringList notes;
    QJsonObject details;
    int more = 0;
    bool open = false;
    QStringList setting; // its name, its value before, and its value now

    // What a command says as text, for those that have nothing better.
    void read(const QString& said);
};

class Entries {
  public:
    // Each returns the entry as it is now.
    QJsonObject begin(const QStringList& words, const QString& command, const QString& pane, const QString& typed);
    QJsonObject end(const Answer& answer);
    const QJsonArray& all() const { return kept; }
    // As text, for a terminal. id 0: the last one with details.
    QString text(int id) const;
    static QString text(const QJsonObject& entry);
    // What one line says about an entry, below the command or in its place.
    static QString line(const QJsonObject& entry);

  private:
    QJsonArray kept;
    QString word; // of the entry that runs
    int at = -1, count = 0;
};

// A value as a table shows it, with its unit. A star is measured by the sun, and in km.
QString shownValue(const QJsonObject& body, const QString& name);

// Which values of the bodies are others now, as an answer. first: the bodies that
// matter most. stated: "star.mass" if somebody has just stated it.
Answer compared(const QJsonArray& before, const QJsonArray& now, const QStringList& first, const QString& stated = {});
