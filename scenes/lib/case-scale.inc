; A four-unit display or drop zone. Keep launch trajectories and tumble
; angles similar as the fall time changes with the square root of size.
(let meters-per-unit (/ $case-width-cm 400))
(physics on (meters-per-unit $meters-per-unit))
(let rate (/ 1 (sqrt $meters-per-unit)))
