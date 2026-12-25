// What a cell of the map of clouds says about the light. fillClouds() packs the
// sheets above the heaps into one number: 10 bits of depth, 10 of height and 12
// of spread. Height and spread count straight up and not along the light, so a
// low sun does not stretch them. tests/cloud_shade.cpp compiles this file too,
// so it uses only what GLSL and C++ share.
float sheetDepth(uint sheet) { return (exp2(float(sheet >> 22)/64.f)-1.f)/8.f; }
float sheetWide(uint sheet) { return max(20.f,(exp2(float(sheet & 4095u)/120.f)-1.f)*100.f); }
// How far a height lies above the middle of the sheets, in their spreads.
float sheetSteps(uint sheet, float height) {
    return (height-float(sheet >> 12 & 1023u)*20.f)/sheetWide(sheet);
}
// How much cloud the light has crossed that comes down to the height low. Light
// that has dipped below a sheet on its way has crossed it, though the place
// itself lies over it.
float sheetCrossed(uint sheet, float low) {
    return sheet == 0u ? 0.f : sheetDepth(sheet)/(1.f+exp(clamp(1.7f*sheetSteps(sheet,low),-40.f,40.f)));
}
// The same for the heaps, which lie along the light around a place with a spread.
float heapCrossed(float depth, float middle, float wide, float place) {
    return depth <= 0.f ? 0.f : depth/(1.f+exp(min(40.f,1.7f*(place-middle)/wide)));
}
