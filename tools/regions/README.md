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

- **Heights and coasts** are those of Ray's own planet of seed 1, with the share of sea that Ray draws for this body: `looks::groundOf` and `looks::seaPercent` ([ground.h](../looks/ground.h)) say it to both. Each share gives other continents, and there are files for 0, 5, 10, 20, 30, 40, 50, 60, 71, 80, 90 and 95 % ([ground-71.heights](ground-71.heights) and the others, up to 220 kB for cells of half a degree in whole meters). The nearest one counts, and `says` names both shares if they differ. Then the coasts of the map lie a little beside those of Ray. A body without a sea has no coasts, and stands for another planet, without plates. The program `tools/heights` of [Ray](https://github.com/aaronsb/ray) writes the files, and its README has the form. Each names the commit of Ray that it comes from. `--heights FILE` reads another one.
- **The climate** is that of the body, by latitude and height, from [tools/climate](../climate/README.md).
- **The classes** are those of Köppen and Geiger by warmth alone, as if enough rain fell everywhere. The climate has no rain by place, so there are no deserts and steppes, and no dry seasons. `Da` is cold land with a hot summer, where the full rule has `Dfa`, `Dsa` and `Dwa`. All tropical land is `A`. The limits, the words and the colors are the same as in Ray, which has the full rule.

A body without air, a giant and a star have no lines, and `says` tells why. A body with air whose climate is not known, for example since one side always faces the star, has its coasts and the class `land`.

`ctest` compares the areas that the lines enclose with those of the cells. They differ by less than 1 % of the globe for each class, and that is the limit.
