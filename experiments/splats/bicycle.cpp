// Offline test of photon reception on the INRIA bicycle capture.
// This intentionally handles just the original degree-three PLY layout.
#include <QFile>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QQuaternion>
#include <QVector3D>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

using V = QVector3D;
static float dot(V a, V b) { return V::dotProduct(a, b); }

struct Gaussian {
    float pos[3], normal[3], dc[3], sh[3][15], opacity, scale[3], rotation[4];
};
static_assert(sizeof(Gaussian) == 248);
static size_t readHeader(QFile &file) {
    auto line = [&] { return file.readLine(256).trimmed(); };
    if (line() != "ply" || line() != "format binary_little_endian 1.0")
        qFatal("Expected binary little-endian PLY");
    auto row = line();
    if (!row.startsWith("element vertex "))
        qFatal("Expected vertex count");
    auto count = row.mid(15).toULongLong();
    auto property = [&](QByteArray name) {
        if (line() != "property float " + name)
            qFatal("Expected float property %s", name.constData());
    };
    for (auto name : {"x", "y", "z", "nx", "ny", "nz"})
        property(name);
    for (int i = 0; i < 3; ++i)
        property("f_dc_" + QByteArray::number(i));
    for (int i = 0; i < 45; ++i)
        property("f_rest_" + QByteArray::number(i));
    property("opacity");
    for (int i = 0; i < 3; ++i)
        property("scale_" + QByteArray::number(i));
    for (int i = 0; i < 4; ++i)
        property("rot_" + QByteArray::number(i));
    if (line() != "end_header" || !count || count > 20000000 ||
        count * sizeof(Gaussian) != size_t(file.size() - file.pos()))
        qFatal("Incomplete or unsupported point cloud");
    return count;
}

// Real spherical harmonics in the channel-major ordering of the PLY.
static V color(const Gaussian &g, V dir) {
    float x = dir.x(), y = dir.y(), z = dir.z();
    float f[] = {-.488603f * y,
                 .488603f * z,
                 -.488603f * x,
                 1.092548f * x * y,
                 -1.092548f * y * z,
                 .315392f * (3 * z * z - 1),
                 -1.092548f * x * z,
                 .546274f * (x * x - y * y),
                 -.590044f * y * (3 * x * x - y * y),
                 2.890611f * x * y * z,
                 -.457046f * y * (5 * z * z - 1),
                 .373176f * z * (5 * z * z - 3),
                 -.457046f * x * (5 * z * z - 1),
                 1.445306f * z * (x * x - y * y),
                 -.590044f * x * (x * x - 3 * y * y)};
    V rgb;
    for (int c = 0; c < 3; ++c) {
        float v = .5f + .282095f * g.dc[c];
        for (int i = 0; i < 15; ++i)
            v += g.sh[c][i] * f[i];
        rgb[c] = std::max(0.f, v);
    }
    return rgb;
}

static V vector3(QJsonValue value) {
    auto a = value.toArray();
    if (a.size() != 3)
        qFatal("Invalid bench vector");
    return V(a[0].toDouble(), a[1].toDouble(), a[2].toDouble());
}

// Local coordinates in Ray units. Only the original splats supply seat pixels.
struct Bench {
    V origin, right, up, front, eye, aim;
    float scale, focal;
    std::vector<V> slats;
    QImage coverage;
    explicit Bench(QString folder, bool wide) : coverage(folder + "/transmission.pgm") {
        QFile file(folder + (wide ? "/wide.json" : "/bench.json"));
        if (!file.open(QIODevice::ReadOnly))
            qFatal("Run bench.py first");
        auto json = QJsonDocument::fromJson(file.readAll()).object();
        auto axes = json["basis"].toArray();
        origin = vector3(json["origin"]);
        right = vector3(axes.at(0));
        up = vector3(axes.at(1));
        front = vector3(axes.at(2));
        scale = json["scale"].toDouble();
        eye = vector3(json["eye"]);
        aim = vector3(json["aim"]);
        focal = json["focal"].toDouble();
        for (auto board : json["slats"].toArray())
            slats.push_back(vector3(board));
        if (!(scale > 0 && focal > 0))
            qFatal("Invalid bench registration");
    }
    V world(V p) const { return origin + scale * (p.x() * right + (p.y() + 2) * up + p.z() * front); }
    V local(V p) const {
        V d = (p - origin) / scale;
        return V(dot(d, right), dot(d, up) - 2, dot(d, front));
    }
    // A row in the fitted collider profile stores lower z, upper z, top y.
    float surface(float z) const {
        for (V board : slats)
            if (z >= board.x() && z < board.y())
                return board.z();
        return -1000;
    }
};

struct Receiver {
    const Bench &bench;
    static constexpr int side = 200;
    std::vector<V> cells;
    float gain = 0;
    void read(QString path, float exposure) {
        if (bench.slats.size() != 7 || bench.coverage.size() != QSize(1100, 250))
            qFatal("Run bench.py with --reference for the offline board comparison");
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly))
            qFatal("Cannot read photon dump");
        struct Header {
            char magic[4];
            float cell;
            uint32_t passes, interleaved;
        } header;
        if (file.read(reinterpret_cast<char *>(&header), sizeof(header)) != sizeof(header) ||
            memcmp(header.magic, "RCF1", 4) || header.cell != .02f || header.passes != 1 ||
            header.interleaved || file.size() != 16 + 64 * 1024 * 1024)
            qFatal("Expected bench.scene RCF1 dump");
        cells.resize(side * side);
        gain = exposure;
        auto raw = file.readAll();
        int received = 0;
        for (qsizetype i = 0; i < raw.size(); i += 16) {
            uint32_t a[4];
            memcpy(a, raw.constData() + i, 16);
            if (!a[0])
                continue;
            int x = int(a[0] & 1023) - 512, y = int((a[0] >> 10) & 1023) - 512,
                z = int((a[0] >> 20) & 1023) - 512;
            if (x < -100 || x >= 100 || z < -100 || z >= 100)
                continue;
            if (std::abs((y + .5f) * header.cell - bench.surface((z + .5f) * header.cell)) > .011f)
                continue;
            cells[(z + 100) * side + x + 100] += V(a[1], a[2], a[3]) / 16777216.f;
            ++received;
        }
        if (!received)
            qFatal("Empty bench photon field");
        printf("%d populated top-surface cells\n", received);
    }
    V light(V p, V eye, V ray) const {
        if (cells.empty())
            return {};
        V q = bench.local(p);
        // Correct the fitted depth along the sightline. Both the actual splat
        // and its projection must be supported by the same board.
        float top = bench.surface(q.z()), height = q.y() - top;
        if (std::abs(height) > .18f || eye.y() <= top)
            return {};
        if (ray.y() >= -1e-5f)
            return {};
        q = eye + ray * ((top - eye.y()) / ray.y());
        if (bench.surface(q.z()) != top)
            return {};
        float u = 100 + 50 * q.x(), v = 100 + 50 * q.z();
        if (!(u >= 0 && v >= 0 && u < side && v < side))
            return {};
        V sum;
        // Same normalized tangent-plane footprint as sampleCausticMap.
        for (int j = std::max(0, int(v) - 1); j <= std::min(side - 1, int(v) + 1); j++)
            for (int i = std::max(0, int(u) - 1); i <= std::min(side - 1, int(u) + 1); i++) {
                float dx = u - i - .5f, dz = v - j - .5f;
                float w = std::max(0.f, 1 - (dx * dx + dz * dz) / 2.25f);
                sum += cells[j * side + i] * (w * w);
            }
        if (sum.isNull())
            return {};
        int tx = qRound((1.66f - q.x() * bench.scale) / .002f),
            tz = qRound((.25f + q.z() * bench.scale) / .002f);
        if (!bench.coverage.valid(tx, tz))
            return {};
        float covered = 1 - qGray(bench.coverage.pixel(tx, tz)) / 255.f;
        return sum * (covered * gain * std::exp(-height * height / .018f) * 3 / (3.141593f * .03f * .03f));
    }
};

struct Camera {
    int width, height;
    float fx, fy, nearPlane = .2f;
    V position, right, down, forward;
    Camera(const Bench &b, int w) : width(w), height(w * 3 / 4) {
        position = b.world(b.eye);
        forward = (b.world(b.aim) - position).normalized();
        right = V::crossProduct(forward, b.up).normalized();
        down = V::crossProduct(forward, right);
        fx = fy = height * b.focal / 24;
    }
    Camera(const Bench &b, int w, int face)
        : width(w), height(w), fx(w * .5f), fy(w * .5f), nearPlane(.032f) {
        // Cube order and signs match probeRadiance() in the camera shader.
        position = b.world({0, -1.36f, 0});
        V x = b.right, y = b.up, z = b.front;
        V directions[] = {x, -x, y, -y, z, -z};
        V horizontal[] = {-z, z, x, x, x, -x};
        V vertical[] = {-y, -y, z, -z, -y, -y};
        forward = directions[face];
        right = horizontal[face];
        down = vertical[face];
    }
    Camera(QString path, int id, int w) : width(w) {
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly))
            qFatal("Cannot open cameras.json");
        auto cam = QJsonDocument::fromJson(f.readAll()).array().at(id).toObject();
        float scale = float(width) / cam["width"].toInt();
        fx = scale * cam["fx"].toDouble();
        fy = scale * cam["fy"].toDouble();
        if (!(fx > 0 && fy > 0 && std::isfinite(fx + fy)))
            qFatal("Invalid camera index or intrinsics");
        height = qRound(cam["height"].toInt() * scale);
        for (int i = 0; i < 3; ++i) {
            position[i] = cam["position"].toArray().at(i).toDouble();
            auto r = cam["rotation"].toArray().at(i).toArray();
            right[i] = r.at(0).toDouble();
            down[i] = r.at(1).toDouble();
            forward[i] = r.at(2).toDouble();
        }
    }
};

struct Footprint {
    float x, y, z, xx, xy, yy, opacity;
    V rgb, dc, center, du, dv;
    bool receive;
    int left, right, top, bottom;
};

static bool project(const Camera &c, const Gaussian &g, const Receiver &receiver, Footprint &s) {
    V p(g.pos[0], g.pos[1], g.pos[2]), d = p - c.position;
    s.z = dot(c.forward, d);
    if (!(s.z > c.nearPlane))
        return false;
    float a = dot(c.right, d) / s.z, b = dot(c.down, d) / s.z;
    s.x = c.width * .5f + a * c.fx;
    s.y = c.height * .5f + b * c.fy;
    if (!(std::abs(s.x - c.width * .5f) < .8f * c.width && std::abs(s.y - c.height * .5f) < .8f * c.height))
        return false;
    s.opacity = 1 / (1 + std::exp(-g.opacity));
    if (s.opacity < 1 / 255.f)
        return false;
    // Project the rotated covariance using the perspective Jacobian.
    const auto &q = g.rotation;
    auto inverse = QQuaternion(q[0], q[1], q[2], q[3]).normalized().conjugated();
    V scale(std::exp(g.scale[0]), std::exp(g.scale[1]), std::exp(g.scale[2]));
    V dx = inverse.rotatedVector(c.right - a * c.forward) * scale * (c.fx / s.z);
    V dy = inverse.rotatedVector(c.down - b * c.forward) * scale * (c.fy / s.z);
    float xx = dot(dx, dx) + .3f, yy = dot(dy, dy) + .3f, xy = dot(dx, dy);
    float det = xx * yy - xy * xy;
    if (!(det > 0 && std::isfinite(det)))
        return false;
    s.xx = -.5f * yy / det;
    s.xy = xy / det;
    s.yy = -.5f * xx / det;
    float rx = 3.4f * std::sqrt(xx), ry = 3.4f * std::sqrt(yy);
    s.left = int(std::max(0.f, s.x - rx));
    s.right = int(std::min(float(c.width), s.x + rx + 1));
    s.top = int(std::max(0.f, s.y - ry));
    s.bottom = int(std::min(float(c.height), s.y + ry + 1));
    if (s.left >= s.right || s.top >= s.bottom)
        return false;
    s.rgb = color(g, d.normalized());
    s.receive = !receiver.cells.empty() && std::abs(receiver.bench.local(p).y() + 2) < .5f;
    if (s.receive) {
        // Conditional world-space mean given a pixel displacement d:
        // center + Sigma J^T (J Sigma J^T + .3 I)^-1 d.
        auto rotation = inverse.conjugated();
        s.center = p;
        s.du = rotation.rotatedVector(scale * ((yy * dx - xy * dy) / det));
        s.dv = rotation.rotatedVector(scale * ((xx * dy - xy * dx) / det));
        for (int i = 0; i < 3; i++)
            s.dc[i] = std::clamp(.5f + .282095f * g.dc[i], 0.f, 1.f);
    }
    return true;
}

int main(int argc, char **argv) {
    if (argc != 5 && argc != 7 && argc != 8)
        qFatal("Usage: bicycle DIRECTORY bench|wide|CAMERA_INDEX|face0..5 WIDTH OUTPUT.png [bench.rcf GAIN "
               "[stones.png]]");
    QString folder = argv[1];
    int width = QString(argv[3]).toInt();
    if (width < 64 || width > 4096)
        qFatal("Expected width 64 to 4096");
    bool wide = QString(argv[2]) == "wide";
    Bench bench(folder, wide);
    bool close = wide || QString(argv[2]) == "bench";
    QString view = argv[2];
    bool ok;
    int index = view.startsWith("face") ? view.mid(4).toInt(&ok) : view.toInt(&ok);
    if (!close && (!ok || index < 0 || (view.startsWith("face") && index >= 6)))
        qFatal("Invalid camera");
    Camera camera = view.startsWith("face") ? Camera(bench, width, index)
                    : close                 ? Camera(bench, width)
                                            : Camera(folder + "/cameras.json", index, width);
    V localEye = bench.local(camera.position);
    auto localDirection = [&](V d) { return V(dot(d, bench.right), dot(d, bench.up), dot(d, bench.front)); };
    V axis = localDirection(camera.forward), stepX = localDirection(camera.right) / camera.fx,
      stepY = localDirection(camera.down) / camera.fy;
    QImage layer;
    if (argc == 8) {
        layer = QImage(argv[7]).convertToFormat(QImage::Format_RGB32);
        if (!close || layer.size() != QSize(width, camera.height))
            qFatal("Layer requires matching bench pose and resolution");
    }
    Receiver receiver{bench, {}};
    if (argc >= 7)
        receiver.read(argv[5], QString(argv[6]).toFloat());
    QFile file("scenes/assets/bicycle.ply");
    if (!file.open(QIODevice::ReadOnly))
        qFatal("Cannot open PLY");
    size_t count = readHeader(file);
    std::vector<Footprint> splats;
    std::vector<Gaussian> chunk(65536);
    std::vector<Footprint> projected(chunk.size());
    std::vector<char> visible(chunk.size());
    for (size_t offset = 0; offset < count; offset += chunk.size()) {
        int n = int(std::min(count - offset, chunk.size()));
        qint64 bytes = n * sizeof(Gaussian);
        if (file.read(reinterpret_cast<char *>(chunk.data()), bytes) != bytes)
            qFatal("Truncated PLY");
#pragma omp parallel for
        for (int i = 0; i < n; i++)
            visible[i] = project(camera, chunk[i], receiver, projected[i]);
        for (int i = 0; i < n; i++)
            if (visible[i])
                splats.push_back(projected[i]);
    }
    std::sort(splats.begin(), splats.end(), [](const auto &a, const auto &b) { return a.z < b.z; });
    constexpr int tile = 32;
    int cols = (width + tile - 1) / tile, rows = (camera.height + tile - 1) / tile;
    std::vector<std::vector<int>> bins(cols * rows);
    for (int i = 0; i < int(splats.size()); ++i) {
        auto &s = splats[i];
        for (int y = s.top / tile; y <= (s.bottom - 1) / tile; y++)
            for (int x = s.left / tile; x <= (s.right - 1) / tile; x++)
                bins[y * cols + x].push_back(i);
    }
    QImage image(width, camera.height, QImage::Format_RGB32);
    auto pixels = reinterpret_cast<QRgb *>(image.bits());
#pragma omp parallel for schedule(dynamic)
    for (int id = 0; id < int(bins.size()); ++id) {
        V rgb[tile * tile];
        float transmission[tile * tile];
        std::fill_n(transmission, tile * tile, 1.f);
        int x0 = (id % cols) * tile, y0 = (id / cols) * tile;
        for (int index : bins[id]) {
            auto &s = splats[index];
            for (int y = std::max(y0, s.top); y < std::min(y0 + tile, s.bottom); y++)
                for (int x = std::max(x0, s.left); x < std::min(x0 + tile, s.right); x++) {
                    int k = (y - y0) * tile + x - x0;
                    if (transmission[k] < .0001f)
                        continue;
                    float dx = x + .5f - s.x, dy = y + .5f - s.y;
                    float alpha = std::min(
                        .99f, s.opacity * std::exp(s.xx * dx * dx + s.xy * dx * dy + s.yy * dy * dy));
                    if (alpha < 1 / 255.f)
                        continue;
                    V c = s.rgb;
                    if (s.receive) {
                        V ray =
                            axis + stepX * (x + .5f - width * .5f) + stepY * (y + .5f - camera.height * .5f);
                        V flux = receiver.light(s.center + dx * s.du + dy * s.dv, localEye, ray);
                        // DC is a reflectance hint. Leave unlit SH colors untouched.
                        if (!flux.isNull())
                            for (int i = 0; i < 3; i++)
                                c[i] = std::pow(std::pow(c[i], 2.2f) + flux[i] * s.dc[i], 1 / 2.2f);
                    }
                    rgb[k] += c * (alpha * transmission[k]);
                    transmission[k] *= 1 - alpha;
                }
        }
        for (int y = y0; y < std::min(camera.height, y0 + tile); y++)
            for (int x = x0; x < std::min(width, x0 + tile); x++) {
                auto v = rgb[(y - y0) * tile + x - x0] * 255;
                pixels[y * width + x] = qRgb(qBound(0, qRound(v.x()), 255), qBound(0, qRound(v.y()), 255),
                                             qBound(0, qRound(v.z()), 255));
            }
    }
    printf("%zu splats, %zu visible, %d x %d\n", count, splats.size(), width, camera.height);
    if (!layer.isNull()) {
        QRgb background = layer.pixel(0, 0);
        auto src = reinterpret_cast<const QRgb *>(layer.constBits());
        for (int k = 0; k < width * camera.height; k++)
            if (src[k] != background)
                pixels[k] = src[k];
    }
    return image.save(argv[4]) ? 0 : 1;
}
