# Rendering a planet

[![Conifers and a few golden trees around open land, with clouds over a range in the distance](media/planet.png)](media/planet.png)

The scenes in [scenes/planet](../scenes/planet) share one planet, except [continents.scene](landforms.md), which has another with a sea. Ray builds ground, forests and cloud geometry near the camera as it moves. The sky comes from the scene’s weather resource. You can stand under a tree, climb through the clouds and go on into space in the same scene.

[How a land grows](how-land-grows.md) explains the engine behind it. The planet is an experiment with [limits](#limits). The [decision records](#decision-records) hold the reasons and measurements.

## Run it

[Build Ray](../README.md#quick-start) first, with Python 3 and NumPy installed, and run this from the repository root.

```sh
./build/ray --view --scene scenes/planet/planet.scene --stats live
```

The [README](../README.md#fly-around-a-planet) lists the scenes. [tour.scene](../scenes/planet/tour.scene) needs no hands: it goes from among the trees, 12 m above the ground, to a height of 400 km and back in a minute, and then starts again.

A window shows coarse land first and refines it. With `--screenshot`, the first frame waits until every tile is there. **Ctrl+Shift+P** saves what the window shows at that moment.

For a scene of your own, start from one of these files. They include [world.inc](../scenes/planet/world.inc), which brings the line `(planet (seed 1) (snow "earth.snow"))` and, from [plants.inc](../scenes/planet/plants.inc), the plants and the wind. Another seed makes other mountains and other weather, so the scene may then start on a slope instead of in the valley. The [scene format](scene-format.md#walking-height) explains the coordinates.

## What you see

The planet starts in a wooded valley at 43.7 degrees north. Open land lies to the east, and a range of mountains behind it. Forest covers most of the ball. It ends at a height of about 1,350 m, where meadows begin. Snow lies above some 2,100 m around the valley, above 5,200 m at the equator, and down to the level of the sea near the poles. Rock shows where the ground is too steep, and fields lie on low and even ground. With seed 1 the highest summits reach about 4,400 m, and hardly any land lies above 4,000 m.

[![Clouds around white mountains with patches of rock, and the shadows of clouds on the snow](media/planet-noon.png)](media/planet-noon.png)

[noon.scene](../scenes/planet/noon.scene) starts on the other side of the pole, at 71 degrees north, where the sun stands 70 degrees high. The sun is the same as in the valley, where it stands at 31 degrees. Day, dusk and night come from the place on the ball.

## Snow

[earth.snow](../scenes/planet/earth.snow) is a table of plain numbers: for each of 19 latitudes and 25 heights the share of the year for which snow lies there. [snow.h](../src/parametric/land/snow.h) reads it once, when the scene opens, and keeps two heights for each latitude. Open ground is white above the height where snow lies for more than half of the year. A forest gives way above the height where it stays all year. In between, the trees stand as they do elsewhere. Ground that is too steep for snow stays rock.

Ray does not know why snow lies where it does. Another table makes another planet, and [the scene format](scene-format.md#snow-on-a-planet) describes how to write one. Without a table snow begins some 600 m above the forest everywhere, also at the equator, and forests grow at the poles. The table is for land only, and a sea does not freeze.

## Land in tiles

The planet is a cube mapped onto a sphere. Each of its six faces is a quadtree: a square tile that splits into four, 16 times over, from a whole face down to about 128 m. A tile always has 64 × 64 cells, so the finest cells are about 2 m wide. [planet.h](../src/parametric/land/planet.h) makes any tile from its place and the numbers in the scene alone, and tiles of the same size agree on the points along their shared edge.

[live_land.cpp](../src/apps/ray/live_land.cpp) chooses the tiles for each view. Ground splits when the camera is closer than 2.2 times the width of a tile, and coasts earlier when seen from high up. The old tile stays until all four that replace it are ready, so a fast camera sees coarser land for a moment and no hole. Threads make the tile that looks largest first. Tiles below the horizon are left out.

A 32-bit number is only good to half a meter at this distance from the center of the ball. Each tile therefore counts from its own middle, and only the middle is stored with more digits. The scene moves too: when the camera is 20 km from its origin, or a quarter of its height if that is more, Ray puts the origin below the camera and turns up to match.

The mountains follow large bands of noise. Valleys run down their slopes and branch, as if rain had cut them. Nothing flows in this calculation. It lays waves of noise along the slope, each half as long as the one before.

## Plants from triangles to Gaussians

[![Trunks with furrowed bark, bushes and grass in spots of sunlight](media/planet-forest.png)](media/planet-forest.png)

Eight kinds of trees grow here, from Douglas fir to aspen, each in three or four ages. Dead trees, bushes, ferns and grass bring the number of models to 35. Height, moisture and whether a slope faces the pole decide which kind stands where.

A leaf far away is smaller than a pixel, and a ray would hit or miss it by chance. So Ray draws distant plants as Gaussians: soft, see-through ellipsoids. Each merges several leaves and keeps their area, place, spread and main direction.

| Distance | How a tree is drawn |
| --- | --- |
| Up to 700 m | The whole model. It is drawn as triangles until its leaves are about a pixel wide, then as ever fewer Gaussians |
| Up to 1.8 km | About ten Gaussians |
| Up to 3.3 km | About four Gaussians |
| Further away | One Gaussian for all trees on a cell of the ground, which is 16 m wide or more |
| Tiles from 130 km in width | The color of the ground |

As individual crowns recede, Ray transfers their projected area to the
grouped stand over the last 22% of the normal refinement distance. The
range varies with focus and lens. Tiles stay resident a little longer
to avoid cycling as the camera moves. That extra distance never enters
the blend. Each splat gets its share of area before opacity is computed.

This transition needs a populated parent and four ready, unsplit
children with some crown coverage among them. It uses the existing
splat budget. The shadow pass still sees one level of the hierarchy.
An empty survey, a late tile or a change to another level can still
produce a visible step. A fresh shadow map can change brightness
independently of the visible transition.

### Distant canopy experiment

Set `RAY_CANOPY_SURFACE=1` before launching a streamed landscape. It is
off by default. On a steep view Ray progressively transfers crowns to
the terrain between 0.38 and 0.92 metres per pixel. Shallow views keep
their silhouettes. When the vertical distance to a stand already puts
its crowns in the surface band, Ray can keep the coarser survey page.

At each wide shadow update Ray gathers leaf area, linear colour, mean
squared roughness and two shape spectrum gains from the selected pages
and standing trees. The 512 × 512 grid has 32 m cells. Packed storage
remains 2 MiB per display or staging copy. The temporary CPU accumulator
uses 7 MiB. The material fades out near the map edge. Allocation failure
leaves the Gaussian path intact. Low cover sheets stay separate.

The same coarse and fine gains used for the Gaussian crowns adjust the
contrast of a procedural dielectric finish. Compare `RAY_SHAPE_DETAIL=0`
to remove the shape signal from both. Four bands at 2, 4, 8 and 32 m
vary albedo, normals, roughness and occlusion with the pixel footprint.
Their phase follows the surface. Ordered screen contrast remains a
separate splat control. Lighting estimates sun and sky access at the tops
of trees. The result loses individual silhouettes overhead and combines
wood and foliage roughness. Shadows and the material update together
asynchronously, so placement changes can take time to appear.

For an experimental comparison, set `RAY_CROWN_DETAIL=1` before launching
Ray. The default is 0. Intermediate values reduce the strength. Restart
the viewer to change it. This affects the visible pass for Gaussian
crowns and stands, including in oblique views. The shadow maps, placed
meshes and low vegetation sheets retain their original inputs.

The shader seeds two scales of variation from the centre of each
Gaussian in its page. It projects offsets into the volume using the
covariance and attenuates the pattern with the pixel footprint. A
projected minor standard deviation of one pixel or less gets no extra
detail. A different grouping of the same trees can change the seed.
Compare a turn at fixed height with a climb across page levels to
distinguish the two effects.

For streamed landscapes with regional cover, nearby plants hand off to
[grouped plants and survey sheets](architecture.md#low-cover-at-an-angle).
The placement provider determines where plants grow.

### Close crown transition

Streamed planets overlap individual tree splats with the first page
of crown sketches by default. Set `RAY_CROWN_BLEND=0` before launch
to compare the earlier cut on pages containing crowns. Where the survey
contains trees the nominal page split moves from 220 to 300 m, subject
to the existing reach cap, planet scale and lens. The last 40% of that
range uses a smooth fade. Each tree gives up projected area by distance
to its centre. Each sketch gains area by distance to the splat. Centres
differ, so the match is approximate. The parent joins only the visible
pass. Picking and shadows still use a single cut of the hierarchy.
The closer triangle switch keeps its existing projected-size test.
With frame logging enabled, `crown-mixed` and `crown-replaced` count
individuals partly and fully handed off in the visible pass.

`RAY_CROWN_ORDERED=0.09` adds independent fine contrast to crown and
stand splats. The value from 0 to 1 sets the peak fractional change
in premultiplied light. The 4×4 Bayer ranks stay at fixed screen pixels.
On profiled crowns only the filtered fraction of each shape band
contributes, with weights of 35% coarse and 65% fine. Unprofiled
crowns use the full setting. The signal fades out from 2.4 to 0.8
pixels of projected minor standard deviation. It never changes depth,
opacity or shadow tests. High values show a grid, especially on large
smooth footprints. Ordered contrast defaults to zero and can be set
independently of `RAY_CROWN_DETAIL` and `RAY_CANOPY_SURFACE`.

### Detail in the first streamed crowns

The first regional tree page can use a finer sketch targeting up to 64
Gaussians per tree. Ray keeps the ordinary 16-piece target if the finer
sketches would exceed the combined crown allowance of four child tiles.
A material can require its own piece even at the coarsest level.

For the extra detail, Ray estimates spacing from the area-weighted lateral
spread of the crowns divided by eight. The existing projected-size test
uses this estimate to let the page merge as branches shrink on screen.
This affects the visible draw count. The finer data still occupies page
storage. Higher surveys and bare ground keep their previous inputs.
Set `RAY_CROWN_REFINE=0` before launch to restore the ordinary sketches.
Set `RAY_SHAPE_DETAIL=0` as well to compare against both earlier defaults.

### Land at altitude

`RAY_LAND_BANDS=1` enables a separate comparison for planets without
a local material grid. The default is zero. Intermediate values scale
the contrast and relief together. Seven bands from 96 m to about 218 km
use the body direction, so the local 4 km texture wrap does not set their
repeat distance. Only bands resolvable at the current footprint contribute.
The first visible land surface gains shading detail as the footprint grows
past 2 m. These procedural bands affect albedo, normals, roughness and
occlusion even on bare planets with no image textures. Ray attenuates
relief on flat ground and reduces variation on bright surfaces. Sea and
nearby detail keep their own material. Slope and colour are proxies.
These bands cannot recover coastline shape or regional geology missing
from the source.

### Shape detail from providers

Shape detail is enabled by default. Set `RAY_SHAPE_DETAIL=0` before launch
to disable the effect for comparison. Ray advertises
`planet scatter-spectrum-v1` and reads one optional OBJ line per mesh.

```obj
# ray-spectrum-v1 5 3
```

Supply broad and fine codes in 0–7. For each band quantize the RMS
amplitude of the area distribution left after subtracting a Gaussian
with matching moments, using round(14 × √RMS), capped at seven.
The reference provider samples harmonics 3–5 and 8, 10 and 12 over
eight standard deviations on the local axes. Missing, duplicate,
malformed or zero hints leave the usual draw path in place.

Ray mixes codes by source area during reduction. The shader
filters two bands of volume noise with the footprint and uses a phase
from the local splat centre. It adjusts light on merged instances and
profiled survey splats. The optional canopy surface also uses the gains
for material variation. Clouds, shadow coverage and resolved mesh faces
keep their existing paths.
For profiled ordinary splats the facing spread shares its storage with
the two codes and loses a few bits of precision. No extra draw records
are allocated. Set `RAY_LOG_LAND=1` to list accepted mesh codes.

The profile describes contrast statistics, not detailed geometry.
Regrouping splats can change phase. A regular feature like a window
frame still needs an explicit representation. Leave the Bayer and
seeded crown controls off for an isolated comparison.

## Sky and clouds

[![The edge of the planet from 180 km, with rows of small clouds below and an even gray cover toward the horizon](media/planet-orbit.png)](media/planet-orbit.png)

The air reaches up to 100 km. Molecules scatter blue light, haze near the ground scatters all colors, and ozone takes away some orange. [air.glsl](../shaders/includes/field/air.glsl) adds up that light along the view, which gives the blue sky, the red of a low sun and the thin blue edge seen from orbit. What the air takes away from land and clouds behind it has a formula, [air_way.glsl](../shaders/includes/air_way.glsl). It follows the straight way over the round ground, so land and sea fade toward the edge of the planet.

Hills and clouds cast shadows into the air, so shafts of light show between clouds. A map seen from the sun holds the shadows of the clouds. All rays of a view leave the same point, the eye, so in that map they are lines that leave one point. Before each frame, Ray adds up the shade along 1,024 such lines. The mean shade between any two places on a ray is then the difference of two sums, and no gap between clouds falls between two samples. Each sum holds the shade at eight heights, and a ray mixes between the heights it passes, since near and far clouds may shade the same stretch of it. Sheets of high cloud are wide and soft, so two places in each step find their shade. From 4 km over the base of the clouds on, where only towers reach, the same two places stand for all clouds. This is epipolar sampling (Engelhardt and Dachsbacher 2010) with running sums. The formulas are in [shafts.glsl](../shaders/includes/field/shafts.glsl), and [tests/shafts.cpp](../tests/shafts.cpp) compares them with 2,000 samples on each ray. Up to 4.6 km from the eye the map is read directly, at four places in each step. With the sun near the horizon the light runs nearly level and a ray may meet the shade of one cloud after the other for 200 km. So the direct part grows below 4 degrees, and below 2 degrees it is all there is. The shadows of hills are read that way at any distance. From above 15 km, where all clouds lie far below, each pixel follows its own ray and looks once at the clouds and once at the hills in each of 24 steps.

[Weather](../src/parametric/land/weather.h) projects the supplied cloud
field around the camera. The [standalone presets](scene-format.md#lights-and-receivers)
use the same Atmos data as the examples. With no weather request the
scene has no generated clouds. Existing Gaussian files still load.

Nearby banks use 24 models of up to 9,000 Gaussians. The first distant
deck uses the measured area hidden by each bank. The next deck mixes
those footprints with filtered provider coverage. Coarser tiles use
that coverage directly, with bounded variation that fades with cell size.
High layers and linked storm cells retain the supplied transport and
geography. A uniform sounding without storm cells can drift with scene
wind. [ADR-025](adr/ADR-025-clouds-of-all-kinds.md) records the earlier
weather simulation and the origins of the cloud representations.

## Light

The [light field](light-field.md) of a room stores light in patches of 0.24 units, far too small for a landscape. Only solids and meshes that a scene brings itself use them, near the camera. For ground and plants Ray uses maps, and it remembers rays.

- **Sun nearby.** Rays test whether a leaf or a piece of ground sees the sun. Ray caches the results from frame to frame and sends only a few new rays for each, so an edge gets smoother while you watch.
- **Sun further away.** Beyond about 280 m, Ray reads a 4096² map of projected optical depth. The same Gaussian crowns and stands that draw a forest also cast its shadow. Each light ray through the grid retains total area, mean depth and depth spread. When the observer rises, a grid cell can cover more ground. Ray uses the existing hierarchy to combine small pieces. The ground loses the shadow gradually near the edge. Hill and cloud shadows have separate maps.
- **Range.** The detailed grid requests 1.8 to 6 km with clearance above the nearest page. The first unsupported page can shorten that distance. Low ground cover retains its own shorter range.
- **Outer grid.** When distant pages are available, Ray also projects the existing geometry onto a 2048² light grid with 32 m cells. The observer is at its centre. The two estimates of direct transmission blend from 68% to 93% of the detailed grid's radius. The outer map stops 512 m inside the supported pages, at most 32,256 m away. Transmission fades to open sky over the final 6% of that range. A cell can represent several crowns or part of a stand. Ray reduces the optical depth of clumps smaller than a cell to leave more gaps open. It cannot recover the exact light between individual leaves.
- **Terrain self-shadow.** A separate set of height grids follows the sun over the resident terrain. At its fading outer edge, or where the sampled height has little support, the renderer queries the terrain ray cache. Direct sunlight can therefore reach one slope and leave another in shadow beyond the height grids. This depends on the meshes still being present at that distance. The atmospheric estimate still fades.
- **Scene geometry.** In a mixed landscape, a terrain sample can rule out a hill without ruling out a roof. Mesh instances supplied by the scene have a separate visibility bit. Beyond the local canopy, the shadow cache traces those instances and analytic solids along with the ground. The directional grid already includes the scatter, so these extra rays skip it. The transition and distant splats use a single centre ray for scene occlusion. Fine penumbrae there remain approximate. This does not extend residency.
- **Grouped receivers.** In a surveyed stand the plot supplies leaf area. Both shadow maps use that area before the display opacity adjustment. The picture still uses the fitted opacity to keep gaps visible. Earlier scenes with a different area convention keep their original calibration.
- **Motion.** Tracked solid movement changes the key of stored sunlight and lamp tests. A paused solid keeps its samples. Dropped physics bodies instead attenuate the current light after the crown estimate, even beyond 250 m. They must still be resident. The terrain scene format accepts tracks for analytic solids and still rejects animated mesh instances.
- **Receiver check.** Run `python3 tests/crown_receiver.py output/crowns` with Vulkan, Pillow and NumPy. A separate detail pass identifies interior pixels of grouped crowns at 8 km. The moving box must shade them and release them again while a second stand stays lit. This tests the response to an external shadow. Internal leaf shadows remain estimates.
- **Falling box.** [Follow a shadow through the 250 m change in sunlight sampling](physics.md#how-far-does-a-falling-box-cast-a-shadow). The distance is measured to the part of the splat receiving the light.
- **Memory.** Ray checks the driver budget before reserving the enlarged display and staging buffers. It leaves at least 1 GiB or a quarter of the budget free at admission, whichever is larger. The local grid stays available when budget information is missing, the range is too small, or either expanded buffer fails to allocate or map. `RAY_SHADE_BUDGET_MIB=1024` caps the reported budget for this decision only. This reproduces a conservative choice without exhausting memory. It cannot emulate an actual driver allocation failure.
- **Recovery check.** On a Vulkan device with room for both grids, run `python3 tests/shade_refusal.py output/shade-refusal` with an empty output directory. The test sets `RAY_TEST_REFUSE_WIDE_MAP` to a temporary file path. While the file exists, Ray simulates a staging map failure after binding both enlarged buffers and mapping the display. The test checks local casting pages through a resize and scene change, then removes the file and checks that the outer grid returns on the same device. The log and images stay in the output directory. This exercises rollback without exhausting device memory.
- **Comparison.** Set `RAY_LOCAL_SHADE_ONLY=1` before launch to retain only the detailed grid and its original falloff. Set `RAY_LOG_LAND=1` to see the two radii, page counts and worker times. The extra grid needs 32 MiB each for upload and display, plus temporary CPU storage while drawing its rows. Direct geometry without landscape pages allocates neither extra grid.
- **Sky.** A separate local map of leaves tells how much sky a place sees. At its edge, crowns blend into an estimate based on their density and height. Widening the sun map leaves the local sky and litter grid at their original resolution. Light that trees and slopes pass on to each other is estimated and not traced.
- **Leaves.** They pass on a part of the sunlight that falls on their far side.

### Lamps at night

[![Pools of light from hundreds of street lamps around a floodlit field, with lit trees at the edge](media/planet-town.png)](media/planet-town.png)

[town.scene](../scenes/planet/town.scene) has 1,856 lamps and no houses. Each [lamp](scene-format.md#lights-and-receivers) gives off a fixed amount of light in lumens, which fades with the square of the distance and has no end. Lamps close together merge into one where nobody could tell the difference. The more a lamp adds to the light of a place, the finer its shadow there and the more often a ray tests it.

The ground sends part of the light back. A thread follows it from one piece of ground to the next and leaves soft sources where it lands. Lamps also light the clouds from below.

#### Sunlit pendant in the square

From the Ray checkout, after a build with planet models, run

```sh
RAY_SUN_SPECTRUM=continuous ./build/ray --view --walk --scene scenes/planet/town-pendant.scene
```

[Daylight](../scenes/planet/town-pendant.scene) has one direct sun.
[The comparison](../scenes/planet/town-pendant-lamps.scene) adds the street
and room lamps. Both share the [same scene](../scenes/planet/town-pendant.inc).
The stone and chain from the physics pendant follow a 2.95 second track
on land. The wavelength sweep applies to the [caustic map](light-field.md).

For a visual smoke test, press **H** and check that the sun reaches the
floor through the wall and roof slot. Press **K** and watch the chain
and stone swing together while the colours on the walls move. **M** looks
at the floor, **L** at the roof, **N** across the square and **J** from
above. **Home** restores the approach. The front is open for walking.

[The prism scene](../scenes/planet/town-pendant-prism.scene) puts the
original gallery's triangular crown glass across the skylight. It narrows
the opening so that sunlight first splits in the prism and then hits the
swinging jewel. Run it with the same wavelength sweep.

```sh
RAY_SUN_SPECTRUM=continuous ./build/ray --view --walk --scene scenes/planet/town-pendant-prism.scene
```

Press **P** to see the prism and jewel together. **B** frames a neutral
card on the velvet. At the default sun angle a spectrum should appear
on the card when the stone swings aside and break up as it passes through.
The prism uses the gallery's exaggerated dispersion for visibility.

For all three scene loading checks without a display, run
`ctest --test-dir build -R '^scene-town-pendant' --output-on-failure`.
These checks validate the scene definitions. On a Vulkan display, run
`python3 tests/town_prism.py` with Pillow installed for the rendered
smoke test. It checks the order of the colours across the card and
the decrease in coloured area as the stone crosses the beam.

#### Houses below the lamps

[town-built.scene](../scenes/planet/town-built.scene) puts houses beside the streets, and [town-day.scene](../scenes/planet/town-day.scene) shows them in the afternoon. There is a square with a market hall and a town hall, and a cathedral 97 m long whose doors stand open. The houses are hollow and their windows have no glass, so a weak lamp in a room lights the street outside. The street lamps are those of town.scene. The lamps in the rooms and beside the doors take the place of its loose ones. The floodlights are off, because they outshine all others. One line in the scene turns them on.

[tools/town](../tools/town) makes all of it from arches, plates and turned profiles. [plan.py](../tools/town/plan.py) finds the streets from the places of the lamps and looks for lots where the slope is not too steep and no tree stands. The build writes the meshes to `scenes/planet/models/town`, and beside them six files that the scenes include: what stands where, the lamps in the rooms, the panes, the clearings and the views. They change with the next build, so edit the scripts and not these files. A test, [check.py](../tools/town/check.py), looks for holes in the meshes, houses that overlap or float, and lamps in walls.

[town-glass.scene](../scenes/planet/town-glass.scene) puts a pane into each of the 75 windows of the cathedral and starts inside. Every pane has a material of its own, such as `glass-rose-west` or `glass-aisle-south-1`, counted from the west front, and texture coordinates from 0 to 1 over its window as seen from inside. So one picture fills one window. The panes are pale and let no light through yet. The sun stands at an azimuth of 276 and 30 degrees high. There the light through the west rose falls on the floor of the nave, 24 to 33 m from the front, and on two pillars.

The town files split meshes into groups of at most seven copies. Eight or more instances can qualify for Gaussian levels. Repeating a mesh keeps its authored finish. Only the vegetation slots receive the extra bark and leaf shading. `town-land.inc` keeps [plants off](scene-format.md#walking-height) the streets, squares and houses. The materials `limestone`, `plaster`, `roof-tile` and `cobbles` have the same names in all meshes, so that a texture can go by them. A color follows after a dash where there are several, as in `plaster-ochre`. `limestone-wall` is masonry with joints, and `limestone-stone` is cut from one block, as a sill, a column or tracery is. `limestone-pier` names the pillars of the cathedral, for larger blocks, and `limestone-floor` its floor. Foundations have `footing-wall` and, for steps, `footing-stone`. Texture coordinates are in meters. On a wall, `v` is the height above the floor and `u` runs on around the corners. On a roof `v` goes up the slope, and paving uses the coordinates of the scene, so the pattern continues from one street to the next.

### Automatic exposure

The exposure rises below a dense forest and falls in the glare of snow, as an eye adapts. Ray measures the last frame for that, and the exposure falls faster than it rises. By day it rises to at most 7 times that of ordinary daylight. While the sun sinks from the horizon to 6 degrees below it, that limit goes up to 4,000 times, so dark land and faint stars show at night. Where a scene has lamps, the limit is always 4,000. It falls to a fiftieth at most. High up, where white clouds fill the view, it falls earlier, and the dark of space does not count. Above the air the exposure also opens up to 4,000 times when almost nothing in the picture is lit. It closes softly as a planet or a moon in the sun fills up to 4 % of it. That rule takes over little by little between 10 and 20 km. You can switch this off, or [correct the brightness by hand](scene-controls.md#commands-and-keys).

The meter samples the preceding picture on a 32 by 18 grid. A sample near
the boundary of dark space counts gradually as its luminance rises from
0.02 to 0.04. This matters when a thin atmospheric limb moves across one
row. In `exposure camera`, the middle of the frame carries three quarters
of the weight for brightness. To decide when to expose for stars, Ray
uses the larger of this weighted lit share and the lit area across the
whole frame. A bright planet covering the bottom tenth of the view
therefore keeps the camera in daylight even when the centre is black.

The iris follows the target in stops, opening by up to two stops a
second and closing by up to four. A frame contributes at most 50 ms,
so a pause cannot produce a large exposure jump. Frame-counted stills use
a fixed 60 Hz clock. F10 switches between automatic and manual exposure.
It keeps the correction in stops. In manual mode that correction applies
to ordinary daylight, so the picture can brighten when leaving automatic
exposure. Use `exposure fixed -2` to hold a quarter of baseline brightness.

### Glass and mirrors

[![A glass ball that shows the forest upside down, a mirror ball and a glowing ball among trunks](media/planet-spheres.png)](media/planet-spheres.png)

Mirrors and glass see the landscape with its sky and clouds, as in [spheres.scene](../scenes/planet/spheres.scene). Their rays meet triangles and no Gaussians, so a reflection shows trees up to about 700 m away and the ground without them beyond that.

### Lakes

[![A lake in a valley on a sunny day. Waves glitter toward the sun on the left, and the bed shows through the water at the shore](media/lake-shore.jpg)](media/lake-shore.jpg)

[lake.scene](../scenes/planet/lake.scene) puts a lake into the valley. Its surface mirrors land, distant forest and clouds from the picture itself, blurred by the slopes of the waves. Without wind it is a mirror. Light that goes in is lost with the depth, so the bed shows near the shore, and deeper water takes on a color of its own. The [scene format](scene-format.md#lakes) lists the properties of a lake and its liquid, and [ADR-021](adr/ADR-021-liquids-as-gaussians-of-slope.md) tells how it is drawn.

## Detail where the camera looks

Ray draws up to 4 million Gaussians. When more are in view, they get wider, first toward the corners of the picture, where they may be twice as wide as in the middle. [focus.h](../src/apps/ray/focus.h) describes that share as a bell curve over the picture.

The same focus lets single trees show up to twice as far away in the middle of the view, beyond the 1.8 and 3.3 km of the table. It runs ahead of a turn by about 0.3 seconds, because tiles need that long to get ready. If they take too much room, this extra reach shrinks first, and then some tiles stay coarse. Whole trees give way when places for tiles run out, though never closer than 200 m.

The time that the graphics card needs decides on that limit, which never falls below 2 million. While a frame takes less than 80 % of a refresh of the screen, the limit grows bit by bit, also while the camera moves. Above 92 % it falls. After 15 frames in one place a frame may take 15 ms, also while the camera turns.

## Controls

Press **F7** to walk. If the camera is more than 30 m above the ground, you start in flight. Flight gets faster with the height, or a trip to orbit would take hours. [Workspace and controls](scene-controls.md#walk-through-a-scene) lists the keys, the [exposure](scene-controls.md#commands-and-keys) and the [figures in the terminal](scene-controls.md#the-terminal), which count the tiles still missing. **B** drops a ball, a box or a teapot, and **T** throws you: see [bodies on a land](physics.md#bodies-on-a-land). Every view has an [address](scene-controls.md#places-on-a-planet) that you can copy with **F3** and go back to.

## How the build grows the plants

The models take 90 MB, so they are not in the repository. The build runs [generate.py](../tools/landscape/generate.py) once and again when a script in its folder changes. It writes them to `scenes/planet/models`, which Git ignores. [plants.py](../tools/landscape/plants.py) starts from the diameter of a trunk. That sets the width of the crown, after equations fitted to measured trees, and the height, after a curve that levels off at the size of the species. Branches then grow inside the crown.

This takes Python 3 with NumPy and a source folder that can be written to. CMake checks for them when it configures. If something is missing, it prints a warning and builds everything else. The planet scenes then stop with `obj-mesh could not load`, and the tests leave them out. After you install NumPy, run `cmake -S . -B build` again and then build.

## Limits

- **Size and atmosphere.** A [dry height map](scene-format.md#dry-terrain-from-a-height-map) in vacuum or a continuous liquid or frozen sea in vacuum or clear gas can specify its radius. Other scenes use the Earth-sized reference sphere and can [thin the air or take it away](scene-format.md#bare-ground). A scene chooses the seed, the [landforms and the sea](landforms.md), the [weather](scene-format.md#lights-and-receivers), the sun, the haze and the wind.
- **No river or puddle, and lakes only where a scene puts them.** The planet of these scenes has no sea, and its lowest land lies a few meters above the zero level. [Continents and seas](landforms.md) come with other landforms, where liquid seas reflect the sky and sunlight.
- **A lake is drawn from above only.** From below its surface Ray shows no sky and no total reflection.
- **The same forest everywhere.** There are no climates. The tree line has the same height at the equator and at the poles.
- **No physics scenes.** The loader refuses a planet together with the `physics` form. [Bodies on a land](physics.md#bodies-on-a-land) need no form.
- **Glass casts no light on the ground.** Its caustics fall on solids and on meshes that the scene brings itself. Ground and plants only get its shadow.
- **You walk through branches.** The ground and the trunks stop you, and solids or meshes that the scene brings itself.
- **Some scenes stay at the start.** A scene with solids, meshes, a floor, point lights or spotlights of its own does not move along with the camera. Far away, up is then wrong and places get inexact. Scenes that only use `lamp` do move.
- **Detail changes in steps.** Trees and ground switch from one level to the next without a fade. Up to 700 m, trees do so at slightly different distances, which hides the line and not the switch. Further away, a whole tile of forest switches at once. The new trees have other outlines, while the mean color of the forest changes by at most about 6 percent up to 7 km away.
- **Far clouds can look like a gray deck.** From orbit, the cover toward the horizon has little shape, as the picture above shows. Shadows between clouds end where their map ends, 50 km away or at twice the height of the camera.
- **Whole clouds do not form or vanish.** They only drift with the wind.
- **The haze does not catch the light of lamps.** A beam shows where it lands and not on its way. Ground in the shadow of a tree still sends light back, because the thread that follows this light does not see the trees. On its last way to what you see, trees do block it.
- **An empty night sky.** There is a little light from moon and stars, and neither is in the picture. A scene can name [balls and lights beyond the planet](scene-format.md#beyond-the-planet), and they do not light the ground.
- **Much memory.** On the graphics card, the buffer for the Gaussians of tiles alone takes 1.3 GB. In system memory, tiles take [up to 8 GB](architecture.md#which-tiles-stay), so that places you come back to are there at once.

## Decision records

- [ADR-015](adr/ADR-015-splat-levels-for-distant-copies.md) merges leaves into Gaussians and puts more detail in the middle of the view.
- [ADR-016](adr/ADR-016-good-enough-now-exact-later.md) caches light and visibility and estimates what is not cached yet.
- [ADR-017](adr/ADR-017-land-in-tiles-around-the-camera.md) makes land in tiles around the camera.
- [ADR-018](adr/ADR-018-a-planet-of-tiles.md) turns the tiles into a planet, with times for each camera path on a Radeon RX 7900 XTX.

They are working drafts from the time of the experiments. Where they differ from this page, the code is newer.
