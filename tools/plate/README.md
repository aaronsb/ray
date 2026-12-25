# A picture of any body

`plate` draws one body of a star system as a small picture, nearly full, from the data that [`system`](../system/README.md) prints. It uses the processor alone and takes about a quarter of a second, so a window can start one for each body and let the pictures fill in.

```sh
cmake -S tools/plate -B build-plate && cmake --build build-plate
./build-system/system 190 | ./build-plate/plate p4 > p4.png        # 192 pixels
./build-system/system 190 | ./build-plate/plate p4.m1 96 > m1.png  # any size from 8 to 2048
```

Without a name it draws the last body it reads. The background is transparent. The ball fills 92 % of the width at its equator, whatever its true size. The tilt leans to the right, and the light comes from the upper left.

`ctest --test-dir build-plate` checks that the same data gives the same picture, and that kinds of bodies differ as they should.

## What a look rests on

| Property | What it does |
| --- | --- |
| `class`, `ice`, `iron` | Rock, ice with dust, a hull, or a giant, and how dark it is. Cold rock with more than 2 % of ice wears a crust of it |
| `balance` | The clouds of giants and hulls, melted rock, frozen seas, frost |
| `day`, `gravity`, `radius` | How flat the ball is, and how many bands a giant has |
| `water` | Seas, ice, or neither where it boils away. Without this word the warmth decides |
| `pressure`, `carbon-dioxide` | How much the blue edge shows. Above 10 bar and one half of carbon dioxide, clouds all around |
| `methane` | Orange haze, made from it by sunlight, if there is more than about a tenth as much as of carbon dioxide |
| `latitudes`, `white`, `cloud` | A climate: warmth from the south pole to the north, and the shares under ice and under cloud. The picture covers just these shares, ice in the coldest places and on heights |
| `sea` | The share under water |
| `tilt` | Which way bands and caps lie. Without a climate the ice moves to the equator beyond 54 degrees |
| `air` | A thin edge, blue or as orange as the haze, brown rock, few craters |
| `age` of the star | The number of craters |
| `color` of the star | The color of all light |

Everything else is odds from the seed of the star and the name of the body, so a body always looks the same.

## What is guessed

If a guess decides the look, the program says so in one line on its error output, such as `guessed: warmth from air, depth of the water, clouds`. The picture carries the same words as PNG text under the name `guessed`, so a figure can mark it.

- **Warmth from air.** Without a climate in the data, rock that can keep air gets 33 K on top, as on Earth. The same holds where the climate says in `doubt` that the body lies outside of what its model was tried on. That decides where a sea is frozen, unless `water` says that all of it is, or that it boils away.
- **Climate.** With `settled` false the years of the climate do not repeat, and the picture shows the last one.
- **Water.** Without `sea`, the share of ice stands for all water, and all of it lies outside, in the lowest places.
- **Frost** of the air itself lies where the year is darkest, unless a climate says where.
- **Haze.** That methane makes haze is known from Titan and from the laboratory. How dense it gets is a guess.
- **Clouds** are drawn only by a climate, or around the whole ball: thick air of carbon dioxide lies under clouds, after the one case of Venus.
- **Air.** The blue edge is wider than true, or nobody would see it.
- **Life, weather, rings.** Nothing is known about them, so there is no green, no weather, and no ring.
- **Wind on giants** is drawn between 20 and 150 m/s.
