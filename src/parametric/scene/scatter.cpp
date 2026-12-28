#include "../land/scatter.h"
#include "../land/planet.h"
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

double number(const QJsonObject& object, const char* key, double lo, double hi) {
    const auto value = object[key];
    const auto x = value.toDouble();
    if (!value.isDouble() || !(x >= lo && x <= hi)) throw std::runtime_error(std::string("missing or invalid ") + key);
    return x;
}

} // namespace

std::shared_ptr<const ScatterPatch> readScatter(const std::string& path) {
    constexpr int maxBytes = 8 * 1024 * 1024, maxItems = 32768;
    QFile file(QString::fromStdString(path));
    if (!QFileInfo(file).isFile() || !file.open(QIODevice::ReadOnly)) throw std::runtime_error("cannot open scatter file");
    const auto bytes = file.read(maxBytes + 1);
    if (file.error() != QFile::NoError || bytes.size() > maxBytes) throw std::runtime_error("cannot read scatter file within 8 MiB");
    const auto object = QJsonDocument::fromJson(bytes).object();
    if (object.size() != 3 || object["version"].toDouble() != 1 || !object["instances"].isArray())
        throw std::runtime_error("expected version 1, id and instances array");
    const auto instances = object["instances"].toArray();
    if (instances.size() > maxItems) throw std::runtime_error("more than 32768 instances");
    auto patch = std::make_shared<ScatterPatch>();
    patch->id = idOf(object);
    std::set<std::string> ids;
    const auto& models = Land::models();
    for (const auto value : instances) {
        const auto entry = value.toObject();
        const auto id = idOf(entry);
        if (!ids.insert(id).second) throw std::runtime_error("duplicate instance " + id);
        if (entry.size() != 7) throw std::runtime_error("unexpected field count for " + id);
        const auto name = entry["model"].toString().toStdString();
        const double variant = number(entry, "variant", 0, 3);
        const auto m = std::find_if(models.begin(), models.end(), [&](const auto& model) {
            return model.name == name && model.variant == variant;
        });
        if (m == models.end()) throw std::runtime_error("unknown model or variant for " + id);
        const double scale = number(entry, "scale", .01, 2), turn = number(entry, "turnDeg", -360, 360);
        if (m->height * scale > ScatterPatch::maxHeightM) throw std::runtime_error("scaled model exceeds 54 m for " + id);
        const double lat = number(entry, "latitudeDeg", -90, 90), lon = number(entry, "longitudeDeg", -180, 180);
        const double phi = lat * M_PI / 180, lambda = (lon == 180 ? -180 : lon) * M_PI / 180;
        const double c = std::abs(lat) == 90 ? 0 : std::cos(phi);
        const Planet::Vec up{c * std::sin(lambda), std::sin(phi), c * std::cos(lambda)};
        const auto home = Planet::under(up, 0);
        const auto [u, v] = Planet::within(up, home);
        auto& tile = patch->tiles[{home.face, home.x, home.z}];
        tile.push_back({id, uint32_t(m - models.begin()), up, home.west() + u, home.north() + v, scale, turn});
    }
    for (auto& [home, items] : patch->tiles) {
        // LiveLand stores the two groups in separate mesh slots. Preserve
        // this order even if a producer changes JSON iteration order.
        const auto small = [&](const auto& item) { return models[item.model].small(); };
        const auto low = std::count_if(items.begin(), items.end(), small);
        if (low > Land::mostSmall || items.size() - low > Land::mostTrees)
            throw std::runtime_error("instance count exceeds L0 tile capacity");
        std::sort(items.begin(), items.end(), [&](const auto& a, const auto& b) {
            return small(a) == small(b) ? a.id < b.id : small(a) < small(b);
        });
    }
    patch->supplied = patch->accepted = uint32_t(instances.size());
    return patch;
}

} // namespace parametric
