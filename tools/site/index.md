---
title: Explore Ray
hide:
  - navigation
  - toc
---

# Explore a ray-traced scene

Ray traced this scene from 24 viewpoints and saved the light and surfaces as **1.74 million Gaussian splats**. Orbit the teapot to see what the camera collected on the other side.

<div id="sweep">
  <div id="stage">
    <img src="media/splat-sweep-sky.png" alt="The glass cube, chrome sphere and teapot on a checkerboard under a blue sky">
    <button id="load" type="button"><svg viewBox="0 0 24 24" aria-hidden="true"><path d="M6 3v18l15-9z"/></svg>Explore in 3D <small>14 MiB</small></button>
    <output aria-live="polite" hidden></output>
  </div>
  <div id="toolbar" hidden>
    <button type="button" data-view="start">Start</button>
    <button type="button" data-view="back">Back</button>
    <button type="button" data-view="sky">Horizon</button>
    <button type="button" id="fullscreen">Full screen</button>
  </div>
</div>
<script src="launch.js" type="module"></script>

Drag to orbit, scroll or pinch to zoom, and right-drag to pan. Select **Start** to reset. The viewer needs WebGL 2. [See the rear view](media/splat-sweep-back.png) or [download the original PLY (173 MiB)](https://github.com/aaronsb/ray/releases/download/splat-basic-v1/basic.ply).

## Inside the capture

Look closely at the checkerboard reflected in the blue cube. The colors shift as you turn. Ray fits that change from observations at each stop, so fine reflections soften between views. The sky comes from a separate sweep over the full sphere.

- [Bake another scene](splats/round-trip.md) and open it in Ray with one line of scene source.
- [See how rays and splats work together](rays-and-splats.md) with diagrams and worked examples.
- [Build Ray](start.md#quick-start) or [browse the gallery](gallery.md) for live glass, caustics and physics.

The browser uses a compressed copy of the same capture. [Viewer credits](licenses.txt)
