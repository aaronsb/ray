# The ground of Ray's planet as a small file

`heights` writes the heights and coasts of Ray's own planet of seed 1, for programs that do not have Ray's sources. With a share of sea, in percent, it is the planet with plates that [continents.scene](../../scenes/planet/continents.scene) has with that `sea`. Each share gives other continents. With 0 it is the planet without plates and without a sea, as in [planet.scene](../../scenes/planet/planet.scene). [regions](../regions/README.md) reads these files.

```sh
cmake -S tools/heights -B build-heights && cmake --build build-heights
build-heights/heights ground-71.heights $(git rev-parse HEAD)      # 96 kB
build-heights/heights ground-10.heights $(git rev-parse HEAD) 10   # with 10 % sea
build-heights/heights --check ground-71.heights                    # is the planet still this one?
build-heights/heights --shares > tools/looks/shares.h              # where each planet starts, and a coast on it
```

The second value is the commit that the file will name. Take one that others have too. `--check` works out every 97th cell again and ends with 1 if one of them is another now. After a change of the planet, write all of them anew. Each takes a minute of one core at most.

`--shares` looks at all whole percents from 1 to 95 and takes about 40 minutes of one core, so it runs on half of them. A coast has open sea from north-east to south-east, where the sun rises, a beach that is not steep, and no trees before the view. It looks for the shore west of up to 240 wet places on each planet and takes the best. For 71 % it writes the coast of continents.scene.

## The form

A few lines of text, and then the numbers:

```
heights 1
size 720 360
sea 71
note Ray's own planet: seed 1, plates
ray COMMIT
data
```

A file without the line `sea` has 71 %. After `data` and its line end come 720 cells for each of 360 rows, half a degree wide and high. The first row lies at the south pole, and each row goes east from 180 degrees west. A cell holds whole meters above the sea, or -32768 where the sea is. The depth of the sea is not in the file. Each cell is kept as what it adds to the one before it, in 16 bits, first the upper bytes of all cells and then the lower ones. `qCompress` of Qt packs this: four bytes for the length, and then what zlib writes.
