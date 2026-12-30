// CPU any-hit proxy on one candidate feature at a time. See trace.md.
#include <glm/glm.hpp>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <type_traits>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <vector>

using V = glm::dvec3;
using P = glm::dvec4;
using namespace std;
struct Source { glm::vec4 c[4], side, pigment; };
static_assert(sizeof(Source)==96);
struct Ray { V o,d; };
struct Section { P p; V tangent, side; };

struct Curve {
    P a,b,c,d;
    V side;
    Section at(double u) const {
        double v=1-u;
        P l=a*v*v+b*(2*u*v)+c*u*u, r=b*v*v+c*(2*u*v)+d*u*u;
        V t=3.*V(r-l);
        return {l*v+r*u,t,normalize(cross(t,cross(side,t)))};
    }
};

struct Triangle {
    V a,e,f;
    bool hit(Ray ray) const {
        V p=cross(ray.d,f), s=ray.o-a, q=cross(s,e);
        double det=dot(e,p);
        if(abs(det)<1e-20) return false;
        double u=dot(s,p)/det, v=dot(ray.d,q)/det;
        return u>=0 && v>=0 && u+v<=1 && dot(f,q)/det>=0;
    }
};

struct Ellipsoid {
    V mid;
    glm::dmat3 toUnit;
    Ellipsoid(const Curve& c,double lo,double hi) {
        V a=c.at(lo).p, b=c.at(hi).p, t=normalize(b-a);
        V normal=normalize(cross(c.side,t)), side=cross(t,normal);
        double r=c.at((lo+hi)/2).p.w;
        mid=(a+b)*.5;
        toUnit=transpose(glm::dmat3(t/(.44*length(b-a)),side/(.8*r),normal/(.04*r)));
    }
    bool hit(Ray ray) const {
        V x=toUnit*(ray.o-mid), v=toUnit*ray.d;
        V closest=x-v*min(0.,dot(v,x)/dot(v,v));
        return dot(closest,closest)<=1.25*1.25;
    }
};

template<bool rational>
struct Span {
    Curve c;
    Span(const Curve& src,double lo,double hi) {
        auto l=src.at(lo), r=src.at(hi);
        double dt=(hi-lo)/3;
        // Derivatives of all four channels, including half-width.
        auto offset=[&](double u) {
            double v=1-u;
            return (3*dt)*((src.b-src.a)*v*v+(src.c-src.b)*(2*u*v)+(src.d-src.c)*u*u);
        };
        c={l.p,l.p+offset(lo),r.p-offset(hi),r.p,src.side};
    }
    bool hit(Ray ray) const {
        auto plane=[&](V v){return v-ray.d*dot(ray.d,v);};
        V chord=plane(V(c.d-c.a));
        double u=clamp(dot(chord,ray.o-V(c.a))/max(1e-22,dot(chord,chord)),0.,1.);
        if constexpr(rational) u=u/(1.65-.65*u);
        for(int i=0;;++i) {
            // Exact parameter map for weights (1,a,a^2,a^3).
            double den=1+.65*u;
            auto s=c.at(rational ? 1.65*u/den : u);
            V v=plane(s.tangent);
            if constexpr(rational) v*=1.65/(den*den);
            V delta=V(s.p)-ray.o;
            double next=u-dot(v,delta)/max(1e-22,dot(v,v));
            if(i==2) {
                if(next<0 || next>1 || dot(delta,ray.d)<0) return false;
                V across=normalize(cross(ray.d,v));
                double lateral=dot(across,s.side);
                V residual=plane(delta);
                return dot(residual,residual)<=s.p.w*s.p.w*(lateral*lateral+.0025);
            }
            u=clamp(next,0.,1.);
        }
    }
};

struct Sample {
    Curve curve;
    vector<Ray> rays;
};

template<class Part>
vector<Part> prepare(const Curve& c,int n) {
    vector<Part> parts;
    for(int i=0;i<n;i++) {
        double lo=double(i)/n, hi=double(i+1)/n;
        if constexpr(is_same_v<Part,Triangle>) {
            auto l=c.at(lo), r=c.at(hi);
            V a=V(l.p)-l.p.w*l.side, b=V(l.p)+l.p.w*l.side;
            V d=V(r.p)-r.p.w*r.side, e=V(r.p)+r.p.w*r.side;
            parts.push_back({a,b-a,d-a});
            parts.push_back({d,b-d,e-d});
        } else parts.emplace_back(c,lo,hi);
    }
    return parts;
}

template<class Part>
vector<char> measure(const vector<Sample>& set,const char* group,const char* method,
                     int n,const vector<char>& truth={}) {
    vector<vector<Part>> pieces;
    vector<char> hits;
    for(auto& s:set) {
        pieces.push_back(prepare<Part>(s.curve,n));
        hits.resize(hits.size()+s.rays.size());
    }
    array<double,9> ns;
    for(int run=-1;run<int(ns.size());++run) {
        auto start=chrono::steady_clock::now();
        size_t j=0;
        for(size_t i=0;i<set.size();++i) {
            for(auto ray:set[i].rays) {
                bool hit=false;
                for(auto& part:pieces[i]) if(part.hit(ray)) { hit=true; break; }
                hits[j++]=hit;
            }
        }
        auto end=chrono::steady_clock::now();
        if(run>=0) ns[run]=chrono::duration<double,nano>(end-start).count()/hits.size();
    }
    sort(ns.begin(),ns.end());
    int yes=0,fp=0,fn=0;
    for(size_t j=0;j<hits.size();++j) {
        yes+=hits[j];
        if(truth.empty()) continue;
        fp+=hits[j] && !truth[j];
        fn+=!hits[j] && truth[j];
    }
    cout<<group<<','<<method<<','<<n<<','<<hits.size()<<','<<yes<<','<<fp<<','<<fn
        <<','<<ns[4]<<'\n';
    return hits;
}

int main(int argc,char** argv) {
    if(argc!=2) throw runtime_error("usage: trace prairie.bin");
    ifstream in(argv[1],ios::binary);
    vector<Source> blades,petals;
    Source s;
    while(in.read(reinterpret_cast<char*>(&s),sizeof s)) {
        if(s.side.w==1) blades.push_back(s);
        if(s.side.w==4) petals.push_back(s);
    }
    if(blades.size()!=52008 || petals.size()!=2921) throw runtime_error("expected prairie field");
    cout<<"group,method,segments,probes,hits,false_positive,false_negative,median_ns\n";
    for(auto records:{&blades,&petals}) {
        const char* name=records==&blades?"blade":"petal";
        vector<Sample> set;
        for(int i=0;i<128;i++) {
            auto& x=(*records)[i*records->size()/128];
            Curve c{x.c[0],x.c[1],x.c[2],x.c[3],x.side};
            set.push_back({c,{}});
            for(int j=0;j<16;j++) {
                auto p=c.at((j+fmod(.381966+.618034*j+.414214*i,1.))/16);
                V normal=normalize(cross(p.side,p.tangent));
                for(auto d:{normal,normalize(normal+5.*p.side+1.3*normalize(p.tangent))}) {
                    for(double f:{-1.3,-1.05,-.95,-.5,.5,.95,1.05,1.3})
                        set.back().rays.push_back({V(p.p)+f*p.p.w*p.side-2.*d,d});
                }
            }
        }
        auto ref=measure<Triangle>(set,name,"reference",512);
        measure<Triangle>(set,name,"reference",256,ref);
        for(int n:{4,16,32}) measure<Triangle>(set,name,"strip",n,ref);
        for(int n:{4,8,16,32}) measure<Ellipsoid>(set,name,"ellipsoid",n,ref);
        for(int n:{1,4}) {
            measure<Span<false>>(set,name,"cubic",n,ref);
            measure<Span<true>>(set,name,"rational",n,ref);
        }
    }
}
