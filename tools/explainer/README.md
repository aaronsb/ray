# Pictures, times and diagrams of the explainer

The pages [How Ray draws a frame](../../docs/how-it-works.md), [How light gathers](../../docs/how-light-gathers.md) and [How a land grows](../../docs/how-land-grows.md) describe the engine as it is on `main`. When the engine changes, these steps bring them up to date.

```sh
python3 tools/explainer/explainer.py pictures   # or the names of some
python3 tools/explainer/explainer.py times      # one round, about six minutes
python3 tools/explainer/explainer.py tables
python3 tools/explainer/diagrams.py docs/media
```

- [shots.json](shots.json) has the scene, view, camera and options of each picture and each measurement.
- `pictures` cuts and saves them small. Shaded pictures become JPEG, 1,600 pixels wide at most, with full color for every pixel. Those with detail everywhere have `"small": true` and get 1,280 pixels. Pictures of flat colors have `"flat": true` in `shots.json` and become PNG with 256 colors at full size, since their small blocks would blur.
- `times` adds a round to [times.json](times.json). Each round has its own commit, card, driver, size, date, load, and number of threads that the processor runs at once, as `processors`. The load is the mean of one minute, taken before and after the round, and the higher one counts. The commit is the last one that changed the engine or a scene, so commit and build before you measure. Another commit starts anew.
- The tables take the rounds that share commit, card, driver, size and `processors` with the last one, and print the least and the most of all of them, with the load of each. Load does not simply slow the card. In the rounds of 24 December 2026 a second round on a busier computer was up to 25 % slower (ridge) and up to 13 % faster (box-one-shader). Take more rounds before you conclude from a smaller difference. Columns that split a frame into steps, and those that count things, come from the fastest round.
- `tables` writes everything between `<!-- times:name -->` and `<!-- /times -->` in the pages, with a line that names the source. Do not edit there by hand. The sentences around the tables should hold when the numbers move a little.
- [diagrams.py](diagrams.py) draws the diagrams, measures all text and complains about words that collide or stick out. Render the result with `rsvg-convert` on white and on `#0d1117`, and look at it.
- `--ray` names another program than `build/ray`.

| For | You need |
| --- | --- |
| `pictures` and `times` | a Vulkan device with ray queries, `kwin_wayland`, `dbus-run-session` |
| `pictures` | ImageMagick |
| `times` | `vulkaninfo`, which names the driver, and `git` |
| `diagrams.py` | Pillow and the font DejaVu Sans |

Building Ray needs none of these. Pictures and times run on a virtual display of 60 pictures per second. The size of the window includes a frame, whose width follows from the theme of KWin. If a picture comes out in another size than the crops are made for, `pictures` stops and says so. Nothing else should use the card meanwhile.

What a branch changes belongs into the section [Work in progress](../../docs/how-it-works.md#work-in-progress) until it is on `main`. Then it moves to its place in the text.
