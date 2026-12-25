#pragma once
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QProcess>
#include <QSet>
#include <QStringList>
#include <QTemporaryDir>
#include <functional>
#include <memory>
#include <vector>

// The pictures of the bodies. Some come from a folder that somebody drew ahead,
// and tools/plate draws the others while people go on working.
//
// A drawn picture is kept under a name made from all that it was drawn from.
// So one that is late never shows a body as it no longer is, and after an undo
// the earlier ones are there at once.
class Pictures {
  public:
    QString given;                                   // the folder drawn ahead, or nothing
    QString program;                                 // tools/plate, or nothing
    QString first;                                   // a body to draw first, beside the one somebody looks at
    std::function<bool()> watched;                   // whether anybody would see them
    std::function<void()> arrived;                   // folder() has more to show now
    std::function<void(const QString&)> trouble;

    explicit Pictures(const QString& own); // a folder of its own
    ~Pictures() { stop(); }
    // A folder with ID.png for each body that has a picture now. Those missing
    // are drawn, first the body one looks at and what circles it. same: the
    // bodies that are as they were before anybody stated anything.
    QString folder(const QString& seed, const QJsonArray& bodies, const QStringList& same, const QString& at);
    void stop(); // drawing

  private:
    struct Wish { QString id, key; };
    QString own;
    QStringList kept;      // the keys of drawn pictures, the oldest first
    QSet<QString> failed;  // keys that cannot be drawn
    // What is being drawn, by at most four programs that each take a share.
    std::shared_ptr<QTemporaryDir> desk;
    std::vector<std::unique_ptr<QProcess>> hands;
    QHash<QString, QString> pending; // key by id
    QStringList foldersOf(const QString& seed) const;
    void draw(const std::vector<Wish>& wishes, const QJsonArray& bodies);
    void start(const QStringList& ids, const QByteArray& system);
    QString file(const QString& key) const { return own + "/drawn/" + key + ".png"; }
};
