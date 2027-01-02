#include "region_cache.h"
#include "../../parametric/land/scatter.h"
#include <QCryptographicHash>
#include <QDataStream>
#include <QJsonArray>
#include <QJsonDocument>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <set>
#include <thread>

namespace {
constexpr size_t limits[] = {64,256};
// Each cell of the 8x8 sample grid spans eight ground intervals.
constexpr int stride=parametric::Planet::cells+1;
constexpr int sampleCentre(int i) { return (4+8*(i/8))*stride+4+8*(i%8); }
constexpr int sampleSteps[]{-1,1,-stride,stride}; // -X, +X, -Z, +Z
QJsonArray address(const parametric::Planet::Tile& t) { return {t.face,int(t.x),int(t.z)}; }
}

// Keep only measurements for accepted records. The provider owns the
// labels and units. A secondary can name a parent outside this region.
void RegionCache::Entry::Facts::decode(const QJsonObject& data,const Page& page) {
    revision=data["revision"].toString();
    labels=data["labels"].toArray();
    measurements=data["measurements"].toArray();
    if (data["version"].toInt()!=1 || revision.isEmpty() || labels.size()>256 || measurements.size()>4)
        throw std::runtime_error("Invalid surface metadata");
    const auto bytes=QByteArray::fromBase64(data["rows"].toString().toLatin1(),QByteArray::AbortOnBase64DecodingErrors);
    QDataStream wire(bytes);
    wire.setByteOrder(QDataStream::LittleEndian);
    wire.setFloatingPointPrecision(QDataStream::SinglePrecision);
    std::vector<int> accepted(page.items.size(),-1);
    for (size_t i=0;i<page.resolved.size();++i) accepted[page.resolved[i].sourceIndex]=int(i);
    records.resize(page.resolved.size());
    names.append(char(0));
    auto save=[&](const std::string& name) {
        const auto offset=uint32_t(names.size());
        names.append(name.data(),qsizetype(name.size()));
        names.append(char(0));
        return offset;
    };
    std::vector<uint32_t> offsets(page.items.size());
    auto idFor=[&](size_t i) {
        if (!offsets[i]) offsets[i]=save(page.items[i].id);
        return offsets[i];
    };
    for (size_t i=0;i<page.items.size();++i) {
        Record row{};
        quint16 parent;
        wire >> row.label >> parent;
        if (row.label>=labels.size() || !labels[row.label].isObject())
            throw std::runtime_error("Missing surface label");
        if (parent==65534) {
            quint8 length;
            wire >> length;
            std::string id(length,' ');
            if (!length || length>128 || wire.readRawData(id.data(),length)!=length)
                throw std::runtime_error("Invalid external parent");
            if (accepted[i]>=0) row.parent=save(id);
        } else if (parent!=65535) {
            if (parent>=page.items.size()) throw std::runtime_error("Missing surface parent");
            if (accepted[i]>=0) row.parent=idFor(parent);
        }
        for (int n=0;n<measurements.size();++n) {
            wire >> row.values[n];
            if (!std::isfinite(row.values[n])) throw std::runtime_error("Invalid surface measurement");
        }
        if (accepted[i]<0) continue;
        row.id=idFor(i);
        records[accepted[i]]=row;
    }
    if (!wire.atEnd() || wire.status()!=QDataStream::Ok) throw std::runtime_error("Invalid surface facts");
}

size_t RegionCache::Entry::Facts::nearest(const Page& page,const std::array<double,2>& at) const {
    size_t best=0;
    double least=std::numeric_limits<double>::infinity();
    for (size_t i=0;i<records.size();++i) {
        const auto& p=page.resolved[i];
        const double x=p.x-at[0], z=p.z-at[1], d=x*x+z*z;
        if (d<least) best=i,least=d;
    }
    return best;
}

QJsonObject RegionCache::Entry::Facts::describe(const Page& page,size_t best) const {
    const auto& r=records[best];
    const auto& p=page.resolved[best];
    auto properties=labels[r.label].toObject();
    for (int i=0;i<measurements.size();++i) properties[measurements[i].toString()]=r.values[i];
    QJsonObject out{{"id",QString::fromUtf8(names.constData()+r.id)},{"revision",revision},
                    {"nominalXZ",QJsonArray{p.x,p.z}},{"groundM",p.height},{"turnDeg",p.turn},
                    {"properties",properties}};
    if (r.parent) out["parentId"]=QString::fromUtf8(names.constData()+r.parent);
    return out;
}

RegionCache::RegionCache(const QString& resource) {
    auditDetail=qEnvironmentVariableIntValue("RAY_SURFACE_SELECTION")==2;
    bool valid=false;
    const int cap=qEnvironmentVariableIntValue("RAY_SURFACE_SECONDARY_LIMIT",&valid);
    if (valid && cap>=0 && cap<Page::secondaryCapacity) secondaryLimit=cap;
    const auto count=std::clamp(std::thread::hardware_concurrency()/4,1u,4u);
    for (unsigned i=0;i<count;++i) workers.emplace_back(std::make_unique<RegionWorker>(resource));
}

QJsonArray RegionCache::samplesFor(const Planet& planet,const Tile& t,const Planet::Ground* current) {
    const Key key{t.face,t.x,t.z,t.level};
    if (!t.level) {
        std::lock_guard guard(lock);
        if (auto it=measurements.find(key);it!=measurements.end()) {
            it->second.second=++stamp;
            return it->second.first;
        }
    }
    Planet::Ground adjacent;
    if (!current) adjacent=planet.ground(t,true);
    const auto& ground=current ? *current : adjacent;
    const auto samples=ground.surfaceSamples();
    const auto sea=planet.seaLevel();
    QJsonArray cells;
    for (int i=0;i<64;++i) {
        const int centre=sampleCentre(i);
        const auto& p=ground.point[centre];
        const double a=ground.origin[0]+p[0], b=ground.origin[1]+p[1], c=ground.origin[2]+p[2];
        const double r=std::hypot(a,b,c);
        int wet=ground.height[centre]<=sea;
        for (int step : sampleSteps) wet += ground.height[centre+4*step]<=sea;
        cells.append(QJsonArray{a/r,b/r,c/r,samples[i].height,sea,samples[i].grade,wet/5.});
    }
    if (t.level) return cells; // distant samples belong only to the rendered page
    std::lock_guard guard(lock);
    measurements[key]={cells,++stamp};
    if (measurements.size()>128)
        measurements.erase(std::min_element(measurements.begin(),measurements.end(),
            [](const auto& a,const auto& b){return a.second.second<b.second.second;}));
    return cells;
}

QByteArray RegionCache::readItems(const QJsonObject& reply,Page& page) {
    const auto models=reply["models"].toArray();
    if (models.size()>256) throw std::runtime_error("Oversize model list");
    for (const auto value : models) {
        const auto pair=value.toArray();
        if (pair.size()!=2 || pair[0].toString().size()>64)
            throw std::runtime_error("Invalid model reference");
    }
    const auto bytes=QByteArray::fromBase64(reply["records"].toString().toLatin1(),QByteArray::AbortOnBase64DecodingErrors);
    QDataStream wire(bytes);
    wire.setByteOrder(QDataStream::LittleEndian);
    wire.setFloatingPointPrecision(QDataStream::SinglePrecision);
    quint32 count=0;
    wire >> count;
    if (count>32768) throw std::runtime_error("Oversize surface reply");
    page.items.reserve(count);
    for (unsigned i=0;i<count;++i) {
        quint8 length,index,secondary;
        float x,z,scale,turn;
        wire >> length;
        if (!length || length>128) throw std::runtime_error("Invalid placement ID");
        std::string id(length,' ');
        if (wire.readRawData(id.data(),length)!=length) throw std::runtime_error("Missing placement ID");
        wire >> index >> secondary >> x >> z >> scale >> turn;
        if (wire.status()!=QDataStream::Ok || index>=models.size() || secondary>1)
            throw std::runtime_error("Invalid placement");
        const auto model=models[index].toArray();
        if (model.size()!=2) throw std::runtime_error("Invalid model reference");
        page.items.push_back({std::move(id),model[0].toString().toStdString(),model[1].toInt(-1),x,z,scale,turn,bool(secondary)});
    }
    if (wire.status()!=QDataStream::Ok || !wire.atEnd())
        throw std::runtime_error("Invalid surface record framing");
    return bytes;
}

void RegionCache::readLayer(const QJsonObject& reply,const Planet& planet,Page& page) {
    if (!reply.contains("coverV1")) return;
    const auto layer=reply["coverV1"].toObject();
    const auto name=layer["name"].toString().toStdString();
    const auto variant=layer["variant"].toInt(-1);
    const auto& models=planet.scatter()->palette();
    const auto it=std::find_if(models.begin(),models.end(),[&](const auto& m) {
        return m.name==name && m.variant==variant;
    });
    const auto bytes=QByteArray::fromBase64(layer["density"].toString().toLatin1(),QByteArray::AbortOnBase64DecodingErrors);
    const auto h=layer["heightM"].toDouble(), area=layer["areaRatio"].toDouble();
    if (name.empty() || variant<0 || it==models.end() || !it->small() || bytes.size()!=64 ||
        !(h>0 && h<=parametric::ScatterPatch::maxHeightM && area>0 && area<=16))
        throw std::runtime_error("Invalid surface cover layer");
    auto& field=page.layer.emplace();
    field.model=uint32_t(it-models.begin());
    field.heightM=float(h);
    field.areaRatio=float(area);
    std::copy(bytes.begin(),bytes.end(),field.density.begin());
}

RegionCache::Survey RegionCache::survey(const Planet& planet,const Planet::Ground& ground,
                                        std::optional<Page::CoverLayer>& layer) {
    layer.reset();
    const auto& t=ground.tile;
    if (t.level<2 || t.level>9 || ground.high<=planet.seaLevel()) return {};
    try {
        QJsonObject request{{"home",address(t)},{"radiusM",planet.referenceRadius()},
            {"cells",samplesFor(planet,t,&ground)},{"surveyLevel",t.level},{"woodyOnly",true},{"coverV1",true}};
        if (!planet.heightRevision().empty()) request["heightSource"]=QString::fromStdString(planet.heightRevision());
        const auto reply=workers[(t.x+3*t.z)%workers.size()]->request(request);
        if (reply["home"].toArray()!=address(t) || reply["surveyLevel"].toInt()!=t.level)
            throw std::runtime_error("Unavailable or mismatched canopy survey");
        Page page;
        readItems(reply,page);
        Survey result;
        const auto& models=planet.scatter()->palette();
        for (const auto& item:page.items) {
            const auto it=std::find_if(models.begin(),models.end(),[&](const auto& m) {
                return m.name==item.model && m.variant==item.variant;
            });
            if (it==models.end() || it->small() || item.secondary ||
                !(item.x>=0 && item.x<128 && item.z>=0 && item.z<128 &&
                  item.scale>=.01 && item.scale<=2 && item.scale*it->height<=parametric::ScatterPatch::maxHeightM))
                throw std::runtime_error("Invalid canopy sample");
            result[int(item.z/16)*8+int(item.x/16)].push_back(
                {uint32_t(it-models.begin()),0,item.x,item.z,float(item.scale),0,0});
        }
        readLayer(reply,planet,page);
        layer=page.layer;
        std::lock_guard guard(lock);
        ++surveyed;
        return result;
    } catch (const std::exception& e) {
        std::lock_guard guard(lock);
        if (!paused) {
            ++surveyFailures;
            error=QString::fromUtf8(e.what()).left(200);
        }
        return {};
    }
}

void RegionCache::resolve(const Planet& planet,const Tile& t,bool coarse,RegionWorker& worker,Entry& entry) {
    const auto ground=planet.scatter()->frozenStream ? planet.surface(t,true) : planet.ground(t,true);
    QJsonObject request{{"home",address(t)},{"radiusM",planet.referenceRadius()},
                        {"cells",samplesFor(planet,t,&ground)},{"woodyOnly",coarse}};
    if (!planet.heightRevision().empty()) request["heightSource"]=QString::fromStdString(planet.heightRevision());
    if (!t.level && !planet.scatter()->frozenStream) {
        QJsonArray relief,profile;
        for (int i=0;i<64;++i) {
            const int centre=sampleCentre(i);
            QJsonArray edges,interior;
            for (int step : sampleSteps) {
                for (int j=1;j<4;++j) {
                    const auto height=ground.height[centre+j*step];
                    if (!std::isfinite(height)) throw std::runtime_error("Invalid ground profile");
                    interior.append(height);
                }
                edges.append(ground.height[centre+4*step]);
            }
            relief.append(edges);
            profile.append(interior);
        }
        request["reliefM"]=relief;
        request["profileM"]=profile;
    }
    // Both representations of an exact page need the same neighbours.
    // The sparse survey above samples nonadjacent cells separately.
    if (!t.level && !planet.scatter()->bareStream) {
        QJsonArray halo;
        for (int j=-1;j<=8;++j) for (int i=-1;i<=8;++i) {
            if (i>=0 && i<8 && j>=0 && j<8) continue;
            int sample;
            const auto owner=t.sampleOwner(i,j,sample);
            halo.append(samplesFor(planet,owner,nullptr).at(sample));
        }
        request["halo"]=halo;
    }
    if (!coarse) request["facts"]=true;
    else request["coverV1"]=true;
    if (!entry.bounds.isEmpty()) request["detail"]=entry.bounds;
    auto reply=worker.request(request);
    if (reply.isEmpty()) {
        // One retry on a different lane for a lost process or transport
        // timeout. Provider errors and invalid records are never retried.
        {
            std::lock_guard guard(lock);
            if (paused) return;
            ++retries;
        }
        reply=workers[(t.x+3*t.z+1)%workers.size()]->request(request);
        if (reply.isEmpty()) throw std::runtime_error("Surface worker unavailable");
    }
    if (reply.contains("error")) throw std::runtime_error(reply["error"].toString().toStdString());
    if (reply["home"].toArray()!=address(t)) throw std::runtime_error("Missing or mismatched surface reply");
    if (!entry.bounds.isEmpty()) {
        if (!reply["detail"].isObject()) throw std::runtime_error("Missing surface refinement");
        entry.detail=reply["detail"].toObject();
    }
    const auto grid=QByteArray::fromBase64(reply["rg8"].toString().toLatin1(),QByteArray::AbortOnBase64DecodingErrors);
    auto page=std::make_shared<Page>();
    if (grid.size()!=qsizetype(page->rg8.size())) throw std::runtime_error("Invalid surface grid");
    std::copy(grid.begin(),grid.end(),page->rg8.begin());
    const auto bytes=readItems(reply,*page);
    if (coarse) readLayer(reply,planet,*page);
    const auto models=reply["models"].toArray();
    const auto count=page->items.size();
    std::array<int,4> focus{};
    if (!entry.bounds.isEmpty())
        for (int i=0;i<4;++i) focus[i]=entry.bounds.at(i).toInt();
    // Solid pages have no habitat refinement rectangle. Their ordinary
    // full records still support source-index replay when requested.
    const bool audit=auditDetail && !coarse && (planet.scatter()->bareStream || !entry.bounds.isEmpty());
    std::string decisions;
    if (!planet.prepareSurfaceRegion(*page,ground,focus,secondaryLimit,audit ? &decisions : nullptr))
        throw std::runtime_error("Invalid surface records");
    if (audit) {
        // Replay this request against the same resource. Check the bytes before
        // joining by source index. No second copy of the IDs stays resident.
        entry.audit=QJsonObject{{"request",request},{"models",models},{"secondaryLimit",secondaryLimit},
            {"recordsSha256",QString::fromLatin1(QCryptographicHash::hash(bytes,QCryptographicHash::Sha256).toHex())},
            {"decisions",QString::fromStdString(decisions)}};
    }
    if (reply.contains("facts")) entry.facts.decode(reply["facts"].toObject(),*page);
    entry.supplied=int(count);
    entry.omitted=reply["omitted"].toInt();
    entry.limited=reply["limited"].toInt();
    for (const auto& item:page->items) entry.secondary+=item.secondary;
    // Equal worker records can yield different selections as the window moves.
    const auto bounds=entry.bounds.isEmpty() ? QByteArray{} : QJsonDocument(entry.bounds).toJson(QJsonDocument::Compact);
    const auto cap=secondaryLimit==Page::secondaryCapacity || coarse ? QByteArray{} :
                   QByteArray("/secondary/")+QByteArray::number(secondaryLimit);
    page->digest=QCryptographicHash::hash(grid+QJsonDocument(models).toJson(QJsonDocument::Compact)+bytes+bounds+cap,
                                         QCryptographicHash::Sha256).toHex().toStdString();
    // Only the compact, supported subset is needed by tile builders.
    std::vector<Page::Item>().swap(page->items);
    entry.page=std::move(page);
}

std::shared_ptr<const RegionCache::Page> RegionCache::region(const Planet& planet,const Tile& tile,bool fetch,bool coarse) {
    const Key key{tile.face,tile.x,tile.z,coarse};
    std::unique_lock guard(lock);
    if (auto found=cache.find(key);found!=cache.end()) {
        auto e=found->second;
        if (e->loading && !fetch) return {};
        if (e->loading) published.wait(guard,[&]{return !e->loading;});
        e->stamp=++stamp;
        return e->page;
    }
    if (!fetch || paused) return {};
    auto entry=std::make_shared<Entry>();
    cache.emplace(key,entry);
    auto& worker=*workers[(tile.x+3*tile.z)%workers.size()];
    ++pending;
    guard.unlock();
    QString failure;
    try {
        resolve(planet,tile,coarse,worker,*entry);
    } catch (const std::exception& e) {
        failure=QString::fromUtf8(e.what()).left(200);
    }
    guard.lock();
    --pending;
    entry->loading=false;
    if (!entry->page) {
        if (!paused) {
            ++failures;
            error=failure;
        }
        cache.erase(key);
    } else {
        entry->stamp=++stamp;
        entry->generation=++generated;
        auto oldest=cache.end();
        size_t held=0;
        for (auto i=cache.begin();i!=cache.end();++i) {
            if (i->first[3]!=coarse || i->second->loading) continue;
            ++held;
            // Prefetch and lower-priority ground jobs can finish after
            // landing. Never let those completions evict the landing area.
            const Tile home{int(i->first[0]),0,i->first[1],i->first[2]};
            if (std::find(landing.begin(),landing.end(),home)!=landing.end()) continue;
            if (oldest==cache.end() || i->second->stamp<oldest->second->stamp) oldest=i;
        }
        if (held>limits[coarse]) {
            cache.erase(oldest);
            ++evicted;
        }
    }
    guard.unlock();
    published.notify_all();
    return entry->page;
}

void RegionCache::cancel() {
    { std::lock_guard guard(lock); paused=true; }
    for (auto& w:workers) w->cancel();
}

void RegionCache::resume() {
    for (auto& w:workers) w->resume();
    std::lock_guard guard(lock);
    paused=false;
}

bool RegionCache::focus(const Tile& tile,const Planet::Vec& eye,int span) {
    std::lock_guard guard(lock);
    // One sample per page of the 8x8 lattice and its halo. The existing
    // owner mapping folds diagonals across face edges too. A cube vertex
    // repeats the centre instead of inventing a fourth page.
    size_t index=0;
    for (int j : {-1,0,8}) for (int i : {-1,0,8}) {
        int sample;
        landing[index++]=tile.sampleOwner(i,j,sample);
    }
    // Keep the original page live while its refinement travels through
    // the worker. Each face uses its own east/south axes across seams.
    const auto previous=std::move(targets);
    targets.clear();
    if (span) for (const auto& home : landing) {
        const auto at=Planet::within(eye,home);
        const auto start=[span](double p){return 4*int(std::round(p/4))-span/2;};
        const int x=start(at[0]), z=start(at[1]);
        if (x>=128 || z>=128 || x+span<=0 || z+span<=0) continue;
        targets[{home.face,home.x,home.z,0}]={std::max(x,0),std::max(z,0),
                                             std::min(x+span,128),std::min(z+span,128)};
    }
    // A moved window must not leave a thinned page behind. Retain just
    // one original per active owner, even after many shifts on that page.
    for (const auto& [key,box] : previous) {
        if (targets.count(key)) continue;
        const auto it=cache.find(key);
        if (it==cache.end()) continue;
        auto& current=it->second;
        if (current->base) {
            auto base=current->base;
            base->stamp=current->stamp;
            current=std::move(base);
        }
        current->attempted={};
    }
    return cache.count({tile.face,tile.x,tile.z,0}) != 0;
}

std::optional<RegionCache::Tile> RegionCache::nextDetail() const {
    std::lock_guard guard(lock);
    if (!paused) for (const auto& [key,box] : targets) {
        const auto it=cache.find(key);
        if (it!=cache.end() && !it->second->loading && it->second->bounds!=box && it->second->attempted!=box)
            return Tile{int(key[0]),0,key[1],key[2]};
    }
    return {};
}

void RegionCache::refine(const Planet& planet,const Tile& tile) {
    const Key key{tile.face,tile.x,tile.z,0};
    std::unique_lock guard(lock);
    const auto target=targets.find(key);
    auto current=cache.find(key);
    if (paused || target==targets.end() || current==cache.end() || current->second->loading) return;
    auto old=current->second;
    if (old->bounds==target->second || old->attempted==target->second) return;
    auto entry=std::make_shared<Entry>();
    entry->bounds=target->second;
    auto& worker=*workers[(tile.x+3*tile.z)%workers.size()];
    ++refining;
    guard.unlock();
    QString failure;
    try {
        resolve(planet,tile,false,worker,*entry);
    } catch (const std::exception& e) {
        failure=QString::fromUtf8(e.what()).left(200);
    }
    guard.lock();
    --refining;
    current=cache.find(key);
    const auto wanted=targets.find(key);
    if (paused || current==cache.end() || current->second!=old ||
        wanted==targets.end() || wanted->second!=entry->bounds) return;
    if (!entry->page) {
        old->attempted=entry->bounds;
        ++failures;
        error=failure;
        return;
    }
    entry->loading=false;
    entry->stamp=++stamp;
    entry->generation=++generated;
    entry->base=old->base ? old->base : old;
    current->second=std::move(entry);
}

// Only explicit inspections search the resident L0 pages. Called with the
// status lock held so home and neighbours describe one cache snapshot.
QJsonObject RegionCache::nearby(const Tile& tile,const std::array<double,2>& at) const {
    constexpr double radius=16;
    constexpr int maxGroups=16;
    const double size=tile.size();
    struct Hit {
        const Entry* entry;
        Tile home;
        size_t index;
        double squared;
        const char* id() const {
            return entry->facts.names.constData()+entry->facts.records[index].id;
        }
        bool operator<(const Hit& other) const {
            if (squared!=other.squared) return squared<other.squared;
            return std::strcmp(id(),other.id())<0;
        }
    };
    std::vector<Hit> hits;
    int required=0,searched=0;
    // A 16 m disc can touch at most one corner of a 128 m L0 page.
    // Only a corner at the ends of both face axes is a cube vertex.
    const auto gap=[&](int64_t i,double pos) {
        return i==0 ? pos : i==tile.count()-1 ? size-pos : size;
    };
    const double vx=gap(tile.x,at[0]), vz=gap(tile.z,at[1]);
    const bool vertex=vx*vx+vz*vz<=radius*radius;
    for (int dz=-1;dz<=1;++dz) for (int dx=-1;dx<=1;++dx) {
        // Observer in the adjacent square, before rotating to its own chart.
        double x=at[0]-dx*size, z=at[1]-dz*size;
        const double u=x-std::clamp(x,0.,size), v=z-std::clamp(z,0.,size);
        if (u*u+v*v>radius*radius) continue;
        Tile home{tile.face,0,tile.x+dx,tile.z+dz};
        const bool offX=home.x<0 || home.x>=tile.count(), offZ=home.z<0 || home.z>=tile.count();
        // Three squares meet here. There is no fourth owner.
        if (offX && offZ) continue;
        ++required;
        if (offX || offZ) {
            const Tile edge{tile.face,0,offX ? tile.x : home.x,offZ ? tile.z : home.z};
            const int side=offX ? (dx<0 ? 0 : 1) : (dz<0 ? 2 : 3);
            home=edge.neighbor(side);
            // Rotate the unfolded square until its entry edge points back
            // at the original face. Sides are -x,+x,-z,+z.
            constexpr int quarterTurn[]{2,3,1,0};
            int back=side^1;
            for (int turn=0;turn<3 && !(home.neighbor(back)==edge);++turn) {
                const double oldX=x;
                x=size-z;
                z=oldX;
                back=quarterTurn[back];
            }
            if (!(home.neighbor(back)==edge)) continue;
        }
        const auto it=cache.find({home.face,home.x,home.z,0});
        if (it==cache.end() || it->second->loading) continue;
        const auto& e=*it->second;
        if (e.facts.records.size()!=e.page->resolved.size()) continue;
        ++searched;
        // The other face can also be reached through the third square.
        // In its rotated chart, unfold the observer into the diagonally
        // opposite quadrant about the shared corner. Its two distances
        // from the axes exchange places. Count each centre only once.
        const bool alternate=vertex && (offX || offZ);
        const double cx=x<size/2 ? 0 : size, cz=z<size/2 ? 0 : size;
        const double ax=cx+std::copysign(std::abs(z-cz),cx-size/2);
        const double az=cz+std::copysign(std::abs(x-cx),cz-size/2);
        // Numeric label indices are local to a single reply. Find one
        // winner per index before comparing labels between pages.
        std::array<Hit,256> best{};
        for (size_t i=0;i<e.facts.records.size();++i) {
            const auto& p=e.page->resolved[i];
            const double a=p.x-x, b=p.z-z;
            double squared=a*a+b*b;
            if (alternate) {
                const double s=p.x-ax, t=p.z-az;
                squared=std::min(squared,s*s+t*t);
            }
            if (squared>radius*radius) continue;
            const Hit hit{&e,home,i,squared};
            auto& prior=best[e.facts.records[i].label];
            if (!prior.entry || hit<prior) prior=hit;
        }
        for (const auto& hit:best) if (hit.entry) hits.push_back(hit);
    }
    std::stable_sort(hits.begin(),hits.end());
    std::set<std::pair<QString,QByteArray>> seen;
    QJsonArray groups;
    for (const auto& hit:hits) {
        const auto& facts=hit.entry->facts;
        const auto label=facts.labels[facts.records[hit.index].label].toObject();
        if (!seen.emplace(facts.revision,QJsonDocument(label).toJson(QJsonDocument::Compact)).second) continue;
        if (groups.size()>=maxGroups) continue;
        auto record=facts.describe(*hit.entry->page,hit.index);
        record["home"]=address(hit.home);
        record["distanceNominalM"]=std::sqrt(hit.squared);
        groups.append(record);
    }
    const int omitted=int(seen.size())-int(groups.size());
    QJsonObject out{{"nominalXZ",QJsonArray{at[0],at[1]}},{"radiusNominalM",radius},
                    {"required",required},{"searched",searched},{"groups",groups},{"groupsOmitted",omitted},
                    {"complete",searched==required && !omitted}};
    if (vertex) out["cubeVertex"]=true;
    if (!groups.isEmpty()) out["nearest"]=groups.first();
    return out;
}

QJsonObject RegionCache::status(const Tile& tile,const std::array<double,2>& at,bool solid,bool inspect,const Selection* selection) const {
    std::lock_guard guard(lock);
    QJsonObject out{{"home",address(tile)},{"generated",qint64(generated)},{"released",qint64(evicted)},
                    {"resident",int(cache.size()-pending)},{"pending",qint64(pending+refining)},{"retries",qint64(retries)},{"failures",qint64(failures)}};
    out["canopySurveys"]=qint64(surveyed);
    out["canopyFailures"]=qint64(surveyFailures);
    if (!error.isEmpty()) out["error"]=error;
    if (inspect) out["nearby"]=nearby(tile,at);
    const auto it=cache.find({tile.face,tile.x,tile.z,0});
    if (it!=cache.end() && !it->second->loading) {
        const auto& e=*it->second;
        out["generation"]=qint64(e.generation);
        out["digest"]=QString::fromStdString(e.page->digest);
        out["firstId"]=QString::fromStdString(e.page->firstId);
        if (!e.facts.records.empty()) {
            const size_t best=e.facts.nearest(*e.page,at);
            const auto nearest=e.facts.describe(*e.page,best);
            out["nearest"]=nearest;
            // Preserve provider-defined classes even when the nearest
            // contact belongs to another layer of a mixed surface.
            std::array<int,256> counts{};
            for (const auto& record:e.facts.records) ++counts[record.label];
            QJsonArray groups;
            for (int i=0;i<e.facts.labels.size();++i)
                if (counts[i]) groups.append(QJsonObject{{"properties",e.facts.labels[i].toObject()},
                                                         {"accepted",counts[i]}});
            out["groups"]=groups;
            // L0 emits accepted placements in order, with possible exclusions.
            // Never join by index across a changed or filtered input page.
            if (selection && selection->home==tile && selection->digest==e.page->digest &&
                selection->rows.size()==e.facts.records.size()) {
                struct Totals { int rays=0, meshes=0, splats=0; };
                std::array<Totals,256> totals{};
                for (size_t i=0;i<selection->rows.size();++i) {
                    const auto& row=selection->rows[i];
                    auto& sum=totals[e.facts.records[i].label];
                    sum.rays+=row.rayTree;
                    sum.meshes+=row.mesh;
                    sum.splats+=row.level>=0;
                }
                QJsonArray selected;
                for (int i=0;i<e.facts.labels.size();++i)
                    if (counts[i]) selected.append(QJsonObject{{"properties",e.facts.labels[i].toObject()},
                        {"accepted",counts[i]},{"rayTree",totals[i].rays},{"meshes",totals[i].meshes},{"splats",totals[i].splats}});
                const auto& row=selection->rows[best];
                QJsonObject detail{{"id",nearest["id"]},{"rayTree",row.rayTree},
                                   {"representation",row.level>=0 ? "splats" : row.mesh ? "mesh" : "none"}};
                if (row.level>=0) detail["level"]=row.level;
                if (row.radius>0) {
                    detail["centerPx"]=QJsonArray{row.x,row.y};
                    detail["radiusPx"]=row.radius;
                }
                out["selection"]=QJsonObject{{"frame",qint64(selection->frame)},{"home",address(tile)},
                                             {"groups",selected},{"nearest",detail}};
            }
        }
        if (!e.bounds.isEmpty()) {
            out["detailBounds"]=e.bounds;
            out["detail"]=e.detail;
        }
        if (secondaryLimit!=Page::secondaryCapacity) out["secondaryLimit"]=secondaryLimit;
        if (inspect && !e.audit.isEmpty()) {
            auto audit=e.audit;
            if (selection && selection->home==tile && selection->digest==e.page->digest &&
                selection->rows.size()==e.page->resolved.size()) {
                QByteArray draw(e.supplied,'-');
                for (size_t i=0;i<selection->rows.size();++i) {
                    const auto& row=selection->rows[i];
                    const char kind=row.level>=0 ? (row.mesh ? 'b' : 's') : (row.mesh ? 'm' : 'n');
                    draw[e.page->resolved[i].sourceIndex]=row.rayTree ? char(kind-'a'+'A') : kind;
                }
                audit["draw"]=QString::fromLatin1(draw);
                audit["frame"]=qint64(selection->frame);
            }
            out["audit"]=audit;
        }
        out["secondarySupplied"]=e.secondary;
        out["secondaryAccepted"]=e.page->secondaryAccepted;
        out["limited"]=e.limited;
        const int index=2*(8*std::clamp(int(at[1]/16),0,7)+std::clamp(int(at[0]/16),0,7));
        const double red=e.page->rg8[index]/255.;
        const int green=e.page->rg8[index+1];
        if (solid) out["fines"]=QJsonObject{{"share",red},{"diameterM",green*.0001}};
        else out["surfaceMix"]=QJsonObject{{"fines",red},{"mat",green/255.}};
        out["supplied"]=e.supplied;
        out["omitted"]=e.omitted;
        out["accepted"]=int(e.page->resolved.size());
    }
    return out;
}
