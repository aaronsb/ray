// This scalar code is shared by the field shader and terrain diagnostics.
// Absorbed power per m^2, unit emissivity. RGB are narrow samples at the
// same band centres as the surface reflectance. The display convention
// compresses thermal emission into the scene's relative lighting units.
const float thermalRed = 640.f, thermalGreen = 550.f, thermalBlue = 440.f;
const float thermalRadiancePerUnit = 10.f; // W / (m^2 sr nm)

float thermalKelvin(float flux) {
    return sqrt(sqrt(flux / 5.670374419e-8f));
}

float thermalRadiance(float kelvin, float nm) {
    if (kelvin <= 0.f) return 0.f;
    float um = nm * .001f;
    float square = um * um;
    // Planck per nanometre. Use the negative exponential so a cold
    // surface approaches zero without overflowing the denominator.
    float w = exp(-14387.76877f / (um * kelvin));
    return (119104.2972f / (um * square * square)) * w / (1.f - w);
}
