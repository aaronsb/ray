# The climates of a body as lines

`regions` says where the climates of a planet or moon meet, where its coasts are, and where the snow that lasts begins: as lines of longitude and latitude, for whoever draws a globe or a map. It needs no graphics card and takes about .15 s for a body.

```sh
cmake -S tools/regions -B build-regions && cmake --build build-regions && ctest --test-dir build-regions
build-regions/generator/system - --with climate < tools/system/kept-190.jsonl | build-regions/regions p12
```

It reads the bodies as [tools/system](../system/README.md) prints them with their climate, and writes one JSON object.

| Key | What it holds |
| --- | --- |
| `body` | The name of the body |
| `outlines` | Borders between two classes on land |
| `coasts` | Borders between a class and the `sea` |
| `snow` | The edge of the snow that stays all year, on land, between `snow` and `bare` |
| `poles` | For `coarse` and `fine`, the class at the `south` and at the `north` pole |
| `classes` | `letters`, `words`, `color` and the `share` of the whole surface, from 0 to 1. The sea is one of them and comes first, the others follow from cold to warm. `warmth` says where a class stands between the coldest at -1 and the warmest at 1, the same for all bodies |
| `says` | Short sentences for a figure: what stands in for what, what is not known, and why the poles are warm if the axis leans by more than 54 degrees |
| `reasons` | The same at more length |

`outlines`, `coasts` and `snow` each have a `coarse` and a `fine` set of lines. A line has the class on its `left` and on its `right` as one goes along it with north above, `closed`, and `points` as pairs of degrees east and north. Every border is there once. Lines end where three classes meet and at the date line, and the last point of a closed line is its first. Two points are at most 5 degrees apart, so a globe may join them by straight lines.

To fill a region, note that a line around a pole is not closed: it runs from one side of the map to the other. `poles` says what lies beyond it.

## What stands in for what

- **Heights and coasts** are those of Ray's own planet, seed 1 with plates, for every body with ground. The build works them out once, in cells of half a degree, which takes about a minute of one core. `--heights FILE` uses or makes another file, in the form that [worldmap](../worldmap/README.md) reads.
- **The climate** is that of the body, by latitude and height, from [tools/climate](../climate/README.md).
- **The classes** are those of Köppen and Geiger, by the rule in `classOf()` of [climate.cpp](../../src/parametric/land/climate.cpp), as if enough rain fell everywhere. The climate has no rain by place, so there are no deserts and steppes, and no dry seasons. `Da` is cold land with a hot summer, where the full rule has `Dfa`, `Dsa` and `Dwa`. All tropical land is `A`. Words and colors come from [koppen.txt](../worldmap/koppen.txt).

A body without air, a giant and a star have no lines, and `says` tells why. A body with air whose climate is not known, for example since one side always faces the star, has its coasts and the class `land`.

`ctest` compares the areas that the lines enclose with those of the cells. They differ by less than 1 % of the globe for each class, and that is the limit.
