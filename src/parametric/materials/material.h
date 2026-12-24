#pragma once

// Material data structures for GPU upload
// Supports diffuse, metal, glass, and emissive materials

#include <algorithm>
#include <stdexcept>
#include <vector>
#include <array>
#include <map>
#include <cstdint>
#include <string>
#include <unordered_map>

namespace parametric {

// Library classification is independent of the GPU shading model.
enum class MaterialFamily { Unspecified, Metals, Crystals, Amorphous, Minerals, Vegetation };
inline constexpr std::array materialFamilyNames{
    "unspecified", "metals", "crystals", "amorphous", "minerals", "vegetation"
};

inline MaterialFamily parseMaterialFamily(const std::string& name) {
    for (size_t i = 0; i < materialFamilyNames.size(); ++i)
        if (name == materialFamilyNames[i])
            return static_cast<MaterialFamily>(i);
    throw std::runtime_error("Unknown material family " + name);
}

// Material types (matches shader)
enum class MaterialType : uint32_t {
    Diffuse = 0,
    Metal = 1,
    Glass = 2,
    Emissive = 3,
    Checker = 4, Noise = 5, Marble = 6, Stripes = 7, Granite = 8,
};

inline constexpr std::array materialTypeNames{"diffuse","metal","glass","emissive","checker","noise","marble","stripes","granite"};

// GPU Material. Keep the std430 array stride in surface_material.glsl in sync.
struct alignas(16) Material {
    float r, g, b;          // albedo
    uint32_t type;          // MaterialType
    float roughness;        // 0=mirror, 1=matte
    float metallic;         // 0=dielectric, 1=conductor
    float ior;              // index of refraction
    float emissive;         // emission multiplier
    float r2=0, g2=0, b2=0, frequency=1;
    uint32_t seed=0;
    float offsetX=0, offsetY=0, offsetZ=0;
    float dispersion = .012f; // Half the red-to-blue IOR range, used by glass
    uint32_t baseMap = 0;     // Image that multiplies the albedo, counted from 1. 0 for none
    float through = 0;        // light a thin leaf lets through, against what it reflects
    uint32_t surface = 0;     // Texture set, counted from 1. 0 for none
};
static_assert(sizeof(Material)==80);

// Material library builder
class MaterialLibrary {
public:
    // Add a material, returns its index
    uint32_t add(const Material& mat);

    // Add with name for lookup
    uint32_t add(const std::string& name, const Material& mat,
                 MaterialFamily family = MaterialFamily::Unspecified);

    MaterialFamily family(uint32_t index) const { return m_entries.at(index).family; }

    // Keep declaration order so seeded selections replay across runs.
    std::vector<std::string> members(MaterialFamily group) const {
        std::vector<std::string> result;
        for (const auto& entry : m_entries)
            if (entry.family == group && !entry.name.empty())
                result.push_back(entry.name);
        return result;
    }

    bool contains(const std::string& name) const { return m_nameIndex.count(name) != 0; }

    // Lookup by name (returns 0 if not found)
    uint32_t find(const std::string& name) const;

    // Reverse lookup: get name for index (empty if anonymous)
    std::string nameForIndex(uint32_t idx) const;

    void updatePrefix(const MaterialLibrary& source) {
        if (source.count() > count()) throw std::runtime_error("Animated material count changed");
        std::copy(source.m_materials.begin(), source.m_materials.end(), m_materials.begin());
    }

    // Data accessor for GPU upload
    const std::vector<Material>& materials() const { return m_materials; }
    void overrideDispersion(float offset) {
        if (offset < 0) return;
        for (auto& m : m_materials)
            if (m.type == uint32_t(MaterialType::Glass)) m.dispersion = offset;
    }
    uint32_t count() const { return static_cast<uint32_t>(m_materials.size()); }

    // Files used as Material::baseMap. Dark parts of the mask cut holes. Either
    // name may be empty. Materials share repeated pairs.
    struct Image {
        std::string color, mask;
        bool operator==(const Image& o) const { return color == o.color && mask == o.mask; }
    };
    uint32_t addImage(const std::string& color, const std::string& mask = "") {
        const Image image{color, mask};
        auto it = std::find(m_images.begin(), m_images.end(), image);
        if (it == m_images.end()) it = m_images.insert(it, image);
        return uint32_t(it - m_images.begin()) + 1;
    }
    const std::vector<Image>& images() const { return m_images; }

    // A texture set that a material names. files holds the pictures that the
    // text file of the set lists. Without one, a set "wall" has the pictures
    // wall-color.png and so on.
    struct Surface {
        std::string path;
        std::map<std::string, std::string> files;
        std::array<float, 3> mean{.8f, .8f, .8f}; // in linear light, where the picture is missing
        float repeat = 2;       // meters to the next copy
        float depth = .012f;    // meters from black to white in the height
        bool through = false;   // a pane that lets light through, colored by the set
        bool tinted = false;    // the material has a color of its own
        bool operator==(const Surface& o) const {
            return path == o.path && files == o.files && repeat == o.repeat && depth == o.depth && through == o.through && tinted == o.tinted;
        }
        std::string file(const std::string& map) const {
            if (const auto it = files.find(map); it != files.end()) return it->second;
            return path + "-" + map + ".png";
        }
    };
    uint32_t addSurface(const Surface& surface) {
        auto it = std::find(m_surfaces.begin(), m_surfaces.end(), surface);
        if (it == m_surfaces.end()) it = m_surfaces.insert(it, surface);
        return uint32_t(it - m_surfaces.begin()) + 1;
    }
    const std::vector<Surface>& surfaces() const { return m_surfaces; }
    // A material without a color of its own takes the mean of its set, so
    // that everything that knows no textures sees the right one.
    void settleColors(const std::vector<std::array<float, 3>>& means) {
        for (auto& m : m_materials)
            if (m.surface && m.surface <= means.size() && !m_surfaces.at(m.surface - 1).tinted)
                m.r = means[m.surface - 1][0], m.g = means[m.surface - 1][1], m.b = means[m.surface - 1][2];
    }
    bool letsThrough(uint32_t material) const {
        const uint32_t set = material < count() ? m_materials[material].surface : 0;
        return set && m_surfaces.at(set - 1).through;
    }
    bool hasPanes() const {
        return std::any_of(m_surfaces.begin(), m_surfaces.end(), [](const auto& s) { return s.through; });
    }
    bool hasMask(uint32_t material) const {
        const uint32_t image = material < count() ? m_materials[material].baseMap : 0;
        return image && !m_images.at(image - 1).mask.empty();
    }

    void clear();

private:
    std::vector<Material> m_materials;
    std::vector<Image> m_images;
    std::vector<Surface> m_surfaces;
    struct Entry {
        std::string name;
        MaterialFamily family = MaterialFamily::Unspecified;
    };
    std::vector<Entry> m_entries;
    std::unordered_map<std::string, uint32_t> m_nameIndex;
};

// Inline implementations

inline uint32_t MaterialLibrary::add(const Material& mat) {
    uint32_t idx = count();
    m_materials.push_back(mat);
    m_entries.emplace_back();
    return idx;
}

inline uint32_t MaterialLibrary::add(const std::string& name, const Material& mat,
                                     MaterialFamily family) {
    uint32_t idx = add(mat);
    m_nameIndex[name] = idx;
    m_entries[idx] = {name, family};
    return idx;
}

inline uint32_t MaterialLibrary::find(const std::string& name) const {
    auto it = m_nameIndex.find(name);
    return (it != m_nameIndex.end()) ? it->second : 0;
}

inline std::string MaterialLibrary::nameForIndex(uint32_t idx) const {
    return idx < count() ? m_entries[idx].name : "";
}

inline void MaterialLibrary::clear() {
    m_materials.clear();
    m_images.clear();
    m_surfaces.clear();
    m_entries.clear();
    m_nameIndex.clear();
}

} // namespace parametric
