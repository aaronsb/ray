# What a body looks like in Ray

`looks::scene` takes the bodies as the generator prints them and the id of one, and gives back a scene file for Ray. It is the only place that knows both sides. Ray gets a sun with a color, a strength and a size, and balls that stand in its sky, and never a word about stars or orbits.

`looks::snow` works out the climate of the body again, from the values that the generator printed, and gives back the share of the year under snow by latitude and height as a table of plain numbers. The line puts it beside the scene, which names it. This happens only with a Ray whose own `continents.scene` names such a table. Snow moves no ground, so the camera can stay where it is. The forest gives way only where snow lies all year.

- **Color and strength** follow from the temperature of the star after Planck, at three wavelengths, and from the light that reaches the body. A cool star sends much of its light as infrared, so less of it can be seen.
- **Size** follows from the radius of the star and the distance.
- At the Earth's values color, strength and size are those of the sun in `scenes/planet/continents.scene`, which is low and a little warm.
- **Where it stands** follows from the orbit, the lean of the axis, and what the orbits tab makes up ([places.h](../system/places.h)). That fixes the latitude over which it stands. No data say how far the body has turned, so the hour is chosen: the morning when the sun stands 10.4 degrees high at the coast, or a little later or earlier, see [below](#one-star-at-every-hour). The view there turns so that the sun is in it. The place in orbit moves along its latitude until the ground below has light. For any other place in the wish (`at`) the hour is the morning there by the same heights, and `stand` says where the camera belongs and where it looks. A scene does not know the height of the ground, so `stand` leaves that to Ray.
- Light below .02 and above 4 times that of the Earth is drawn at these limits, and the disc at most 5 degrees in radius. They are chosen by eye.

With `sky` in the wish, for a Ray that knows `distant` with a `light` of its own and `far-lights`, [sky.h](sky.h) adds the other bodies of the system, each where the orbits tab has it. By day the view on a moon goes to its planet, with the sun if both fit. There is one more place then, `night`, at the same coast: the sun is at least 16 degrees below the horizon, since the last light in Ray's air is brighter than most planets before that, and of all such hours it is the one with the most bright bodies up. A moon always turns one side to its planet, so its night is another place than its coast.

- **All lengths grow** by the radius of Ray's planet against that of the body. So each angle is as on the true body.
- **Faces.** A body from a third of a degree on gets a map of `tools/plate`, if the wish has a way to it, and its broadest ring a strip. Smaller ones have one color, the mean of the pictures there, as bright as the albedo says. A moon turns longitude 0 to its planet.
- **Light.** Each body says from where its star shines on it and how strongly, against the light on the ground here.
- **Stars** are those of [tools/neighborhood](../neighborhood) down to magnitude 6.5, made up from the seed. They come as a file beside the scene.

Ray's own ground stands in for that of every body, with its own size and air. `said` holds plain sentences about what the picture does not show, such as ice. A body of which nothing says how much light it gets has no scene, and `refused` says why.

## The ground

[ground.h](ground.h) says which ground of Ray stands in, by the water of the body. Whoever draws a map of a body has to ask there too.

| The body | Ray's ground | Color, snow and sea |
| --- | --- | --- |
| Liquid water, and a sea | Continents of plates | Plants, snow by the climate, open water |
| A sea, but frozen | The same coasts | Bare rock, snow by the climate or everywhere, a sea of ice |
| Ice, and no sea | Mountains without a sea | White all year, steep rock shows |
| Only rock, or the water boils away | The same mountains | Bare rock without snow |

**The sea** has the share that the graph states, in whole percent from 1 to 95, or 71 if it states none. In Ray that is another planet for each percent, with other coasts and another start. [shares.h](shares.h) has the start and a coast of each, written by [tools/heights](../heights), since only Ray's sources can work them out. An address there names the share too, such as `1-plates-sea0.11`.

Bare ground has the color of the row `ground-color`, or without one that of the ball of the body in the sky. Above 1,000 K it would glow. Ray's ground has no light of its own, so it is painted in the color of that glow, and `said` calls it paint. The first two have a `coast`. The other two have a `surface`, a summit with an open view. Clouds cover the share that the row `cloud` says, from .05 to .95. Below that, and on dry or frozen ground without such a row, they are few and high, and a sea without it has those of Ray. Where the air is lost, a Ray whose `--forms` name `air` for `planet` gets `(air 0)`, a black sky without clouds. With another one the sky is a stand-in, and `said` tells so. A Ray without the words `bare` and `ice` shows the greens of the Earth there, with a clearing around the start, and open water in place of ice. `said` tells so.

## Giants

A giant or a planet hulled in hydrogen has no ground. With `sky` in the wish it has one place, `orbit`, from where it is 40 degrees wide, or its rings 60. The star stands 60 degrees to the side, so three quarters of the disc have light. Of all such places it is one that is a little above the sunlit side of the rings and has moons in the picture.

- **Around the camera.** Ray takes a camera only up to 100,000 km from its own planet, and has no scene without one. So the camera hangs 90,000 km above that planet, looks away from it, and the system stands around the camera. The planet of Ray then is a small ball below and behind.
- **Lengths** are scaled so that the giant is 10,000 km away, whatever its size. All angles are true from the start of the scene. In flight without a run the way to its middle takes about 8 seconds, and a turn around it about 50. Nothing stops the camera there: it goes in, sees nothing of the giant from inside, and comes out behind it.
- **Light** is drawn at half to one and a half times that of the Earth, since nothing else is lit there and a camera would set itself to the giant.
- Ray draws giants round, though they are a little flat, and one ring of several.

## One star at every hour

Ray reads the color, the strength and the `ambient` of a sun as the light on the ground where the scene starts, at the height that the sun has there, and works out from that what is above the air and elsewhere. The numbers of `continents.scene` hold for a sun 31 degrees high. With the same numbers and a sun 8 degrees high the clouds were lavender from orbit. So [air.h](air.h) carries them to the height of the hour, with the numbers of Ray's own air.

That is exact for the sun. The sky has one number and no color, so below a low sun it would come out much too blue, or a forest much too dark. The hour therefore stays away from those at which the sun stands between 1 and 15 degrees high at the start: it moves to the nearest other one, and the words say how high the sun is then. The night keeps its hour. A Ray whose `--forms` name `toward` for `sun` takes the way to the sun along the axes of its planet, and counts the numbers for a sun 30 degrees high wherever the scene starts. It needs neither, and gets the hour that was meant.
