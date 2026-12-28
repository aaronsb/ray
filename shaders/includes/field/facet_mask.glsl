// A Gaussian of projected facet normals with mean cosine mu > 0 and
// standard deviation sigma shows area A = mu + sigma*(phi(z)-z*Phi(-z)).
// Approximate only the tail (the excess area lost to masking), z=mu/sigma.
// The CPU test checks this positive rational fit against erfc.
float facetExcess(float mu, float sigma) {
    float z = mu / max(1.e-7f,sigma);
    return sigma*.39894228f*exp(-.5f*z*z)/(1.f+z*(1.253314f+z*(.57f+.08f*z)));
}

// Height-correlated Smith G2 / cos(view). Lambda = (A-mu)/mu.
// Multiply through by both cosines to stay finite near the horizon.
float facetVisibility(float viewCos, float viewWidth, float sunCos, float sunWidth) {
    if (viewCos <= 0.f || sunCos <= 0.f) return 0.f;
    float area = (viewCos+facetExcess(viewCos,viewWidth))*sunCos + viewCos*facetExcess(sunCos,sunWidth);
    return sunCos/max(1.e-12f,area);
}
