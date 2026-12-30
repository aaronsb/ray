// A fixed interleaved gradient per output pixel. A parent and its children
// must use the same sample, including across a change in draw order.
float tileSample(vec2 pixel) {
    return fract(52.982*fract(dot(floor(pixel),vec2(.06711056,.00583715))));
}
