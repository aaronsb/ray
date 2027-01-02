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
    using GroundOpen = void* (*)(const unsigned char*, size_t, double, double, const unsigned char*, size_t);
    using GroundSample = int32_t (*)(const void*, const Vec*, size_t, float (*)[5]);
    GroundSample ground = nullptr;
    Sample sample;
    Close close;
    void* handle;
  public:
    HeightSource(const QByteArray& data, double radius, double sea, const WeatherGrid* weather) {
        const QFileInfo provider(qEnvironmentVariable("SPLATIVERSE_HEIGHT_PROVIDER"));
        if (!provider.isAbsolute() || !provider.isFile())
            throw std::runtime_error("height-source requires an absolute SPLATIVERSE_HEIGHT_PROVIDER library");
        library.setFileName(provider.canonicalFilePath());
        auto open = reinterpret_cast<Open>(library.resolve("splat_height_open_v1"));
        sample = reinterpret_cast<Sample>(library.resolve("splat_height_sample_v1"));
        close = reinterpret_cast<Close>(library.resolve("splat_height_close_v1"));
        if (!open || !sample || !close)
            throw std::runtime_error("height-source v1 unavailable: " + library.errorString().toStdString());
        const auto bytes = reinterpret_cast<const unsigned char*>(data.constData());
        if (QJsonDocument::fromJson(data).object().contains("finish")) {
            auto start = reinterpret_cast<GroundOpen>(library.resolve("splat_ground_open_v1"));
            ground = reinterpret_cast<GroundSample>(library.resolve("splat_ground_sample_v1"));
            if (!start || !ground) throw std::runtime_error("height-source finish provider unavailable");
            const auto& water = weather ? weather->currentData : std::string("[]");
            handle = start(bytes, size_t(data.size()), radius, sea,
                           reinterpret_cast<const unsigned char*>(water.data()), water.size());
        } else handle = open(bytes, size_t(data.size()), radius, sea);
        if (!handle) throw std::runtime_error("height-source provider rejected snapshot, radius or sea");
    }
    ~HeightSource() override { close(handle); }
    bool finalHeights() const override { return true; }
    std::vector<Landform> at(const std::vector<Vec>& up, double, const Noise&) const override {
        static_assert(sizeof(Vec) == 3 * sizeof(double));
        std::vector<Landform> result(up.size());
        const auto capacity = std::min<size_t>(65536, up.size());
        if (ground) {
            auto rows = std::make_unique<float[][5]>(capacity);
            for (size_t first = 0; first < up.size(); first += capacity) {
                const auto n = std::min(capacity, up.size() - first);
                if (!ground(handle, up.data()+first, n, rows.get()))
                    throw std::runtime_error("signed ground sample failed");
                for (size_t i = 0; i < n; ++i) {
                    auto& row = rows[i];
                    if (!std::isfinite(row[0]) || !std::all_of(row+1,row+5,[](float x){return x>=0 && x<=1;}))
                        throw std::runtime_error("invalid signed ground sample");
                    result[first+i].height = row[0];
                    std::copy_n(row+1,4,result[first+i].finish.begin());
                }
            }
            return result;
        }
        std::vector<float> heights(capacity);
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

std::shared_ptr<const Landforms> loadHeights(const std::string& path, const std::string& revision, double radius, double sea, const WeatherGrid* weather) {
    QFile file(QString::fromStdString(path));
    if (!QFileInfo(file).isFile() || !file.open(QIODevice::ReadOnly))
        throw std::runtime_error("cannot read height-source snapshot");
    constexpr int maxBytes = 128 * 1024; // includes signed bed profiles at a junction
    const auto data = file.read(maxBytes+1);
    if (data.isEmpty() || data.size() > maxBytes || !file.atEnd() || file.error() != QFileDevice::NoError ||
        QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex().toStdString() != revision)
        throw std::runtime_error("invalid height-source size or SHA-256");
    return std::make_shared<HeightSource>(data, radius, sea, weather);
}

static std::shared_ptr<const WeatherGrid> decodeWeather(const QByteArray& bytes, const std::string& digest, bool cloudsOnly);

std::shared_ptr<const WeatherGrid> loadWeatherGrid(const std::string& path, const std::string& digest, bool cloudsOnly) {
    QFile file(QString::fromStdString(path));
    if (!QFileInfo(file).isFile() || !file.open(QIODevice::ReadOnly))
        throw std::runtime_error("invalid weather-grid anchor or file");
    const auto bytes = file.read(8 * 1024 * 1024);
    if (!file.atEnd() || file.error() != QFileDevice::NoError ||
        QCryptographicHash::hash(bytes,QCryptographicHash::Sha256).toHex().toStdString() != digest)
        throw std::runtime_error("invalid weather-grid size or SHA-256");
    return decodeWeather(bytes, digest, cloudsOnly);
}

std::shared_ptr<const WeatherGrid> loadSkyPreset(const std::string& name, std::optional<double> cover) {
    // Never interpret a scene symbol as a resource path. Old weather names
    // select the nearest authored analogue, with its own revision and seed.
    const char* preset = "fair";
    if (name == "tropics" || name == "storm") preset = "tropical";
    else if (name == "thunderstorm" || name == "cold-front") preset = "squall";
    else if (name == "overcast" || name == "low") preset = "overcast";
    else if (name == "warm-front" || name == "warm-sector") preset = "warm-front";
    else if (name == "wisps" || name == "high" || name == "polar") preset = "wisps";
    else if (!name.empty() && name != "today" && name != "fair" && name != "trades" && name != "showers")
        qWarning("Unknown weather '%s', using the fair Atmos sounding", name.c_str());
    QFile file(QStringLiteral(":/ray/skies/") + preset + ".cloud");
    if (!file.open(QIODevice::ReadOnly)) throw std::runtime_error("missing bundled Atmos field");
    auto bytes = file.readAll();
    if (cover) {
        if (!(*cover >= .05 && *cover <= .95)) throw std::runtime_error("invalid preset cover");
        // Set the occupied fraction before optical projection. Preserve
        // heights, condensates, motion, linked cells and the other layer.
        auto data = QJsonDocument::fromJson(bytes).object();
        auto rows = data["rows"].toArray();
        auto row = rows.at(0).toArray();
        if (rows.size() != 1 || row.size() != 17) throw std::runtime_error("expected a single Atmos sounding");
        row[row.at(2).toDouble() > 0 ? 0 : 3] = *cover;
        data["rows"] = QJsonArray{row};
        data["revision"] = data["revision"].toString() + "/cover/" + QString::number(*cover, 'g', 17);
        bytes = QJsonDocument(data).toJson(QJsonDocument::Compact);
    }
    return decodeWeather(bytes, QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex().toStdString(), true);
}

static std::shared_ptr<const WeatherGrid> decodeWeather(const QByteArray& bytes, const std::string& digest, bool cloudsOnly) {
    const auto data = QJsonDocument::fromJson(bytes).object();
    auto grid = std::make_shared<WeatherGrid>();
    grid->digest = digest;
    if (cloudsOnly) {
        const int version = data["version"].toInt();
        if ((version != 1 && version != 2) || data["kind"].toString() != "cloud-field")
            throw std::runtime_error("expected cloud-field v1 or v2");
        for (const auto& key : data.keys())
            if (key != "version" && key != "kind" && key != "revision" && key != "tick" &&
                key != "seed" && key != "condensates" && key != "rows" && !(version == 2 && (key == "storms" || key == "radiusM")))
                throw std::runtime_error("unexpected cloud-field property " + key.toStdString());
    } else {
        if (data.contains("currents") || data.contains("currentHeight")) {
            const auto strips = data["currents"].toArray();
            grid->currentData = QJsonDocument(strips).toJson(QJsonDocument::Compact).toStdString();
            grid->currentHeight = data["currentHeight"].toString().toStdString();
            if (data["version"].toInt() != 2 || strips.isEmpty() || grid->currentHeight.size() != 64 ||
                grid->currentHeight.find_first_not_of("0123456789abcdef") != std::string::npos)
                throw std::runtime_error("invalid current source");
            size_t left = WeatherGrid::currentLimit;
            for (auto strip : strips) {
                const auto obj = strip.toObject();
                const auto knots = obj["knots"].toArray();
                WeatherGrid::Current flow{obj["halfWidthM"].toDouble(), {}};
                if (!(flow.halfWidth > 0 && flow.halfWidth <= 10000) ||
                    knots.size() < 2 || size_t(knots.size()-1) > left)
                    throw std::runtime_error("invalid current width or count");
                left -= knots.size()-1;
                for (auto row : knots) {
                    const auto v = row.toArray();
                    if (v.size()!=6 || !std::all_of(v.begin(), v.end(), [](QJsonValue x){ return x.isDouble(); }))
                        throw std::runtime_error("invalid current knot");
                    WeatherGrid::Current::Knot k{{v[0].toDouble(), v[1].toDouble(), v[2].toDouble()},
                                                  v[3].toDouble(), v[4].toDouble(), v[5].toDouble()};
                    auto& a = k.up;
                    const double norm = std::hypot(a[0],a[1],a[2]);
                    if (std::abs(norm-1.) > 1e-8 || std::abs(k.level)>50000 ||
                        !(k.speed > 0 && k.speed <= 1000) || k.ice < 0 || k.ice > 1)
                        throw std::runtime_error("invalid current units");
                    for (auto& x : a) x /= norm;
                    if (!flow.knots.empty()) {
                        const auto& b = flow.knots.back();
                        const double step = std::hypot(a[0]-b.up[0],a[1]-b.up[1],a[2]-b.up[2]);
                        if (step < 1e-9 || step > .01 || k.level > b.level)
                            throw std::runtime_error("invalid current reach");
                    }
                    flow.knots.push_back(k);
                }
                grid->currents.push_back(std::move(flow));
            }
        }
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
    }
    grid->layered = cloudsOnly || data["version"].toInt() == 2;
    if (grid->layered) {
        const auto names = data["condensates"].toArray();
        if (names.size()!=2) throw std::runtime_error("expected two weather-grid condensates");
        for (int i=0; i<2; ++i) {
            const auto name = names.at(i).toString();
            if (name!="drops" && name!="ice") throw std::runtime_error("unknown weather-grid condensate");
            grid->substances[i] = name=="ice" ? 1 : 0;
        }
    }
    if (cloudsOnly && data["version"].toInt() == 2) {
        grid->stormRadiusM = data["radiusM"].toInt();
        if (grid->stormRadiusM < 100000 || grid->stormRadiusM > 20000000)
            throw std::runtime_error("invalid storm radius");
        const auto cells = data["storms"].toArray();
        if (cells.isEmpty() || cells.size() > 128)
            throw std::runtime_error("invalid storm count");
        for (const auto item : cells) {
            // Latitude, longitude and bearing east of north, in degrees.
            const auto row = item.toArray();
            if (row.size() != 11) throw std::runtime_error("invalid storm stride");
            const auto read = [&](int i, double low, double high) {
                const double n = row.at(i).toDouble(low-1);
                if (!(n >= low && n <= high)) throw std::runtime_error("invalid storm value");
                return n;
            };
            const double a = read(0,-90,90)*M_PI/180, b = read(1,-180,180)*M_PI/180;
            const double h = read(2,0,360)*M_PI/180, side = read(3,-1,1);
            const int next = row.at(4).toInt(-1);
            if (std::abs(side) != 1 || next < 0 || next >= cells.size())
                throw std::runtime_error("invalid storm direction or link");
            WeatherGrid::Thunderstorm cell{};
            cell.up = {std::cos(a)*std::sin(b),std::sin(a),std::cos(a)*std::cos(b)};
            const std::array<double,3> east{std::cos(b),0,-std::sin(b)};
            const std::array<double,3> north{-std::sin(a)*std::sin(b),std::cos(a),-std::sin(a)*std::cos(b)};
            for (int i=0; i<3; ++i) {
                cell.axis[i] = north[i]*std::cos(h) + east[i]*std::sin(h);
                cell.ahead[i] = side*(east[i]*std::cos(h) - north[i]*std::sin(h));
            }
            cell.base = float(read(5,1,18000));
            cell.top = float(read(6,cell.base+100,20400));
            cell.age = float(read(7,0,1));
            cell.anvil = float(read(8,0,1));
            cell.room = float(read(9,0,60000));
            cell.line = cell.room > 0;
            cell.opacity = float(-std::expm1(-read(10,1e-6,1e5)));
            cell.substance = grid->substances[0];
            cell.upper = grid->substances[1];
            grid->storms.push_back(cell);
        }
        for (int i=0; i<cells.size(); ++i)
            grid->storms[i].next = grid->storms[cells.at(i).toArray().at(4).toInt()].up;
    }
    // Average transmission, never exp(-average depth). Apply the optical
    // weight exactly once, before the regional and global fields mix.
    const auto project = [](float& cover, const float* p) {
        if (!(p[0]>=0 && p[0]<=1e5f && p[1]>=0 && p[1]<=1 && p[2]>=0 && p[2]<=1 && p[3]>=0 && p[3]<=1))
            throw std::runtime_error("invalid weather-grid optical moments");
        cover *= -std::expm1(-p[0]);
    };
    const auto detail = data["detail"].toArray();
    if (!cloudsOnly && detail.size()!=97*97) throw std::runtime_error("invalid weather-grid inset size");
    grid->detail.reserve(detail.size());
    for (const auto item : detail) {
        const auto c = item.toArray();
        if (c.size()!=(grid->layered ? 7 : 3)) throw std::runtime_error("invalid weather-grid inset stride");
        std::array<float,7> a{};
        for (int j=0; j<c.size(); ++j) a[j]=float(c.at(j).toDouble(-1));
        if (!(a[0]>=0 && a[0]<=1 && a[1]>=0 && a[2]>=0 && a[1]+a[2]<=20400))
            throw std::runtime_error("invalid weather-grid inset");
        if (grid->layered) project(a[0],a.data()+3);
        grid->detail.push_back(a);
    }
    grid->heightPerSqrtEnergy = data["heightPerSqrtEnergy"].toDouble();
    grid->revision = data["revision"].toString().toStdString();
    const auto unsignedField = [&](const char* key) {
        const double value = data[key].toDouble(-1);
        if (!(value >= 0 && value <= UINT32_MAX && std::floor(value) == value))
            throw std::runtime_error(std::string("invalid weather-grid ") + key);
        return uint32_t(value);
    };
    grid->tick = unsignedField("tick");
    if (data.contains("seed")) grid->seed = unsignedField("seed");
    const auto rows = data["rows"].toArray();
    if ((!grid->layered && data["version"].toInt() != 1) ||
        (rows.size() != 128 * 65 && !(cloudsOnly && rows.size() == 1)) ||
        grid->revision.empty() || grid->revision.size() > 512 ||
        (cloudsOnly ? !grid->seed : !(grid->heightPerSqrtEnergy > 0 && grid->heightPerSqrtEnergy <= 1)))
        throw std::runtime_error("invalid weather-grid header");
    grid->rows.reserve(rows.size());
    for (const auto item : rows) {
        auto row = item.toArray();
        WeatherGrid::Row a{};
        // The atmosphere omits the nine liquid channels between the
        // lower wind and the optical moments of the coupled survey.
        constexpr int seaChannels = WeatherGrid::Tau - 7;
        if (row.size() != (cloudsOnly ? WeatherGrid::Channels - seaChannels : grid->layered ? int(a.size()) : 16)) throw std::runtime_error("invalid weather-grid stride");
        for (int i = 0; i < row.size(); ++i) {
            auto value = row.at(int(i));
            if (!value.isDouble() || !(std::abs(value.toDouble()) <= 1e8))
                throw std::runtime_error("invalid weather-grid value");
            a[cloudsOnly && i >= 7 ? i + seaChannels : i] = float(value.toDouble());
        }
        if (a[0]<0 || a[0]>1 || a[1]<0 || a[2]<0 || a[1]+a[2]>20400 || a[3]<0 || a[3]>1 ||
            a[13]<0 || a[14]<0 || a[15]<0 || a[15]>1)
            throw std::runtime_error("invalid weather-grid units");
        if (grid->layered) {
            project(a[0],a.data()+WeatherGrid::Tau);
            if (a[WeatherGrid::UpperBase]<0 || a[WeatherGrid::UpperDepth]<=0 ||
                a[WeatherGrid::UpperBase]+a[WeatherGrid::UpperDepth]>20400 ||
                a[WeatherGrid::UpperTau]<0 || a[WeatherGrid::UpperTau]>1e5f)
                throw std::runtime_error("invalid weather-grid upper layer");
        }
        grid->rows.push_back(a);
    }
    if (data.contains("seaIce") || data.contains("iceReflectance")) {
        const auto ice = data["seaIce"].toArray(), rgb = data["iceReflectance"].toArray();
        if (!grid->layered || ice.size() != rows.size() || rgb.size() != 3)
            throw std::runtime_error("invalid weather-grid sea ice dimensions");
        for (int c = 0; c < 3; ++c) {
            const double value = rgb[c].toDouble(-1);
            if (!(value >= 0 && value <= 1))
                throw std::runtime_error("invalid weather-grid ice reflectance");
            grid->iceReflectance[c] = float(value);
        }
        grid->seaIce.reserve(ice.size());
        for (const auto value : ice) {
            const double area = value.toDouble(-1);
            if (!(area >= 0 && area <= grid->rows[grid->seaIce.size()][15]))
                throw std::runtime_error("invalid weather-grid ice area");
            grid->seaIce.push_back(float(area));
        }
    }
    return grid;
}
} // namespace parametric
