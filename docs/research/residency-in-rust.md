# Which tiles stay in memory: one table in C++ and in Rust

> Draft of 2026-12-24. A trial on `explore/residency`, for the open question of ADR-022 (on `explore/streaming`) in which language its scheduler is written. Ray does not use the table yet. Nothing here ran on a graphics card.
>
> The comparison of the two languages is that of commit ac7f848. Since then only the C++ version went on, see [After the comparison](#after-the-comparison). `residency.rs` still has the interface of that commit and is not built any more.

**Result: keep this part in C++.** Both versions take the same decisions and are about equally fast. Rust refused two of ten planted mistakes at compile time. The tests found one of them in C++ and the thread sanitizer the other. The rule itself is worth having in either language: in three of five flights it saves 1,100 to 2,300 tiles from being made again.

## What was built

[residency.h](../../src/residency/residency.h) is the interface, with plain data only. [residency.cpp](../../src/residency/residency.cpp) and [residency.rs](../../src/residency/residency.rs) implement it with the same steps, each with its own standard library and nothing else.

- **A handle** holds the index of an entry, its version and the number of the table. To drop or invalidate a tile raises the version, so an old handle is noticed when it is used.
- **Nothing is dropped because time has passed.** When room is needed, tiles that nobody wants go first, those out of use for longest before the others. After them a wanted tile can go, lowest rank first, but only for one whose rank is at least 1.25 times as high. That factor was chosen by eye.
- **Roots and parents of what is shown stay.**
- **A place in video memory is free again** when the card has finished the last frame that could read it. The caller says which frame that is.
- **Two budgets.** A tile in video memory also has its copy in system memory, as in Ray today. A lack of video memory drops only the place there. A lack of system memory drops the tile, which then has to be made again.

Data that must be written back, deadlines, and detail that falls when too much is wanted are left out.

At ac7f848 Rust is behind the CMake option `RAY_RUST_TRIAL`, which is off by default. It needs `rustc` and no crates.

## Same decisions

Every call goes to both versions, and the test stops at the first difference in an order, a handle, a state or a total. There was none in 60,000 frames of random calls, nor in the five flights below. The test also keeps its own books of what lies where. They show a place that is written while a frame reads it, or a parent that was dropped.

## Tiles that are made again

The flights replay the choice of ground tiles on the processor with `ground_split.h`, for 2,160 lines and a lens of 30 mm. A tile counts 283 KB. At most 22 are made in a frame, which is what 8 threads do at 6 ms a tile, and at most 40 are sent. Forest and clouds are not in it.

"Same memory" gives the table as much system memory as the rule of today took at its peak in that flight.

| Flight | Drop after 1,200 frames: made / again / peak | Table, same memory: made / again | Table, 2 GB: made / again / peak |
| --- | ---: | ---: | ---: |
| Walk, 45 s out and back | 2,081 / 0 / .53 GB | 1,982 / 0 | 1,982 / 0 / .56 GB |
| Flight at 150 m/s, 60 s out and back | 5,048 / 1,125 / .68 GB | 4,728 / 909 | 3,819 / 0 / 1.08 GB |
| Three turns on the spot, 30 s each | 4,886 / 2,268 / .74 GB | 2,546 / 0 | 2,546 / 0 / .72 GB |
| Jump around the planet and back after 30 s | 4,349 / 1,450 / .76 GB | 2,803 / 0 | 2,803 / 0 / .79 GB |
| The same flight with a third of the video memory | 1,748 / 91 / .36 GB | 2,551 / 278 | 2,273 / 0 / .64 GB |

- **With the same memory** the table makes no tile again after a turn or a jump. In the flight it saves a fifth of them, since the way out does not fit.
- **With 2 GB** nothing is made again in any flight.
- **With a third of the video memory** the table makes more tiles than today's rule. It also waits less: 2.36 million tiles times frames in place of 2.79 million. Both wait far too much, because nothing here makes the land coarser when it does not fit.
- **In the walk and the flight the table waits 3 and 9 % longer** with the same memory. The cause was the order of a frame, and [it is mended](#sending-at-the-start-of-a-frame).

## Time of a frame

One core of a Ryzen 9 9950X3D, the one with 96 MB of L3, GCC 16.2 and rustc 1.100, both with `-O3` and for this processor. "Fresh" tiles are new in each frame, so as many are made, sent and dropped, up to 64. "Cold" means that 192 MB of other data were written before each frame. Milliseconds, median / worst, the better of two runs in turn. The load of the machine was 6.5 to 8.4 on 32 threads.

| Entries, wanted, fresh | C++ warm | Rust warm | C++ cold | Rust cold |
| --- | ---: | ---: | ---: | ---: |
| 5,000, 1,500, 0 | .005 / .009 | .005 / .009 | .019 / .030 | .020 / .033 |
| 5,000, 1,500, 20 | .040 / .046 | .034 / .041 | .056 / .079 | .054 / .075 |
| 5,000, 1,500, all | .116 / .125 | .114 / .126 | .145 / .182 | .137 / .171 |
| 50,000, 1,500, 20 | .292 / .336 | .212 / .245 | .310 / .366 | .268 / .345 |
| 50,000, 15,000, 20 | .379 / .439 | .304 / .349 | .438 / .863 | .471 / .539 |
| 1,000,000, 1,500, 20 | 5.7 / 5.8 | 4.7 / 7.2 | 5.9 / 6.9 | 5.1 / 6.0 |
| 1,000,000, 300,000, 20 | 8.2 / 9.5 | 7.1 / 7.9 | 9.1 / 14.8 | 8.5 / 10.6 |

- **The limit of .1 ms at 5,000 tiles holds** in both languages for a moving camera, also with a cold cache. A camera that jumps in every frame takes up to .2 ms.
- **The lead of Rust is one library function.** `std::make_heap` of GCC takes 174 µs for 48,500 entries and `BinaryHeap::from` 74 µs. With eight lines of our own in its place, C++ takes .033, .21 and .29 ms where the table has .040, .29 and .38. The trial keeps the standard library in both.
- **Room is found by a look at all entries.** That is why 50,000 already miss .1 ms. A list in order of last use would avoid it. For the few thousand tiles of today it is not needed.
- **Nothing is allocated while frames run.** The program counts each `malloc`, those of Rust included.

## Building it

Medians of seven, at a load of 5 to 6. Each version is one file, so a build from nothing and one after a change take the same time.

| | C++ | Rust |
| --- | ---: | ---: |
| Build | .49 s with GCC, .31 s with Clang | .21 s |
| Check for errors only | .07 s | .03 s |
| Lines, without comments and empty ones | 300 | 564 |
| Code in the object file | 16 KB | 17 KB |
| Added to a small stripped program | About 12 KB | About 325 KB with `--gc-sections`, 1 MB without |
| Library on disk, with debug data | .3 MB | 24 MB |

About 100 of the lines in Rust are the types of the header written again and the functions of the boundary. The rest is mostly one statement in each line where the C++ of Ray puts several. The library is large because it holds the standard library of Rust.

`unsafe` stands only at the boundary, ten times. Nine of them turn a pointer of C into a reference or back, and one says that the name of the exported function is unique. Each has a comment on what it relies on.

## Planted mistakes

They were written down before the code. Each was planted alone and in both versions, as `tests/residency_faults.py` does it. "Tests" are those written for the correct version. The compilers ran with their warnings on.

| Mistake | C++ | Rust |
| --- | --- | --- |
| 1a. An entry is used by reference after it was dropped | Tests. The address sanitizer sees nothing wrong, since the memory still belongs to the table | **Does not compile** |
| 1b. The same by index | Tests | Tests |
| 1c. `made` does not check the version | Tests | Tests |
| 2. A place is reused while a frame reads it | Tests | Tests |
| 3a. Two threads inside write one table | **Thread sanitizer only.** Three runs of the tests saw nothing | **Does not compile** |
| 3b. Two threads of the caller use one table | Thread sanitizer in 10 of 10 runs, tests in 9 of 10 | The same: 10 of 10, and tests in 8 of 10 |
| 4a. A slot of the hash table is taken for an entry | The program crashes. The address sanitizer and the checks of the library name the place | Stops and names the place, also in a release build |
| 4b. A handle of another table is accepted | Tests | Tests |
| 5a. A version of 8 bits begins again | Tests, and Clang's check of conversions | Tests, and any debug build |
| 5b. A version of 32 bits begins again | Tests | Tests, and any debug build |

- **No C++ compiler warned of any of them.**
- **None got through** the tests and sanitizers together, in either language. Without the thread sanitizer, 3a would have got through in C++.
- **Six of ten are mistakes of the rules and not of memory:** 1b, 1c, 2, 4b, 5a and 5b. Rust sees indices and numbers there, as C++ does. The versions, the number of the table and the count of frames protect against them, and they work the same in both.
- **At the boundary the checks of Rust end.** 3b compiles because the threads belong to C++. The sanitizer finds it only when the Rust library is built for it too, which a stable `rustc` allows only with `RUSTC_BOOTSTRAP=1`. With an ordinary Rust library in the same program it reported nothing in ten runs, six of which lost tiles.
- **Two notes on fairness.** The tests are strict because they came with the trial. In code with fewer tests the two refusals of Rust would weigh more. And one author wrote both versions, C++ first, so this says nothing about which is easier to write.

## Recommendation

Write the scheduler in C++, with this table as its start, and run its test with the thread sanitizer in CI.

This would change the answer:

- **The scheduler gets threads of its own,** such as those that make and send tiles. Then 3a is the common mistake and not the rare one, and Rust rules it out.
- **More of Ray moves behind the same boundary,** so that tiles, jobs and threads belong to Rust and C++ only gets orders. One table of 300 lines does not pay for a second toolchain, a header kept twice and a second set of sanitizers.
- **A fault of the kind 1a or 3a reaches main** in spite of tests and sanitizers.

## After the comparison

### Sending at the start of a frame

Today a tile that is made can be drawn in the same frame. The table sent it at the end of a frame, so it was drawn one frame later. Now `plan` can also be called before the walk through the trees. It then goes by what the last frame wanted.

Same memory as the rule of today, in tiles times frames, and in frames in which any tile was missing:

| Flight | After 1,200 frames | Sent at the end | Sent at the start |
| --- | ---: | ---: | ---: |
| Walk | 26,401 / 104 | 27,297 / 111 | 26,532 / 99 |
| Flight at 150 m/s | 28,135 / 941 | 30,740 / 1,531 | 26,999 / 935 |
| Three turns on the spot | 151,809 / 4,690 | 129,768 / 4,548 | 124,776 / 4,411 |
| Jump and back | 49,020 / 220 | 41,124 / 201 | 42,557 / 178 |
| A third of the video memory | 2,786,378 / 7,200 | 2,355,597 / 7,200 | 2,355,870 / 7,200 |

- **That was the cause.** Nothing else differs between the last two columns. The flight now waits 4 % less than today, and no flight has more frames with a missing tile than today.
- **The walk still counts .5 % more tiles times frames** than today, in fewer frames. All of the excess comes from the first 300 frames, when everything is new. Its reason was not looked for.
- **The jump counts 3 % more than with sending at the end,** though it is complete 23 frames sooner. Tiles that show earlier ask for their finer ones earlier, and those then wait for threads. So the frames are the better measure.
- **A place that is written counts as used.** A tile sent at the start of a frame may not be wanted by the walk that follows. The commands of that frame still write its place, so the place is free only when that frame is done. This is easy to miss, and a test covers it.

### A budget for each kind of place

Video memory is now divided into up to four pools. Each has a budget in units of its own, such as slots for ground or pages of 256 Gaussians, and each tile takes its units from one pool. A lack of pages never drops ground. System memory is one budget in bytes for all of them.

- **Bytes and units may both be guesses** until a tile is made. `made` takes the true numbers.
- **Nothing is dropped in vain.** A large tile for which not enough can go drops nothing. With tiles of one size this did not matter.
- **Four pools fit what `LiveLand::place` hands out today,** by reading the code: 1,536 slots for ground, 320 for whole trees, 384 for single clouds, and the pages.
- **Two kinds of places stay with the caller.** Merged tiles of forest and clouds take pages and also one of 4,096 anchors. More tiles than that with pages at a time would need a second pool for each tile. The 64 slots for grass go to tiles that have a place already.

### Time

Measured as above with half of the tiles in each pool, at a load of 9 to 11. Now the time includes both calls of `plan` and all calls of `made`.

| Entries, wanted, fresh | Warm | Cold |
| --- | ---: | ---: |
| 5,000, 1,500, 0 | .005 / .008 | .016 / .023 |
| 5,000, 1,500, 20 | .056 / .074 | .054 / .061 |
| 5,000, 1,500, all | .143 / .238 | .161 / .256 |
| 50,000, 1,500, 20 | .331 / .410 | .329 / .354 |
| 1,000,000, 1,500, 20 | 6.0 / 6.2 | 6.3 / 6.9 |

A frame with fresh tiles costs more than before, .056 in place of .040 ms, since each pool looks through all entries for itself. The limit of .1 ms at 5,000 still holds for a moving camera, and is still missed when the camera jumps in every frame.

### Mistakes

The ten from above were planted again in the new C++ version, with the same result. Three new ones, for the new parts, are all found by the tests: tiles of another pool make room, sending at the start does not count as use, and tiles are dropped in vain.

## What it takes to connect it to `live_land.cpp`

Nothing of this is done.

1. **`LiveLand::want` collects requests.** Finished tiles are sent before the walk through the trees, and one call of `want` and `plan` follows after it. A tile is ready when its state is `RES_VIDEO`.
2. **Orders replace `take`, `makeRoom` and the rule of 1,200 frames.** `RES_SEND` finds a slot or pages, `RES_LEAVE` gives them back, `RES_FORGET` deletes the node.
3. **A node that a thread is working on** may be deleted only after the thread is done. Today such nodes are never dropped.
4. **A pool for each kind of place:** ground, whole trees, single clouds and pages. The caller keeps handing out anchors and slots for grass.
5. **Sizes of forest and cloud tiles** are known only once they are made. `made` takes the true size, and the request a guess.
6. **Detail still has to fall when too much is wanted.** `extra`, `coasts` and the refusal of tiles in `TilePages` stay, and the table has to report how much found no room.
7. **The last frame that the card has finished** comes from the renderer. Ray assumes five frames today.
8. **Pictures for a file** wait for all tiles within one frame. `plan` can be called again in the same frame for that, which the tests do not cover yet.

## Run it again

```sh
cmake -S . -B build
cmake --build build --target residency_test residency_time
build/residency_test             # the rules, chance, and threads
build/residency_test flights 2   # five flights, with 2 GB of system memory
build/residency_time
python3 tests/residency_faults.py build /tmp/faults
```

The flights and the times take about a minute each and the mistakes a few minutes. The last one needs Clang as well.

For the comparison with Rust, check out ac7f848 and add `-DRAY_RUST_TRIAL=ON` to the first line.
