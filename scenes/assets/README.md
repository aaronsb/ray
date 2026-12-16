# Scene Assets

- `xyzrgb_dragon.obj` — XYZ RGB Dragon, scanned by XYZ RGB Inc., distributed
  by the [Stanford 3D Scanning Repository](https://graphics.stanford.edu/data/3Dscanrep/).
  Fetched from the decimated OBJ in
  [alecjacobson/common-3d-test-models](https://github.com/alecjacobson/common-3d-test-models)
  (~250k triangles). Free for research and non-commercial use with attribution.

## teapot-patches.scene

The Utah teapot as 32 bicubic Bezier patches (Martin Newell, 1975), 306 control
points. A patch-data library: `(include "assets/teapot-patches.scene")` defines the
`teapot` patch group and nothing else. `scenes/showcase/teapot.scene` is a complete scene
built on it.
