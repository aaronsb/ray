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

The route advances at most 0.1 seconds per frame, so the time left is camera time. An overloaded or hidden window may take longer. The path lifts above the surface and samples local terrain during low flight. It does not plan around individual trees or guarantee collision avoidance. The HUD and F2 statistics share a display pass. The HUD alone does not enable performance counters. Files saved from the framebuffer omit both. Use `hud translucent` to restore the lighter background.
