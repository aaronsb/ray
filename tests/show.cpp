// The names of the views and the numbers that the shaders know them by.
#include "../src/apps/ray/show.h"

#include <QFile>
#include <QRegularExpression>
#include <map>

int main(int argc, char** argv) {
    int bad = 0;
    const auto check = [&](bool ok, const QString& what) {
        if (!ok) printf("wrong: %s\n", qPrintable(what)), ++bad;
    };
    const std::map<QByteArray, Show> views{{"", Show::Picture},       {"blocks", Show::Blocks}, {"detail", Show::Detail}, {"tiles", Show::Tiles},     {"rays", Show::Rays},
                                           {"shadows", Show::Shadows}, {"depth", Show::Depth},   {"focus", Show::Focus},   {"patches", Show::Patches}, {"bounce", Show::Bounce}};
    check(views.size() == std::size(showNames), "every view has a name");
    for (const auto& [name, view] : views) check(showNamed(name) == view, "the view of " + name);
    for (const char* name : {"Blocks", "block", "rays ", "picture", "1"}) check(!showNamed(name), QString("no view is called %1").arg(name));

    QFile file(argc > 1 ? argv[1] : "shaders/includes/show.glsl");
    check(file.open(QIODevice::ReadOnly), "the list of the shaders is there");
    std::map<QByteArray, uint32_t> known;
    // As in: const uint showBlocks = 1u, showDetail = 2u;
    for (const auto& m : QRegularExpression("\\bshow([A-Z]\\w*) = (\\d+)u").globalMatch(QString::fromUtf8(file.readAll()))) known[m.captured(1).toLower().toUtf8()] = m.captured(2).toUInt();
    // The light field draws the last two, so the shaders have no number for them.
    check(known.size() == size_t(Show::Patches) - 1, "the shaders know each view that they paint");
    for (const auto& [name, number] : known) check(showNamed(name) == Show(number), "the number of " + name);
    return bad != 0;
}
