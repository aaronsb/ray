#pragma once
#include "../../parametric/land/planet.h"
#include "region_worker.h"
#include <condition_variable>
#include <QJsonArray>
#include <mutex>
#include <map>

// One cache per immutable scene resource. A change of host or generation
// revision creates another source, so late jobs cannot enter a new scene.
class RegionCache final : public parametric::Planet::SurfaceSource {
    using Planet = parametric::Planet;
    using Page = Planet::SurfaceRegion;
    using Tile = Planet::Tile;
    using Key = std::array<int64_t,4>; // face, x, z, coarse
    struct Entry {
        std::shared_ptr<const Page> page;
        std::shared_ptr<Entry> base; // only while this page intersects the focus
        uint64_t stamp=0, generation=0;
        struct Facts {
            struct Record { uint32_t id, parent; uint8_t label; std::array<float,4> values{}; };
            QString revision;
            QJsonArray labels, measurements;
            QByteArray names;
            std::vector<Record> records;
            void decode(const QJsonObject&,const Page&);
            QJsonObject describe(const Page&,size_t) const;
            size_t nearest(const Page&,const std::array<double,2>&) const;
        } facts;
        int secondary=0,limited=0;
        int supplied=0,omitted=0;
        QJsonArray bounds, attempted;
        QJsonObject detail, audit;
        bool loading=true;
    };
    std::vector<std::unique_ptr<RegionWorker>> workers;
    mutable std::mutex lock;
    std::condition_variable published;
    std::map<Key,std::shared_ptr<Entry>> cache;
    uint64_t stamp=0, generated=0, evicted=0, failures=0, pending=0, refining=0;
    QString error;
    uint64_t surveyed = 0, surveyFailures = 0;
    bool paused=false;
    int secondaryLimit=Page::secondaryCapacity;
    bool auditDetail=false;
    uint64_t retries=0;
    std::array<Tile,9> landing{};
    std::map<Key,QJsonArray> targets;
    // Ground measurements only. No placements or trees in this cache.
    std::map<Key,std::pair<QJsonArray,uint64_t>> measurements;
    QJsonObject nearby(const Tile&,const std::array<double,2>&) const;
    static void readLayer(const QJsonObject&, const Planet&, Page&);
    static QByteArray readItems(const QJsonObject&,Page&);
    QJsonArray samplesFor(const Planet&,const Tile&,const Planet::Ground*);
    void resolve(const Planet&, const Tile&, bool, RegionWorker&, Entry&);
public:
    // One row per accepted L0 placement, in page order. The CPU only
    // knows what it submitted. Occlusion and pixel coverage come later.
    struct Selection {
        struct Row {
            bool rayTree=false, mesh=false;
            int level=-1;
            float x=0, y=0, radius=0;
        };
        Tile home{};
        uint32_t frame=0;
        std::string digest;
        std::vector<Row> rows;
    };
    explicit RegionCache(const QString& resource);
    std::shared_ptr<const Page> region(const Planet&,const Tile&,bool fetch,bool coarse) override;
    // 64 sampled plots, regardless of area. These are distributions
    // for one render page, separate from authoritative L0 placements.
    using Survey = std::array<std::vector<Page::Placement>,64>;
    Survey survey(const Planet&,const Planet::Ground&, std::optional<Page::CoverLayer>&);
    void cancel();
    void resume();
    bool focus(const Tile&, const Planet::Vec& eye={}, int span=0);
    std::optional<Tile> nextDetail() const;
    void refine(const Planet&,const Tile&);
    QJsonObject status(const Tile&,const std::array<double,2>&,bool solid,bool inspect=false,const Selection* selection=nullptr) const;
};
