# Atmospheric curvature

A [clear gas column](scene-format.md#clear-gas-columns) describes vertical
scattering and absorption at the surface. Its scale height H is in metres.
The radius R controls how long a slant ray remains inside that layer.
Increasing R lengthens a grazing path even when the column and its
zenith transmission remain unchanged.

[AirTables](../src/apps/ray/air_tables.h) uses R to trace the incoming
light, test the horizon and tabulate multiple scattering and diffuse
daylight. The shader reads the same radius from the scene's atmosphere
buffer for [sky and sunlight](../shaders/includes/field/air.glsl) and
[transmission](../shaders/includes/air_way.glsl). The atmospheric top stays
100 km above the datum. In a vacuum there is no diffuse sky contribution.
The surface can still block a source below the geometric horizon.

Omitting the radius keeps the 6,371,000 m default. A separate Earth
reference table keeps the existing sunlight calibration. This makes it
possible to vary the actual column or radius at a fixed incident intensity.
The scene format specifies which terrain and gas combinations accept
an explicit radius. Full-sea clear gas requires R ≥ 50 H to limit the
curvature error of the shader's parabolic approximation.

## Check the applied inputs

Compare `terrain.referenceRadiusM` with `terrain.gas.referenceRadiusM`
in the camera report. The second value comes from the uploaded gas table.
A site report also returns `primaryTransmission` when the primary light is
enabled. This is the direct clear-column transmission at the site's
height and solar angle. The image additionally softens the solar limb
around the horizon and may include terrain shadows.

The following CPU controls run without a display.

```sh
cmake --build build --target air_day_test air_way_test
ctest --test-dir build -R '^(air_day|air_way)$' -V
```

At R = 10,090,199 m and H = 3,159.57 m the test uses scattering depths
of 0.018281, 0.0338442 and 0.0843869 with absorption explicitly set to
zero. The [daylight test](../tests/air_day.cpp) checks the raw table
against independent quadrature along a surface tangent.

| Wavelength | Tabulated transmission | Spherical quadrature |
| --- | ---: | ---: |
| 640 nm | 0.274009 | 0.273917 |
| 550 nm | 0.091015 | 0.090959 |
| 440 nm | 0.002539 | 0.002535 |

The [path test](../tests/air_way.cpp) runs the shader's segment formula
as CPU code and compares it with numerical integration from 240 km down
to the datum. Across 81 sampled elevation sines, the transmission error
bound stayed below 1/255 at this radius and at the R = 500 km, H = 10 km
control. This check covers direct transmission along those paths.
Multiple scattering, image exposure and the limb transition require
separate evaluation.
