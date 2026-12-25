// What smooth.comp keeps for each pixel in the alpha of its history: over how
// many frames the color was averaged. Where a body moves it is below 0, and its
// fraction holds, in steps of 1/128, which body showed here or next to here.
// tests/body_history.cpp compiles this file too, so it uses only what GLSL and
// C++ share.
float historyFrames(float a) { return a < 0. ? floor(-a) : a; }
uint historyBody(float a) { return a < 0. ? uint(round(128.*fract(-a))) : 0u; }
// The next one of a pixel where a body moves. here is the body that shows in it,
// from 2 to 100, or 1 for some body through an open lens, or 0. beside is the
// same, or else one next to it. near tells whether the body of the history shows
// here or next to here, or some body does.
float bodyHistory(float past, float most, uint here, uint beside, bool near) {
    uint shown = historyBody(past);
    // Nothing of a body may stay when it has left, neither in its shadow nor on
    // another body that moves, though it may still be next to that one.
    bool stays = shown == 0u || (near && (here < 2u || shown < 2u || here == shown));
    float frames = stays ? min(min(historyFrames(past)+1.,most),4.) : 1.;
    return -frames-float(shown == 0u || !stays ? beside : shown)/128.;
}
