# Kinds of planets, and how often they come out

25 December 2026, generator version 4. The counts are of planets and moons in 10,000 systems:

```sh
./build-system/system --queries tools/system/kinds.txt --seeds 10000 --most 0 --with climate
```

A kind is a query on values ([kinds.txt](kinds.txt)), and all its limits are free choices. Nothing in the generator knows the names.

| Kind | Bodies | What holds it back | Against what is seen |
| --- | ---: | --- | --- |
| ice | 42,261 | | |
| ice-giant | 5,619 | | |
| desert | 4,574 | nearly all are hot or frozen. Where water may be liquid there are 9, for the row `ice` always leaves a rocky planet some water | |
| hull | 2,034 | | |
| continents | 1,682 | | no survey sees seas yet |
| frozen | 988 | | |
| ocean | 811 | none is deep and warm: planets with much ice stay beyond the frost line, since none moves inward | |
| lava | 532 | | |
| lakes | 366 | only of water. How much methane there is, as on Titan, the row `sea` does not say | |
| giant | 363 | the odds in the row `mass` | |
| iron | 36 | the row `iron` spreads by .06 around .325, and no blow takes rock away | [Adibekyan and others 2021](https://arxiv.org/abs/2102.12444) find a group of planets with more than about half iron among 22. That is no rate |
| hot-giant | 9 | the same odds, a tenth as high inside the frost line | 14 giants within .1 au of 1,674 stars of class F, G and K, .8 %. [Wright and others 2012](https://arxiv.org/abs/1205.2273) find 1.2 % ± .4 within 10 days |

**Bare rock without air** is none of the twelve, and there are 16,699 such bodies.

**Worlds rich in carbon never come out:** no row says how much carbon a star has. They should be very rare. Of 849 stars like the Sun only four come near as many atoms of carbon as .8 for each of oxygen ([Brewer and Fischer 2016](https://arxiv.org/abs/1608.06286)).

## Values that are missing

| Value | From | For |
| --- | --- | --- |
| `dust` | air, wind, water | haze and dunes |
| `cloud-tops` | `balance` | the look of giants |
| `rain`, `basins` | warmth, sea, relief | lakes at heights of their own |
| `heat-below`, then `ice-shell` and `surface-age` | age, rock, tides | ice worlds with a sea below, and craters |
| `mantle-lost` | a rare blow, drawn | iron worlds. It would change bodies of plain seeds |
| `carbon-oxygen` | drawn for the star | carbon worlds |

**The climate reaches few bodies.** In 2,000 systems 122 of 4,963 solid bodies with air have one. The others lack it because one side always faces the star (1,450), because of the greenhouse of methane (1,380), because nobody knows how much methane or ammonia lies there (1,425), or because the air is above 2 bar (583). Of the 686 where water may be liquid by the light, 632 always turn one side to their star.
