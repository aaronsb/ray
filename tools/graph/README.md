# Graphs of entries from one seed

This folder constructs a graph from one number and brings whatever a source states into one form. What appears at a place depends on the seed and the names on the way there, and never on the order in which somebody looked. It knows nothing about any subject: a module brings that along. [A family over some generations](family/family.cpp) is the example, with ten rules. Star systems are a larger one.

```sh
cmake -S tools/graph -B build-graph && cmake --build build-graph && ctest --test-dir build-graph
./build-graph/family 3 --table
./build-graph/family 3 --set c1.genes=bb --why c1.c1.eyes
```

## What a module brings

A module is one `graph::Module` ([graph.h](graph.h)), filled in C++:

- **kinds:** the root's kind first. Each names what grows out of it: a kind, the property that says how many may begin there, and the letter for their ids: `c1.c2` is the second child of the first. Several kinds may grow side by side. A kind may grow out of itself, as people do. Then a rule has to end it.
- **rules:** the table of properties. A row has a name, a unit, the kinds that have it, its odds or relation with the source, and a formula.
- **there:** the property that says whether an entry is there, or why not. **order** sorts the entries that grow out of one.
- **placing:** whoever states one of these properties wants the entry to be there, so it goes before all that is drawn.
- **part:** a rule that takes long can name one. It is printed only with `--with PART`, and worked out whenever another rule asks.
- **units** that a person may write, a **check** for what contradicts itself, and the **columns** of the table for people.

`graph::run(module, count, given)` is the whole command line.

## How a formula asks

A formula gets an `Ask` and asks for what it needs: `a("mass")` of its own entry, `a.up("mass")` of the parent, `a.root("age")` of the root, `a.of(other, "mass")` of any other. The answer is worked out then, once. Nobody writes down an order, and a circle is an error. `a.dice()` gives one number from 0 to 1 that depends only on the entry and the property, so a new property moves no old value. A value is drawn if its formula rolled dice, and follows if it did not. It is a number, a word or a list of numbers.

`a.ahead("mass", "fits")` lists the entries beside this one that were settled before it, stated ones first and then the heaviest, as far as they found a place. That is how some give way to others.

`find("c1.c2")` works out only the way there and what the rules ask for. So do `--at` and `--why` on the command line, which also name only the contradictions of what they show. Printing without them works out everything.

## Add-ons and their contract

A module may be made of parts that know nothing of each other but names. An add-on is a `graph::Addon`: its name, its rules, and its **needs**, which are the properties that others have to give, each with its unit and its kinds. `module.join(addon)` takes it in. An add-on may also **better** a property of others while its part is wanted: it gets the value as it was and gives another.

`module.faults()` names all that does not fit: a need that nobody gives or that comes in another unit, two rules for one name, a name with two units, two add-ons that better the same property, a kind that cannot be counted, sorted or found missing. A program looks at it before anything else and ends with these words. `--contract` prints what each add-on needs and gives.

A formula is C++, so nobody can see from outside what it will ask. The test does: `checks::contracts(module, seeds)` works everything out and reports a question that the contract does not name, and a need that is never asked.

## The form

One entry stands on each line as JSON, each with what grew out of it behind it.

```json
{"id":"c1.c2","kind":"child","parent":"c1","born":{"value":1771,"unit":"year","origin":"drawn"}}
```

- **Origin** is `stated`, `drawn` or `follows`. What does not exist has `"value":null` and the reason under `none`. A `note` says where a relation was used outside of its range.
- **Read again,** only what is stated counts, and the rest is worked out anew. A bare `"born":1771` is a stated value, and `"age":"30 month"` brings its unit.
- **An id of one's own** joins the others. Without a `parent` it grows out of the root.
- **`least` and `most`** beside `"value":null` are limits: the value is drawn once, from the part of its odds that lies within them.
- **`kept`** with a date in the first line keeps all entries and drawn values as they are, also under a later version.
- **What nobody knows** beside a stated value, such as `source`, comes out again word for word.

## Tests

[checks.h](checks.h) holds what has to be true for any module: any order of asking, a new property, a new kind, one changed cause, out and in again, kept, any entry as the root. The test of a module calls it with a few stated values of its own.

[form.cpp](form.cpp) is the only file that knows how the data is written and read.
