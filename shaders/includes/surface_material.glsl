// std430, 64 bytes. Keep in sync with parametric::Material.
struct Material {
    float r, g, b;
    uint type;
    float roughness, metallic, ior, emissive;
    float r2, g2, b2, frequency;
    uint seed;
    float offsetX, offsetY, offsetZ;
};
