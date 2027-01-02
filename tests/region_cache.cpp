#include "../src/apps/ray/region_cache.h"
#include <QCoreApplication>
#include <QDataStream>
#include <QFile>
#include <QJsonDocument>
#include <cstdio>
#include <cmath>

using namespace parametric;
using Tile=Planet::Tile;
#define CHECK(expr) do { if (!(expr)) return std::fprintf(stderr,"Failed at line %d: %s\n",__LINE__,#expr), 1; } while (0)

namespace {
// A real worker round trip with two arbitrary labels. Their numeric indices
// change at the edge. No worker knows the observer position.
QJsonObject reply(QJsonObject request) {
    const auto home=request["home"].toArray();
    const int face=home[0].toInt(), x=home[1].toInt(), z=home[2].toInt();
    struct Row { QByteArray id; int label; float x,z; };
    QJsonArray labels{QJsonObject{{"kind","A"}},QJsonObject{{"kind","B"}}};
    std::vector<Row> items;
    if (face==0 && x==10 && z==10) items={{"west",0,123,64},{"other",1,119,64}};
    if (face==0 && x==11 && z==10) {
        labels={labels.at(1),labels.at(0)};
        items={{"east",0,1,64},{"far",1,13,64}};
    }
    if (face==0 && x==11 && z==11) items={{"diagonal",1,1,1}};
    if (face==0 && x==9 && z==10) items={{"unidentified",0,127,64}};
    if (face==2) items={{"folded",0,127,89}};
    const auto last=Tile{face,0,0,0}.count()-1;
    if ((x==0 || x==last) && (z==0 || z==last)) {
        // Every corner page has a distinct label at the same offset.
        labels={QJsonObject{{"face",face}}};
        items={{"corner-"+QByteArray::number(face),0,x==0 ? 4.f : 124.f,z==0 ? 4.f : 124.f}};
        if (face==0 && x==0 && z==0) {
            labels.append(QJsonObject{{"kind","race"}});
            items.push_back({"local",1,8,16.5f});
        }
        if (face==4 && x==last && z==0) {
            labels.append(QJsonObject{{"kind","race"}});
            items.push_back({"around",1,117,1});
        }
    }
    if (face==0 && x==12) {
        labels={};
        for (int i=0;i<17;++i) {
            labels.append(QJsonObject{{"index",i}});
            items.push_back({"candidate-"+QByteArray::number(i),i,64.f+i,64});
        }
    }
    if (request.contains("detail")) items.push_back({"detail",0,64,1});
    QByteArray data,rows;
    QDataStream wire(&data,QIODevice::WriteOnly), facts(&rows,QIODevice::WriteOnly);
    for (auto* stream:{&wire,&facts}) {
        stream->setByteOrder(QDataStream::LittleEndian);
        stream->setFloatingPointPrecision(QDataStream::SinglePrecision);
    }
    wire<<quint32(items.size());
    for (const auto& item:items) {
        wire<<quint8(item.id.size());
        wire.writeRawData(item.id.constData(),item.id.size());
        wire<<quint8(0)<<quint8(0)<<item.x<<item.z<<.8f<<11.f;
        facts<<quint8(item.label)<<quint16(65535)<<3.5f;
    }
    QJsonObject result{{"home",home},{"models",QJsonArray{QJsonArray{"aspen",1}}},
                       {"rg8",QString::fromLatin1(QByteArray(128,0).toBase64())},
                       {"records",QString::fromLatin1(data.toBase64())}};
    if (request["coverV1"].toBool() && face==0 && z==10 && (x==11 || x==18)) {
        if (!request["woodyOnly"].toBool()) return {};
        QByteArray density(x==11 ? 64 : 63,0);
        density[0]=char(255);
        density[17]=char(95);
        result["coverV1"]=QJsonObject{{"name","grass"},{"variant",1},{"heightM",1.25},
            {"areaRatio",1.125},{"density",QString::fromLatin1(density.toBase64())}};
    }
    if (request["facts"].toBool() && x!=9)
        result["facts"]=QJsonObject{{"version",1},{"revision","test/1"},{"labels",labels},
                                    {"measurements",QJsonArray{"lengthM"}},{"rows",QString::fromLatin1(rows.toBase64())}};
    if (request.contains("detail")) result["detail"]=QJsonObject{{"supplied",1}};
    return result;
}

int serve(bool frozen) {
    QFile in,out;
    CHECK(in.open(stdin,QIODevice::ReadOnly) && out.open(stdout,QIODevice::WriteOnly));
    for (;;) {
        const auto line=in.readLine();
        if (line.isEmpty()) return 0;
        const auto request=QJsonDocument::fromJson(line).object();
        if (QCoreApplication::arguments().last()=="border") {
            const auto halo=request["halo"].toArray();
            CHECK(halo.size()==36);
            const auto h=request["home"].toArray();
            const Tile seam{h[0].toInt(),0,h[1].toInt(),h[2].toInt()};
            int index;
            const auto owner=seam.face==0 ? seam.sampleOwner(2,-1,index) : seam.sampleOwner(8,2,index);
            CHECK(owner.face!=seam.face);
            const auto ground=planetOf(PlanetSpec{}).ground(owner,true);
            CHECK(halo[seam.face==0 ? 3 : 15][3]==ground.surfaceSamples()[index].height);
            CHECK(request["facts"].toBool()!=request["woodyOnly"].toBool());
        } else CHECK(!request.contains("halo"));
        // The east page is fetched coarse first, then detailed from cached cells.
        if (frozen) {
            CHECK(request["radiusM"]==4444066);
            const auto cells=request["cells"].toArray();
            CHECK(cells.size()==64);
            for (const auto cell : cells) CHECK(cell[3]==0 && cell[4]==0);
            CHECK(!request.contains("reliefM") && !request.contains("profileM"));
        } else if (request["home"]==QJsonArray{0,11,10}) {
            const auto cells=request["cells"].toArray(), relief=request["reliefM"].toArray();
            const auto profile=request["profileM"].toArray();
            CHECK(cells.size()==64 && relief.size()==64 && profile.size()==64);
            const auto ground=planetOf(PlanetSpec{}).ground({0,0,11,10},true);
            for (int i=0;i<64;++i) {
                const double x=8+16*(i%8), z=8+16*(i/8);
                CHECK(cells[i].toArray().size()==7 && cells[i][3]==ground.heightAt(x,z));
                const QJsonArray edges{ground.heightAt(x-8,z),ground.heightAt(x+8,z),
                                       ground.heightAt(x,z-8),ground.heightAt(x,z+8)};
                CHECK(relief[i]==edges);
                const auto row=profile[i].toArray();
                CHECK(row.size()==12);
                for (int j=0;j<3;++j) {
                    const double d=2*(j+1);
                    CHECK(row[j]==ground.heightAt(x-d,z) && row[j+3]==ground.heightAt(x+d,z));
                    CHECK(row[j+6]==ground.heightAt(x,z-d) && row[j+9]==ground.heightAt(x,z+d));
                }
            }
        }
        out.write(QJsonDocument(reply(request)).toJson(QJsonDocument::Compact)+'\n');
        out.flush();
    }
}
}

int main(int argc,char** argv) {
    QCoreApplication app(argc,argv);
    if (argc>1) return serve(app.arguments().last()=="frozen");
    qputenv("SPLATIVERSE_REGION_WORKER",app.applicationFilePath().toUtf8());
    auto patch=std::make_shared<ScatterPatch>();
    patch->stream="fixture";
    patch->bareStream=true;
    PlanetSpec spec;
    spec.scatter=patch;
    const auto planet=planetOf(spec);
    qputenv("RAY_SURFACE_SELECTION","2");
    RegionCache cache("fixture");
    qunsetenv("RAY_SURFACE_SELECTION");
    const Tile west{0,0,10,10},east=west.neighbor(1);
    const auto inspect=[&](Tile home,double x,double z) {
        return cache.status(home,{x,z},true,true)["nearby"].toObject();
    };
    const auto fetch=[&](Tile home,bool coarse=false) { return cache.region(planet,home,true,coarse); };
    auto missing=inspect(west,127,64);
    CHECK(missing["complete"]==false && missing["searched"]==0 && !missing.contains("nearest"));
    CHECK(fetch(west) && fetch(east,true));
    CHECK(cache.status(west,{127,64},false,true).contains("audit"));
    CHECK(!cache.status(east,{127,64},false,true).contains("audit"));
    {
        CHECK(!fetch(west)->layer);
        const auto page=fetch(east,true);
        CHECK(page->layer);
        const auto& layer=*page->layer;
        const auto& model=patch->palette().at(layer.model);
        CHECK(model.name=="grass" && model.variant==1);
        CHECK(layer.heightM==1.25f && layer.areaRatio==1.125f);
        CHECK(layer.density[0]==255 && layer.density[17]==95 && layer.density[63]==0);
        RegionCache invalid("fixture");
        CHECK(!invalid.region(planet,Tile{0,0,18,10},true,true));
    }
    const auto before=cache.status(west,{127,64},true);
    CHECK(!before.contains("nearby") && before["nearest"]["id"]=="west");
    CHECK(!before.contains("selection"));
    {
        const auto page=fetch(west);
        CHECK(page->resolved.size()==2 && !page->digest.empty());
        RegionCache::Selection picked{west,31,page->digest,{}};
        for (const auto& root : page->resolved) {
            if (root.x==123) picked.rows.push_back({false,false,2,301,220,5});
            else picked.rows.push_back({true,true});
        }
        auto selected=[&](double x) { return cache.status(west,{x,64},true,false,&picked)["selection"].toObject(); };
        const auto view=selected(127);
        CHECK(view["home"]==before["home"] && view["frame"]==31);
        CHECK(view["nearest"]["id"]=="west" && view["nearest"]["representation"]=="splats");
        CHECK(view["nearest"]["level"]==2 && view["nearest"]["rayTree"]==false);
        CHECK((view["nearest"]["centerPx"]==QJsonArray{301,220} && view["nearest"]["radiusPx"]==5));
        CHECK(view["groups"][0]["properties"]["kind"]=="A" && view["groups"][0]["splats"]==1);
        CHECK(view["groups"][1]["meshes"]==1 && view["groups"][1]["rayTree"]==1);
        CHECK(selected(119).value("nearest")["representation"]=="mesh");
        for (auto& row : picked.rows) row={true,false};
        const auto shadowOnly=selected(119).value("nearest");
        CHECK(shadowOnly["representation"]=="none" && shadowOnly["rayTree"]==true);
        picked.home=east;
        CHECK(selected(127).isEmpty());
        picked.home=west;
        picked.digest="changed";
        CHECK(selected(127).isEmpty());
        picked.digest=page->digest;
        picked.rows.pop_back();
        CHECK(selected(127).isEmpty());
    }
    const auto partial=inspect(west,127,64);
    CHECK(partial["required"]==2 && partial["searched"]==1 && partial["complete"]==false);
    CHECK(partial["nearest"]["id"]=="west" && partial["nearest"]["distanceNominalM"]==4);
    CHECK(fetch(east));
    const auto complete=cache.status(west,{127,64},true,true);
    CHECK(complete["nearest"]==before["nearest"] && complete["groups"]==before["groups"]);
    const auto nearby=complete["nearby"].toObject();
    CHECK(nearby["complete"]==true && nearby["searched"]==2 && nearby["radiusNominalM"]==16);
    CHECK(nearby["groups"].toArray().size()==2 && nearby["groups"][1]["id"]=="west");
    const auto first=nearby["nearest"].toObject();
    CHECK(first==nearby["groups"][0] && first["id"]=="east" && first["revision"]=="test/1");
    CHECK(first["properties"]["kind"]=="B" && first["properties"]["lengthM"]==3.5);
    CHECK((first["home"]==QJsonArray{0,11,10} && first["nominalXZ"]==QJsonArray{1,64}));
    CHECK(first["distanceNominalM"]==2 && inspect(west,126,64)["nearest"].toObject()["id"]=="east");
    CHECK(inspect(east,0,64)["nearest"].toObject()["id"]=="east");
    const auto empty=inspect(west,64,64);
    CHECK(empty["complete"]==true && empty["groups"].toArray().isEmpty() && !empty.contains("nearest"));
    CHECK(fetch(west.neighbor(0)));
    const auto unknown=inspect(west,1,64);
    CHECK(unknown["complete"]==false && unknown["searched"]==1 && !unknown.contains("nearest"));
    CHECK(fetch(east.neighbor(3)) && fetch(west.neighbor(3)));
    const auto corner=inspect(west,127,127);
    CHECK(corner["complete"]==true && corner["searched"]==4 && corner["nearest"]["id"]=="diagonal");
    CHECK(inspect(west,115,115)["required"]==3);
    CHECK(fetch(east.neighbor(1)));
    const auto limited=inspect(east.neighbor(1),64,64);
    CHECK(limited["complete"]==false && limited["groups"].toArray().size()==16 && limited["groupsOmitted"]==1);
    // Face +x meets +y at z=0, with reversed tangential coordinate.
    const Tile seam{0,0,10,0};
    CHECK(fetch(seam) && fetch(seam.neighbor(2)));
    const auto folded=inspect(seam,39,1);
    CHECK(folded["complete"]==true && folded["nearest"]["id"]=="folded" && folded["nearest"]["distanceNominalM"]==2);
    const auto vertex=inspect({0,0,0,0},1,1);
    CHECK(vertex["complete"]==false && vertex["cubeVertex"]==true && vertex["required"]==3);

    // A direct unfolding puts "around" at 19 m, outside the disc.
    // Through face 2 it is 15 m away, closer than "local" at 15.5.
    const Tile origin{0,0,0,0};
    CHECK(fetch(origin) && fetch(origin.neighbor(0)));
    const auto two=inspect(origin,8,1);
    CHECK(two["searched"]==2 && two["complete"]==false);
    CHECK(two["groups"][2]["id"]=="around" && two["groups"][2]["distanceNominalM"]==15);
    CHECK(fetch(origin.neighbor(2)));
    const auto three=inspect(origin,8,1);
    CHECK(three["complete"]==true && three["searched"]==3 && three["cubeVertex"]==true);
    CHECK(three["groups"][3]["id"]=="around" && three["groups"][3]["distanceNominalM"]==15);
    CHECK(inspect(origin,16,0)["cubeVertex"]==true && !inspect(origin,16,1).contains("cubeVertex"));
    // All eight vertices, each viewed from every incident chart.
    const auto last=origin.count()-1;
    for (int face=0;face<6;++face) for (int i:{0,1}) for (int j:{0,1}) {
        const Tile home{face,0,i*last,j*last};
        CHECK(fetch(home) && fetch(home.neighbor(i)) && fetch(home.neighbor(j+2)));
        const auto result=inspect(home,i*128,j*128);
        CHECK(result["complete"]==true && result["cubeVertex"]==true && result["required"]==3);
        for (int n=0;n<3;++n) {
            const auto hit=result["groups"][n].toObject();
            CHECK(hit["distanceNominalM"].toDouble()==std::sqrt(32.));
            if (n) CHECK(result["groups"][n-1]["id"].toString()<hit["id"].toString());
        }
    }

    // Walk from +x onto +y. Late jobs must not displace the old home or
    // the diagonal page across the seam while either is still in reach.
    const auto across=seam.neighbor(2);
    const auto along=seam.neighbor(1);
    CHECK(cache.focus(seam) && fetch(along) && fetch(along.neighbor(2)));
    CHECK(cache.focus(across));
    const auto joint=inspect(across,127,1);
    CHECK(joint["complete"]==true && joint["searched"]==4);
    const auto generation=cache.status(seam,{39,1},true)["generation"].toInteger();
    for (int i=0;i<70;++i) CHECK(fetch({0,0,100+i,20}));
    CHECK(inspect(across,127,1)==joint);
    const auto retained=cache.status(seam,{39,1},true);
    CHECK(retained["generation"].toInteger()==generation && retained["released"].toInteger()>0);

    // Once far away, the same pages are eligible for eviction again.
    CHECK(cache.focus({0,0,169,20}));
    for (int i=0;i<70;++i) CHECK(fetch({0,0,200+i,20}));
    CHECK(!cache.region(planet,seam,false,false) && !cache.region(planet,across,false,false));
    CHECK(inspect(across,127,1)["searched"]==0);

    auto border=std::make_shared<ScatterPatch>(*patch);
    border->bareStream=false;
    spec.scatter=border;
    const auto rooted=planetOf(spec);
    qputenv("RAY_SURFACE_SELECTION","2");
    RegionCache borderCache("border");
    qunsetenv("RAY_SURFACE_SELECTION");
    CHECK(borderCache.region(rooted,seam,true,true) && borderCache.region(rooted,seam,true,false));

    // The visible page survives the worker exchange. On a rotated seam
    // both owners refine, with a half window on their respective axes.
    auto eye=seam.origin();
    eye[1]=eye[0];
    CHECK(borderCache.region(rooted,across,true,false));
    const auto old=borderCache.region(rooted,seam,false,false);
    CHECK(borderCache.focus(seam,eye,16));
    for (int i=0;i<2;++i) {
        const auto target=borderCache.nextDetail();
        CHECK(target && (*target==seam || *target==across));
        borderCache.refine(rooted,*target);
    }
    CHECK(!borderCache.nextDetail());
    const auto newer=borderCache.region(rooted,seam,false,false);
    CHECK(old && newer && old->digest!=newer->digest);
    const auto window=borderCache.status(seam,{64,1},false)["detailBounds"].toArray();
    const auto other=borderCache.status(across,{127,64},false)["detailBounds"].toArray();
    CHECK(window.size()==4 && window[1]==0 && window[3]==8 && window[2].toInt()-window[0].toInt()==16);
    CHECK(other.size()==4 && other[0]==120 && other[2]==128 && other[3].toInt()-other[1].toInt()==16);
    {
        RegionCache::Selection picked{seam,42,newer->digest,{}};
        for (const auto& root:newer->resolved) picked.rows.push_back({true,root.z==1});
        CHECK(!borderCache.status(seam,{64,1},false,false,&picked).contains("audit"));
        auto audit=[&] {return borderCache.status(seam,{64,1},false,true,&picked)["audit"].toObject();};
        const auto a=audit();
        CHECK(a["request"]["detail"]==window && a["request"]["halo"].toArray().size()==36);
        CHECK(a["frame"]==42 && a["draw"].toString().contains('M') && a["decisions"].toString().contains('A'));
        CHECK(a["recordsSha256"].toString().size()==64 && !a["models"].toArray().isEmpty());
        for (auto& row:picked.rows) row.level=0;
        CHECK(audit()["draw"].toString().contains('B'));
        picked.digest=old->digest;
        CHECK(!audit().contains("draw") && !audit().contains("frame"));
        picked.digest=newer->digest;
        picked.rows.pop_back();
        CHECK(!audit().contains("draw"));
    }
    CHECK(borderCache.focus(seam,eye,16) && !borderCache.nextDetail());
    CHECK(borderCache.focus(seam,seam.origin(),16) && borderCache.nextDetail());
    borderCache.refine(rooted,seam);
    CHECK(!borderCache.nextDetail());

    CHECK(borderCache.region(rooted,seam,false,false)->digest!=newer->digest);
    CHECK(!borderCache.status(across,{127,64},false).contains("detailBounds"));
    CHECK(!borderCache.status(across,{127,64},false,true).contains("audit"));
    borderCache.focus(west);
    CHECK(borderCache.region(rooted,seam,false,false)==old);
    for (int i=0;i<70;++i) CHECK(borderCache.region(rooted,{0,0,100+i,0},true,false));
    CHECK(!borderCache.region(rooted,seam,false,false) && !borderCache.region(rooted,across,false,false));
    CHECK(!borderCache.focus(seam,eye,16));
    CHECK(borderCache.region(rooted,seam,true,false)->digest==old->digest);
    CHECK(borderCache.region(rooted,across,true,false));
    borderCache.refine(rooted,across);
    borderCache.refine(rooted,seam);
    const auto replay=borderCache.region(rooted,seam,false,false);
    CHECK(replay && replay!=newer && replay->digest==newer->digest && replay->firstId==newer->firstId);
    CHECK(borderCache.status(seam,{64,1},false)["detailBounds"].toArray()==window);
    CHECK(borderCache.status(across,{127,64},false)["detailBounds"].toArray()==other);
    CHECK(!borderCache.nextDetail());

    auto frozen=std::make_shared<ScatterPatch>(*patch);
    frozen->frozenStream=true;
    spec.scatter=frozen;
    spec.sea=1;
    spec.ice=Planet::Small{.7f,.8f,.9f};
    spec.bare=Planet::Small{.3f,.2f,.1f};
    spec.radiusM=4444066;
    const auto ice=planetOf(spec);
    RegionCache iceCache("frozen");
    CHECK(iceCache.region(ice,east,true,true) && iceCache.region(ice,east,true,false));
    return 0;
}
