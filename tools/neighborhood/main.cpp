// neighborhood: the stars that somebody would see around a star, from one number.
#include "../system/glow.h"
#include "neighborhood.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>

int main(int count, char** given) {
    const bool lights = count == 3 && !std::strcmp(given[2], "--lights");
    char* end = nullptr;
    const auto seed = count > 1 ? std::strtoull(given[1], &end, 10) : 0;
    if (!end || end == given[1] || *end || given[1][0] == '-' || (count > 2 && !lights)) return std::fprintf(stderr, "neighborhood SEED: the stars around a star and the center of its galaxy, made up, as JSON\nneighborhood SEED --lights: the same as a file for far-lights in a scene of Ray, in the axes of the system\n"), 2;
    const auto sky = neighborhood::of(seed);
    if (lights) {
        std::printf("# The stars around seed %llu, made up by densities near the Sun (tools/neighborhood)\n# x y z, lux, red green blue\n", seed);
        for (const auto& s : sky.stars) {
            const auto color = glow(s.temperature);
            std::printf("%.6g %.6g %.6g  %.4g  %.3g %.3g %.3g\n", s.toward[0], s.toward[1], s.toward[2], neighborhood::lux(s.magnitude), color[0], color[1], color[2]);
        }
        return 0;
    }
    std::printf("{\"title\":\"The neighborhood of seed %llu\",\"origin\":\"made up\",\"units\":{\"distance\":\"pc\",\"temperature\":\"K\"},\"visible\":%g,\"close\":%g,\"sources\":[\"LeDrew 2001, JRASC 95, 32\",\"Bovy 2017, MNRAS 470, 1360\",\"Pecaut and Mamajek 2013, ApJS 208, 9\",\"GRAVITY Collaboration 2021\"]}\n", seed, neighborhood::visible, neighborhood::close);
    std::printf("{\"id\":\"center\",\"kind\":\"galaxy center\",\"toward\":[%.6g,%.6g,%.6g],\"distance\":%.6g,\"pole\":[%.6g,%.6g,%.6g],\"origin\":\"made up\"}\n", sky.center[0], sky.center[1], sky.center[2], sky.centerDistance, sky.pole[0], sky.pole[1], sky.pole[2]);
    for (const auto& s : sky.stars)
        std::printf("{\"id\":\"%s\",\"kind\":\"star\",\"toward\":[%.6g,%.6g,%.6g],\"distance\":%.6g,\"magnitude\":%.4f,\"absolute\":%.4f,\"class\":\"%s\",\"giant\":%s,\"temperature\":%.6g,\"origin\":\"made up\"}\n", s.id.c_str(), s.toward[0], s.toward[1], s.toward[2], s.distance, s.magnitude, s.absolute, s.kind.c_str(), s.giant ? "true" : "false", s.temperature);
}
