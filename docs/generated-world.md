# Figures for generated worlds

Tables behind [ADR-023](adr/ADR-023-layers-of-a-generated-world.md) on layers and [ADR-024](adr/ADR-024-kinds-of-planets-and-stars.md) on planets and stars. Both are drafts. Nothing here is built. All pages were read on 23 December 2026 unless a line says otherwise.

## Names

Established names are used as labels wherever they exist. Ray works with the values, and a name is worked out from them or stands for them in a scene.

| Field | System | Source | Where Ray would use it |
| --- | --- | --- | --- |
| Climate | Köppen-Geiger, 5 main classes and 30 kinds | [Peel and others 2007](https://hess.copernicus.org/articles/11/1633/2007/hess-11-1633-2007.pdf), table 1 | A label on a place, shorthand in a spec, a check |
| Sizes of broken rock | Udden-Wentworth | [Chart of the USGS after Wentworth 1922](https://pubs.usgs.gov/of/2006/1195/htmldocs/images/chart.pdf) | Names of size classes |
| Soils | World Reference Base (WRB), 32 groups | [Fourth edition, 2022](https://www.isric.org/sites/default/files/WRB_fourth_edition_2022-12-18.pdf) | Names of soils in layer 5 |
| Asteroids | Bus-DeMeo, 24 classes by spectrum | [DeMeo and others 2009](https://ui.adsabs.harvard.edu/abs/2009PDSS..114.....D/abstract), read as an abstract | Color of the stuff of an asteroid |
| Features on other bodies | Descriptor terms of the IAU | [Gazetteer of Planetary Nomenclature](https://planetarynames.wr.usgs.gov/DescriptorTerms) | Names of places: mons, vallis, chaos, linea |
| Clouds | Ten genera of the WMO | [International Cloud Atlas](https://cloudatlas.wmo.int/en/cloud-classification-summary.html) | Names of the cloud models |
| Plants | Two Latin names | [International Code of Nomenclature](https://www.iapt-taxon.org/nomen/main.php), not read in full | Names of kinds, beside the common name |
| Stars | Morgan-Keenan | [Review by Maíz Apellániz and others 2024](https://arxiv.org/abs/2410.07301) | A label on a star |
| Kinds of planets | None that is official | [Systems below](#systems-for-kinds-of-planets) | Names from values, see ADR-024 |

For soils, the taxonomy of the US Department of Agriculture with its 12 orders is as well established. WRB is proposed because it is international and one open document. The two do not translate one to one. Asteroid classes are made from spectra and not from what an asteroid consists of, so they give a color and not a stuff. No system was looked for in kinds of rock, forest litter or streets.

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

Ray has none of them yet. The clouds know a wet belt, dry belts and fronts, which gives the pattern of rain and not its amount. There is no season, and no sea that would soften the swing. The table at the end of this section lists what is missing and how to start.

**Kinds compete by how well they fit,** as trees do today in `likes`. One more competitor is needed, which is nobody. Today some tree always wins, also on an ice cap.

**Two grasses test the spec.** They must differ by data only:

```lisp
(thing big-bluestem (group grass)
  (needs (warmth 12.8 4) (rain 835 200) (summer-rain 0.75 0.2) (fire 0.5)))
(thing blue-grama (group grass)
  (needs (warmth 8.6 5) (rain 340 120) (summer-rain 0.75 0.2)))
```

The middle values are those of a [prairie in Kansas](https://lter.konza.ksu.edu/about/site-description.html), class Dfa, and of the [plains of northern Colorado](https://www.ars.usda.gov/ARSUserFiles/np211/Cheyenne%20CPER%20LTAR%20Proposal.pdf), class BSk. The spreads are guesses. The first place also shows the limit of climate: its rain would be enough for woodland, and drought, fire and grazing keep it grass. So how often a place burns has to be a field too, or forest wins wherever tallgrass could grow. How grass is drawn is not part of this record.

**A check without pictures.** On the land of the Earth, [Peel and others 2007](https://hess.copernicus.org/articles/11/1633/2007/hess-11-1633-2007.pdf) find 30.2 % arid, 24.6 % cold, 19.0 % tropical, 13.4 % temperate and 12.8 % polar climates. Measured warmth and rain of the Earth test the names, and our formulas on its real heights and coasts test the field. Our own planet has no sea and need not match. If the check fails, the result is written down and the formulas stay: they are a stand-in, and a climate from a better model comes in as a field.

**Bodies without plants or air.** The first two numbers exist everywhere, although without air the swing from day to night counts for more than that of the year. Rain becomes whatever falls there: methane on Titan, and nothing on the Moon. Climate then meets the stuff of the body at two points. Warmth and pressure say which stuff is solid, liquid or gas, so ice is a rock on Europa and a passing cover on Earth. And they say what breaks rock and rounds it: water and frost where there is air and something that flows, impacts and age where there is not. The classes of Köppen follow the plants of the Earth and name nothing there. ADR-024 has the values of other bodies.

| What it needs | What Ray has |
| --- | --- |
| Mean warmth | Nothing. A curve over latitude fits the Earth, `15 - 28 P2(sin latitude)` in degrees Celsius with the second Legendre polynomial ([North and others 1981](https://eisenman.ucsd.edu/courses/2024-sioc224/files/north-1981.pdf)). It loses 6.5 degrees for each kilometer of height, as in the standard atmosphere |
| Its swing | Nothing. It grows with latitude and with the distance from a sea, and there is no sea |
| Rain | The pattern, not the amount. `weather.cpp` has a wet belt near the equator, dry belts at about 24 degrees and fronts at about 45 |
| Season of rain | Nothing. The weather is one day that never changes |
| Rain on the near side of mountains, and dry land behind them | Nothing. The wind that would tell is there |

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

## Sizes of broken stuff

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

None of these lets the placed thing say what it leaves on the ground around it. The search was short, so this proves little.

## Measured here

On the processor, from `src/parametric/land` at 396bab8, with small programs outside the repository, while the machine was partly busy.

- **Trees across borders:** 289 tiles of 128 m around the start. Making the ground took 10.6 ms a tile and the plants 2.5 ms.
- **Grain of far ground:** tiles of levels 3, 5, 7, 9 and 11, nine each, eight tries against 2,048. The error for each cell, as a root mean square on a scale of 0 to 255, was 4, 7, 11, 15 and 10.
- **Forest by latitude:** 6,000 places spread evenly over the ball, seed 1. Forest covers 64 % up to 23.5 degrees, 65 % up to 50, 70 % up to 66.5 and 72 % beyond.
