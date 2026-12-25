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
    bool unsaved = false; // it is not as in its file, or has none yet
    qsizetype begin = 0, end = 0, named = 0; // where it stands in the text of its file, and where its name does
    std::vector<Range> ranges;
    std::vector<Band> bands;
};

// The mappings of a text. faults: file, line, the word, and what is wrong with it. A
// mapping with a fault is left out, and so is all that follows it in its file.
std::vector<Mapping> readMappings(const QString& text, const QString& file, QStringList& faults);
// The same as text, from ( to ).
QString written(const Mapping& mapping);
// Whether there are remarks in a piece of such a text.
bool hasRemarks(const QString& text);

// Those that come along, and the user's own from another folder. An own one of the same
// name stands before the other. edits.h changes them, and writes the user's files.
struct Mappings {
    std::vector<Mapping> all;
    QStringList faults;
    Mappings(const QString& ours, const QString& own);
    Mappings() = default;
    const Mapping* find(const QString& name) const;
    QStringList names() const;
    QJsonArray json() const;
};
