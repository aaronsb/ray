; A planet with continents, ocean floors and coasts, which moving plates have
; left behind. It starts in a valley on dry land. K goes to a coast
; 1,700 km away, at eye height, and O to a height of 5,000 km.
; F7 walks or flies, two taps on space start and end flight.
(include "plants.inc")
; `count` sets the number of plates, from 3 to 16. Without it the seed does.
; `sea` is the share of the surface under water, from 0 to 0.95. 0.71 is that of
; the Earth, a working assumption. `snow` names a table of the share of the year
; for which snow lies, by latitude and height.
(planet (seed 1) (landforms plates) (sea 0.71 water) (snow "earth.snow"))
(sun (azimuth 218) (elevation 31) (color 1.0 0.83 0.58) (intensity 3.6) (ambient 0.34) (radius 0.27) (haze 0.000025))
(camera (at 0 900 0) (target 0 760.8 -990.3))
(viewpoint coast (at -809065.24 -225594.89 -1472798.11) (target -808546.28 -225711.42 -1473644.93) (focal-length 30) (key k))
(viewpoint orbit (at -2011458.15 4738855.78 1350844.81) (target -2011215.49 4737976.01 1350436.01) (focal-length 30) (key o))
