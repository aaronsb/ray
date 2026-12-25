# The stars around a star

`neighborhood` makes up the stars that somebody would see from a system, and the way to the center of its galaxy. It needs one number, the seed of the star. **None of these stars is real, and no star catalog is read.** What is real is how many stars there are of each brightness near the Sun, and how they thin out above the plane of the galaxy.

```sh
cmake -S tools/neighborhood -B build-neighborhood && cmake --build build-neighborhood
./build-neighborhood/neighborhood 190                       # as JSON, the brightest first
./build-neighborhood/neighborhood 190 --lights > sky.lights # for far-lights in a scene of Ray
ctest --test-dir build-neighborhood
```

## The data

The first line says where the numbers come from and which units they have. The second one is the center of the galaxy, with the `pole` at a right angle to its plane. Each line after that is a star.

```json
{"id":"s13-1","kind":"star","toward":[0.1,0.7,0.7],"distance":1.22,"magnitude":1.2,"absolute":5.8,"class":"G","giant":false,"temperature":5250,"origin":"made up"}
```

- **`toward`** has length 1, in the axes of the system: y is up from the plane of the orbits, as in [places.h](../system/places.h).
- **`distance`** is in parsecs, and `temperature` in kelvin. `magnitude` is how bright the star looks from the system without any air, and `absolute` from 10 parsecs.
- **All stars down to magnitude 6.5** are in it, about 9,200, and all within 5 parsecs however faint, about 53. So the nearest ones are there too.
- **The same seed gives the same stars.** Looking for fainter ones adds stars and moves none.
- **It stands beside the system.** No body in a kept file changes for it.
- **`--lights`** writes the direction, the light in lux and the color of each star by its temperature. The directions are those of the system, so a scene on a planet has to turn them first.

## Where the numbers come from

| What | From |
| --- | --- |
| Stars for each absolute magnitude from -6 to 19 | [LeDrew 2001](https://articles.adsabs.harvard.edu/pdf/2001JRASC..95...32L), table 1 |
| Height above the plane by class, 50 to 130 parsecs, and 150 for giants | [Bovy 2017](https://arxiv.org/pdf/1704.05063), table 1 and figure 17 |
| Temperature on the main sequence | [Pecaut and Mamajek 2013](https://www.pas.rochester.edu/~emamajek/EEM_dwarf_UBVIJHK_colors_Teff.txt), version of 2022 |
| Classes of giants | LeDrew 2001, table 2 |
| The center, 8,275 parsecs away | GRAVITY Collaboration 2021 |

These are free choices:

- **Dust takes 1 magnitude for each 1,000 parsecs.** It was chosen so that the count fits: the Bright Star Catalogue lists 9,110 objects down to 6.5. So this count is no test of the tables. With 0.7 it would be 9,900 stars, and with 1.2 it would be 8,800.
- **The share of giants** is 45 % down to absolute magnitude 1 and falls from there. This is the weakest number. It gives 5.5 giants in 10,000 cubic parsecs, where LeDrew has 6.3 and Bovy 3.9.
- **A giant of any brightness** can have any of the four classes. Real ones do not, and the brightest are often blue.
- **Stars brighter than class A** are as close to the plane as class A, and those fainter than G as far as G.
- **The system lies in the plane,** as far from the center as the Sun, whatever its star is. The seed only draws how it is turned.

A few seeds have a very bright star nearby. Seed 190 has two brighter than magnitude -2.9, as about one seed in 240 has two beyond -2.5.

## What is missing

- **The band of the Milky Way is the next step.** It is the light of all the stars too faint for this list, and a night sky looks bare without it. It has to follow from the same numbers, the plane and the center.
- White dwarfs, double stars, star clusters, and clouds of gas and dust. Dust makes stars fainter here, and does not redden them.

## What may come in its place

This is a stand-in for a galaxy that knows where its stars are. Such a scope can fill the same `Sky` ([neighborhood.h](neighborhood.h)) or write the same lines. So whoever reads them takes what is there, and nothing about how it was drawn: not the form of an `id`, and not the number of stars.
