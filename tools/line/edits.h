#pragma once
#include "mapping.h"
#include <QByteArray>
#include <QMap>
#include <optional>

// Changes mappings, and writes those of the user. One that comes along stays as it is:
// an edit of it goes into a copy. An edit counts at once, and `save` writes it.
//
// Nothing gets lost in a file. It is written whole or not at all, what else stands in it
// stays word for word, and a file with a fault, or remarks that would go, is refused.
class MappingEdits {
  public:
    // What undo needs: how it was, and what has become of the files.
    struct File { QString path; std::optional<QByteArray> was, is; }; // nothing: there is none
    struct Draft { Mapping mapping; QString form; }; // form: what stood in the file when the edit began, or nothing
    struct Step {
        QMap<QString, Draft> drafts;
        std::vector<File> files;
        QString chosen, then; // the chosen mapping before and after
        QString what;         // for people
    };
    QString folder; // of the user's own

    // Lays what is not saved over those that have been read.
    void over(Mappings& read) const;
    // The words after `mapping`. A reason why not, or nothing. chosen changes if another one is looked at now.
    QString run(const QStringList& words, const Mappings& now, QString& chosen, QString& said, Step& step);
    QString back(const Step& step); // a reason, or nothing
    // What can come after these words, and what to ask for it. No question: they are complete.
    struct Next { QString question; QStringList options; };
    static Next next(const QStringList& words, const Mappings& now);

  private:
    QMap<QString, Draft> drafts;
    QString begin(const QString& name, const Mappings& now, Draft& draft) const;
    QString edit(const QStringList& words, const Mappings& now, QString& chosen, QString& said);
    QString copy(const QString& name, const QString& to, const Mappings& now, QString& chosen, QString& said);
    QString save(const QString& name, const Mappings& now, QString& said, Step& step);
    QString rename(const QString& name, const QString& to, const Mappings& now, QString& chosen, QString& said, Step& step);
    QString remove(const QString& name, const Mappings& now, QString& chosen, QString& said, Step& step);
    QString fresh(const QString& name, const Mappings& now) const; // why it cannot be the name of another one
    QString free(const QString& name, const Mappings& now) const;  // name-2, or the next one that is free
};
