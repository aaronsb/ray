// How much a cell counts at a distance from its middle, in cells: a quadratic
// B-spline over three cells. The weights of the cells around any place sum up to
// 1, and neither they nor their slope jump, so no edge of a cell shows.
float cellWeight(float away) {
    float a = abs(away), b = max(0.f,1.5f-a);
    return a < .5f ? .75f-a*a : .5f*b*b;
}

// The light at a place of a map, blended from nine cells. Whoever includes this
// says how much light one cell lets through to a place along the light, whose
// lowest height is low. tests/cloud_shade.cpp compiles this file too, so it uses
// only what GLSL and C++ share.
float cellLight(int i, int j, float place, float low);
float blendCells(float x, float y, float place, float low) {
    int i = int(floor(x+.5f)), j = int(floor(y+.5f));
    float share = 0.f;
    for (int k=0; k<9; ++k) {
        int a = i+k%3-1, b = j+k/3-1;
        share += cellWeight(x-float(a))*cellWeight(y-float(b))*cellLight(a,b,place,low);
    }
    return share;
}
