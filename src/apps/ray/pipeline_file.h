#pragma once
#include <QByteArray>
#include <QSet>
#include <QString>
#include <array>
#include <cstdint>

// What the driver has made of Ray's shaders, kept in a file from start to
// start. It only fits the card, the driver and the shaders it was made with.
// Those are in its name and in its head, with a checksum, since drivers may
// crash on data that is damaged. What does not fit counts as not there.
class PipelineFile {
  public:
    struct Key {
        uint32_t vendor = 0, device = 0, driver = 0;
        std::array<uint8_t, 16> cache{}; // pipelineCacheUUID
        QByteArray shaders;              // see shaderSum()
        QByteArray sum() const;
    };
    struct Content {
        QByteArray data;     // for vkCreatePipelineCache
        QSet<QString> names; // of the pipelines in it, see pipelines::Pipeline
        QByteArray sum;      // changes with every write
    };

    explicit PipelineFile(const Key& key, const QString& folder = defaultFolder());
    Content read() const;
    // `join` gets what another Ray has written since `seen`, and returns both
    // together. Returns what the next call has to pass as `seen`.
    template <class Join> QByteArray write(Content now, const QByteArray& seen, Join join) const {
        const Hold hold(folder);
        if (!hold.acquired) return {};
        const auto there = read();
        if (there.sum == seen || there.data.isEmpty()) return put(now);
        now.data = join(there.data);
        if (now.data.isEmpty() || now.data.size() > roomForOld) return {};
        now.names.unite(there.names);
        return put(now);
    }
    QString path() const { return file; }

    static QString defaultFolder(); // $XDG_CACHE_HOME/ray
    static QByteArray shaderSum(const QString& folder);
    static constexpr qint64 roomForOld = qint64(256) << 20; // for files of other keys, the newest first

  private:
    struct Hold { // one Ray writes at a time
        explicit Hold(const QString& folder);
        ~Hold();
        bool acquired;
        void* lock;
    };
    QByteArray put(const Content& now) const;
    void tidy() const;
    QString folder, file;
    QByteArray key;
};
