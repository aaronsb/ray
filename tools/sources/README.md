# Real stars and planets as a source

A trial: known stars near the Sun and their known planets go into the generator of star systems (`tools/system`), which draws what nobody knows. What is known stays as it is. Apart from Ray, and nothing here holds any data.

```sh
tools/sources/fetch.py ~/catalogs                         # once, to a folder of yours outside of any git checkout
tools/sources/join.py ~/catalogs                          # how well the lists fit
tools/sources/join.py ~/catalogs --near 10                # hosts within 10 parsecs
tools/sources/join.py ~/catalogs --system "Proxima Cen" | tools/sources/settle.py build-system/system > proxima.jsonl
python3 tools/sources/test.py build-system/system         # all stars in the test are made up
```

## The lists

Read on 25 December 2026:

| File | What | What the source asks for |
| --- | --- | --- |
| `hyg.csv` | [HYG 4.4](https://codeberg.org/astronexus/hyg), 119,614 stars, joined from Hipparcos, the Yale Bright Star Catalog and the catalog of Gliese | "Creative Commons Attribution-ShareAlike 4.0 International License", in its [LICENSE](https://codeberg.org/astronexus/hyg/src/branch/main/data/hyg/CURRENT/LICENSE) |
| Hipparcos, inside of HYG | Places, distances, brightness | "CC BY-NC 3.0 IGO", and the words "Credit: ESA", on the [page of ESA](https://www.cosmos.esa.int/web/hipparcos/catalogues). So no commercial use |
| `planets.csv` | [NASA Exoplanet Archive](https://exoplanetarchive.ipac.caltech.edu), composite parameters, one row a planet | No license stated, a credit is wished, on its [page of acknowledgments](https://exoplanetarchive.ipac.caltech.edu/docs/acknowledge.html) |
| `names.json` | Other names of the hosts within 10 parsecs, from the same archive, one question a host | The same |

Whether HYG may pass on the data of Hipparcos under its own license is not clear to us. **Until that is decided, nothing made from these lists is published here,** no table and no picture. The lists themselves never belong into this repository. `sources.json` beside them keeps address, edition, day, checksum, license and credit, and each system that is written out carries them.

The archive is slow at times: a question may take a minute, and the script asks again.

## Who is who

Two entries are one star only if a name says so: Hipparcos, Henry Draper, Yale, Gliese, Bayer, Flamsteed or a proper name. Place never joins anything. It only casts doubt, if a name fits and the star stands elsewhere. A host stays apart and is reported by `--doubt` if

- its names lead to two stars,
- it is star B of a pair and the entry does not say which one it is,
- two hosts claim one entry.

On 25 December 2026, of 4,877 hosts with 6,488 planets:

| | Hosts | Planets |
| --- | ---: | ---: |
| One star by name | 893 | 1,287 |
| In doubt | 4 | 5 |
| Not in the list of stars, mostly far and faint | 3,980 | 5,196 |

## What a value is

The form is that of `tools/system`, with more beside each value: `source`, `at` (its address), `edition`, `error` as lower and upper.

- **A limit is no value.** Most planets near us were found by their pull along our line of sight, which gives a least mass. It stands as `"mass":{"value":null,"least":1.055,...}`, and `most` is the other kind. 942 masses are of this sort. Where the archive has only a bounded mass and beside it what the pull says, the latter counts.
- **A guess of the archive is left out,** and the system says so under `left out`. It works out 3,037 masses from the radius, and many radii from the mass. The generator has its own relation for that.
- **Not known** does not appear at all.
- **Path and period** at times come from different papers. If they do not fit the mass of the star, the period stays, which is measured far better.
- **Distance:** the parallax rules, since it is measured. The archive's own distance contradicts its parallax by more than a fifth for 54 hosts, such as GJ 411 with 5.68 parsecs in place of 2.55. HYG is off as much for 35. The other values stay visible under `others`.
- **Not taken over:** the light of a star in HYG, which counts visible light only.

## Filling up

The generator keeps what is stated and draws the rest, but knows no limits. `settle.py` turns them into values first. Nothing is tried until it fits: each is one draw that is valid by the way it is made.

- **A least mass** is the true one times the sine of the angle between the axis of the path and our line of sight. One angle is drawn for the whole system, with its cosine even between 0 and 1, as for axes that point anywhere. All masses follow from it. Half of all draws lie within 1.155 times the least mass.
- **It is not drawn where it is known:** from a stated angle, from a planet of which one paper states both masses, or from a transit, which means close to 90 degrees. A planet that lies more than 10 degrees out of the plane of the others is named under `line of sight`.
- **The range ends before the draw** where a planet would weigh more than 13 Jupiters, or two neighbors would come closer than 3.5 of their mutual Hill radii ([Gladman 1993](https://ui.adsabs.harvard.edu/abs/1993Icar..106..247G)), which holds for round paths.
- **Any other limit,** such as "older than 7 billion years", is drawn evenly between it and a plain bound. The bounds are a free choice.
- **A further planet of the generator** has no room if it pulls the star harder than the faintest known one and goes around in less than 4,000 days. It would have been found. That is a rough stand-in for how well somebody looked.

Such a value goes into the generator as a stated one, with `least` beside it and `"how":"least mass, angle drawn"`. All 4,850 systems with a known distance go through, with every known value unchanged. A planet with a period but no mass gets its path from the period and the star.
