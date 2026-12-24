#pragma once
#include <QByteArray>
#include <cstdint>
#include <cstdio>
#include <iterator>
#include <optional>

// Views of the insides of the renderer: RAY_SHOW=name paints what it decided
// instead of the plain picture. The numbers are those of shaders/includes/show.glsl.
// The last two only press F8 or F9 at the start, and the keys switch them off again.
//
// All but shadows, patches and bounce are about a land. In a room, tiles, detail
// and rays paint everything gray, blocks paints it red, and depth and focus change
// nothing. Shadows is about a room with a glowing ball or a point light. Panels
// are not counted, so a room with panels alone comes out green.
//
// blocks   Which shader drew each block of 16 x 16 pixels. Green: the small one,
//          for land without shapes. Orange: the one for matte shapes and
//          shadows of shapes. Red: the whole one, for glass, mirrors and
//          everything in a scene without shares.
// detail   What stands for a plant. White: its triangles. Green to yellow to
//          orange: Gaussians of a whole model, from one for each leaf to one for
//          64 and for 4,096 pieces. Red: about ten Gaussians for a tree. Magenta:
//          about four. Violet to blue: one for all trees on a cell of the
//          ground, which gets wider. Dark gray: ground and shapes. Pale: clouds.
// tiles    The tile that ground and plants belong to, by its width. Green 128 m,
//          yellow 256 m, orange 512 m, red 1 km, magenta 2 km, violet 4 km, blue
//          8 km, then green again. Neighbors differ in brightness. No clouds.
// rays     How many rays to the sun are cached for a splat or a cell of the
//          surface. Red: none, all of it is an estimate. Orange: 1 to 3. Yellow: 4 to 11.
//          Green: 12 to 15. White: sends or queues one more in this frame.
//          Blue: too far away for rays, a map is used. Gray: needs none.
// shadows  In rooms with lamps, the share of the light whose shadow comes
//          from the cells. Green: all of it. Red: rays of this pixel find out.
// depth    How far one can see into each block of 8 x 8 pixels. Groups of
//          splats further away are left out. Green 4 m to blue 16 km, on a scale
//          of logarithms. White: to the sky, so nothing is left out.
// focus    The share of detail. Yellow: all of it, in the middle. Blue: half,
//          where splats may be twice as wide. A line at each tenth. The cross
//          shows where the focus of the tiles runs ahead in a turn.
// patches  Patches of bounce light, see F8. Blue: none. Amber: refining. Green:
//          settled. Pink: out of samples.
// bounce   Bounce light alone, six times as bright, see F9.
enum class Show : uint32_t { Picture, Blocks, Detail, Tiles, Rays, Shadows, Depth, Focus, Patches, Bounce };

// The view with this name, or none. The names stand in the order of the enum.
constexpr const char* showNames[] = {"", "blocks", "detail", "tiles", "rays", "shadows", "depth", "focus", "patches", "bounce"};
inline std::optional<Show> showNamed(const QByteArray& name) {
    for (size_t i = 0; i < std::size(showNames); ++i)
        if (name == showNames[i]) return Show(i);
    return {};
}

// What RAY_SHOW names, for the start.
inline Show asked() {
    static const Show chosen = [] {
        const auto name = qgetenv("RAY_SHOW");
        const auto found = showNamed(name);
        if (!found) fprintf(stderr, "RAY_SHOW knows blocks, detail, tiles, rays, shadows, depth, focus, patches and bounce, not %s\n", name.constData());
        return found.value_or(Show::Picture);
    }();
    return chosen;
}
// What the pipelines paint. Patches and bounce light have switches of their own
// in the light field, which can change while the window is open.
inline Show showing() { return asked() < Show::Patches ? asked() : Show::Picture; }
