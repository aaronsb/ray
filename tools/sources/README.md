# Real stars and planets as a source

A trial: known stars near the Sun and their known planets go into the generator of star systems (`tools/system`), which draws what nobody knows. What is known stays as it is. Apart from Ray, and nothing here holds any data.

```sh
tools/sources/fetch.py ~/catalogs                         # once, to a folder of yours outside of any git checkout
tools/sources/join.py ~/catalogs                          # how well the lists fit
tools/sources/join.py ~/catalogs --near 10                # hosts within 10 parsecs
tools/sources/join.py ~/catalogs --system "Proxima Cen" | build-system/system - > proxima.jsonl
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

- **Only what was measured is stated.** Most planets near us were found by their pull along our line of sight. That gives the mass times the sine of an angle, and it stands as `least-mass`, not as a mass. 942 planets have nothing better. The generator draws the angle.
- **The angle** stands as `view` where the archive has it, 90 degrees for edge-on, and `transits` says that a planet passes before its star. Two masses of one planet would tell the angle as well, so both stand only if one paper gives them. Of 452 such planets that holds for 124.
- **A limit** is `"value":null` with `least` or `most` beside it.
- **The seed** of a star comes from its name, so that each has dice of its own for what nobody knows.
- **How well somebody looked** for planets is not in the archive, so nothing is said about it.
- **A guess of the archive is left out,** and the system says so under `left out`. It works out 3,037 masses from the radius, and many radii from the mass. The generator has its own relation for that.
- **Not known** does not appear at all.
- **Path and period** at times come from different papers. If they do not fit the mass of the star, the period stays, which is measured far better.
- **Distance:** the parallax rules, since it is measured. The archive's own distance contradicts its parallax by more than a fifth for 54 hosts, such as GJ 411 with 5.68 parsecs in place of 2.55. HYG is off as much for 35. The other values stay visible under `others`.
- **Not taken over:** the light of a star in HYG, which counts visible light only.

## Filling up

That is the work of the generator, see "Real stars and planets" in [its README](../system/README.md). What is stated here stays, and it draws the rest.

All 4,850 systems with a known distance go through, with every value unchanged. For 659 the generator names a conflict: the star is older than it can get. It knows only stars in their main life, and 206 of these are more than twice as wide as the Sun. For the others the stated age is longer than its rule allows for that mass. For 61, all of them that wide, it draws a planet that would lie inside of the star.
