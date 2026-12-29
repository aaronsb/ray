// Outside the reliable grid, its clamped edge cannot rule out a blocker.
// fillHills uses -1e6 for missing support. Reject strongly contaminated
// interpolants too. The terrain ray cache handles the uncertain cases.
bool hillCertain(float above, float cell, float height, float beyond) {
    return beyond == 0. && height > -5.e5 && abs(above) > 20.+1.5*cell;
}
