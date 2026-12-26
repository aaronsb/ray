# A star system from one seed

`system` works out a star, its planets, their moons and rings, and its belts from one number, and prints them as data. It is the first module of [tools/graph](../graph/README.md), and a trial of worlds as graphs, apart from Ray: no window, no graphics card, and nothing in Ray uses it.

```sh
cmake -S tools/system -B build-system && cmake --build build-system
./build-system/system 14 --table                       # for people, the deepest gravity well first
./build-system/system 14 | jq -r 'select(.kind=="planet") | [.id, .period.value] | @tsv'
./build-system/system 14 --set "p1.mass=2 jupiter"     # state one value, the rest follows
./build-system/system 14 > a.jsonl; $EDITOR a.jsonl; ./build-system/system - < a.jsonl
./build-system/system 14 --why p1.radius               # where a value comes from
./build-system/system - --table < tools/system/sun.jsonl   # our own system
ctest --test-dir build-system
```

`--keep` marks the output as kept. `--at p4` prints one body, what it goes around, and all below it. `--with climate` adds the climate, and `--with places` where the bodies stand, see below. `--rules` prints the table of all properties, `--all` adds the candidates that found no room and the reason, and `--orbit` sorts the table from the star outward.

## The data

One body stands on each line, as JSON: the star, then each planet from the inside out, each with its ring and moons behind it.

```json
{"id":"p3","kind":"planet","parent":"star","mass":{"value":1.2,"unit":"earth","origin":"drawn"},"radius":{"value":1.05,"unit":"earth","origin":"follows"}}
```

- **Origin** is `stated`, `drawn` or `follows`. What does not exist has `"value":null` and the reason under `none`.
- **A name has one unit** for all bodies, so a file can be sorted. `"mass":"2 jupiter"` is turned into that unit when it is read.
- **Read again,** only what is stated counts, and all else is worked out anew. A bare `"mass":2` is a stated value. A drawn number that was edited but still says `drawn` does not count.
- **A body with an id of its own** joins the others. `"candidates":0` on a star or a planet keeps generated ones away. `"room":"none"` removes a body. A short line stays for it, with its `room` as null, or the seed would bring it back when the file is read again.
- **What else stands beside a stated value,** such as `source`, `error` or `at`, comes out again word for word. The program does not use it.
- **A stated `period`** gives the orbit, if that is not stated too.
- **`null` with `none`** states that there is no such thing. A limit is something else, see below.
- **What is missing** in a line does not apply to such a body. `null` alone means that nobody stated it.
- **A note** stands beside a value where its relation was used outside of the range it holds for.
- **A kept file** has `{"kept":"2026-12-25","generator":4}` as its first line, or `kept` and `generator` beside a title. Its bodies stay as they are, none comes and none goes. A drawn value counts as given and still says `drawn`, and what follows is worked out by the relations of today. So a system that somebody likes survives a new version of the generator, and one value can be stated while the rest stays. [kept-190.jsonl](kept-190.jsonl) is one, written by version 1. [kept-1797.jsonl](kept-1797.jsonl) is another, with a broad ring around `p16` and an ocean on `p4`. [kept-278.jsonl](kept-278.jsonl) has two belts, one between its planets and its giant, and a small world with a moon where water may be liquid.
- **A line with `title` or `sources`** and no `id` is passed on as it came.

## Looking for a kind of body

```sh
./build-system/system --find "class=rock air sea<.2 warmth>270" --seeds 1000 --with climate
./build-system/system --queries tools/system/kinds.txt --most 0 --with climate   # how many of each kind
./build-system/system - --find "water=liquid" < tools/system/sun.jsonl
```

`--find` looks through the seeds from 1 on, or through one system on standard input, and prints a line for each body that meets all conditions, with its seed. Behind them comes a line with the counts. A condition is a name with a word or a number, in the usual unit, or a name alone for some of it. `star.class=G` asks about the star. A word such as `ice` finds `ice and rock` too, unless a body that meets the rest is just that word. Each system works out only what is asked for, and conditions that need the climate come last, so 1,000 systems took .4 and .9 seconds for the first two lines here, on four cores.

[kinds.txt](kinds.txt) gives names to thirteen such queries, from `lava` to `hot-giant`. The generator knows none of them. [How often each comes out](kinds.md), and what holds the rare ones back, stands on a page of its own.

[kinds.jsonl](kinds.jsonl) is a made-up system with one planet of each of these kinds. It states the few values that make each kind, and the rest is worked out. The test holds it against the queries, and takes one stated value away from each planet to see that it is of its kind no more.

## The color of bare ground

`ground-color` holds three shares, of red, green and blue light that ground without plants and snow sends back. How bright it is follows from `albedo`, of which no more than .35 counts, since the rest is cloud.

| Ground | Hue | From |
| --- | --- | --- |
| Rock without air | that of soil from the Moon | sample 62231, .108 at 415 nm and .178 at 753 nm ([Pieters 1999](https://sites.brown.edu/relab/files/2022/02/Pieters_NV99_8025.pdf)), evenly between them |
| Rock with iron under air | rust, that of Mars | its geometric albedo in three bands ([Mallama and others 2017](https://arxiv.org/abs/1609.05048), table 7). It sends back more of the infrared, so visible light gets .68 of `albedo` |
| Ice | gray | |
| Under more than 10 bar, where the light boils a sea away | dark gray, .1, a free choice | the ground of Venus is dark and has no color ([Pieters and others 1986](https://ui.adsabs.harvard.edu/abs/1986Sci...234.1379P/abstract)) |

The rule was fitted to the Moon and to Mars: the hue of both, and the brightness of Mars. So those two prove nothing. It was tested only on Mercury and on four deserts of the Earth. The last columns say how far the rule is off, and what the test allows.

| | Rule | Measured | Hue | Brightness |
| --- | --- | --- | --- | --- |
| Moon | .127 .111 .092 | .155 .136 .113 | taken from it | 18 % darker, 25 allowed |
| Mars | .252 .170 .088 | .250 .170 .088 | taken from it | taken from it |
| Mercury | .101 .089 .074 | .158 .142 .105 (Mallama) | 12 %, 13 allowed | 35 % darker, 40 allowed |
| Earth, mean of four deserts | .308 .208 .108 | .24 .17 .10 | 14 %, 15 allowed | 23 % brighter, 30 allowed |

The Moon and Mercury come out dark because their measured numbers are for light that falls straight on and comes straight back. The deserts are the Sahara, the Gobi, the Atacama and those of Australia, read by eye from figure 17 of [Roccetti and others 2024](https://arxiv.org/abs/2407.18030). They differ by a factor of three among themselves.

The row `iron` holds the core as well, so it says only whether there is any iron to rust, below .01 there is not. How warm the ground is does not count, since most bodies with dense air have no `warmth`. Titan comes out gray, for nothing here knows its haze.

## Real stars and planets

What is known about a real system is stated, and the generator draws the rest. Such a file needs a `seed` of its own on the line of the star, for example made from its name. Without one it is seed 1, and all such stars get the same dice. Three things that observers bring along have rows of their own. A plain seed does not show them.

- **`least-mass`** is what the pull on a star gives: the mass times the sine of the angle between the axis of the path and our line of sight. The star has one such angle, **`view`**, for all its planets: 90 degrees is edge-on. The mass follows from both.
- **`view` is drawn once,** with its cosine spread evenly, as for paths that lie any way in space. The smallest angles are left out if a planet would weigh more than 13 Jupiters or two neighbors would not stay apart. Two that are close at any angle, as in a resonance, weigh at most twice the least, which is a guess. `--why star.view` names the reason. If a planet has a `view` of its own, a true mass beside the least one, or `"transits":"yes"`, no dice are rolled, and its angle counts for the others too.
- **`found-pull` and `found-period`** on the star say how well somebody looked: down to which pull, in m/s, and up to which period, in days, the list of its planets is complete. A drawn planet that such a list would hold gives way, and `--all` shows it with that reason. No other planet moves up or changes. Without both nothing gives way. The pull is that of one planet alone: whether a real list would have seen it beside louder ones is not asked.

- **`least` and `most`** beside `"value":null` are limits, for a value that nobody measured. It is drawn once, from the part of its odds that lies within them, and still says `drawn`. The limits stay beside it. If the odds never reach them, a note says so. A value that follows from others does not bend to a limit: a conflict is named.

## Where the bodies stand

No data say which way an orbit lies, nor where on it a body is. `--with places` prints what [places.h](places.h) makes up for that from the name of the body, the same each time, for whoever draws the system. Each planet and moon gets four lists of `x`, `y` and `z`, all along the same axes: `y` is up from the plane of reference, and the three are right-handed.

| Property | What it holds |
| --- | --- |
| `to-nearest` | the way from what the body goes around to the nearest point of its orbit, of length 1 |
| `ahead` | the way it goes there, of length 1 and at a right angle to `to-nearest` |
| `place` | where it stands now, in au from the middle of what it goes around |
| `axis` | the axis around which it turns, of length 1, toward its north |

The whole orbit follows from the first two, in the length of `orbit`: `to-nearest` · (cos t − e) + `ahead` · √(1 − e²) · sin t, for t from 0 to 360 degrees, where e is the `eccentricity`, at most .99.

```json
"place":{"value":[-0.939098,-0.0360216,0.123926],"unit":"au","note":"made up from the name, since no data say it","origin":"follows"}
```

Each of them has the `note` that it is made up. The size, the shape and the lean of the orbit and the tilt are those of the data, so a place moves when somebody states another one of them. A star has none of the four: it stands in the middle, upright. Numbers have six digits.

## Sea, volcanoes and climate

- **`sea`** is the share of the ground under a sea. It follows from the water that a body got, which is the row `ice`, and from the relief of its ground. The relief is chosen so that the water of the Earth covers .71 of it.
- **`volcanoes`** is the gas that comes out of the ground, 1 for the Earth. It fades with age, and faster in small bodies, with a drawn factor of 2 up or down. The heat of tides is not in it, so Io gets too little.
- **`--with climate`** works out warmth, snow and cloud by [tools/climate](../climate/README.md): `warmth`, `latitudes`, `snow-line`, `white`, `cloud`, `freezes`, `settled` and what the air came to be. It takes 1 to 60 ms for a body. `--why p3.warmth` works without it.
- **`water` follows the climate** with this option, where there is one: what thaws at some time of the year may be liquid. Without it the word goes by the light alone, as air and sea do in any case. `--why` says which of them decided.
- **`albedo` and `balance` stay the guess** without a climate, since air and water are worked out from them first. The light that the climate sends back is `climate-albedo`.
- **Where one side always faces the star** nothing goes by latitude, so `latitudes` and `snow-line` are empty and say why. `from-noon` has the warmth for each 10 degrees from the point under the star, and `thawed` the share of the ground above freezing. Under thin air neither `thawed` nor `white` is known.
- **Most bodies with air get no climate yet,** and the reason stands under `none`. Of 4,963 bodies with air in 2,000 systems 256 have one. Of the 632 that always face their star and get light for liquid water, 134 have one, 196 have more than 2 bar, 133 have no sea, 96 have too much carbon dioxide for the model, 56 would lose carbon dioxide to the far side, and 17 have less than .01 bar.

## Rings

A ring is countless pieces, from dust to blocks of ice, kept as one entry. No dice say whether a planet has one:

- **Where:** close to a planet its tides pull a loose heap apart, so no moon can form there (Roche). That limit is the outer edge, and it follows from the density of the planet and of the matter.
- **Who:** a ring is worn away within some hundred million years, so moons have to feed it. A planet with a hull of hydrogen and at least one moon has a ring. Others have none: the blow that made their one moon left nothing near.
- **From what:** the ring is made of what its innermost moon is made of. The more moons, the heavier it is.
- **Drawn** are the inner edge, the mass and the largest pieces, all free choices. `lets-through` and `smallest` follow. Most rings are so thin that hardly anything shows: 73 % let 99 % of the light through.

| Outer edge | Worked out | Seen |
| --- | ---: | ---: |
| Jupiter | 129,900 km | 128,940, main ring |
| Saturn | 119,300 km | 136,780, ring A |
| Uranus | 58,700 km | 51,149, Epsilon |
| Neptune | 58,400 km | 62,933, Adams |

No number was tuned to these four, but they were known when the rule was chosen. The seen edges are from the NASA fact sheets, for [Jupiter](https://nssdc.gsfc.nasa.gov/planetary/factsheet/jupringfact.html), [Saturn](https://nssdc.gsfc.nasa.gov/planetary/factsheet/satringfact.html), [Uranus](https://nssdc.gsfc.nasa.gov/planetary/factsheet/uranringfact.html) and [Neptune](https://nssdc.gsfc.nasa.gov/planetary/factsheet/nepringfact.html). The thin outer rings of dust, such as Saturn's E ring, are left out. So are bands within a ring.

## Belts

A belt is countless bodies that never grew into a planet, kept as one entry with the star as its parent. A star has at most two, `b1` beyond its last planet and `b2` between two planets. `--all` says why one is missing.

- **Edges:** a planet sweeps 1.3 (its mass / the star's)^(2/7) of its orbit clean ([Wisdom 1980](https://ui.adsabs.harvard.edu/abs/1980AJ.....85.1122W)). One as heavy as Neptune sweeps up to where bodies go round twice for one of its turns, and outward to where they go round twice for three. Beyond the last planet a belt ends with the disk.
- **Which gap:** the widest beside a giant, since the giant keeps bodies from growing together. Where no giant explains it, a gap has to have room for a whole planet that is missing. Its outer edge has to be 10 times as far as its inner one, **a free choice**, made so that a fifth to a quarter of all systems have an inner belt.
- **How broad:** the outer edge is at most 4 times as far as the inner one, a free choice. Further in the bodies meet so much more often that they are gone.
- **Mass:** the solids that no planet took there (`leftover`), times the share that is still there (`survives`). That share is drawn, from .00003 to .003, and is **a free choice**.
- **Wearing down:** bodies in a belt grind each other to dust, and that sets a limit that falls with age ([Wyatt and others 2007](https://arxiv.org/abs/astro-ph/0610102), equation 19). How much the bodies withstand, 10,000 J/kg, is a free choice. A belt under a millionth of an Earth is not listed.
- **Matter:** `ice` as for planets, by the frost line at the middle of the belt.
- **Paths:** `eccentricity` is the mean of its bodies, drawn from .03 to .15, a free choice. `inclination` is half of it, in radians.
- **Bodies:** the number above a size falls with the square of the size, so the `largest` one has half of the mass. `bodies` counts those above 1 km.

Our own system has both belts [as stated values](sun.jsonl) with their sources. This is what the rule gives for them:

| | Worked out | Seen |
| --- | ---: | --- |
| Main belt, edges | 1.69 to 3.28 au | 2.06 to 3.27 |
| Main belt, bodies above 1 km, from its mass | 1.0 million | 1.2 million, give or take 0.5 ([Tedesco and Desert 2002](https://www.esa.int/Our_Activities/Space_Science/New_study_reveals_twice_as_many_asteroids_as_previously_believed)) |
| Kuiper belt, edges, with 59 au for the disk | 39.5 to 59 au | 40 to 47, the main part ([Petit and others 2011](https://arxiv.org/abs/1108.4836)) |
| Kuiper belt, solids left | none | |

- **The Kuiper belt comes out empty.** Uranus and Neptune are taken to have grown where they are, and there they use up all solids out to the edge of the disk. They probably grew closer in and moved out later, and the generator knows no planets that move.
- **The main belt** keeps .00004 of what was there, near the lower end of what is drawn.
- **Far out there are too few small bodies:** the masses come from [Pitjeva and Pitjev 2018](https://arxiv.org/abs/1811.05191), and with that of the Kuiper belt the square gives some 2,000 bodies above 100 km, where [about 130,000](https://arxiv.org/abs/1108.4836) are estimated (Hahn and Malhotra 2005).

**Not here yet:** comets, and a cloud of them far outside, like the Oort cloud around the Sun.

## How it works

- [stars.cpp](stars.cpp) says what a star system brings along: its kinds, units and columns, and what may contradict itself. [tools/graph](../graph/README.md) does the rest and knows no star.
- [rules.cpp](rules.cpp) holds one table. A row is a property: name, unit, which bodies have it, the odds or relation with its source, and the formula. No property has code elsewhere.
- A formula asks for what it needs. Nobody writes down an order, and a circle is an error.
- Dice are a function of the seed of the body and the name of the property, so a new property moves no old value.
- From a star to planets and from a planet to moons it is one step (`roomFor` in rules.cpp) with two tables: the matter that is offered, how it lies around the body, which sorts of things fit and with what odds, and how much room they need.
- The heaviest candidate is settled first. A lighter one needs room beside it and enough matter left within its reach, or the answer is none. Matter lies in rings, so a heavy planet empties its surroundings and not the far side. Nothing is rolled twice. A body whose weight or path is stated goes before all others.
- Values are rounded to six digits when they are settled, and what follows reads the rounded ones. So the file holds all there is to know.

[form.cpp](../graph/form.cpp) is the only file that knows how the data is written and read.

## What it leaves out

- Weather, plates and life.
- Air has a pressure and three gases: carbon dioxide, methane, and nitrogen for all the rest.
- Double stars, stars past their main life, and stars that brighten with age.
- Moons that were caught, and resonances between them.
- Free choices, not known odds: the number of candidates, masses below 30 Earths, how matter lies in the disk and how much there is, its inner edge, the pressure and mix of the air, the first day, what a body sends back of the light, the shares of ice, the relief of the ground, and all about volcanoes.
- The radius of a planet with a hull of hydrogen may be off by a tenth, and the time until one side faces the star by a factor of ten.

## Against what is seen

The test prints these for 10,000 stars.

| | Here | Seen |
| --- | ---: | --- |
| Stars of class M, K, G, F, A, in 100 | 83, 12, 3.3, 1.9, .5 | 76, 12, 7.6, 3.0, .6, main sequence nearby ([LeDrew 2001](https://articles.adsabs.harvard.edu/pdf/2001JRASC..95...32L)) |
| Planets of 1 to 4 Earth radii within 200 days, for each red dwarf | 1.0 | 2.5 ([Dressing and Charbonneau 2015](https://arxiv.org/abs/1501.01623)) |

So there are too few stars like the Sun by half, and too few planets close to red dwarfs by more than half.
