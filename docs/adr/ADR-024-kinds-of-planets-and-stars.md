# ADR-024: Worlds classified from where one stands, and stars

> Working draft. The four questions exist as code on `explore/standpoint` and nothing draws from them. Ray has one planet, the Earth in size and air, and one sun. Values, calculations and sources are on [a page of figures](../generated-world.md#standpoints).

Status: Draft
Date: 2026-12-23
Deciders: @aaron
Related: [ADR-018](ADR-018-a-planet-of-tiles.md), [ADR-023](ADR-023-layers-of-a-generated-world.md), and on their own branches ADR-019 (places in nested frames), ADR-020 (scopes, and what Ray is) and ADR-021 (liquids)
Reversibility: words and limits are reversible at any time. The list of values is costly to change once scenes state them

## Context

A world made from numbers should be able to be Mars, Titan or something nobody has seen. A list of types in the code would need new code for each, and real bodies fall between types.

No system for kinds of planets is official, and [six compete](../generated-world.md#systems-for-kinds-of-planets). They sort by what a telescope measures, such as mass and distance. A renderer needs to know what it is like to stand there.

For the Earth, Köppen did that. A map of his classes, from warmth and rain, shows at a glance what kind of world it is. His limits are the freezing point of water and the needs of plants, so they end with the Earth. The idea does not.

## Proposed decision

Worlds get a **standpoint classification**, after Köppen. A **standpoint** is a place on a body where someone could stand, or float where there is no ground.

1. **A world is classified from the ground up.** Each standpoint gets a class from four questions. The world is the set of its classes with their shares, and a short name comes last, from the largest ones.
2. **A class speaks of matter alone:** what is solid, liquid or gas here, which of these changes happen and how often, and what holds the place at its warmth. No limit in it may come from life.
3. **Köppen and Geiger's classes are a finer division inside it,** where water falls and can be liquid. There they hold as published. Their limits carry the needs of plants: 10 degrees in the warmest month, 18 in the coldest, and a limit of dryness. Only his two at 0 °C are lines of matter.
4. **The answers are worked out from the values of the body,** in our own generator (ADR-023). Another tool may bring its own, and the engine does not depend on either.
5. **The numbers behind the class also choose the cover of the ground.** So name and picture cannot disagree.
6. **The standpoint classification map** is the sheet of a world: its heights, its classes in their colors, the shares and a legend. It is a diagnostic, drawn by a tool beside Ray, for our worlds and for those from a file.
7. **A star is a temperature, a radius and a distance.**

Points 2 and 3 are the operator's direction of 25 December 2026. Whether something can live at a place is read from its class and is no part of it. Plants are a module that asks, a world without life leaves it out, and other life could bring a division of its own.

### The four questions

| Question | Answers | Limit |
| --- | --- | --- |
| What falls and pools here? | A substance, and *rain to spare*, *short of rain*, *frost* or *bare* | Rain to spare if more falls than could rise. Short of rain if more could rise than falls. Frost if it only goes between solid and gas. The freezing and boiling points at the local pressure decide |
| Which lines does it cross, and on which clock? | None, *freezes and melts*, or *settles and leaves* for frost without a liquid, each *by day*, *by year* or *by place* | The freezing point of each substance, and the warmth at which its vapor settles. Each line has its own clock: crossed within a day, or only between seasons. By place where the star never moves in the sky |
| Does the air even out sun and shade? | *Yes* or *no* | How long the air keeps its warmth, against the length of the day |
| Where does the heat come from? | *Star*, *below* or *both* | Both if neither gives more than three times the other |

The first two are a balance: the rain of a year against what the light could lift, after what the ground radiates away. On the Earth that leaves [.30 of the light taken in](../generated-world.md#standpoints) over land. It is a mean of all land, and perhaps low for a wet forest. Köppen's limit of dryness stays out of it, since it was fitted to plants. It also lies much lower, so the words *dry* and *wet* stay with him. The limit of three is ours, and so is the rule that rain reaches the ground if the air there is at least a third full. What one stands on (rock, ice, a liquid) comes from the ground layer and completes the class.

**Lines replace the sizes of the swing,** which were *even* below 10 degrees and *strong* above 50. Those limits were ours, and nothing in matter changes at them. The swing stays a number beside the class, since a desert with 40 degrees and a rain forest with 15 may both cross no line.

**So the third question belongs to the class again.** It is a cause of the swing: air that keeps its warmth for 32 days, as on Earth, evens out a day, and on Mars it keeps it for .7 of a day. But where nothing can freeze or fall there is no line to cross, and then only the air tells Venus from the Moon. The fourth question adds what the others miss: Io's volcanoes, Neptune, and worlds without a star.

**Tried on the thirteen bodies below:** Venus and the Moon stay apart, and so do Uranus and Neptune, Io's equator and its poles, and the two sides of WASP-43 b. On Mars water settles and leaves by day, near the poles by year, and carbon dioxide by day from 37 degrees and by year from 60. The Moon, 24 Themis and 93 % of Ganymede get the same class, until the ground, ice or rock, completes it. Two results are wrong. Methane would freeze toward Titan's poles every winter, where lakes are seen, and the Earth gets no ice that stays. `standpoint.h` still gives the older words with the sizes of the swing.

**Could the [phase diagrams](https://en.wikipedia.org/wiki/Phase_diagram) alone give the class?** The same bodies were tried with nothing but warmth, pressure and vapor at the ground. Nine agreed with the class that the code gives. Three of them, Io, Mars and WASP-43 b, agree by construction, since the code decides their frost by the same comparison. Titan got no rain, and neither did the tropics of the Earth, but there the trial used the same vapor at every latitude. Then air was lifted from the bottom, with its vapor:

| Body | How full at the bottom | Gets full on the way up | Drops arrive |
| --- | ---: | --- | --- |
| Earth, mean | .71 | At 282 K and .94 bar | Yes |
| Titan | .48 | At 86 K and 1.10 bar | Yes |
| Jupiter, from 1 bar | .15 | At 150 K and .73 bar | No |
| Venus | .00008 | At 327 K and .86 bar | No |

So *what falls* takes two readings: does air that rises get full, and do the drops survive the way down? The rule of a third full answers the second. It is a guess that fits these four, as any limit between .15 and .48 would. Phases say nothing about how much ice is lost in a billion years, which decides what shows on Ganymede and 24 Themis.

### From an icy asteroid to a hot Jupiter

| Body | What falls | Lines crossed, and the swing | Air evens | Heat | Standpoints |
| --- | --- | --- | --- | --- | --- |
| 24 Themis, an icy asteroid | Nothing, but it is made of ice | None. 104 to 217 K by day | No | Star | Bare, with frost only around the poles |
| Moon | Nothing | None. 96 to 386 K by day | No | Star | One, but for dark holes at the poles |
| Ganymede | Frost of water | None. 85 to 148 K by day | No | Star | Bare dark ice, and frost beyond 69 degrees. Really beyond 40 |
| Io | Frost of sulfur dioxide | Sulfur dioxide by day, up to 34 degrees. 94 to 126 K | No | Star, and below at volcanoes | Two, and distance to a volcano tells more than latitude |
| Mars | Frost of water, and of carbon dioxide beyond 37 degrees. Really beyond 50 | Water by day, near the poles by year. Carbon dioxide by day from 37 degrees, and by year from 60. 169 to 279 K at the equator | No | Star | Three. [An atlas](https://phys.org/news/2021-03-pocket-mars-atlas-red-planet.pdf) has thirteen |
| Earth | Water | Water by year, from 28 degrees | Yes | Star | Two on land: rain to spare and frost in winter, and short of rain without frost. Inside them the 30 of Köppen and Geiger. And the sea |
| Titan | Methane | Methane by year, from 39 degrees. Really none | Yes | Star | Short of rain everywhere. Really with lakes toward the poles |
| Venus | Nothing that reaches the ground | None | Yes | Star | One |
| Jupiter, at 1 bar | Nothing, below the clouds of ammonia | None | Yes | Both | One |
| Saturn, at 1 bar | Ammonia, inside its clouds | None | Yes | Both | As above |
| Uranus, at 1 bar | Methane, near its clouds | None | Yes | Star | As above |
| Neptune, at 1 bar | Methane, near its clouds | None | Yes | Both | As above |
| WASP-43 b, a hot Jupiter | Clouds, probably of rock, at night | Rock, by place: 1,970 K below the star, 930 K on the side of night. Measured, 1,520 and 870 K as means of a side | No | Star | Two: a glowing side, and a dark one under cloud |

All of this but the Earth's classes comes out of one function that names no body ([values and sources](../generated-world.md#standpoints)). "Really" marks where it differs from what is known. For the Moon 95 to 390 K are measured.

### Where it is weak

- **The Earth is no evidence.** Köppen's classes come out unchanged because they are taken over.
- **Giants.** Heat from below tells Neptune from Uranus. Jupiter and Saturn differ only by where 1 bar lies in the clouds.
- **The Earth gets no ice that stays,** so Antarctica is missing. Its poles come out with rain that freezes in winter and melts in summer.
- **Ice** is wrong three times on other bodies. 24 Themis is reported to have it all over, and Ganymede's caps reach further, since particles from outside spread the frost. What brings ice up or carries it around is not among the questions.
- **Titan's poles stay short of rain,** because the balance depends on where the wind carries what falls. As on the Earth, that takes a climate, and not the values of the body alone.
- **The Moon and Mercury** get the same name. Only the ground may tell them apart to the eye.

### Who did this before

Local climates of other bodies have been classified after Köppen: [Mars by Hargitai](https://planetologia.elte.hu/mcdd/climatemaps.html), by warmth and frost, and [Titan by Olcott 2024](https://earth.yale.edu/sites/default/files/2025-07/Olcott%20-%20Titan%E2%80%99s%20Hydrologic%20Cycle%20Thesis%202024.pdf), in eight regions by warmth, rain and season. A blog on made-up worlds has [one for climates with life](https://worldbuildingpasta.blogspot.com/2025/03/beyond-koppen-geiger-climate.html). Each fits one body, or worlds with plants. A short search found nobody who asks the same questions of all bodies and names a world by the shares, and no other use of "standpoint classification". That proves nothing.

### The values of a body

A value is on the list only if it changes the picture.

| Value | What changes in the picture |
| --- | --- |
| Radius | Distance of the horizon: 4.8 km on Earth and 1.3 km on Ceres, from 1.8 m up. It also gives the noun: *small world* below 1,000 km, *world*, *giant* without ground |
| Gravity | Height of mountains, how things fall |
| Light from the star, and heat from below | What is solid, liquid or gas, and glow |
| Air: mass above a square meter, mix, dust | Color of the sky, haze, edges of shadows, and how even the warmth is |
| Substances that can fall, and how much of each | Lakes, coasts, frost, clouds |
| Substance and age of the surface | Color, broken pieces, craters |
| Length of a day, tilt, or locked to its star | How the sun moves, seasons, a side of endless night |

**A name** is the noun and every class with at least a fifth of the ground, the largest first. A sea is named apart. The Moon is a *world, bare, with no air to even out its day*. The Earth is a *world with a sea of water, its land with rain to spare and frost in winter, or short of rain without frost*. That comes from the trial with the share of light for land, .30, and the same rain everywhere, so it waits for a climate. Ray's own planet has one but no sea, and only 1 % of it has rain to spare. Köppen's groups may follow as a second line: B has 30 % of the land and D 25.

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

- Where exactly are the borders on Mars? The trial looks at three times of the year, so 37 and 60 degrees are rough.
- At which pressure does one float on a giant?
- Which values describe dust and haze, which color the sky of Mars and Titan?
- Which colors does the map use beside those of Köppen?

## Alternatives

- **Names from the mean values of the body,** as in the draft before. The Moon was "cold", with 390 K at noon.
- **A list of types in the code,** quick for three planets and wrong for the fourth, or **one of the known systems,** which leave out the ground and what falls on it.
