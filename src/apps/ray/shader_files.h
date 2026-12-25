#pragma once
#include <QCoreApplication>
#include <QFileInfo>

// The compiled shaders lie beside the program. One that only links Ray's
// library may lack them there and gets those of the build.
inline QString shaderFile(const QString& name) {
    static const QString folder = [] {
        const auto beside = QCoreApplication::applicationDirPath() + "/shaders/";
        return QFileInfo::exists(beside + "ray.spv") ? beside : QStringLiteral(RAY_SHADER_DIR "/");
    }();
    return folder + name;
}
