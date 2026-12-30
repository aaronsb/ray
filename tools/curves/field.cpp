// Standalone study input for Ray #134. See field.md for format and assumptions.
#include <life/morphology.h>
#include <life/plantae_growth.h>
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdio>
#include <numbers>
#include <random>
#include <stdexcept>
#include <string_view>

namespace {
using namespace life::plantae;
using V = Vec3;
constexpr V up{0,1,0}, right{1,0,0};
constexpr double tau = 2 * std::numbers::pi;
V operator+(V a, V b) { return {a.x+b.x,a.y+b.y,a.z+b.z}; }
V operator-(V a, V b) { return {a.x-b.x,a.y-b.y,a.z-b.z}; }
V operator*(V a, double s) { return {a.x*s,a.y*s,a.z*s}; }
V mix(V a, V b, double t) { return a+(b-a)*t; }
V cross(V a,V b) { return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x}; }
double length(V a) { return std::sqrt(a.x*a.x+a.y*a.y+a.z*a.z); }
V unit(V a) { return a*(1/length(a)); }
V bearing(double a) { return {std::cos(a),0,std::sin(a)}; }
V perpendicular(V a) { return unit(cross(a,std::abs(a.y)>.91 ? right : up)); }
V radial(V axis, V side, double a) { return side*std::cos(a)+cross(axis,side)*std::sin(a); }
V rgb(unsigned c) { return V{double(c>>16),double((c>>8)&255),double(c&255)}*(1./255); }

std::mt19937 draws(134);
double draw(double a=0, double b=1) { return a+(b-a)*draws()*0x1p-32; }
V offset(double radius) {
    const auto dir = bearing(draw(0,tau));
    return dir*(radius*std::sqrt(draw()));
}

enum Kind { BladeSheet=1, Stalk, Seed, Petal, Leaf, Wood, Litter, Pollen };
using Widths = std::array<double,4>;
std::array<int,9> counts{};
int tufts{}, herbs{}, buds{}, trees{};

void curve(Kind kind, V a,V b,V c,V d, Widths widths, V side,V color,double wind) {
    static_assert(std::endian::native == std::endian::little && sizeof(float)==4);
    side = unit(side);
    const double data[] = {
        a.x,a.y,a.z,widths[0], b.x,b.y,b.z,widths[1],
        c.x,c.y,c.z,widths[2], d.x,d.y,d.z,widths[3],
        side.x,side.y,side.z,double(kind),
        std::min(1.,color.x),std::min(1.,color.y),std::min(1.,color.z),wind
    };
    float out[24];
    std::copy_n(data,24,out);
    if (std::fwrite(out,sizeof out,1,stdout) != 1) throw std::runtime_error("field write failed");
    ++counts[kind];
}

// Single-sheet approximations to solid stems. Give upright stalks an
// across direction in the XZ plane with a substantial X component.
void rod(Kind kind, V a,V d, double r,double tip, V color) {
    const V axis=unit(d-a);
    const V side=std::abs(axis.y)>.91 ? cross(axis,V{0,0,1}) : cross(axis,up);
    curve(kind,a,mix(a,d,1./3),mix(a,d,2./3),d,{r,r,tip,tip},
          side,color,0);
}

void seedHead(V base, V tip, int form, V color) {
    V axis = unit(tip-base), side = perpendicular(axis);
    const double size = length(tip-base);
    if (form == 0) { // club
        curve(Seed,base,mix(base,tip,.3),mix(base,tip,.8),tip,
              {.002,size*.105,size*.087,.0006},side,color,0);
        return;
    }
    rod(Seed,base,tip,.0015,.00045,color);
    const int count = form == 1 ? 9 : 13;
    for (int i=0; i<count; ++i) {
        const double t=double(i)/count;
        const V dir=radial(axis,side,i*2.399963);
        const V p=mix(base,tip,t);
        const double s=size*(1-.61*t);
        const V ray=dir*(s*(form==1 ? .31 : .083));
        const V q=p+axis*(s*(form==1 ? .44 : .31))+ray;
        const auto hue=color*draw(.79,1.16);
        if (form==1) { // open panicle
            rod(Seed,p,q,.0006,.00045,hue);
            rod(Seed,q,q+axis*(s*.135),s*.025,.0004,hue);
        } else { // grain with awn
            rod(Seed,p,q,s*.034,.0009,hue);
            rod(Seed,q,q+axis*(s*.26)+ray*.5,.00044,.00008,hue);
        }
    }
}

// Keep the approach between the eye and the first blade clear. The two
// larger gaps let the observer follow an edge of tall grass from above.
bool opening(V p) {
    return (p.z>-.45 && p.z<1.12 && std::abs(p.x)<.72)
        || std::hypot((p.x+2.35)*.67,p.z+2.1)<.92
        || std::hypot(p.x-2.65,(p.z+4.3)*.72)<1.03;
}

void grass(V centre, int index, bool forest, bool tall) {
    const auto g=life::tuftGeometry("study-"+std::to_string(index%19),true,true);
    const Recipe prairie{.wetness=38,.temp=23,.stature=1.1,.habit=31,.forks=0,
                         .spread=44,.support=17,.blade=18};
    const auto e=express(prairie,{.transmission=forest ? .27 : 1., .waterDelta=draw(-.22,.32)});
    const double scale=e.reach/g.heightM*(forest ? .52 : 1.);
    const auto dir=bearing(draw(0,tau));
    const V green=mix(rgb(0x397147),rgb(0x9da437),1-e.water);
    const V straw=mix(rgb(0xc68b4d),rgb(0xe2c878),draw());
    auto point=[&](size_t i) {
        auto v=g.vertices.at(i);
        return centre+dir*(v[0]*.82)+up*((v[1]+.015)*scale)+cross(dir,up)*(v[2]*.82);
    };
    // Life morphology revision 2 uses separate indexed triangle strips.
    // Each section has two vertices. Adjacent quads share their last pair.
    static_assert(life::morphologyRevision==2);
    for (size_t i=0; i<g.triangles.size();) {
        const auto first=g.triangles[i][0];
        const auto pigment=g.materials[i];
        const auto start=i;
        do { i+=2; } while (i<g.triangles.size() && g.triangles[i][0]==first+i-start);
        const auto steps=(i-start)/2;
        // Taller foliage with the original root positions, colours and gaps.
        // Keep some shorter plants. Compress the upper tail on long shoots.
        const auto height=point(first+steps*2).y;
        const double lift=!tall ? 1. : steps==1 ? 1.55
                          : std::clamp(2.16-.99*(height-.45),1.32,2.45);
        auto raised=[&](size_t j) {
            V p=point(j);
            return p+up*(p.y*(lift-1.));
        };
        auto mid=[&](size_t j){ return mix(raised(first+2*j),raised(first+2*j+1),.5); };
        const V a=mid(0), d=mid(steps);
        if (opening(a) || opening(d)) continue;
        if (steps==1) {
            // The next two strips describe crossed views of this spike.
            const V tip=mix(raised(first+8),raised(first+9),.5);
            if (opening(tip)) continue;
            // The wind model pins each curve independently. Keep connected
            // parts rigid to preserve attachment at every gust phase.
            rod(Stalk,a,d,.0022,.0015,mix(green,straw,.52));
            seedHead(d,tip,index%3,straw);
        } else if (steps==3) {
            V side=point(first+1)-point(first);
            const double r=length(side)*.47;
            const auto tone=pigment==2 ? straw : pigment ? mix(green,rgb(0xb9c656),.43) : green;
            // Interpolate the two internal midrib samples at 1/3 and 2/3.
            const V b=(mid(1)*18-mid(2)*9-a*5+d*2)*(1./6);
            const V c=(mid(2)*18-mid(1)*9-d*5+a*2)*(1./6);
            curve(BladeSheet,a,b,c,d,{r,.98*r,.72*r,.03*r},side,
                  tone*draw(.69,1.1),length(d-a)*.13);
        }
    }
    ++tufts;
}

V above(V v) { v.y=std::max(0.,v.y); return v; }

void flower(V p, const Bud& b, double scale, int kind) {
    constexpr unsigned petals[]={0xe34749,0xffb51b,0xfff1c8,0xa352bf,0xf45b90};
    const V axis=b.direction, side=perpendicular(axis);
    const double r=b.size*scale;
    const V rise=axis*r;
    for (int i=0; i<5+kind; ++i) {
        const V ray=radial(axis,side,b.turn+tau*i/(5+kind));
        const V reach=ray*r;
        curve(Petal,p,above(p+reach*(1./3)+rise*(.19/3)),above(p+reach*(2./3)+rise*(.68/3)),
              above(p+reach+rise*.49),{.04*r,.30*r,.9*r,.04*r},cross(ray,axis),
              rgb(petals[kind])*draw(.86,1.08),.0);
    }
    curve(Pollen,p,p+rise*.15,p+rise*.30,p+rise*.36,
          {.04*r,.39*r,.31*r,.01*r},side,rgb(0xe48c09),0);
    for (int i=0; i<7; ++i) {
        const V ray=radial(axis,side,b.turn+tau*i/7);
        const V q=unit(axis+ray*.27)*r;
        rod(Pollen,p+q*.2,p+q*.57,.019*r,.044*r,rgb(0xffce48));
    }
    ++buds;
}

void herb(V root, unsigned seed, double scale, bool shrub=false) {
    Recipe recipe{.seed=seed,.reproduction=Reproduction::Flowers,.stature=.55,
                  .habit=53,.forks=22,.spread=57,.support=22,.blade=38};
    if (shrub) {
        recipe.reproduction=Reproduction::None;
        recipe.support=68;
        recipe.blade=74;
    }
    const auto plant=grow("plot-"+std::to_string(herbs++),recipe);
    auto at=[&](Attachment site) {
        return root+plant.axes.at(site.parent).points.at(site.node)*scale;
    };
    for (const auto& a:plant.axes) {
        if (a.shed) continue;
        const auto end=a.points.size()-1;
        // Interpolate each node so every birth site remains attached.
        for (size_t i=0; i<end; ++i) {
            auto p=root+a.points[i]*scale, q=root+a.points[i+1]*scale;
            rod(shrub ? Wood : Stalk,p,q,a.radii[i]*scale,a.radii[i+1]*scale,
                rgb(shrub ? 0x77533b : 0x658038));
        }
    }
    for (const auto& b:plant.blades) {
        if (b.shed) continue;
        const V p=at(b.site), d=b.direction*(b.length*scale), fall=up*(b.length*b.bend*scale);
        const double r=b.halfWidth*scale;
        curve(Leaf,p,above(p+d*(1./3)),above(p+(d*2-fall)*(1./3)),above(p+d-fall),
              {0,r*1.38,r*.93,0},radial(b.direction,b.side,b.twist*.245),
              mix(rgb(shrub ? 0x16533e : 0x356229),rgb(0x9fbe49),std::min(1.,b.color.y*2.2)),
              b.length*.06*scale);
    }
    for (const auto& b:plant.buds)
        if (b.visible) flower(at(b.site),b,scale,seed%5);
}

void tree(V root) {
    const V bark=mix(rgb(0x49332a),rgb(0x977a60),draw());
    const double r=draw(.1,.29);
    const V lean=offset(.7);
    const V tip=root+up*draw(5,9)+lean;
    curve(Wood,root,mix(root,tip,.18),mix(root,tip,.7),tip,
          {r*1.56,r*.98,r*.75,r*.4},right,bark,0);
    for (int i=0; i<9; ++i) {
        V dir=bearing(i*tau/9);
        const V end=root+dir*(r*draw(2.1,5.7));
        curve(Wood,root+up*(2*r),root+dir*r, mix(root,end,.67)+up*.04,end,
              {r*.65,r*.76,r*.25,.004},cross(up,dir),bark*draw(.7,1.12),0);
    }
    ++trees;
}

void litter(bool forest) {
    for (int i=0; i<(forest ? 19000 : 6300); ++i) {
        V a{draw(-6,6),draw(.002,.014),draw(-9,3)};
        V dir=bearing(draw(0,tau)), side=cross(up,dir);
        V d=a+dir*draw(.04,forest ? .16 : .32);
        const double r=forest ? draw(.008,.036) : draw(.001,.007);
        V tone=mix(rgb(0x67452c),rgb(0xd39d54),draw());
        curve(Litter,a,mix(a,d,.35)+up*.024,mix(a,d,.8)+side*.018,d,
              {.12*r,r*1.6,r,.06*r},side,tone,0);
        if (forest && i%90==0) {
            const double radius=draw(.009,.035);
            rod(Wood,a,a+dir*draw(.28,1.4),radius,.006,tone*.64);
        }
    }
}

void plot(bool forest, bool tall) {
    curve(BladeSheet,{0,0,0},{-.085,.405,.018},{.055,1.02,-.055},{.285,.945,.012},
          {.009,.013,.008,.00015},right,rgb(0x94c738),.10);
    if (!forest) {
        herb({-.32,0,-.12},1729,1.);
        herb({.42,0,-.17},1731,1.18);
        herb({-.42,0,-.54},1732,1.23);
    }
    for (int i=0; i<(forest ? 86 : 226); ++i) {
        V centre{draw(-6,6),0,draw(-9,3)};
        if (i<12) centre=V{0,0,-1.25}+offset(.92);
        grass(centre,i,forest,tall);
    }
    for (int i=0; i<(forest ? 24 : 13); ++i) {
        V centre{draw(-5.55,5.55),0,draw(-8.55,2.55)};
        if (opening(centre)) continue;
        if (forest) tree(centre);
        for (int j=0; j<4; ++j) {
            V root=centre+offset(forest ? 1.23 : .54);
            if (opening(root)) continue;
            const unsigned seed=1725+5*(4*i+j)+i%5;
            herb(root,seed,draw(.83,1.70),forest);
        }
    }
    litter(forest);
}
}

int main(int argc,char** argv) {
    const std::string_view mode=argc==2 ? argv[1] : "";
    if (mode!="prairie" && mode!="forest" && mode!="tall") {
        std::fprintf(stderr,"Usage: field prairie|forest|tall > field.bin\n");
        return 2;
    }
    plot(mode=="forest",mode=="tall");
    if (std::fflush(stdout)) return 1;
    int total=0;
    for (auto count:counts) total+=count;
    std::fprintf(stderr,"%s curves=%d tufts=%d herbs_or_shrubs=%d flowers=%d trees=%d\n",
                 argv[1],total,tufts,herbs,buds,trees);
    for (int i=1;i<=8;++i) std::fprintf(stderr,"kind %d = %d\n",i,counts[i]);
}
