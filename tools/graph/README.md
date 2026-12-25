# Graphs of entries from one seed

This folder constructs a graph from one number and brings whatever a source states into one form. What appears at a place depends on the seed and the names on the way there, and never on the order in which somebody looked. It knows nothing about any subject: a module brings that along. [Star systems](../system/README.md) are one module, [a family over some generations](../family/family.cpp) is another, with ten rules and nothing of space in it.

```sh
cmake -S tools/family -B build-family && cmake --build build-family && ctest --test-dir build-family
./build-family/family 3 --table
./build-family/family 3 --set c1.genes=bb --why c1.c1.eyes
```

## What a module brings

A module is one `graph::Module` ([graph.h](graph.h)), filled in C++:

- **kinds:** the root's kind first. Each names the kind that grows out of it, the property that says how many may begin there, and the letter for their ids: `c1.c2` is the second child of the first. A kind may grow out of itself, as people do. Then a rule has to end it.
- **rules:** the table of properties. A row has a name, a unit, the kinds that have it, its odds or relation with the source, and a formula.
- **there:** the property that says whether an entry is there, or why not. **order** sorts the entries that grow out of one.
- **placing:** whoever states one of these properties wants the entry to be there, so it goes before all that is drawn.
- **part:** a rule that takes long can name one. It is printed only with `--with PART`, and worked out whenever another rule asks.
- **units** that a person may write, a **check** for what contradicts itself, and the **columns** of the table for people.

`graph::run(module, count, given)` is the whole command line.

## How a formula asks

A formula gets an `Ask` and asks for what it needs: `a("mass")` of its own entry, `a.up("mass")` of the parent, `a.root("age")` of the root, `a.of(other, "mass")` of any other. The answer is worked out then, once. Nobody writes down an order, and a circle is an error. `a.dice()` gives one number from 0 to 1 that depends only on the entry and the property, so a new property moves no old value. A value is drawn if its formula rolled dice, and follows if it did not. It is a number, a word or a list of numbers.

`a.ahead("mass", "fits")` lists the entries beside this one that were settled before it, stated ones first and then the heaviest, as far as they found a place. That is how some give way to others.

`find("c1.c2")` works out only the way there and what the rules ask for. Printing works out all of it.

## Tests

[checks.h](checks.h) holds what has to be true for any module: any order of asking, a new property, one changed cause, out and in again, kept, any entry as the root. The test of a module calls it with a few stated values of its own.

[form.cpp](form.cpp) is the only file that knows how the data is written and read. The form itself is described with the [star systems](../system/README.md#the-data).
