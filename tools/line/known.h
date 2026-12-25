#pragma once
#include <QStringList>

// The values that one asks for first: those of the figure's table and of the
// terminal's. All others come after them.
inline const QStringList known{"class", "mass", "radius", "gravity", "orbit", "period", "day", "tilt", "light", "luminosity", "temperature", "balance", "air", "pressure", "water", "age", "moons", "planets"};

inline QStringList knownFirst(const QStringList& all) {
    QStringList some, others;
    for (const auto& name : known)
        if (all.contains(name)) some << name;
    for (const auto& name : all)
        if (!known.contains(name)) others << name;
    return some + others;
}
