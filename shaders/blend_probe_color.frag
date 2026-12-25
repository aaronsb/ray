#version 460
// blend_rounding.cpp clears a pixel, takes an eighth of it away and looks how the card rounds.
layout(location=0) out vec4 rgb;
layout(location=1) out vec4 geometry;
void main() { rgb = geometry = vec4(0.,0.,0.,.125); }
