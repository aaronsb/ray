#pragma once
#include <EGL/egl.h>
#include <EGL/eglext.h>
#define GL_GLEXT_PROTOTYPES
#include <GL/glcorearb.h>
#include <cstdlib>
#include <iostream>
#include <string>
#include <fstream>
#include <sstream>
#include <stdexcept>

inline void checkGL() {
    if (auto code=glGetError()) throw std::runtime_error("GL error "+std::to_string(code));
}

void connectGL() {
    auto devices = (PFNEGLQUERYDEVICESEXTPROC)eglGetProcAddress("eglQueryDevicesEXT");
    auto deviceString = (PFNEGLQUERYDEVICESTRINGEXTPROC)eglGetProcAddress("eglQueryDeviceStringEXT");
    const char* node = std::getenv("CURVES_RENDER_NODE");
    EGLDeviceEXT list[8]; EGLint n=0;
    if (!devices || !devices(8,list,&n)) throw std::runtime_error("EGL device discovery failed");
    for(int i=0;i<n;i++) {
        if (node) {
            const char* path = deviceString ? deviceString(list[i],EGL_DRM_RENDER_NODE_FILE_EXT) : nullptr;
            if (!path || std::string(node) != path) continue;
        }
        EGLDisplay d=eglGetPlatformDisplay(EGL_PLATFORM_DEVICE_EXT,list[i],nullptr);
        if(!eglInitialize(d,nullptr,nullptr) || !eglBindAPI(EGL_OPENGL_API)) continue;
        EGLint opts[]={EGL_SURFACE_TYPE,EGL_PBUFFER_BIT,EGL_RENDERABLE_TYPE,EGL_OPENGL_BIT,EGL_NONE};
        EGLConfig cfg; EGLint found;
        if(!eglChooseConfig(d,opts,&cfg,1,&found)||!found) continue;
        EGLint ver[]={EGL_CONTEXT_MAJOR_VERSION,4,EGL_CONTEXT_MINOR_VERSION,5,EGL_NONE};
        auto c=eglCreateContext(d,cfg,EGL_NO_CONTEXT,ver);
        if(c && eglMakeCurrent(d,EGL_NO_SURFACE,EGL_NO_SURFACE,c)){
            std::cerr<<glGetString(GL_RENDERER)<<" "<<glGetString(GL_VERSION)<<"\n";
            return;
        }
    }
    if (node) throw std::runtime_error(std::string("No EGL OpenGL 4.5 context on ")+node);
    throw std::runtime_error("No EGL OpenGL 4.5 context");
}
GLuint program(std::string defines, std::string vert, std::string frag) {
    GLuint p=glCreateProgram();
    char msg[8192]; GLint ok;
    for (auto path:{vert,frag}) {
        std::ifstream f(path);
        if(!f) throw std::runtime_error(path);
        std::ostringstream s; s<<"#version 450 core\n"<<defines<<"\n"<<f.rdbuf();
        std::string code=s.str(); const char* str=code.c_str();
        GLuint sh=glCreateShader(path==vert?GL_VERTEX_SHADER:GL_FRAGMENT_SHADER);
        glShaderSource(sh,1,&str,nullptr); glCompileShader(sh);
        glGetShaderiv(sh,GL_COMPILE_STATUS,&ok);
        if(!ok){glGetShaderInfoLog(sh,sizeof msg,nullptr,msg); throw std::runtime_error(path+" "+msg);}
        glAttachShader(p,sh); glDeleteShader(sh);
    }
    glLinkProgram(p); glGetProgramiv(p,GL_LINK_STATUS,&ok);
    if(!ok){glGetProgramInfoLog(p,sizeof msg,nullptr,msg);throw std::runtime_error(msg);}
    return p;
}
