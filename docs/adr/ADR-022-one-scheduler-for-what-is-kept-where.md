# ADR-022: One scheduler for what is kept where

> Working draft from research. Nothing of it is built. No GPU was used for it: figures come from the code, from logs of earlier runs, from the sources of the driver, and from maps and tiles made on the processor.

Status: Draft
Date: 2026-12-23
Deciders: @aaron
Related: [ADR-014](ADR-014-remember-light-by-lamp-position.md), [ADR-015](ADR-015-splat-levels-for-distant-copies.md), [ADR-016](ADR-016-good-enough-now-exact-later.md), [ADR-017](ADR-017-land-in-tiles-around-the-camera.md), [ADR-018](ADR-018-a-planet-of-tiles.md), and ADR-020 (scopes, on `explore/engine`)
Reversibility: reversible, each kind of data can go back to its own rule. The interface of the scheduler gets costly to change once several kinds use it

## Context

A planet needs more data than fits on a graphics card, so Ray makes a part of it, sends it and drops it again. Every kind of data has its own way of doing so today: slots for ground, a list of gaps for Gaussians, a pool for lamp places, a hash table for bounce light. No part of Ray tracks the total.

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
| Input of the instance tree | 64 bytes for each instance shown, room for 25 MB a frame | Processor, when a mesh moves or rays need other plants | Once, for a build | System memory | Fixed | Clean |
| Maps of shadow, canopy, hills and clouds | 210 MB, and the same again as a spare | Threads, 115 ms a refresh | Every frame | Video memory, written in place, then copied there | Fixed, all of it is renewed | Clean |
| Gaussians drawn in this frame | .6 GB | The card | Within the frame | Video memory | Coarser levels | Derived |
| Patches of bounce light | 25 MB, 43 MB with reflections, 83 MB with glass or metal | The card, 192 patches a frame | Every frame | Video memory only | A patch out of view gives way after a few frames | Dirty |
| Which places see the sun | 84 MB | The card, by rays | Every frame | Video memory only | The entry out of use | Dirty, quick to measure again |
| Which cells see a lamp | 18 MB | The card, by rays | Every frame | Video memory only | Cells out of use for 1,200 frames are freed | Dirty, quick to measure again |
| Places of lamps | 2.1 MB each, 128 on the card, 1,024 in system memory | The card | Every frame | Both. Copied out and back by the card | The place out of use for longest | Dirty, written back |
| Materials, lights, shapes | Kilobytes | Scene file, tracks | By each hit | System memory | Fixed | Clean |
| Textures and loaded captures | At most a quarter of video memory for textures, 144 bytes a Gaussian | Files, at the start | Every frame | Video memory | Left out, with a warning | Clean |
| Baked sets of textures, likely to come | About 157 MB for one set of 4096 x 4096 with color, height and roughness (4, 2 and 1 bytes) and its mip levels | Files | By each hit, a few pages of one level | Not there yet | Not there yet | Clean |
| Counts of what was asked and drawn | A few words a frame | The card | By the processor, two or three frames later | System memory | - | Feedback |
| Pictures | 4 bytes a pixel | The card | On request | System memory, then a file. Ray waits for the card | - | Feedback |

Sources: sizes from `live_land.h:66`, `splat.cpp:491` and `:162`, `light_field.h`, `light_memory.h`, `shadow_cache.cpp`, `world_tree.h`, `transform.h`, `physics_scene.h:25`, `image_textures.cpp:33`. Counts of a planet from the start of a log (12,600,393 vertices, 15,273,155 triangles, 385,025 instances). Times to make a tile were measured on one thread of the processor, on 23 December 2026, with a test program outside this repository, while the machine was partly busy. The time of a refresh is the mean of 64 in one flight from the ground to 400 km. The size of hierarchies is worked out from the formula in [RADV 26.3.1](https://gitlab.freedesktop.org/mesa/mesa/-/raw/mesa-26.3.1/src/amd/vulkan/radv_acceleration_structure.c), not read from the running program. System memory follows from the order of memory types in the same driver.

Six things stand out:

- **The largest item is one that nobody listed.** Hierarchies of ground reserve about 1.4 MB a slot, for the worst tree that the driver might build. The best tree would need about 1 MB.
- **A planet uses 5.8 to 6.0 GB of video memory,** and 6.5 to 6.6 since vertices moved there (figures of `--stats`, 23 December). All buffers get their size at the start from constants. Ray asks the driver for its budget, but only to show it (`frame_stats.cpp:52`). When a buffer does not fit, Ray stops (`ray_renderer.cpp:3344`).
- **There are three orders for one question,** all in `live_land.cpp`. Threads make the tile that looks largest first (line 421). Tiles are sent coarse ones first (642). They are dropped by last use (743 and 919).
- **A shortage of one resource is met by cutting another.** Any tile that finds no room makes the forest coarser (lines 688 to 695). When it was ground that found no slot, this frees nothing that ground could use.
- **Free room is not always usable room.** In six logged runs with fast flights and jumps, tiles found no place in 1 to 234 frames each. In all of these frames but one, 1.2 to 1.5 million places for Gaussians were free, judging by the size that the buffer had in the code of that hour. In one run, slots for ground and trees were left too. A tile needs one gap for all its Gaussians, 23,000 on average for the largest kind, so the free room was probably in pieces. The logs do not show the gaps.
- **System memory evicts too early.** A tile that nobody asks for is deleted after 1,200 frames, or 20 seconds at 60 frames a second (`live_land.cpp:729`), whether memory is short or not. Ray held at most 3 to 6.7 GB in the runs with `--stats`, on a machine with 130.

## How far paging carries

| Paging | In Ray | Does it hold? |
| --- | --- | --- |
| Page table | A tile knows its slot or its first Gaussian. The lists of a frame carry these numbers to the card | Yes, and tiles need no lookup for each read. Textures will, since a ray may hit any place of them |
| Working set | All tiles the camera asks for, and their parents | Better than in paging: it follows from the camera and need not be guessed from the past |
| Fault | A tile is wanted and not ready | No, see below. The coarser parent is drawn |
| Prefetch | The focus leads a turn by .3 seconds, lamps look .6 seconds ahead | Yes. Movement along a path is not predicted yet |
| Clean and dirty | Tiles are clean, collected light is dirty | Yes, and this is the most useful idea of all |
| Write-back | Places of lamps go to system memory and return | Yes. They are written each time, even when nothing changed since the last copy (`light_memory.h:237`) |
| Least recent use, second chance | `used + 5 < now`, then the oldest | In part. Past use is a guess at future use. The angle at which a tile is seen is known. Last use can decide among tiles that nobody wants |
| Thrashing, when pages are dropped just before they are needed again | Not noticed today | Yes, with another remedy: a program cannot need less memory, a picture can be coarser |
| Pinned pages, which may not leave | Roots and parents of all tiles shown | Yes. With four children each, parents add a third |
| Huge pages | One slot for each tile of ground, one gap for each tile of Gaussians | Fixed pieces avoid gaps that nobody can use |
| Pressure from other programs | The budget that the driver reports | Yes. On this machine other programs held 2.7 to 3.9 GiB of video memory during the runs |
| Tiers | Video memory, system memory, the seed | In place of the disk, data is generated again from the seed |

It breaks in four places:

1. **The card cannot wait.** A processor stops a program at a fault and runs another. A frame has nothing else to run, and Microsoft's guide says plainly that [GPUs do not support page faulting yet](https://learn.microsoft.com/windows/win32/direct3d12/residency). So everything has a coarser **fallback level** that is always there, and a fault becomes a request for a later frame.
2. **The slow step is another one.** Sending a tile takes 8 to 51 µs at an assumed 25 GB/s. Making it takes 6 to 55 ms, 390 to 1,840 times as long. To drop a tile from video memory costs almost nothing as long as system memory has a copy. To drop that copy is the real loss.
3. **What is dropped is still being read.** Two or three frames are on their way at once. A place may be used again only when the last frame that reads it is done. Ray waits five frames.
4. **Pages have a meaning.** The kernel sees bytes. Ray knows how large a tile looks, what can stand in for it and where the camera is going. That is why the choice belongs in Ray and not below it.

## What others do

- **Virtual textures** draw a small picture of the pages a view needs, read it back a frame late and load what is missing. A page that is not there is replaced by a coarser one. When more pages are needed than fit, [Software Virtual Textures](https://www.quaddicted.com/webarchive/mrelusive.com_20170131/publications/papers/Software-Virtual-Textures.pdf) (van Waveren, 2012, section 3.5) makes everything a little coarser above a high mark and finer again below a low one. Its talk of [2009](https://www.quaddicted.com/webarchive/mrelusive.com_20170131/publications/presentations/2009_siggraph/05-JP_id_Tech_5_Challenges.pdf) names the difference: ordinary virtual memory has to thrash there, and this does not.
- **[Sampler feedback](https://github.com/microsoft/DirectX-Specs/blob/master/d3d/SamplerFeedback.md)** is the same in hardware, with one map of what is wanted and one of what is there.
- **[Nanite](https://advances.realtimerendering.com/s2021/Karis_Nanite_SIGGRAPH_Advances_2021_final.pdf)** (2021, section on streaming) uses pages of one size, 128 KB, to avoid gaps. A first page of each mesh always stays, so there is always something to draw. The card asks for pages with a priority from the error on the screen, also for pages it has, and also for shadows, at a lower priority. The processor reads these requests without waiting and drops the pages of lowest priority. The tree that is searched for them is always there in full, so an object can ask for its finest level at once.
- **[Unreal's textures](https://dev.epicgames.com/documentation/unreal-engine/texture-streaming-configuration-in-unreal-engine)** have a pool of fixed size, one bias for all when it is too small, and a lower resolution for what is hidden.
- **[GigaVoxels](https://maverick.inria.fr/Publications/2009/CNLE09/CNLE09.pdf)** (2009) lets rays report which bricks they used and which they missed, drops by last use, and limits the upload for each frame so that the frame rate stays even.
- **Gaussians:** the [hierarchy of Kerbl and others](https://arxiv.org/abs/2406.12080) (2024) adds detail from system memory every two frames and cleans up every hundred, beside the drawing. [A LoD of Gaussians](https://arxiv.org/abs/2507.01110) (2025) keeps all in system memory and a cache on the card, drops by last use and writes changed ones back. It trains while it does so, which makes its Gaussians dirty. Ours are clean.
- **Linux** notices thrashing by a [shadow entry](https://github.com/torvalds/linux/blob/v7.3/mm/workingset.c), a small record in place of each dropped page. When the page returns, the entry tells how much was dropped in between, the *refault distance*. If that is less than memory holds, the page should have stayed.
- **Simulations on the card** leave their results there. [PhysX](https://nvidia-omniverse.github.io/PhysX/physx/5.6.1/docs/DirectGPUAPI.html) switches off the copies to the processor in this mode, and what the processor sees is then out of date. [Unity's readback](https://docs.unity3d.com/ScriptReference/Rendering.AsyncGPUReadback.html) avoids any stall with a latency of a few frames.

### What the driver and the kernel offer

Read from the sources of RADV 26.3.1 and Linux 7.3, which this machine runs. Not tried.

| Means | State | Use for Ray |
| --- | --- | --- |
| [VK_EXT_memory_budget](https://github.com/KhronosGroup/Vulkan-Docs/blob/main/appendices/VK_EXT_memory_budget.adoc) | There. The budget is the size of the memory, less what all programs use, plus what this one uses | Yes, as the one number to stay below |
| VK_EXT_memory_priority | Listed, but the number seems to go nowhere. The driver passes it on only for buffers in a list, and ordinary memory is not in that list. The kernel gives all of it the same priority | No |
| [VK_EXT_pageable_device_local_memory](https://github.com/KhronosGroup/Vulkan-Docs/blob/main/appendices/VK_EXT_pageable_device_local_memory.adoc) | Not listed | No |
| Sparse binding, which puts memory behind parts of a buffer | There for buffers and images | Later, if a buffer has to grow or shrink while Ray runs |
| Copies by region | There. The driver makes [a command of its own from each region](https://gitlab.freedesktop.org/mesa/mesa/-/raw/mesa-26.3.1/src/amd/vulkan/meta/radv_meta_buffer.c) | Yes, for some hundreds of regions, see below |

When video memory is full, the kernel moves whole allocations to system memory, those out of use for longest first, and the card then reads them over the bus. For optional moves back it allows 8 MB/s, or more at once when at least 128 MB are free ([amdgpu_cs.c](https://github.com/torvalds/linux/blob/v7.3/drivers/gpu/drm/amd/amdgpu/amdgpu_cs.c)). Ray's Gaussians are one allocation of 1.34 GB, so all of them would go at once. What that costs is known from loaded captures: three million Gaussians took 40.0 ms from system memory and 9.4 ms from video memory (commit bbaafbb). Ray has to stay below its budget by itself.

## Proposed decision

![The seed and files on the left, system memory in the middle, video memory on the right. Clean tiles are made once and sent when needed. Collected light is written back and loaded again. Ray trees are built on the card. One scheduler decides, and reads two or three frames late what was seen.](../media/streaming-tiers.svg)

1. **The scheduler is the center.** Ray already orders what is in view by priority: by the focus, by the angle of a tile, by lists of questions for rays. What has a high priority for drawing should also be there to be drawn. So one scheduler decides what is made, what is resident, what is sent next, what is written back and what is dropped.
2. **One number is the priority of a piece: how wrong the picture would be with its fallback level.** For tiles this is what `LiveLand::rank` already works out, the angle at which a tile is seen, weighted by the focus, now or .3 seconds from now. Among pieces that nobody wants, the one out of use for longest goes first. For light the number is the step in brightness.
3. **It holds all budgets:** bytes in video and in system memory, bytes sent in a frame, and time for making and sending. At the start it is told the budget of the driver and gives each kind its share, in place of the constants. Once a second it reads the budget again.
4. **Each kind implements five operations:** make it, send it, drop it, say what has to be kept, and name its fallback level. The data stays in the structures it has now. The scheduler sees only keys and numbers.
5. **A fallback level is always resident.** Parents stay as long as a child is shown. No frame waits. Pictures for a file still do.
6. **System memory is bounded by bytes and not by age.** A tile stays until its room is needed. Tiles cost about the same time for each byte, 37 to 74 ms of a thread for each MB, so priority alone can choose here too. A rule that weighs cost against size, such as [GreedyDual-Size](https://www.usenix.org/legacy/publications/library/proceedings/usits97/full_papers/cao/cao_html/node8.html), can wait until a kind differs by more.
7. **Only what changed is moved, in both directions.** A piece of light carries a mark when it was measured since its last copy. Its place is used again only after the copy, in the same list of commands, as light memory does it now. Maps are sent in blocks, see below.
8. **When too much is wanted, that kind gets coarser.** A lack of slots for ground makes ground coarser, and a lack of Gaussians makes forest coarser. It starts at a high mark and ends at a low one. This hysteresis prevents oscillation. A dropped tile leaves a shadow entry, as in Linux. If it comes back before a full budget of other data was sent, that counts as a return, and returns at rest mean that the marks are wrong.

### What the scheduler has to know

| It needs | Is it known today? |
| --- | --- |
| Where the view is, and where it turns | Yes. `Focus`, and `leading` for .3 seconds ahead |
| Where the camera will be | No. Only turns are predicted. Speed along the path is easy to add |
| How large a piece looks | Yes for tiles, by width over distance, lens and focus. Lamps have their distance. Patches of light have a score on the card |
| What lies below the horizon | Yes, `LiveLand::hidden` |
| What stands behind something else | Only as a sum: the card counts the Gaussians that show. It does not say which tiles they belong to |
| Whether light, shadow or a mirror needs a piece | In part. Trees have a rule for shadows into the view. Tiles have none. ADR-020 asks for three priorities, for sight, light and shadow |
| Bytes of a piece, and where it is | Yes, but in five separate lists |
| What it costs to make | No. It can be measured as pieces are made |
| Room and time that are left | The budget of the driver is only shown. The time of the card already limits the Gaussians drawn at rest |
| What was dropped and came back | No |

**Two levels stay apart.** The lists of ADR-016 hold up to 524,288 questions for rays and 192 patches in a frame. The card fills and orders them itself, since the processor would read them too late. The scheduler sets how long these lists may be. It orders thousands of pieces, not millions of questions. Which piece the questions came from is feedback for it.

### How late may it be

ADR-020 renews a thing when it would be wrong by a pixel. The latest time is therefore its distance times the angle of a pixel, over the speed of the camera across the view. A walker at 1.4 m/s has .6 s for a thing 1 km away and 2.8 s at 5 km. In flight at 150 m/s it is 5 and 26 ms, so distance adds hardly any time.

**This is no new measure.** The priority is the error now, and the latest time is how long until it shows. For a missing piece it adds nothing. For one that is there and ages, such as a map, it says when to renew it. It fills the field for the deadline.

| Case | What to do |
| --- | --- |
| A ball falls, a shadow moves | Add its own speed. A cloud shadow at 9 m/s, 1 km away, has 90 ms |
| A lamp is switched on | Nobody can tell a short delay, unless they pressed the switch |
| The camera turns | New pieces are due when they enter the view |
| It jumps | All is due now, so fallback levels show |
| A lens of 200 mm, not 30 | 6.7 times less time |
| A mirror | The whole path counts, and a curved one has its own angle |

**Cause before effect.** Distance alone breaks this: a far lamp could wait while the near wall that it lights changes at once. So a request may name the key it follows from, and is never shown before it. By reading the code, none of today's caches leads. Shadows of lamps, bounce light, reflections and the maps of trees and clouds use the state of this frame or an older one. Bounce light can lag by one to three seconds (ADR-014). No test checks the order.

### The scenes it has to serve

The priority is one rule for all kinds and all scenes: the size of a piece on the screen times how unsure its present state is. A wall of a nave that fills the view and was lit by a few rays has a higher priority than a tile of far forest that is off by a pixel. "Piece" means triangles, Gaussians, maps and places for light alike. The scheduler knows where the camera is and where it is going, so the same rule also decides which blotch on a wall is settled first.

A rule tuned on one scene can fail another. So every change to the scheduler runs on the same set, and each scene is there for one load:

| Scene | What load it puts on the scheduler |
| --- | --- |
| Cornell box in the meadow | Exact light indoors and a whole landscape through the opening |
| Nave of the cathedral by day | Large walls near the camera, lit only by bounces from small windows |
| Town by night | Some 2,000 lamps, most of them too small or hidden to matter |
| Lake, from the shore and from above | Reflections: the same world wanted twice |
| Crystals | Paths that bend, so what is needed lies outside the view |
| Tallgrass prairie | Very many thin things at every distance, all moving |
| Pendant, swinging | Light that is never at rest: each frame moves the diamond, its shadow and its sparks, so no cached light near it stays valid |
| Orbit, and the way down | The whole range of sizes, and new pieces faster than they can be made |

For each scene the set keeps the time of a frame, the error against a settled picture after a tenth of a second, one second and ten, and the bytes in use. A change passes when no scene gets worse by more than its noise, or when the record says which one does and why. For the pendant, which never settles, the error is taken against a settled picture of the same moment. No scene may have a rule of its own. The prairie and the limits for each scene do not exist yet.

### Mandatory and optional work

The scheduler follows the model of imprecise computation (summed up in [Bettati, 1992](https://people.engr.tamu.edu/bettati/Papers/rtss92.pdf)): a task has a mandatory part, which gives an acceptable result, and an optional part, which refines it and can be cut short. Almost all work in Ray is optional in this sense. A stale shadow lowers the quality of one frame, and a later frame corrects it. These deadlines are soft.

Some work has a hard deadline, because a missed step loses state: a body that misses its contact with the ground falls through it, or has to stop in the air. Such work gets a reserved share of the frame, outside of the priorities. The share is small, it has a name in the budget, and it covers only simulation steps near a contact and the ground they need. Drawing the body is optional work like any other. [Physics as a class of work](#physics-as-a-class-of-work) says which bodies need it.

Every kind of work, whatever module it comes from, reports three numbers for a piece: its cost, the screen-space error without it, and its deadline. The error is measured in pixels and in steps of brightness, so that light, land and moving bodies can be compared. The selection is a knapsack problem: the frame time is the capacity, and each piece has a cost and a benefit. [Funkhouser and Séquin, 1993](https://www.cs.princeton.edu/~funk/sig93.pdf) state it so for levels of detail and solve it approximately, since the exact solution is too expensive.

### Physics as a class of work

Measured, on `explore/drop`: 100 bodies in motion take .3 ms of a frame. `Fall` there splits bodies that are far apart into groups with a simulation each, and steps all of them on time, 120 times a second. Everything else below is expected and not built.

**Deadlines.** A group with a body that is in view, throws a shadow into it or is near the camera has a hard deadline in each frame. Any other group may be simulated later. It carries the time up to which it has been simulated. Its deadline is the earliest moment at which it could be seen or touched, less the time that catching up takes. It follows from bounds on the motion of the group, the camera and other groups. Two groups have to reach the same time before they can touch. Bodies at rest need no steps.

**Catching up has a limit.** Ten minutes are 72,000 steps, or 11 seconds of one thread for 100 bodies in motion, if .3 ms are two steps. So delayed groups are stepped in the background, and their lag is bounded. If the camera jumps, a group can miss its deadline. It then appears in its last state and continues from there.

**A batch is self-contained.** It holds the state of the group, the time span and the keys of the ground pieces, which are made from the seed. The result is the new state and the contacts. So a batch can run on any thread, and later on another machine, which makes the same ground from the same keys. Each group then has one owner whose result counts. Others predict the motion between updates, which is called [dead reckoning](https://sigsim.acm.org/conf/mskr/Courseware/Fujimoto/Slides/FujimotoSlides-19-DeadReckoning.pdf), and the owner sends a correction when the error passes a threshold. A machine that applies its own input at once goes back to the last confirmed state and repeats the inputs since then ([Bernier 2001](https://www.gamedevs.org/uploads/latency-compensation-in-client-server-protocols.pdf)). Bullet is not assumed to give the same result on two machines.

**Importance is a policy for each body.** It decides when a budget is short:

| Importance | Example | When memory is short | When time is short |
| --- | --- | --- | --- |
| Transient | A splinter, a spark | Removed, the oldest out of view first | Fewer steps, or removed |
| Persistent | A dropped ball or box | Its state is written back to system memory and loaded when its place is near | Simulated later |
| Essential | A body that the scene or the player depends on | Always kept | On time |

Today the 129th body replaces the oldest, whatever it is.

**Prediction.** Physics gives a swept bound for each body: the volume that it can cover in the next moments. It goes to the scheduler as a request with a deadline, for ground to collide with, for tiles to draw, and for light and shadow along the path. `Fall` does the first today, for .25 seconds ahead. A body whose ground is not ready stops in the air until it is.

**Traffic.** A transform takes 64 bytes, so 10,000 bodies are 640 KB a frame, or 26 µs at the assumed 25 GB/s. The processor writes them directly into video memory. Results of a simulation on the card go into cached system memory, since the processor reads video memory slowly, and arrive two or three frames late (see [both directions](#both-directions)).

### Aggregation

Many contributions below the size of a pixel are merged into one with the same total: far trees into a stand, distant lamps into a cluster, small waves into a distribution of slopes. [Lightcuts](https://www.graphics.cornell.edu/~bjw/lightcuts.pdf) does this for lamps, with a bound on the error of each cluster. Two conditions hold for every kind. The merged value has to conserve the total, of energy as of coverage, so a sample picked by chance is no substitute for the mean, and the gaps in a crown count as well as its leaves. And a cluster gets its priority from its own total, since many negligible parts can add up to a visible one. It is split when its error bound grows too large.

### Its boundary is plain data

The scheduler does not depend on Qt, Vulkan, threads or clocks. Numbers go in and orders come out, once a frame. `LightMemory` is built like this today and has tests without a card. It does not know what a piece is either. A kind is a number with a budget, and whoever asks for a piece works out its priority, from the focus, the horizon or whatever else counts there. So land, trees and clouds are examples in this record and no part of the boundary. An endless lattice of glass and lamps would use the same tables.

| Goes in | Fields |
| --- | --- |
| Requests | Key, kind, priority, bytes, deadline as a number of a frame, and the key it follows from, if any |
| Feedback | Keys that were made and what that cost, keys that were seen, keys that changed on the card, the last frame that the card has finished |
| Budgets | Bytes in each memory, bytes and milliseconds for a frame |

| Comes out | Fields |
| --- | --- |
| Make | Key, in order of priority |
| Upload | Key, place and length |
| Write back | Key, from where, to where |
| Evict | Key. The scheduler gives the place away again only when the frames in flight are done |
| Coarser | One factor for each kind |

The other side turns an upload into a `memcpy` or a copy by region, and a make into a job for a thread. The frames of a flight can be logged as these tables and played again without a card, so a rule can be tested on the same flight twice.

### Both directions

| What comes back | For what | How late it may be | How |
| --- | --- | --- | --- |
| Which tiles were seen | A lower priority for what is hidden | Two or three frames, since hidden tiles keep a fallback level | One word for each of 4,096 tiles, 16 KB a frame |
| Collected light of a place that is left | To have it on return | Seconds. It has to be out before its place is used again | A copy by the card. The processor need not read it |
| Places of bodies, if a simulation ever runs on the card | Sound, picking, a camera that follows | Two or three frames. Drawing reads them on the card at once | 28 bytes a body, 280 KB for 10,000 |
| Pictures | Files | Any | As now, with a wait |

None of these waits if each frame on its way has its own part of the buffer, and the processor reads that part when the frame is known to be done. Ray does so with its counts already. That buffer lies in memory without a cache for the processor, which does not matter for four words and would for 16 KB. The [guide of the Vulkan Memory Allocator](https://gpuopen-librariesandsdks.github.io/VulkanMemoryAllocator/html/usage_patterns.html) recommends `HOST_CACHED` memory for this.

Physics runs on the processor today, for up to 48 bodies, so nothing has to come back from it. The transforms of a thousand bodies would be 112 KB a frame on the way up, .7 % of what a frame could carry at 1 GB/s.

### Sparse updates

A list of regions for a copy, each with a start, a length and a source, is a run-length code. It names the runs that matter and leaves out the rest, and the card unpacks it without a decoder. Two kinds of runs can be left out, and they need different work:

- **Runs that are empty.** One fill clears the buffer, then only full blocks are sent. The processor sees them while it draws the map.
- **Runs that did not change.** The processor has to compare with the last map, which reads both, 134 MB each, or has to mark the blocks below each tile that came or went. Marks are better: they also say which blocks need not be drawn again.

What can be sent in parts:

| Data | Today | In parts? |
| --- | --- | --- |
| Ground, Gaussians of a tile | One run for each new tile | Done. Within a tile all is new |
| Transforms | Ranges of a tile, in the commands. With tracks or physics all of them, even if one moved | A list of the moved ones is known already (`changedPose`). It helps with many instances, not with 48 bodies |
| Input of the instance tree | Written anew when the list changes, .2 to 5.3 MB for 2,300 to 82,700 plants | Little to gain, since the tree is built anew from all of it |
| Map of tree shadows | All 134 MB for each refresh | Yes, see below |
| Map of clouds | All 67 MB, after 7.5 km or when the sun turns | Yes for a flight, no for the sun |
| Canopy, hills | 4.2 MB each | Not worth it |
| Places of lamps, patches of light | 2.1 MB a place, patches not at all | The place of a patch in the table is a hash, so there are no runs. The card has to gather the full ones into a list first |
| Pages of textures | None yet | The page is the part |

**Counted from real maps.** The trees and clouds around the start of the planet were drawn on the processor as `fillShade` and `fillClouds` draw them, before and after 250 m or 7.5 km of flight and before and after a turn of the sun by .37 degrees, just above the limit for a refresh. Ray lays the map of tree shadows anew around the trees each time, with another corner and another size of cell, so that no cell stays the same. The map of clouds moves with the camera by parts of a cell. "Fixed grid" means that the cells keep their size and their place in the scene, 1.2 m in place of 1.13 for trees, and that the map wraps around at its edges.

Each entry has the megabytes, then the regions if the cells of a block lie together, then the regions if the map lies in rows as now. A megabyte is a million bytes. The program lies outside this repository.

| Map | Left out | Blocks of 16 | Blocks of 32 | Blocks of 64 |
| --- | --- | ---: | ---: | ---: |
| Tree shadows, 134.2 MB, as now | Empty | 38.1 / 532 / 8,512 | 40.6 / 207 / 6,624 | 44.5 / 76 / 4,928 |
| Fixed grid, 250 m | Unchanged | 16.8 / 567 / 9,344 | 18.4 / 260 / 8,640 | 21.2 / 126 / 8,448 |
| Fixed grid, 250 m | Both | 6.2 / 268 / 4,288 | 7.4 / 121 / 3,872 | 10.1 / 63 / 4,032 |
| Fixed grid, sun turned | Both | 34.6 / 517 / 8,272 | 37.0 / 191 / 6,112 | 40.8 / 78 / 4,992 |
| Clouds, 67.1 MB, as now | Empty | 57.4 / 971 / 17,200 | 64.4 / 96 / 4,960 | 67.0 / 3 / 2,176 |
| Fixed grid, 7.5 km | Unchanged | 12.2 / 194 / 3,408 | 13.2 / 81 / 2,944 | 14.7 / 40 / 3,008 |
| Fixed grid, 7.5 km | Both | 11.0 / 316 / 5,280 | 12.9 / 89 / 3,168 | 14.7 / 40 / 3,008 |
| Fixed grid, sun turned | Both | 56.9 / 1,002 / 17,680 | 64.3 / 98 / 5,088 | 66.8 / 4 / 2,240 |

"Both" does not count the blocks that have become empty and need a fill. For tree shadows after 250 m these are up to 1,337 blocks of 32.

- **Tree shadows after a flight need an eighteenth** of what is sent now, but only on a fixed grid.
- **A turn of the sun changes every full cell,** because the map is seen from the sun. Leaving out what is empty still saves two thirds for trees and next to nothing for clouds.
- **Without blocks the lists get long.** Cell by cell, tree shadows have 42,770 runs that are not empty and clouds 72,917.
- **Blocks have to lie together in the buffer.** In rows, each block becomes 16 to 64 regions.

**When is the whole cheaper?** After 47 refreshes in one log, the step that copies the maps rose by about 1.0 ms at its highest, for 143 to 210 MB and with hierarchies built in the same step. A copy of the tree shadows within video memory therefore takes about .6 ms or less. If one region costs .5 to 2 µs, which is a guess, the whole is cheaper from 300 to 1,300 regions on. The proposal draws the line at 500 until it is measured. For a copy from system memory over the bus the whole would take 5.4 ms, and the line would lie ten times higher.

The main gain is not on the card. Threads write the spare map over the bus, and there the number of runs hardly matters. Fewer bytes cross it, the spare of 210 MB can shrink, and with marks the threads draw only what changed. A refresh of all maps takes them 115 ms on average today.

**Three ways to do it:**

| Way | For | Against |
| --- | --- | --- |
| Copies by region | Exists everywhere, no change to memory | A command for each region |
| A list of blocks and one compute pass | One command for any number of blocks | A shader of our own, and a barrier |
| Sparse binding | Empty blocks take no memory, up to 90 MB less for tree shadows | Every change goes through the kernel. It saves room and sends nothing faster |

Copies by region come first.

### Room for tiles in one buffer

A tile of Gaussians needs one gap, and the present rule only adds up the free room. After a flight around the planet a landing elsewhere stayed coarse for good. The log shows 5.8 million free Gaussians and the same 88 tiles waiting for 2,192 frames. Tiles of whole forest close by hold up to 59,000 Gaussians and other tiles of main at most 5,500, so the free room is in pieces that are too small. A tile in the high clouds of `explore/sky` holds up to 121,705.

Dropping more tiles does not help: tiles in use lie between those out of use. Two layouts do. Figures are from a replay on the processor with real tile sizes, for 8 landings on main and for 5 with storms everywhere, where more is wanted than fits:

| Layout | Main: settled within | More than fits: settled within | Longest step in a frame | Wasted |
| --- | ---: | ---: | ---: | ---: |
| Gaps, cleared by moving tiles in use (`fix/landing-room`) | 42 frames | 32 to 77 frames | 3.2 ms on main, 6 to 21 ms when overfull | None |
| Pages of 256, resolved on the processor (`fix/landing-pages`) | 2 frames | 2 frames | .1 to .6 ms | 2.2 % |

The layout in pages and its measurements are by Omar. The shaders do not change. A level that lies in several pieces takes several entries in the list of what is in view. The time per frame of either on the card is not measured yet.

**When to change to pages:** when moving tiles takes more than 1 ms of a frame in a flight, or when more than 90 % of the buffer is in use. `explore/sky` is close to the second: it holds 21.4 of 24 million Gaussians at the start, 89 %, tiles out of use included. In the replay the first limit is passed already, in single frames after a landing. So pages are the likely choice, once their pictures and times on the card hold.

**What gives way when all is in use:** a tile without room is refused for 300 frames, its coarser parent stays, and its siblings give their room back. So nothing waits for ever. The reserve of 1.5 million is only kept ahead of time and never holds back a tile that is wanted.

### First users, in this order

1. **Put each buffer in the right place,** by who reads it. This needs no scheduler.
2. **Budgets and counts.** The scheduler starts as a list of what lies where, shown by `--stats`, and sets the sizes at the start.
3. **Tiles of ground, forest and sky.** One priority for all three steps, system memory by bytes, and coarser ground when ground is short. This replaces `makeRoom`, the rule of 1,200 frames and the shared `lacking`.
4. **The map of tree shadows,** on a fixed grid in blocks.
5. **Places of lamps,** with the mark for changed ones. `LightMemory` keeps its choice of places.
6. **Light of a scope that is left.** The first new kind.
7. **Pages of textures,** when baked sets arrive. A page of 128 x 128 texels takes 64 KB at 4 bytes, and a color image of 4096 x 4096 has 1,024 of them in its finest level. A coarser mip level is the fallback. Two things are new: the card has to report which pages its rays wanted, since the processor cannot work that out, and it needs a small table that leads from a page to its place. Files on disk then become a tier of their own.

These stay as they are: today's textures, models of plants, the tables for sun and lamps, the buffers for the Gaussians of one frame, the buffers of physics and pictures. They have a fixed size or no better place to be. The scheduler only counts them.

There is no general allocator and no thread of its own in this proposal. Made tiles are not kept on disk, until a start from a known place is too slow.

## Experiments

Each has its limit set beforehand. GPU times are medians of 600 frames at 1833 x 997, from three runs of each version in turn. The first three are cheap. Of the later ones, number 8 is the smallest that tests sparse updates.

1. **Buffers in the right place.** Ground indices, the input of the instance tree, materials, lights and shapes go to video memory with `createDirectBuffer`, one at a time. Views: the shore of the lake, the flight at 150 m/s and the Cornell box in the meadow. A buffer moves for good if a view gains .3 ms, or if the slowest 5 % of the frames of the flight gain 1 ms. `update()` may take .2 ms longer at most. The guess is that materials and shapes gain, and that indices do not, since only a build reads them.
2. **Where the room goes.** Log the bytes of each kind, the size of the hierarchies from the driver, the largest gap for Gaussians, and tiles that return after they were dropped. This changes nothing in the picture. If the largest gap falls below 23,000 Gaussians while a million are free, Gaussians get pages of one size. If hierarchies of ground take less than 1.8 GB, the estimate above is wrong and the order of work changes.
3. **There and back.** Fly 60 seconds at 150 m/s and return the same way. System memory for tiles is bounded by 8 GB in place of 1,200 frames. On the way back at least 90 % of the tiles come from system memory, and tiles stand in for finer ones at most a tenth as often as on the way out. Gaussians filled 11 MB a second in a level flight and 40 MB in the climb to orbit, so 8 GB should last for 200 seconds or more. Ground is not in that figure.
4. **Gaussians of 16 bytes** in place of 56, which frees 960 MB. A test of single tiles on the processor differed by .09 to .16 of 255. Three views may differ by .2 of 255 on average, a slow turn may not flicker more than now, and the GPU may take .3 ms longer.
5. **A card with 8 GB.** Ray gets a made-up budget of 4.5 GiB, which is about what 8 leave beside the other programs of this machine. The tour from the forest to orbit starts, never exceeds the budget, shows no hole, and takes at most a tenth longer for a frame. At rest no tile returns after it was dropped.
6. **Another program wants memory.** A second program takes 16 GB while Ray runs. Ray is below its new budget within a second, and the kernel reports nothing as moved out (`amd-evicted-vram` in the `fdinfo` of the process). If buffers of fixed size cannot do this, sparse binding in blocks of 64 MB is the next step.
7. **Hidden tiles.** The card reports which tiles it saw. In one logged flight the median share of Gaussians in view that nothing hid was .49. The limit is a quarter fewer Gaussians kept for the same picture, and full detail .3 seconds after a hill gives way.
8. **Only the blocks that changed.** The map of tree shadows gets a fixed grid of 1.2 m and blocks of 32 x 32 that lie together. Full and changed blocks are sent, and blocks that became empty are filled. In the flight at 150 m/s a refresh sends at most 10 MB in place of 134. Pictures may differ by .2 of 255 on average from the same grid sent whole, which finds missing blocks, and the copy takes at most .3 ms on the card. The same build copies the whole map in 100, 300, 1,000, 3,000 and 10,000 regions, which gives the line at which the whole is cheaper. With a sun that moves the gain is a factor of three to four and not eighteen.
9. **Light that waits.** Leave a lit room for 60 seconds, fill the table with other places, and return. The first frame differs from the settled one by at most .2 of 255 over blocks of 20 pixels, which is what a tour of Sponza reached with a larger table (ADR-014). A room of 8 x 8 x 4 m has about 4,400 patches of .24 m, 284 KB with their places. To measure them again takes 2.3 seconds or more, at 192 patches a frame and at least six turns for each. To copy them back takes about 11 µs.
10. **Error estimates that calibrate themselves.** The priority rests on an estimated error, with a factor for each kind of work that was chosen by eye. When a piece is refined, the refined value stands beside the estimate, so the true error is known at no extra cost. Correct the factor of that kind by a small step in each frame, as a feedback controller would. Low estimates are then refined less often and could never be corrected, so a small share of the pieces is sampled at random, regardless of priority. First test: the focus, whose benefit is unclear: in a turn of the camera a first repeated measurement gives 9.2 ms with it and 8.9 without. Passed when no scene of the fixed set gets worse and at least one gets better without a factor set by hand, and when the factors converge and do not oscillate.
11. **Physics later.** 1,000 bodies in 20 groups, 18 of them out of view, roll on a slope. The delayed groups may take as long as they need, up to their deadline. When the camera turns to them, each is at the present time in the first frame that shows it, and each body lies within 1 cm of the run without delay on the same machine. The main thread spends at most a third of the time that it takes with all groups on time. `Fall` holds 128 bodies today, so its limit has to go first.

## Consequences

- Ray fits smaller cards and leaves room for other programs. Today it needs a card with about 10 GB to be safe (a guess from the figures above).
- One priority and one scheduler can be wrong for everything at once. Each kind therefore keeps its present rule behind a switch until its experiment has passed.
- System memory grows from about 3 GB to as much as 11.
- Dropping by priority can starve tiles behind the camera. The rule for what can be reached soon, from ADR-020, has to hold them at a coarse level.

## Open questions

- How are an angle and a step in brightness compared? One pixel against one step of 255 is a start and has not been tried.
- Shadow, light and mirrors need tiles that are not in view. A tile reported as hidden may still throw a shadow into the view. Nanite asks for shadows at a lower priority. How much lower fits here?
- Patches of light are found by their place in the scene. When the scene moves with the camera on a planet, stored patches need new addresses. ADR-019 (nested frames, on `explore/coordinates`) keeps places in the frame of the body, which would serve as a lasting key.
- The rate of the bus on this machine has not been measured. 25 GB/s is assumed, and the theoretical limit is 31.5.
- **In which language is the scheduler written?** Rust has been raised for parts of Ray, and nothing is decided. This piece is the natural place to try it, since only plain data crosses its boundary. A trial of this one piece would settle it: both versions play the same logged flights, and are compared by time per tile, by build time and by the faults that are found. Until then it is C++ like the rest.
- Should a map of tree shadows for a moving sun be laid another way, so that a small turn changes less?
- Can ground do with less than a hierarchy for the worst case? A build could be measured and copied into a smaller place, which needs places of different sizes again.
- Does the priority of an allocation reach the kernel after all, by a way that reading the sources has missed? Experiment 6 can show it.

## Alternatives

- **Leave it to the kernel.** No work, and it helps every program. The kernel moves whole allocations without knowing what they mean, and brings them back slowly.
- **Real pages with sparse binding** for all data. One range of addresses, with memory only where needed. Changes go through the kernel and the page table, and a tile would still need a priority, a fallback level and a budget.
- **Let the card decide,** as Nanite does for clusters. It knows best what it sees. Our tiles are made on the processor, by functions that need doubles, and there are a few thousand of them and not millions.
- **Keep one rule for each kind,** and mend each where it fails. This is the cheapest today. No part would track the total, which is how 648 MB came to lie in the wrong place.
