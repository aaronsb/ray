# ADR-022: One owner for what is kept where

> Working draft from research. Nothing of it is built. No GPU was used for it: figures come from the code, from logs of earlier runs and from the sources of the driver.

Status: Draft
Date: 2026-12-23
Deciders: @aaron
Related: [ADR-014](ADR-014-remember-light-by-lamp-position.md), [ADR-015](ADR-015-splat-levels-for-distant-copies.md), [ADR-016](ADR-016-good-enough-now-exact-later.md), [ADR-017](ADR-017-land-in-tiles-around-the-camera.md), [ADR-018](ADR-018-a-planet-of-tiles.md), and ADR-020 (scopes, on `explore/engine`)
Reversibility: reversible, each kind of data can go back to its own rule

## Context

A planet needs more data than fits on a graphics card, so Ray makes a part of it, sends it and drops it again. Every kind of data has its own way of doing so today: slots for ground, a list of gaps for Gaussians, a pool for lamp places, a hash table for bounce light. No part of Ray knows the sum.

That showed when vertices and triangles, 648 MB that each ray reads, turned out to lie in system memory. In video memory a frame at the shore of a lake takes 17.4 to 18.1 ms instead of 19.9 (commit 6dee70e, which counts 632 MB because its log divides KiB by 1,000).

The question is whether paging, the way a processor moves memory to disk and back, is a good model for all of it, in both directions.

Four words from paging are used below. A **page** is a piece that moves as a whole. A page is **resident** when it lies where it can be read fast. The **working set** is all that is needed at the moment. A **fault** is the attempt to read a page that is not there.

## What there is today

Places in the code are those of `explore/cornell` at c6279cb, in `src/apps/ray`. MB and GB count in thousands.

- **Clean** data can be made again from the seed or a file, so it may be dropped.
- **Dirty** data was measured or simulated, and is lost when dropped.
- **Derived** data is worked out on the card from other data there.

| Data | Size | Made by | Read | Lives in, and gets there by | When room runs out | Sort |
| --- | --- | --- | --- | --- | --- | --- |
| Ground, vertices and triangles | 283 KB a tile, 434 MB for 1,536 slots | Threads, 6 ms a tile | By each ray that hits | System memory here, video memory since 6dee70e. Written in place | The slot out of use for longest | Clean |
| Models of plants | 213 MB | Files, at the start | By each ray that hits | As above | Never dropped | Clean |
| Ground indices | 104 KB a tile, 160 MB | Processor | Once, to build a hierarchy | System memory | With the slot | Clean |
| Hierarchies for rays | About 2.1 GB for ground, .3 GB for plants | The card | By every ray | Video memory | With the slot | Derived |
| Gaussians of forest and sky | 56 bytes each, room for 24 million, 1.34 GB | Threads, 14 to 55 ms a tile | Every frame, those in view | Video memory, written in place. A copy stays in system memory | The tile out of use for longest | Clean |
| Transforms | 112 bytes each, 385,025 for a planet, 43 MB | Processor | By each hit and Gaussian | Video memory, inside the commands | Fixed | Clean |
| Bodies of the simulation | At most 48, 5 KB | Processor | Every frame | As transforms | No more are added | Dirty, but at home in system memory |
| Input of the instance tree | 64 bytes for each instance shown, room for 25 MB a frame | Processor, every frame | Once a frame, for a build | System memory | Fixed | Clean |
| Maps of shadow, canopy, hills and clouds | 210 MB, and the same again as a spare | Threads, 115 ms a refresh | Every frame | Video memory, written in place, then copied there | Fixed, all of it is renewed | Clean |
| Gaussians drawn in this frame | .6 GB | The card | Within the frame | Video memory | Coarser levels | Derived |
| Patches of bounce light | 25 MB, 43 MB with reflections, 83 MB with glass or metal | The card, 192 patches a frame | Every frame | Video memory only | A patch out of view gives way after a few frames | Dirty |
| Which places see the sun | 84 MB | The card, by rays | Every frame | Video memory only | The answer out of use | Dirty, quick to ask again |
| Which cells see a lamp | 18 MB | The card, by rays | Every frame | Video memory only | Cells out of use for 1,200 frames are freed | Dirty, quick to ask again |
| Places of lamps | 2.1 MB each, 128 on the card, 1,024 in system memory | The card | Every frame | Both. Copied out and back by the card | The place out of use for longest | Dirty, written back |
| Materials, lights, shapes | Kilobytes | Scene file, tracks | By each hit | System memory | Fixed | Clean |
| Textures and loaded captures | At most a quarter of video memory for textures, 144 bytes a Gaussian | Files, at the start | Every frame | Video memory | Scaled down, or refused | Clean |
| Counts of what was asked and drawn | A few words a frame | The card | By the processor, two or three frames later | System memory | - | News |
| Pictures | 4 bytes a pixel | The card | On request | System memory, then a file. Ray waits for the card | - | News |

Sources: sizes from `live_land.h:66`, `splat.cpp:491` and `:162`, `light_field.h`, `light_memory.h`, `shadow_cache.cpp`, `world_tree.h`, `transform.h`, `physics_scene.h:25`, `image_textures.cpp:33`. Counts of a planet from the start of a log (12,600,393 vertices, 15,273,155 triangles, 385,025 instances). Times to make a tile were measured on one thread of the processor, on 23 December 2026, with a test program outside this repository, while the machine was partly busy. The time of a refresh is the mean of 64 in one flight from the ground to 400 km. The size of hierarchies is worked out from the formula in [RADV 26.3.1](https://gitlab.freedesktop.org/mesa/mesa/-/raw/mesa-26.3.1/src/amd/vulkan/radv_acceleration_structure.c), not read from the running program. System memory follows from the order of memory types in the same driver.

Six things stand out:

- **The largest item is one that nobody listed.** Hierarchies of ground reserve about 1.4 MB a slot, for the worst tree that the driver might build. The best tree would need about 1 MB.
- **A planet uses 5.8 to 6.0 GB of video memory,** and 6.5 to 6.6 since vertices moved there (figures of `--stats`, 23 December). All buffers get their size at the start from constants. Ray asks the driver for its budget, but only to show it (`frame_stats.cpp:52`). When a buffer does not fit, Ray stops (`ray_renderer.cpp:3344`).
- **There are three orders for one question,** all in `live_land.cpp`. Threads make the tile that looks largest first (line 421). Tiles are sent coarse ones first (642). They are dropped by last use (743 and 919).
- **A lack in one place is answered in another.** Any tile that finds no room makes the forest coarser (lines 688 to 695). When it was ground that found no slot, this frees nothing that ground could use.
- **Free room is not always usable room.** In six logged runs with fast flights and jumps, tiles found no place in 1 to 234 frames each. In all of these frames but one, 1.2 to 1.5 million places for Gaussians were free, judging by the size that the buffer had in the code of that hour. In one run, slots for ground and trees were left too. A tile needs one gap for all its Gaussians, 23,000 on average for the largest kind, so the free room was probably in pieces. The logs do not show the gaps.
- **System memory forgets too early.** A tile that nobody asks for is deleted after 1,200 frames, or 20 seconds at 60 frames a second (`live_land.cpp:729`), whether memory is short or not. Ray held at most 3 to 6.7 GB in the runs with `--stats`, on a machine with 130.

## How far paging carries

| Paging | In Ray | Does it hold? |
| --- | --- | --- |
| Page table | A tile knows its slot or its first Gaussian. The lists of a frame carry these numbers to the card | Yes, and no lookup is needed for each read |
| Working set | All tiles the camera asks for, and their parents | Better than in paging: it follows from the camera and need not be guessed from the past |
| Fault | A tile is wanted and not ready | No, see below. The coarser parent is drawn |
| Prefetch | The focus leads a turn by .3 seconds, lamps look .6 seconds ahead | Yes. Movement along a path is not foretold yet |
| Clean and dirty | Tiles are clean, collected light is dirty | Yes, and this is the most useful idea of all |
| Write-back | Places of lamps go to system memory and return | Yes. They are written each time, even when nothing changed since the last copy (`light_memory.h:237`) |
| Least recent use, second chance | `used + 5 < now`, then the oldest | In part. Past use is a guess at future use. The angle at which a tile is seen is known. Last use can decide among tiles that nobody wants |
| Thrashing, when pages are dropped just before they are needed again | Not noticed today | Yes, with another answer: a program cannot need less memory, a picture can be coarser |
| Pinned pages, which may not leave | Roots and parents of all tiles shown | Yes. With four children each, parents add a third |
| Huge pages | One slot for each tile of ground, one gap for each tile of Gaussians | Fixed pieces avoid gaps that nobody can use |
| Pressure from other programs | The budget that the driver reports | Yes. On this machine other programs held 2.7 to 3.9 GiB of video memory during the runs |
| Tiers | Video memory, system memory, the seed | In place of the disk stands a recipe |

It breaks in four places:

1. **The card cannot wait.** A processor stops a program at a fault and runs another. A frame has nothing else to run, and Microsoft's guide says plainly that [GPUs do not support page faulting yet](https://learn.microsoft.com/windows/win32/direct3d12/residency). So everything has a coarser stand-in that is always there, and a fault becomes a wish for a later frame.
2. **The slow step is another one.** Sending a tile takes 8 to 51 µs at an assumed 25 GB/s. Making it takes 6 to 55 ms, 390 to 1,840 times as long. To drop a tile from video memory costs almost nothing as long as system memory has a copy. To drop that copy is the real loss.
3. **What is dropped is still being read.** Two or three frames are on their way at once. A place may be used again only when the last frame that reads it is done. Ray waits five frames.
4. **Pages have a meaning.** The kernel sees bytes. Ray knows how large a tile looks, what can stand in for it and where the camera is going. That is why the choice belongs in Ray and not below it.

## What others do

- **Virtual textures** draw a small picture of the pages a view needs, read it back a frame late and load what is missing. A page that is not there is replaced by a coarser one. When more pages are needed than fit, [Software Virtual Textures](https://www.quaddicted.com/webarchive/mrelusive.com_20170131/publications/papers/Software-Virtual-Textures.pdf) (van Waveren, 2012, section 3.5) makes everything a little coarser above a high mark and finer again below a low one. Its talk of [2009](https://www.quaddicted.com/webarchive/mrelusive.com_20170131/publications/presentations/2009_siggraph/05-JP_id_Tech_5_Challenges.pdf) names the difference: ordinary virtual memory has to thrash there, and this does not.
- **[Sampler feedback](https://github.com/microsoft/DirectX-Specs/blob/master/d3d/SamplerFeedback.md)** is the same in hardware, with one map of what is wanted and one of what is there.
- **[Nanite](https://advances.realtimerendering.com/s2021/Karis_Nanite_SIGGRAPH_Advances_2021_final.pdf)** (2021, section on streaming) uses pages of one size, 128 KB, to avoid gaps. A first page of each mesh always stays, so there is always something to draw. The card asks for pages with a priority from the error on the screen, also for pages it has, and also for shadows, at a lower rank. The processor reads these wishes without waiting and drops the pages of lowest priority. The tree that is searched for them is always there in full, so an object can ask for its finest level at once.
- **[Unreal's textures](https://dev.epicgames.com/documentation/unreal-engine/texture-streaming-configuration-in-unreal-engine)** have a pool of fixed size, one bias for all when it is too small, and a lower resolution for what is hidden.
- **[GigaVoxels](https://maverick.inria.fr/Publications/2009/CNLE09/CNLE09.pdf)** (2009) lets rays report which bricks they used and which they missed, drops by last use, and limits the upload for each frame so that the frame rate stays even.
- **Gaussians:** the [hierarchy of Kerbl and others](https://arxiv.org/abs/2406.12080) (2024) adds detail from system memory every two frames and cleans up every hundred, beside the drawing. [A LoD of Gaussians](https://arxiv.org/abs/2507.01110) (2025) keeps all in system memory and a cache on the card, drops by last use and writes changed ones back. It trains while it does so, which makes its Gaussians dirty. Ours are clean.
- **Linux** notices thrashing by a [note it leaves behind for each dropped page](https://github.com/torvalds/linux/blob/v7.3/mm/workingset.c). When the page returns, the note tells how much was dropped in between. If that is less than memory holds, the page should have stayed.
- **Simulations on the card** leave their results there. [PhysX](https://nvidia-omniverse.github.io/PhysX/physx/5.6.1/docs/DirectGPUAPI.html) switches off the copies to the processor in this mode, and what the processor sees is then out of date. [Unity's readback](https://docs.unity3d.com/ScriptReference/Rendering.AsyncGPUReadback.html) avoids any stall at the price of a few frames.

### What the driver and the kernel offer

Read from the sources of RADV 26.3.1 and Linux 7.3, which this machine runs. Not tried.

| Means | State | Use for Ray |
| --- | --- | --- |
| [VK_EXT_memory_budget](https://github.com/KhronosGroup/Vulkan-Docs/blob/main/appendices/VK_EXT_memory_budget.adoc) | There. The budget is the size of the memory, less what all programs use, plus what this one uses | Yes, as the one number to stay below |
| VK_EXT_memory_priority | Listed, but the number seems to go nowhere. The driver passes it on only for buffers in a list, and ordinary memory is not in that list. The kernel gives all of it the same rank | No |
| [VK_EXT_pageable_device_local_memory](https://github.com/KhronosGroup/Vulkan-Docs/blob/main/appendices/VK_EXT_pageable_device_local_memory.adoc) | Not listed | No |
| Sparse binding, which puts memory behind parts of a buffer | There for buffers and images | Later, if a buffer has to grow or shrink while Ray runs |

When video memory is full, the kernel moves whole allocations to system memory, those out of use for longest first, and the card then reads them over the bus. For optional moves back it allows 8 MB/s, or more at once when at least 128 MB are free ([amdgpu_cs.c](https://github.com/torvalds/linux/blob/v7.3/drivers/gpu/drm/amd/amdgpu/amdgpu_cs.c)). Ray's Gaussians are one allocation of 1.34 GB, so all of them would go at once. What that costs is known from loaded captures: three million Gaussians took 40.0 ms from system memory and 9.4 ms from video memory (commit bbaafbb). Ray has to stay below its budget by itself.

## Proposed decision

![The seed and files on the left, system memory in the middle, video memory on the right. Clean tiles are made once and sent when needed. Collected light is written back and loaded again. Ray trees are built on the card. One owner decides, and hears two or three frames late what was seen.](../media/streaming-tiers.svg)

1. **One owner holds the budgets.** `Residency` is a small class without Vulkan, as `LightMemory` is today. It knows for each kind of data how much lies in video and in system memory. At the start it is told the budget of the driver and gives each kind its share, in place of the constants. Once a second it hears the budget again.
2. **One number ranks a piece: how wrong the picture would be with its stand-in.** For tiles this is what `rank()` already works out, the angle at which a tile is seen, weighted by the focus, now or .3 seconds from now. The same number then decides what is made, what is sent and what is dropped. Among pieces that nobody wants, the one out of use for longest goes first. For light the number is the step in brightness.
3. **Each kind answers five questions.** How is it made? How is it sent? How is it dropped? What has to be kept? What stands in for it? That is one row of functions for each kind. The data stays in the structures it has now.
4. **Something always stands in.** Parents stay as long as a child is shown. No frame waits. Pictures for a file still do.
5. **System memory is bounded by bytes and not by age.** A tile stays until its room is needed. Tiles cost about the same time for each byte, 37 to 74 ms of a thread for each MB, so rank alone can choose here too. A rule that weighs cost against size, such as [GreedyDual-Size](https://www.usenix.org/legacy/publications/library/proceedings/usits97/full_papers/cao/cao_html/node8.html), can wait until a kind differs by more.
6. **Only what changed is written back.** A piece of light carries a mark when it was measured since its last copy. Its place is used again only after the copy, in the same list of commands, as light memory does it now.
7. **When too much is wanted, that kind gets coarser.** A lack of slots for ground makes ground coarser, and a lack of Gaussians makes forest coarser. It starts at a high mark and ends at a low one, so that nothing swings. A dropped tile leaves a note. If it comes back before a full budget of other data was sent, that counts as a return, and returns at rest mean that the marks are wrong.

### Both directions

| What comes back | For what | How late it may be | How |
| --- | --- | --- | --- |
| Which tiles were seen | A lower rank for what is hidden | Two or three frames, since hidden tiles keep a stand-in | One word for each of 4,096 tiles, 16 KB a frame |
| Collected light of a place that is left | To have it on return | Seconds. It has to be out before its place is used again | A copy by the card. The processor need not read it |
| Places of bodies, if a simulation ever runs on the card | Sound, picking, a camera that follows | Two or three frames. Drawing reads them on the card at once | 28 bytes a body, 280 KB for 10,000 |
| Pictures | Files | Any | As now, with a wait |

None of these waits if each frame on its way has its own part of the buffer, and the processor reads that part when the frame is known to be done. Ray does so with its counts already. That buffer lies in memory without a cache for the processor, which does not matter for four words and would for 16 KB. The [guide of the Vulkan Memory Allocator](https://gpuopen-librariesandsdks.github.io/VulkanMemoryAllocator/html/usage_patterns.html) recommends `HOST_CACHED` memory for this.

Physics runs on the processor today, for up to 48 bodies, so nothing has to come back from it. The transforms of a thousand bodies would be 112 KB a frame on the way up, .7 % of what a frame could carry at 1 GB/s.

### First users, in this order

1. **Put each buffer in the right place,** by who reads it. This needs no owner.
2. **Budgets and counts.** `Residency` starts as a list of what lies where, shown by `--stats`, and sets the sizes at the start.
3. **Tiles of ground, forest and sky.** One rank for all three steps, system memory by bytes, and coarser ground when ground is short. This replaces `makeRoom`, the rule of 1,200 frames and the shared `lacking`.
4. **Places of lamps,** with the mark for changed ones. `LightMemory` keeps its choice of places.
5. **Light of a scope that is left.** The first new kind.

These stay as they are: textures, models of plants, the tables for sun and lamps, the buffers for the Gaussians of one frame, physics and pictures. They have a fixed size or no better place to be. The owner only counts them.

There is no allocator, no page table on the card and no thread of its own in this proposal. The disk is left out as well, until a start from a known place is too slow.

## Experiments

Each has its limit set beforehand. GPU times are medians of 600 frames at 1833 x 997, from three runs of each version in turn. The first three are cheap.

1. **Buffers in the right place.** Ground indices, the input of the instance tree, materials, lights and shapes go to video memory with `createDirectBuffer`, one at a time. Views: the shore of the lake, the flight at 150 m/s and the Cornell box in the meadow. A buffer moves for good if a view gains .3 ms, or if the slowest 5 % of the frames of the flight gain 1 ms. `update()` may take .2 ms longer at most. The guess is that materials and shapes gain, and that indices do not, since only a build reads them.
2. **Where the room goes.** Log the bytes of each kind, the size of the hierarchies from the driver, the largest gap for Gaussians, and tiles that return after they were dropped. This changes nothing in the picture. If the largest gap falls below 23,000 Gaussians while a million are free, Gaussians get pages of one size. If hierarchies of ground take less than 1.8 GB, the estimate above is wrong and the order of work changes.
3. **There and back.** Fly 60 seconds at 150 m/s and return the same way. System memory for tiles is bounded by 8 GB in place of 1,200 frames. On the way back at least 90 % of the tiles come from system memory, and tiles stand in for finer ones at most a tenth as often as on the way out. Gaussians filled 11 MB a second in a level flight and 40 MB in the climb to orbit, so 8 GB should last for 200 seconds or more. Ground is not in that figure.
4. **Gaussians of 16 bytes** in place of 56, which frees 960 MB. A test of single tiles on the processor differed by .09 to .16 of 255. Three views may differ by .2 of 255 on average, a slow turn may not flicker more than now, and the GPU may take .3 ms longer.
5. **A card with 8 GB.** Ray gets a made-up budget of 4.5 GiB, which is about what 8 leave beside the other programs of this machine. The tour from the forest to orbit starts, never exceeds the budget, shows no hole, and takes at most a tenth longer for a frame. At rest no tile returns after it was dropped.
6. **Another program wants memory.** A second program takes 16 GB while Ray runs. Ray is below its new budget within a second, and the kernel reports nothing as moved out (`amd-evicted-vram` in the `fdinfo` of the process). If buffers of fixed size cannot do this, sparse binding in blocks of 64 MB is the next step.
7. **Hidden tiles.** The card reports which tiles it saw. In one logged flight the median share of Gaussians in view that nothing hid was .49. The limit is a quarter fewer Gaussians kept for the same picture, and full detail .3 seconds after a hill gives way.
8. **Light that waits.** Leave a lit room for 60 seconds, fill the table with other places, and return. The first frame differs from the settled one by at most .2 of 255 over blocks of 20 pixels, which is what a tour of Sponza reached with a larger table (ADR-014). A room of 8 x 8 x 4 m has about 4,400 patches of .24 m, 284 KB with their places. To measure them again takes 2.3 seconds or more, at 192 patches a frame and at least six turns for each. To copy them back takes about 11 µs.

## Consequences

- Ray fits smaller cards and leaves room for other programs. Today it needs a card with about 10 GB to be safe (a guess from the figures above).
- One rank can be wrong for everything at once. Each kind therefore keeps its present rule behind a switch until its experiment has passed.
- System memory grows from about 3 GB to as much as 11.
- Dropping by rank can starve tiles behind the camera. The rule for what can be reached soon, from ADR-020, has to hold them at a coarse level.

## Open questions

- How are an angle and a step in brightness compared? One pixel against one step of 255 is a start and has not been tried.
- Shadow, light and mirrors need tiles that the eye does not see. A tile reported as hidden may still throw a shadow into the view. Nanite asks for shadows at a lower rank. How much lower fits here?
- Patches of light are found by their place in the scene. When the scene moves with the camera on a planet, stored patches need new addresses. ADR-019 (nested frames, on `explore/coordinates`) keeps places in the frame of the body, which would serve as a lasting key.
- The rate of the bus on this machine has not been measured. 25 GB/s is assumed, and the theoretical limit is 31.5.
- Can ground do with less than a hierarchy for the worst case? A build could be measured and copied into a smaller place, which needs places of different sizes again.
- Does the priority of an allocation reach the kernel after all, by a way that reading the sources has missed? Experiment 6 can show it.

## Alternatives

- **Leave it to the kernel.** No work, and it helps every program. The kernel moves whole allocations without knowing what they mean, and brings them back slowly.
- **Real pages with sparse binding.** One range of addresses, with memory only where needed. Changes go through the kernel and the page table, and a tile would still need a rank, a stand-in and a budget.
- **Let the card decide,** as Nanite does for clusters. It knows best what it sees. Our tiles are made on the processor, by functions that need doubles, and there are a few thousand of them and not millions.
- **Keep one rule for each kind,** and mend each where it fails. This is the cheapest today. No part would know the sum, which is how 648 MB came to lie in the wrong place.
