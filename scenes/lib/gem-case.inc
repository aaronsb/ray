; Red and green case, camera and spherical projector shared by both drops.
(var case-width-cm 10 4 400)
(include "case-scale.inc")
(include "physics.inc")
(include "motion.inc")
(choice camera close wide)
(view $camera)
(var seed 17 0 100)
(seed $seed)

; Warm at -1, neutral at 0, cool at 1.
(var warmth 0 -1 1)
(var brightness 12 1 30)
(var lamp-x -1.35 -1.8 1.8)
; A small emitter keeps facet projections distinct. Hold total power constant.
(var lamp-radius 0.025 0.005 0.15)
(let radius $lamp-radius)
(var cell-size 0.025 0.01 0.08)
(render (caustic-cell-size $cell-size) (caustic-grid 512))
(material lamp (type emissive)
  (rgb (+ 0.8 (* 0.2 $warmth)) 0.8 (- 0.8 (* 0.2 $warmth)))
  (emissive (/ $brightness (* (pi) $radius $radius))))
(shape (sphere (at $lamp-x 1.7 0.85) (r $radius)) lamp)
(projector (source lamp) (pitch 14) (aperture 1.05 0.8) (pattern solid))

; Keep a white catchlight as the projector changes color.
(var panel-power 12 0 40)
(material softbox (type emissive) (rgb 1 1 1) (emissive $panel-power))
(shape (box (at 0.68 1.94 1.03) (half 0.38 0.005 0.38)) softbox)
