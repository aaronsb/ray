#pragma once
#include <QJsonArray>
#include <QString>
#include <QStringList>
#include <vector>

// Which light becomes which color of the screen. A file holds one mapping, or several:
//   (mapping near-infrared "Near infrared, compressed"
//     (note "The long end stays red.")
//     (range (from 700 1000) (to 450 640)))
//   (mapping h-alpha "Hydrogen alpha alone"
//     (band (at 656.28) (width 1) (falloff 0) (to 610)))
// All in nanometers. What follows ; on a line is a remark.
struct Mapping {
    struct Range { double from[2], to[2]; };
    struct Band { double at, width, falloff, to; }; // falloff: on both sides, beyond the width
    QString name, title, note, file; // note: a sentence for people, or empty
    bool own = false; // of the user, and not one that comes along
    std::vector<Range> ranges;
    std::vector<Band> bands;
};

// The mappings of a text. faults: file, line, the word, and what is wrong with it. A
// mapping with a fault is left out, and so is all that follows it in its file.
std::vector<Mapping> readMappings(const QString& text, const QString& file, QStringList& faults);

// Those that come along, and the user's own from another folder. An own one of the same
// name stands before the other. Nothing is ever written.
struct Mappings {
    std::vector<Mapping> all;
    QStringList faults;
    Mappings(const QString& ours, const QString& own);
    Mappings() = default;
    const Mapping* find(const QString& name) const;
    QStringList names() const;
    QJsonArray json() const;
};
