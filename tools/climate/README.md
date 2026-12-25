# Climate and ice from their causes

`climate.h` works out how warm a planet or moon is at each latitude and month, and where something lies frozen. It starts from the light of the star, the orbit, the tilt, the length of the day, the gravity, the air and the share of sea. No height of snow is given anywhere. It is a trial, apart from Ray: nothing in Ray uses it.

```sh
cmake -S tools/climate -B build-climate && cmake --build build-climate && ctest --test-dir build-climate
./build-climate/climate                      # the Earth
./build-climate/climate tilt=60              # warmer at the poles than at the equator
./build-climate/climate distance=1.15        # white
./build-climate/climate distance=1.15 volcanoes=1   # green again: carbon dioxide gathers until it is warm enough
./build-climate/climate --snow volcanoes=1   # only the share of the year under snow, as a table by latitude and height
```

[rows.cpp](rows.cpp) adds it to the star systems of [tools/system](../system/README.md), as rows that are worked out when somebody asks. The header itself knows nothing of them.

One header without libraries, C++17. It rolls no dice and keeps no memory, so the answers do not depend on the order of asking.

## What goes in and what comes out

`climateOf(body)` is the short way in. Names and units are those of [tools/system](../system/README.md).

| In | Unit |
| --- | --- |
| `light` | a year's mean, the Earth gets 1 |
| `eccentricity`, `tilt` | tilt in degrees |
| `day`, `period` | hours for one turn, days for a year. A moon has the year of its planet |
| `faces` | one side always faces the star |
| `gravity`, `pressure` | m/s², bar at the ground |
| `nitrogen`, `carbonDioxide`, `methane`, `airWeight` | shares of the molecules, g/mol |
| `sea`, `falls` | share of the ground under a sea, and what it is made of |
| `volcanoes` | carbon dioxide that they give, the Earth's give 1. Above 0 it follows the warmth, see below |
| `warm` | the state it started from |

| Out | Unit |
| --- | --- |
| `outside` | why the model does not hold for this body. Then every number is NaN |
| `note` | what to know about the numbers, or empty |
| `warmth` | K, mean of the ground at the height of the sea |
| `warmest` | K, the warmest half month of any latitude, on low land or at sea. An extreme, so good only to tell whether anything thaws |
| `latitudes`, `equator`, `poles` | K, 19 values, each 10 degrees from the south pole to the north |
| `snow` | share of the year under snow or frost, for 19 latitudes and 25 heights, each 500 m from the height of the sea up |
| `snowLine` | m, where snow outlasts the year, for 19 latitudes. Infinite if that is above 12 km |
| `white`, `cloud` | shares of the ball under snow or ice, and under cloud |
| `albedo` | the share of the light sent back. It follows here and is not drawn |
| `carbonDioxide`, `pressure` | bar, as given or as they came to be |
| `freezes` | water, carbon dioxide, both or none |
| `settled` | the years repeat. The search ends after 400 of them |

Every value follows from the causes. The table `snow` is all that a renderer would have to read, and nothing here runs per frame.

`Model` gives more: finer latitudes, each month, land and sea apart, and `heights()` for heights of one's own.

## How it works

1. **Light** for each latitude and part of the year, from orbit and tilt.
2. **Balance** of light and warmth for land and sea at each latitude. Snow and ice send light back, which makes it colder. Air carries warmth toward the poles: more if it is dense, less if the planet turns fast.
3. **Height:** air that rises gets colder by gravity over its heat capacity, and less so while its vapor condenses.
4. **Frozen or not:** each substance has its triple point and its heats, and its curves follow from these. Snow stays where a year brings more than it melts. Where the air itself freezes, as on Mars, the frost holds the ground at its own temperature.

## Carbon dioxide that follows the warmth

On a planet with land, sea and volcanoes the air is no fixed cause. Volcanoes give carbon dioxide, and rock takes it up again: faster where it is warm, and not at all under ice. So a cold planet gathers it until it is warm again, and a warm one loses it. That is the relation of Walker, Hays and Kasting, with the Earth of today as the state where both are even.

It keeps planets away from the edge. Of 864 with other light, air, tilt, sea and day, 355 are white with the air as given, and 5 where it follows.

| Distance, the Earth's is 1 | As given | Where it follows | Carbon dioxide then |
| ---: | --- | --- | ---: |
| .9 | 36 °C | 28 °C | .00002 bar |
| 1 | 15 °C | 15 °C | .0004 bar |
| 1.05 | -65 °C, white | 11 °C | .0011 bar |
| 1.15 | -73 °C, white | 7 °C | .0043 bar |
| 1.4 | -93 °C, white | 5 °C | .027 bar |

A planet that started white thaws in the same way, so the start no longer matters. Far out or with little light some planets swing between green and white. The green state is given then, and `note` says so. This takes 20 to 60 ms for a planet. How much carbon dioxide is needed is a rough number, since the greenhouse here was tried only on the Earth and on Mars.

## What holds

The limits were set before the first run. `ctest` checks them.

| | Result | Limit |
| --- | --- | --- |
| Earth, mean at the height of the sea | 14.2 °C | 13 to 17 |
| Earth, ice that stays | both poles | both poles |
| Earth, snow stays above, at 0, 45 and 80 degrees | 5.2, 2.5 and 0 km | 4.5 to 5.5, 2.3 to 3.3, under .5 |
| Mars, mean | 209 K | 205 to 215 |
| Mars, frost of carbon dioxide in winter | from 50° south and 54° north | 45 to 55° |
| The Earth turns white at, and thaws again at | .95 and 1.20 of its light | thaws only at more |
| Time for a planet with its table of heights, one thread | 7 to 10 ms | under 20 ms |

`climateOf()` is coarser and takes 1 to 3 ms, and up to 12 ms for a planet that freezes over.

**The Earth proves nothing.** Eleven constants were fitted to it: warmth, light sent back, caps, snow lines and the 6 °C of the last ice age. The fit was also asked not to turn white at .97 of the light. Mars was never asked, and neither was the way back from white.

## What fails

- **Planets that lean a lot get colder with more light** in some ranges, where carbon dioxide follows. Such a planet takes up carbon dioxide in a small place that has summer. More light makes that place hotter, so less carbon dioxide does the same work, and all the rest of the planet gets colder. It was worse when hot dry ground took up more and more: now rock takes up no more than water allows, which is no warmer than it boils and no more than the sea beside it gives. Of 26 generated planets, each with .5 to 1.2 of its light, 10 lost more than 10 K from one step to the next before, and 6 do now. Those lean by 67 degrees or more. With carbon dioxide held fixed the one that was tried gets warmer at each step.
- **Summers near the poles of such planets are too hot.** Vapor over land is taken as 80 % full, whatever the sea can give. On one with .04 bar the warmest half month has 435 K. Without vapor it has 361 K, and with no more vapor than over the sea beside it 399 K. Finer steps, finer bands and a ground that holds twice the warmth change it by 3 K or less.
- **Nitrogen that freezes, as on Triton,** is outside of its range. The model has frost of carbon dioxide and snow of water only.
- **Dense air, as on Venus,** is outside of its range. The model gives 309 K there instead of 737: such air sends nearly all light back here, and the greenhouse is gray, one number for all colors. So `climateOf()` gives no numbers above 2 bar.
- **Methane, as on Titan,** is outside of its range as well: 66 K instead of 94.
- **Near an edge,** where carbon dioxide does not follow. If snow sent back a tenth more light, the Earth would be white. Other constants matter less, and Mars moves by less than 2 K for a tenth of any of them.
- **The share of cloud** was fitted by its brightness. The Earth gets .42, and about two thirds are seen from space.
- **A side that always faces the star** is outside of its range, since the light is spread over all longitudes. Without air days are far hotter than nights, and `note` says that the numbers are their mean.
- **Winds, currents, rain shadows and flowing ice** are missing, so ice follows latitude and height, and not east or west.
- **Six of 604 bodies** in the test swing or creep on after 400 years and say `settled = false`.

## Open

For the same light a planet can be green or white. The starting state is a cause that is given here. Where carbon dioxide follows, it no longer matters. For other bodies it is open whether it should be drawn or follow from the planet's past.

## Sources

The code and the constants are our own, but for what is named here.

- The balance by latitude: [North, Cahalan and Coakley 1981](https://eisenman.ucsd.edu/courses/2024-sioc224/files/north-1981.pdf), a review of such models since Budyko and Sellers.
- How much warmth the air carries, by pressure, heat capacity, weight and rotation, and the sea of 50 m and the sea ice that follow the year: [Williams and Kasting 1997](https://wwwuser.oats.inaf.it/exobio/climates/WilliamsKasting97.pdf), equation 9 and appendix D.
- Carbon dioxide that follows the warmth: [Walker, Hays and Kasting 1981](https://sseh.uchicago.edu/doc/Walker_et_al-1981-Journal_of_Geophysical_Research-_Solid_Earth_%281978-2012%29.pdf), equation 1. Only bare land above freezing takes part, as in Williams and Kasting.
- The last ice age, 6.1 °C colder: [Tierney and others 2020](https://link.springer.com/article/10.1038/s41586-020-2617-x), read as an abstract. The 19 Pa of carbon dioxide for it, against 28 before industry, are common values without a source of our own.
- The search for the constants: differential evolution, after Storn and Price 1997.
