# A walk of seven steps

You look at a star, change it, and then stand on one of its planets in the new light. `undo` takes back every change, and `help` lists all words. While you type, gray letters show the rest of a word as soon as only one fits. Tab takes them, or shows what there is.

Type into the large line at the bottom of the window. A click does the same as a word. A long answer is cut to one line, and a click on the small triangle before it opens the rest.

## 1. A star drawn from dice

```sh
./build-line/ray_line tools/system/kept-190.jsonl --navigator --shown p12
```

[README.md](README.md) says how to build it. Step 5 also needs Ray itself, built in `build`, since that build makes the plants. `--plates FOLDER` fills the row of squares with pictures of the planets.

At the left stands a star, and beside it the ten planets that circle it, from the inside out. Below them are their moons, and a table. A `*` before a value means drawn: dice decided it. A `=` means that it follows from other values.

*Why:* dice decide only what nothing else decides, such as how heavy the star is. This one was drawn from the seed 190 and then kept in a file, so you see the same one as everybody else.

## 2. Look around

Click on **p4**, the giant. A card shows its key figures. Click on **near** there. The giant moves to the left, and its three moons take the line. To go back, click on **star** in the first line behind the title, or type `up`.

Type `filter water`. The planets on which water plays no part turn pale, and four stay. `filter` alone brings all back.

*Why:* every body gets the same figure, so there is only one to learn.

## 3. Ask why

Type `why p12.light`. The answer names the rule and what it asked: the brightness of the star, and how far away the planet is. Then type `why star.mass`. Here it ends, with the odds of the dice.

*Why:* each value knows where it comes from, so you can follow it down to the dice.

## 4. Change one cause

Type `state star.mass 0.6 sun`. Until now it was .99 suns.

The answer names the most important changes: the star is of class K now, and p12 gets less light. The triangle opens the whole list. This is what became of p12:

| | before | after |
|---|---|---|
| light, the Earth's is 1 | .99 | .13 |
| warmth of the ground, mean of a year | -12 °C | -56 °C |
| water | may be liquid | frozen |
| share under snow or ice | .06 | .94 |

p12 lies on its side, and before the change its summers thawed the water. Each row can be asked for: `why p12.warmth`, `why p12.water`, `why p12.white`.

A picture shows a planet in one state only. After a change its square is empty until there is a picture of the new state. Type `undo`, and all is as before.

With masses in between, the climate can still get colder with more light, which is a known fault of the model.

*Why:* you have replaced one roll of the dice, and nobody has touched the planet.

## 5. Go there, and change the star again

Type `go p12 coast`. Ray's window opens after some ten seconds, and you stand on a shore by day. Then type `state star.mass 0.6 sun` once more. Ray loads again, and you stand on the same shore in much weaker light. Leave it like that for the next step.

.13 of the light still arrives, but the eye gets only about a tenth, since a cooler star sends more of it as infrared. The sun is also redder, and its disc two thirds as wide. The grass is gone, snow covers the land, and the sea is ice.

To walk, click into Ray's window: W, A, S, D and the mouse. Two taps on the space bar start and end flight. There Space rises, Ctrl sinks, and Q and E roll. Esc frees the pointer.

*Why:* Ray gets the light from the same values that you have just read in the table. It knows nothing of stars and orbits.

**What stands in for something else:** the light is that of p12, but the planet is not. Ray draws one of its own, with its own size, coasts, plants and air. Its sea covers 11 % of the ground, as that of p12 does, but the coasts are Ray's own. The snow lies where the climate of p12 puts it. The ice of the sea has one color that we chose. The line names what differs each time.

## 6. Look at the light itself

Click on **light** at the top of the navigator, beside **system**. The curve shows how the star's light is spread over the wavelengths, from ultraviolet at the left to infrared at the right. The peak lies at 682 nm, a deep red. An eye sees only the part in colors, now 26 % of the light in the figure. The peak has the same height for every star, so how much light arrives stands beside it as a number.

Below the star at the left is a scale of stops. Each stop doubles the light in Ray's picture, or halves it. Drag the mark to **+3**, which is eight times the light. The sky gets about as bright as it was under the old star, but it stays more orange: exposure brings back the brightness, and not the color. Drag the mark back to 0.

Type `undo`, and watch the curve while Ray loads. The peak moves back to 504 nm, and the eye sees 39 % again.

The names in the first line, such as **vegetation**, show how other light could become a picture, for example the infrared that leaves send back. **This is to look at here only.** Ray still draws what an eye sees.

*Why:* the curve needs nothing but the temperature of the star, which you have changed by changing its weight.

**What stands in for something else:** a real star has dark lines in its curve, and air takes some of the light away. Neither is drawn here, and the pane says "air not known".

## 7. To orbit, and back

Type `go p12 orbit`, and you see the same planet from space. `go p12 coast` leads down again.

Change the star once more from up there, with `state star.mass 0.6 sun`: the land turns white, and the sea freezes. `undo` brings the green back.

The navigator is still open beside it, and everything you did stands in its history as words. Those words are also a script: somebody else can type them and gets the same.

*Why:* everything comes from the table and what you have stated, so both windows always show the same system.

`quit` ends all of it.

## If you want more

`load tools/system/kept-1797.jsonl` brings another system. `at p16` shows a planet with a broad ring and five moons, and `go p4 coast` leads to a planet that is nearly all sea. `go p16 orbit` shows it from space, as a giant has no ground, and `go p16.m5 surface` leads to one of the moons.
