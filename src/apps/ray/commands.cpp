// The table of commands and keys, what a typed line and a key press make of
// it, and the texts that come from it.
#include "commands.h"
#include "closest.h"
#include "display_optics.h"
#include "columns.h"
#include "place.h"
#include "scene_files.h"
#include <QJsonDocument>
#include <QKeyCombination>
#include <QRegularExpression>
#include <algorithm>
#include <cmath>
#include <tuple>

namespace commands {
namespace {
constexpr double any = Argument::any;
// The least number above zero, which reads as "more than 0".
constexpr double positive = std::numeric_limits<double>::denorm_min();
constexpr double maxInt = std::numeric_limits<int>::max();

const Place views{"with viewpoints, in a capture or in the projection room", [](const Here& h) { return h.viewpoints || h.capture || h.room; }};
const Place notRoom{"outside the projection room", [](const Here& h) { return !h.room; }};
const Place onFoot{"while walking", [](const Here& h) { return h.walking; }};
const Place overLand{"while walking on a land", [](const Here& h) { return h.walking && h.land; }};
const Place land{"on a land", [](const Here& h) { return h.land; }};
const Place notOnFoot{"when not walking", [](const Here& h) { return !h.walking; }};
const Place planet{"on a planet", [](const Here& h) { return h.planet; }};
const Place landscape{"in a landscape", [](const Here& h) { return h.landscape; }};
const Place lampMemory{"with glowing spheres and no physics", [](const Here& h) { return h.lampMemory; }};
const Place noPhysics{"outside physics scenes", [](const Here& h) { return !h.physics; }};
const Place noGeometry{"outside physics scenes and captures with a surface", [](const Here& h) { return !h.physics && !h.surface; }};
const Place room{"in the projection room", [](const Here& h) { return h.room; }};
const Place meshes{"outside captures and the projection room", [](const Here& h) { return !h.capture && !h.room; }};
const Place geometry{"in a capture with a surface or physics", [](const Here& h) { return h.capture && (h.surface || h.physics); }};
const Place addedCaustics{"in a capture with a surface and caustics", [](const Here& h) { return h.capture && h.surface && h.addedCaustics; }};
const Place levels{"in scenes with many copies of a mesh", [](const Here& h) { return h.levels; }};
const Place tracks{"in scenes with tracks", [](const Here& h) { return h.tracks; }};
const Place physics{"in physics scenes", [](const Here& h) { return h.physics; }};
const Place capturePhysics{"in a capture with physics", [](const Here& h) { return h.capture && h.physics; }};
const Place editor{"in the editor", [](const Here& h) { return h.editor; }};

Argument onOff() { return {"on/off", Type::Switch}; }
Argument toggle(const char* name) { return {name, Type::Switch}; }
Argument number(const char* name, double least = -any, double most = any) { return {name, Type::Number, least, most}; }
std::vector<Argument> epochArguments(bool pair) {
    std::vector<Argument> args{number("REQUEST",1,9007199254740991.),number("SCENE",1,9007199254740991.),number("FROM",-1e12,1e12),number("TO",-1e12,1e12),
        number("X"),number("Y"),number("Z"),number("R",0,1e6),number("G",0,1e6),number("B",0,1e6),
        number("INTENSITY",0,1e6),number("AMBIENT",0,1e6),number("RADIUS",0,90)};
    if (pair) args.insert(args.end(), {number("X2"), number("Y2"), number("Z2"),
        number("R2",0,1), number("G2",0,1), number("B2",0,1), number("INTENSITY2",0,1000)});
    args.push_back({"SKY_BASE",Type::Number,-1e12,1e12,true});
    for (const char* axis : {"XX","XY","XZ","YX","YY","YZ","ZX","ZY","ZZ"})
        args.push_back({axis,Type::Number,-1.000001,1.000001,true});
    return args;
}
Argument whole(const char* name, double least, double most) { return {name, Type::Whole, least, most}; }
Argument word(const char* name, double least = 0) { return {name, Type::Word, least}; }
Argument file(const char* ending) { return {"FILE", Type::Word, 0, any, false, ending}; }
Argument address() {
    Argument a = word("ADDRESS");
    a.wrong = [](const QString& text) {
        std::string why;
        return ::Place::read(text.toStdString(), &why) ? QString() : QString::fromStdString(why);
    };
    return a;
}
// How the exposure is found. These words may stand in front of the stops.
QStringList meters() { return {"eye", "camera", "fixed"}; }
Argument stops() {
    Argument a = number("STOPS", -10, 16);
    a.choices = meters;
    return a;
}
Argument scene() {
    Argument a = word("NAME", 1);
    a.choices = [] { return sceneNames(QDir(QStringLiteral(RAY_SCENE_DIR))); };
    return a;
}
QStringList hudModes() { return {"off", "minimal", "full", "maximum", "solid", "translucent"}; }
Argument hudMode() {
    Argument a = word("MODE");
    a.choices = hudModes;
    a.wrong = [](const QString& text) { return hudModes().contains(text) ? QString() : "Choose " + hudModes().join(", ") + "."; };
    return a;
}
Argument opticsProfile() {
    Argument a = word("PROFILE");
    a.choices = DisplayOptics::profiles;
    a.wrong = [](const QString& text) {
        return DisplayOptics::profiles().contains(text) ? QString() : "Choose " + DisplayOptics::profiles().join(", ") + ".";
    };
    return a;
}
Argument landing() {
    Argument a = word("LANDING");
    a.choices = [] { return QStringList{"surface"}; };
    a.wrong = [](const QString& text) { return text == "surface" ? QString() : QString("The only landing mode is surface."); };
    return a;
}
Argument falling() {
    Argument a = word("THING");
    a.wrong = [](const QString& text) {
        return QStringList{"ball", "box", "teapot", "lamp", "nothing"}.contains(text) ? QString() : QString("THING must be ball, box, teapot, lamp or nothing.");
    };
    return a;
}
Argument thrown() {
    Argument a = word("THING");
    a.wrong = [](const QString& text) {
        return QStringList{"ball", "box", "teapot", "lamp"}.contains(text) ? QString() : QString("THING must be ball, box, teapot or lamp.");
    };
    return a;
}
Argument optional(Argument a) { return a.optional = true, a; }
Argument lenient(Argument a) { return a.lenient = true, a; }
Argument control(Argument a, const char* label, const char* help) { return a.label = label, a.help = help, a; }
Key held(const char* key, const char* label, const Place* where) { return {key, label, -1, 0, nullptr, where, true}; }
} // namespace

const std::vector<Command>& table() {
    static const double beforeBillion = std::nextafter(1e9, 0.);
    static const std::vector<Command> all{
        {"viewpoint", "view", "Viewpoint", "Jump to a named viewpoint of the scene, or to home, where it started.",
         {word("NAME", 1)}, "viewpoint home", {{"Home", "start view", 0, 0, "home", &views}}},
        {"walk", "view", "Walk through the scene", "Walk through the scene, or return to its camera path.",
         {onOff()}, "walk on", {{"F7", "walk", 0}, held("Esc", "free pointer", &onFoot)}, &notRoom,
         "W, A, S and D walk, the mouse looks around, Space jumps and Shift runs. In flight Space rises, Ctrl sinks, and Q and E roll. Esc frees the pointer. Hold the pointer button over empty space to switch between picking and mouse look. Lamps and other tracks keep moving."},
        {"stride", "view", "Stride", "Go on walking or flying without a key: forward, right and up as shares of full speed, and whether to run.",
         {number("FORWARD", -1, 1), number("RIGHT", -1, 1), number("UP", -1, 1), toggle("RUN")}, "stride 1 0 0 on",
         {held("W A S D or arrows", "walk", &onFoot), held("Shift", "run", &onFoot), held("Space", "jump or rise", &onFoot), held("Ctrl", "sink", &onFoot), held("Q E", "roll", &onFoot)}, &onFoot},
        {"fly", "view", "Fly", "Start or end flight.",
         {}, "fly", {held("Space twice", "fly or land", &overLand)}, &overLand},
        {"superhero", "view", "Superhero mode", "Land by touching the ground and take off with Space held down, on a land or a planet.",
         {onOff()}, "superhero off", {}, nullptr,
         "It is on at the start. Walking has a light gait, starts and stops have some weight, and on foot Q and E lean around a corner. In flight they roll only while they are down, and near the ground the horizon levels itself. Without it only Space twice changes between flight and foot, and a roll stays."},
        {"turn", "view", "Turn", "Turn the camera on the spot, in degrees to the left.", {number("DEGREES", -360, 360)}, "turn 90"},
        {"orbit", "view", "Orbit speed", "Circle the target at so many degrees per second.",
         {number("SPEED", -360, 360)}, "orbit -20", {}, nullptr, "Negative speed reverses direction. Zero stops the orbit."},
        {"distance", "view", "Distance", "Set the distance from the eye to the target in scene units.", {number("UNITS", .001, 1e6)}, "distance 6"},
        {"target", "view", "Target", "Set the point that the camera looks at and circles.",
         {number("X", -1e8, 1e8), number("Y", -1e8, 1e8), number("Z", -1e8, 1e8)}, "target 0 1 0"},
        {"goto", "view", "Go to an address", "Go to a place on the planet and look the same way as there.",
         {address(), optional(landing())}, "goto 1@43.6907387,-10.0435876,500.06,7.59,-5.67", {}, &planet,
         "An address is PLANET@LATITUDE,LONGITUDE,HEIGHT,HEADING,PITCH. North, east and up are positive, HEADING is clockwise from north, and all angles are in degrees. "
         "HEIGHT is in meters above the zero level of the planet, not above its ground. HEADING and PITCH may be left out, and PLANET@ too on planet 1. Append surface to land above the local ground, current or sea. An orbit ends, and all tracks pause unless you walk."},
        {"fly-to", "view", "Fly to an address", "Follow a curved route on this planet. Escape stops here.",
         {address(), optional(landing())}, "fly-to 1@43,-10,500,0,-12", {}, &planet,
         "Append surface to end above the local ground, current or sea. The route uses camera time and keeps the command line available."},
        {"pose", "view", "Cartesian pose", "Set the world position, forward and up vectors and focal length in millimetres.",
         {number("X", -1e15, 1e15), number("Y", -1e15, 1e15), number("Z", -1e15, 1e15),
          number("FX", -2, 2), number("FY", -2, 2), number("FZ", -2, 2),
          number("UX", -2, 2), number("UY", -2, 2), number("UZ", -2, 2),
          number("FOCAL", 5, 500), optional(number("SECONDS", 0, 3600))},
         "pose 0 90000000 0 0 0 -1 0 1 0 30 6", {}, nullptr,
         "Requires a planet frame without ground. Append a duration to turn and fly there. Escape stops here."},
        {"stop-flight", "view", "Stop here", "Keep the current camera pose during a flight.", {}, "stop-flight", {}, &planet},
        {"copy-address", "view", "Copy the address", "Put the address of the camera on the clipboard, for goto, and write it into the terminal.",
         {}, "copy-address", {{"F3", "copy address"}}, &planet},
        {"exposure", "view", "Exposure", "Correct the brightness in stops, and say whether the exposure adapts to the light.",
         {control(stops(), "Exposure in stops", "Darker or brighter by hand. Each stop halves or doubles the light."),
          control(optional(toggle("ADAPTS")), "Automatic exposure",
                  "Rises under trees and at night, and falls in the glare of noon. Without it the exposure stays at ordinary daylight.")},
         "exposure -1", {{"[", "darker", 0, -.5}, {"]", "brighter", 0, .5}, {"F10", "automatic exposure", 1}}, &landscape,
         "While it adapts, more than 4 stops count as 4. exposure eye adapts to the whole picture, exposure camera mostly to its middle, and exposure fixed not at all, each with the stops after it if you like. exposure alone says how it is now."},
        {"optics", "view", "Display optics", "Choose clear, eye or lens and switch the wet lens on or off independently.",
         {opticsProfile(),onOff()}, "optics lens off", {}, nullptr,
         "The request stays across scene changes. Check whereami for support and the active settings."},
        {"windscreen", "view", "Windscreen sound", "Switch windscreen sound on or off independently of the display optics.",
         {onOff()}, "windscreen on", {}, nullptr,
         "Off by default. Check whereami for audio support and the active setting."},
        {"resolution", "view", "View resolution", "Show render and display pixels, or resize the view with optional magnification.",
         {optional(whole("WIDTH", 1, 8192)), optional(whole("HEIGHT", 1, 8192)), optional(number("SCALE", 1, 8))}, "resolution 1280 1024 1.5", {}, nullptr,
         "Width alone preserves the aspect ratio. Scale defaults to 1. Query again after the desktop applies the resize."},
        {"pointer-ease", "view", "Pointer easing", "Set mouse look and orbit easing in milliseconds. Omit MS to restore the local preference.",
         {optional(whole("MS",0,20))}, "pointer-ease 6"},
        {"keys", "view", "Keys", "Print the active Ray shortcuts.", {}, "keys"},
        {"record", "files", "Record movie", "Start a named MP4 and camera log, inspect status or stop and finalize.",
         {word("NAME")}, "record journey"},
        {"barrier", "view", "Command barrier", "Echo a token after earlier viewer commands have returned.",
         {word("TOKEN")}, "barrier ready"},
        {"overlay", "view", "Viewer overlay", "Choose navigation for pose and timecode or standpoint for surface regions.",
         {word("LAYER"),onOff()}, "overlay standpoint on"},
        {"whereami", "view", "Camera pose", "Print the live camera frame, position, orientation, field of view, lens and any nearby surface placements as JSON.",
         {}, "whereami"},
        {"view-sample", "view", "Rendered camera", "Print the camera of the last completed render as JSON.",
         {}, "view-sample"},
        {"restore-view", "view", "Restore camera", "Apply a rendered camera sample in this scene, encoded as URL-safe base64.",
         {word("TOKEN")}, "restore-view TOKEN"},
        {"epoch-sun", "view", "Preview primary light", "Preview a world-space sun and anchored waves at an explicit epoch.",
         epochArguments(false),
         "epoch-sun 1 1 0 60 0 0 1 1 1 1 2 0.15 0.27", {}, nullptr, "Optional sky arguments give the loaded epoch and three columns rotating world directions into the loaded far-light frame.", true},
        {"epoch-lights", "view", "Preview two lights", "Preview both world-space directional lights together at an explicit epoch.",
         epochArguments(true), "epoch-lights 1 1 0 60 0 0 1 1 1 1 2 0.15 0.27 1 0 0 1 0.8 0.6 0.5", {}, nullptr, "Optional sky arguments give the loaded epoch and three columns rotating world directions into the loaded far-light frame.", true},
        {"epoch-spheres", "view", "Preview surface sky", "Update lights, the star field and loaded distant spheres together.",
         {number("ID",1,9007199254740991.),number("SCENE",1,9007199254740991.),number("FROM",-1e12,1e12),
          number("TO",-1e12,1e12),word("TOKEN",1)},
         "epoch-spheres 1 1 0 60 TOKEN", {}, nullptr, "TOKEN is a URL-safe base64 JSON surface frame."},
        {"epoch-focus", "view", "Follow a rotating focus", "Preview the orientation and light of the loaded distant focus with the camera attached.",
         {number("REQUEST",1,9007199254740991.),number("SCENE",1,9007199254740991.),number("FROM",-1e12,1e12),number("TO",-1e12,1e12),
          word("ID",1),number("CX",-1e16,1e16),number("CY",-1e16,1e16),number("CZ",-1e16,1e16),
          number("RADIUS",1,1e13),number("SCALE",1e-12,1e12),number("X",-2,2),number("Y",-2,2),number("Z",-2,2),number("TURN",-1e6,1e6),
          number("LX"),number("LY"),number("LZ"),number("STRENGTH",0,1e9),optional(word("TOKEN",1))},
         "epoch-focus 1 1 0 60 globe 0 0 10000000 500 1000 0 1 0 90 1 0 0 0.5", {}, nullptr,
         "Optional TOKEN gives a URL-safe base64 JSON optical sheet replacement for this frame."},
        {"site-sample", "view", "Terrain sample", "Read camera and five terrain heights within 100 m and any nearby surface placements as JSON.",
         {}, "site-sample"},
        {"highlight", "view", "Highlight a body", "Select a named distant body without moving. Omit the name to clear.",
         {optional(word("NAME"))}, "highlight p12"},
        {"hud", "view", "Camera HUD", "Cycle the camera readout and control hints.",
         {optional(hudMode())}, "hud full", {{"F11", "cycle HUD"}}, nullptr,
         "Choose off, minimal, full or maximum. Solid and translucent change the background. Saved pictures stay clean."},
        {"stats", "view", "Show stats on the picture", "Show the running figures in the upper right corner of the picture, or take them away.",
         {optional(onOff())}, "stats on", {{"F2", "stats on the picture", 0}}, nullptr, "Without a value it switches over. Saved pictures never have them."},
        {"lens", "view", "Lens", "Set the focal length in millimeters, and the focus distance and the width of the aperture in scene units.",
         {number("FOCAL", 5, 500), number("FOCUS", .001, 1e6), number("APERTURE", 0, 100)}, "lens 35 6 0.05", {}, nullptr, "An aperture of 0 keeps everything sharp."},
        {"antialias", "view", "Antialias when settled",
         "Refine high-contrast edges and divergent glass paths while the pinhole camera and scene are still.", {onOff()}, "antialias off"},

        {"shadow-cache", "light", "Share shadows between pixels", "Test each lamp from small pieces of surface and trace only near shadow edges.",
         {onOff()}, "shadow-cache on", {{"F4", "shared shadows", 0}}, &notRoom, "Without it every lamp is traced for every pixel. Exports always do that."},
        {"light-memory", "light", "Remember light by lamp place",
         "Keep the bounce light a lamp causes from each place it has been, and blend it as lamps move.",
         {onOff()}, "light-memory on", {{"F5", "light memory", 0}}, &lampMemory},
        {"field-coverage", "light", "Show field coverage", "Color where indirect light is missing, refining or settled.",
         {onOff()}, "field-coverage on", {{"F8", "field coverage", 0}, {"G", "", 0, 0, nullptr, &noGeometry}}},
        {"indirect-light", "light", "Show indirect light", "Show indirect light alone, six times as strong as it is.",
         {onOff()}, "indirect-light on", {{"F9", "indirect light", 0}}},
        {"clear-field", "light", "Clear the light field", "Clear all measured light and measure again.",
         {}, "clear-field", {{"C", "clear field", -1, 0, nullptr, &noPhysics}}},
        {"room-caustics", "light", "Show caustics alone", "Show the caustics and nothing else.",
         {onOff()}, "room-caustics on", {{"V", "caustics alone", 0, 0, nullptr, &room}}, &room},
        {"room-polish", "light", "Polish the metal", "Make the metal sphere smooth, or rough again.",
         {onOff()}, "room-polish on", {{"R", "polished metal", 0, 0, nullptr, &room}}, &room},
        {"room-shift", "light", "Move the glass", "Move the glass sphere, or put it back.",
         {onOff()}, "room-shift on", {{"M", "move the glass", 0, 0, nullptr, &room}}, &room},

        {"show-splats", "splats", "Show meshes as splats", "Place Gaussians on the matte meshes and light them every frame.",
         {onOff()}, "show-splats on", {{"F6", "meshes as splats", 0}}, &meshes,
         "Glass, metal, lamps and simple shapes stay traced. Placing them takes a few seconds."},
        {"splat-count", "splats", "Splats", "Place this many splats on the meshes.",
         {whole("COUNT", 1000, 4000000)}, "splat-count 3000000", {}, nullptr, "More splats show finer pictures and take longer to place, light and draw."},
        {"splat-size", "splats", "Size", "Shrink the splats to see each one.", {number("SIZE", .05, 1)}, "splat-size 0.3"},
        {"splat-geometry", "splats", "Show collision geometry", "Draw the surface of a capture that bodies hit.",
         {onOff()}, "splat-geometry on", {{"G", "collision geometry", 0, 0, nullptr, &geometry}}, &geometry},
        {"splat-caustics", "splats", "Show added caustics", "Draw the caustics that glass bodies add to a capture.",
         {onOff()}, "splat-caustics on", {{"V", "added caustics", 0, 0, nullptr, &addedCaustics}}, &addedCaustics},
        {"splat-levels", "splats", "Splat levels", "Draw distant copies of a mesh as merged splats, and near ones as triangles.",
         {onOff()}, "splat-levels on", {}, &levels},
        {"level-pixels", "splats", "Width of splat levels", "Set where splat levels begin and how many pixels wide their splats are.",
         {lenient(number("NEAR", 0)), number("PIXELS", positive), optional(lenient(number("MARGIN"))), optional(lenient(number("SHARP"))), optional(number("EDGE", positive, 1))},
         "level-pixels 0 1.5", {}, &levels},

        {"pause-tracks", "tracks", "Pause / resume tracks", "Pause the authored motion, or let it go on.", {}, "pause-tracks", {}, &tracks},
        {"restart-tracks", "tracks", "Restart tracks", "Play the authored motion from the start.", {}, "restart-tracks", {}, &tracks},
        {"seek-tracks", "tracks", "Seek", "Show one moment of the authored motion and stay there.", {number("SECONDS", 0, beforeBillion)}, "seek-tracks 2.5", {}, &tracks},

        {"pause", "physics", "Pause", "Pause the bodies, or let them go on.", {}, "pause", {{"Space", "pause", -1, 0, nullptr, &capturePhysics}}, &physics},
        {"restart", "physics", "Restart", "Play the physics scene from the start.", {}, "restart", {{"R", "restart", -1, 0, nullptr, &capturePhysics}}, &physics},
        {"clear", "physics", "Clear", "Take away all bodies.", {}, "clear", {}, &physics},
        {"reset", "physics", "Reset", "Take away all bodies and return the camera.", {}, "reset", {}, &physics},
        {"call", "physics", "Call", "Run an action of the scene.", {word("ACTION")}, "call batch", {}, &physics},
        {"emit", "physics", "Emit", "Let an emitter of the scene drop its bodies once.", {word("EMITTER")}, "emit chute", {}, &physics},
        {"repeat", "physics", "Repeat", "Let an emitter drop bodies again and again, or stop it.", {word("EMITTER")}, "repeat chute", {}, &physics},
        {"spawn", "physics", "Spawn", "Add one body of the scene.", {word("BODY")}, "spawn lens", {}, &physics},
        {"select", "physics", "Select", "Select a body by its number from 0, or none with -1.", {whole("BODY", -1, maxInt)}, "select 0", {}, &physics},
        {"move", "physics", "Set position", "Move a body, or a mesh in a scene without physics, by its number from 0.",
         {whole("INDEX", 0, maxInt), number("X", -1e8, 1e8), number("Y", -1e8, 1e8), number("Z", -1e8, 1e8)}, "move 0 0 1 0"},
        {"impulse", "physics", "Apply impulse", "Push a body by its number from 0.",
         {whole("BODY", 0, maxInt), number("X", -1e8, 1e8), number("Y", -1e8, 1e8), number("Z", -1e8, 1e8)}, "impulse 0 0 2 0", {}, &physics},

        {"drop", "physics", "Drop a thing", "Drop a ball, a box, a teapot or a lamp in front of the camera, or remove all of them with nothing.",
         {optional(falling())}, "drop ball", {}, &land,
         "THING is ball, box, teapot, lamp or nothing. Without it the first three follow each other."},
        {"toss", "physics", "Throw a thing", "Throw a ball, a box, a teapot or a lamp along the view. While you walk or fly, it also gets your speed.",
         {optional(thrown())}, "toss lamp", {{"B", "throw a thing"}, {"Shift+B", "throw a light", 0, 0, "lamp"}}, &land,
         "THING is ball, box, teapot or lamp. Without it the first three follow each other."},
        {"bodies", "physics", "List the bodies", "Write into the terminal how far away each dropped thing is, how fast it moves and how much simulated time has passed since its drop.",
         {}, "bodies", {}, &land},
        {"throw", "physics", "Throw yourself", "Throw yourself up and ahead, to fall and land on foot. Starts walking if needed.",
         {}, "throw", {{"T", "throw yourself"}}, &land},

        {"scene", "files", "Change the scene", "Open a scene by its name or a part of it, or list the scenes.", {optional(scene())}, "scene pendant", {}, nullptr,
         "A whole name wins over a part. The name of a file works too. Without a name, the terminal lists the scenes by folder and marks the open one."},
        {"scene-view", "files", "Open at a saved view", "Open a scene with a restore-view token applied before the first picture.",
         {word("FILE",1),word("TOKEN",1)}, "scene-view pendant TOKEN"},
        {"set", "files", "Set a variable", "Set a variable of the scene, or a choice by its number from 0, and rebuild the scene.",
         {word("NAME"), number("VALUE")}, "set radius 1.2"},
        {"reload", "files", "Reload from disk", "Load the scene again from its files.", {}, "reload", {{"Ctrl+R", "reload"}}},
        {"save-image", "files", "Save image", "Save the view as PNG.", {file(".png")}, "save-image view.png"},
        {"screenshot", "files", "Quick screenshot", "Save a dated PNG with camera and build details in ray.screenshotDirectory (default Pictures/Screenshots).",
         {}, "screenshot", {{"Ctrl+Shift+P", "screenshot"}}},
        {"export-ply", "files", "Export Gaussian PLY", "Bake the view as Gaussian PLY, or a sweep around the target with so many views and frames for each view.",
         {file(".ply"), optional(whole("VIEWS", 2, 64)), optional(whole("FRAMES", 1, 4096))}, "export-ply sweep.ply 24 64", {}, nullptr, nullptr, true},
        {"cancel-export", "files", "Cancel the export", "Stop the export that is running.", {}, "cancel-export"},

        {"open", "files", "Open", "Open a scene file.", {}, nullptr, {{"Ctrl+O", "open"}}, nullptr, "At the prompt, scene NAME opens one."},
        {"quick-open", "files", "Quick open", "Choose a scene of the folder, in the editor a file of the project.", {}, nullptr, {{"Ctrl+P", "quick open"}}},
        {"previous", "files", "Previous file", "Open the previous scene of the folder.", {}, nullptr, {{"Ctrl+PgUp", "previous"}}},
        {"next", "files", "Next file", "Open the next scene of the folder.", {}, nullptr, {{"Ctrl+PgDown", "next"}}},
        {"new", "files", "New scene", "Start an empty scene.", {}, nullptr, {{"Ctrl+N", ""}}, &editor},
        {"open-folder", "files", "Open folder", "Choose the folder that Explorer shows.", {}, nullptr, {{"Ctrl+Shift+O", ""}}, &editor},
        {"save", "files", "Save", "Save the source file.", {}, nullptr, {{"Ctrl+S", ""}}, &editor},
        {"save-as", "files", "Save as", "Save the source file under another name.", {}, nullptr, {{"Ctrl+Shift+S", ""}}, &editor},

        {"controls", "window", "Developer controls", "Show or hide Developer controls.", {}, nullptr, {{"Ctrl+D", "developer controls"}}},
        {"command-line", "window", "Command palette", "Go to the command line below the menu.", {}, nullptr, {{"Ctrl+Enter", "commands"}}, &editor},
        {"preview", "window", "Preview edits", "Preview the source without saving. An error keeps the picture from before.", {}, nullptr, {{"Ctrl+B", "preview"}}, &editor},
        {"check", "window", "Check scene", "Check the source without starting the scene again.", {}, nullptr, {{"Ctrl+Shift+B", ""}}, &editor},
        {"find", "window", "Find", "Search the source.", {}, nullptr, {{"Ctrl+F", ""}}, &editor},
        {"go-to-line", "window", "Go to line", "Go to a line of the source.", {}, nullptr, {{"Ctrl+G", ""}}, &editor},
        {"source", "window", "Scene source", "Show or hide the source.", {}, nullptr, {{"Ctrl+E", ""}}, &editor},
        {"explorer", "window", "Explorer", "Show or hide Explorer.", {}, nullptr, {{"Ctrl+Alt+P", ""}}, &editor},
        {"full-screen", "window", "Toggle full screen", "Fill the screen, or return to a window.", {}, nullptr, {{"Alt+Enter", "full screen"}}, &editor},
        {"quit", "window", "Quit", "Close Ray.", {}, nullptr, {{"Esc", "quit", -1, 0, nullptr, &notOnFoot}, {"Ctrl+Q", "", -1, 0, nullptr, &editor}}},
    };
    return all;
}

namespace {
QString text(const char* utf8) { return QString::fromUtf8(utf8); }
bool typed(const Command& c) { return c.example; }
bool applies(const Command& c, const Key& k, const Here& here) {
    return (!c.where || c.where->here(here)) && (!k.where || k.where->here(here));
}
const Place* placeOf(const Command& c, const Key& k) { return k.where ? k.where : c.where; }

QString plain(double v) { return QString::number(v, 'g', 10); }
QString range(const Argument& a) {
    if (a.type == Type::Switch) return "on or off";
    if (a.type == Type::Word) return a.ending ? "a file that ends in " + text(a.ending) : QString();
    const QString kind = a.type == Type::Whole ? "a whole number" : "a number";
    const bool low = std::isfinite(a.least), high = std::isfinite(a.most) && (a.type != Type::Whole || a.most < maxInt);
    const auto least = a.least == positive ? QString("more than 0") : plain(a.least);
    const auto most = plain(a.most);
    const bool below = high && most.toDouble() > a.most; // the number itself does not belong to it
    if (low && high) return kind + (a.least == positive ? " " + least + ", up to " : " from " + least + (below ? " to less than " : " to ")) + most;
    return !low ? kind : kind + (a.least == positive ? ", " + least : ", " + least + " or more");
}
bool isWhole(const QJsonValue& v) { return v.toInt(0) == v.toInt(1); }
bool fits(const Argument& a, const QJsonValue& v) {
    switch (a.type) {
    case Type::Switch: return v.isBool();
    case Type::Word: return v.isString() && v.toString().size() >= a.least && (!a.ending || v.toString().endsWith(a.ending, Qt::CaseInsensitive));
    case Type::Whole: return isWhole(v) && v.toInt() >= a.least && v.toInt() <= a.most;
    case Type::Number: return v.isDouble() ? v.toDouble() >= a.least && v.toDouble() <= a.most : a.lenient;
    }
    return false;
}
// The value of a word as an argument, or null when it cannot be one.
QJsonValue value(const Argument& a, const QString& word) {
    if (a.type == Type::Word) return word;
    if (a.type == Type::Switch) {
        const auto w = word.toLower();
        if (w == "on" || w == "true") return true;
        if (w == "off" || w == "false") return false;
        return {};
    }
    bool ok = false;
    const double v = word.toDouble(&ok); // always with a point
    return ok && std::isfinite(v) ? QJsonValue(v) : QJsonValue();
}
bool unnamed(const Argument& a) { return !qstrcmp(a.name, "on/off"); }
QString mustBe(const Argument& a) { return (unnamed(a) ? QString("The value") : text(a.name)) + " must be " + (range(a).isEmpty() ? "a name" : range(a)) + "."; }
QString unknown(const QString& name) {
    const auto near = closest(name, names());
    return "There is no command " + (name.isEmpty() ? "without a name" : name) + "." +
           (near.isEmpty() ? QString(" help lists them.") : " Did you mean " + near.join(" or ") + "?");
}
} // namespace

const Command* find(const QString& name) {
    for (const auto& c : table())
        if (name == c.name) return &c;
    return nullptr;
}
const Command& get(const char* name) {
    const auto* c = find(name);
    Q_ASSERT_X(c, "commands", name);
    return *c;
}
const Argument& argument(const char* command, int index) { return get(command).arguments.at(size_t(index)); }
QStringList names() {
    QStringList list;
    for (const auto& c : table())
        if (typed(c)) list.append(c.name);
    return list;
}

// ---- Checks

QString refusal(const QJsonArray& args) {
    if (args.isEmpty() || !args[0].isString()) return "A command starts with its name.";
    const auto name = args[0].toString();
    const auto* c = find(name);
    if (!c) return unknown(name);
    if (!typed(*c)) return name + " is not a command but a key in the window: " + c->keys.front().key + ".";
    if (name == "exposure" && (args.size() == 1 || args[1].isString())) {
        if (args.size() > 1 && !meters().contains(args[1].toString())) return mustBe(c->arguments[0]);
        if (args.size() > 3) return "exposure " + args[1].toString() + " takes no more than the stops.";
        return args.size() == 3 && !fits(c->arguments[0], args[2]) ? mustBe(c->arguments[0]) : QString();
    }
    const size_t given = size_t(args.size()) - 1, all = c->arguments.size();
    const size_t needed = size_t(std::count_if(c->arguments.begin(), c->arguments.end(), [](const auto& a) { return !a.optional; }));
    if (!all && given) return name + " takes no values.";
    if (given > all) return name + " takes no more than " + QString::number(all) + (all == 1 ? " value: " : " values: ") + usage(*c);
    if (given < needed || (c->together && given > needed && given < all)) return name + " needs more: " + usage(*c);
    for (size_t i = 0; i < given; ++i) {
        const auto& a = c->arguments[i];
        const auto v = args[int(i) + 1];
        if (!fits(a, v)) return mustBe(a);
        if (a.wrong)
            if (const auto why = a.wrong(v.toString()); !why.isEmpty()) return why;
    }
    if ((name == "epoch-sun" || name == "epoch-lights" || name == "epoch-spheres" || name == "epoch-focus") && (args[1].toInteger() < 1 || args[2].toInteger() < 1))
        return "The request and scene serial must be whole numbers.";
    return {};
}

QString noEffect(const QJsonArray& args, const Here& here) {
    if (here.exporting) return "An export is running. cancel-export stops it.";
    const auto name = args[0].toString();
    const auto& c = *find(name);
    if (c.where && !c.where->here(here)) return name + " works only " + c.where->text + ".";
    if (!c.arguments.empty() && c.arguments[0].ending) return "Could not write " + args[1].toString() + ".";
    if (!c.arguments.empty() && c.arguments[0].type == Type::Word) return "The scene has nothing named " + args[1].toString() + " for " + name + ".";
    return name + " had no effect in this scene.";
}

// ---- Typed lines

Parsed parse(const QString& line) {
    QStringList words;
    QChar quote;
    bool open = false; // a word that may still be empty
    for (const QChar c : line) {
        if (quote.isNull() && c.isSpace()) {
            open = false;
            continue;
        }
        if (!open) words.append(QString()), open = true;
        if (c == quote) quote = {};
        else if (quote.isNull() && (c == '"' || c == '\'')) quote = c;
        else words.last().append(c);
    }
    if (words.isEmpty()) return {};
    if (!quote.isNull()) return {{}, QString("A quote is still open: ") + quote};
    if (words[0] == "resolution" && words.size() == 4 && words[3].endsWith('x', Qt::CaseInsensitive))
        words[3].chop(1);
    Parsed result{{words[0]}, {}};
    const auto* c = find(words[0]);
    int first = 1;
    if (words[0] == "exposure" && meters().contains(words.value(1))) result.args.append(words[1]), first = 2;
    for (int i = first; i < words.size(); ++i) {
        const auto* a = c && size_t(i) <= c->arguments.size() + first - 1 ? &c->arguments[size_t(i) - first] : nullptr;
        const auto v = a ? value(*a, words[i]) : QJsonValue(words[i]);
        if (v.isNull()) return {{}, mustBe(*a)};
        result.args.append(v);
    }
    result.error = refusal(result.args);
    if (!result.error.isEmpty()) result.args = {};
    return result;
}

std::pair<std::string, std::vector<std::string>> complete(const std::string& line) {
    const auto space = line.find(' ');
    const std::string before = space == std::string::npos ? "" : line.substr(0, space + 1), start = line.substr(before.size());
    if (start.find(' ') != std::string::npos) return {line, {}};
    QStringList all = names();
    const bool value = !before.empty() && before != "help ";
    if (value) {
        const auto* c = find(QString::fromStdString(line.substr(0, space)));
        if (!c || c->arguments.empty() || !c->arguments[0].choices) return {line, {}};
        all = c->arguments[0].choices();
    } else if (before.empty()) all.append("help");
    std::vector<std::string> fit;
    for (const auto& name : all)
        if (name.toStdString().rfind(start, 0) == 0) fit.push_back(name.toStdString());
    if (fit.empty() && value) { // a part of a name does as well
        for (const auto& name : all)
            if (name.contains(QString::fromStdString(start), Qt::CaseInsensitive)) fit.push_back(name.toStdString());
        if (fit.size() > 1) return {line, fit};
    }
    if (fit.empty()) return {line, {}};
    if (fit.size() == 1) return {before + fit[0] + (before.empty() ? " " : ""), {}};
    std::string common = fit[0];
    for (const auto& name : fit)
        common.resize(size_t(std::mismatch(common.begin(), common.end(), name.begin(), name.end()).first - common.begin()));
    return {before + common, common == start ? fit : std::vector<std::string>()};
}

// ---- Keys

namespace {
QList<QKeySequence> sequences(const Key& k) {
    if (k.held) return {};
    QList<QKeySequence> list;
    if (const auto key = text(k.key); key.endsWith("Enter")) list.append(QKeySequence(key.chopped(5) + "Return"));
    list.append(QKeySequence(text(k.key)));
    return list;
}
} // namespace

Press pressed(const QKeySequence& key, const Here& here) {
    for (const auto& c : table())
        for (const auto& k : c.keys)
            if (applies(c, k, here) && sequences(k).contains(key)) return {&c, &k};
    return {};
}

Press pressedInView(QKeyCombination key, const Here& here) {
    if (key.keyboardModifiers() & ~Qt::ShiftModifier) return {};
    auto press = pressed(QKeySequence(key), here);
    if (!press && here.walking) press = pressed(QKeySequence(key.key()), here);
    return press && press.command->example ? press : Press{};
}

bool meansPlain(QKeyCombination key, Qt::Key plain, const Here& here) {
    if (key == QKeyCombination(plain)) return true;
    return here.walking && key == (Qt::SHIFT | plain) && !pressed(QKeySequence(key), here);
}

QJsonArray pressArguments(const Press& press, const QJsonArray& now) {
    const auto& [command, key] = press;
    QJsonArray args{command->name};
    if (key->argument < 0) return args;
    const auto& a = command->arguments.at(size_t(key->argument));
    if (key->fixed) return args.append(value(a, key->fixed)), args;
    if (now.size() <= key->argument) return {};
    for (const auto& v : now) args.append(v);
    const auto v = now[key->argument];
    args[key->argument + 1] = key->step ? QJsonValue(std::clamp(v.toDouble() + key->step, a.least, a.most)) : QJsonValue(!v.toBool());
    return args;
}

QList<QKeySequence> shortcuts(const char* name) {
    QList<QKeySequence> list;
    for (const auto& k : get(name).keys) list += sequences(k);
    return list;
}

// ---- Controls

QString title(const char* name) {
    const auto& c = get(name);
    return text(c.label) + (c.keys.empty() ? QString() : QString(" (%1)").arg(c.keys[0].key));
}
QString title(const char* name, int index) {
    const auto& c = get(name);
    for (const auto& k : c.keys)
        if (k.argument == index && !k.step) return text(c.arguments[size_t(index)].label) + QString(" (%1)").arg(k.key);
    return text(argument(name, index).label);
}
QString tooltip(const char* name) {
    const auto& c = get(name);
    return text(c.help) + (c.more ? " " + text(c.more) : QString()) + (c.where ? " Works only " + text(c.where->text) + "." : QString());
}
QString tooltip(const char* name, int index) {
    QStringList steps;
    for (const auto& k : get(name).keys)
        if (k.argument == index && k.step) steps.append(k.key);
    return text(argument(name, index).help) + (steps.isEmpty() ? QString() : " Keys " + steps.join(" and ") + ".");
}

// ---- Help

QString usage(const Command& c) {
    QString line = c.name;
    bool open = false; // brackets around several
    for (const auto& a : c.arguments) {
        if (!a.optional) line += QString(" ") + a.name;
        else if (!c.together) line += QString(" [%1]").arg(a.name);
        else line += QString(open ? " " : " [") + a.name, open = true;
    }
    return open ? line + "]" : line;
}

namespace {
QStringList groups() {
    QStringList list;
    for (const auto& c : table())
        if (!list.contains(c.group)) list.append(c.group);
    return list;
}
// Everything there is to say about the values, such as "STOPS is a number from -10 to 10."
QString values(const Command& c) {
    QStringList list;
    for (size_t i = 0; i < c.arguments.size(); ++i) {
        const auto& a = c.arguments[i];
        if (unnamed(a) || (a.type == Type::Word && !a.ending)) continue; // the name says it
        // Several in a row can be alike, such as X, Y and Z.
        QStringList alike{a.name};
        for (; i + 1 < c.arguments.size(); ++i) {
            const auto& b = c.arguments[i + 1];
            if (std::tie(a.type, a.least, a.most, a.optional) != std::tie(b.type, b.least, b.most, b.optional)) break;
            alike.append(b.name);
        }
        const auto last = alike.takeLast();
        const auto what = alike.isEmpty() ? last + " is " + range(a) : alike.join(", ") + " and " + last + " are " + range(a).replace(QRegularExpression("^a (.*)number"), "\\1numbers");
        list.append(what + (a.optional && !c.together ? ", and may be left out." : "."));
    }
    if (c.together) {
        QStringList names;
        for (const auto& a : c.arguments)
            if (a.optional) names.append(a.name);
        list.append(names.join(" and ") + " may be left out, but only together.");
    }
    return list.join(' ');
}
QString wrapped(const QString& words, int indent, int width) {
    QString out(indent, ' ');
    int used = indent;
    for (const auto& w : words.split(' ', Qt::SkipEmptyParts)) {
        if (used > indent && used + 1 + w.size() > width) out += "\n" + QString(indent, ' '), used = indent;
        if (used > indent) out += ' ', ++used;
        out += w, used += int(w.size());
    }
    return out + "\n";
}
QString keysOf(const Command& c, int indent, int width) {
    QString out;
    for (const auto& k : c.keys) {
        // What holds for the whole command stands above already.
        const auto* where = k.where;
        const auto what = *k.label ? text(k.label) : text(c.label).left(1).toLower() + text(c.label).mid(1);
        out += wrapped("Key " + text(k.key) + ": " + what + (where ? QString(", ") + where->text : QString()) + ".", indent, width);
    }
    return out;
}
} // namespace

QString everything(int width) {
    width = std::max(width, 40);
    QString out;
    for (const auto& group : groups()) {
        out += (out.isEmpty() ? "" : "\n") + group.toUpper() + "\n";
        for (const auto& c : table()) {
            if (group != c.group) continue;
            out += typed(c) ? "  " + usage(c) + "\n" : "  (" + text(c.label) + ", by key only)\n";
            out += wrapped(tooltip(c.name), 6, width);
            if (const auto v = values(c); !v.isEmpty()) out += wrapped(v, 6, width);
            out += keysOf(c, 6, width);
        }
    }
    return out;
}

QString help(const QString& line, int width) {
    const auto words = line.split(QRegularExpression("\\s+"), Qt::SkipEmptyParts);
    if (words.isEmpty() || words[0] != "help") return {};
    if (words.size() == 1) {
        std::vector<std::string> lines;
        for (const auto& group : groups()) {
            std::vector<columns::Part> parts;
            for (const auto& c : table())
                if (group == c.group && typed(c)) parts.push_back({c.name});
            columns::row(lines, group.toStdString(), parts, width, false, 1);
        }
        QString out = wrapped("scene lists the scenes and scene NAME opens one. On a planet, goto ADDRESS goes to a place and copy-address gives the address of this one.", 0, width) + "\n";
        for (const auto& l : lines) out += QString::fromStdString(l) + "\n";
        return out + wrapped("help NAME explains one, such as help exposure. Tab completes a name.", 0, width);
    }
    const auto* c = find(words[1]);
    if (!c) return unknown(words[1]) + "\n";
    QString out = typed(*c) ? usage(*c) + "\n" : QString();
    out += wrapped(tooltip(c->name), 2, width);
    if (const auto v = values(*c); !v.isEmpty()) out += wrapped(v, 2, width);
    if (typed(*c) && !c->arguments.empty()) out += wrapped("Example: " + text(c->example), 2, width);
    return out + keysOf(*c, 2, width);
}

QString answer(const QString& line, int width, const std::function<QString(const QString&)>& run) {
    const auto trimmed = line.trimmed();
    if (trimmed.isEmpty()) return {};
    if (const auto text = help(trimmed, width); !text.isEmpty()) return text;
    const auto why = run(trimmed);
    return why.isEmpty() ? why : why + "\n";
}

namespace {
struct Hint {
    std::string group, key, label;
};
std::vector<Hint> hints(const Here& here) {
    std::vector<Hint> list;
    for (const auto& c : table())
        for (const auto& k : c.keys)
            if (*k.label && applies(c, k, here)) list.push_back({k.held ? "walking" : c.group, k.key, k.label});
    return list;
}
} // namespace

QString keyLine(const Here& here) {
    QStringList files, others;
    for (const auto& h : hints(here))
        (h.group == "files" || h.group == "window" ? files : others).append(QString::fromStdString(h.key + " " + h.label));
    return files.join(", ") + "\n" + others.join(", ") + "\n";
}

std::vector<std::string> keyBlock(const Here& here, int width, int height, bool color) {
    std::vector<std::string> order{"walking", "scene", "view", "light", "splats", "tracks", "physics", "files", "window"};
    auto list = hints(here);
    // The display counts bytes, so each letter has to be one.
    const auto ascii = [](const QString& s) {
        std::string out;
        for (const QChar c : s.left(30)) out += c < u' ' || c > u'~' ? '?' : char(c.unicode());
        return out;
    };
    for (const auto& [key, what] : here.own) list.push_back({"scene", ascii(key), ascii(what)});
    std::vector<std::string> lines;
    for (const auto& group : order) {
        std::vector<columns::Part> parts;
        for (const auto& h : list)
            if (h.group == group) parts.push_back({h.key + " " + h.label, false, h.key.size()});
        std::vector<std::string> more;
        columns::row(more, group, parts, width, color, 1);
        if (int(lines.size() + more.size()) > height) break;
        lines.insert(lines.end(), more.begin(), more.end());
    }
    return lines;
}

// ---- The documentation

QString markdown() {
    const auto cell = [](QString s) { return s.replace("|", "\\|"); };
    const auto capital = [](const char* s) { return QString(text(s).left(1).toUpper() + text(s).mid(1)); };
    QString keys = "| Key | What it does | Command | Where |\n| --- | --- | --- | --- |\n";
    QString list = "| Command | From a script | What it does |\n| --- | --- | --- |\n";
    for (const auto& c : table()) {
        for (const auto& k : c.keys) {
            const auto* where = placeOf(c, k);
            const auto what = !typed(c) ? text(c.help).chopped(1) : *k.label ? capital(k.label) : text(c.label);
            keys += "| " + cell(k.key) + " | " + cell(what) + " | " + (typed(c) ? QString("`%1`").arg(c.name) : QString()) + " | " + (where ? capital(where->text) : QString("Everywhere")) + " |\n";
        }
        if (!typed(c)) continue;
        const auto json = QJsonDocument(parse(c.example).args).toJson(QJsonDocument::Compact);
        QStringList about{tooltip(c.name)};
        if (const auto v = values(c); !v.isEmpty()) about.append(v);
        list += "| `" + cell(usage(c)) + "` | `" + json + "` | " + cell(about.join(' ')) + " |\n";
    }
    return keys + "\n" + list;
}

} // namespace commands
