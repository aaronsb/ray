# Continents and seas on a planet

[![A coast from 300 m up: grassland with single trees on the right, and on the left a sea that goes from pale green at the shore to dark blue](media/continents-coast.png)](media/continents-coast.png)

[continents.scene](../scenes/planet/continents.scene) opens a planet with continents, ocean floors and coasts. It starts in a valley on dry land.

```sh
./build/ray --view --scene scenes/planet/continents.scene
```

**K** goes to a coast at eye height, 1,700 km away, **O** to a height of 5,000 km, and **Home** back to the start. **F7** walks or flies, as on the [other planets](planet.md#controls).

## What a scene can say

```lisp
(planet (seed 1) (landforms plates (count 12) (seed 4)) (sea 0.71 water))
```

| Word | Range | Without it |
| --- | --- | --- |
| `seed` of the planet | Whole number from 0 to 1,000,000,000 | Required |
| `landforms` | `noise` or `plates` | `noise`, the land of the other scenes |
| `count` of plates | Whole number from 3 to 16 | The seed of the plates gives 9 to 14 |
| `seed` of plates | Whole number from 0 to 1,000,000,000 | The seed of the planet |
| `sea`, the share of the surface under water | 0 to 0.95, or exactly 1 | 0.71 with `plates` and 0 with `noise` |
| `snow` | A file with a [table of snow](scene-format.md#snow-on-a-planet) | Snow above one height everywhere |

The last word of `sea` names the liquid. It may be left out and then means water. Another one needs a [material of the type `liquid`](scene-format.md#lakes) before the planet. For now a sea has the color of water, whatever it is made of.

The 0.71 is the share of the Earth. For planets with plates it is a working assumption, set in `landformsKinds()` in [landforms.h](../src/parametric/land/landforms.h). A planet that sets only its seed keeps its ground, plants and clouds to the last bit.

A value out of range stops the scene with a message such as `Line 7: count of plates takes a whole number from 3 to 16, not 40`. If the line is in an included file, the message starts with the name of that file.

An [address](scene-controls.md#places-on-a-planet) names the ground and the sea of a planet with all that differs from the defaults, but not its snow, weather, cloud cover or substance. An example is `3-plates-count12-sea0.6@43.7,-10.04,500`. So an address from one planet does not open on another with the same seed.

## Where the parts are

- **The source of landforms** answers one question: for a place, its height above the level of the coasts in meters, how mountainous it is, how worn, and how much fine detail it has, the last three from 0 to 1. [plates.cpp](../src/parametric/land/plates.cpp) is one source. The planet asks through the class `Landforms` and does not know what is behind it.
- **The planet** adds everything finer than a few kilometers, finds the level of the sea for the share, and finds the start. `planetOf()` makes it from the description in the scene.
- **The viewer** gets that description and asks for tiles. It contains no word about plates.

To add a source, add a line to `landformsKinds()` with its parameters and make it in `planetOf()`, which refuses a name that it does not know. The loader and [worldmap](../tools/worldmap/README.md) read names, parameters, ranges and the usual share of sea from that list.

The numbers in `plates.cpp` are of two kinds. The depths of floors, ridges and shelves and the height of continents follow means of the Earth roughly. The widths, and how high mountains and island arcs rise, were chosen by eye until the planets met the limits in [tests/landforms.cpp](../tests/landforms.cpp).

## The start

`Planet::home()` looks for the floor of a valley outside of the tropics and the polar circles, with a ridge near by. If there is none, it takes dry land about 200 m above the sea. A source can also name its own start. The fair weather of the sky moves to that place.

## The sea

The `planet sea-full` capability in `ray --forms` permits a continuous
surface. Use `(planet (seed 5) (sea 1 water))` for an ocean or add
`(ice 0.7 0.8 0.9)` inside that form to freeze it. A continuous sea
starts on its surface at zero latitude and longitude. A local camera
at `(0 3 0)` starts 3 m above it. There are no coastlines, lakes or
vegetation. The engine skips terrain synthesis, assumes a flat floor
4,000 m below the datum and uses this depth only as a rendering
approximation. Ice changes the surface material and disables waves.
It supplies no measurement of ice thickness.

For a rendered landscape, `whereami`, `view-sample` and `site-sample`
report `terrain.seaFraction`, `terrain.fullSea` and `terrain.frozenSea`.
The fraction is the applied coverage target. Partial coverage uses
an estimated elevation quantile and reserves land for a dry start.
Fractions strictly between 0.95 and 1 are rejected. A continuous sea
also reports `terrain.assumedDepthM`. Site depth includes the space
beneath a frozen surface and cannot establish the presence of liquid.

The sea is a level surface at one height above the ball. Its color goes from pale green to dark blue with depth, by a factor of e for each 12 m. The colors were chosen by eye. Wind tilts the reflection of the sky, clouds and sun. Waves smaller than a pixel spread the reflected light into glitter. A frozen sea keeps its solid color and can have [static reflections](scene-format.md#static-reflections-on-a-solid-layer). The walker can walk on either surface.

For an open sea, the `material liquid density tension ior` capability
lets the caller declare a [liquid](scene-format.md#lakes) before the
planet and use its name as the final word of `sea`. For example,

```
(material fluid (type liquid) (density 450) (tension 0.02) (ior 1.27))
(surface-gravity 1.6)
(planet (seed 5) (sea 1 fluid))
```

The terrain report includes `gravityMps2`. An active open sea also
reports `densityKgM3`, `tensionNPerM` and `refractiveIndex`. Density and
surface tension govern wave dispersion at the applied gravity. The index
sets the Fresnel reflectance. The sea still uses the depth-based background
color above. Frozen surfaces have no active liquid optics or waves.

The surface is part of the tiles of ground. Where the ground lies below the sea, `Planet::surface()` lifts it to that level, and `Planet::ground()` still gives the ground itself.

### Resolved waves in a survey

`site-sample` includes `terrain.center.waves` for the location beneath the
observer. `resolved-sea-modes/1` and `resolved-lake-modes/1` read the
phase, direction and slope of each mode in the latest packet sent for
rendering. For a lake, `lakeIndex` gives its zero-based position in the
scene's list of lakes. The packet retains its tangent frame, origin,
`clock` and `seconds`. Reading the packet does not regenerate the spectrum
or change its time.

An `available` sample gives `count` (at most 48), `heightM` relative to the
mean level, and `slopeEast` and `slopeNorth` as dimensionless rise per metre.
For slope amplitude s, horizontal wave vector k and local phase θ, each
mode contributes s sin(θ)/|k| metres. Its gradient is s cos(θ) k/|k|.
The slopes use the same tangent rotation as the shader. This is the
unfiltered wave field. Individual pixels can resolve fewer modes, and
unresolved slope variance supplies no phase. The walker and the survey's
`groundM` and `depthM` still use mean level. Floating hulls use the
[filtered field below](#floating-and-sinking-objects).

Calm water can give measured zeros. `unresolved` means no usable packet or
only unresolved variance. Other statuses include `absent` for a world
without a sea, `dry` at a land point, `frozen` at a solid layer, and
`unsupported` outside the local hemisphere or spherical terrain. The `validity`
note explains each result. Unavailable values have no numeric substitute.

### Sunlight at low angles

A facet can send direct light to the eye only when both paths are visible.
The sea pass uses [height-correlated Smith masking and shadowing](https://www.pbr-book.org/4ed/Reflection_Models/Roughness_Using_Microfacet_Theory#TheMasking-ShadowingFunction)
for liquid seas and reflecting solid layers. It projects the unresolved
Gaussian slopes along the directions to the eye and sun. For projected
mean cosine μ and standard deviation σ, the visible area before masking
is A = μΦ(μ/σ) + σφ(μ/σ), using the normal CDF and density. With
Λ = A/μ − 1, the joint visibility is 1/(1 + Λeye + Λsun).

Run `ctest --test-dir build -V -R '^facet-mask$'` to integrate the direct
reflection of a collimated beam over the outgoing hemisphere. At a 1° sun
elevation, index 1.309 and isotropic slope RMS 0.06 per axis, counting
only the view path predicts 109% of the incoming power. The joint model
gives 58%. At 10.4° both give about 28%. Bright individual pixels can
still saturate at high exposure. This check excludes the finite solar disk,
diffuse substrate, atmosphere and separate lake pass.

### Shoreline fetch

Use the CPU probe to sample a disc without opening a window.

```sh
./build/wind_fetch --footprint 1-plates-sea0.11 27.694 -86.873 100 2
```

The last two arguments are the disc radius and the terrain filter width
in metres. One terrain instance supplies the centre and four points on
the rim, due east, west, north and south. The probe and the live survey
use the same great-circle displacement, including across a pole or the
date line. Each depth is a point measurement against the mean sea level.
Counting wet points gives a sample fraction. Estimating inundated area
would require an integration rule and additional error information.

The `sea-wind at offset toward speed` capability lets you choose one
point at which Ray measures how far the wind blows across open water.
For example, the following excerpt places that point 900 m away
along a heading of 58.95° from the centre of the survey.

```
(material fluid (type liquid) (density 600) (tension 0.03) (ior 1.27))
(surface-gravity 2)
(planet (seed 1) (landforms plates) (sea 0.11 fluid))
(sea-wind (at 27.6936909 -86.8752053)
          (offset 771.0457669785446 464.2073084565427)
          (toward 65) (speed 9))
```

`at` centres a north-up grid of 320 × 320 cells, each 32 m across.
`offset` moves the anchor east and north in metres and defaults to
zero. `toward` names the direction the wind travels in degrees clockwise
from north, from 0 up to but excluding 360. Speed ranges from 0 to
60 m/s, including calm. Ray samples the nearest grid cells along five
upwind rays at 16 m intervals as the scene opens. This example gives
496 m directly upwind and a weighted fetch of about 572.2 m. The same
grid and wave statistics are available in `wind_fetch`.

In camera and site reports, `terrain.seaWind.status` is `applied` for a
wet anchor. `terrain.fetchM` gives the weighted distance. If any ray
ends at the grid boundary, `seaWind.edge` is true and `fetchSource` is
`shoreline-clipped`. The applied value then estimates a lower bound.
`dry` and `outside` retain the default 500 km fetch and ordinary wind
settings. `no-sea`, `frozen` and `ground-off` report why no ocean waves
are active.

One spectrum applies across the scene even when the camera moves.
For an applied anchor, `windXMps` and `windZMps` are east and south at
the anchor. A [scene epoch](scene-format.md#scene-epoch) holds the
phases at the specified instant. Otherwise they follow the scene track
clock, which stays at zero for a scene without tracks. Default sea waves
follow the wind clock. Check `waveClock` and `waveTimeSeconds` when comparing captures.
`heightRmsM` covers resolved waves, `longWaveSlopeVariance` covers
wavelengths over two metres and `totalSlopeVariance` includes the
unresolved bands used to spread reflected light.

## What it costs

Measured on 24 December 2026 on a Ryzen 9 9950X3D and a Radeon RX 7900 XTX, 1833 × 997 pixels, while other programs kept the processor busy at a load of 9 to 17. Seed 1, in one go: today's planet built from main at 9b10e23, plates twice, and today's planet again. A figure is the median of six readings in one run. The heights are those above the start of each planet.

| GPU time of a frame, ms | Today's planet | With plates and sea |
| --- | ---: | ---: |
| 900 m | 10.8 and 10.4 | 10.6 and 10.4 |
| 20 km | 10.3 and 10.2 | 11.5 and 11.5 |
| 400 km | | 10.1 and 10.0 |
| 5,000 km | 7.9 and 7.5 | 8.4 and 8.1 |
| The coast of the scene, at eye height | | 15.2 and 15.5 |

At 20 km the planet with plates takes 1.3 ms longer. There are twice as many Gaussians of forest and clouds in that view, 2.4 million and not 1.1, and the rays of the camera take no longer. At 5,000 km it is about .6 ms, for the finer tiles of coasts.

The start takes about 0.7 s longer. The plates, the level of the sea and the search for a start take 0.65 to 0.76 s together, and today's planet needs next to nothing for them. The ground of a tile takes 3.5 ms with plates and 3.8 ms without, on one thread.

### Coasts from orbit

The outline of a coast is the main thing one sees from orbit, and it needs finer tiles than the land beside it. A tile that lies partly under water and shows in the picture splits until its cells are at most 2 pixels wide, except where one of the two limits below stops it. This holds for tiles 33 km wide or more. From 5,000 km it costs about .8 ms on the graphics card. All other ground splits by its distance, and by the number of lines and the focal length once a picture needs more than 1,200 lines through a lens of 30 mm. The rules are in [ground_split.h](../src/apps/ray/ground_split.h).

Two limits keep that in bounds.

- **Slots.** There is room for 1,536 tiles of ground, those included that have split. When a view asks for more than 1,400, coasts give way before anything else, down to the rule for all ground. They come back while fewer than 1,250 are asked for.
- **Mountains.** They stand about 40 km apart. Cells of 4 km show them and cells of 8 km do not. Where the ground around a coast has cells of 8 km or more, the coast stops at 8 km too, or the mountains beside it would stand out as a patch of pale lines. That applies to coasts more than about 1,150 km away. Cells of 8 km look 2 pixels wide from about 5,000 km, and wider from closer by.

The widest cells of a coast, looking straight down at 997 lines through a lens of 30 mm, worked out without the viewer:

| Height, km | 500 | 800 | 2,000 | 3,000 | 4,000 | 5,000 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Width, pixels | 2.0 | 7.7 | 4.4 | 3.2 | 2.4 | 2.0 |

A window starts with full coasts and gives some up if it has to. A picture for a file waits for all tiles in its first frame, where no slot comes free again. So it starts without finer coasts and adds them while fewer than 1,250 tiles are asked for.

Slots that a view asks for once it has come to rest, counted by [tests/ground_split.cpp](../tests/ground_split.cpp), with a lens of 30 mm:

| View | 997 lines, without the rule | 997 lines | 2,160 lines, without the rule | 2,160 lines |
| --- | ---: | ---: | ---: | ---: |
| The start, on foot | 1,049 | 1,256 | 1,421 | 1,441 |
| The start, 900 m | 994 | 1,211 | 1,375 | 1,395 |
| 20 km | 536 | 884 | 767 | 1,384 |
| 400 km | 264 | 645 | 417 | 1,357 |
| The coast, **K** | 1,139 | 1,221 | 1,555 | 1,559 |
| The orbit, **O** | 51 | 355 | 149 | 375 |

The start on foot and **K** at 2,160 lines need more than 1,400 by the rule for all ground alone.

In the viewer no tile of ground went without a slot in these views, at 997 and at 2,116 lines. Two were not looked at with that count: the start on foot, and 20 km at 2,160 lines. What does run short at the start is the buffer for Gaussians, with and without the rule for coasts. At 997 lines the extra detail in the middle of the picture then comes and goes, and at 2,160 lines whole trees end at 200 m and not at 700.

Tiles differ in color along a shared edge, since each takes the mean color of its own cells. From orbit that can show as a faint straight line inside a continent. It is no gap.

## Climate

The rule in [climate.h](../src/parametric/land/climate.h) works out warmth and rain for the [map of climates](../tools/worldmap/README.md). Nothing in the viewer reads it, so forest grows at every latitude.

Judged by the share of arid land, the first version of the rule was too dry near the equator and too wet from 30 degrees on. These are two causes.

- **Near the equator the rain was too low,** 735 mm a year on land from 0 to 10 degrees where 1,859 mm are measured. That version knew only wind along a circle of latitude, so air dried out over land at every latitude alike.
- **From 30 degrees on the rain is not too high.** From 40 to 50 degrees it is 570 mm where 632 are measured. With the measured rain in its place, still only 11 % of that land comes out arid and not 43 %. What remains is warmth, because by the definition of Köppen cold land needs less rain. The rule gives London 2 degrees Celsius and Moscow -1, which is 6 to 9 degrees too cold. If all land were 6 degrees warmer, 30 % would be arid from 40 to 50 degrees and not 15 %. A measured map of warmth would settle how much of the rest it explains. The curve of warmth is unchanged.

The second version adds one mechanism, the vapor that the Hadley cells carry along the meridian, after [Siler, Roe and Armour 2018](https://doi.org/10.1175/JCLI-D-18-0081.1), equations 2 and 4 to 9, with their constants. The cells bring rain to a belt that ends 8.5 degrees from the equator on both sides, and take vapor away from there to about 30 degrees. No number was fitted to the map of climates.

### Comparison with the Earth

The rule gets the heights and coasts of the Earth from the ETOPO relief of NOAA, as means over a quarter of a degree, where land is all that lies above 0 m. The version of ETOPO was not noted. It then works out a climate and its class for each cell of half a degree. Two data sets stand for the measured Earth: the classes of [Beck and others 2018](https://doi.org/10.1038/sdata.2018.214), present day, half a degree, and the rain of the [Global Precipitation Climatology Project](https://psl.noaa.gov/data/gridded/data.gpcp.html), version 2.3, monthly means of 1991 to 2020 in cells of 2.5 degrees. Shares are of the area of the land that both the relief and Beck's map know. None of these files is in the repository. With the relief as a [map file](../tools/worldmap/README.md#a-map-from-another-tool), `worldmap sheet.png --heights earth.map` gives the shares of the second table to within half a point, since it looks at other cells.

Arid land in percent, both hemispheres together:

| Latitude, degrees | Measured | First version | With Hadley cells |
| --- | ---: | ---: | ---: |
| 0 to 10 | 10 | 62 | 21 |
| 10 to 20 | 45 | 75 | 88 |
| 20 to 30 | 68 | 80 | 88 |
| 30 to 40 | 53 | 41 | 44 |
| 40 to 50 | 43 | 15 | 15 |
| 50 to 60 | 7 | 2 | 2 |

| Share of the land, % | Tropical | Arid | Temperate | Cold | Polar | Same group as measured |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| [Peel and others 2007](https://hess.copernicus.org/articles/11/1633/2007/hess-11-1633-2007.pdf) | 19.0 | 30.2 | 13.4 | 24.6 | 12.8 | |
| First version | 5.8 | 39.9 | 8.9 | 24.3 | 21.2 | 57 % |
| With Hadley cells | 10.7 | 37.8 | 6.5 | 24.0 | 21.0 | 62 % |

### Known limit: land from 10 to 30 degrees is too dry

This error comes from the rain and not from the share of sea, since the comparison uses the heights and coasts of the Earth. On land from 10 to 20 degrees the rule gives 237 mm a year where 954 are measured, and 217 where 601 are measured from 20 to 30 degrees. With the measured rain in place of its own, the rule finds 31 and 57 % arid land where 45 and 68 are measured. So 11 to 14 points have other causes, among them the warmth, the seasons and the cells of 2.5 degrees of the measured rain.

The published cells are a mean of the year. On the Earth the wet belt moves toward the summer hemisphere. We tried that shift alone, by 6.25 degrees to each side, half of the way from 5.3° S to 7.2° N in [Donohoe and others 2013](https://dspace.mit.edu/handle/1721.1/85073). It lowers arid land from 88 to 84 % between 10 and 20 degrees and changes nothing from 20 to 30, so it is not in the code. What is still missing is probably the monsoon, wind from the sea that land draws in as it warms up in summer. The rule has no such wind.

The curve of warmth is steeper near the equator than the measured one, so the cells also come out too strong: 2,900 mm a year at the equator itself. The rule caps this at the rain over the sea.

On planets with plates the tropical share grows from 8 to 10 % of the land to 14 to 17 % (seeds 1 to 3, 71 % sea), and the arid share falls by 2 to 5 points. A planet without a sea keeps its climate, because the cells carry the vapor of seas.

## Measuring a landing

During a walk on spherical terrain, `site-sample` reports
`terrain.walkSupport` once the local frame is ready. `grounded` is the
walker's contact state. A separate vertical ray from the walker eye
before camera bob reports the first collision `source` (`mesh`, `object`,
`safety` or `none`) and `clearanceM` when it hits. A broad foot on a slope
can stand higher than the surface directly below its centre.

The safety plane follows the filtered terrain while tiles load. Once
all nearby tiles are ready, the plane moves below their collision bounds.
For a landing on terrain, check for grounded feet and a mesh hit.
`terrain.center.groundM` remains a survey with a 2 m filter. Its height
can differ from the fine collision mesh by over a metre.

## Floating and sinking objects

On an open sea or lake, `drop ball` and the other local drop commands
use the submerged terrain as the collision floor. The active liquid
material supplies the density. The walker keeps its previous supporting
surface. On a frozen sea, objects collide with the ice.

A [scene-supplied box](scene-format.md#a-mobile-solid-on-a-planet)
provides an independent test of displacement. The solver multiplies
collision volume by the box density to obtain mass. A 0.6 × 0.12 × 0.6 m
solid at 917 kg/m³ weighs 39.6144 kg. In a 1000 kg/m³ liquid the predicted
equilibrium is 91.7% submerged, leaving 9.96 mm of the upright box above
the mean water surface. In a 600 kg/m³ liquid it sinks. A continuous
frozen sheet remains solid terrain.

At each active physics step the local free surface cuts the collision
hull. Jolt applies buoyancy at the centre of displaced volume using local
gravity and the ratio of fluid density to hull density. A closed convex
hull approximates the teapot, including its interior.

For a hull with collision volume V, Ray approximates the footprint by a
disk of radius R = (3V / 4π)^(1/3). A Gaussian with σ = R/2 matches this
disk's variance along either horizontal axis. Ray multiplies each resolved
mode's height and gradient by exp(−|k|²σ²/2). A swell lifts and tilts
the local immersion plane. Ripples much shorter than the hull contribute
very little. For the 0.25 m radius ball on a stationary crest of height
0.12 m at |k| = 0.5 rad/m, the expected rise is 0.11977 m.

Each frame's physics steps hold the most recently submitted wave packet.
It can precede the next displayed sample by a frame. The packet's clock
determines phase. A paused epoch holds an anchored sea steady. Lakes
follow the scene wind clock, so they can keep moving independently.
Changing phases can wake a floating body in the affected layer.

**Drag at a moving interface.** Ray can estimate how fast the wave
surface crosses a hull. The available data leave the velocity of water
particles and any current unknown. At fixed position x a resolved wave
has phase φ = k·x − ωt and filtered height A sin φ. Ray sums −ωA cos φ
over the modes used for immersion. Dividing by √(1 + |slope|²) gives
the normal speed of that local plane, positive out of the liquid. This
derivative excludes the hull's own passage across a slope.

For an advancing wind or track, Ray scales that speed by the measured
wave seconds per physics second. The wave clock must have advanced by
the expected frame interval, capped at 0.1 s. A fixed 1/60 s capture
advance can therefore carry up to six wave seconds per physics second.
Both 1/120 s solver steps in that capture use the same sampled velocity.
A paused clock, a seek or any explicit epoch, including a preview step,
produces no velocity estimate. A new wave height can still change the
hydrostatic force at a snapshot.

For a partially immersed hull let f be the submerged volume fraction.
The estimated resisting area S = fπR² uses the same equivalent sphere
as the wave filter and ignores hull orientation. Let u be the hull
centre's velocity along the outward normal minus the plane speed. The
normal drag impulse in N·s is −½ρ C S |u|u Δt, where ρ is the fluid
density in kg/m³ and C = 0.5 is an assumed dimensionless coefficient.
It acts through the centre of mass. Limiting its magnitude to m|u|
prevents overshoot and dissipates energy in the moving plane's frame.
A rising wave can lift a resting hull. This term supplies no lateral
current or spin. Jolt retains its buoyant torque and angular damping.
Fully submerged hulls and surfaces without a motion estimate retain
Jolt's still-fluid drag approximation. No wake, breaking wave or moving
shoreline is simulated.

Each `terrain.dynamics.bodies[]` entry reports `drag.method` as
`surface-normal`, `still-fluid` or `none` and `drag.current` as null.
For `surface-normal`, compare `surfaceNormalMps`, `hullNormalMps` and
`relativeNormalMps` at the start of the immersion step with `waves.normalWorld`.
The same receipt supplies `clockRate`, `coefficient`, `areaM2`,
`stepSeconds` and signed `impulseNs`. The later rendered pose can include
additional impulses from gravity, buoyancy and contacts.

A 2 m terrain filter checks the sea mask at quarter-metre grid points near
the hull centre, with up to 512 cached results. A continuous sea skips the
mask. A lake must reach the hull centre, stand above any sea and have a
wet bed there at the 2 m filter. Dry banks get no lift. Where a liquid
exists but the packet has no usable phase, the solver uses mean level.

Each lake supplies its own level and density. Ray currently shares one
spectrum across lakes, using half the scene wind, the largest lake diameter
as fetch and the first lake's liquid for dispersion. The simulation reads
that same spectrum.

To check a floating ball and record the matching `lakeIndex` in site
and body samples, run these commands from Ray on a Vulkan display with
Pillow installed. Use a fresh output directory.

```sh
cmake --build build --target ray planet_models
python3 tests/lake_buoyancy.py OUTPUT
```

Set `RAY_BIN` to select a build other than `build/ray`.

`bodies` reports the submerged percentage when available. A
`site-sample` query on spherical terrain also returns `terrain.dynamics`
when the local simulation is present. Its bounded list identifies each
drop by ID and gives the mass in kg, volume in m³, rest state, elapsed
simulation seconds and submerged fraction from its latest physics step.
A null fraction means there was no applicable surface measurement.
An explicit zero means the sampled hull was clear of the liquid. The
simulation advances independently of a paused orbital epoch.

For a scene-supplied box, `solidId` identifies the authored object
independently of its drop serial `id`. The entry adds `material`, `halfM`,
solid `densityKgM3`, the interpolated centre `positionWorld` in metres,
the same point in the original scene frame `positionSceneM`, orientation
`rotationWorldXYZW` as a quaternion and current velocity `velocityWorldMps`.
With the same setup as the lake check, run
`python3 tests/local_solid.py OUTPUT` to record the drop and compare
immersion after the initial oscillations. The sample uses calm water.

The `waves` object on each entry in `terrain.dynamics.bodies` describes
the plane actually used by the last physics step. `absent` means no
sampled fluid, `mean` means the unmodified plane, and `available` means a
resolved packet, including explicit calm water. The last two supply
`densityKgM3`, `hullCenterWorld` (the collision body's centre of mass
when the solver evaluated immersion), `atWorld` (a point on that plane in metres), and
`normalWorld` (the outward unit normal). These XYZ vectors share the
body-centred world axes of a spherical terrain camera. `atWorld` lies
on the radial line through the hull centre. It is independent of the
camera's moving rendering origin.

To apply the same observation in another local solver, subtract its
world origin from `atWorld`, then rotate this point and `normalWorld`
into local axes. The submerged half-space satisfies
`dot(point - atWorld, normalWorld) < 0` in any one frame. For a resolved
sample, `heightM` and `slopeWorld` already include the Gaussian filter
of width `sigmaM`. Use these to check the plane, without applying an
additional displacement. `clock` and `seconds` identify the phase time.
This single plane describes that hull and instant only.

### Local waterline

For a single free hull on an open, continuous sea, the camera can test
visibility against the plane used for immersion. A crest hides the hull
and a trough reveals surfaces below the mean sea triangles. The camera
query keeps the sea triangle for its colour and compares the corrected
depth with the hull. The reflection pass reads this depth too. Its
existing wave spectrum still supplies the optical slopes. This does not
add a reflected image of the hull or refract the submerged part.

`waves.contactPlane` reports whether Ray supplied that plane with the
moving mesh. It requires a resolved non-calm sea, no lake or placed
geometry, a gentle slope and a support plane within one bounding radius
of the hull centre. The wave height must also fit within that radius.
The camera fades displacement across one projected radius outside the
hull bound, between 32 and 64 radii away and at grazing angles. These
limits keep the secondary query local. Ordinary terrain, multiple
bodies and calm water keep the mean-water intersection.

Run `python3 tests/sea_contact.py OUTPUT` with a Vulkan display and Pillow.
It pairs a crest and trough image with telemetry by frame number, then
tests visibility of a red box where the two waterlines disagree.

For moving drag, run `python3 tests/sea_drag.py NEW_OUTPUT` from Ray
with a new directory name. This scene uses the live wind clock, with
no paused epoch or track anchor. The test checks six distinct instants
of partial immersion, reconstructs projected area, relative speed and
bounded impulse, and verifies that the current remains unknown.
The directory retains the scene, viewer log, images and complete
`site-sample` replies in `drag.jsonl`. Set `RAY_BIN` to select a build.

### Sampling a held or advancing sea

A local physics step samples the last submitted packet. During an explicit
sea epoch preview the first draw can therefore precede the matching step.
Ray keeps rendering and waits for a real step at that epoch for active or
partially immersed hulls. It saves the hull sample with the frame before
waiting for GPU completion. A failed preview times out without confirming a
stale contact. The returned `terrain.dynamics` distinguishes the packet's
`waves.seconds` from elapsed solver time in `ageSeconds`. Lake waves keep
their independent wind clock. Ordinary camera telemetry skips this work.
