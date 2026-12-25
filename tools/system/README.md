# A star system from one seed

`system` works out a star, its planets and their moons from one number, and prints them as data. It is a trial of worlds as graphs of modules, apart from Ray: no window, no graphics card, and nothing in Ray uses it.

```sh
cmake -S tools/system -B build-system && cmake --build build-system
./build-system/system 14 --table                       # for people, the deepest gravity well first
./build-system/system 14 | jq -r 'select(.kind=="planet") | [.id, .period.value] | @tsv'
./build-system/system 14 --set "p1.mass=2 jupiter"     # state one value, the rest follows
./build-system/system 14 > a.jsonl; $EDITOR a.jsonl; ./build-system/system - < a.jsonl
./build-system/system 14 --why p1.radius               # where a value comes from
./build-system/system - --table < tools/system/sun.jsonl   # our own system
ctest --test-dir build-system
```

`--rules` prints the table of all properties, `--all` adds the candidates that found no room and the reason, and `--orbit` sorts the table from the star outward.

## The data

One body stands on each line, as JSON: the star, then each planet from the inside out, each with its moons behind it.

```json
{"id":"p3","kind":"planet","parent":"star","mass":{"value":1.2,"unit":"earth","origin":"drawn"},"radius":{"value":1.05,"unit":"earth","origin":"follows"}}
```

- **Origin** is `stated`, `drawn` or `follows`. What does not exist has `"value":null` and the reason under `none`.
- **A name has one unit** for all bodies, so a file can be sorted. `"mass":"2 jupiter"` is turned into that unit when it is read.
- **Read again,** only what is stated counts, and all else is worked out anew. A bare `"mass":2` is a stated value. A drawn number that was edited but still says `drawn` does not count.
- **A body with an id of its own** joins the others. `"candidates":0` on a star or a planet keeps generated ones away. `"room":null` removes a body.

## How it works

- [rules.cpp](rules.cpp) holds one table. A row is a property: name, unit, which bodies have it, the odds or relation with its source, and the formula. No property has code elsewhere.
- A formula asks for what it needs. Nobody writes down an order, and a circle is an error.
- Dice are a function of the seed of the body and the name of the property, so a new property moves no old value.
- The heaviest candidate is settled first. A lighter one needs room beside it and matter that is left in the disk, or the answer is none. Nothing is rolled twice. A body whose weight or path is stated goes before all others.
- Values are rounded to six digits when they are settled, and what follows reads the rounded ones. So the file holds all there is to know.

[form.cpp](form.cpp) is the only file that knows how the data is written and read.

## What it leaves out

- Weather, the mix of the air, oceans, plates and life. The warmth is that in balance with the light, without what air keeps.
- Double stars, stars past their main life, and stars that brighten with age.
- Rings, moons that were caught, and resonances.
- Free choices, not known odds: the number of candidates, the first day, what a body sends back of the light, and the shares of ice.
- The radius of a planet with a hull of hydrogen may be off by a tenth, and the time until one side faces the star by a factor of ten.
