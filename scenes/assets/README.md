# Scene assets

These files supply geometry for the example scenes. Open a scene that
instances the geometry to see it lit and framed.

## Optional bicycle capture

[Park bench](../physics/park-bench.scene) and [park mirror](../optics/park-mirror.scene)
share `scenes/assets/bicycle.ply`. Extract the bicycle model's
`point_cloud/iteration_30000/point_cloud.ply` from the
[INRIA archive](https://repo-sam.inria.fr/fungraph/3d-gaussian-splatting/datasets/pretrained/models.zip)
under that name. The scenes also open without the dataset.
[Preparation instructions](../../experiments/splats/README.md) cover
the optional collision surface and lighting cache.

## XYZ RGB Dragon

[xyzrgb_dragon.obj](xyzrgb_dragon.obj) is the XYZ RGB Dragon scanned by
XYZ RGB Inc. and distributed through the
[Stanford 3D Scanning Repository](https://graphics.stanford.edu/data/3Dscanrep/).
The bundled copy comes from the decimated OBJ in
[alecjacobson/common-3d-test-models](https://github.com/alecjacobson/common-3d-test-models).
The asset is available for research and non-commercial use with attribution.

Ray loads 124,943 vertices and 249,882 triangles. The
[standard scene](../showcase/dragon.scene) draws two instances.
The [studio example](../../docs/examples/amber-dragon.scene) uses one.
The [dragon study](../../docs/dragon.md) compares their appearance and
identifies the separate Stanford Dragon scan in the QuasiRay reference.

## Utah teapot

[teapot-patches.scene](teapot-patches.scene) contains Martin Newell’s Utah
teapot (1975) as 32 bicubic Bézier patches with 306 control points.
It declares the `teapot` group. The [teapot scene](../showcase/teapot.scene)
rotates the Z-up source to stand on a Y-up floor, then instances the
tessellated mesh in three materials.
