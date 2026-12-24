# ADR-024: Worlds classified from where one stands, and stars

> Working draft from research, and all of it is later work. Ray has one planet, the Earth in size and air, and one sun. No GPU was used. Values, calculations and sources are on [a page of figures](../generated-world.md#standpoints).

Status: Draft
Date: 2026-12-23
Deciders: @aaron
Related: [ADR-018](ADR-018-a-planet-of-tiles.md), [ADR-023](ADR-023-layers-of-a-generated-world.md), and on their own branches ADR-019 (places in nested frames), ADR-020 (scopes, and what Ray is) and ADR-021 (liquids)
Reversibility: words and limits are reversible at any time. The list of values is costly to change once scenes state them

## Context

A world made from numbers should be able to be Mars, Titan or something nobody has seen. A list of types in the code would need new code for each, and real bodies fall between types.

No system for kinds of planets is official, and [six compete](../generated-world.md#systems-for-kinds-of-planets). They sort by what a telescope knows, such as mass and distance. A renderer needs to know what it is like to stand there.

For the Earth, Köppen did that. A map of his classes, from warmth and rain, shows at a glance what kind of world it is. His limits are the freezing point of water and the needs of plants, so they end with the Earth. The idea does not.

## Proposed decision

Worlds get a **standpoint classification**, after Köppen. A **standpoint** is a place on a body where someone could stand, or float where there is no ground.

1. **A world is classified from the ground up.** Each standpoint gets a class from four questions. The world is the set of its classes with their shares, and a short name comes last, from the largest ones.
2. **Köppen and Geiger's classes are the finer division** for standpoints where water falls and can be liquid. There they hold as published.
3. **The answers are worked out from the values of the body,** in our own generator (ADR-023). Another tool may bring its own, and the engine knows nothing of it.
4. **The numbers behind the class also choose the cover of the ground.** So name and picture cannot disagree.
5. **The standpoint classification map** is the sheet of a world: its map in the colors of the classes, their shares, a line across it with the numbers, and its values. It is a diagnostic, drawn by a tool beside Ray, for our worlds and for those from a file.
6. **A star is a temperature, a radius and a distance.** Its class in the system of Morgan and Keenan is a label.

### The four questions

| Question | Answers | Limit |
| --- | --- | --- |
| What falls and pools here? | A substance, and *wet*, *dry*, *frost* or *bare* | Wet if it lies there as a liquid. Dry if more could rise than falls. Frost if it only goes between solid and gas. The freezing and boiling points at the local pressure decide |
| How large is the swing, and on which clock? | *Even* below 10 degrees, *strong* above 50, *marked* between, and *by day*, *by year* or *by place* | The larger of the two clocks. By place where the star never moves in the sky |
| Does the air even out sun and shade? | *Yes* or *no* | How long the air keeps its warmth, against the length of the day |
| Where does the heat come from? | *Star*, *below* or *both* | Both if neither gives more than three times the other |

The limits of 10, 50 and three are ours, and pictures have to confirm them. What one stands on (rock, ice, a liquid) comes from the ground layer and completes the class.

**The third question is a cause of the second.** Air that keeps its warmth for 32 days, as on Earth, evens out a day. On Mars it keeps it for .7 of a day and does not. So the third stays a step in the calculation and leaves the class. The fourth makes no other question simpler. It adds what the others miss: Io's volcanoes, Neptune, and worlds without a star.

### From an icy asteroid to a hot Jupiter

| Body | What falls | Swing | Air evens | Heat | Standpoints |
| --- | --- | --- | --- | --- | --- |
| 24 Themis, an icy asteroid | Frost of water, barely | 104 to 217 K by day | No | Star | Two: bare up to about 35 degrees, frost beyond |
| Moon | Nothing | 96 to 386 K by day | No | Star | One, but for dark holes at the poles |
| Ganymede | Frost of water | 85 to 148 K by day | No | Star | Two: bare dark ice, and frost toward the poles |
| Io | Frost of sulfur dioxide | 99 to 130 K by day | No | Star, and below at volcanoes | Two, and distance to a volcano tells more than latitude |
| Mars | Frost of carbon dioxide and water | Strong, by day | No | Star | Thirteen in [an atlas](https://phys.org/news/2021-03-pocket-mars-atlas-red-planet.pdf) |
| Earth | Water | By day in the tropics, by year elsewhere | Yes | Star | The 30 of Köppen and Geiger, and the sea |
| Titan | Methane | A few degrees, by year | Yes | Star | Dry with dunes near the equator, wet with lakes toward the poles |
| Venus | Nothing that reaches the ground | Even | Yes | Star | One |
| Jupiter, at 1 bar | Nothing, below the clouds of ammonia | Even | Yes | Both | Not worked out by latitude |
| Saturn, at 1 bar | Ammonia, inside its clouds | Even | Yes | Both | As above |
| Uranus, at 1 bar | Methane, near its clouds | Even | Yes | Star | As above |
| Neptune, at 1 bar | Methane, near its clouds | Even | Yes | Both | As above |
| WASP-43 b, a hot Jupiter | Clouds, probably of rock, at night | By place: 1,520 K on the side of day, 870 K on that of night | No | Star | Two: a glowing side, and a dark one under cloud |

The swings of bodies without air are our own calculation. For the Moon 95 to 390 K are measured. The rest comes from [the literature](../generated-world.md#standpoints).

### Where it is weak

- **The Earth is no evidence.** Köppen's classes come out unchanged because they are taken over.
- **Giants.** Heat from below tells Neptune from Uranus. Jupiter and Saturn differ only by where 1 bar lies in the clouds. At half a bar both are inside, so that hangs on the level chosen.
- **24 Themis** is reported to have ice all over, and our two classes say otherwise. What brings up new ice is not among the questions.
- **The Moon and Mercury** get the same name. What tells them apart to the eye, if anything, is the ground and not the climate.
- **Worlds locked to their star** have no day and no year. "By place" covers them.
- **Worlds of one class** work, such as Venus, or a planet without a star: bare, even, warmed from below, at 35 K with the Earth's heat and no air.

### Who did this before

Local climates of other bodies have been classified after Köppen: [Mars by Hargitai](https://planetologia.elte.hu/mcdd/climatemaps.html), by warmth and frost, and [Titan by Olcott 2024](https://earth.yale.edu/sites/default/files/2025-07/Olcott%20-%20Titan%E2%80%99s%20Hydrologic%20Cycle%20Thesis%202024.pdf), in eight regions by warmth, rain and season. A blog on made-up worlds has [one for climates with life](https://worldbuildingpasta.blogspot.com/2025/03/beyond-koppen-geiger-climate.html). Each fits one body, or worlds with plants. A short search found nobody who asks the same questions of all bodies and names a world by the shares, and no other use of "standpoint classification". That is no proof of being first. *Standpoint theory* in the social sciences is about something else.

### The values of a body

A value is on the list only if it changes the picture.

| Value | What changes in the picture |
| --- | --- |
| Radius | Distance of the horizon: 4.8 km on Earth and 1.3 km on Ceres, from 1.8 m up. It also gives the noun: *small world* below 1,000 km, *world*, *giant* without ground |
| Gravity | Height of mountains, how things fall |
| Light from the star, and heat from below | What is solid, liquid or gas, and glow |
| Air: mass above a square meter, mix, dust | Color of the sky, haze, edges of shadows, and how even the warmth is |
| Substances that can fall, and how much of each | Lakes, coasts, frost, clouds |
| Stuff and age of the surface | Color, broken pieces, craters |
| Length of a day, tilt, or locked to its star | How the sun moves, seasons, a side of endless night |

**A name** is the noun and every class with at least a fifth of the ground, the largest first. A sea is named apart. The Moon is a *world, bare, strong by day*. The Earth is a *world with a sea of water, its land dry and cold*, since groups B and D have 30 and 25 % of it.

**"Ocean"** is a liquid with one level for the whole body, open to the sky. One [below ice](https://ntrs.nasa.gov/citations/20190000935) is a *buried ocean* and no part of a name, since nobody stands at it.

What in Ray stands in the way of other bodies, from the radius of the Earth in four files to a sun that never moves, is [listed on the page](../generated-world.md#what-breaks-in-ray-on-other-bodies).

## Stars

The classes of Morgan and Keenan are used everywhere ([review by Maíz Apellániz and others 2024](https://arxiv.org/abs/2410.07301)). With temperature `T`, radius `R` and distance `d`, Ray needs three things:

- **Size in the sky:** the angle `asin(R / d)`, .266 degrees for the Sun. At the same warmth of the planet, a cooler star looks larger by `(5772 / T)^2`, so an M5 star makes soft edges of shadows 3.6 times as wide.
- **Energy:** `5.67e-8 T^4 (R / d)^2` watts on a square meter, 1,361 for the Earth.
- **Color:** from a small table by temperature, above the air. A black body is close enough for color. For the brightness of a cool star it is [four times off](../generated-world.md#is-a-black-body-good-enough).

## First trial

Limits set beforehand:

1. One function without the name of a body gives the classes in the table above from values alone, for the six bodies that the page has a calculation for, and for the giants.
2. All 30 classes of Köppen and Geiger come out as in ADR-023 when the substance is water. Exchanging its freezing and boiling points for those of methane changes no line of code.
3. The sun of `planet.scene` is replaced by 5,772 K, 1 solar radius and the distance of the Earth. The picture of the valley changes by at most 3 of 255 on average.
4. The valley gets the radius and the air of Mars. Its horizon from 1.8 m lies at 3.5 km, the sky without dust is black, and no table fails.

## Open questions

- At which pressure does one float on a giant?
- Which values describe dust and haze, which color the sky of Mars and Titan?
- Which colors does the map use outside of Köppen's, which are taken?

## Alternatives

- **Names from the mean values of the body,** as in the draft before. The Moon was "cold", with 390 K at noon.
- **A list of types in the code,** quick for three planets and wrong for the fourth, or **one of the known systems,** which leave out the ground and what falls on it.
