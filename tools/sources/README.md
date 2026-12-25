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

| File | What | License |
| --- | --- | --- |
| `hyg.csv` | [HYG 4.4](https://codeberg.org/astronexus/hyg), 119,614 stars | CC BY-SA 4.0. It holds data of Hipparcos, which ESA gives under CC BY-NC 3.0 IGO |
| `planets.csv` | [NASA Exoplanet Archive](https://exoplanetarchive.ipac.caltech.edu), composite parameters, one row a planet | None found. The archive [asks for a credit](https://exoplanetarchive.ipac.caltech.edu/docs/acknowledge.html) |
| `names.json` | Other names of the hosts within 10 parsecs, from the same archive, one question a host | The same |

`sources.json` beside them keeps address, edition, day, checksum, license and credit, and each system that is written out carries them. The lists do not belong into this repository. The archive is slow at times: a question may take a minute, and the script asks again.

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

- **A limit is no value.** Most planets near us were found by their pull along our line of sight, which gives a least mass. It stands as `"mass":{"value":null,"least":1.055,...}`, and `most` is the other kind. 927 masses are of this sort.
- **A guess of the archive is left out,** and the system says so under `left out`. It works out 3,037 masses from the radius, and many radii from the mass. The generator has its own relation for that.
- **Not known** does not appear at all.
- **Distance:** the parallax rules, since it is measured. The archive's own distance contradicts its parallax by more than a fifth for 54 hosts, such as GJ 411 with 5.68 parsecs in place of 2.55. HYG is off as much for 35. The other values stay visible under `others`.
- **Not taken over:** the tilt of a path against our line of sight, which is not the tilt that the generator means, and the light of a star in HYG, which counts visible light only.

## Filling up

The generator keeps what is stated, but knows no limits. `settle.py` asks it for one seed after the other and takes the first where each mass keeps its limit, between the least and four times as much, and where no drawn planet pulls its star harder than the faintest known one. Such a planet would have been found too. It holds only for periods below 4,000 days, and the bound by the faintest known planet is a rough stand-in for how well somebody looked.

For tau Ceti none of 20,000 seeds fits. Its three planets are disputed as well.
