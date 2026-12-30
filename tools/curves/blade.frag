in vec3 tint;
in vec3 world;
flat in vec4 q[4];
flat in vec2 axis;
flat in vec2 base;
flat in vec2 lengths;
flat in float phase;
in vec2 kernel;
uniform sampler2DShadow shadowMap;
uniform mat4 lightVP;
uniform bool shadow;
layout(location=0) out vec4 result;
float transmission(vec3 position) {
    vec3 uv=(lightVP*vec4(position,1.)).xyz*.5+.5;
    return texture(shadowMap,vec3(uv.xy,uv.z-.0008));
}

void main(){
    float opacity=1.;
#if MODE==1
    vec2 v=gl_FragCoord.xy-base;
    vec2 e=vec2(dot(axis,v),dot(vec2(-axis.y,axis.x),v));
    vec2 sigma=sqrt(lengths*lengths+vec2(.105));
    vec2 uv=e/sigma;
    opacity=.99*exp(-.5*dot(uv,uv))*lengths.x*lengths.y/(sigma.x*sigma.y);
#elif MODE>=4
    opacity=.99*kernel.y*exp(-.5*kernel.x*kernel.x);
#elif MODE>=2
    vec2 p=gl_FragCoord.xy;
    float u=clamp(dot(p-base,axis)/lengths.x,0.,1.);
#if MODE==3
    u=u/(1.65-.65*u);
#endif
    // Gauss-Newton projection on the actual rational centre line.
    vec3 samplePoint=vec3(0);
    float unbounded=u;
    for(int i=0;i<=2;i++) {
        vec4 a=mix(q[0],q[1],u),b=mix(q[1],q[2],u),c=mix(q[2],q[3],u);
        vec4 left=mix(a,b,u),right=mix(b,c,u);
        vec4 h=mix(left,right,u);
        samplePoint=h.xyz/h.w;
        vec4 dh=3.*(right-left);
        vec2 v=(dh.xy-samplePoint.xy*dh.w)/h.w;
        unbounded=u+dot(v,p-samplePoint.xy)/max(.0001,dot(v,v));
        u=clamp(unbounded,0.,1.);
    }
    if(unbounded<0.||unbounded>1.) discard;
    vec2 e=p-samplePoint.xy;
    float width=samplePoint.z*.8;
    float variance=width*width+.105;
    opacity=.99*exp(-.5*dot(e,e)/variance)*width*inversesqrt(variance);
#endif
    if(opacity<1./255.) discard;
    // Ordered coverage for the single-sample shadow and four-sample view.
    float r=fract(phase+52.982*fract(dot(gl_FragCoord.xy,vec2(.06711056,.00583715))));
    if(shadow && opacity<r) discard;
#if MODE>0
    // Decorrelate overlapping coverage masks. Sharing the same sample
    // order across all blades makes even dense stands transparent.
    uint samples=shadow ? 4u : uint(floor(opacity*4.+r));
    if(samples==0u) discard;
    uint mask=(1u<<samples)-1u;
    uint rotation=uint(fract(phase*7.+r*.13)*4.);
    gl_SampleMask[0]=int((mask<<rotation)|(mask>>(4u-rotation)));
#endif
    vec3 color=tint;
    if(!shadow) color*=mix(vec3(.52,.57,.63),vec3(1.15,1.10,1.02),transmission(world));
    result=vec4(color,1.);
}
