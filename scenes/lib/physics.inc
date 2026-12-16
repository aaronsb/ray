(include "world.inc")

(bounds (box (min -2 -2 -2) (max 2 2 2)))
; Open-front display box. The six collision planes are at ±2.
(background 0.025 0.03 0.045)
(material porcelain (type diffuse) (rgb 0.78 0.79 0.82))
(material vermilion (type diffuse) (rgb 0.8 0.095 0.055))
(material jade (type diffuse) (rgb 0.065 0.54 0.24))
(shape (box (at 0 -2.05 0) (half 2.1 0.05 2.1)) porcelain)
(shape (box (at 0 0 -2.05) (half 2 2 0.05)) porcelain)
(shape (box (at -2.05 0 0) (half 0.05 2 2)) vermilion)
(shape (box (at 2.05 0 0) (half 0.05 2 2)) jade)
(light (at -1.75 1.65 1.85) (color 1 0.52 0.38) (intensity 2.5))
(light (at 1.7 1.45 1.95) (color 0.55 0.95 0.78) (intensity 1.45))
