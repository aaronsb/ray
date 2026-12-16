; Shared by the scanned OBJ and the dragon castings in physics scenes.
; Zero passes keep the original vertex positions and normals.
(var dragon-smoothing 32 0 128)
(smooth-mesh dragon (passes (round $dragon-smoothing)) (limit 0.01))
