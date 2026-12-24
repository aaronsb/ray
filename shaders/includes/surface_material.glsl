// std430, 80 bytes. Keep in sync with parametric::Material.
struct Material {
    float r, g, b;
    uint type;
    float roughness, metallic, ior, emissive;
    float r2, g2, b2, frequency;
    uint seed;
    float offsetX, offsetY, offsetZ;
    float dispersion;
    uint baseMap; // image that multiplies rgb, counted from 1
    float through; // light a thin leaf lets through, against what it reflects
    uint surface;  // texture set, counted from 1
};

float spectralIOR(Material mat, float band) {
    return max(1.001, mat.ior + mat.dispersion * band);
}
