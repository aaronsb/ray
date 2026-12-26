# A navigator for star systems

`navigator.py` shows the bodies that [`system`](../system/README.md) prints: a table in the terminal, or a figure in light and dark. It is a sketch in Python, apart from Ray: no window, no graphics card, and nothing in Ray uses it.

![A star at the left, eleven planets in a line to the right with their moons in columns below them, and a row of pictures](../../docs/media/system-navigator.png)

The pictures in the squares come from `tools/plate`, which stands on the branch `explore/system-plates` for now.

```sh
cmake -S tools/system -B build-system && cmake --build build-system
./build-system/system 15046 | tools/navigator/navigator.py                              # a table
./build-system/system 15046 | tools/navigator/navigator.py --draw a                     # a-dark.png and a-light.png
./build-system/system 15046 | tools/navigator/navigator.py --at p13 --mode dark --draw b # a planet and its moons
python3 tools/navigator/test.py
```

It needs Python with Pillow and NumPy, and `fc-match` to find a serif font. The light picture also needs `chromium`, and `--mode dark` works without it.

## One figure for any scope

The chosen body stands at the left, what circles it in a line to the right from the inside out, and what circles those in columns below. `--at` puts another body at the left and draws the same figure again. The way back up stands in the first line. [scope.py](scope.py) knows a root, majors and minors, and nothing of planets.

- **Kinds** have a color and a hatching. Six colors do not stay apart for everybody, so the hatching and the word in the table carry the kind as well.
- **Sizes** follow the radius to the power of .4, so ten times as large is drawn 2.5 times as large, in one figure for all bodies.
- **Distances** stand on a scale above the bodies, and a line leads from each place on it down to the body in its column. The scale is true but for its cuts. The widest gap is cut out if it takes more than 40 % of the scale and squeezes others to less than 30 pixels, and torn edges show where, with the length that is missing.
- **Signs** at a body: its axis with an arrow for the way the near side moves, or a small triangle if it always turns one side to what it circles, and a second ring if air can stay.
- **Rings** lie around a body, half of each behind it and half before it. They lean with its equator, and their edges are true in radii of that body. The hatching says ice or rock. A ring that lets more than 90 % of the light through keeps its edges only, and a narrow one is a single line. A ring that reaches further than 4 radii, such as a belt around a star, is named below the table and not drawn.
- **Belts** around the root are a cloud of dots between the columns of their neighbors, or behind the last one. They are lines with `kind` "belt" and the same edges as a ring, and have no column, since they have no size of their own.
- **Known and made up:** where the place of at least one planet is given, a body of which nothing is given has a dashed outline. In a system that is all made up, nothing is dashed.
- **Origin of a value:** one without a sign is given, by a person or by a measurement. `*` is drawn from the seed, `=` follows from others, and `^` marks a mass that follows from a given `least-mass` and the angle of view. Where only a limit is given and no value, it stands as `>` or `<`. `-` does not apply, and `?` says that a relation was used beyond its range.
- **Makers of the data:** if the data name their `sources`, the figure gives them credit in its last lines.

A ring is a line of the data like any body, with `kind` "ring", the `parent` it lies around, and its edges `inner` and `outer` from the middle of that body in km or au. `class` and `lets-through`, a share from 0 to 1, may be missing. It has no tilt of its own. `--at` with a ring shows the body it lies around.

`--plates FOLDER` puts pictures into the row of squares, one file `ID.png` for each body. A body without a file keeps an empty square, so pictures may come one after another. A picture with a PNG text named `guessed` gets a broken square frame, and the figure says what is guessed. `--above` puts the row over the figure.

## A long strip

A body can have a hundred others around it. No column gets narrower than 82 pixels, and if they do not all fit, the figure shows a part of a longer strip. The body at the left stays, and everything else moves as one: scale, bodies, pictures and table. Torn edges show where the strip goes on, and how many bodies lie there. `--from 3.5` begins in the middle of the fourth column. The scale holds the part in view, while sizes and heights follow from the whole strip, so nothing jumps while somebody pans. Only what shows is drawn.

A filter hands over a file with one id on a line. `--hide FILE` leaves these bodies out, and the figure says how many. `--back FILE` lets them step back: they stay in their places, but pale. The body at the left never does.

## For a window

`--width` sets the width of the figure, and the height follows. `--mode svg` writes the light one as an SVG.

`--serve` stays and draws one picture after another, for a window that pans. Each line of standard input is a JSON array with the words of a command line, and each gets one line of JSON as its answer, once all files are whole:

```
["a.jsonl", "--at", "p4", "--from", "3.5", "--raw", "/tmp/a.raw", "--map", "/tmp/a.json"]
{"done": "/tmp/a.raw"}
```

A mistake is answered with `{"error": "why"}` and ends nothing. The process ends with its input. It reads a data file again only if that has changed, and it keeps the shapes and words that it has drawn. `--raw FILE` writes the dark picture as bare bytes, four for a pixel, since a PNG takes about as long as all the rest. While panning along a hundred moons a picture then took 18 to 27 ms on a busy desktop processor.

`--turning` leaves the body at the left to a window that draws it as a ball, with its map beside it. The figure keeps room for both, and `--atlas open` or `closed` says whether that map shows. The places `globe`, `atlas`, `drawer` and `legend` of `--map` say where they go.

`--map FILE` writes what lies where in the picture, for a window that wants to know what somebody clicked:

```json
{"format": "ray.map", "version": 1, "width": 1280, "height": 756, "at": "p4", "outward": "star", "strip": null, "hidden": 0,
 "bodies": [{"id": "p4.m1", "name": "p4.m1", "kind": "moon", "parent": "p4", "around": 0}],
 "places": [{"what": "plate", "body": "p4.m1", "file": "p4.m1.png", "drawn": false, "x": 364, "y": 354, "width": 130, "height": 130}]}
```

- **`at`** is the body at the left, and `outward` the one it circles, or null.
- **`bodies`** has each body of the figure once, with the number of bodies `around` it.
- **`places`** has rectangles in pixels from the upper left corner. Later ones lie on top. `what` is body, ring, belt, name, plate, breadcrumb, torn or edge. A ring has a rectangle at each of its two ends.
- **A plate** names its `file` also if it is not there yet, and `drawn` says whether the figure holds it. `guessed` has the words of a guess.
- **`strip`** is null if all bodies fit. Otherwise it says which column the figure begins `from`, how many `columns` are in view `of` how many, how many pixels a `column` takes, and between which `left` and `right` they move. A drag by d pixels leads to `from` - d / `column`. At a torn edge stands a place named edge with its `side` and the `count` of bodies beyond.
- **`hidden`** counts the bodies left out, and those that step back have `back`.
- **A cut** (torn) has `before`, the body behind it, and `cut`, its length in meters.

## For tuning the generator

```sh
system=./build-system/system; navigator=tools/navigator/navigator.py
$system 14 > a.jsonl; $system 14 --set p3.mass=30 > b.jsonl
$navigator a.jsonl b.jsonl --draw c              # below each other, by the speed to escape
$navigator a.jsonl b.jsonl --on light --draw d   # or by another quantity
$navigator a.jsonl --by well --draw e            # one row with all values
```

Between rows of one system a line joins each body with itself, and it stands upright where nothing changed. A line of text names what came and went. `--by well` puts all bodies in one row from the deepest gravity well to the smallest, and `--by orbit` in the order of their orbits. In both, the row holds the 16 bodies with the deepest wells and says how many are left out.

## How it works

- [bodies.py](bodies.py) reads the data and is the only file that knows its form. Text from a file is shown without control characters, and an id cannot lead out of the folder of pictures.
- [painters.py](painters.py) has a figure as a list of steps with named colors, and two painters: an SVG with thin lines, and whole pixels with the font of Ray's stats plate, of which [a copy](picture_text.h) lies here.
- [scope.py](scope.py) draws the figure for any scope, and [wells.py](wells.py) the rows.

## What it does not do yet

- There is no window. The figure is a picture, and the map says what was clicked.
- A second star and orbits that are not round are not drawn.
- The rows for tuning leave out rings and belts.
- The figure needs a radius for each body and takes distance as the order along the line. Data without them, such as a family over some generations, get a table only.
- At most eight minors stand in a column, and the figure says how many more there are.

## The light at a body

`spectrum.py --serve` draws which part of the light becomes which color on the screen. It stays and draws one picture after another, as `navigator.py` does, but each line of standard input is an object. What a line leaves out stays as it was, and a line with a mistake changes nothing.

```json
{"width": 1280, "mode": "dark", "raw": "/dev/shm/x/light", "map": "/dev/shm/x/map", "body": "p12", "star": "star", "kelvin": 5747, "light": 0.986, "air": null,
 "mapping": "vegetation", "exposure": "camera", "stops": -1, "mappings": [{"name": "vegetation", "title": "Vegetation", "ranges": [],
 "bands": [{"at": 850, "width": 100, "falloff": 20, "to": 610}, {"at": 660, "width": 40, "falloff": 10, "to": 549}, {"at": 560, "width": 40, "falloff": 10, "to": 465}]}]}
```

The answer is `{"done": FILE}` once all files are whole, or `{"error": "why"}`.

| Key | What it says |
| --- | --- |
| `raw`, `draw` | the dark picture as bare bytes, 4 for each pixel, or `NAME-dark.png` and `NAME-light.png`, by `mode` |
| `map` | a file for the size of the picture and its `places`, what can be clicked: a `mapping`, an `exposure`, and `stops` as one scale whose value goes evenly from its left edge to its right one. For an editor: a `pin` is a part of a band or range that one can take hold of, with its `kind`, `number` and `side`, a `number` is a cell of the table, and `do` and `verb` are words of the line. The last place counts where two lie over each other. `scales` are the two spectra, from the left to the right in nm |
| `kelvin`, `light` | the temperature of the star, and the light at the body, where that of Earth is 1 |
| `air` | `"earth"` for the table in [air.csv](air.csv), `"none"` if there is no air, `null` if nobody knows. Then the figure shows the light of the star and says so |
| `mappings`, `mapping` | all that can be chosen, and the chosen one. A band goes to one wavelength of the screen, a range `from` two `to` two others. All in nm, and `falloff` is the slope on both sides. Of a range, the figure shows what it has room for, and a band outside of it stands in the table as beyond. A mapping that makes no sense is left out, and says why if it is chosen. `note` is a sentence below the figure. `own` adds rename and remove, `unsaved` adds save and a mark at the name |
| `drawn` | the mapping that Ray draws, `"eye"` if left out. If another one is chosen, the figure says that Ray does not draw it |

What an eye sees is filled, and everything else is lines. Each range beyond has a pattern and a color of its own. `python3 tools/navigator/spectrum_test.py` checks the program.
