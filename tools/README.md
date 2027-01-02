# Ray diagnostics

| Question | Tool |
| --- | --- |
| Can a curved Gaussian replace several grass splats? | [Prairie flight and GPU measurements](curves/README.md) |
| Does the sea cover a selected point? | [Terrain measurement](#terrain-measurement) |
| How much open water lies upwind of a point? | [Shoreline map](#shoreline-map) |
| How well does a Gaussian approximate the slopes inside a pixel? | [Slope comparison](liquid/slope.py) |
| What does a single reflection miss between waves? | [Wave patch reference](liquid/patch.py) |
| Where are the climate zones and coastlines? | [Planet maps](worldmap/README.md) |
| How did the archived ADR-025 weather fronts and cloud types fit together? | [Weather maps and slices](sky/maps.py) |
| Where does the frame time go? | [Frame timings and diagrams](explainer/README.md) |
| How often did Wayland present a surface update? | [Presentation timing](../docs/presentation.md) |

## Terrain measurement

Use `wind_fetch --point TERRAIN LAT LON [CELL_M]` to sample a built-in
terrain on the CPU without a scene, camera, or GPU. The terrain key is the
part before `@` in a Ray address. These two points are about 900 m apart.

```sh
cmake --build build --target wind_fetch
./build/wind_fetch --point 1-plates-sea0.11 27.6936909 -86.8752053 2
./build/wind_fetch --point 1-plates-sea0.11 27.697865396337683 -86.86737370363295 2
```

The first point is dry. The second lies under about 18.7 m of sea.
Each call returns one JSON object at the coordinates supplied, with
latitude positive north and longitude positive east in degrees.

| Fields | Meaning |
| --- | --- |
| `provider`, `revision`, `terrain` | `ray.terrain`, contract revision 1 and the canonical built-in terrain key |
| `latitudeDeg`, `longitudeDeg`, `radiusM` | Exact radial selection with zero footprint radius |
| `cellM` | Terrain filter width in metres from 0.01 to 100000. Default 16 matches the fetch grid centre. Use 2 for the centre of Ray’s `site-sample`. |
| `referenceRadiusM`, `groundM`, `seaLevelM` | Reference sphere radius and heights above it in metres. A missing sea gives a null level. |
| `seaFraction`, `seaCovered`, `depthM` | Requested whole-surface share, whether ground lies at or below an existing sea level, and depth in metres. Dry points give zero depth. |
| `assumedDepthM` | Estimated depth for continuous seas only |

This static measurement excludes scene clearings and lakes. A covered
point can be frozen. Supply phase, material, observation time and body
identity separately. External height maps require their original data and
are rejected. Invalid requests return a nonzero status with a diagnostic
on standard error.

### Compare terrain footprints

`wind_fetch --footprint TERRAIN LAT LON RADIUS_M CELL_M` returns the
selection and a `points` array ordered center, east, west, north, south.
Each entry follows the point contract above and adds a `name`. The four
neighbors are displaced on the sphere by the requested radius in metres,
which must be positive and at most a quarter circumference. The filter
width `CELL_M` is independent of this radius.

Check for `"footprints":["1"]` under `ray.terrain` in `wind_fetch --forms`
before batching. One batch shares a single built-in terrain construction.

```sh
printf '%s\n' '[[27.6936909,-86.8752053],[27.697865396337683,-86.86737370363295]]' |
  ./build/wind_fetch --footprints 1-plates-sea0.11 25 2
```

Send a single JSON array to standard input and close the stream. Supply
1 to 1024 pairs of numbers in degrees, latitude first (−90 to 90), then
longitude (−180 to 180). The input limit is 128 KiB including whitespace.
The result is one JSON array of complete `--footprint` objects in input
order, including duplicates. A malformed request or a failed measurement
rejects the entire batch with a nonzero exit and no standard output.

## Shoreline map

Run these commands from a configured Ray checkout. Replace the example with the output of `ray copy-address`. Python uses only its standard library. No GPU is needed.

```sh
cmake --build build --target wind_fetch
./tools/liquid/fetch.py '1-plates-sea0.95@0,0,500,60,-10' -o fetch.html
```

Open the file in a browser. Pick a water point and turn the wind. The yellow line measures fetch, the distance over water to the first upwind shore. The map averages five directions with Gaussian weights. A ≥ sign marks a lower bound where a ray left the grid. The bars compare Ray’s wave model at that estimated fetch with the same wind over 500 km. They cannot predict reflection brightness.

Use `--toward 65` for wind blowing toward compass bearing 65° and `--speed 9` for 9 m/s. These are the defaults. Both the tool and live sea support explicit calm. Ray defaults to 6 m/s when no sea or scene wind is supplied. Use `--build DIR` for a different build directory. For a negative planet seed, put the address last after `--`.

The [sampler](liquid/fetch.cpp) uses Ray’s terrain and [wave spectrum](../src/parametric/land/waves.h). It samples a 10.24 km square at 32 m spacing and shows its central region. Narrow channels can disappear at this resolution. Built-in planets with a sea work. Addresses omit scene lakes, ice cover, liquid properties and wind. The map assumes open water at or below sea level, the default liquid and Earth gravity. This is an offline diagnostic and leaves the renderer unchanged.

The extended sampler invocation also compares two points in its JSON output.

```sh
./build/wind_fetch '1-plates-sea0.11@27.6936909,-86.8752053,194.65,58.95,-11.30' 9 9.81 1000 0.0728 65
```

`contrast.sheltered` and `contrast.open` share the initial `probe` format.
They lie 10% and 90% along the continuous wet line through the probe parallel
to the wind, within the central 60% of the grid. All three samples use the
same terrain, fetch calculation and wave spectrum. Both direct and weighted
fetch must span at least four cells and increase by a factor of two or more
between the points. A clipped ray or insufficient contrast produces
`status: "unavailable"` and a reason. Shelter here means a shorter upwind
reach at the same wind speed.
