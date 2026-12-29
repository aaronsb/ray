# Fly a camera across a planet

Press **F11** in Ray to cycle through the four readouts. Minimal gives position. Full adds controls. Maximum adds pitch and destination during a flight. Off leaves the picture clear. In a studio the readout uses scene coordinates. On a planet height is relative to the planet's zero level. Press F3 for a reusable address.

![The camera readout over a morning coast. The top group locates the observer and the middle group gives the active controls.](figures/camera-hud.png)

In a Splat session with the planet from `go p12 coast` in system 190, try these commands individually. Drop the leading `ray` at Ray's own prompt.

```text
ray hud maximum
ray hud solid
ray fly-to 1-plates-sea0.11@48.704164,-117.84654,42628,38.6,-16.55
ray stop-flight
ray copy-address
```

Press **Esc** during travel to take over in midair. Use `goto` with the address to jump directly. Append `surface` to a flight to replace the supplied height with an eye level 2 m above terrain or 30 m above water. Flight stays on the current movable planet and preserves its lighting. A scene containing fixed local objects can refuse a flight.

```mermaid
flowchart LR
    Command[fly-to address] --> Check{Current movable frame?}
    Check -->|Yes| Route[Great circle and camera turn]
    Check -->|No| Refuse[Keep the current pose]
    Route --> Camera[Displayed pose]
    Camera -->|Next frame| Route
    Camera -->|Stop or arrive| Local[Local controls and refinement]
    Camera --> Readout[Optional window overlay]
```

The route advances at most 0.1 seconds per frame, so the time left is camera time. An overloaded or hidden window may take longer. The path lifts above the surface and samples local terrain during low flight. It does not plan around individual trees or guarantee collision avoidance. The HUD and F2 statistics share a display pass. The HUD alone does not enable performance counters. PNG screenshots omit both. [Window recordings](spatial-controls.md#navigation-overlay-and-movie-capture) include both when visible. Use `hud translucent` to restore the lighter background.

## Find a moon in the picture

Press **F11** until the maximum readout appears. The orange brackets mark the reference body. White brackets identify companions. Follow a blue curve to see where a moon travels relative to the others. Turn the camera and the guides follow the same lens as the picture. The current preset and panel background carry over when the viewer opens another scene.

![Four moons of a ringed planet with their paths drawn through their projected positions. The lower right shows the width of this view at the planet.](figures/moon-guides.png)

The lower right changes with the frame. Full and maximum both show it.

| Frame | Directions | Width of view |
| --- | --- | --- |
| Studio | X, Y, Z | At the camera target, in metres for scenes authored in metres |
| Ground | East, north, up | Horizontal angle in degrees |
| Distant reference | North pole and orange star toward the light | At the depth of the reference centre, in physical units |

Directions pointing almost straight into or out of the screen disappear. Receding directions are dimmer. The maximum preset adds labels and paths. Very large paths and paths with a companion outside the picture drop out of a close view. The overlay limits labels and curves to twelve each and tests the reference sphere for occlusion. It cannot tell whether a ring or an individual tree covers a guide.

### Provide a reference and a path

A scene provider can check `ray --forms` for `focus` and `track` under `distant`. Add these forms to a planet scene with ground off. The example uses kilometres and keeps the bodies outside the reserved ground sphere. The first body is 12,000 km wide. The second sits on a circular path at its positive X extremity.

```lisp
(distant planet (at 0 0 10000000) (r 6000) (focus 1000))
(distant moon (at 40000 0 10000000) (r 500)
  (track (center 0 0 10000000) (u 40000 0 0) (v 0 0 40000)))
```

At most one body can supply the metres per scene unit with `focus`. The provider gives the centre and two independent vectors of an ellipse in the same frame as the bodies. Ray projects `center + u cos(t) + v sin(t)`. The path describes geometry only. The provider remains responsible for the moon's position and the time of the scene.
