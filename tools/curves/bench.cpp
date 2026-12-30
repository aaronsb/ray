#include "gpu.h"
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <algorithm>
#include <vector>
#include <map>
#include <iomanip>
using namespace glm;

struct Frame {
    GLuint fbo=0,color=0,depth=0;
    int w,h;
    Frame(int width,int height,int samples,bool shadow=false): w(width),h(height) {
        glCreateFramebuffers(1,&fbo);
        auto attach=[&](GLuint& tex,GLenum format,GLenum where){
            glCreateTextures(samples>1?GL_TEXTURE_2D_MULTISAMPLE:GL_TEXTURE_2D,1,&tex);
            if(samples>1)glTextureStorage2DMultisample(tex,samples,format,w,h,GL_TRUE);
            else glTextureStorage2D(tex,1,format,w,h);
            glNamedFramebufferTexture(fbo,where,tex,0);
        };
        attach(depth,GL_DEPTH_COMPONENT32F,GL_DEPTH_ATTACHMENT);
        if(shadow) {
            glNamedFramebufferDrawBuffer(fbo,GL_NONE);
            glNamedFramebufferReadBuffer(fbo,GL_NONE);
            glTextureParameteri(depth,GL_TEXTURE_COMPARE_MODE,GL_COMPARE_REF_TO_TEXTURE);
            glTextureParameteri(depth,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
            glTextureParameteri(depth,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
            for(auto d:{GL_TEXTURE_WRAP_S,GL_TEXTURE_WRAP_T})
                glTextureParameteri(depth,d,GL_CLAMP_TO_BORDER);
            float border[4]={1,1,1,1};
            glTextureParameterfv(depth,GL_TEXTURE_BORDER_COLOR,border);
        } else attach(color,GL_RGBA8,GL_COLOR_ATTACHMENT0);
        if(glCheckNamedFramebufferStatus(fbo,GL_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE)
            throw std::runtime_error("framebuffer");
    }
    void begin(){
        glBindFramebuffer(GL_FRAMEBUFFER,fbo); glViewport(0,0,w,h);
        glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    }
    void silhouette(std::string path) {
        glBindFramebuffer(GL_READ_FRAMEBUFFER,fbo);
        std::vector<float> z(w*h);
        glReadPixels(0,0,w,h,GL_DEPTH_COMPONENT,GL_FLOAT,z.data());
        std::ofstream f(path,std::ios::binary);
        f<<"P5\n"<<w<<" "<<h<<"\n255\n";
        for(int i=h-1;i>=0;i--) for(int x=0;x<w;x++)
            f.put(z[i*w+x]<1.f?0:255);
        if(!f)throw std::runtime_error(path);
    }
    void save(std::string path){
        if(path=="-")return;
        glBindFramebuffer(GL_READ_FRAMEBUFFER,fbo);
        std::vector<char> data(w*h*3);
        glPixelStorei(GL_PACK_ALIGNMENT,1);
        glReadPixels(0,0,w,h,GL_RGB,GL_UNSIGNED_BYTE,data.data());
        std::ofstream f(path,std::ios::binary);
        f<<"P6\n"<<w<<" "<<h<<"\n255\n";
        for(int i=h-1;i>=0;i--) f.write(data.data()+i*3*w,w*3);
        if(!f)throw std::runtime_error("Failed writing "+path);
    }
};

GLuint storage(int slot,size_t count,const void* data){
    GLuint buf;
    glCreateBuffers(1,&buf); glNamedBufferData(buf,count,data,GL_DYNAMIC_DRAW);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER,slot,buf);
    return buf;
}

struct Pass {
    GLuint p;
    GLint loc(const char* name){return glGetUniformLocation(p,name);}
    void set(const char* name,const mat4& m){glUniformMatrix4fv(loc(name),1,GL_FALSE,value_ptr(m));}
    void set(const char* name,vec3 v){glUniform3fv(loc(name),1,value_ptr(v));}
};

struct Sample {
    int mode,n,reps;
    float gust,sec,alt;
    vec3 eye,target;
    std::string path;
    bool read() {
        return bool(std::cin>>mode>>n>>reps>>gust>>sec>>alt
            >>eye.x>>eye.y>>eye.z>>target.x>>target.y>>target.z>>path);
    }
};

int main(int argc,char** argv) try {
    if(argc!=4)throw std::runtime_error("./bench scene.bin width height < samples");
    int w=std::stoi(argv[2]),h=std::stoi(argv[3]);
    bool forest=std::string(argv[1]).find("forest")!=std::string::npos;
    std::ifstream f(argv[1],std::ios::binary|std::ios::ate);
    auto bytes=f.tellg();
    if(bytes<=0 || bytes%96!=0)throw std::runtime_error("invalid field");
    int objects=bytes/96;
    std::vector<char> data(bytes);
    f.seekg(0); f.read(data.data(),bytes);
    connectGL();
    GLuint vao; glCreateVertexArrays(1,&vao); glBindVertexArray(vao);
    glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LEQUAL);
    storage(0,bytes,data.data());
    GLuint counter=storage(1,8,nullptr);
    Frame view(w,h,4),resolved(w,h,1),light(2048,2048,1,true);
    GLuint ground=program("","ground.vert","ground.frag");
    GLuint stamps[3],frags[2];
    glGenQueries(3,stamps); glGenQueries(2,frags);
    // Pipeline statistics are optional on some Mesa implementations.
    GLint bits=0;
    glGetQueryiv(GL_FRAGMENT_SHADER_INVOCATIONS_ARB,GL_QUERY_COUNTER_BITS,&bits);
    bool stats=glGetError()==GL_NO_ERROR&&bits>0;
    std::map<std::pair<int,int>,GLuint> cache;
    std::cout<<"path,mode,n,objects,w,h,trial,shadow_ms,view_ms,shadow_fragments,view_fragments,shadow_tiles,view_tiles,shadow_boxes,view_boxes\n";
    Sample s;
    while(s.read()){
        if(s.n<1||s.n>128||s.mode<0||s.mode>5||s.reps<0)throw std::runtime_error("bad sample");
        auto& blade=cache[{s.mode,s.n}];
        if(!blade)blade=program("#define MODE "+std::to_string(s.mode)+"\n#define N "+std::to_string(s.n),"blade.vert","blade.frag");
        vec3 sun=normalize(vec3(.85,s.alt,.53));
        vec3 focus(0,.45,-3);
        mat4 lightVP=ortho(-9.f,9.f,-9.f,9.f,.1f,64.f)*lookAt(focus+sun*24.f,focus,vec3(0,1,0));
        mat4 vp=perspective(radians(48.f),float(w)/h,.025f,200.f)*lookAt(s.eye,s.target,vec3(0,1,0));
        for(int i=s.reps>0?-2:0;i<std::max(1,s.reps);++i){
            // Instrument a warmup, never the timed draw.
            bool diagnostic=i==-1;
            GLuint counts[2][2]{};
            GLuint64 work[2]{},stamp[3]{};
            for(int j=0;j<2;j++){
                bool shadow=j==0;
                auto& fb=shadow?light:view;
                mat4 cam=shadow?lightVP:vp;
                glQueryCounter(stamps[j],GL_TIMESTAMP);
                fb.begin();
                glBindTextureUnit(0,shadow?0:light.depth);
                if(!shadow){
                    Pass g{ground}; glUseProgram(g.p);
                    g.set("camera",vp);g.set("inverseVP",inverse(vp));g.set("eye",s.eye);
                    g.set("sun",sun);g.set("lightVP",lightVP);
                    glUniform1i(g.loc("forest"),forest);
                    glDrawArrays(GL_TRIANGLES,0,3);
                    glEnable(GL_SAMPLE_ALPHA_TO_COVERAGE);
                }
                Pass b{blade}; glUseProgram(blade);
                b.set("lightVP",lightVP); b.set("camera",cam);b.set("sun",sun);
                glUniform1i(b.loc("shadow"),shadow);
                glUniform1i(b.loc("countBoxes"),diagnostic);
                glUniform1f(b.loc("gust"),s.gust);
                glUniform1f(b.loc("time"),s.sec);
                glUniform2f(b.loc("viewport"),fb.w,fb.h);
                if(diagnostic) {
                    glNamedBufferSubData(counter,0,8,counts[j]);
                    if(stats)glBeginQuery(GL_FRAGMENT_SHADER_INVOCATIONS_ARB,frags[j]);
                }
                glDrawArraysInstanced(GL_TRIANGLE_STRIP,0,4,objects*s.n);
                if(diagnostic) {
                    if(stats)glEndQuery(GL_FRAGMENT_SHADER_INVOCATIONS_ARB);
                    glMemoryBarrier(GL_BUFFER_UPDATE_BARRIER_BIT);
                    glGetNamedBufferSubData(counter,0,8,counts[j]);
                }
                glDisable(GL_SAMPLE_ALPHA_TO_COVERAGE);
            }
            glBlitNamedFramebuffer(view.fbo,resolved.fbo,0,0,w,h,0,0,w,h,GL_COLOR_BUFFER_BIT,GL_NEAREST);
            glQueryCounter(stamps[2],GL_TIMESTAMP);
            for(int j=0;j<3;j++)glGetQueryObjectui64v(stamps[j],GL_QUERY_RESULT,&stamp[j]);
            if(diagnostic&&stats)for(int j=0;j<2;j++)glGetQueryObjectui64v(frags[j],GL_QUERY_RESULT,&work[j]);
            if(i>=-1)std::cout<<s.path<<','<<s.mode<<','<<s.n<<','<<objects<<','<<w<<','<<h<<','<<i<<','
                <<(stamp[1]-stamp[0])*1.e-6<<','<<(stamp[2]-stamp[1])*1.e-6<<','<<work[0]<<','<<work[1]<<','
                <<counts[0][0]<<','<<counts[1][0]<<','<<counts[0][1]<<','<<counts[1][1]<<'\n';
            checkGL();
        }
        if(std::getenv("MASK") && s.path!="-")light.silhouette(s.path+".pgm");
        resolved.save(s.path); std::cout.flush();
    }
    if(!std::cin.eof())throw std::runtime_error("invalid input");
    return 0;
} catch(const std::exception& exc) { std::cerr<<exc.what()<<"\n"; return 1; }
