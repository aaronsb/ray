#include "../land/landforms.h"
#include <QCryptographicHash>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QFileInfo>
#include <QLibrary>
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace parametric {
namespace {
// The operator chooses executable code. Scene resources only describe a
// snapshot, opened once before scene publication and held through tile jobs.
class HeightSource final : public Landforms {
    QLibrary library;
    using Open = void* (*)(const unsigned char*, size_t, double, double);
    using Sample = int32_t (*)(const void*, const Vec*, size_t, float*);
    using Close = void (*)(void*);
    Sample sample;
    Close close;
    void* handle;
  public:
    HeightSource(const QByteArray& data, double radius, double sea) {
        const QFileInfo provider(qEnvironmentVariable("SPLATIVERSE_HEIGHT_PROVIDER"));
        if (!provider.isAbsolute() || !provider.isFile())
            throw std::runtime_error("height-source requires an absolute SPLATIVERSE_HEIGHT_PROVIDER library");
        library.setFileName(provider.canonicalFilePath());
        auto open = reinterpret_cast<Open>(library.resolve("splat_height_open_v1"));
        sample = reinterpret_cast<Sample>(library.resolve("splat_height_sample_v1"));
        close = reinterpret_cast<Close>(library.resolve("splat_height_close_v1"));
        if (!open || !sample || !close)
            throw std::runtime_error("height-source v1 unavailable: " + library.errorString().toStdString());
        handle = open(reinterpret_cast<const unsigned char*>(data.constData()), size_t(data.size()), radius, sea);
        if (!handle) throw std::runtime_error("height-source provider rejected snapshot, radius or sea");
    }
    ~HeightSource() override { close(handle); }
    bool finalHeights() const override { return true; }
    std::vector<Landform> at(const std::vector<Vec>& up, double, const Noise&) const override {
        static_assert(sizeof(Vec) == 3 * sizeof(double));
        std::vector<Landform> result(up.size());
        std::vector<float> heights(std::min<size_t>(65536, up.size()));
        for (size_t first = 0; first < up.size(); first += heights.size()) {
            const auto n = std::min(heights.size(), up.size() - first);
            if (sample(handle, up.data() + first, n, heights.data()) != 1)
                throw std::runtime_error("height-source batch failed");
            for (size_t i = 0; i < n; ++i) {
                if (!std::isfinite(heights[i])) throw std::runtime_error("non-finite height-source sample");
                result[first + i].height = heights[i];
            }
        }
        return result;
    }
};
} // namespace

std::shared_ptr<const Landforms> loadHeights(const std::string& path, const std::string& revision, double radius, double sea) {
    QFile file(QString::fromStdString(path));
    if (!QFileInfo(file).isFile() || !file.open(QIODevice::ReadOnly))
        throw std::runtime_error("cannot read height-source snapshot");
    const auto data = file.read(65537);
    if (data.isEmpty() || data.size() > 65536 || !file.atEnd() || file.error() != QFileDevice::NoError ||
        QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex().toStdString() != revision)
        throw std::runtime_error("invalid height-source size or SHA-256");
    return std::make_shared<HeightSource>(data, radius, sea);
}

std::shared_ptr<const WeatherGrid> loadWeatherGrid(const std::string& path, const std::string& digest) {
    QFile file(QString::fromStdString(path));
    if (!QFileInfo(file).isFile() || !file.open(QIODevice::ReadOnly))
        throw std::runtime_error("invalid weather-grid anchor or file");
    const auto bytes = file.read(4 * 1024 * 1024);
    if (!file.atEnd() || file.error() != QFileDevice::NoError ||
        QCryptographicHash::hash(bytes,QCryptographicHash::Sha256).toHex().toStdString() != digest)
        throw std::runtime_error("invalid weather-grid size or SHA-256");
    const auto data = QJsonDocument::fromJson(bytes).object();
    auto grid = std::make_shared<WeatherGrid>();
    grid->digest = digest;
    const auto anchor = data["anchor"].toArray();
    grid->latitude = anchor.at(0).toDouble(999);
    grid->longitude = anchor.at(1).toDouble(999);
    grid->swellLengthM = data["swellLengthM"].toDouble();
    grid->surfaceWind = data["surfaceWind"].toDouble(-1);
    if (anchor.size()!=2 || !(std::abs(grid->latitude)<=90 && std::abs(grid->longitude)<=180) ||
        !(grid->swellLengthM >= 1 && grid->swellLengthM <= 1000 && grid->surfaceWind>=0 && grid->surfaceWind<=1))
        throw std::runtime_error("invalid weather-grid anchor or liquid");
    const double a = grid->latitude*M_PI/180, b = grid->longitude*M_PI/180;
    grid->center = {std::cos(a)*std::sin(b),std::sin(a),std::cos(a)*std::cos(b)};
    grid->east = {std::cos(b),0,-std::sin(b)};
    grid->north = {-std::sin(a)*std::sin(b),std::cos(a),-std::sin(a)*std::cos(b)};
    const auto detail = data["detail"].toArray();
    if (detail.size()!=97*97) throw std::runtime_error("invalid weather-grid inset size");
    grid->detail.reserve(detail.size());
    for (const auto item : detail) {
        const auto c = item.toArray();
        const double cover=c.at(0).toDouble(-1), base=c.at(1).toDouble(-1), depth=c.at(2).toDouble(-1);
        if (c.size()!=3 || !(cover>=0 && cover<=1 && base>=0 && depth>=0 && base+depth<=20400))
            throw std::runtime_error("invalid weather-grid inset");
        grid->detail.push_back({float(cover),float(base),float(depth)});
    }
    grid->heightPerSqrtEnergy = data["heightPerSqrtEnergy"].toDouble();
    grid->revision = data["revision"].toString().toStdString();
    grid->tick = data["tick"].toInt(-1);
    const auto rows = data["rows"].toArray();
    if (data["version"].toInt() != 1 || rows.size() != 128 * 65 || grid->tick < 0 ||
        grid->revision.empty() || grid->revision.size() > 512 ||
        !(grid->heightPerSqrtEnergy > 0 && grid->heightPerSqrtEnergy <= 1))
        throw std::runtime_error("invalid weather-grid header");
    grid->rows.reserve(rows.size());
    for (const auto item : rows) {
        auto row = item.toArray();
        WeatherGrid::Row a;
        if (row.size() != int(a.size())) throw std::runtime_error("invalid weather-grid stride");
        for (size_t i = 0; i < a.size(); ++i) {
            auto value = row.at(int(i));
            if (!value.isDouble() || !(std::abs(value.toDouble()) <= 1e8))
                throw std::runtime_error("invalid weather-grid value");
            a[i] = float(value.toDouble());
        }
        if (a[0]<0 || a[0]>1 || a[1]<0 || a[2]<0 || a[1]+a[2]>20400 || a[3]<0 || a[3]>1 ||
            a[13]<0 || a[14]<0 || a[15]<0 || a[15]>1)
            throw std::runtime_error("invalid weather-grid units");
        grid->rows.push_back(a);
    }
    return grid;
}
} // namespace parametric
