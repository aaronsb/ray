#include "../land/scatter.h"
#include "../land/fragments.h"
#include "../land/planet.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <algorithm>
#include <cmath>
#include <set>
#include <stdexcept>

namespace parametric {
namespace {

std::string idOf(const QJsonObject& object) {
    const auto id = object["id"].toString();
    if (id.isEmpty() || id.size() > 128) throw std::runtime_error("expected an id of 1 to 128 characters");
    for (const auto character : id.toUcs4())
        if (!QChar::isPrint(character) || QChar::isSpace(character))
            throw std::runtime_error("id contains a space or control character");
    return id.toStdString();
}

double bounded(const QJsonValue& value, const char* key, double lo, double hi) {
    const auto x = value.toDouble();
    if (!value.isDouble() || !(x >= lo && x <= hi)) throw std::runtime_error(std::string("missing or invalid ") + key);
    return x;
}

double number(const QJsonObject& object, const char* key, double lo, double hi) {
    return bounded(object[key], key, lo, hi);
}

QJsonObject readPatch(const std::string& path, const std::string& kind) {
    constexpr int maxBytes = 8 * 1024 * 1024;
    QFile file(QString::fromStdString(path));
    if (!QFileInfo(file).isFile() || !file.open(QIODevice::ReadOnly)) throw std::runtime_error("cannot open " + kind + " file");
    const auto bytes = file.read(maxBytes + 1);
    if (file.error() != QFile::NoError || bytes.size() > maxBytes) throw std::runtime_error("cannot read " + kind + " file within 8 MiB");
    return QJsonDocument::fromJson(bytes).object();
}

// The resource is opaque. Resolving it never starts a provider or opens a
// connection. Names must stay inside the directory containing this scatter.
std::string streamPath(const std::string& path, const QString& name) {
    if (name.isEmpty() || !QDir::isRelativePath(name) || name.contains('\\') || name.contains(':') ||
        name.contains(QChar::Null) || QDir::cleanPath(name) != name || name.startsWith("../"))
        throw std::runtime_error("stream needs a safe relative file name");
    const auto root = QFileInfo(QString::fromStdString(path)).canonicalPath();
    const QFileInfo file(QDir(root), name);
    if (root.isEmpty() || !file.isFile() || file.canonicalFilePath() != file.absoluteFilePath())
        throw std::runtime_error("stream needs a local regular file without symlinks");
    return file.absoluteFilePath().toStdString();
}

void readPrototypes(ScatterPatch& patch, const QJsonArray& declarations) {
    // Detail streams can add a compact second palette to an already
    // full page library. This is independent of the instance limits.
    const int limit = patch.detailSpan ? 72 : 64;
    if (!patch.layered || declarations.isEmpty() || declarations.size() > limit)
        throw std::runtime_error("prototypes requires layered scatter and an array of 1 to " +
                                 std::to_string(limit) + " models");
    const auto& stock = Land::models();
    std::set<std::string> keys;
    for (const auto& m : stock) keys.insert(m.name + std::to_string(m.variant));
    for (const auto value : declarations) {
        const auto entry = value.toObject();
        const auto name = entry["model"].toString().toStdString();
        constexpr char letters[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";
        if (name.empty() || name.size() > 64 || name.find_first_of(letters) != 0 ||
            name.find_first_not_of(std::string(letters) + "0123456789_-") != std::string::npos)
            throw std::runtime_error("invalid scatter prototype model name");
        const double variant = number(entry, "variant", 0, 3);
        const double height = number(entry, "heightM", 0, ScatterPatch::maxHeightM);
        const double trunk = number(entry, "trunkRadiusM", 0, height);
        if (entry.size() != 5 || variant != std::floor(variant) || height == 0 || !entry["flexible"].isBool())
            throw std::runtime_error("invalid scatter prototype " + name);
        const auto key = name + std::to_string(int(variant));
        if (!keys.insert(key).second) throw std::runtime_error("duplicate or reserved scatter mesh " + key);
        patch.models.push_back({name, int(variant), height, 0, 0, 0, trunk, entry["flexible"].toBool()});
    }
    patch.prototypeCount = uint32_t(patch.models.size());
    patch.meadow = true;
}

void appendStock(ScatterPatch& patch, const QJsonArray& instances) {
    if (!patch.stream.empty()) {
        // Later regions can reference any of the base meshes.
        const auto& stock = Land::models(false, false);
        patch.models.insert(patch.models.end(), stock.begin(), stock.end());
        return;
    }
    // Keep stock indices independent of instance order and avoid demanding
    // unrelated OBJ files from scenes supplying their own geometry.
    std::set<std::pair<std::string, int>> used;
    for (const auto value : instances) {
        const auto entry = value.toObject();
        used.emplace(entry["model"].toString().toStdString(), entry["variant"].toInt(-1));
    }
    for (const auto& model : Land::models())
        if (used.count({model.name, model.variant})) patch.models.push_back(model);
}

struct Location {
    double lambda;
    Planet::Vec up;
    Planet::Tile home;
    double u, v;
};

Location locate(const QJsonObject& entry) {
    const double lat = number(entry, "latitudeDeg", -90, 90), lon = number(entry, "longitudeDeg", -180, 180);
    const double phi = lat * M_PI / 180, lambda = (lon == 180 ? -180 : lon) * M_PI / 180;
    const double c = std::abs(lat) == 90 ? 0 : std::cos(phi);
    const Planet::Vec up{c * std::sin(lambda), std::sin(phi), c * std::cos(lambda)};
    const auto home = Planet::under(up, 0);
    const auto [u, v] = Planet::within(up, home);
    return {lambda, up, home, u, v};
}

} // namespace

std::shared_ptr<const SurfaceMix> readSurfaceMix(const std::string& path) {
    const auto object = readPatch(path, "surface-mix");
    if (object.size() != 7 || object["version"].toDouble() != 1)
        throw std::runtime_error("expected surface-mix version 1, id, latitudeDeg, longitudeDeg, widthM, side and rg8");
    auto mix = std::make_shared<SurfaceMix>();
    mix->id = idOf(object);
    mix->latitudeDeg = number(object, "latitudeDeg", -90, 90);
    mix->longitudeDeg = number(object, "longitudeDeg", -180, 180);
    mix->widthM = number(object, "widthM", 1, 1024);
    const double side = number(object, "side", 2, 1025);
    if (std::floor(side) != side) throw std::runtime_error("surface-mix side must be a whole number");
    mix->side = uint32_t(side);
    const auto encoded = object["rg8"].toString().toLatin1();
    const auto bytes = QByteArray::fromBase64(encoded, QByteArray::AbortOnBase64DecodingErrors);
    if (bytes.size() != 2 * mix->side * mix->side || bytes.toBase64() != encoded)
        throw std::runtime_error("surface-mix rg8 needs two bytes per sample in canonical base64");
    mix->rg8.assign(bytes.begin(), bytes.end());
    return mix;
}

std::shared_ptr<const ScatterPatch> readScatter(const std::string& path) {
    constexpr int maxItems = 32768;
    const auto object = readPatch(path, "scatter");
    const bool sample = object.contains("smallPolicy");
    const bool layered = object["smallPolicy"].toString() == "layered";
    if (sample && !layered && object["smallPolicy"].toString() != "sample")
        throw std::runtime_error("smallPolicy must be sample or layered when present");
    const bool custom = object.contains("prototypes");
    const bool streaming = object.contains("stream");
    const bool support = object.contains("support");
    const bool detail = object.contains("detailSpan");
    const bool bound = object.contains("heightSource");
    if (object.size() != 3 + sample + custom + streaming + support + detail + bound || object["version"].toDouble() != 1 || !object["instances"].isArray())
        throw std::runtime_error("expected version 1, id and instances array");
    const auto instances = object["instances"].toArray();
    if (instances.size() > maxItems) throw std::runtime_error("more than 32768 instances");
    auto patch = std::make_shared<ScatterPatch>();
    patch->id = idOf(object);
    if (bound) {
        patch->heightRevision = object["heightSource"].toString().toStdString();
        if (!streaming || !custom || !layered || detail || !instances.isEmpty() ||
            patch->heightRevision.size()!=64 ||
            patch->heightRevision.find_first_not_of("0123456789abcdef")!=std::string::npos)
            throw std::runtime_error("heightSource needs a SHA-256 and a layered prototype stream without fixed instances or detail windows");
    }
    if (detail) {
        const int span = object["detailSpan"].toInt();
        if (!streaming || !custom || !layered || support || span < 4 || span > 16 || span % 4)
            throw std::runtime_error("detailSpan requires a planted prototype stream and a multiple of four in [4,16]");
        patch->detailSpan = span;
    }
    patch->sampleSmall = sample;
    patch->layered = layered;
    std::set<std::string> ids;
    if (streaming) patch->stream = streamPath(path, object["stream"].toString());
    if (custom) readPrototypes(*patch, object["prototypes"].toArray());
    if (support) {
        const auto kind = object["support"].toString();
        if (!streaming || !custom || (kind != "ground" && kind != "frozen-sea"))
            throw std::runtime_error("support needs a prototype stream and either ground or frozen-sea");
        for (const auto& model : patch->models)
            if (!model.small()) throw std::runtime_error("bare scatter prototypes need zero trunkRadiusM");
        patch->bareStream = true;
        patch->frozenStream = kind == "frozen-sea";
    } else if (streaming || custom) appendStock(*patch, instances);
    const auto& models = patch->models.empty() ? Land::models(layered) : patch->models;
    for (const auto value : instances) {
        const auto entry = value.toObject();
        const auto id = idOf(entry);
        if (!ids.insert(id).second) throw std::runtime_error("duplicate instance " + id);
        const bool secondary = layered && entry["secondary"].toBool();
        if (entry.size() != (secondary ? 8 : 7)) throw std::runtime_error("unexpected field count for " + id);
        const auto name = entry["model"].toString().toStdString();
        const double variant = number(entry, "variant", 0, 3);
        const auto m = std::find_if(models.begin(), models.end(), [&](const auto& model) {
            return model.name == name && model.variant == variant;
        });
        if (m == models.end()) throw std::runtime_error("unknown model or variant for " + id);
        const double scale = number(entry, "scale", .01, 2), turn = number(entry, "turnDeg", -360, 360);
        if (secondary && !m->small()) throw std::runtime_error("secondary placement requires a small model");
        // Old layered scenes only require the original palette.
        if (!custom && size_t(m - models.begin()) >= Land::models(true, false).size()) patch->meadow = true;
        if (secondary) ++patch->secondarySupplied;
        if (m->height * scale > ScatterPatch::maxHeightM) throw std::runtime_error("scaled model exceeds 54 m for " + id);
        const auto [lambda, up, home, u, v] = locate(entry);
        auto& tile = patch->tiles[{home.face, home.x, home.z}];
        tile.push_back({id, uint32_t(m - models.begin()), up, home.west() + u, home.north() + v, scale, turn, secondary});
    }
    for (auto& [home, items] : patch->tiles) {
        // LiveLand stores the two groups in separate mesh slots. Preserve
        // this order even if a producer changes JSON iteration order.
        const auto small = [&](const auto& item) { return models[item.model].small(); };
        const auto low = std::count_if(items.begin(), items.end(), small);
        if ((!sample && low > Land::mostSmall) || items.size() - low > Land::mostTrees)
            throw std::runtime_error("instance count exceeds L0 tile capacity");
        std::sort(items.begin(), items.end(), [&](const auto& a, const auto& b) {
            return small(a) == small(b) ? a.id < b.id : small(a) < small(b);
        });
    }
    patch->secondaryAccepted = patch->secondarySupplied;
    patch->supplied = patch->accepted = uint32_t(instances.size());
    return patch;
}

std::shared_ptr<const FragmentPatch> readFragments(const std::string& path) {
    const auto object = readPatch(path, "fragments");
    const bool fines = object.contains("fines");
    if (object.size() != (fines ? 5 : 4) || object["version"].toDouble() != 1 || !object["instances"].isArray())
        throw std::runtime_error("expected version 1, id, support and instances array");
    const auto support = object["support"].toString();
    if (support != "ground" && support != "frozen-sea") throw std::runtime_error("expected ground or frozen-sea support");
    const auto instances = object["instances"].toArray();
    if (instances.size() > 4096) throw std::runtime_error("more than 4096 fragments");
    auto patch = std::make_shared<FragmentPatch>();
    patch->id = idOf(object);
    patch->frozen = support == "frozen-sea";
    if (fines) {
        const auto f = object["fines"].toObject();
        if (f.size() != 5) throw std::runtime_error("expected a fines object with five fields");
        patch->fines = FragmentPatch::Fines{number(f, "latitudeDeg", -90, 90), number(f, "longitudeDeg", -180, 180),
                                               number(f, "widthM", .1, 1024), number(f, "diameterM", .00001, .03),
                                               number(f, "share", 0, 1)};
    }
    patch->supplied = uint32_t(instances.size());
    std::set<std::string> ids;
    std::set<FragmentPatch::Color> colors;
    for (const auto value : instances) {
        const auto entry = value.toObject();
        const auto id = idOf(entry);
        if (!ids.insert(id).second) throw std::runtime_error("duplicate fragment " + id);
        if (entry.size() != 8) throw std::runtime_error("unexpected field count for " + id);
        const auto model = entry["model"].toString();
        if (model != "block" && model != "chip") throw std::runtime_error("unknown fragment model for " + id);
        const auto [lambda, up, home, u, v] = locate(entry);
        const auto axes = entry["axesM"].toArray(), color = entry["albedo"].toArray();
        if (axes.size() != 3 || color.size() != 3) throw std::runtime_error("expected three dimensions and three albedos for " + id);
        FragmentPatch::Item item{id, model == "chip", up, u, v, lambda, number(entry, "turnDeg", -360, 360),
                                 number(entry, "burialM", 0, 8)};
        for (int i = 0; i < 3; ++i) {
            item.axes[i] = bounded(axes[i], "axesM", .03, 8);
            item.albedo[i] = float(bounded(color[i], "albedo", 0, 1));
        }
        if (item.burial >= item.axes[2]) throw std::runtime_error("burial must be less than height for " + id);
        colors.insert(item.albedo);
        if (colors.size() > 64) throw std::runtime_error("more than 64 fragment albedos");
        auto& tile = patch->tiles[{home.face, home.x, home.z}];
        if (patch->tiles.size() > 64 || tile.size() >= 800) throw std::runtime_error("fragments exceed 64 tiles or 800 per L0 tile");
        tile.push_back(item);
    }
    for (auto& [home, items] : patch->tiles)
        std::sort(items.begin(), items.end(), [](const auto& a, const auto& b) { return a.id < b.id; });
    return patch;
}

} // namespace parametric
