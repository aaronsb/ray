# ADR-024: Worlds classified from where one stands, and stars

> Working draft. The four questions exist as code on `explore/sea` and nothing draws from them. Ray has one planet, the Earth in size and air, and one sun. Values, calculations and sources are on [a page of figures](../generated-world.md#standpoints).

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
5. **The standpoint classification map** is the sheet of a world: its heights, its classes in their colors, the shares and a legend. It is a diagnostic, drawn by a tool beside Ray, for our worlds and for those from a file.
6. **A star is a temperature, a radius and a distance.**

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
| 24 Themis, an icy asteroid | Nothing, but it is made of ice | 104 to 217 K by day | No | Star | Bare, with frost only around the poles |
| Moon | Nothing | 96 to 386 K by day | No | Star | One, but for dark holes at the poles |
| Ganymede | Frost of water | 85 to 148 K by day | No | Star | Bare dark ice, and frost beyond 69 degrees. Really beyond 40 |
| Io | Frost of sulfur dioxide | 94 to 126 K by day | No | Star, and below at volcanoes | Two, and distance to a volcano tells more than latitude |
| Mars | Frost of water, and of carbon dioxide beyond 37 degrees. Really beyond 50 | Strong, by day | No | Star | Three. [An atlas](https://phys.org/news/2021-03-pocket-mars-atlas-red-planet.pdf) has thirteen |
| Earth | Water | By day in the tropics, by year elsewhere | Yes | Star | The 30 of Köppen and Geiger, and the sea |
| Titan | Methane | A few degrees, by year | Yes | Star | Dry everywhere. Really wet with lakes toward the poles |
| Venus | Nothing that reaches the ground | Even | Yes | Star | One |
| Jupiter, at 1 bar | Nothing, below the clouds of ammonia | Even | Yes | Both | One |
| Saturn, at 1 bar | Ammonia, inside its clouds | Even | Yes | Both | As above |
| Uranus, at 1 bar | Methane, near its clouds | Even | Yes | Star | As above |
| Neptune, at 1 bar | Methane, near its clouds | Even | Yes | Both | As above |
| WASP-43 b, a hot Jupiter | Clouds, probably of rock, at night | By place: 1,970 K below the star, 930 K on the side of night. Measured, 1,520 and 870 K as means of a side | No | Star | Two: a glowing side, and a dark one under cloud |

All of this but the Earth's classes comes out of one function that knows no body by name ([values and sources](../generated-world.md#standpoints)). "Really" marks where it differs from what is known. For the Moon 95 to 390 K are measured.

### Where it is weak

- **The Earth is no evidence.** Köppen's classes come out unchanged because they are taken over.
- **Giants.** Heat from below tells Neptune from Uranus. Jupiter and Saturn differ only by where 1 bar lies in the clouds. At half a bar both are inside, so that hangs on the level chosen.
- **Ice** is wrong three times. 24 Themis is reported to have it all over, and Ganymede's caps reach further, since particles from outside spread the frost. What brings ice up or carries it around is not among the questions.
- **Titan's poles stay dry,** because wet or dry needs to know where the wind carries what falls. As on the Earth, that takes a climate, and not the values of the body alone.
- **The Moon and Mercury** get the same name. Only the ground may tell them apart to the eye.

### Who did this before

Local climates of other bodies have been classified after Köppen: [Mars by Hargitai](https://planetologia.elte.hu/mcdd/climatemaps.html), by warmth and frost, and [Titan by Olcott 2024](https://earth.yale.edu/sites/default/files/2025-07/Olcott%20-%20Titan%E2%80%99s%20Hydrologic%20Cycle%20Thesis%202024.pdf), in eight regions by warmth, rain and season. A blog on made-up worlds has [one for climates with life](https://worldbuildingpasta.blogspot.com/2025/03/beyond-koppen-geiger-climate.html). Each fits one body, or worlds with plants. A short search found nobody who asks the same questions of all bodies and names a world by the shares, and no other use of "standpoint classification". That proves nothing. *Standpoint theory* in the social sciences is about something else.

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

1. One function without the name of a body gives the classes of all bodies in the table from values alone. **Tried:** nine of twelve agree with what is known. Titan, Ganymede and 24 Themis do not.
2. All 30 classes of Köppen and Geiger come out as in ADR-023 when the substance is water. Exchanging its freezing and boiling points for those of methane changes no line of code.
3. The sun of `planet.scene` is replaced by 5,772 K, 1 solar radius and the distance of the Earth. The picture of the valley changes by at most 3 of 255 on average.
4. The valley gets the radius and the air of Mars. Its horizon from 1.8 m lies at 3.5 km, the sky without dust is black, and no table fails.

## Open questions

- At which pressure does one float on a giant?
- Which values describe dust and haze, which color the sky of Mars and Titan?
- Which colors does the map use beside those of Köppen?

## Alternatives

- **Names from the mean values of the body,** as in the draft before. The Moon was "cold", with 390 K at noon.
- **A list of types in the code,** quick for three planets and wrong for the fourth, or **one of the known systems,** which leave out the ground and what falls on it.
