#pragma once
#include <QJsonArray>
#include <QKeySequence>
#include <QString>
#include <QStringList>
#include <functional>
#include <limits>
#include <string>
#include <utility>
#include <vector>

// All commands and keys of Ray in one table. Scripts, the prompt in the
// terminal, key presses, Developer controls, the help and the tables in
// docs/scene-controls.md take them from here. Needs no window and no Vulkan.
namespace commands {

inline constexpr int epochTokenLimit = 128 * 1024; // encoded epoch-spheres payload

// What the viewer has at the moment, for what works where.
struct Here {
    bool editor = false, exporting = false, walking = false, viewpoints = false;
    bool land = false, planet = false, landscape = false; // ground without end, a ball of it, and light through air
    bool levels = false, room = false, physics = false, tracks = false, lampMemory = false;
    bool capture = false, surface = false, addedCaustics = false; // a Gaussian PLY and what came with it
    std::vector<std::pair<QString, QString>> own; // keys of the scene itself, and what they do
};
struct Place {
    const char* text;
    bool (*here)(const Here&);
};

enum class Type { Switch, Number, Whole, Word };
struct Argument {
    static constexpr double any = std::numeric_limits<double>::infinity();
    const char* name;
    Type type = Type::Number;
    double least = -any, most = any; // of a word, the length
    bool optional = false;
    const char* ending = nullptr; // of a file
    const char *label = nullptr, *help = nullptr; // where it has a control of its own
    bool lenient = false; // a script may send anything, and what is no number means the default
    QString (*wrong)(const QString&) = nullptr; // with a word that has a form of its own, or nothing
    QStringList (*choices)() = nullptr;         // what Tab offers for a word
};

// A press runs the command. It can switch an argument over, move it by a step
// or set it, while the others stay as they are.
struct Key {
    const char* key; // as in "Ctrl+R"
    const char* label; // for the display, short. Empty leaves the key out there
    int argument = -1;
    double step = 0;
    const char* fixed = nullptr;
    const Place* where = nullptr;
    bool held = false; // while walking, or not a single press: listed, and handled elsewhere
};

struct Command {
    const char *name, *group;
    const char* label; // of a control or menu
    const char* help;  // one sentence
    std::vector<Argument> arguments;
    const char* example; // as typed. Without one, only its keys work
    std::vector<Key> keys;
    const Place* where = nullptr;
    const char* more = nullptr; // what else a tooltip or help says
    bool together = false;      // all optional arguments or none
};

const std::vector<Command>& table();
const Command* find(const QString& name);
const Command& get(const char* name); // that is in the table
const Argument& argument(const char* command, int index);
QStringList names(); // of what can be typed

// Why a command cannot run in any scene, or nothing.
QString refusal(const QJsonArray& args);
// Why a command that is right had no effect here.
QString noEffect(const QJsonArray& args, const Here& here);
struct Parsed {
    QJsonArray args;
    QString error;
};
// "exposure -1 off" becomes ["exposure",-1,false]. Quotes hold words together.
Parsed parse(const QString& line);
// What Tab makes of a line, and the names it could mean if there are several.
std::pair<std::string, std::vector<std::string>> complete(const std::string& line);

struct Press {
    const Command* command = nullptr;
    const Key* key = nullptr;
    explicit operator bool() const { return command; }
};
Press pressed(const QKeySequence& key, const Here& here);
// In the window of the picture, alone or with Shift. Keys with Ctrl or Alt
// belong to the session and to the menus. Shift is held to run, so on foot a key
// that has no meaning of its own with it counts as the plain one.
Press pressedInView(QKeyCombination key, const Here& here);
// Whether a press there means a plain key that the scene itself has given a
// meaning, by the same rule.
bool meansPlain(QKeyCombination key, Qt::Key plain, const Here& here);
// The command of a key press, from the arguments that hold now. Empty if there are too few.
QJsonArray pressArguments(const Press& press, const QJsonArray& now);
QList<QKeySequence> shortcuts(const char* name); // Enter is on the keyboard twice

// For controls: "Walk through the scene (F7)", and the tooltip. An argument
// with a control of its own has both too.
QString title(const char* name);
QString title(const char* name, int argument);
QString tooltip(const char* name);
QString tooltip(const char* name, int argument);

QString usage(const Command& c); // exposure STOPS [ADAPTS]
// Answers "help" and "help exposure", and nothing else.
QString help(const QString& line, int width);
// What the prompt answers to a line. `run` returns why a command did nothing.
QString answer(const QString& line, int width, const std::function<QString(const QString&)>& run);
QString everything(int width);
QString keyLine(const Here& here); // for an output that only scrolls
// The keys that work here, in groups. The last groups go when the height is low.
std::vector<std::string> keyBlock(const Here& here, int width, int height, bool color);
QString markdown(); // the tables of docs/scene-controls.md

} // namespace commands
