# Ray diagnostics

| Question | Tool |
| --- | --- |
| How much open water lies upwind of a point? | [Shoreline map](#shoreline-map) |
| How well does a Gaussian approximate the slopes inside a pixel? | [Slope comparison](liquid/slope.py) |
| What does a single reflection miss between waves? | [Wave patch reference](liquid/patch.py) |
| Where are the climate zones and coastlines? | [Planet maps](worldmap/README.md) |
| How do weather fronts and cloud types fit together? | [Weather maps and slices](sky/maps.py) |
| Where does the frame time go? | [Frame timings and diagrams](explainer/README.md) |
| How often did Wayland present a surface update? | [Presentation timing](../docs/presentation.md) |

## Shoreline map

Run these commands from a configured Ray checkout. Replace the example with the output of `ray copy-address`. Python uses only its standard library. No GPU is needed.

```sh
cmake --build build --target wind_fetch
./tools/liquid/fetch.py '1-plates-sea0.95@0,0,500,60,-10' -o fetch.html
```

Open the file in a browser. Pick a water point and turn the wind. The yellow line measures fetch, the distance over water to the first upwind shore. The map averages five directions with Gaussian weights. A ≥ sign marks a lower bound where a ray left the grid. The bars compare Ray’s wave model at that estimated fetch with the same wind over 500 km. They cannot predict reflection brightness.

Use `--toward 65` for wind blowing toward compass bearing 65° and `--speed 9` for 9 m/s. These are the defaults. The tool uses the requested speed even at zero, where the live sea substitutes 6 m/s. Use `--build DIR` for a different build directory. For a negative planet seed, put the address last after `--`.

The [sampler](liquid/fetch.cpp) uses Ray’s terrain and [wave spectrum](../src/parametric/land/waves.h). It samples a 10.24 km square at 32 m spacing and shows its central region. Narrow channels can disappear at this resolution. Built-in planets with a sea work. Addresses omit scene lakes, ice cover, liquid properties and wind. The map assumes open water at or below sea level, the default liquid and Earth gravity. This is an offline diagnostic and leaves the renderer unchanged.
