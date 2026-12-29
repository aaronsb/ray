# Joining terrain tiles

Ray samples relief at the spacing of the displayed mesh. When one tile
uses 16 m cells and its neighbour uses 32 m cells, the two filtered
surfaces can differ by metres along their common edge. A vertical skirt
closes the opening but may expose a dark wall to the eye or the light.

[LiveLand](../src/apps/ray/live_land.cpp) checks the visible set when
it changes. It processes coarser tiles first so a fine edge can follow an
already corrected boundary. On each shared edge the fine vertices sample
the positions and normals along the coarse segments. For a two-to-one
join, the even vertices coincide with coarse vertices and the odd vertices
lie halfway between them. The [index mapping](../src/apps/ray/ground_seam.h)
handles changes of axis and winding at cube boundaries.

```text
Coarse edge      A────────────B────────────C
Fine edge        A──────·─────B──────·─────C
                       A/B          B/C
```

Only the displayed boundary changes. The source tile, interior mesh,
surface queries and vegetation placements keep their original samples.
A tile gets its original edge back when its neighbour refines. Skirts
remain as a fallback for rounding and for transient differences larger
than six levels. Shallow coastlines can still change shape as relief
refines. This operation does not blend material boundaries or smooth
transitions over time.

The 256 boundary vertices occupy the first 8 KiB of a ground slot.
Positions, ray intersection indices and shading indices share the same
permutation. Fresh slots receive their final boundary before the first
build. For a slot that may still have GPU readers, a command-buffer
transfer updates the boundary after previous compute and acceleration
structure reads and before the next build. Only changed rims trigger
extra builds. No renderer-wide idle wait is required.

## Check a join

```sh
cmake --build build --target ground_split_test
ctest --test-dir build -R '^ground_split$' -V
```

The test checks the vertex permutation and all 24 oriented cube edges.
On the plate terrain with seed 1 and sea fraction 0.5, the island east of
43.184° S, 149.377° W has a 6.81 m mismatch along one world axis. The
joined positions match the coarse polyline to within a millimetre in
tile coordinates.

For a visual check, fly to
`1-plates-sea0.5@-43.1841835,-149.3774687,851.17,93.45,-2.20`
with a 30 mm lens. Inspect the left slope and the diagonal below the
crest. Move away and return to exercise both placement and reuse. Keep
the camera log with the images. A broad cloud shadow can move across
the same slope independently of the mesh.
