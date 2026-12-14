; Shared world settings and reusable recipes.
(var gravity -9.81 -30 0)
(physics (gravity 0 $gravity 0) (dispersion 0.012) (bands 3))
(body lens (shape sphere) (material glass) (restitution 0.45))
(body bead (shape round-brilliant) (material glass))
(body roller (shape rod) (material copper))
(body ingot (shape emerald) (material gold))
