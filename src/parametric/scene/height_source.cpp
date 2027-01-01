#include "../land/landforms.h"
#include <QCryptographicHash>
#include <QFile>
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
} // namespace parametric
