# The ground of Ray's planet as a small file

`heights` writes the heights and coasts of Ray's own planet, seed 1 with plates as in [continents.scene](../../scenes/planet/continents.scene), for programs that do not have Ray's sources. [regions](../regions/README.md) reads it, since Ray draws this planet for every body with ground.

```sh
cmake -S tools/heights -B build-heights && cmake --build build-heights
build-heights/heights ground.heights $(git rev-parse HEAD)   # 96 kB
build-heights/heights --check ground.heights                 # is the planet still this one?
```

The second value is the commit that the file will name. Take one that others have too. `--check` works out every 97th cell again and ends with 1 if one of them is another now. After a change of the planet, write the file anew. Both take a minute of one core at most, and less with more.

## The form

A few lines of text, and then the numbers:

```
heights 1
size 720 360
note Ray's own planet: seed 1, plates, sea .71
ray COMMIT
data
```

After `data` and its line end come 720 cells for each of 360 rows, half a degree wide and high. The first row lies at the south pole, and each row goes east from 180 degrees west. A cell holds whole meters above the sea, or -32768 where the sea is. The depth of the sea is not in the file. Each cell is kept as what it adds to the one before it, in 16 bits, first the upper bytes of all cells and then the lower ones. `qCompress` of Qt packs this: four bytes for the length, and then what zlib writes.
