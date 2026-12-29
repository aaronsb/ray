#include "../src/apps/ray/region_cache.h"
#include <QCoreApplication>
#include <QDataStream>
#include <QFile>
#include <QJsonDocument>
#include <cstdio>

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
    if (face==0 && x==12) {
        labels={};
        for (int i=0;i<17;++i) {
            labels.append(QJsonObject{{"index",i}});
            items.push_back({"candidate-"+QByteArray::number(i),i,64.f+i,64});
        }
    }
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
    if (request["facts"].toBool() && x!=9)
        result["facts"]=QJsonObject{{"version",1},{"revision","test/1"},{"labels",labels},
                                    {"measurements",QJsonArray{"lengthM"}},{"rows",QString::fromLatin1(rows.toBase64())}};
    return result;
}

int serve() {
    QFile in,out;
    CHECK(in.open(stdin,QIODevice::ReadOnly) && out.open(stdout,QIODevice::WriteOnly));
    for (;;) {
        const auto line=in.readLine();
        if (line.isEmpty()) return 0;
        const auto request=QJsonDocument::fromJson(line).object();
        out.write(QJsonDocument(reply(request)).toJson(QJsonDocument::Compact)+'\n');
        out.flush();
    }
}
}

int main(int argc,char** argv) {
    QCoreApplication app(argc,argv);
    if (argc>1) return serve();
    qputenv("SPLATIVERSE_REGION_WORKER",app.applicationFilePath().toUtf8());
    auto patch=std::make_shared<ScatterPatch>();
    patch->stream="fixture";
    patch->bareStream=true;
    PlanetSpec spec;
    spec.scatter=patch;
    const auto planet=planetOf(spec);
    RegionCache cache("fixture");
    const Tile west{0,0,10,10},east=west.neighbor(1);
    const auto inspect=[&](Tile home,double x,double z) {
        return cache.status(home,{x,z},true,true)["nearby"].toObject();
    };
    const auto fetch=[&](Tile home,bool coarse=false) { return cache.region(planet,home,true,coarse); };
    auto missing=inspect(west,127,64);
    CHECK(missing["complete"]==false && missing["searched"]==0 && !missing.contains("nearest"));
    CHECK(fetch(west) && fetch(east,true));
    const auto before=cache.status(west,{127,64},true);
    CHECK(!before.contains("nearby") && before["nearest"]["id"]=="west");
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
    return 0;
}
