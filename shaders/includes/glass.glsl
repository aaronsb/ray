// Fresnel reflectance (Schlick approximation)
float fresnel(float cosTheta, float ior) {
    float r0 = (1.0 - ior) / (1.0 + ior);
    r0 = r0 * r0;
    return r0 + (1.0 - r0) * pow(1.0 - clamp(abs(cosTheta), 0., 1.), 5.0);
}

// RGB is transmittance through one scene unit of homogeneous glass.
vec3 glassTransmission(vec3 tint, float distanceInGlass) {
    return pow(clamp(tint,vec3(0.),vec3(1.)),vec3(max(distanceInGlass,1e-6)));
}
