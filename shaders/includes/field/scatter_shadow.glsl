// Inverse of scatter_shadow::pack. Test this code on the CPU too.
float scatterShare(uint packed, uint amount, float place, bool wide) {
    float mean = (float(packed & 0xffffffu)-8388608.)*(wide ? 1./128. : 1./1024.);
    float code = float(packed >> 24);
    float spread = wide ? code*code/16. : .5*code;
    float optical = .75*float(amount)/4096./(1.+exp(clamp(1.7*(place-mean)/spread,-40.,40.)));
    return exp(-optical);
}

// Never multiply a shadow by a second image of the same caster.
float scatterBlend(float radius, float inner) {
    return smoothstep(.68*inner,.93*inner,radius);
}
float scatterExit(float radius, float outer) {
    return smoothstep(.94*outer,outer,radius);
}
