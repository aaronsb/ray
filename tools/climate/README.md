# Climate and ice from their causes

`climate.h` works out how warm a planet or moon is at each latitude and month, and where something lies frozen. It starts from the light of the star, the orbit, the tilt, the length of the day, the gravity, the air and the share of sea. No height of snow is given anywhere. It is a trial, apart from Ray: nothing in Ray uses it.

```sh
cmake -S tools/climate -B build-climate && cmake --build build-climate && ctest --test-dir build-climate
./build-climate/climate                      # the Earth
./build-climate/climate tilt=60              # warmer at the poles than at the equator
./build-climate/climate distance=1.15        # white
```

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
| `warm` | the state it started from |

| Out | Unit |
| --- | --- |
| `warmth` | K, mean of the ground at the height of the sea |
| `latitudes`, `equator`, `poles` | K, for each 10 degrees from the south pole to the north |
| `white`, `cloud` | shares of the ball under snow or ice, and under cloud |
| `albedo` | what it sends back of the light. It follows here and is not drawn |
| `settled` | the years repeat. The search ends after 400 of them |
| `doubt` | why the numbers are a guess, or empty where the model was tried |

`Model` gives more: each month, land and sea apart, and `heights()`, a table by latitude and height with the share of the year under snow. Such a table is all that a renderer would have to read. Nothing here runs per frame.

## How it works

1. **Light** for each latitude and part of the year, from orbit and tilt.
2. **Balance** of light and warmth for land and sea at each latitude. Snow and ice send light back, which makes it colder. Air carries warmth toward the poles: more if it is dense, less if the planet turns fast.
3. **Height:** air that rises gets colder by gravity over its heat capacity, and less so while its vapor condenses.
4. **Frozen or not:** each substance has its triple point and its heats, and its curves follow from these. Snow stays where a year brings more than it melts. Where the air itself freezes, as on Mars, the frost holds the ground at its own temperature.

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

`climateOf()` is coarser and takes .3 to 2 ms, and up to 10 ms for a planet that freezes over.

**The Earth proves nothing.** Eleven constants were fitted to it: warmth, light sent back, caps, snow lines and the 6 °C of the last ice age. The fit was also asked not to turn white at .97 of the light. Mars was never asked, and neither was the way back from white.

## What fails

- **Venus** gets 309 K instead of 737. Dense air sends nearly all light back here, and the greenhouse is gray, one number for all colors.
- **Titan** gets 66 K instead of 94. The greenhouse of its nitrogen and methane is missing, so its methane is frozen here and not liquid.
- **Near an edge.** If snow sent back a tenth more light, the Earth would be white. Other constants matter less, and Mars moves by less than 2 K for a tenth of any of them.
- **The share of cloud** was fitted by its brightness. The Earth gets .42, and about two thirds are seen from space.
- **A side that always faces the star,** and days that are hotter than nights without air: the light is spread over all longitudes.
- **Winds, currents, rain shadows and flowing ice** are missing, so ice follows latitude and height, and not east or west.
- **Carbon dioxide** stays as it is given. In nature rain and rock change it with the warmth.
- **Seven of 972 bodies** in the test swing or creep on after 400 years and say `settled = false`.

`doubt` names it for a body with dense air, with methane, without air, or with a side that always faces the star.

## Open

For the same light a planet can be green or white. The starting state is a cause that is given here. Whether it should be drawn, or follow from the planet's past, is open.

## Sources

The code and the constants are our own, but for what is named here.

- The balance by latitude: [North, Cahalan and Coakley 1981](https://eisenman.ucsd.edu/courses/2024-sioc224/files/north-1981.pdf), a review of such models since Budyko and Sellers.
- How much warmth the air carries, by pressure, heat capacity, weight and rotation, and the sea of 50 m and the sea ice that follow the year: [Williams and Kasting 1997](https://wwwuser.oats.inaf.it/exobio/climates/WilliamsKasting97.pdf), equation 9 and appendix D.
- The last ice age, 6.1 °C colder: [Tierney and others 2020](https://link.springer.com/article/10.1038/s41586-020-2617-x), read as an abstract. The 19 Pa of carbon dioxide for it, against 28 before industry, are common values without a source of our own.
- The search for the constants: differential evolution, after Storn and Price 1997.
