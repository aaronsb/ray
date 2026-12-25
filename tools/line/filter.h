#pragma once
#include <QJsonObject>
#include <QJsonValue>
#include <QString>
#include <QStringList>
#include <vector>

// Which bodies somebody wants to see: "class=ice", "mass>1", "air", "air moons>0".
// All conditions have to hold. A name alone means that there is some of it.
class Filter {
  public:
    // A reason, or nothing. `names` are the properties that bodies can have.
    QString read(const QStringList& words, const QStringList& names);
    bool empty() const { return conditions.empty(); }
    QString text() const;
    // A word means a value that is just that, or if there is none, those that contain it.
    QStringList passing(const std::vector<QJsonObject>& bodies) const;
    static bool some(const QJsonValue& value); // whether there is some of it
    // The conditions that can begin like this: the names, and after a name in words its values here.
    static QStringList offers(const QString& start, const QStringList& names, const std::vector<QJsonObject>& bodies);

  private:
    struct Condition { QString name, sign, value; };
    std::vector<Condition> conditions;
};
