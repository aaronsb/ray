# A command line over a generated system

[WALK.md](WALK.md) leads through it in seven steps.

`ray_line` is the program. It holds a system that [`system`](../system/README.md) has generated, and everybody talks to it in lines of text: somebody at a terminal, a script, the navigator's window, another program. It is a trial, apart from Ray's build.

![Two pictures of the navigator's window: the system of seed 190 with the menu of p12, and p4 with its moons](../../docs/media/command-line-navigator.png)

```sh
cmake -S tools/line -B build-line && cmake --build build-line
./build-line/ray_line 190                                  # alone, in the terminal
./build-line/ray_line 190 --navigator                      # with the window of the navigator
./build-line/ray_line tools/system/kept-190.jsonl --navigator --shown p12 # with Ray after go p12 coast
printf 'at p4\nup\nstate p4.mass 2 jupiter\n' | ./build-line/ray_line 190 --json
ctest --test-dir build-line
```

It needs Qt 6 with Network and Widgets. The navigator also needs what [its figures](../navigator/README.md) need. Ray is taken from `build/ray`, or from where `--ray` says.

## Words

| Word | What it does |
| --- | --- |
| `at BODY`, `up` | look at a body, or at what it circles |
| `state BODY.PROPERTY VALUE` | state one value, and what depends on it follows |
| `why BODY.PROPERTY` | where a value comes from. `why p12.map` says what the map of its surface is based on |
| `snapshot [BODY] [> FILE]` | the figure of a body as things are now, between the lines |
| `picture [BODY]` | a body large, as it looks from space. `--plate` names the program that draws it, and it comes into the history when it is ready |
| `seed NUMBER`, `load FILE`, `keep FILE` | another system, one from a file, or this one into a new file. The kept ones have short names: `load 1797`, `load 190`, `load kinds` for one made-up planet of each kind, and `load sun` for our own system |
| `sort well`, `sort orbit` | the order of the table |
| `filter [CONDITION ...]` | let the bodies step back that do not meet all of them. Alone, it takes the filter away |
| `pan COLUMNS` | move along a figure that does not fit |
| `undo` | take back the last change |
| `show [NUMBER]` | all that an answer holds, by the number behind it, or the last one that has more to say |
| `list [WHAT]` | what is here: what circles the body, or `places`, `systems`, `settings`, `mappings`, `changes`, `scenes`, `history`, `commands`. With a body, what circles that one |
| `tree [-a] [BODY]` | all that is below a body, indented by what circles what |
| `grep TEXT` | the bodies with a text in their name, kind or class, or in what they have |
| `go BODY PLACE` | send Ray to a place on a body with ground, also by latitude and longitude: `go p12 31.5 N 14 W`, and with `orbit` behind it 5,000 km above that place |
| `set [NAME VALUE]` | how the navigator looks and what it tells Ray, kept for the next time |
| `mapping NAME CHANGE` | change which light becomes which color, or `copy`, `save`, `rename` and `remove` one |
| `navigator` | open a window. There can be several |
| `ray COMMAND` | a command of Ray |
| `where` | the body one looks at, with the way to it: `/p4/m1` |
| `values [BODY]` | all values of a body, and where each comes from |
| `help [WORD]`, `quit` | |

- **A word that lacks something asks for it.** `state` asks for the body, the property and the value, and the first letters are enough for an answer. A click on a body answers as well. An empty line or Escape ends the question.
- **An empty line repeats** the last command. Tab completes words, bodies, places, properties, settings, conditions of a filter, and files folder by folder. If there are several, it shows them. In the window, the rest of a word stands in gray behind the cursor as soon as only one fits, and Tab takes it. There, the answers to a question can be clicked.
- **Short names go from where one is.** At `p4`, `at m1` means `p4.m1`, `why water` is the water of `p4`, and at `p12` `go coast` is its coast. `.` is the body itself, `..` what it circles, and `/` goes on from there: `at ../p12`, `why p4/m1.mass`. A whole name means the same everywhere and comes first. If a short name fits twice, the line says so and does nothing. The prompt shows where one is, such as `p4 >`, and nothing at the star.
- **The history is a script.** Clicks and answers stand in it as whole commands.
- **Ray's own commands** go through one door: `ray turn 90`. A word that is not one of the above also goes there by itself, such as `scene NAME`, which starts Ray. So neither side has to ask before it takes a new word.
- **A stated value overrules its cause.** The answer names what it no longer follows from, and what else changed for this body and for the one that Ray shows.
- **Names from Unix** stand for words of ours: `ls` for `list`, `cd` for `at` (alone, it goes to the star), `pwd` for `where`, `cat` for `values`, `man` for `help`, `history` for `list history`, `exit` for `quit`. The history shows what was typed, and a script gets the full word. `clear` is a word of Ray, and so is `find`, which searches its source there as `ray find`. Ctrl+L empties the view of the history, and nothing else changes.
- **A list can be clicked.** Each row of `list` stands for a command, such as `at p4` or `load 1797`. Its names are those that Tab offers for the same thing.
- **A tree** gives a line to each star, planet, moon from 1,000 km in radius, and ring that takes a tenth of the light. Smaller ones are one line with their number, and a click there or `tree -a` spells them out. The large moons of the Sun begin at 1,350 km, and the next smaller one has 790.
- **A search** such as `grep ice`, `grep ring` or `grep liquid` says where it found the text and hides nothing. It ignores the filter.
- **Many systems at once:** `find class=rock air sea<.2 warmth>270` looks through the seeds from 1 to 1,000, and `find 5000 lakes` through more. The conditions are those of a filter, and `star.class=G` asks about the star. A row of the answer leads to that body in its system, as `seed 65 p10`. [kinds.txt](../system/kinds.txt) gives names to conditions, such as `lakes`, and `find kinds` counts them all.
- **A filter** has conditions such as `class=ice`, `mass>1` and `air`, in the usual unit of a value. A name alone means that a body has some of it. A word such as `ice` finds `ice and rock` too, unless a body has just that word. The table leaves out what the filter holds back.
- **Filter and position belong to the view.** Everybody sees the same, and `undo` leaves them alone.
- **A snapshot stays as it was.** `snapshot p4`, `state p4.mass 30`, `snapshot p4` leaves before and after below each other. The picture stands between the lines in a terminal that knows [kitty's graphics protocol](https://sw.kovidgoyal.net/kitty/graphics-protocol/), which the program asks for at its start. Elsewhere come a table and the path of the file. The files last as long as the program, unless `> FILE.png` keeps one.
- **A script** ends with code 1 if anything in it was refused.

## Who holds what

- `ray_line` holds the seed or file, what was stated, the body one looks at, the order and the history. It runs the generator for each change.
- The navigator holds nothing. It sends `at p4` for a click on "near" at p4, and draws what it then hears. So two windows show the same, and one that opens later stands where the others do. `tools/navigator` draws the figure, and `--plates FOLDER` names pictures for its squares, one `ID.png` for each body. They may arrive later. The folder can hold one folder for each system, named by its number, and more of them for the same system in another state: `190` and `190-mass-0.6`. Each has a `system.jsonl` that says how the bodies were, and a picture shows as long as its body is like that, to 1 %. With `--plate PROGRAM` tools/plate draws the missing ones after each change, the body that Ray shows first.
- If a window or Ray ends, the rest stays, and the next command for Ray starts it again. If `ray_line` ends, its windows go with it.

## What it remembers

`~/.config/splativerse/navigator` holds what lasts from one time to the next, a name and its value on each line:

```
mode dark                # dark, light, or desktop
lines summary            # quiet, summary, or all: how much the line prints
exposure eye -1          # eye, camera or fixed, and stops
mapping near-infrared    # a file in the folder mappings
panes Figure Line        # those that are open
```

- **`set mode light`** does the same as an edit, and a control in a window sends just this line. `set` alone shows all, and `set mode none` forgets a value. The line writes the file soon after a change.
- **Two more lines, `arrangement` and `window`,** say where the panes and the window are. Qt writes them, and they are not for people. Without them all stands as at first.
- **Whoever edits the file loses nothing.** A line that is unknown or wrong is named with its number, does not count, and stays. So do remarks. An edit made while the navigator runs stays too, and counts from the next change on.
- **Ray remembers nothing.** It hears the exposure again whenever it starts and after each scene. One that does not know the three modes gets it in the older words, and the line says that it has no camera.
- **Nothing about a system stands there.** What somebody stated goes into a file with `keep`.
- **Another folder:** `--settings FOLDER`, or `SPLATIVERSE_SETTINGS` in the environment. The tests use it always.

### Mappings

A mapping says which light becomes which color, in nanometers. It is a file `NAME.mapping` in the folder `mappings` beside the settings:

```
; what follows a semicolon is a remark
(mapping near-infrared "Near infrared, compressed"
  (note "The long end stays red.")   ; a sentence for people, if you like
  (range (from 700 1000) (to 450 640)))
(mapping vegetation "As satellites see plants"
  (band (at 850) (width 100) (falloff 20) (to 610)))
```

Five come along in [mappings](mappings): `eye`, `near-infrared`, `vegetation`, `titan` and `h-alpha`. Nothing writes over them. One in one's own folder with the same name stands before them. A file with a fault is left out, and the line names the file, the line and the word. The windows get all of them as data. **They are to look at:** Ray cannot draw other light yet.

The word `mapping` changes them:

| Word | What it does |
| --- | --- |
| `mapping NAME band 1 at 860` | also `width`, `falloff` and `to`, several in a row if you like |
| `mapping NAME range 1 to 450 640` | or `from` |
| `mapping NAME add band 700 40 10 610`, `add range 700 1000 450 640` | at, width, falloff, to, or both ends of from and to |
| `mapping NAME drop band 2` | or a range |
| `mapping copy NAME [NEW]` | a copy to change |
| `mapping save [NAME]` | writes it, the chosen one without a name |
| `mapping rename NAME NEW`, `mapping remove NAME` | for one's own |

An edit of one that comes along makes a copy, such as `vegetation-2`, and that one is looked at from then on. An edit counts at once, and `save` writes `NAME.mapping`, whole or not at all. What else stands in a file stays word for word. A file with a fault, or with remarks in the mapping that would get lost, is not written, and the line offers another name. `undo` takes back each of these steps, `remove` and `save` too, unless somebody has changed the file since. What is not saved stays for the next time, as `NAME.draft` beside the mappings.

## What Ray shows

[tools/looks](../looks) turns a body into a scene file for Ray, whose own ground stands in for that of the body, and says in words what Ray cannot show. A body with a sea has the place `coast`, a dry one `surface`. A Ray whose `--forms` name `distant` with a `light` of its own and `far-lights` can draw a sky. It gets the other bodies of the system and [made-up stars](../neighborhood), and there is one more place then, `night`. Giants have the place `orbit` with such a Ray, and none with another. A Ray that lists `bare` and `ice` for `planet` leaves out the plants where no water is liquid. `--plate` unrolls the bodies that look larger than a point. `go p12 coast` starts Ray with that file, or opens it in the Ray that runs. `--shown p12` names the body whose values are told after a change before anybody went to one.

After each change of the system the scene is made again. If it is another one and Ray shows p12, Ray loads it, which takes about ten seconds. If only the light and the air changed, the line asks Ray for the address of its camera first (`copy-address`) and sends the camera back there (`goto`), so somebody stays where they stand, but has to press F7 again to walk. A Ray whose `--help` names `--walk` is started with it, and one can walk and fly there at once. If the ground changed too, the camera goes to the last named place. Several changes while Ray loads are one.

**Any place on a body** can be written as `31.5 N 14 W` or as `31.5 -14`. `list places` and Tab have the last eight of a body. Its hour follows from the same rule as that of the coast: the morning when the sun stands 10.4 degrees high there, and for the orbit 31.1 degrees, or as near to that as it gets on that day. Where that hour would give Ray a wrong light, it is another one near by ([looks](../looks/README.md#one-star-at-every-hour)). On the ground one looks toward the sun, or on a moon toward its planet if that is up. Where the sun does not rise on that day the picture is dark, and the line says so. From the orbit one looks straight down with north above, as on the map.

Only Ray knows the height of the ground, and it says how far an address of `goto` lies below it. So the line sends the camera 1,000 m below the zero level first, then to 500 m below the ground, where the answer has one more digit, and then to 2 m above the ground. If Ray says that there is sea, the camera stops 30 m above the water, and the line says so. A Ray that says nothing leaves it at 9,000 m. After a change of the light somebody stays where they stand, as anywhere.

Another system (`seed`, `load`) leaves Ray as it is, until `go` names a body of it.

## The window

**A body at the left of the figure is a ball that turns.** Pull it and it goes with the hand. In place of the cross hatching it shows the regions of its climate, its coasts, the edge of the snow that lasts, and lines of latitude and longitude. Giants show their bands. Beside it lies its whole surface in the [Equal Earth projection](https://en.wikipedia.org/wiki/Equal_Earth_projection), which keeps areas true, so the share of a region can be seen. A line on that map marks what the ball shows, a place below the pointer shows on both, and a click or a pull on the map turns the ball there. Rings are surfaces of their own.

The map is a drawer with a handle. It is open for a body that nothing circles, and closed for one with others around it, until somebody decides otherwise: `set atlas closed` and `set atlas-with-others open` do the same as the handle. Below it stand the regions with their share of the surface, from cold to warm: blue for cold, orange for warm and gray between, the same for all bodies. So the sea has no color of its own. A few short sentences say what all this is based on, and `why p12.map` says it at more length. The program [regions](../regions/README.md) works it out from the climate of the body. The heights are still those of Ray's own planet for every body with ground, and how dry a place is, is not known. A body without air has no regions, and none are made up.

[globe.h](globe.h) holds the ball and the map and knows no window, and [ball.h](ball.h) puts them into the figure.

**A click on a body in the figure keeps a card about it**, the same as in the orbits, with the places to go to. A click on the ball or on the map also names the place there, and `surface` and `orbit` then lead to it. The path in the first line and the sign for the way up lead there at once, and while the line asks for a body, a click is the answer. Esc or a click beside the card closes it.

A figure that does not fit can be pulled along with the mouse, or moved with the wheel turned sideways or with Shift.

It opens with the figure above and the line below, and the border between them can be dragged. A right click offers what one can do with a body, and under "Panes":

- **Values** shows the values of the body one looks at, the best known and the stated ones first, and the others after "more". A click on one asks why. While it is open, the figure of a body that nothing circles leaves out its table of values.
- **Move them about** gives each pane a bar to drag it by: to another side, onto another pane as a tab, or out of the window.
- **All on the desktop** takes every pane out at once and leaves the line in the window. The same again brings them back, and "As at first" does so from anywhere.

**`set size 1.5`** makes the letters and figures of the window larger, from 1 to 3 in steps of a quarter, and the line remembers it. Ctrl and +, Ctrl and - and Ctrl and 0 do the same, and so does Ctrl with the wheel over the line. Without the setting the size follows the screen: 1.5 on one with 130 pixels per inch or 2000 pixels of height at a scale of 1. A figure is drawn for its size, and where the pane is too narrow for it, the window grows, and the pane scrolls once the screen is full. All text has one size, and a heading twice that. In between whole sizes the letters have smooth edges, since their stems would be uneven otherwise. Ray's own window stays as it is. In the code, `letters::font()` and `letters::unit()` in [letters.h](letters.h) know the size.

**One pane is the active one, and it alone gets the keys.** A click into a pane or on its tab makes it so, and F6 changes between the line and the pane that was active before it. The active pane has a rule along its top edge and the accent color. In the others the accent is gray: the underline of the tab, the marks in the figure, the prompt and its cursor. A refused command keeps its color. In the system and light panes the arrows move a figure that does not fit. "State a value" in a menu makes the line the active one, since it asks for something to type. [active.h](active.h) does this for all panes alike.

**system**, **light** and **orbits** at the top are panes that lie behind each other. The light pane shows how the light of the star becomes a picture, at the body one looks at, or at the one that Ray shows while no planet is chosen, with the mappings and the exposure of [the settings](#what-it-remembers) to click on. A click sends `set mapping vegetation`, `set exposure camera 0` or `set exposure eye -1.5`, and dragging along the stops sends one line at the end. [spectrum.py](../navigator/README.md) draws it, only while somebody sees it. One can take hold of a mapping there: of a band at its middle, its edges and its corners, of its end above, and of both ends of a range. A label at the hand says the wavelength or the width, and the colors follow at once. The numbers in the table can be typed, and the words at the upper right are those of [the line](#mappings). The line hears one command when the hand lets go. A mark at the name says that it is not saved. Ray hears of the exposure alone and goes on drawing what the eye sees, and the pane says so when another mapping is chosen.

The orbits pane ([orbits.h](orbits.h)) shows the system in space, with the axes of Ray: x to the right, y up, z toward the viewer.

| With the mouse | What happens |
| --- | --- |
| drag | the view spins |
| wheel | it zooms toward the pointer, and back until the whole system shows |
| Shift and drag | it moves in the plane of the picture |
| Ctrl and drag | it moves along the plane of reference, x and z |
| point at a body | a card says what one asks for first, with the signs of the figure: `*` for drawn, `=` for what follows |
| click on it | the card stays and offers the places to go to: `near` sends `at p12`, and the moons come up on the way. `picture` draws the body large. The others are those that `go` knows. Esc or a click beside it closes the card |
| Ctrl and click on a body | it zooms to the body with what circles it. If that shows already, or nothing circles it, the body itself fills the view |
| Shift and click, anywhere | it zooms out one step: from a body to what circles it, then to what circles its parent, and so on until all shows. It begins at the body below the pointer, or else at the one in the middle |
| right click | what one can do with the body |

The words at the top turn the view to a side, switch between `ortho` and `perspective`, and between two scales. In the true one the outer planets leave no room for the inner ones. In the even one the orbits stand in equal steps, and each keeps its shape and its lean, so two of them may seem to cross that do not. In the true scale the cells of the grid are round in au, or in km around a planet, and a label says how large they are. In the even one dashed rings stand at round distances, bent like the orbits. The view opens on the main group of orbits, so one body very far out does not make the others small. Signs around the main group point to the center of the galaxy, to the three brightest stars and to the three nearest, each with its distance, and among the moons of a planet to its star. An arrow leads up or down too, so it is short where it points toward the viewer or away, and then a circle with a dot or a cross. A sign moves aside for whatever it would cover, and is left out without room. **The stars around are made up** ([neighborhood](../neighborhood/README.md)), and a real star such as the sun has none here. A belt is a cloud of 600 dots, a sample that follows from the seed. A click on a dot keeps the card of the belt, and `at b1` shows it whole. What lies below the plane of reference is drawn fainter. A body is a sign of a fixed size until its true size, beside the orbit next to it, is larger. The bands of a giant are circles of latitude, and a ring lies above the equator, so both turn with the view. **The data do not say where a body stands, nor which way its orbit and its axis lean.** The generator makes these up from the name of the body, the same each time, and prints them ([Where the bodies stand](../system/README.md#where-the-bodies-stand)). The pane draws what it is told and makes nothing up.

**While Ray loads,** a strip above the history says so and counts the seconds, since Ray's own window says nothing then. It is empty again once Ray shows the scene, and says for a while if Ray refused it or ended. Without a window the line says it in words. Several changes in a row are one load. The line tells it as `{"changed":"loading","to":{"of":"p12","for":0}}`, and at the end with `"done"` in place of `"for"`: `"shows"`, `"refused"`, or how Ray ended.

Qt's docks do this, and the arrangement is remembered. Each pane is a view that sends lines ([panes.h](panes.h)). Ray's picture stays a window of its own, since Ray is a program of its own.

## How much shows

Each command is an entry in the history. A long answer is a summary there, such as `star G to K, p12 light 0.99 to 0.13, water frozen   190 more`, and in the window a caret opens the rest: a table of what changed, with the bodies that matter first. In a terminal the summary ends with `show 12`, which prints it. What a pane does has an entry too, with the name of the pane in front. While a hand drags something, that entry changes, and settings from one pane in a row are one entry.

`set lines` says how much shows, and a right click on the history does the same:

| `set lines` | What shows |
| --- | --- |
| `quiet` | what somebody typed, with its answers, and faults |
| `summary` | also what the panes did, if nothing else is set |
| `all` | also how the view moved, and in a terminal every answer whole |

A script, or `--json`, gets every answer whole in any case.

## Over the socket

A line that a pane sends begins with `@` and its name: `@light set exposure camera -1`. The line cuts that off, and the entry says that nobody typed it.

`--socket FILE` says where others can connect. Without it, the file lies in the user's runtime folder, and only that user can open it. In go lines of text, the first of which may be `hello NAME`. Out comes one JSON object on a line for each change:

```json
{"now":{"settings":{"mode":"dark"},"mappings":[],"seed":"190","at":"star","sort":"well","filter":"","passing":null,"from":0,"stated":{},"about":[],"bodies":[],"history":[],"prompt":"","asks":"","options":[],"worlds":{"p12":["coast","orbit","home"]},"signs":[],"paints":false,"plates":"","running":false,"loading":{},"shown":""}}
{"line":"at p4","from":"navigator"}
{"changed":"at","to":"p4"}
{"prompt":"state which body?","asks":"body","options":["star","p9"]}
{"said":"p4.mass: 0.03571 earth, drawn -> 2 earth, stated","from":"terminal"}
{"refused":"There is no body p99.","from":"terminal"}
{"picture":"/tmp/.../1-p4-dark.png","of":"p4","text":"the same as a table"}
{"said":"Ray has crashed.","from":"ray"}
{"ray":"any line of Ray's output, which neither the terminal nor the window shows"}
```

Around all that a command says stands its entry, once when it begins and once when it is done. `now` has the last 400 of them as `entries`:

```json
{"entry":{"id":2,"by":"","command":"state star.mass 0.6 sun","done":false},"from":"terminal"}
{"line":"state star.mass 0.6 sun","from":"terminal"}
{"said":"star.mass: 3.306e+05 earth, drawn -> 1.998e+05 earth, stated\n...","from":"terminal"}
{"entry":{"id":2,"by":"","command":"state star.mass 0.6 sun","done":true,"summary":"star G to K, p12 light 0.99 to 0.13, water frozen","more":190,
 "details":{"columns":["body","value","before","after"],"rows":[["star","class","G","K"]],"first":11,"bodies":16}},"from":"terminal"}
```

`by` is the pane, or empty if it was typed. `command` has whole names, so that it means the same from everywhere, and `typed` is what somebody wrote if that was shorter. The same `id` again changes an entry. Of the `rows`, the `first` ones matter most. Instead of them, or beside them, `details` can have a `text` and `commands` to copy. If rows stand for commands, `clicks` has one for each. An entry can also have `notes`, `refused` in place of a summary, `open` if its details are what one asked for, and `view` if it only moved the view.

A line that begins with a tab asks what Tab would make of the rest. Only who asked hears the answer: `{"completed":"at p4","of":"at p4","offers":["p4","p4.m1"]}`. `of` is the text that was asked about, since somebody may have typed on. Without `offers`, there is only one way to go on, or none if nothing was added.

`now` comes once, to whoever connects. `--json` prints the same lines on standard output.

## A tour with the real Ray

```sh
python3 tools/line/tour.py --ray build/ray --plate build-plate/plate --out tour     # one planet of each kind
python3 tools/line/tour.py --ray build/ray --only p4,p12 --places all tools/system/kept-190.jsonl
```

[tour.py](tour.py) goes to every planet and moon of a system, to its surface or coast and into its orbit. It runs the line and Ray on a display that nobody sees, and leaves one picture with all places, `sheet.png`, and `table.md`: seconds until no tile was missing, frames per second, memory of the card, and all that was refused. It ends with code 0 only if every body answered at every place. Whether a picture is right, somebody has to see. `--jobs 2` runs two of Ray at once, which is faster and spoils the frame rates. It needs `kwin_wayland`, `dbus-run-session` and Pillow.

## What ties it to Ray

[ray.cpp](ray.cpp) is the only file that knows Ray: its words, its scenes, and how a command is written for it. It uses Ray's table of commands (`commands.cpp`) and the lookup of scenes (`scene_files.h`) from its sources. [screen.cpp](screen.cpp) borrows the prompt from `terminal.cpp`, and [letters.h](letters.h) shares the letters of the figure with `tools/navigator`. These are the places to cut if this folder moves to a repository of its own. Ray could then print its table itself.

## What it does not do yet

- `go` jumps. Ray shows only its own planet, which stands in for every body with ground.
- There is no standpoint map of a generated body.
