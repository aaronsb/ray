// Mid-scale relief. Centres are jittered by at most .25 cell and each
// footprint stays inside .75 cell, so four neighbours suffice. Wrap the
// hash at the same 4096 m boundary as the planet-relative coordinates.
void groundFragments(vec2 plane, vec3 u, vec3 v, float blend, float pixel,
                     float amount, float mat, float fines, uint salt,
                     inout vec3 color, inout vec3 rise) {
    if (blend <= 0.) return;
    const float rate = 8.;
    vec2 q = mod(plane,4096.)*rate;
    vec2 start = floor(q-.5);
    float blur = min(.19,.5*rate*pixel);
    for (int k=0;k<4;k++) {
        vec2 cell = start + vec2(k&1,k>>1);
        uvec2 id = uvec2(ivec2(cell)) & 32767u;
        uint h = pcgHash(id.x ^ pcgHash(id.y+salt));
        vec2 jitter = vec2(h&255u,(h>>8)&255u)/510.-.25;
        float angle = float(h>>16)*.0000958738;
        vec2 axis = vec2(cos(angle),sin(angle));
        mat2 frame = mat2(axis,vec2(-axis.y,axis.x));
        vec2 d = (q-cell-.5-jitter)*frame;
        uint seed = pcgHash(h);
        vec3 random = vec3(seed&255u,(seed>>8)&255u,(seed>>16)&255u)/255.;
        vec2 slope;
        if (float(seed>>24) < 256.*mat) {
            // A curved, tapering piece of litter with a darker underside.
            float span = .27+.34*random.x;
            float t = d.x/span;
            float bend = .32*(random.y-.5);
            float y = d.y+bend*(t*t-.35);
            float radius = .034-.014*t;
            float ends = 1.-smoothstep(.68,1.,abs(t));
            float width = max(.001,radius)+blur;
            float weight = blend*ends*max(.001,radius)/width;
            float blade = weight*(1.-smoothstep(.35*width,1.2*width,abs(y)));
            float rim = weight*(1.-smoothstep(width,2.*width,abs(y+.023)));
            vec3 fibre = mix(vec3(.054,.045,.016),vec3(.48,.346,.108),random.z);
            color = mix(color*(1.-.56*rim),fibre,blade);
            slope = -.9*blade*(y/width)*vec2(2.*bend*t/span,1.);
        } else {
            // Rounded soil aggregates and angular embedded mineral grains.
            float radius = .10+.19*random.x;
            vec2 stretch = vec2(1.,1.+random.y);
            vec2 offset = d*stretch;
            float r = mix(max(abs(offset.x),abs(offset.y)),length(offset),.5+.5*fines);
            float weight = blend*(1.-.55*fines)*radius/(radius+blur);
            float grain = weight*(1.-smoothstep(radius*.72-blur,radius+blur,r));
            float rim = weight*(1.-smoothstep(radius,radius*1.4+blur,r));
            vec3 grit = mix(vec3(.045,.029,.016),vec3(.47,.39,.29),random.z);
            color = mix(color*(1.-.65*rim),grit*(1.12-.36*r/radius),grain);
            slope = -.8*grain*offset/(radius+blur);
        }
        slope = frame*slope;
        rise += amount*(u*slope.x+v*slope.y);
    }
}

void groundLitter(vec3 at, vec3 up, float pixel, float amount, float mat, float fines,
                  inout vec3 color, inout vec3 rise, out float variance) {
    float resolved = 1.-smoothstep(.008,.045,pixel);
    // Approximate unresolved slope variance in radians squared. Transfer
    // lost detail into the diffuse lobe as the explicit relief filters out.
    variance = amount*(mix(.19,.09,fines)+.07*mat+.06*(1.-resolved*resolved));
    if (resolved <= 0. || amount <= 0.) return;
    vec3 weights = smoothstep(vec3(.44),vec3(.78),abs(up));
    weights *= resolved/dot(weights,vec3(1.));
    const vec3 x = vec3(1.,0.,0.), y = vec3(0.,1.,0.), z = vec3(0.,0.,1.);
    groundFragments(at.yz,y,z,weights.x,pixel,amount,mat,fines,241u,color,rise);
    groundFragments(at.zx,z,x,weights.y,pixel,amount,mat,fines,242u,color,rise);
    groundFragments(at.xy,x,y,weights.z,pixel,amount,mat,fines,243u,color,rise);
}
