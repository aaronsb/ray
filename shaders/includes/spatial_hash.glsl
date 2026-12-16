// 3D spatial hashing for caustic map
// Shared between ray.comp (sampling) and caustics.comp (writing)

#ifndef SPATIAL_HASH_GLSL
#define SPATIAL_HASH_GLSL

// Must match in both shaders
layout(constant_id = 0) const float CAUSTIC_CELL_SIZE = 0.08;
const uint CAUSTIC_HASH_SIZE = 4194304;  // 4M cells for hash table
// Finer sheets split each spectral sample across many deposits. Scale
// fixed-point precision with inverse receiver area in both shader stages.
float fluxUnits() {
    float ratio = .08 / CAUSTIC_CELL_SIZE;
    return 1048576. * clamp(ratio * ratio, 1., 64.);
}

// Get 3D cell coordinates for a world position
ivec3 causticGetCell3D(vec3 pos) {
    return ivec3(floor(pos / CAUSTIC_CELL_SIZE));
}

// 3D spatial hash from cell coordinates
uint cellHash3D(ivec3 cell) {
    uint hash = uint(cell.x) * 73856093u ^
                uint(cell.y) * 19349663u ^
                uint(cell.z) * 83492791u;
    return hash % CAUSTIC_HASH_SIZE;
}

// A second choice for colliding deposits keeps bright, fine sheets intact.
uint alternateBucket(uint hash, uint signature) {
    uint x = signature * 0x9e3779b9u;
    return (hash ^ (x >> 10) ^ (x | 1u)) % CAUSTIC_HASH_SIZE;
}

// Cell signature: pack cell coords for collision validation
// High bit set to distinguish from empty cells
uint cellSignature(ivec3 cell) {
    uint px = uint(cell.x + 512) & 0x3FFu;
    uint py = uint(cell.y + 512) & 0x3FFu;
    uint pz = uint(cell.z + 512) & 0x3FFu;
    return (px) | (py << 10) | (pz << 20) | 0x80000000u;
}

#endif // SPATIAL_HASH_GLSL
