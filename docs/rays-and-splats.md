# Rays and splats

*How Ray shares light across pixels and camera views* · [Download the PDF](rays-and-splats.pdf)

Why does a white floor look pink beside a red wall? Light hits the wall,
picks up its color, then reaches the floor. Thousands of pixels can see
nearly the same pink glow. **How many times should we measure it?**

[Ray](../README.md) traces rays to find the surfaces you see. It also
traces batches of rays at selected points on those surfaces. Each point
keeps a running estimate of the light arriving there. Neighboring pixels
can share that work, even when you move the camera.

![A camera ray lands between floor collectors. A ceiling light illuminates the red wall, which sends light to a collector.](figures/surface-hit.svg)

*Figure 1. The blue arrow follows the camera ray. The warm arrows follow
light. The green footprints show where each measurement has influence.*

### What exactly is a splat?

A **collector** is a record at a point in the scene. It knows which
surface it belongs to, which way the surface faces and what its rays
have measured. A **splat** is the soft footprint of that measurement.
Its influence falls with distance along a bell curve called a **Gaussian**.

You can picture each collector painting a soft spot on the floor.
Ray computes the result in reverse. At the blue point, the shader looks
up nearby collectors and blends their estimates. This is called a
**gather**. The splats store lighting on the scene’s surfaces. The
camera still intersects the actual shapes to decide which one is visible.
This is where Ray departs from rendering a scene as a cloud of 3D splats.

### Try it in the Cornell box

Open [radiosity.scene](../scenes/showcase/radiosity.scene). Press **F9**
to see indirect light at six times its normal strength. Swap the wall
colors in **Developer controls** and restart the scene. The tint on the
white blocks changes sides. Their material stays the same.

## How much does each collector count?

Near a corner, a wall collector might be closer than a floor collector.
Ray checks the surface, orientation and plane before blending. Red light
reaches the floor by bouncing off the wall.

![Two Gaussian curves give weights of 0.905 and 0.407 at the visible point.](figures/gaussian-weights.svg)

*Figure 2. Broad Gaussian weights at the camera hit, before edge tapering.*

Let $p$ be the hit and $p_i$ a collector’s position. One diffuse cell
spans $h=0.24$ scene units. For stored red, green and blue estimates $L_i$, the
[broad Gaussian](../shaders/includes/field/surfaces.glsl) uses

$$
d_i=\frac{\lVert p-p_i\rVert}{h},\qquad
w_i=e^{-0.4d_i^2},\qquad
L_{\mathrm{broad}}=\frac{\sum_i w_i L_i}{\sum_i w_i}.
$$

At 0.5 and 1.5 cells, A contributes $0.905/(0.905+0.407)$, about **69%**
of the broad estimate. B contributes **31%**.

### Why a soft splat can leave a hard circle

One collector’s weight cancels out, since $wL/w=L$ wherever $w>0$.
Its spot stays equally bright until the search ends. Ray now tapers
the weights near that edge and uses their sum $W$ to decide how much
to trust the result.

For $t=\min(1,W/1.25)$, the broad estimate gets a share of $t^2(3-2t)$.
At $W=0.625$ it supplies half the light and ambient supplies the rest.
A finer blend uses $w_i^2$ and gains influence over six batches.

| Earlier reconstruction | Current reconstruction |
| --- | --- |
| ![Flat islands of light across the floor](media/pendant-sparse-before.png) | ![A smoother pool of light under the gems](media/pendant-sparse-after.png) |

*Both views show indirect light at frame 10 with 1,728 batches. The
[revision](light-field.md#why-the-floor-used-to-fill-with-circles)
also improved scheduling, reaching 283 floor points instead of 133.*

## Which rays go next?

Most of the floor may already have a good estimate when a camera move
reveals a thin strip behind a box. Ray can spend the next frame measuring
that strip while the rest of the floor keeps its light.

![Nine hits share one request. The next update samples 32 directions and stores a shared estimate.](figures/next-batch.svg)

*Figure 3. A frame can request a collector once. If the queue selects
it, the next update adds one batch. The middle disk shows a sample
pattern viewed from above the surface.*

The update is **deferred** because a hit can use the current estimate
and request more work for later. It is **sparse** because the GPU
updates only selected collectors. Visible gaps go first.
For unfinished patches it considers size on screen, motion, focus and
the estimated error. Rays that reach a surface through glass can also
request work. An unseen area may still be empty when you first turn
toward it.

### How does Ray know when to stop?

One diffuse batch samples 32 directions above the point. The pattern
changes each batch and favors directions close to the surface normal.
A ray reaching the red wall measures its direct lighting. That gives
the floor one diffuse bounce. These rays test analytic shapes and the
floor. Triangle meshes can receive this light but the bounce rays skip them.

For $N$ measured RGB colors $L_j$, Ray keeps their mean
$\mu$ and their mean squared length $q$. The difference $q-\lVert\mu\rVert^2$
measures how much the colors disagree. More samples reduce the uncertainty
in their average.

$$
\mu=\frac{1}{N}\sum_j L_j,\qquad
q=\frac{1}{N}\sum_j \lVert L_j\rVert^2,\qquad
E=\sqrt{\frac{\max(0,q-\lVert\mu\rVert^2)}{N-1}}.
$$

After six batches, or 192 samples, Ray can stop when the estimated
error $E$ falls below $0.002+0.025\lVert\mu\rVert$. For a mean of
length 0.4 the threshold is 0.012. A collector stops after 32 batches
even if the estimate is still noisy. A rare bright path can go unseen.

Press **F8** to check [coverage](light-field.md#try-it-in-the-viewer).
Blue means missing, amber means refining, green means the error test
passed and pink means the collector reached its limit.

## Why does distance matter for reflections?

Slide sideways past two metal spheres. The direction to the nearer
sphere changes more. Rough metal spreads a highlight over a range of
angles, so two close views can share some of the same reflected light.

![Equal sideways camera motion causes a larger change in viewing direction for a nearby patch. The graph shows this change relative to the roughness tolerance.](figures/view-change.svg)

*Figure 4. The left sketch exaggerates the step. The right curve uses
a sideways step of 0.1 scene units and roughness 0.18. It isolates the
angle signal for points initially straight ahead.*

Ray stores the incoming direction with each rough reflection. For unit
directions $u_0$ and $u_1$ from the two eye positions to the same point,
the [shader](../shaders/includes/field/gloss.glsl) scales their difference
by a tolerance that grows with material roughness $r$.

$$
a=0.007+0.55r^2,\qquad
m=\frac{\lVert u_1-u_0\rVert}{a}=\frac{2\sin(\Delta\theta/2)}{a}.
$$

At depth $z$ the angle in this example is $\Delta\theta=\arctan(0.1/z)$.
At depths 4, 10 and 36, the scores are **1.01, 0.40 and 0.11**. At
$m\geq0.5$ a request becomes urgent. Ray also considers gaps and apparent
size. With a pinhole it checks drift since the stored measurement, so
small steps add up. Turning in place can reveal a surface without
changing the direction to any point already in view.

For reuse, compare the current direction with the **stored** one to
get $m_s$. At distance $d$ in reflection cells, the Gaussian part of
the weight is $e^{-1.25d^2-2m_s^2}$. Both distance and angle matter.

### Two separate budgets

| Measurement | Max collectors per update | Directions per batch | Max batches per collector |
| --- | ---: | ---: | ---: |
| Diffuse bounce | 768 | 32 | 32 |
| Rough reflection | 2,048 | 16 | 8 |

Ray checks that surface normals and reflected directions agree. With
enough support, the blend replaces a reflection path. A newly visible
patch can use a sharp ray while the estimate fills in. A bright panel
can leave isolated dots in a rough reflection. Ray can aim four of the
sixteen rays at the panel and [weight both sampling patterns](light-field.md#the-rough-sphere-in-cornell).

## Why remember a ray that missed?

Move a red light from left to right in front of a metal sphere. The old
reflection must disappear. A new one must appear where the previous rays
saw empty space. A list of objects each ray hit would only explain the
first change.

![A light moves between two ray paths. The old hit and the old miss need new measurements. A third path stays clear.](figures/path-reuse.svg)

*Figure 5. One slice through the grid. Each line represents a path from a
different rough reflection collector. The dashed line crossed empty space
before the move.*

Each rough reflection collector keeps a [512-bit record](../shaders/includes/field/path.glsl)
of the cells its sampled paths crossed in an $8\times8\times8$ grid,
including shadow rays and misses. Ray marks both the old and new bounds
of a moving mesh, along with changes to where focused light landed.
A stationary collector can keep its estimate if the two sets of cells
have no overlap. Otherwise it queues a refresh when visible. A shared
cell can cause extra work even when the ray missed the object itself.

| Light on the left | Light moved right |
| --- | --- |
| ![Red light and its reflection on the left](media/reflection-left.png) | ![Red light and its reflection on the right](media/reflection-right.png) |

*In the [moving light test](examples/reflection-change.scene), watch the
small red dot on the metal sphere. The large red disk is the light itself.*

### What still needs tracing?

Look at the [pendant](gallery.md#the-pendant-loop). The plaster can
reuse a broad estimate. The view through the diamond depends on the
exact facets along the ray. The rainbow on the wall comes from a
separate photon pass through the prism. A smoother plaster estimate
cannot recover a light path that missed the prism.

That division of work is the idea behind Ray. **Trace the view, share
the lighting that stays useful, and spend new rays where the answer
can change.** The [light field guide](light-field.md) covers the full
renderer, including the specialized two-sphere room.

## Can a nearby point see the lamp?

A caustic is the bright pattern where reflection or refraction concentrates
light. Send a grid of rays from a small lamp through a gem. Two neighboring
rays can leave through different facets and land far apart. Spreading light
uniformly between them risks painting a streak where no light can go.

![A lamp sends a ray through two facets to A. A reverse ray leaves B for the lamp. A magnified patch of directions shows three hits and a miss.](figures/reverse-guide.svg)

*Figure 6. A gives Ray a starting direction. B is a nearby point on the
same surface. The quadrilateral on the right is a small patch of directions
as seen from B. The drawing exaggerates its size.*

### Aim first, then check

Ray walks from A back to the lamp. On smooth glass, shifting the hit also
changes the surface normal. Ray tracks both changes at each crossing. Let
$\Delta x$ be the step from A to B and $\Delta\theta$ the change in aim.
Both have two components. In a plane across the lamp, the ray moves by

$$
\Delta s \approx J_x \Delta x + J_\theta \Delta\theta .
$$

The two matrices describe the response to moving and turning. To aim at
a point $e$ on the lamp relative to the first hit, solve for the turn

$$
\Delta\theta = J_\theta^{-1}(e-J_x\Delta x).
$$

Ray tests four directions across that patch against the real geometry.
A ray must follow the same sequence of mesh faces and reach the emitter.
A different facet or a new blocker can invalidate a promising guess.

### Share the light once

The hits divide a fixed amount of light. The [reverse pass](../shaders/includes/reverse.glsl)
caches projector results separately from the diffuse Gaussian collectors.
Both survive camera motion. A projector still needs an initial hit.

On the [sunlit dragon](dragon.md#why-the-floor-can-also-lose-detail), Ray also
samples inside triangles when their corners disagree or all miss. A second
landing gets half the light only if its reverse ray reaches the solar disk
through the same faces.

## What if two rays disagree inside a pixel?

A light field can describe the floor perfectly and still leave glitter
in a glass dragon. One part of a pixel may see the bright sky through
the glass. Another part may see the shadow under a foot. Tracing the
pixel center again keeps choosing the same answer.

| Center ray | Selective supersampling |
| --- | --- |
| ![Speckled glass along the dragon’s back](media/dragon-interior.png) | ![Smoother transmission in the same view](media/dragon-settled.png) |

*Figure 7. Follow the dragon’s back from the tail toward the neck. The
two views use the same pinhole, geometry and sunlight. Look at the fine
lines on the floor as a control.*

### Reuse a path, then refine the pixel

For glass and sharp metal, the first hit can supply a [stored camera path](light-field.md#directional-camera-paths).
During motion, a nearby hit $r$ pixel widths away with incident direction
difference $a$ gets weight $e^{-3(r^2+(a/0.005)^2)}$. At rest Ray requires
a matching hit and direction. This saves secondary rays but still leaves
the question of what lies between pixel centers.

For a ray leaving the glass in direction $d$, compare its direction with
$d_j$ at each of four adjacent pixels on the same mesh. For unit directions
separated by an angle $\theta_j$, the chord length is

$$
\|d-d_j\|=2\sin(\theta_j/2).
$$

A large change means a small move across the image can reveal very different
light. Ray checks color contrast on every surface, including texture edges,
reflections and silhouettes. Up to 32,768 pixels per frame each get one
new ray at a different position within the pixel.

### Combine coverage

For each accepted subpixel ray with linear color $L$ and weight $w$, update
the radiance mean $M$ and total weight $W$ together.

$$
M' = M + \frac{w}{W+w}(L-M), \qquad W'=W+w.
$$

The sunlit dragon uses $w=1$. A ray that misses the dragon contributes
the background. Ray combines the mean with the current center sample.
Camera motion clears pixel estimates while surface collectors keep their
light. [Try the comparison](dragon.md#antialiasing-when-the-camera-settles).
