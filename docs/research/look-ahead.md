# Looking ahead along the flight

> Parked on 25 December 2026. It works, but gains too little to pay for its time in each frame. The code is on the branch `feat/look-ahead` and not in `main`.

**The idea.** A tile is requested when the view already needs it. A second walk through the quadtrees starts at the place that the camera will reach at its present speed, and requests the tiles of that place early. They get only what the view leaves free, and give way at once.

**Measurements.** One scripted flight over `scenes/planet/continents.scene` on a Radeon RX 7900 XTX, on 25 December 2026, two runs in opposite order, each alone on the machine. The table has the share of the forest in the picture that waits for finer tiles, in percent, for the first and the second run.

| Part of the flight | Without | With |
| --- | --- | --- |
| Level at 465 m above the ground | .1, .1 | 0, 0 |
| Turning at 465 m | .1, not usable | .4, 0 |
| Level at 3 km | 1.8, .8 | .2, .1 |
| Dive from 20 km | .8, .9 | .1, .1 |
| Dive from 400 km | 1.8, not usable | .4, .3 |

- **There is little to gain.** Tiles arrive within one to five frames on average, and nothing large was two levels too coarse for longer than .06 seconds in a usable run. The gain is at most 1.6 points.
- **The guesses are good.** At least 97.8 percent of the tiles made early were needed later, and 97.2 with a fixed time ahead. In a turn on the spot there are hardly any, since the place does not tell what the view turns to.
- **The second walk costs .4 to .9 ms** in a frame, except in the turn. The limit was .1 ms.
- **What the keys ask for adds nothing** to the present speed. A simulation with the rules of `ground_split.h` showed that before anything was built.
- **A fixed time ahead of .3 seconds** is no better than one that follows how long tiles take, and mostly costs more.

**Not usable, and not known.** In the second run without looking ahead, the turn began before its tiles had arrived, and the dive from 400 km ended at 112 km. Both are left out. Pauses of up to 6.4 seconds, which come from the private display and not from the land, are in most parts and could not be removed afterwards. An earlier run on a busy machine, with 6.6 percent waiting in the dive from 400 km, showed a larger gain. The number of tiles made is not comparable, as the flights did not cover the same way. The commands with which a script held the keys are not on the branch.

**If someone takes it up again.** The walk need not start at the roots. All tiles above those that are shown have split already, so it can start at the shown ones, together with a short list of children that may come over the horizon. It could pay where tiles take longer: on a slower processor, or with content that costs more to make.
