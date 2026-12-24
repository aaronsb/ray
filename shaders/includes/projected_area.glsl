// How many square pixels a small flat piece covers. facing is the cosine
// between its normal and the line to the eye, range the length of that line and
// depth the part of it along the view. A flat picture stretches things away
// from its middle: at the same range a piece covers (range/depth)^3 times as
// many pixels there. tests/projected_area.cpp compiles this file too, so it
// uses nothing that C++ does not know.
float projectedArea(float area, float facing, float range, float depth, float focal) {
    float pixels = focal/depth; // for one unit across the view
    return area*facing*(range/depth)*pixels*pixels;
}
