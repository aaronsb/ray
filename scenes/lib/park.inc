; Optional Mip-NeRF 360 bicycle set registered in Ray coordinates.
(splat-set "../assets/bicycle.ply"
    (scale 9.09090909) (at 5.09091229 8.54545455 -5.90909462)
    (basis -0.32198051 -0.22194132  0.92036473
           -0.01100217 -0.97119134 -0.23804690
            0.94668270 -0.08677247  0.31026285)
    (cache "../../build/bicycle/bicycle.rsc")
    (fallback (box (at $support-x $support-y $support-z) (half 5 0.1 4))))

; Shared bookmarks in scene units. Home returns to each scene's starting camera.
(viewpoint wide (at -7.8 5.5 11.9) (target 1 -1 0) (focal-length 33) (key w))
(viewpoint path (at 3.5 -0.2 12) (target 0 -6.3 4.8) (focal-length 33) (key f))
