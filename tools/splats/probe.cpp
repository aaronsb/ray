// Optional fixed cubemap builder for the bicycle example.
// The live renderer uses the Vulkan splat pass and can also supply local probes.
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

struct Registration {
    V origin, right, up, front;
    float scale;
    explicit Registration(const QString &folder) {
        QFile file(folder + "/registration.json");
        if (!file.open(QIODevice::ReadOnly))
            qFatal("Missing registration");
        auto json = QJsonDocument::fromJson(file.readAll()).object();
        auto axes = json["basis"].toArray();
        origin = vector3(json["origin"]);
        right = vector3(axes.at(0));
        up = vector3(axes.at(1));
        front = vector3(axes.at(2));
        scale = json["scale"].toDouble();
    }
};

struct Camera {
    int width, height;
    float fx, fy, nearPlane = .2f;
    V position, right, down, forward;
    Camera(const Registration &b, int w, int face)
        : width(w), height(w), fx(w * .5f), fy(w * .5f), nearPlane(.032f) {
        // Cube order and signs match probeRadiance() in the camera shader.
        position = b.origin + .64f * b.scale * b.up;
        V x = b.right, y = b.up, z = b.front;
        V directions[] = {x, -x, y, -y, z, -z};
        V horizontal[] = {-z, z, x, x, x, -x};
        V vertical[] = {-y, -y, z, -z, -y, -y};
        forward = directions[face];
        right = horizontal[face];
        down = vertical[face];
    }
};

struct Footprint {
    float x, y, z, xx, xy, yy, opacity;
    V rgb;
    int left, right, top, bottom;
};

static bool project(const Camera &c, const Gaussian &g, Footprint &s) {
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
    return true;
}

int main(int argc, char **argv) {
    if (argc != 4)
        qFatal("Usage: probe DIRECTORY FACE OUTPUT.png");
    bool ok = false;
    const int face = QString(argv[2]).toInt(&ok);
    if (!ok || face < 0 || face > 5)
        qFatal("Expected cube face 0 through 5");
    constexpr int width = 256;
    Camera camera(Registration(argv[1]), width, face);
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
            visible[i] = project(camera, chunk[i], projected[i]);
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
                    rgb[k] += s.rgb * (alpha * transmission[k]);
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
    return image.save(argv[3]) ? 0 : 1;
}
