# ADR-021: Standing liquid, with small waves as Gaussians of slope

> Working draft. A first lake runs, with points 1, 3, 5 and 6 below. The rest is a plan.

Status: Draft
Date: 2026-12-23
Deciders: @aaron
Related: [ADR-015](ADR-015-splat-levels-for-distant-copies.md), [ADR-016](ADR-016-good-enough-now-exact-later.md), [ADR-018](ADR-018-a-planet-of-tiles.md)
Reversibility: reversible, a scene without a liquid stays as it is

## Context

Ray shows solids and gas. It has no liquid, apart from glass shapes with another index of refraction. A film, a puddle, a lake and an ocean are the same thing at different sizes, and none of them has to be water: Titan has lakes of methane under thick air. A liquid also has to work without a planet, such as in a tray on a flat floor or in a Cornell box.

This record is about how a liquid looks and moves on a small scale. Why a coast or a beach is where it is belongs to the making of land and is left out.

## Proposed decision

1. **A liquid is a material, and its form decides how it is simulated.** Liquids become a material family beside metals, crystals, minerals and the rest. To the index of refraction and the absorption that glass already has, a liquid adds density, surface tension and viscosity. The material is the same in a cup and in an ocean, but the work is not:

| Form | What moves | What is drawn |
| --- | --- | --- |
| In a cup or tray | A surface held by walls, which tilts, sloshes and reacts to bodies in it | A closed volume like glass, with rays bent on the way in and out |
| Film | Nothing, or it dries | A change to the solid below it |
| Puddle, lake | Small waves from the wind on a level surface | A surface with ground below it |
| Ocean | Waves from the wind over a level that the whole body shares | The same surface in tiles, from the shore to orbit |

   The scene names the form, or a hollow and a level imply it. Names in code, scenes and docs use the form (lake, ocean, puddle) or the name of the material.
2. **The surroundings come from the scope the liquid is in.** Gravity, wind and the density of the air belong to a room or a body. A scene without any gets plain defaults, so a tray in a box needs no planet.
3. **Waves have three representations, chosen by the size of a pixel:** displacement, normals and a distribution of slopes. Waves much longer than a pixel move the surface. Waves about as long tilt its normal. Shorter ones become a Gaussian of slopes, a mean and a covariance along two axes. This is a slope distribution as in microfacet models. What one representation drops, the next one takes up, so the sum of the squares of the slopes stays the same at every distance.
4. **That Gaussian follows the rule of the splat levels.** ADR-015 merges leaves by mean and covariance. Patches of a liquid merge in the same way, only with slopes in place of positions. A distant lake is then a few numbers for each cell and costs the same in calm and in storm.
5. **The covariance is the width of the reflection, and the picture is its source.** What a surface mirrors at a slant is mostly in the picture already. It is read from there, blurred by the spread of slopes, and only what the picture cannot hold needs rays. See "How a lake mirrors".
6. **Light below the surface is lost with distance,** by the absorption of the substance and by what its particles scatter back, on the way down and up again. The ground under a shallow edge stays visible without a separate effect. The color of endless depth follows from the same numbers: 0.33 times the light scattered back over the light absorbed (Morel and Prieur 1977). That holds while little is scattered back.
7. **A film has no geometry.** It darkens the ground, makes it smoother and lets the solid show through. A thicker film becomes a puddle when it covers the grain of the ground.
8. **Foam and spray are splats,** like clouds. They scatter light and have no surface.
9. **Disturbances are wave packets.** A packet is a Gaussian that carries a short train of waves and travels at the speed the liquid gives it. A dropped ball sends out a ring of them. This is an idea to try, not a plan.

## How a lake mirrors

The camera pass draws the light from below the surface and the glint of the sun, and leaves out what is mirrored. When the splats are drawn and before they are laid over the picture, `shaders/mirror.comp` adds it. All of it is of the same frame, so nothing lags, and no step is left to chance.

1. **Throw.** Each pixel of land, forest and clouds goes to the place where a flat surface would show it, and the nearest one stays. The surface is part of a ball. Three steps of Newton's method find where the light meets it, off by at most 0.04 pixels from 1.5 m to 400 km above it. So the same code serves a pond and an ocean around the planet.
2. **Fill.** Where the mirrored line leaves the picture at the top or at the sides, one pixel of 16 sends a ray. Over 6 % of the height of the picture the two sources blend. Another 2304 rays look to all sides from a place above the liquid. They fill in what lies past the other edges, and what something in the foreground hides.
3. **Shrink.** Smaller copies follow, each half as wide. Things that stand close behind the surface hardly blur, so far things have copies without them. Otherwise the sky beside a bank would take on its color.
4. **Gather.** Each pixel of the surface walks outward through what a flat one shows. To see a thing, a facet has to be tilted by its distance from the pixel, divided by the share of the way that lies behind the surface. It hides whatever needs less tilt. So each thing gets the share of the facets between two tilts. A facet counts by the area it shows to the eye, which is the integral of a Gaussian times a straight line and has a closed form. Facets that look away from the eye have no share. Each facet mirrors by its own angle to the view, and what is left of the light comes from below the surface. The slopes along the view and across it are correlated, and the samples lean with them. A trunk at the shore spreads by almost nothing and meets its image at the waterline, and the sky behind it spreads by the full width.

Surfaces seen in a mirror or through a lens with an aperture use the mean facet and the mean of the sky.

## What a generator hands over

Ray draws a body of liquid and does not ask how it came to be there. For each one it needs:

| Data | Meaning |
| --- | --- |
| Level | The height of the surface above the ball |
| Extent | A middle and a radius that no part of the surface exceeds, or the whole ball |
| Substance | Index of refraction, absorption and scattering per meter, the mean cosine of the scattered light, density and surface tension |
| Wind and fetch | Speed and direction over it, and how far the wind has blown over liquid |

The shore and the depth are not among them. They follow from the ground, which reaches above the level or lies below it. A generator that knows a depth hands over ground that has it. Today the scene names level, radius and substance of up to eight lakes, `planet.cpp` digs their hollows as a placeholder for a generator, and all of them share one wind and one set of waves. `Planet::bodies()` lists the sea and the lakes, and a radius of 0 stands for the whole ball. The [sea of a planet](../landforms.md#the-sea) is in that list, but it is still drawn as colored ground. In a test the level of the first lake went all around the planet, seen from the shore, from hills and from 180 km up, at 7 to 11 ms for a frame.

## Evidence, 23 December 2026

`tools/liquid/slope.py` compares, for 160 pixels each, the light of 1,600 small facets with that of one Gaussian. The formulas of its waves come from an unpublished model of a coast in three.js. The camera is 1.7 m above a sea like the Earth's, under a sky that brightens toward the horizon with a low sun. The column "mean slope" shows what happens when waves smaller than a pixel are simply dropped.

| Wind | Distance | Error of the mean light, mean slope only | With the Gaussian | Spread between pixels, with the Gaussian |
| ---: | ---: | ---: | ---: | ---: |
| 3 m/s | 10 m | +3.5 % | +1.8 % | 32 % |
| 3 m/s | 100 m | -85 % | -1.8 % | 18 % |
| 3 m/s | 1000 m | -88 % | -0.3 % | 10 % |
| 8 m/s | 3 m | +12 % | -0.4 % | 68 % |
| 8 m/s | 100 m | -17 % | -1.7 % | 18 % |
| 8 m/s | 1000 m | -79 % | -0.4 % | 12 % |

- The mean light is right to 3 % in all twelve cases, near and far. Without the Gaussian most of the glitter of the sun is lost at a distance.
- The last column is what one Gaussian cannot give: single glints in single pixels. It is largest close by, where a pixel holds only a few waves. There the waves have to be drawn, or glints added by chance with the right count.
- The test leaves out waves that hide each other, light that bounces between waves, and motion. It says nothing about time on the GPU.

The numbers of a substance decide the character of its waves. Values for Titan are rounded from memory and have to be checked against sources before a scene uses them.

| Liquid | Slowest wave (minimum phase speed) | Its length | Speed of a wave of 10 m | Reflection seen from straight above |
| --- | ---: | ---: | ---: | ---: |
| Water on the Earth | 0.23 m/s | 1.7 cm | 4.0 m/s | 2.0 % |
| Methane on Titan | 0.12 m/s | 3.3 cm | 1.5 m/s | 1.4 % |

### Single facets against a real surface

The sum over facets leaves out waves that hide each other and light that is mirrored twice. `tools/liquid/patch.py` traces a real patch of waves with both, under a sky with a sun and dark hills on the horizon, and uses no formula for facets. For views from 0.5 to 60 degrees above the surface, in a wind of 4.5 m/s and in a gentle breeze, the mirrored light of the sum is within 1.1 % of the traced one.

- **What is left out shows in the share.** Up to 9 % of the rays meet a second wave, and part of their light goes into the liquid there. So the sum mirrors up to a tenth more of the light than it should (0.32 for 0.28 at 8 degrees), and the light from below is up to 5 % too dark. The two effects cancel in the mirrored light but not in this one.
- **A fitted formula was worse.** The first version took the mean share from Bruneton, Neyret and Holzschuch (2010). Used as we did, it mirrored 14 to 27 % too much light below 15 degrees.

### The first lake

**The times in this section are old.** They were taken with the corners and triangles of all meshes in video memory, which this version does not do. New ones follow. The figures for grain do not depend on it.

Measured on an RX 7900 XTX at 1833 x 997, with the camera at rest. "Before" is the version in which each pixel sent one ray toward a facet drawn by chance.

| View | Whole frame before | Now | Grain before | Now |
| --- | ---: | ---: | ---: | ---: |
| From the shore | 16.9 ms | 10.6 ms | 16.6 | 0.3 |
| Toward the bed near the shore | 19.8 ms | 12.0 ms | 17.6 | 0.2 |
| Trees at the far shore, 120 mm | 31.9 ms | 15.3 ms | 17.1 | 0.2 |
| From a hill, 190 m up | 14.5 ms | 10.6 ms | 12.7 | 0.1 |
| From 760 m up | 11.5 ms | 10.0 ms | 3.6 | 2.0 |

Changes since then keep the frame within 0.5 ms of these numbers.

The cost of the liquid comes from runs of 24 December that switch its parts off and on again, compared at one clock of the graphics card. The hollow and the trees around it stay.

| Left out | From the shore | From a hill, 190 m up |
| --- | ---: | ---: |
| The whole liquid | 1.6 ms | 1.1 ms |
| The ray to the bed | 0.24 ms | 0.37 ms |
| The rays beside the picture | 0.13 ms | 0.27 ms |

Grain is the mean difference between a pixel and the median of its 3 x 3 neighbors, in steps of 255, over the half of the lake that is farther away. What is left from 760 m up is in the light from below and in the glint, not in the mirror. The mirror pass itself takes 0.35 to 0.70 ms. From the shore 0.3 % of the pixels of the lake send a ray, from the hill 6 %.

### How bright the mirror is

In still water no reference is needed: a flat surface has to show the picture above it, times the share that it mirrors at that angle. From the shore, on a planet without trees, distant mountains and low clouds in the water are between 1 % darker and 4 % brighter than that. This leaves out the first 20 rows of pixels below the far shore. The light from below, taken from another picture, makes the check good to a few percent.

A reference of 1024 rays of chance for each pixel fails the same check: it is 0 to 44 % too bright, mostly 20 to 35 %. Small clouds in front of the mountains are missing from it, and the mountains are too pale. The goal was to stay within 3 % of it, and in wind the mirror misses that. Since the reference is wrong itself, its numbers say little about the mirror. They are here because there are no others:

| Wind of 9 m/s, without trees | Mirror against that reference | Left, middle and right third |
| --- | ---: | ---: |
| From the shore | -11.6 % | -11.2, -12.0, -11.8 % |
| From a hill, 190 m up | +0.7 % | -4.2, -0.6, +11.0 % |
| Toward the far shore, 120 mm | -7.1 % | -11.1, -8.1, -1.6 % |

Wind and the view from the hill have no check of the first kind. The +11 % on the right, seen from the hill, are not explained.

What a pixel mirrors was tested in two more ways. With the world painted by direction, mirror and reference look the same way in every view and third, and mirror the same share within 3.5 %. The facets themselves were compared with rays at a real patch of waves in `tools/liquid/patch.py`. Their light agrees within 1.1 %.

## What stands in the way

- The size and air of the Earth are constants in `planet.h`, `land.h`, `live_land.cpp`, `air_tables.h` and `air.glsl`. Another body needs them as data.
- Land without [other landforms](../landforms.md) has no hollows of its own. Of 40,000 places spread over the planet none lies below 6 m. A raised level alone would fill valleys that were not shaped as shores.
- What the picture hides comes from the rays to all sides, which is coarse. A tree in the foreground covers a piece of the hill that the lake would still show.
- Rays meet triangles only. Beside the picture the mirror misses distant forest, which is splats.
- A liquid that touches the glass of its cup shares one boundary with it. Whether the paths through glass can handle two transparent materials that touch is not tested.
- Rooms and landscapes light their scenes in two different ways, and a liquid has to work in both.
- How much slope a wind gives is measured for water on the Earth, on the open sea and from 1 m/s on (Cox and Munk 1954). For other liquids and airs it is a guess. How the waves fade below 2.5 m/s, until the surface is a mirror at 0.5 m/s, is chosen by eye. A measured curve would need the slopes of ripples on a sheltered lake against the wind right above it, from calm to about 3 m/s, together with the length of water the wind has blown over.
- The way that the wind has blown over a liquid moves the slopes between long and short waves, but not their sum, which is always that of the open sea. By the spectrum itself the sum is smaller on a short way: 71 % of that on the open sea at 4.5 m/s over 900 m, as on the lake of the example, and 81 % at 9 m/s. So this lake mirrors a little too softly. The spectrum also stops changing below a few hundred meters. At 9 m/s a way of 1 m and one of 64 m give the same waves, which will matter for puddles and for water behind an obstacle.

## Experiments, in order

1. One lake in a hollow of the first valley: level surface, reflection, absorption, small waves as a Gaussian. Limit: 2 ms of GPU time on the 7900 XTX, no seam between the three representations while the camera rises from 2 m to 2 km, and unchanged pictures without the lake.
2. The same material in a cup in a Cornell box, without any land. This is the other way of simulating, and it shows whether one material can serve both.
3. The same lake with the numbers of methane, and air as data.
4. A film on rock, then puddles.
5. A ball dropped into the cup, with wave packets.

## Alternatives

- **Waves from a Fourier transform on a grid** (Tessendorf) give a rich near view. They repeat with the size of the grid and still need point 3 at a distance. They can represent the middle waves later.
- **A simulated fluid** is exact for splashes in a tray and far too much for a lake.
- **Normal maps that scroll** are cheap, slide instead of travel, and turn a distant lake into a mirror.

## Sources

Cox and Munk 1954 (slopes from sun glitter); Elfouhaily et al. 1997 (spectrum of short waves); Bruneton, Neyret and Holzschuch 2010 (waves move from geometry to normals to reflection by their size in the picture); Olano and Baker 2010 (slopes as mean and covariance in textures); Jeschke and Wojtan 2017 (wave packets); Morel and Prieur 1977 (reflectance from absorption and backscattering, corrections below 5 %); [Ocean Optics Web Book](https://oceanopticsbook.info/view/scattering/level-2) (the mean cosine 0.924 and the share 0.0183 of Petzold's average particles).
