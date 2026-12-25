# Figures for generated worlds

Tables behind [ADR-023](adr/ADR-023-layers-of-a-generated-world.md) on layers and [ADR-024](adr/ADR-024-kinds-of-planets-and-stars.md) on planets and stars. Both are drafts. Nothing here is built but the climate, as a first placeholder on `explore/climate` that nothing reads yet. All pages were read on 23 December 2026 unless a line says otherwise.

## Names

Established names are used as labels wherever they exist. Ray works with the values, and a name is worked out from them or stands for them in a scene.

| Field | System | Source | Where Ray would use it |
| --- | --- | --- | --- |
| Climate | Köppen-Geiger, 5 main classes and 30 kinds | [Peel and others 2007](https://hess.copernicus.org/articles/11/1633/2007/hess-11-1633-2007.pdf), table 1 | A label on a place, shorthand in a spec, a check |
| Sizes of broken rock | Udden-Wentworth | [Chart of the USGS after Wentworth 1922](https://pubs.usgs.gov/of/2006/1195/htmldocs/images/chart.pdf) | Names of size classes |
| Soils | World Reference Base (WRB), 32 groups | [Fourth edition, 2022](https://www.isric.org/sites/default/files/WRB_fourth_edition_2022-12-18.pdf) | Names of soils in layer 5 |
| Asteroids | Bus-DeMeo, 24 classes by spectrum | [DeMeo and others 2009](https://ui.adsabs.harvard.edu/abs/2009PDSS..114.....D/abstract), read as an abstract | Color of the substance of an asteroid |
| Features on other bodies | Descriptor terms of the IAU | [Gazetteer of Planetary Nomenclature](https://planetarynames.wr.usgs.gov/DescriptorTerms) | Names of places: mons, vallis, chaos, linea |
| Clouds | Ten genera of the WMO | [International Cloud Atlas](https://cloudatlas.wmo.int/en/cloud-classification-summary.html) | Names of the cloud models |
| Plants | Two Latin names | [International Code of Nomenclature](https://www.iapt-taxon.org/nomen/main.php), not read in full | Names of kinds, beside the common name |
| Stars | Morgan-Keenan | [Review by Maíz Apellániz and others 2024](https://arxiv.org/abs/2410.07301) | A label on a star |
| Kinds of planets | None that is official | [Systems below](#systems-for-kinds-of-planets) | Our standpoint classification, see ADR-024 |

For soils, the taxonomy of the US Department of Agriculture with its 12 orders is as well established. WRB is proposed because it is international and one open document. The two do not translate one to one. Asteroid classes are made from spectra and not from what an asteroid consists of, so they give a color and not a substance. No system was looked for in kinds of rock, forest litter or streets.

### Sizes by Udden and Wentworth

| Name | From | To |
| --- | ---: | ---: |
| Boulder | 256 mm | |
| Cobble | 64 mm | 256 mm |
| Pebble | 4 mm | 64 mm |
| Granule | 2 mm | 4 mm |
| Sand | 1/16 mm | 2 mm |
| Silt | 1/256 mm | 1/16 mm |
| Clay | | 1/256 mm |

Each limit is a power of two, as are the steps in which Ray draws pieces. Blocks of 100 m have no name of their own in this chart.

### The main classes of Köppen and Geiger

After Peel and others 2007. Warmth in degrees Celsius for the warmest and coldest month, rain in mm a year.

| Class | Rule | Share of land |
| --- | --- | ---: |
| B, arid | Rain below 10 times a limit. It comes before the other classes, since every dry place would also be one of them | 30.2 % |
| D, cold | Warmest month above 10, coldest at 0 or below | 24.6 % |
| A, tropical | Coldest month 18 or more | 19.0 % |
| C, temperate | Warmest month above 10, coldest between 0 and 18 | 13.4 % |
| E, polar | Warmest month below 10 | 12.8 % |

The limit for B is twice the mean warmth, plus 28 if 70 % of the rain falls in summer, plus 0 if 70 % falls in winter, and plus 14 otherwise. Below half of it a place is desert (BW), above that steppe (BS).

The classes need single months. The four numbers of the field give them if warmth follows a wave over the year. The driest month, which some of the 30 kinds ask for, is then only a guess.

**Two stations as an example.** [Konza Prairie](https://lter.konza.ksu.edu/about/site-description.html) in Kansas has 835 mm a year, about three quarters of it in the growing season, -3 degrees in January and 27 in July. With a mean of 12.8 degrees (AmeriFlux, seen in a search result) the limit is 536 mm. It is wetter than that, so its class is Dfa: cold winter, no dry season, hot summer. The [station in northern Colorado](https://www.ars.usda.gov/ARSUserFiles/np211/Cheyenne%20CPER%20LTAR%20Proposal.pdf) has 340 mm and a mean of 8.6 degrees, with most rain in summer. Its limit is 452 mm and half of it 226, so its class is BSk, a cold steppe. The seasons without a dry month were assumed.

## Climate

Layer 3 of ADR-023. The rules of the classes and two stations worked out are [above](#the-main-classes-of-köppen-and-geiger).

The field holds four numbers: the mean warmth of a year, its swing between summer and winter, the rain of a year, and the share of it that falls in the warmer half. These are what the classes of Köppen and Geiger are made from, so a class is a name worked out from the field. A spec may ask for a range of the numbers, or name a class as shorthand.

A first version is on `explore/climate`, in `climate.h` with a test, and nothing that draws reads it. The table at the end of this section says where each number comes from.

**Kinds are drawn at random, weighted by how well they fit,** as trees are today in `likes`. One more choice is needed, which is no plant at all. Today some tree is always chosen, also on an ice cap.

**Two grasses test the spec.** They must differ by data only:

```lisp
(thing big-bluestem (group grass)
  (needs (warmth 12.8 4) (rain 835 200) (summer-rain 0.75 0.2) (fire 0.5)))
(thing blue-grama (group grass)
  (needs (warmth 8.6 5) (rain 340 120) (summer-rain 0.75 0.2)))
```

The middle values are those of a [prairie in Kansas](https://lter.konza.ksu.edu/about/site-description.html), class Dfa, and of the [plains of northern Colorado](https://www.ars.usda.gov/ARSUserFiles/np211/Cheyenne%20CPER%20LTAR%20Proposal.pdf), class BSk. The spreads are guesses. The first place also shows the limit of climate: its rain would be enough for woodland, and drought, fire and grazing keep it grass. So how often a place burns has to be a field too, or forest wins wherever tallgrass could grow. How grass is drawn is not part of this record.

**The check against the Earth failed.** The same code got the real heights and coasts of the Earth, a quarter of a degree wide. The limit, set before, was 8 points for each group.

| Share of the land, % | Tropical | Arid | Temperate | Cold | Polar |
| --- | ---: | ---: | ---: | ---: | ---: |
| [Peel and others 2007](https://hess.copernicus.org/articles/11/1633/2007/hess-11-1633-2007.pdf) | 19.0 | 30.2 | 13.4 | 24.6 | 12.8 |
| Our code | 5.8 | 39.9 | 8.9 | 24.3 | 21.2 |
| Off by | -13.2 | +9.7 | -4.5 | -.3 | +8.4 |
| A balance of energy and vapor, kept outside of the repository | 14.0 | 32.8 | 11.5 | 17.1 | 24.6 |
| Off by | -5.0 | +2.6 | -1.9 | -7.5 | +11.8 |

- **Place by place** the group agrees with the [measured map of Beck and others 2018](https://doi.org/10.1038/sdata.2018.214) on 57 % of the land.
- **Deserts** lie at the right latitudes, 71 % of them between 15 and 35 degrees and 73 % on the measured map. There are half as many, 10 % of the land and not 19. The latitudes prove little, because rain by latitude is itself measured on the Earth.
- **Too dry near the equator,** because rain fades inland everywhere. The study that gives the distance, 600 km, found it on land without forest, and no fading at all in the basins of the Amazon, the Congo and the Yenisei. If the air stays as wet inland as at sea, 15 % is tropical, but then only 9 % is arid.
- **Too cold in the north,** because the curve of warmth leaves out sea currents. London gets 2 degrees and Moscow -1. High plateaus get too cold as well.
- **No number was changed to fit.** The formulas are a placeholder, and a climate from a better model comes in as a field.

**The balance is an example of such a model.** On a grid of one degree it works out what the sun gives, what glows away, and how wind and storms carry warmth and vapor, mostly with published numbers. It hands its result over as a file. It fails too, by the polar group alone: northern summers come out too cool, which the [authors of the warmth part](https://doi.org/10.5194/gmd-14-2843-2021) also report of theirs. It agrees on the group for 60 % of the land. Central North America, eastern China and southern Brazil are wrongly dry, and parts of the Andes, of East Africa and of the Himalaya get 8 to 18 m of rain a year, which is too much. One number was chosen after seeing results: the sea stores heat like a layer of 70 m, as in one published model, and not of 96 m, as in another. With 96 m the cold group fails as well, by 11.3 points.

**Our own planet,** which has no sea, comes out 55 % arid and 42 % cold, with hardly any tropical or polar land. This rests on one assumption: that air far from any sea is 40 % as wet as air above one. The valley of the start lies on the border between cold desert and cold steppe, with 150 mm a year, while a forest stands there today.

**The forest does not ask the climate.** It covers about the same share of the ground whether much rain falls or little. At 4,000 places of equal area, seed 1, 25 December 2026, each with the cover of its tile of about 128 m:

| Places | Share | Forest | Rain, mm a year |
| --- | ---: | ---: | ---: |
| All | 100 % | 65 % | 383 |
| Group B of Köppen, arid | 55 % | 65 % | 363 |
| Group D, cold | 42 % | 67 % | 386 |
| Rain below a twentieth of what the light could lift | 1 % | 80 % | 17 |
| More rain than the light could lift | 1.3 % | 40 % | 1,055 |
| Above 1,350 m | 9 % | 6 % | 456 |

Only height tells. The places with the most rain have less forest because more than half of them lie above 1,350 m. By the limit of [the UN for drylands](https://fao.org/dryland-forestry/background/what-are-drylands/en), rain below .65 of what could evaporate, 92 % of this planet is dryland, against 41 % of the land on Earth. So plants that ask would probably take much of today's forest away, the valley of the start included, until the planet has a sea.

**Bodies without plants or air.** The first two numbers exist everywhere, although without air the swing from day to night counts for more than that of the year. Rain becomes whatever falls there: methane on Titan, and nothing on the Moon. Climate then acts on the substance of the body at two points. Warmth and pressure decide which substance is solid, liquid or gas, so ice is a rock on Europa and a passing cover on Earth. And they say what breaks rock and rounds it: water and frost where there is air and something that flows, impacts and age where there is not. The classes of Köppen follow the plants of the Earth and name nothing there. ADR-024 extends his idea to such bodies by four questions.

| Number | What the first version takes |
| --- | --- |
| Mean warmth | A curve over latitude that fits the Earth, `15 - 28 P2(sin latitude)` in degrees Celsius with the second Legendre polynomial ([North and others 1981](https://eisenman.ucsd.edu/courses/2024-sioc224/files/north-1981.pdf)). It loses 6.5 degrees for each kilometer of height, as in the standard atmosphere |
| Its swing | The measure of Conrad 1946 for how far a place is from the sea, turned around. How much land the wind has crossed gives that measure |
| Rain | Means by latitude over the sea, 1991 to 2020, from the [Global Precipitation Climatology Project](https://psl.noaa.gov/data/gridded/data.gpcp.html). Inland it falls to a third within 600 km ([Makarieva and Gorshkov 2007](https://hess.copernicus.org/articles/11/1013/2007/), table 1), down to the 40 % that rises from land ([van der Ent and others 2010](https://doi.org/10.1029/2010WR009127)) |
| Season of rain | The same means, for sea and for land |
| Mountains | Air that rises drops vapor, and behind the range it is dry |
| Wind | The jet and trade winds of `weather.cpp`, now one function for both |

Water, the length of the day and the substance that falls are inputs. One call takes about 95 microseconds, and a height with cells of 2 m about 130.

## A sea

`explore/sea` can put a share of the planet under water. One level for the whole ball follows from the share. Heights stay as they are. Seed 1, 23 December 2026, by our rule for the climate and by the balance above:

| Under water | Level | The start of the scenes lies | Tropical | Arid | Temperate | Cold | Polar |
| ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Nothing | | on land | 0.3 | 55.6 | 2.0 | 42.0 | .1 |
| 30 % | 229 m | 62 m deep | 8.3 | 37.2 | 11.7 | 33.8 | 8.9 |
| 60 % | 569 m | 402 m deep | 14.4 | 21.2 | 17.8 | 24.8 | 21.8 |
| 71 % | 710 m | 543 m deep | 16.3 | 16.8 | 22.0 | 11.9 | 33.0 |
| 60 %, by the balance | 569 m | 402 m deep | 22.2 | 9.4 | 26.4 | 12.6 | 29.4 |

- **The planet stops being mostly arid,** by both sources. Polar land grows, since more of what stays dry lies near the poles, and the sea takes away the hot summers that keep it from being polar.
- **The start stays dry.** The nearest land is 1 to 3 km away, on the sides of its own valley, and is cold desert or cold steppe with 139 to 280 mm of rain by our rule. A range to the west takes most of it.
- **On the map** 62 to 63 % of the ball are sea at a share of 60 %, because cells of 4 km miss small summits.

**Today's land has no ocean basins, only plains to flood.** The heights of the Earth have two peaks, one for continents and one for the floor of the oceans. Ours have one, between 100 and 300 m, and nothing below 6 m.

| | Earth | Ours, 60 % | Ours, 71 % |
| --- | ---: | ---: | ---: |
| Mean depth of the sea | 3,700 m | 280 m | 370 m |
| Share of it less than 200 m deep | 8 % | 29 % | 20 % |
| Share of it more than 1,000 m deep | 88 % | 0 | 0 |
| Mean depth 200 to 400 km from land | 3,000 m | 370 m | 470 m |
| Share of the sea that is one body of water | 100 % | 79 % | 95 % |

The coasts are the edges of drowned valleys, and at 60 % about a fifth of the water stands in hollows without a way to the sea. The numbers for the Earth are from a map with cells of a quarter of a degree.

### Landforms from plates

`explore/landforms` has a second source of heights beside today's land. It works out what moving plates leave behind, and nothing moves. A planet reads four numbers for a place from a source: height, how mountainous, how worn, and how much fine detail. A formula, a file or another program can answer. With the map of the Earth as a source, the planet shows the continents of the Earth, and its groups of climates differ from those of the map by at most 2.4 points.

| | Earth | Plates, seeds 1 to 3 |
| --- | ---: | ---: |
| Middle height of the ocean floor | -4,070 m | -4,630 to -5,160 m |
| Middle height of the land | 440 m | 400 to 440 m |
| Share of the surface between -2,000 and -300 m | 5.7 % | 1.2 to 1.7 % |
| Share of the land above 2,000 m | 10.8 % | 3.2 to 6.6 % |

- **How it is made.** 9 to 14 plates follow from the seed, each turning in its own way. Two of three carry a continent of eight old pieces, which lies toward where the plate goes. So its front has mountains and its back a quiet coast. Ridges and rifts lie where plates part, and trenches, arcs of islands and chains of mountains where they meet. Where old pieces met inland, mountains stand that are low and worn, on about 17 % of the land.
- **Coasts of a rift.** Where two continents drift apart, both get their coast from one winding line, moved to either side of the ridge between them.
- **The sea.** The continents grow until the asked share is under water, so the level comes out within 15 m of the coasts.
- **The start** is looked for, and is a valley with sides of 180 to 250 m and a ridge of 580 to 1,070 m near by.
- **What is still missing:** the slope from a shelf to the floor is steeper than on the Earth, and high land is rarer. There are no islands far from the borders of plates, such as volcanoes above a hot spot. Rivers do not run from the mountains to the sea. Beaches and cliffs are not told apart.

**Why these planets are dry.** By our rule 38 to 48 % of their land is arid. The land is not too far from the sea: its mean way is 380 to 460 km, and 520 on the Earth. The rule is wrong near the equator:

| Arid land by latitude, % | 0 to 10 | 10 to 20 | 20 to 30 | 30 to 40 | 40 to 50 |
| --- | ---: | ---: | ---: | ---: | ---: |
| The Earth, measured | 10 | 45 | 68 | 53 | 43 |
| The Earth, our rule | 62 | 75 | 80 | 41 | 15 |
| Plates, seeds 1 to 3, our rule | 58 to 62 | 76 to 78 | 76 to 81 | 29 to 35 | 8 to 9 |

It lets the air dry out inland at every latitude. Near the equator real air rises and rains out over the land again, and forests return the water to the air. About a fifth of the land of these planets lies within 10 degrees of the equator, so this alone makes about 10 points of the share. From 30 degrees on the rule is too wet instead. Nothing was changed for it.

## What a forest sheds

Six plots in a Douglas fir forest of 450 years ([Abee 1973](https://andrewsforest.oregonstate.edu/pubs/pdf/pub1661.pdf), table 8, 1970 to 1971), and how fast it rots in the same region ([Fogel and Cromack 1977](https://andrewsforest.oregonstate.edu/pubs/pdf/pub524.pdf)).

| Piece | Falls, kg a hectare and year | Rate of decay a year | Lies there, kg a square meter |
| --- | ---: | ---: | ---: |
| Needles | 2,781 | .22 to .31 | about 1.0 |
| Cones | 807 | .047 to .083 | about 1.2 |
| Twigs and branches | 1,503 | .059 to .089, for branches | about 2.0 |

The last column is the fall divided by the middle of the rates.

- **Needles.** At 60 square centimeters a gram, which is a guess, 1.7 square meters fall on a square meter each year. They last 1 / .265 = 3.8 years, so more than six layers lie there and no soil shows. Ray's fir has 6.5 square meters of leaves above each square meter, so its needles would live about four years.
- **Cones.** Two weighed about 12 g in the study of decay. At 6 g each, 13 fall on a square meter each year and last about 15 years.
- **Distance.** In a forest of hemlock and broad-leaved trees, nine tenths of the leaves in a trap came from within 17.1 m, and their number falls off exponentially ([Ferrari and Sugita 1996](https://doi.org/10.1139/x26-215), read as an abstract). The 8 m for cones are a guess.

## Sizes of fragments

The index is the power by which the number of pieces above a size falls with that size.

| Where | Index | Sizes it was found for |
| --- | ---: | --- |
| Asteroid Bennu | 2.5 | .2 to 100 m |
| Asteroid Dimorphos | 2.5 | above 2 m |
| Asteroid Ryugu | 2.65 | 5 to 160 m |
| Asteroid Itokawa | 3.05 | 5 to 50 m |
| Ice on Enceladus, near its cracks | 5.1 to 6.3 | above 88 to 150 m, up to 366 m |

Asteroids from [Pajola and others 2024](https://pmc.ncbi.nlm.nih.gov/articles/PMC11289111), who also collect the values of others. Ice from [Pajola and others 2021](https://mdpi.com/2218-1997/7/4/82).

- The ice was counted from orbit. An index of 5.1 for blocks of half a meter is a stretch.
- For small stones on asteroids another curve, that of Weibull, often fits better.
- Rocks at landing sites on Mars follow an exponential of their size, for a share of the ground that is given beforehand ([Golombek and others 2003](https://ntrs.nasa.gov/citations/20030111177), read as an abstract).
- A power has no end, so the largest piece has to be set.
- Coarser pieces often lie further down a slope. A study of [four cones of broken rock](https://nhess.copernicus.org/articles/21/1159/2021/) (Wegner and others 2021) did not find this on all of them, and found that the kind of rock decides the size. So sorting is a number that may be zero.

## Planets and moons

Radius, gravity, warmth, day and tilt from [NASA's planetary fact sheets](https://nssdc.gsfc.nasa.gov/planetary/planetfact.html), for moons and Ceres from its [sheet of small worlds](https://nssdc.gsfc.nasa.gov/planetary/factsheet/galileanfact_table.html). The day is that of the sun for planets and the Moon, and one turn for the others.

| Body | Radius, km | Gravity, m/s² | Mean warmth, K | Air above a square meter, kg | Day, hours | Tilt, degrees | Surface, and its age |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | --- |
| Mercury | 2,440 | 3.70 | 440 | 0 | 4,223 | 0 | Rock, old |
| Venus | 6,052 | 8.87 | 737 | 1,040,000 | 2,802 | 177 | Rock, perhaps 150 million years on average |
| Earth | 6,371 | 9.82 | 288 | 10,300 | 24 | 23.4 | Rock, water |
| Moon | 1,737 | 1.62 | 253, from 95 to 390 | 0 | 709 | 6.7 | Rock, old |
| Mars | 3,390 | 3.73 | 214 | 170 | 24.7 | 25.2 | Rock, old and worn |
| Ceres | 475 | .26 | 168 | 0 | 9.1 | 4 | Rock and ice, many small craters and no very large one |
| Jupiter | 69,911 | | 165 at 1 bar | No ground | 9.9 | 3.1 | |
| Saturn | 58,232 | | 134 at 1 bar | No ground | 10.7 | 26.7 | |
| Uranus | 25,362 | | 76 at 1 bar | No ground | 17.2 | 97.8 | |
| Neptune | 24,622 | | 72 at 1 bar | No ground | 16.1 | 28.3 | |
| Io | 1,822 | 1.80 | 118 | 0 | 42.5 | | Rock, renewed all the time by lava |
| Europa | 1,561 | 1.31 | 103 | 0 | 85.2 | | Ice, 40 to 90 million years |
| Titan | 2,575 | 1.35 | 93 | 120,000 | 383 | | Ice, few craters. Lakes of methane and ethane |
| Pluto | 1,188 | .62 | 48 | 2 | 153 | 120 | Ice, plains of nitrogen without a crater beside old land |

- Air is the pressure at the ground divided by the gravity. For Titan NASA's page gives a pressure about 60 percent greater than that of the Earth.
- The Moon's solar day is 29.5 days, from memory.
- Remarks on surfaces come from NASA's pages on [Venus](https://science.nasa.gov/venus/venus-facts/), [Ceres](https://science.nasa.gov/dwarf-planets/ceres/facts/), [Io](https://science.nasa.gov/jupiter/jupiter-moons/io/facts/), [Europa](https://science.nasa.gov/jupiter/jupiter-moons/europa/europa-facts/), [Titan](https://science.nasa.gov/saturn/moons/titan/facts/) and [Pluto](https://science.nasa.gov/dwarf-planets/pluto/facts/). The word *old* for Mercury, the Moon and Mars is common knowledge and was not looked up.
- Melting points: methane 90.7 K and nitrogen 63.1 K at their triple points, from the [NIST Chemistry WebBook](https://webbook.nist.gov/cgi/cbook.cgi?ID=C74828&Mask=4).

### Systems for kinds of planets

| System | Sorts by | Covers moons |
| --- | --- | --- |
| [Russell 2013](https://arxiv.org/abs/1308.0616) | Mass, and codes for rock, ice and gas | Yes |
| [Plávalová 2012](https://arxiv.org/abs/1106.0635) | Mass, distance, temperature, shape of the orbit. Earth is `1E0W0t` | No |
| [Chen and Kipping 2017](https://arxiv.org/abs/1603.08614) | Mass, with limits found in data. Ground ends at about 2 Earth masses | As small worlds |
| [Kopparapu and others 2018](https://arxiv.org/abs/1802.09602) | Size, and what condenses in the air | No |
| [Sudarsky and others 2000](https://arxiv.org/abs/astro-ph/9910504) | Giants alone, in classes I to V by their clouds | No |
| [SpaceEngine](https://spaceengine.org/), a program | Temperature, volatiles, mass and bulk | Yes |

SpaceEngine's scheme is known here from a summary and was not read at its source.

### What breaks in Ray on other bodies

| Today | Breaks for |
| --- | --- |
| The radius of the Earth stands in `planet.h`, `air_tables.h`, `air.glsl` and `live_land.cpp`, the last three on the side of the engine | All other bodies |
| The air has the mix of the Earth, thins out over 8 km and ends at 100 km | Mars, Titan, Venus. Without air the tables divide by next to nothing |
| Each place has ground | Giants |
| Land is hidden below the horizon with room for mountains of 9 km | Small bodies, and Mars |
| The sun stands still, and is given as it looks from the ground at the start | Any day, any other star |
| Warmth follows latitude (ADR-023) | A world turned to its star for good, where it follows the angle from the noon point |

## Standpoints

For the table in ADR-024. `standpoint.h` on `explore/standpoint` works the answers out, and its test holds the values of thirteen bodies. Without air it follows light on turning ground, its glow, and heat that goes into the ground and comes back, for a place on the equator at the mean distance from the star:

| Body | Reflects | Thermal inertia, J/m²/K/√s | Day, hours | Coldest and warmest, K | Compare |
| --- | ---: | ---: | ---: | ---: | --- |
| Moon | .11 | 55 | 709 | 96, 386 | 95, 390 measured |
| Ganymede | .35 | 70 | 172 | 85, 148 | 90 to 150 [by Voyager](https://arxiv.org/abs/2310.13982) |
| Io, with 1.2 W/m² from below | .60 | 70 | 42.5 | 94, 126 | 127 in light and 105 in shadow, in [a model of its eclipse](https://arxiv.org/abs/2009.07729) |
| Mercury | .07 | 60 | 4,223 | 90, 629 | |
| Ceres | .034 | 15 | 9.1 | 99, 233 | |
| 24 Themis | .03 | 20 | 8.4 | 104, 217 | |

- The reflections and inertias are round numbers from memory. The three comparisons are what supports them.
- **Holes without sun** at the poles of the Moon go down to [25 K](https://www.diviner.ucla.edu/science), with next to no swing. The code gives 24 K, from the .018 W/m² that come from below. They are a class of their own.
- **Mars** has frost of carbon dioxide down to about 50 degrees of latitude in winter, where it freezes at about 148 K ([a review of 2024](https://link.springer.com/article/10.1007/s11214-024-01128-4), read as a search result). That is up to 23 % of the ground. The code has it beyond 37 degrees, on 40 %.
- **How the code decides what falls.** Without much air, a substance settles as frost where the ground gets colder than its vapor allows. With air it falls where the air is at least a third full of it, which is a guess. It is dry if the light that reaches the ground could lift more than falls. Ice in the ground shows where less than a meter of it is lost in a billion years.
- **What the light could lift** is what is left at the ground after the ground has radiated heat away. Over the land of the Earth that is 70 W/m² and over its seas 117 ([Wild and others 2015](https://link.springer.com/article/10.1007/s00382-014-2430-z), read as an abstract). Of the 236 W/m² that the Earth takes in, land has .30 and the whole ball .45, so a planet without a sea needs the smaller share. It is a mean: a wet forest keeps more, and a bright desert less.
- **Titan** gets .07 mm of rain a day in Olcott's model. That is about 11 kg on a square meter in one of our years, less than the 17 kg that the light could lift even at the poles. That number rests on a guess, that .5 W/m² reach the ground on average. The poles are wet because the air carries methane there and the ground lets it run there.
- **From memory, and to be checked:** the shares and heats of the vapors, the share of light that reaches the ground of Titan, the wind of WASP-43 b, its light and its size.
- **Dunes on Titan** cover 17 % of it, mostly within 30 degrees of the equator ([Lopes and others 2020](https://pmc.ncbi.nlm.nih.gov/articles/PMC7271969), read as a search result).
- **Ice on an asteroid** lasts for billions of years below a little dust where the mean is under about 145 K ([Schörghofer, told here](https://www.jpl.nasa.gov/news/scientists-say-ice-lurks-in-asteroids-cold-heart/)). On 24 Themis the calculation gives 151 K at the equator and 145 at 35 degrees. Two teams [found ice over all of it](https://www.sciencenews.org/article/ice-confirmed-asteroid).
- **How long air keeps its warmth:** the heat in the air above a square meter, divided by four times its glow over its temperature, at the temperature at which the body glows into space. The Earth: 32 of its days. Mars: .7. Venus: 40. Titan: 730 of its days, about one of its years. At 1 bar on Jupiter it is about 3 of our years, so days leave no trace.
- **Heat from below:** what a giant gives off, divided by what it takes in, is 2.13 for Jupiter, 2.39 for Saturn, .98 to 1.14 for Uranus and 2.61 for Neptune ([Irwin and others 2025](https://arxiv.org/abs/2502.18971), with older values of 1.67 and 1.78 for the first two). Io takes in about 5 W/m² and gives at least 1.2 from below [near its poles](https://arxiv.org/abs/2602.15261).
- **Clouds of ammonia** start at about .7 bar on Jupiter and 1.8 on Saturn, by calculation ([Irwin and others 2025](https://doi.org/10.1029/2024JE008622)). The clouds that one sees lie deeper than that. That methane clouds on Uranus and Neptune start near 1.2 bar is from memory.
- **Titan:** Olcott's limits are shares of Titan's own range, 91.9 to 93.6 K, so they cannot be used elsewhere. Dunes and lakes are in [a review](https://www.annualreviews.org/doi/pdf/10.1146/annurev-earth-060115-012428).
- **WASP-43 b** has 1,250 °C on the side of day and 600 on that of night, [measured by Webb](https://science.nasa.gov/missions/webb/nasas-webb-maps-weather-on-planet-280-light-years-away/). What its clouds are made of is not known.
- **Worlds locked to their star:** the three kinds are from [Bisesi and others](https://arxiv.org/abs/2608.25451), read as an abstract.
- **No star:** .087 W/m² from below, about the Earth's, glows at 35 K.

## Stars

Temperature, radius and the share of visible light from the table of [Mamajek](https://www.pas.rochester.edu/~emamajek/EEM_dwarf_UBVIJHK_colors_Teff.txt), version of 2022, after Pecaut and Mamajek 2013. The visible light is that of the band V for equal energy, with the Sun as 1. For a black body it is worked out from the sensitivity of the eye. The angle is for a planet that gets as much energy as the Earth.

| Class | Temperature, K | Radius, Suns | Visible light | The same for a black body | Radius in the sky, degrees |
| --- | ---: | ---: | ---: | ---: | ---: |
| A0 V | 9,700 | 2.19 | .89 | .83 | .09 |
| F5 V | 6,550 | 1.47 | 1.06 | 1.04 | .21 |
| G2 V | 5,770 | 1.01 | 1 | 1 | .27 |
| K5 V | 4,440 | .70 | .61 | .74 | .45 |
| M0 V | 3,850 | .59 | .38 | .54 | .60 |
| M3 V | 3,430 | .36 | .18 | .38 | .75 |
| M5 V | 3,060 | .20 | .06 | .25 | .95 |
| M8 V | 2,570 | .11 | .006 | .10 | 1.34 |

Colors of a black body, linear, with the strongest part as 1: 2,700 K has 1, .42, .10. 3,060 K has 1, .50, .17. 5,770 K has 1, .88, .82. 9,700 K has .63, .71, 1. They were worked out with fitted curves for the CIE observer of 1931.

[Harre and Heller 2021](https://arxiv.org/abs/2101.06254) give colors from computed spectra for 2,300 to 12,000 K. Their color codes write the linear values as if they were meant for a screen. For 2,700 K they print `#ff7e24`, and converted for a screen the same color is 255, 187, 106. Without that step stars look too deep in color.

Three points are often told loosely:

- **The letters stand for lines in the spectrum,** which follow the temperature. Color names are habits. By their spectra there are no yellow stars, and red dwarfs look orange ([Harre and Heller 2021](https://arxiv.org/abs/2101.06254)).
- **Brown dwarfs are not on the main sequence,** since their cores [do not burn hydrogen](https://science.nasa.gov/mission/webb/science-overview/science-explainers/what-makes-brown-dwarfs-unique).
- **Most white dwarfs are what is left** when a star like the Sun [blows off its outer layers](https://imagine.gsfc.nasa.gov/science/objects/dwarfs2.html) without an explosion.

### The color of our sun

The sun of `planet.scene` is given at the ground, as 1, .83, .58 at 31 degrees. Dividing by our own air gives 1, .93, .84 above it. A body of 5,772 K gives 1, .88, .82. So the present sun is about right, and nearly white.

### Is a black body good enough?

For color nearly, and for brightness not (table above). At 2,700 K a black body has the linear color 1, .42, .10, and a computed spectrum 1, .50, .14. At 5,200 K the two look alike.

Molecules in cool stars swallow much of the visible light. Day on a planet of an M5 star would be 16 times dimmer than on Earth at the same warmth, and a black body makes it four times too bright. So Ray should take color and brightness from a small table by temperature. A whole spectrum would only make a visible difference in prisms and gems.

### Two stars

Their light adds. Each has a direction, a color and a size, so a thing throws two shadows. Where one star is hidden, the shadow has the color of the other. For Ray the second star costs what the first does: 134 MB for the map of tree shadows, maps for hills and clouds, a memory of rays, and time on the threads. A second star that adds less than about 2 % of the light can go without shadows, which is a guess.

### What looks white

An eye takes the light around it as white, which is called chromatic adaptation. A common model, [CIECAM02](https://colour.readthedocs.io/en/v0.3.14/_modules/colour/appearance/ciecam02.html), puts that at 94 % for a surface of 100 candela on a square meter and at 100 % for 1,000, and daylight is brighter. Snow in the light of an M5 star, which is about that of a halogen lamp, would therefore look white after a while and not orange. Ray already adapts to brightness (`adaptEye`). The white should follow in the same way, toward the sum of all light, with a switch for a camera that keeps the white of the Sun, as from space.

## Bytes

| What | Bytes a tile | Kept where |
| --- | ---: | --- |
| One field of 64 x 64 cells at one byte | 4 KB, or 6.4 KB with eight cells of margin | System memory, until the mix is made |
| About eleven of them: moisture, soil, rock and its size, wear, kept off, shade, four kinds of pieces | 70 KB | The same |
| Climate, four numbers | Next to nothing. It changes over kilometers, and height is added for each cell | The same |
| The mix: four materials and four shares at 65 x 65 corners | 34 KB | Video memory |
| For comparison: vertices and triangles of a tile | 283 KB | Video memory |

## How others place things

- **[Horizon Zero Dawn](https://www.guerrilla-games.com/media/News/Files/GDC2017_VanMuijden_GPUBasedProceduralPlacementInHorizonZeroDawn.pdf)** (van Muijden 2017) places over 500 kinds of things from maps of the world, on the card, in about .25 ms. The maps take 4 MB for each square kilometer and hold height, erosion, water, distance to roads and objects, and what artists painted. An ecotope names the kinds and shares of a place.
- **[Far Cry 5](https://blog.playstation.com/2018/03/22/the-procedural-world-generation-of-far-cry-5/)** (2018) made water, cliffs and plants with tools that build on each other. The moisture of the ground shows in the grass.
- **[Cordonnier and others 2017](https://cs.purdue.edu/homes/bbenes/papers/Cordonnier17ToG.pdf)** simulate rock, sand, humus, plants and dead plants acting on each other.
- **[LayerProcGen](https://runevision.github.io/LayerProcGen/md_ContextualGeneration.html)** gives each layer a margin on the layers below it, for worlds without end.

In none of these does the data of the placed thing state what it leaves on the ground around it. The search was short, so this proves little.

## Measured here

On the processor, from `src/parametric/land` at 396bab8, with small programs outside the repository, while the machine was partly busy.

- **Trees across borders:** 289 tiles of 128 m around the start. Making the ground took 10.6 ms a tile and the plants 2.5 ms.
- **Grain of far ground:** tiles of levels 3, 5, 7, 9 and 11, nine each, eight tries against 2,048. The error for each cell, as a root mean square on a scale of 0 to 255, was 4, 7, 11, 15 and 10.
- **Forest by latitude:** 6,000 places spread evenly over the ball, seed 1. Forest covers 64 % up to 23.5 degrees, 65 % up to 50, 70 % up to 66.5 and 72 % beyond.
