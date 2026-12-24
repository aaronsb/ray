# Figures of clouds

The numbers behind the clouds of the planet, for [ADR-025](adr/ADR-025-clouds-of-all-kinds.md). Heights, shares and depths belong to our simple weather, and the substances to Ray.

## Where the numbers come from

| What | Value | Source |
| --- | --- | --- |
| Bases of high and middle clouds, km | Polar 3 to 8 and 2 to 4, temperate 5 to 13 and 2 to 7, tropical 6 to 18 and 2 to 8 | [WMO](https://cloudatlas.wmo.int/en/some-useful-concepts-levels.html) |
| Top of the weather, km | 8 at the poles, 18 in the tropics | [Stull](https://www.eoas.ubc.ca/books/Practical_Meteorology/prmet102/Ch06-clouds-v102b.pdf), table 6-1 |
| Slope of a warm front | 1 in 150 here, 1 in 200 and 1 in 300 in sources | [Wikipedia](https://en.wikipedia.org/wiki/Warm_front), [Stull](https://www.eoas.ubc.ca/books/Practical_Meteorology/mse3/Ch12-Fronts.pdf) |
| Optical depth | Thin below 3.6, thick above 23 | [ISCCP](https://isccp.giss.nasa.gov/analysis/climanal7.html) |
| Storms and fronts | Most cells 50 to 100 km ahead of the front at the ground, and twice as many on days with a cold front. Of the days with storms, 20 to 40 % have a cold front in Germany | [Pacey and others 2023](https://nhess.copernicus.org/articles/23/3703/2023/) |
| Share of each kind | In the record | [Li and others 2015](https://doi.org/10.5194/acp-15-519-2015), tables 1 and 2 |
| Kinds by latitude, from ships | Below | [Warren and others 1988](https://www.osti.gov/servlets/purl/5415329), figure 11 |

**Chosen by eye:** the optical depth of each kind, the width of a cold front, the distances ahead of a warm front, and the shares in each state, set so that the sums fit.

Also by eye, on pictures of storms:

| What | Values | Where |
| --- | --- | --- |
| When a heap is lit as a tower | Optical depth along the light from 35, fully at 90 | `clouds.glsl` |
| Dark base and inner side of a tower | The base loses .65 of the light from around, the inner side .85 of that, from depth 4 to 40 | `clouds.glsl` |
| Light below a sheet | .7 of the sunlight spreads, and fades with .11 for each unit of depth in the sheet and .12 in the heap | `clouds.glsl` |
| Lit tops seen from above | From eye heights of 9 to 16 km | `clouds.glsl` |
| Row of a storm | Towers .44 of its height apart, with a reach of .24 to .36 of it, the highest 1.3 km above the anvil | `high_clouds.cpp` |
| Bubbles | The largest reach some .06 to .12 of the height, each next size .34 to .54 of the last | `high_clouds.cpp`, `compose.h` |
| Anvil | Up to 8.7 heights long, in 9 streaks in a line and 12 elsewhere | `high_clouds.cpp` |
| Bank below a family | Five heaps by shape, 1,100 m apart in three rows | `high_clouds.cpp` |

## Over the sea

The rule for kinds takes the share of sea around a place. With sea everywhere it gives, in percent and against the satellites of Li and others: high clouds 28 (27), altostratus 8 (10), altocumulus 9 (10), stratus and stratocumulus 37 (34), cumulus 16 (13), nimbostratus 5 (6), cumulonimbus 1 (1).

## Substances

| Substance | Values | Source |
| --- | --- | --- |
| Drops, ice | They absorb nothing. Lobes as in `suspension.h` | By eye. Drops keep the values cumulus had |
| Dust as on Mars, `weather-dust.scene` | Lobes .889 and .094, share .743, and .975 of the light goes on, at 650 nm | [Chen-Chen and others 2019](https://arxiv.org/abs/1905.01074). Green and blue by eye |
| Fresh soot, `weather-smoke.scene` | A quarter of the light goes on | [Bond and Bergstrom 2006](https://www.cfa.harvard.edu/hitran/HITRAN2012/Aerosols/papers/bond_aerscitech_2006.pdf) give .20 to .30. Color and lobe by eye |

## By latitude

By latitude the test compares with ships on the ocean, September to November, read off a figure by eye. The test takes the mean of five skies. Two gaps stay on purpose. Stratus and stratocumulus at 60 degrees south cover 17 % against 62, since they are clouds of the sea. High clouds at the equator cover 37 % against 12, since ships only see what lower clouds leave open, and satellites find up to [70 %](https://espo.nasa.gov/oib/node/16300) there.
