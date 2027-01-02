#pragma once
// The forms that a scene can have, for programs that write scenes and have to
// know what this Ray reads. `ray --forms` prints them. After the name come the
// parts that it takes, for those forms where somebody had to ask so far.
// For include, list optional resources relative to the scenes directory.
// For viewpoint, launch advertises --viewpoint NAME on the first scene.
// For camera, launch-restore advertises --restore-view TOKEN at startup.
// tests/distant.cpp holds this against the loader.

namespace parametric {
inline constexpr const char* sceneForms[] = {
    "action", "background", "body", "bounce", "bounds", "buffer", "camera launch-restore", "choice", "clear", "collider", "control",
    "directional toward color intensity shadow epoch-lights",
    "distant at r axis turn color light picture rings track focus epoch-focus epoch-sheet epoch-spheres sheet sheet-band sheet-detail sheet-profile sheet-shear sheet-flow sheet-taper sheet-depth16 veil",
    "emitter", "epoch",
    "far-lights epoch-axes",
    "floor", "gaussians", "include planet/bare.inc", "instance", "lake", "lamp", "land", "let", "light",
    "local-solid box",
    "material liquid density tension ior",
    "materials", "newell-patch", "obj-mesh", "on", "palette", "patches", "pendulum", "physics",
    "planet seed scatter-v1 scatter-sample scatter-layered scatter-meadow scatter-prototypes scatter-pieces-v1 scatter-aggregate-v1 scatter-spectrum-v1 scatter-stream scatter-detail-v1 scatter-solid-stream ground-finish-v1 surface-mix fragment-v1 fragment-fines landforms height-map height-source-v1 height-source-radius-v1 height-source-clear-v1 height-source-finish-v1 height-source-stream-v1 height-source-detail-v1 weather-grid-v1 weather-grid-v2 cloud-field-v1 cloud-field-v2 weather-sea-ice-v1 weather-currents-v1 radius radius-sea-full radius-sea-ice sea sea-full snow bare ice solid-facets thermal air gas ground frame-canonical placement-origin weather cover cover-zero substance",
    "projector", "render", "seed", "shape", "smooth-mesh", "splat-set", "spot", "substance", "surface-gravity",
    "sea-wind at offset toward speed",
    "spectral-profile emission-wavelength-nm", // live session input
    "sun azimuth elevation direction toward color intensity radius ambient haze",
    "track", "var", "view", "viewpoint launch", "walk", "wind speed azimuth speed-zero",
};
} // namespace parametric
