#pragma once

// Rigid transform for scene objects: position, uniform scale, and a unit
// quaternion for orientation.
//
// Scene files author rotation as XYZ Euler degrees, which stays the human
// interface. In-engine edits compose axis-angle deltas onto the quaternion,
// which has no gimbal lock and composes without drift. The GPU receives the
// resulting affine matrices, so shaders never see either representation.

#include <cmath>
#include <cstdint>

namespace parametric {

struct Quat {
    float x = 0, y = 0, z = 0, w = 1;

    static Quat identity() { return {}; }

    // Rotation of `angle` radians about a (not necessarily unit) axis
    static Quat fromAxisAngle(float ax, float ay, float az, float angle) {
        float len = std::sqrt(ax * ax + ay * ay + az * az);
        if (len < 1e-8f) return identity();
        float s = std::sin(angle * 0.5f) / len;
        return {ax * s, ay * s, az * s, std::cos(angle * 0.5f)};
    }

    // XYZ Euler (radians): rotate about X, then Y, then Z, matching
    // rotateXYZ in transforms.glsl
    static Quat fromEulerXYZ(float rx, float ry, float rz) {
        Quat qx = fromAxisAngle(1, 0, 0, rx);
        Quat qy = fromAxisAngle(0, 1, 0, ry);
        Quat qz = fromAxisAngle(0, 0, 1, rz);
        return qz * qy * qx;
    }

    // Hamilton product: (a * b) applies b first, then a
    Quat operator*(const Quat& b) const {
        const Quat& a = *this;
        return {
            a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
            a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
            a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
            a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z,
        };
    }

    Quat normalized() const {
        float n = std::sqrt(x * x + y * y + z * z + w * w);
        if (n < 1e-8f) return identity();
        return {x / n, y / n, z / n, w / n};
    }

    // Row-major 3x3 rotation matrix
    void toMatrix(float m[9]) const {
        float xx = x * x, yy = y * y, zz = z * z;
        float xy = x * y, xz = x * z, yz = y * z;
        float wx = w * x, wy = w * y, wz = w * z;
        m[0] = 1 - 2 * (yy + zz); m[1] = 2 * (xy - wz);     m[2] = 2 * (xz + wy);
        m[3] = 2 * (xy + wz);     m[4] = 1 - 2 * (xx + zz); m[5] = 2 * (yz - wx);
        m[6] = 2 * (xz - wy);     m[7] = 2 * (yz + wx);     m[8] = 1 - 2 * (xx + yy);
    }
};

struct Transform {
    float px = 0, py = 0, pz = 0;
    float scale = 1.0f;
    Quat rotation;

    // Rotate about an axis given in world space
    void rotateWorld(float ax, float ay, float az, float angle) {
        rotation = (Quat::fromAxisAngle(ax, ay, az, angle) * rotation).normalized();
    }

    // Rotate about an axis given in the object's own frame
    void rotateLocal(float ax, float ay, float az, float angle) {
        rotation = (rotation * Quat::fromAxisAngle(ax, ay, az, angle)).normalized();
    }

    // 3x4 row-major affine matrices for the GPU
    void worldFromLocal(float out[12]) const {
        float r[9];
        rotation.toMatrix(r);
        for (int i = 0; i < 3; i++) {
            out[i * 4 + 0] = r[i * 3 + 0] * scale;
            out[i * 4 + 1] = r[i * 3 + 1] * scale;
            out[i * 4 + 2] = r[i * 3 + 2] * scale;
        }
        out[3] = px; out[7] = py; out[11] = pz;
    }

    void localFromWorld(float out[12]) const {
        float r[9];
        rotation.toMatrix(r);
        float inv = 1.0f / scale;
        for (int i = 0; i < 3; i++) {
            // Transpose of the rotation, divided by the scale
            out[i * 4 + 0] = r[0 * 3 + i] * inv;
            out[i * 4 + 1] = r[1 * 3 + i] * inv;
            out[i * 4 + 2] = r[2 * 3 + i] * inv;
            out[i * 4 + 3] = -(out[i * 4 + 0] * px + out[i * 4 + 1] * py + out[i * 4 + 2] * pz);
        }
    }
};

// GPU record for one mesh instance. Must match MeshInstance in mesh.glsl.
struct alignas(16) GPUMeshInstance {
    float localFromWorld[12];  // 3 rows of 4
    float worldFromLocal[12];
    uint32_t meshId;         // Local mesh asset index
    uint32_t materialId;
    uint32_t flags;       // 1 selected, 2 moves, 4 has Gaussians placed on it
    uint32_t changedPose;
};

} // namespace parametric
