in vec4 point;
uniform vec3 eye;
uniform mat4 camera;
uniform mat4 lightVP;
uniform vec3 sun;
uniform bool forest;
uniform sampler2DShadow shadowMap;
out vec4 result;
float hash(vec2 p) {
    vec3 t=fract(p.xyx*vec3(.1031,.1030,.0973));
    t+=dot(t,t.yzx+33.33);
    return fract((t.x+t.y)*t.z);
}
float noise(vec2 p) {
    vec2 i=floor(p),f=fract(p);
    f=f*f*(3.-2.*f);
    return mix(mix(hash(i),hash(i+vec2(1,0)),f.x),
               mix(hash(i+vec2(0,1)),hash(i+1.),f.x),f.y);
}
void main(){
    vec3 ray=normalize(point.xyz/point.w-eye);
    vec3 haze=vec3(.87,.84,.72);
    float beam=max(0.,dot(ray,sun));
    vec3 sky=mix(haze,vec3(.19,.42,.67),sqrt(max(0.,ray.y)));
    sky+=vec3(.52,.42,.25)*pow(beam,22.);
    result=vec4(sky,1.);
    gl_FragDepth=1.;
    if(ray.y>=-.00001) return;
    vec3 p=eye-ray*(eye.y/ray.y);
    vec4 h=camera*vec4(p,1.);
    gl_FragDepth=clamp(.5*h.z/h.w+.5,0.,1.);
    vec3 uv=.5*(lightVP*vec4(p,1.)).xyz+.5;
    float direct=texture(shadowMap,vec3(uv.xy,uv.z-.00028));
    vec2 x=p.xz;
    float cover=.6*noise(x*1.5)+.28*noise(x*8.)+.12*noise(62.*x);
    vec3 soil=mix(vec3(.29,.20,.125),vec3(.67,.51,.31),cover);
    soil*=.83+.17*noise(133.*x);
    if(forest)soil*=vec3(.7,.72,.73);
    vec3 ground=soil*mix(vec3(.44,.51,.59),vec3(1.,.98,.94),direct);
    result=vec4(mix(ground,haze,smoothstep(18.,94.,length(eye-p))),1.);
}
