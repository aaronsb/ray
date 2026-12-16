; A freestanding exhibit in a low-lit gallery. The room is scenery only.
(var gallery-light 0.16 0 1)
(material limestone (type diffuse) (rgb 0.39 0.38 0.37))
(material terrazzo (type diffuse) (rgb 0.225 0.22 0.215))
(material reveal (type diffuse) (rgb 0.045 0.043 0.042))
(material soffit (type diffuse) (rgb 0.27 0.265 0.26))
(material diffuser (type emissive) (rgb 1 0.97 0.93) (emissive $gallery-light))

; Floor and ceiling. The gallery is open on all four sides.
(shape (box (at 0 -3.3 2) (half 12.2 0.1 13.2)) terrazzo)
(shape (box (at 0 7.1 2) (half 12.2 0.1 13.2)) soffit)

; High clerestory panels flanking the display.
(shape (box (at -6 6.95 1) (half 1.3 0.05 6)) diffuser)
(shape (box (at 6 6.95 1) (half 1.3 0.05 6)) diffuser)
(light (at -7.5 4.4 -6.5) (color 1 0.96 0.91) (intensity (* 9 $gallery-light)))
(light (at 7.5 4.4 -6.5) (color 1 0.96 0.91) (intensity (* 9 $gallery-light)))
(light (at 0 4 10) (color 0.93 0.96 1) (intensity (* 8 $gallery-light)))

; Recessed toe kick, stone plinth and a dark seam under the case.
(shape (box (at 0 -3.1 0.45) (half 2.85 0.1 2.35)) reveal)
(shape (box (at 0 -2.29 0.45) (half 3.1 0.71 2.55)) limestone)
(shape (box (at 0 -1.54 0.45) (half 3.04 0.04 2.49)) reveal)
