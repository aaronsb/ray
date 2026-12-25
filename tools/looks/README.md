# What a body looks like in Ray

`looks::scene` takes the bodies as the generator prints them and the id of one, and gives back a scene file for Ray. It is the only place that knows both sides. Ray gets a sun with a color, a strength and a size, and never a word about stars or orbits.

- **Color and strength** follow from the temperature of the star after Planck, at three wavelengths, and from the light that reaches the body. A cool star sends much of its light as infrared, so less of it can be seen.
- **Size** follows from the radius of the star and the distance.
- At the Earth's values the sun is the one of `scenes/planet/continents.scene`, which is low and a little warm.
- Light below .02 and above 4 times that of the Earth is drawn at these limits, and the disc at most 5 degrees in radius. They are chosen by eye.

Ray's own planet stands in for every body with ground, with its own size, coasts, plants and air. `said` holds plain sentences about what the picture does not show, such as ice. A body without ground gets no scene, and `refused` says why.
