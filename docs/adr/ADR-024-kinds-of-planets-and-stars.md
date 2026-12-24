# ADR-024: Kinds of planets and stars, as names worked out from values

> Working draft from research, and all of it is later work. Ray has one planet, the Earth in size and air, and one sun. No GPU was used. Values and sources are on [a page of figures](../generated-world.md#planets-and-moons).

Status: Draft
Date: 2026-12-23
Deciders: @aaron
Related: [ADR-018](ADR-018-a-planet-of-tiles.md), [ADR-023](ADR-023-layers-of-a-generated-world.md), and on their own branches ADR-019 (places in nested frames) and ADR-021 (liquids)
Reversibility: names are reversible at any time. The list of values is costly to change once scenes state them

## Context

A world made from numbers should be able to be Mars, Titan or something nobody has seen. A list of types in the code would need new code for each, and real bodies fall between types. The other way is to describe a body by a few values, let the layers of ADR-023 read them, and work out a name last.

No system for kinds of planets is official. The International Astronomical Union defines what a planet and a dwarf planet is (2006, its text could not be opened for this draft), and that is about orbits. [Six others](../generated-world.md#systems-for-kinds-of-planets) compete.

They sort by what a telescope or a catalog knows. A renderer needs other things: what the ground is made of and how old it is, which liquid lies on it, and how the body turns. So none of them is taken as our system. The codes of Russell (2013) for rock, ice and gas and the classes of Sudarsky (2000) for the clouds of giants are good further labels.

## Proposed decision

Planets and stars belong to [our own generator](ADR-023-layers-of-a-generated-world.md#what-the-engine-sees) and not to the engine. The generator turns a star into a light with direction, color and size, and air into something that fills space.

1. **Values first.** A scene or a seed gives the values of a body. No code asks for its kind.
2. **A value is on the list only if it changes the picture.** The core, a magnetic field and the shape of the orbit are left out.
3. **A name is worked out from the values** and used for display and search alone.
4. **Limits lie where something changes to the eye,** such as a liquid that freezes or a sky that turns black.
5. **A star is a temperature, a radius and a distance.** Its class in the system of Morgan and Keenan is a label.

### The values of a body

| Value | Who reads it | What changes in the picture | Words, and where they change |
| --- | --- | --- | --- |
| Radius | Height, frames, air | Distance of the horizon: 4.8 km on Earth and 1.3 km on Ceres, from 1.8 m up | *body* if it is not round, *small world* below 1,000 km, *world*, *giant* if it has no ground |
| Gravity | Height, physics, air | Height of mountains, how things fall | None |
| Mean warmth of the surface | Climate, bare ground, water | What is solid, liquid or gas, and glow | *frigid* below 63 K, where nitrogen freezes. *Cold* below 273 K. *Mild* below 373 K. *Hot* below about 800 K. *Glowing* above, where rock gives light |
| Air: mass above a square meter, mix, dust | Air | Color of the sky, haze, edges of shadows | *airless* below 100 kg, *thin* below 3,000, *open* below 30,000, then *deep*. The Earth has 10,300 |
| Liquid: which, and how much | Water, ADR-021 | Lakes, coasts, reflections | The substance, and *lakes*, *ocean* or *global ocean* |
| Stuff of the surface | Bare ground | Color, broken pieces | *rock*, *ice*, or a name such as sulfur |
| Age of the surface | Height, bare ground | Craters, sharp or round shapes | *fresh* with hardly a crater, *worn* with some, *old* with crater beside crater |
| Length of a day, tilt, or turned to its star for good | Climate, light | How the sun moves, seasons, a side of endless night | *locked* if it is |

The limits are ours. Melting points are from the NIST tables, and the others are guesses that pictures have to confirm.

Stuff and age are fields over the body, and the name takes the largest share.

**How we use "ocean".** A liquid with one level for the whole body, open to the sky, is an ocean, and a *global ocean* if no land stands above it. Research counts any body with a liquid ocean today as an [ocean world](https://ntrs.nasa.gov/citations/20190000935), also one below ice, so that Earth, Europa and Titan are all ocean worlds. We say *buried ocean* for one below ice, and it is no part of a name, because nobody sees it.

### Do real bodies get sensible names?

| Body | Name worked out from its values |
| --- | --- |
| Mercury | Hot airless world of old rock |
| Venus | Hot deep-air world of worn rock |
| Earth | Mild open-air world of worn rock with an ocean of water |
| Moon | Cold airless world of old rock |
| Mars | Cold thin-air world of old rock |
| Ceres | Cold airless small world of rock and ice, worn |
| Jupiter, Saturn | Cold giant of gas |
| Uranus, Neptune | Cold giant of ice |
| Io | Cold airless world of fresh rock |
| Europa | Cold airless world of fresh ice |
| Titan | Cold deep-air world of worn ice with lakes of methane |
| Pluto | Frigid airless world of ice, fresh and old |

They tell the bodies apart but for the pairs of giants. Some strain it:

- **Pluto** has plains without a crater beside old land full of them.
- **Io** is cold, with lava on it. Heat from inside is a value of its own, which only shows where it breaks out.
- **The Moon** has a mean of 253 K, and its ground goes from 95 to 390 K in a day. Without air the swing matters more than the mean.
- **Ceres** and Pluto are dwarf planets to the IAU. Our words say nothing about that and avoid *dwarf*.

### What breaks in Ray

| Today | Breaks for |
| --- | --- |
| The radius of the Earth stands in `planet.h`, `air_tables.h`, `air.glsl` and `live_land.cpp`, the last three on the side of the engine | All other bodies |
| The air has the mix of the Earth, thins out over 8 km and ends at 100 km | Mars, Titan, Venus. Without air the tables divide by next to nothing |
| Each place has ground | Giants |
| Land is hidden below the horizon with room for mountains of 9 km | Small bodies, and Mars |
| The sun stands still, and is given as it looks from the ground at the start | Any day, any other star |
| Warmth follows latitude (planned in ADR-023) | A world turned to its star for good, where it follows the angle from the noon point |

A locked world with a global ocean, which nobody has seen, needs most of these at once: a sun that never moves, a ring of dusk around it, and no land.

## Stars

The classes of Morgan and Keenan are used everywhere: letters O B A F G K M, with L, T and Y added for cooler objects, a digit, and a class of luminosity such as V ([review by Maíz Apellániz and others 2024](https://arxiv.org/abs/2410.07301)). White dwarfs have letters of their own. Three points are often told loosely, and matter here:

- **The letters stand for lines in the spectrum,** which follow the temperature. Color names are habits. By their spectra there are no yellow stars, and red dwarfs look orange ([Harre and Heller 2021](https://arxiv.org/abs/2101.06254)).
- **Brown dwarfs are not on the main sequence,** since their cores [do not burn hydrogen](https://science.nasa.gov/mission/webb/science-overview/science-explainers/what-makes-brown-dwarfs-unique).
- **Most white dwarfs are what is left** when a star like the Sun [blows off its outer layers](https://imagine.gsfc.nasa.gov/science/objects/dwarfs2.html) without an explosion.

### What Ray needs from a star

With temperature `T`, radius `R` and distance `d`:

- **Size in the sky:** the angle `asin(R / d)`. The Sun has .266 degrees, and our scenes say .27. At the same warmth of the planet, a cooler star is closer and looks larger, by `(5772 / T)^2`. An M5 star has .95 degrees, so soft edges of shadows are 3.6 times as wide.
- **Energy:** `5.67e-8 T^4 (R / d)^2` watts on a square meter, 1,361 for the Earth.
- **Color:** from the spectrum above the air, and then the air takes its part. The sun of `planet.scene` is given at the ground, as 1, .83, .58 at 31 degrees. Dividing by our own air gives 1, .93, .84 above it. A body of 5,772 K gives 1, .88, .82. So the present sun is about right, and nearly white.

### Is a black body good enough?

For color nearly, and for brightness not ([table](../generated-world.md#stars)). At 2,700 K a black body has the linear color 1, .42, .10, and a computed spectrum 1, .50, .14. At 5,200 K the two look alike.

Molecules in cool stars swallow much of the visible light. Day on a planet of an M5 star would be 16 times dimmer than on Earth at the same warmth, and a black body makes it four times too bright. So Ray should take color and brightness from a small table by temperature. A whole spectrum would only pay for prisms and gems.

### Two stars

Their light adds. Each has a direction, a color and a size, so a thing throws two shadows. Where one star is hidden, the shadow has the color of the other. For Ray the second star costs what the first does: 134 MB for the map of tree shadows, maps for hills and clouds, a memory of rays, and time on the threads. A second star that adds less than about 2 % of the light can go without shadows, which is a guess.

### What looks white

An eye takes the light around it as white. A common model, [CIECAM02](https://colour.readthedocs.io/en/v0.3.14/_modules/colour/appearance/ciecam02.html), puts that at 94 % for a surface of 100 candela on a square meter and at 100 % for 1,000, and daylight is brighter. Snow in the light of an M5 star, which is about that of a halogen lamp, would therefore look white after a while and not orange. Ray already adapts to brightness (`adaptEye`). The white should follow in the same way, toward the sum of all light, with a switch for a camera that keeps the white of the Sun, as from space.

## First trial

Limits set beforehand:

1. The values of the 14 bodies on the page of figures give the names above, from one function that contains no name of a body.
2. The sun of `planet.scene` is replaced by 5,772 K, 1 solar radius and the distance of the Earth. The picture of the valley changes by at most 3 of 255 on average.
3. The valley gets the radius and the air of Mars. Its horizon from 1.8 m lies at 3.5 km, the sky without dust is black, and no table fails.

## Open questions

- Dust and haze color the sky of Mars and Titan more than their gas does. Which values describe them?
- How does the age of a surface become craters?
- Is the white of the eye wanted by default, when it hides that a star is orange?

## Alternatives

- **A list of types in the code.** Quick for three planets, and wrong for the fourth.
- **Take over one of the known systems.** They leave out ground, liquid and age.
