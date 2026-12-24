# The standpoint classification map

`worldmap` draws one sheet for a world, or for several side by side: a map of what it is like to stand at each place, a map of the heights, how much of the surface lies at which height, the share of each class, and a legend. For the Earth and worlds like it the classes are those of Köppen and Geiger. It needs no graphics card and takes a few seconds.

```sh
./build/worldmap sheet.png --seed 1
./build/worldmap sheet.png --seed 1 --seed 1 --sea 0.7 --landforms plates
./build/worldmap sheet.png --scene scenes/planet/planet.scene --heights earth.map --name "The Earth"
./build/worldmap sheet.png --heights earth.map --heights earth.map --climate other.map --name "The Earth by another tool"
```

`--seed`, `--scene` and `--heights` each start a world. A scene brings its landforms and its sea along. `--landforms plates` gives the planet continents and floors of oceans, from plates that follow from its seed. `--landforms earth.map` takes the heights from a file, and the planet adds finer detail to them. `--sea` puts a share of Ray's planet under water. Without it `plates` have 71 %, a file has its sea at height 0, and today's land has none. `--save` writes its heights and its sea to a file, so that another tool can work out a climate for it. Heights in that file count from the sea. `--climate`, `--classes`, `--landforms`, `--sea`, `--save`, `--name` and `--note` belong to the world before them. Without `--climate`, the climate comes from the rule in [climate.h](../../src/parametric/land/climate.h). That rule is simple, and it misses the real Earth by up to 9 points of a group's share.

The shares also go to the output, one a line with tabs between: the world, `group` or `class`, its letters, percent of the land, and words. The line `level` gives the height of a sea that `--sea` made, and `start` a valley to begin in, on land from another source than today's. The line `known` says how much of the land the climate knows. Shares are of that part.

## A map from another tool

A map is a file with a few lines of text and then numbers:

```
ray-map 1
size 720 360
from -180 -90
step 0.5
unknown -9999
fields height sea warmth swing rain summer
data
```

`size` is the number of cells to the east and to the north, `from` the longitude and latitude of the south-west corner, and `step` the width of a cell in degrees. After the line `data` come 32-bit floats, lowest byte first. Each field is a whole grid, in the order named, with rows from south to north and cells from west to east. A map may cover a part of the world. Places without a height are left blank on the sheet and do not count as land, but the wind of our rule for the climate takes them for flat land. `step` may be rounded: a map that goes around the world, or from pole to pole, gets the exact step. Means over cells of a thousand kilometers can differ on the two sides of the back of a map, which moves the rain of our rule by about 1 mm a year. `unknown` is the value of a cell that is not known, and can be left out. A line may start with `note`, for people.

| Field | What it holds |
| --- | --- |
| `height` | Meters above the zero level of the world |
| `sea` | The share of the cell that is large water, 0 to 1. Without this field there is none |
| `warmth` | Mean of the year in degrees Celsius, at the `height` of the same file if it has one |
| `swing` | Warmest less coldest month, in degrees |
| `rain` | What falls in a year, melted, in millimeters |
| `summer` | The share of the rain in the warmer half of the year |
| `class` | A number from a table of classes, 0 or more |

A climate has either the four numbers from `warmth` to `summer`, or `class`. With NumPy, for an array of fields, rows and columns:

```python
with open("earth.map", "wb") as f:
    f.write(header.encode() + fields.astype("<f4").tobytes())
```

## Other classes

A world where methane falls, or where nothing does, brings its own table. The line `classes titan.txt` in the climate names it, next to the map, and `--classes` names one by hand. [koppen.txt](koppen.txt) is the table for the Earth. It numbers the classes of [Peel and others 2007](https://hess.copernicus.org/articles/11/1633/2007/hess-11-1633-2007.pdf) from 1 to 30 as the map of [Beck and others 2018](https://doi.org/10.1038/sdata.2018.214) does, so such a map can be read. Its words are the names of the classes after Peel and others, shortened, and in part put in other words, such as "wet" for "without dry season". Its colors are our own, because the files of that map state no license. Its lines are:

- `title` and what the legend is called
- `group`, letters, red, green and blue from 0 to 255, and words
- `class`, its number in the map, letters, the letters of its group, red, green and blue, and words

A line that starts with `#` is skipped. Such a world gives the number of the class for each cell. The program works out classes by itself only for Köppen and Geiger's.
