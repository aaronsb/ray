---
title: Explore Ray
hide:
  - navigation
  - toc
---

# Explore Ray

Ray is an interactive Vulkan renderer and scene editor. Follow light through a swinging diamond, compare two renders, or orbit a scene in 3D.

<nav id="examples" aria-label="Choose a scene">
  <a href="#pendant" aria-current="true"><img src="media/pendant-field.png" alt="">Pendulum</a>
  <a href="#bounce"><img src="media/radiosity.png" alt="">Bounced light</a>
  <a href="#spectrum"><img src="media/gem-spectrum.png" alt="">Dispersion</a>
  <a href="#splats"><img src="media/splat-sweep-sky.png" alt="">3D splats</a>
</nav>

<section class="exhibit" id="pendant" aria-labelledby="pendant-title">
  <div class="shot">
    <img id="diamond" src="media/pendant-field.png" alt="A hanging diamond above a ruby, an emerald and a sapphire">
    <button type="button" id="motion" hidden>Play swing</button>
  </div>
  <div class="notes">
    <h2 id="pendant-title">A diamond in motion</h2>
    <p>Watch the white line on the diamond, then follow the sparks on the wall. The line reflects a bright panel. A separate lamp sends light through the moving facets.</p>
    <p>In Ray, drag the pendant and let go. Try hanging a glass dragon from the same chain.</p>
    <a href="physics.md#swinging-pendant">Try the pendulum →</a>
    <a href="gallery.md#the-pendant-loop">How we captured the loop →</a>
  </div>
</section>

<section class="exhibit" id="bounce" aria-labelledby="bounce-title">
  <div class="shot">
    <img id="box" src="media/radiosity.png" alt="Two white blocks in a Cornell box with a red wall on the left and a green wall on the right">
    <button type="button" id="swap" hidden>Swap wall colors</button>
  </div>
  <div class="notes">
    <h2 id="bounce-title">What color is the block?</h2>
    <p>Look at the shadowed face of the short block as you swap the walls. Its paint stays white. The tint changes because light bounces off the nearest wall before reaching the block.</p>
    <p>Both captures use the same white ceiling panel. Press <strong>F9</strong> in Ray to isolate the indirect light.</p>
    <a href="gallery.md#where-the-color-comes-from">Open the Cornell box study →</a>
    <a href="light-field.md#how-much-radiosity-does-ray-compute">How Ray measures radiosity →</a>
  </div>
</section>

<section class="exhibit" id="spectrum" aria-labelledby="spectrum-title">
  <div class="shot compare">
    <img src="media/gem-spectrum.png" alt="Three gems scatter colored streaks across a wall">
    <img class="neutral" loading="lazy" src="media/gem-spectrum-neutral.png" alt="The same gems cast white and tinted spots with dispersion off">
    <span class="off">Off</span><span class="on">On</span>
    <input type="range" min="0" max="100" value="45" aria-label="Reveal the render with dispersion off">
  </div>
  <div class="notes">
    <h2 id="spectrum-title">Where the rainbow starts</h2>
    <p>Drag the divider across the sparks above the diamond. On the left, every wavelength follows the same path. On the right, the stone bends each wavelength by a slightly different amount.</p>
    <p>The camera, cuts and lamp stay fixed. These two renders differ only in dispersion.</p>
    <a href="gallery.md#gem-spectrum">Compare the full-size renders →</a>
    <a href="light-field.md#can-the-wall-see-the-lamp">Trace a spark back to the lamp →</a>
  </div>
</section>

<section class="exhibit" id="splats" aria-labelledby="splats-title">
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
  <div class="notes">
    <h2 id="splats-title">Around the teapot</h2>
    <p>Ray captured 24 viewpoints as <strong>1.74 million Gaussian splats</strong>. Orbit the blue cube to see its reflection change. Fine checks soften between views.</p>
    <p>Drag to orbit, scroll or pinch to zoom, and right-drag to pan. Choose <strong>Start</strong> to reset. This viewer needs WebGL 2.</p>
    <a href="splats/round-trip.md">Bake your own scene →</a>
    <a href="https://github.com/splativerse/ray/releases/download/splat-basic-v1/basic.ply">Download the PLY (173 MiB) ↓</a>
    <a href="media/splat-sweep-back.png">Rear view</a> · <a href="licenses.txt">Viewer credits</a>
  </div>
</section>
<script src="launch.js" type="module"></script>

## Inside Ray

<div class="more">
  <a href="scene-controls.md#preview-the-root-scene"><img loading="lazy" src="media/workspace-pendant.png" alt="Scene source beside the rendered pendant and developer controls">Tour the editor →</a>
  <a href="dragon.md"><img loading="lazy" src="media/dragon-sun.png" alt="Sunlight passes through two glass dragons">Study the glass dragon →</a>
  <a href="gallery.md#materials-under-one-sun"><img loading="lazy" src="media/material-library.png" alt="A selection of materials lit by the same sun">Browse the scene gallery →</a>
</div>

[Build Ray](start.md#quick-start) · [Follow one frame through the engine](how-it-works.md) · [Read the illustrated guide to rays and splats](rays-and-splats.md)
