# Inspecting a view

In a Splativerse session, try `go giant moons` in the `kinds` system.
Use `ray hud maximum` to see the paths. Press Esc to release mouse look,
then click a moon or its label. The orange brackets identify the selection.
Its diameter describes the object. Range measures from the eye. Neither
changes where you stand. A short click on empty sky clears your pick.
Holding there switches pointer mode while preserving the pick.

![The first moon picked among the giant's orbit tracks](media/guide-selection.png)

Open the command line with the grave accent key. Shift and grave opens
a taller panel on a US keyboard. Tab offers completions, the arrows
recall earlier input and Esc closes the panel. Use `whereami` to capture
the current position, forward and up vectors, field of view and lens.
A surface address omits roll and the lens, so keep the full report for
a rendering problem. The scene path can be temporary.
The report samples the live camera. Its `lastRecordedFrame` counts completed
command recordings for this renderer. Clean PNG files carry `RecordedFrame`
for the frame saved, which may differ as the scene continues to refine.
Neither counter confirms desktop presentation.

When launched by Splativerse, the palette connects to the local session
through `SPLATIVERSE_CONTROL`. The session supplies shortcuts, resolves
`$selection` and runs commands. The standalone viewer uses Ray commands
only. The editor retains its own command bar.

## Surface guides

In system 190, try `go p12 orbit`, then `ray overlay standpoint on`.
Use `ray overlay standpoint off` to remove this layer alone. F11 cycles
HUD visibility. Saved images stay clean.

![At longitude 179.9 east, night hatching stops at the limb](media/guide-standpoint.png)

The supplier can put a JSON file next to a scene. For `p12.scene` its name
is `p12.scene.standpoint.json`. Each path contains longitude and latitude
pairs in degrees, east and north positive. Each light points toward a star in
the same geographic frame. The sphere has north along +Y and the prime
meridian on +Z. The shader reconstructs each camera ray from the lens and
the rotated basis. Each star contributes a hatch where its direction has
negative dot product with the visible surface normal.

```json
{"paths":[[[179,5],[-179,6]]],"lights":[{"id":"star","toward":[1,0,0]}]}
```

The overlay uses a reference sphere and a snapshot of up to eight lights.
It ignores local relief, buildings, clouds and eclipses. A space portrait
or a studio scene has no mapped ground. The command reports that limitation.
