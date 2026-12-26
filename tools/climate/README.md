# Climate and ice from their causes

`climate.h` works out how warm a planet or moon is at each latitude and month, and where something lies frozen. It starts from the light of the star, the orbit, the tilt, the length of the day, the gravity, the air and the share of sea. No height of snow is given anywhere. It is a trial, apart from Ray: nothing in Ray uses it.

```sh
cmake -S tools/climate -B build-climate && cmake --build build-climate && ctest --test-dir build-climate
./build-climate/climate                      # the Earth
./build-climate/climate tilt=60              # warmer at the poles than at the equator
./build-climate/climate distance=1.15        # white
./build-climate/climate distance=1.15 volcanoes=1   # green again: carbon dioxide gathers until it is warm enough
./build-climate/climate faces=1 star=3000 light=.7 period=11.5 sea=1   # one side always faces a red star: an eye of open water
```

[rows.cpp](rows.cpp) adds it to the star systems of [tools/system](../system/README.md), as rows that are worked out when somebody asks. The header itself knows nothing of them.

One header without libraries, C++17. It rolls no dice and keeps no memory, so the answers do not depend on the order of asking.

## What goes in and what comes out

`climateOf(body)` is the short way in, and `climateFacing(body)` the same with an answer also where one side always faces the star. Names and units are those of [tools/system](../system/README.md).

| In | Unit |
| --- | --- |
| `light` | a year's mean, the Earth gets 1 |
| `eccentricity`, `tilt` | tilt in degrees |
| `day`, `period` | hours for one turn, days for a year. A moon has the year of its planet |
| `faces` | one side always faces the star |
| `star` | K, how hot the star is. Counts only with `faces` |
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
| `fromNoon` | K, only with `faces`: 19 values, each 10 degrees from the point under the star to the one opposite. Then there are no latitudes, snow, heights and months |
| `thawed` | only with `faces`: share of the ball where the mean lies above freezing |
| `noEye` | why `thawed` and `white` are missing though the warmth is known, or empty |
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

## One side always faces the star

Then warmth depends mainly on the angle from the point under the star. The same balance runs over that angle, as in Checlair and others 2017, with light on one half only and without seasons. Three things differ from a body that turns:

- **The air mixes over the whole ball,** and does not hand warmth from neighbor to neighbor. That is the form of Checlair and others, and the far side in the maps of Turbet and others 2016 is nearly even as well. What is mixed is the warmth of the air and of the vapor in it. The thinner the air, the more vapor there is for each part of it, so a sea under thin air still warms the far side. The rate, 6.4 W/(m² K) under 1 bar for the air alone, comes from two points in figure 8D of Checlair and others: 880 W/m² between ground of 240 and of 308 K. With it nothing is carried at 266 K, and in their figure at about 268 K. That vapor is mixed as fast as air, and does not change with the length of the day, are free choices.
- **Ice under a red star is darker.** Turbet and others 2016 give .55 for ice under the Sun and .27 under a star of 3000 K. Our white ground is made darker by the same share. That it goes evenly in between is a free choice. Bodies that turn do not have this yet, so that their numbers stay as they were.
- **Nothing is known of winds, currents and the clouds that gather under the star.** `note` says so beside the numbers.

The check is Proxima b with a sea, under 1 bar and under .01 bar of nitrogen, against the model of the whole air of Turbet and others. The limits were set before the first run, and nothing was tuned afterwards.

| | 1 bar, here | there | .01 bar, here | there | Limit |
| --- | ---: | ---: | ---: | ---: | --- |
| Mean | 264 K | 252 K | 255.1 K | 240 K | 15 K apart, **missed by .1 K under .01 bar** |
| Warmest point | 300 K | 303 K | 311 K | 326 K | 25 K apart |
| Mean of the far half | 250 K | 232 K | 225 K | 216 K | 25 K apart |
| Open water, share of the ball | .31 | .28 | .41 | .17 | .1 apart, **missed under .01 bar** |

A second planet has the same fault. TRAPPIST-1e with a sea under 1 bar of nitrogen gets a mean of 257.8 K, and four models of the whole air have 232 to 246 K, 241 in the mean (Ramirez 2023). With the same 15 K allowed it **misses by 1.8 K**.

So the model is too warm by 12 to 17 K, and under thin air the open water reaches too far. Therefore `thawed` and `white` are not given where vapor over the warmest sea is more than a tenth of the air, a free choice between the two cases. `noEye` says so, and the warmth stays.

Their numbers are read off the colors of figure 6. The same reading gives 253 and 303 K under 1 bar, where Ramirez 2023 quotes 252 and 303 K.

Where the model is known to fail for such a body, it gives a reason and no number:

| Reason | Where the line lies |
| --- | --- |
| Air of carbon dioxide freezes on the far side | Wordsworth 2015, equation 43: below .14 bar at the light of the Earth, and at any pressure below a fifth of it. Turbet and others see it still at 1 bar around Proxima, on dry ground. Used for air that is more than half carbon dioxide. Between 1 and 10 Earth masses it goes by gravity, a free choice |
| Too much carbon dioxide for the greenhouse | above 5500 Pa for the root of carbon dioxide times pressure, .003 bar in 1 bar of air. Up to there the greenhouse agrees within 14 K with equation A18 of Williams and Kasting 1997. Beyond .01 bar it is 20 to 60 K too warm. Proxima b under 1 bar with a hundredth of it gets 295 K, and 256 K in the map |
| Less air than was tried | below .01 bar |
| No sea | under 1 bar of nitrogen the far side gets 227 K. The map of Turbet and others has 145 to 175 K |

In 2,000 systems 4,963 bodies have air. 122 of them had a climate, and with these 256 have one. Of the 632 that always face their star and get light for liquid water, 134 have one now: 126 with open water under the star and 8 frozen. For 35 of the 134 the shares of ice and open water are known too. The others wait for a better greenhouse, for dry ground and for denser air.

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

- **Dense air, as on Venus,** is outside of its range. The model gives 309 K there instead of 737: such air sends nearly all light back here, and the greenhouse is gray, one number for all colors. So `climateOf()` gives no numbers above 2 bar.
- **Methane, as on Titan,** is outside of its range as well: 66 K instead of 94.
- **Near an edge,** where carbon dioxide does not follow. If snow sent back a tenth more light, the Earth would be white. Other constants matter less, and Mars moves by less than 2 K for a tenth of any of them.
- **The share of cloud** was fitted by its brightness. The Earth gets .42, and about two thirds are seen from space.
- **Much carbon dioxide** makes it too warm, see the table above. Bodies that turn still get numbers there: 52 of the 122 in 2,000 systems lie beyond that line.
- **A side that always faces the star** works only with a sea, from .01 to 2 bar and with little carbon dioxide.
- **Days and nights** are not told apart on bodies that turn. Without air days are far hotter than nights, and `note` says that the numbers are their mean.
- **Winds, currents, rain shadows and flowing ice** are missing, so ice follows latitude and height, and not east or west.
- **Six of 604 bodies** in the test swing or creep on after 400 years and say `settled = false`.

## Open

For the same light a planet can be green or white. The starting state is a cause that is given here. Where carbon dioxide follows, it no longer matters. For other bodies it is open whether it should be drawn or follow from the planet's past.

## Sources

The code and the constants are our own, but for what is named here.

- The balance by latitude: [North, Cahalan and Coakley 1981](https://eisenman.ucsd.edu/courses/2024-sioc224/files/north-1981.pdf), a review of such models since Budyko and Sellers.
- How much warmth the air carries, by pressure, heat capacity, weight and rotation, and the sea of 50 m and the sea ice that follow the year: [Williams and Kasting 1997](https://wwwuser.oats.inaf.it/exobio/climates/WilliamsKasting97.pdf), equation 9 and appendix D.
- Carbon dioxide that follows the warmth: [Walker, Hays and Kasting 1981](https://sseh.uchicago.edu/doc/Walker_et_al-1981-Journal_of_Geophysical_Research-_Solid_Earth_%281978-2012%29.pdf), equation 1. Only bare land above freezing takes part, as in Williams and Kasting.
- One side that always faces the star: the balance by angle and how much the air carries from [Checlair, Menou and Abbot 2017](https://arxiv.org/abs/1705.08904), equations 1 and 8 and figure 8D. Proxima b and ice under a red star from [Turbet and others 2016](https://arxiv.org/abs/1608.06827), figures 2, 3 and 6, with the two numbers as quoted by [Ramirez 2023](https://arxiv.org/abs/2310.15992). Air that freezes from [Wordsworth 2015](https://arxiv.org/abs/1412.5575), equation 43 and table 2.
- How far the greenhouse holds: Williams and Kasting 1997, equation A18.
- The last ice age, 6.1 °C colder: [Tierney and others 2020](https://link.springer.com/article/10.1038/s41586-020-2617-x), read as an abstract. The 19 Pa of carbon dioxide for it, against 28 before industry, are common values without a source of our own.
- The search for the constants: differential evolution, after Storn and Price 1997.
