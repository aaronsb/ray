; Gem finishes. Each color and index of refraction belongs to the material.
; Exaggerated half-spread makes spectral separation easy to see.
(var dispersion 0.05 0 0.06)
(material diamond (family crystals) (type glass) (rgb 0.98 0.985 1) (dispersion $dispersion) (ior 2.417))
(material ruby (family crystals) (type glass) (rgb 0.97 0.10 0.22) (dispersion $dispersion) (ior 1.77))
(material sapphire (family crystals) (type glass) (rgb 0.09 0.28 0.95) (dispersion $dispersion) (ior 1.76))
(material emerald (family crystals) (type glass) (rgb 0.11 0.94 0.48) (dispersion $dispersion) (ior 1.58))
(material amethyst (family crystals) (type glass) (rgb 0.71 0.34 0.97) (dispersion $dispersion) (ior 1.55))
(material citrine (family crystals) (type glass) (rgb 1 0.75 0.18) (dispersion $dispersion) (ior 1.54))
(material aquamarine (family crystals) (type glass) (rgb 0.38 0.93 1) (dispersion $dispersion) (ior 1.58))
(material peridot (family crystals) (type glass) (rgb 0.68 0.97 0.21) (dispersion $dispersion) (ior 1.67))
(material pink-spinel (family crystals) (type glass) (rgb 1 0.39 0.7) (dispersion $dispersion) (ior 1.72))
(material fire-opal (family amorphous) (type glass) (rgb 1 0.42 0.09) (dispersion $dispersion) (ior 1.45))
