#pragma once
#include <QBuffer>
#include <QCoreApplication>
#include <QDataStream>
#include <QDateTime>
#include <QImage>
#include <QJsonDocument>
#include <QJsonObject>

namespace screenshot {
// PNG eXIf contains a TIFF header directly, without the JPEG APP1 prefix.
// Three sorted ASCII tags in IFD0. Do not encode simulated locations as GPS.
inline QByteArray exif(const QByteArray& description, const QByteArray& software, const QDateTime& when) {
    QByteArray bytes, values;
    QDataStream out(&bytes, QIODevice::WriteOnly);
    out.setByteOrder(QDataStream::LittleEndian);
    out.writeRawData("II", 2);
    out << quint16(42) << quint32(8) << quint16(3);
    const auto tag = [&](quint16 id, const QByteArray& value) {
        out << id << quint16(2) << quint32(value.size()+1) << quint32(8+2+3*12+4+values.size());
        values += value;
        values.append(char(0));
        if (values.size()%2) values.append(char(0));
    };
    tag(0x010e, description);
    tag(0x0131, software);
    tag(0x0132, when.toString("yyyy:MM:dd HH:mm:ss").toLatin1());
    out << quint32(0);
    return bytes + values;
}

inline bool write(QIODevice& file, QImage& image, int quality, const QJsonObject& camera) {
    const auto info = QJsonDocument(camera).toJson(QJsonDocument::Compact);
    const auto software = QByteArray("Ray ") + QCoreApplication::applicationVersion().toLatin1();
    image.setText("Software", QString::fromLatin1(software));
    image.setText("Description", QString::fromUtf8(info));
    QByteArray png;
    QBuffer buffer(&png);
    if (!buffer.open(QIODevice::WriteOnly) || !image.save(&buffer, "PNG", quality)) return false;
    // Qt writes text tags. Add a standard EXIF chunk after the fixed IHDR
    // for photo inspectors, leaving the original IDAT stream intact.
    const auto chunk = QByteArray("eXIf") + exif(info, software, QDateTime::currentDateTime());
    quint32 crc = 0xffffffffu;
    for (const unsigned char byte : chunk) {
        crc ^= byte;
        for (int i = 0; i < 8; ++i) crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320u : 0u);
    }
    constexpr int header = 8 + 12 + 13;
    if (png.size() < header || file.write(png.constData(),header) != header) return false;
    QDataStream out(&file);
    out << quint32(chunk.size()-4);
    out.writeRawData(chunk.constData(),chunk.size());
    out << quint32(~crc);
    return out.status() == QDataStream::Ok &&
           file.write(png.constData()+header, png.size()-header) == png.size()-header;
}
}
