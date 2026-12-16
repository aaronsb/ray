; Closed aperture preserves the original pinhole framing.
(var focal-length 30 10 120)
(var focus-distance 6 0.1 100)
(var aperture 0 0 0.5)
(choice lens-samples 4 8 2)
(render (lens-samples $lens-samples) (lens-sampling $lens-sampling) (focal-length $focal-length)
        (focus-distance $focus-distance) (aperture $aperture))
