// Modified for Y2K Madness (2026-12-16).
#include "gl_renderer.hpp"
#include <algorithm>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <string>


namespace
{
// Faithful path: kept exactly as validated against the reference (any change of the varyings can
// move a rasterisation tie).
const char* kFaithfulVS =
    "layout(location = 0) in vec3 aPos;\n"
    "layout(location = 1) in vec4 aCol;\n"
    "layout(location = 2) in vec2 aUV;\n"
    "layout(location = 9) in float aLayer;\n"
    "uniform vec2 uScale;\n"
    "uniform vec2 uOffset;\n"
    "out vec4 vCol;\n"
    "out vec2 vUV;\n"
    "flat out float vLayer;\n"
    "void main()\n"
    "{\n"
    "    float w = 1.0 / max(aPos.z, 1e-7);\n"
    "    vec2 p = (aPos.xy + uOffset) * uScale;\n"
    "    gl_Position = vec4((p.x - 1.0) * w, (p.y - 1.0) * w, 0.0, w);\n"
    "    vCol = aCol;\n"
    "    vUV = aUV;\n"
    "    vLayer = aLayer;\n"
    "}\n";

// Smooth magnification for the menus: the colour is the bilinear mix of the visible texels only
// (transparent texels keep their palette colour), and the edge is one screen pixel wide where the
// bilinear alpha crosses one half, so magnified glyphs are neither blurred nor blocky. Opaque
// texels get the plain bilinear sample.
// uSmooth 2 (SHARP BILINEAR): each texel's centre sampled as is, blended only over a screen pixel at its edges.
// uSmooth 0: the plain sample, without the others' cost.
#define SMOOTH_SAMPLE \
    "uniform int uSmooth;\n" \
    "vec4 SmoothSample(vec2 uv)\n" \
    "{\n" \
    "    if (uSmooth == 0)\n" \
    "        return texture(uTex, vec3(uv, vLayer));\n" \
    "    vec2 size = vec2(textureSize(uTex, 0).xy);\n" \
    "    vec2 p = uv * size - 0.5;\n" \
    "    vec2 fw = max(fwidth(p), vec2(1e-6));\n" \
    "    if (uSmooth == 2)\n" \
    "        uv = (floor(p) + clamp((fract(p) - 0.5) / fw + 0.5, 0.0, 1.0) + 0.5) / size;\n" \
    "    vec4 c = texture(uTex, vec3(uv, vLayer));\n" \
    "    float scale = 1.0 / max(fw.x, fw.y);\n" \
    "    if (uSmooth != 1 || scale <= 1.0 || c.a >= 0.999)\n" \
    "        return c;\n" \
    "    ivec2 i0 = ivec2(floor(p));\n" \
    "    ivec2 hi = ivec2(size) - 1;\n" \
    "    vec2 f = fract(p);\n" \
    "    vec4 t00 = texelFetch(uTex, ivec3(clamp(i0, ivec2(0), hi), int(vLayer)), 0);\n" \
    "    vec4 t10 = texelFetch(uTex, ivec3(clamp(i0 + ivec2(1, 0), ivec2(0), hi), int(vLayer)), 0);\n" \
    "    vec4 t01 = texelFetch(uTex, ivec3(clamp(i0 + ivec2(0, 1), ivec2(0), hi), int(vLayer)), 0);\n" \
    "    vec4 t11 = texelFetch(uTex, ivec3(clamp(i0 + ivec2(1, 1), ivec2(0), hi), int(vLayer)), 0);\n" \
    "    vec4 w = vec4((1.0 - f.x) * (1.0 - f.y), f.x * (1.0 - f.y), (1.0 - f.x) * f.y, f.x * f.y);\n" \
    "    vec4 wa = w * vec4(t00.a, t10.a, t01.a, t11.a);\n" \
    "    float a = wa.x + wa.y + wa.z + wa.w;\n" \
    "    vec3 rgb = (t00.rgb * wa.x + t10.rgb * wa.y + t01.rgb * wa.z + t11.rgb * wa.w) / max(a, 1e-5);\n" \
    "    float e = 0.5 / scale;\n" \
    "    return vec4(rgb, smoothstep(0.5 - e, 0.5 + e, a));\n" \
    "}\n"

const char* kFaithfulFS =
    "uniform sampler2DArray uTex;\n"
    "flat in float vLayer;\n"
    SMOOTH_SAMPLE
    "uniform int uUseTex;\n"
    "uniform float uSampleShift;\n"
    "in vec4 vCol;\n"
    "in vec2 vUV;\n"
    "out vec4 oColor;\n"
    "void main()\n"
    "{\n"
    "    vec2 uv = vUV - (dFdx(vUV) + dFdy(vUV)) * uSampleShift;\n"
    "    vec4 t = uUseTex != 0 ? SmoothSample(uv) : vec4(1.0);\n"
    "    oColor = t * vCol;\n"
    "}\n";

// Enhanced path (bloom output, per pixel lighting).
const char* kSceneVS =
    "layout(location = 0) in vec3 aPos;\n"
    "layout(location = 1) in vec4 aCol;\n"
    "layout(location = 2) in vec2 aUV;\n"
    "layout(location = 3) in vec3 aWorld;\n"
    "layout(location = 4) in vec4 aUnlit;\n"
    "layout(location = 5) in float aShade;\n"
    "layout(location = 6) in float aLit;\n"
    "layout(location = 7) in float aAo;\n"
    "layout(location = 8) in uvec2 aLights;\n"
    "layout(location = 9) in float aLayer;\n"
    "layout(location = 10) in float aFace;\n"
    "uniform vec2 uScale;\n"
    "uniform vec2 uOffset;\n"
    "out vec4 vCol;\n"
    "out vec2 vUV;\n"
    "out vec3 vWorld;\n"
    "flat out float vFace;\n"
    "out vec4 vUnlit;\n"
    "out float vShade;\n"
    "out float vLit;\n"
    "out float vAo;\n"
    "flat out uvec2 vLights;\n"
    "flat out float vLayer;\n"
    "void main()\n"
    "{\n"
    "    float w = 1.0 / max(aPos.z, 1e-7);\n"
    "    vec2 p = (aPos.xy + uOffset) * uScale;\n"
    "    gl_Position = vec4((p.x - 1.0) * w, (p.y - 1.0) * w, 0.0, w);\n"
    "    vCol = aCol;\n"
    "    vUV = aUV;\n"
    "    vWorld = aWorld;\n"
    "    vUnlit = aUnlit;\n"
    "    vShade = aShade;\n"
    "    vLit = aLit;\n"
    "    vAo = aAo;\n"
    "    vLights = aLights;\n"
    "    vLayer = aLayer;\n"
    "    vFace = aFace;\n"
    "}\n";

// Per pixel lighting is the original's LightVertex formula with a real square root.
const char* kSceneFS =
    "uniform sampler2DArray uTex;\n"
    "flat in float vLayer;\n"
    SMOOTH_SAMPLE
    "uniform int uUseTex;\n"
    "uniform float uSampleShift;\n"
    "uniform int uAdditive;\n"
    "uniform int uPerPixel;\n"
    "uniform vec3 uAmbient;\n"
    "vec3 gHaze;\n"
    "#ifndef SCENE_GROUND_ONLY\n"
    "vec3 gGloss;\n"
    "vec3 gSpec;\n"
    "#endif\n"
    "uniform float uUnlitAmbient;\n"
    "layout(std140) uniform Lights\n"
    "{\n"
    "    vec4 uLightPos[MAX_LIGHTS];\n" // xyz, radius
    "    vec4 uLightCol[MAX_LIGHTS];\n" // rgb * brightness, the height it fades out above
    "    vec4 uLightDir[MAX_LIGHTS];\n" // beam direction xy, width, 1 for a beam
    "};\n"
    // The lights binned in LIGHT_GRID cells a side over the lights' extent (GLRenderer::BinLights): per cell its first
    // index in uLightIndex and how many, each list in the lights' order.
    "uniform highp usampler2D uLightCell;\n"
    "uniform highp usampler2D uLightIndex;\n"
    "uniform vec4 uLightGrid;\n" // origin xy, cells per block xy
    "in vec4 vCol;\n"
    "in vec2 vUV;\n"
    "in vec3 vWorld;\n"
    "in vec4 vUnlit;\n"
    "in float vShade;\n"
    "in float vLit;\n"
    "in float vAo;\n"
    "flat in uvec2 vLights;\n"
    "flat in float vFace;\n"
    "uniform sampler3D uAoSides;\n"
    "uniform sampler3D uAoUp;\n"
    "uniform vec3 uAoGrid;\n"
    "uniform float uAo;\n"
    "uniform int uAoDebug;\n"
    "uniform highp sampler2D uSunSpans;\n"
    "uniform float uSun;\n"     // the sun's share of the day's light, 0 off
    "uniform vec3 uSunDir;\n"   // toward the sun
    "uniform vec4 uSunGrid;\n"  // the map's size, the top of its highest block
    "uniform vec3 uSunShade;\n" // the ambient light's factor in full shade
    "uniform int uSunDebug;\n"
    "#ifndef SCENE_GROUND_ONLY\n"
    "uniform float uSunGlint;\n" // SUN ON CARS: the daylight, 0 off
    "uniform float uEnvTurn;\n"  // what turns the sky's brightest part to the sun, in turns
    "uniform sampler2D uEmissive;\n"
    "uniform int uHasEmissive;\n"
    "uniform float uNight;\n"
    "uniform sampler2D uGloss;\n"
    "uniform int uHasGloss;\n"
    "uniform int uGlass;\n" // SHATTERED GLASS (P23): the car's broken glass in uGlassTex
    "uniform sampler2D uGlassTex;\n"
    "uniform float uWet;\n"
    "uniform float uBloodDry;\n" // 0 fresh, 1 at the end of the blood's stay, below 0 not blood
    "uniform float uWetLook;\n"  // WET LOOK, 1 at its 25
    "uniform sampler2D uNormal;\n"
    "uniform int uHasNormal;\n"
    "uniform sampler2D uDayEnv;\n"
    "uniform int uHasDayEnv;\n"
    "uniform int uDayReflections;\n"          // 1 CLASSIC, 2 FULL
    "uniform highp sampler2DArray uSkies;\n"  // FULL: dawn, day, dusk, night
    "uniform vec4 uSky;\n"                    // the two shown and what turns each to the sun: layer, turn, layer, turn
    "uniform float uSkyBlend;\n"
    "uniform highp sampler2DArray uWalls;\n"  // eight directions: the walls' colour and height; eight more: their glow
    "uniform int uHasWalls;\n"
    "uniform int uSpriteSpecular;\n"
    "#endif\n"
    "#ifdef SCENE_GROUND\n"
    // GROUND PHOTOS (P20): large photos lie over the map in world space. Three shader tiers eliminate dead-code register
    // pressure on pure ground tiles: SCENE_GROUND_CONST (single resolved material, no mask/map), SCENE_GROUND_PLAIN
    // (masked tile on a warp-free, soil-free block), and full (natural-material or car-park/container borders).
    "uniform highp sampler2DArray uGround;\n"
    "#ifdef SCENE_GROUND_CONST\n"
    "uniform int uGroundConst;\n"
    "uniform int uGroundOpaque;\n"
    "#else\n"
    "uniform highp sampler2D uGroundMap;\n"
    "uniform highp sampler2D uGroundMask;\n"
    "#endif\n"
    "float GroundLod(vec2 dx, vec2 dy, float scale) { return 0.5 * log2(max(max(dot(dx, dx), dot(dy, dy)), 1e-12)) + log2(float(textureSize(uGround, 0).x) * scale); }\n"
    "vec3 GroundPhoto(vec2 w, float layer, vec2 dx, vec2 dy) { return textureLod(uGround, vec3(w * 0.125, layer), GroundLod(dx, dy, 0.125)).rgb; }\n"
    "vec3 GroundCell(int cell, float layer, vec2 w, vec2 dx, vec2 dy)\n"
    "{\n"
    "    vec2 at = (vec2(float((cell - 1) & 3), float((cell - 1) >> 2)) + clamp(fract(w), 0.004, 0.996)) * 0.25;\n"
    "    return textureLod(uGround, vec3(at, layer), GroundLod(dx, dy, 0.25)).rgb;\n"
    "}\n"
    "#ifdef SCENE_GROUND_CONST\n"
    "vec3 GroundColourConst(int m, vec2 w, vec2 dx, vec2 dy)\n"
    "{\n"
    "    if (m > 2000) return GroundCell(m - 2000, 9.0, w, dx, dy);\n"
    "    if (m > 1000) return GroundCell(m - 1000, 10.0, w, dx, dy);\n"
    "    if (m > 500) return m < 517 ? GroundCell(m - 500, 11.0, w, dx, dy) : GroundCell(m - 516, 10.0, w, dx, dy);\n"
    "    if (m < 9) return GroundPhoto(w, float(m), dx, dy);\n"
    "    if (m == 10)\n"
    "    {\n"
    "        vec2 j = abs(fract(w * 2.0) - 0.5);\n"
    "        float gap = smoothstep(0.485, 0.5, max(j.x, j.y));\n"
    "        return GroundPhoto(w, 5.0, dx, dy) * 1.02 * (1.0 - 0.45 * gap);\n"
    "    }\n"
    "    vec3 road = GroundPhoto(w, 2.0, dx, dy);\n"
    "    float grey = dot(road, vec3(1.0 / 3.0));\n"
    "    vec3 c = mix(vec3(grey), road, 0.8) * 0.9;\n"
    "    if (m == 9) return c;\n"
    "    float wear = clamp((grey - 0.30) / 0.09, 0.25, 1.0);\n"
    "    vec3 paint = m == 11 ? road * 0.55 + vec3(0.392, 0.380, 0.361) : road * 0.5 + vec3(0.384, 0.282, 0.031);\n"
    "    return mix(c, paint, wear);\n"
    "}\n"
    "vec3 GroundAt(vec3 tile, vec2 uv, vec2 uvDx, vec2 uvDy, vec2 w, vec2 dx, vec2 dy)\n"
    "{\n"
    "    return GroundColourConst(uGroundConst, w, dx, dy);\n"
    "}\n"
    "#else\n"
    "ivec3 GroundMapAt(vec2 w)\n"
    "{\n"
    "    ivec2 size = textureSize(uGroundMap, 0);\n"
    "    if (size.x < 2) return ivec3(255, 0, 0);\n"
    "    vec4 m = texelFetch(uGroundMap, clamp(ivec2(floor(w * float(size.x) / 256.0)), ivec2(0), size - 1), 0);\n"
    "    return ivec3(m.rgb * 255.0 + 0.5);\n"
    "}\n"
    "vec3 GroundColour(int m, vec2 w, vec2 dx, vec2 dy, bool noSoil, int shedCell)\n"
    "{\n"
    "    if (m > 1000) return GroundCell(m - 1000, 10.0, w, dx, dy);\n"
    "    if (m > 500) return m < 517 ? GroundCell(m - 500, 11.0, w, dx, dy) : GroundCell(m - 516, 10.0, w, dx, dy);\n"
    "    if (m == 5 || m == 8)\n"
    "    {\n"
    "        if (shedCell > 0) return GroundCell(shedCell, 9.0, w, dx, dy);\n"
    "    }\n"
    "    if (m < 9)\n"
    "    {\n"
    "        vec3 c = GroundPhoto(w, float(m), dx, dy);\n"
    "#ifndef SCENE_GROUND_PLAIN\n"
    "        if (m == 3 && !noSoil)\n"
    "        {\n"
    "            float soil = 0.0;\n"
    "            for (int k = 0; k < 4; k++)\n"
    "            {\n"
    "                vec2 o = vec2(k == 0 ? 1.0 : k == 1 ? -1.0 : 0.0, k == 2 ? 1.0 : k == 3 ? -1.0 : 0.0) * 0.09;\n"
    "                soil += GroundMapAt(w + o).x < 2 ? 0.25 : 0.0;\n"
    "            }\n"
    "            c *= 1.0 - 0.28 * min(soil * 2.0, 1.0);\n"
    "        }\n"
    "#endif\n"
    "        return c;\n"
    "    }\n"
    "    if (m == 10)\n"
    "    {\n"
    "        vec2 j = abs(fract(w * 2.0) - 0.5);\n"
    "        float gap = smoothstep(0.485, 0.5, max(j.x, j.y));\n"
    "        return GroundPhoto(w, 5.0, dx, dy) * 1.02 * (1.0 - 0.45 * gap);\n"
    "    }\n"
    "    vec3 road = GroundPhoto(w, 2.0, dx, dy);\n"
    "    float grey = dot(road, vec3(1.0 / 3.0));\n"
    "    vec3 c = mix(vec3(grey), road, 0.8) * 0.9;\n"
    "    if (m == 9) return c;\n"
    "    float wear = clamp((grey - 0.30) / 0.09, 0.25, 1.0);\n"
    "    vec3 paint = m == 11 ? road * 0.55 + vec3(0.392, 0.380, 0.361) : road * 0.5 + vec3(0.384, 0.282, 0.031);\n"
    "    return mix(c, paint, wear);\n"
    "}\n"
    "#ifdef SCENE_GROUND_PLAIN\n"
    "int GroundResolveSimple(int m, ivec3 at)\n"
    "{\n"
    "    if (m == 13) return at.y > 0 ? 1000 + at.y : 255;\n"
    "    if (m < 4 || (m > 8 && m < 13))\n"
    "    {\n"
    "        if (at.z > 0) return 500 + at.z;\n"
    "        if (m < 4 && at.x < 4) return at.x;\n"
    "    }\n"
    "    return m;\n"
    "}\n"
    "vec3 GroundAt(vec3 tile, vec2 uv, vec2 uvDx, vec2 uvDy, vec2 w, vec2 dx, vec2 dy)\n"
    "{\n"
    "    ivec2 maskSize = textureSize(uGroundMask, 0);\n"
    "    vec2 maskF = vec2(maskSize);\n"
    "    ivec2 maskHi = maskSize - 1;\n"
    "    vec2 d0 = (uvDx + uvDy) * 0.25;\n"
    "    vec2 d1 = (uvDx - uvDy) * 0.25;\n"
    "    int c0 = int(texelFetch(uGroundMask, clamp(ivec2(floor((uv - d0) * maskF)), ivec2(0), maskHi), 0).r * 255.0 + 0.5);\n"
    "    int c1 = int(texelFetch(uGroundMask, clamp(ivec2(floor((uv + d1) * maskF)), ivec2(0), maskHi), 0).r * 255.0 + 0.5);\n"
    "    int c2 = int(texelFetch(uGroundMask, clamp(ivec2(floor((uv - d1) * maskF)), ivec2(0), maskHi), 0).r * 255.0 + 0.5);\n"
    "    int c3 = int(texelFetch(uGroundMask, clamp(ivec2(floor((uv + d0) * maskF)), ivec2(0), maskHi), 0).r * 255.0 + 0.5);\n"
    "    bool same = (c0 == c1 && c0 == c2 && c0 == c3);\n"
    "    if (same)\n"
    "    {\n"
    "        if (c0 == 255) return tile;\n"
    "        if (c0 == 4 || c0 == 6 || c0 == 7) return GroundPhoto(w, float(c0), dx, dy);\n"
    "    }\n"
    "    ivec3 at = GroundMapAt(w);\n"
    "    int m[4];\n"
    "    m[0] = GroundResolveSimple(c0, at);\n"
    "    if (same) return m[0] != 255 ? GroundColour(m[0], w, dx, dy, true, at.y) : tile;\n"
    "    m[1] = GroundResolveSimple(c1, at);\n"
    "    m[2] = GroundResolveSimple(c2, at);\n"
    "    m[3] = GroundResolveSimple(c3, at);\n"
    "    vec3 last = m[0] != 255 ? GroundColour(m[0], w, dx, dy, true, at.y) : tile;\n"
    "    if (m[0] == m[1] && m[0] == m[2] && m[0] == m[3]) return last;\n"
    "    vec3 sum = last;\n"
    "    for (int k = 1; k < 4; k++)\n"
    "    {\n"
    "        if (m[k] != m[k - 1]) last = m[k] != 255 ? GroundColour(m[k], w, dx, dy, true, at.y) : tile;\n"
    "        sum += last;\n"
    "    }\n"
    "    return sum * 0.25;\n"
    "}\n"
    "#else\n"
    "float GroundHash(vec2 p) { vec3 q = fract(vec3(p.xyx) * 0.1031); q += dot(q, q.yzx + 33.33); return fract((q.x + q.y) * q.z); }\n"
    "float GroundNoise(vec2 p)\n"
    "{\n"
    "    vec2 i = floor(p), f = fract(p);\n"
    "    f = f * f * (3.0 - 2.0 * f);\n"
    "    return mix(mix(GroundHash(i), GroundHash(i + vec2(1.0, 0.0)), f.x), mix(GroundHash(i + vec2(0.0, 1.0)), GroundHash(i + vec2(1.0, 1.0)), f.x), f.y) * 2.0 - 1.0;\n"
    "}\n"
    "vec2 GroundWarp(vec2 w)\n"
    "{\n"
    "    return vec2(GroundNoise(w * 3.5), GroundNoise(w * 3.5 + 71.3)) * 0.10 + vec2(GroundNoise(w * 15.0 + 13.1), GroundNoise(w * 15.0 + 47.7)) * 0.035;\n"
    "}\n"
    "int GroundClassFromMask(int m, vec2 w, vec2 warp)\n"
    "{\n"
    "    if (m == 13)\n"
    "    {\n"
    "        int cell = GroundMapAt(w).y;\n"
    "        return cell > 0 ? 1000 + cell : 255;\n"
    "    }\n"
    "    if (m < 4 || (m > 8 && m < 13))\n"
    "    {\n"
    "        ivec3 at = GroundMapAt(w + warp);\n"
    "        if (at.z > 0) return 500 + at.z;\n"
    "        if (m < 4 && at.x < 4) m = at.x;\n"
    "    }\n"
    "    return m;\n"
    "}\n"
    "vec3 GroundAt(vec3 tile, vec2 uv, vec2 uvDx, vec2 uvDy, vec2 w, vec2 dx, vec2 dy)\n"
    "{\n"
    "    ivec2 maskSize = textureSize(uGroundMask, 0);\n"
    "    vec2 maskF = vec2(maskSize);\n"
    "    ivec2 maskHi = maskSize - 1;\n"
    "    vec2 d0 = (uvDx + uvDy) * 0.25;\n"
    "    vec2 d1 = (uvDx - uvDy) * 0.25;\n"
    "    int c0 = int(texelFetch(uGroundMask, clamp(ivec2(floor((uv - d0) * maskF)), ivec2(0), maskHi), 0).r * 255.0 + 0.5);\n"
    "    int c1 = int(texelFetch(uGroundMask, clamp(ivec2(floor((uv + d1) * maskF)), ivec2(0), maskHi), 0).r * 255.0 + 0.5);\n"
    "    int c2 = int(texelFetch(uGroundMask, clamp(ivec2(floor((uv - d1) * maskF)), ivec2(0), maskHi), 0).r * 255.0 + 0.5);\n"
    "    int c3 = int(texelFetch(uGroundMask, clamp(ivec2(floor((uv + d0) * maskF)), ivec2(0), maskHi), 0).r * 255.0 + 0.5);\n"
    "    ivec2 mapSize = textureSize(uGroundMap, 0);\n"
    "    ivec4 at = mapSize.x < 2 ? ivec4(255, 0, 0, 32)\n"
    "                             : ivec4(texelFetch(uGroundMap, clamp(ivec2(floor(w * float(mapSize.x) / 256.0)), ivec2(0), mapSize - 1), 0) * 255.0 + 0.5);\n"
    "    int rMask = (at.a >> 1) & 31;\n"
    "    bool noSoil = (rMask & 3) == 0;\n"
    "    vec2 warp = GroundWarp(w);\n"
    "    int m[4];\n"
    "    m[0] = GroundClassFromMask(c0, w - (dx + dy) * 0.25, warp);\n"
    "    m[1] = GroundClassFromMask(c1, w + (dx - dy) * 0.25, warp);\n"
    "    m[2] = GroundClassFromMask(c2, w - (dx - dy) * 0.25, warp);\n"
    "    m[3] = GroundClassFromMask(c3, w + (dx + dy) * 0.25, warp);\n"
    "    vec3 last = m[0] != 255 ? GroundColour(m[0], w, dx, dy, noSoil, at.g) : tile;\n"
    "    if (m[0] == m[1] && m[0] == m[2] && m[0] == m[3]) return last;\n"
    "    vec3 sum = last;\n"
    "    for (int k = 1; k < 4; k++)\n"
    "    {\n"
    "        if (m[k] != m[k - 1]) last = m[k] != 255 ? GroundColour(m[k], w, dx, dy, noSoil, at.g) : tile;\n"
    "        sum += last;\n"
    "    }\n"
    "    return sum * 0.25;\n"
    "}\n"
    "#endif\n"
    "#endif\n"
    "#endif\n"
    "layout(location = 0) out vec4 oColor;\n"
    "layout(location = 1) out vec4 oBloom;\n"
    "layout(location = 2) out vec4 oShadow;\n"
    "#ifdef SCENE_UNLIT\n"
    "#define PIXEL_LIT false\n"
    "#else\n"
    "#define PIXEL_LIT (uPerPixel != 0 && vLit > 0.5)\n"
    "#endif\n"
    // The light i at vWorld, as LightVertex in gbh_api.cpp: a beam's into spots (and a little into gHaze), the others'
    // into acc. smoke 1: a particle (FLAG_TINTED in gbh_api.cpp), above the lights' ceilings. With SPRITE SPECULAR (P6)
    // the light's highlight on a glossy texel (normal gLightN) adds to gSpec.
    "#ifndef SCENE_GROUND_ONLY\n"
    "vec3 gLightN;\n"
    "vec3 gSheen;\n"
    "#endif\n"
    "void AddLight(int i, float smoke, inout vec3 acc, inout vec3 spots)\n"
    "{\n"
    "    vec3 d = vWorld - uLightPos[i].xyz;\n"
    "    float d2 = dot(d, d);\n"
    "    float r = uLightPos[i].w;\n"
    "    if (d2 <= r * r)\n"
    "    {\n"
    "        float dist = sqrt(d2);\n"
    "        float att = (r - dist) / max(r, 1e-6);\n"
    // As BelowCeiling in gbh_api.cpp.
    "        float below = smoke > 0.5 ? 1.0 : 1.0 - smoothstep(uLightCol[i].w, uLightCol[i].w + 0.4, vWorld.z);\n"
    "        float w_l = 0.0;\n"
    "        vec4 s = uLightDir[i];\n"
    "#ifndef SCENE_NOBEAM\n"
    "        if (s.w > 0.0)\n"
    "        {\n"
    // As Beam in gbh_api.cpp.
    "            float along = dot(d.xy, s.xy);\n"
    "            float ahead = max(along, 0.0);\n"
    "            float sigma = s.z + 0.58 * ahead;\n"
    "            float cone = exp(-ahead / (0.33 * r) - max(dot(d.xy, d.xy) - along * along, 0.0) / (2.0 * sigma * sigma));\n"
    "            float glow = exp(-dot(d.xy, d.xy) / 0.0288);\n"
    "            float beam = smoothstep(-0.02, 0.08, along) * (1.0 - smoothstep(0.7 * r, r, along)) * (cone + glow) * below;\n"
    // A little of a beam's light is added as haze, on top of lighting the texture.
    "            spots += uLightCol[i].rgb * beam;\n"
    "            gHaze += uLightCol[i].rgb * beam * 0.12;\n"
    "            w_l = beam;\n"
    "        }\n"
    "        else\n"
    "#endif\n"
    "        if (att > 0.0) { acc += uLightCol[i].rgb * att * below; w_l = att * below; }\n"
    "#ifndef SCENE_GROUND_ONLY\n"
    "        if (uSpriteSpecular != 0 && uHasGloss != 0 && gGloss.r > 0.01 && w_l > 0.0)\n"
    "        {\n"
    "            float len2 = max(dot(d, d), 1e-4);\n"
    "            vec3 L = -d * inversesqrt(len2);\n"
    "            vec3 H = normalize(L + vec3(0.0, 0.0, 1.0));\n"
    "            float ndh = max(dot(gLightN, H), 0.0);\n"
    "            float shininess = uWet >= 0.0 ? 5.0 : mix(8.0, 26.0, smoothstep(0.45, 0.96, gGloss.r));\n"
    "            float spec = pow(ndh, shininess);\n"
    // REFLECTIONS set to FULL: a broad sheen of the light's colour on the paint that faces it.
    "            if (uDayReflections == 2) gSheen += uLightCol[i].rgb * (w_l * ndh * ndh * ndh * gGloss.r);\n"
    "            gSpec += uLightCol[i].rgb * (spec * (uWet >= 0.0 ? w_l : (0.30 + 0.95 * w_l) * gGloss.r * 1.15));\n"
    "        }\n"
    "#endif\n"
    "    }\n"
    "}\n"
    "vec3 LightSum(float smoke, vec3 N)\n"
    "{\n"
    "    vec3 acc = vec3(0.0);\n"
    "    vec3 spots = vec3(0.0);\n"
    "    gHaze = vec3(0.0);\n"
    "#ifndef SCENE_GROUND_ONLY\n"
    "    gSpec = vec3(0.0);\n"
    "    gSheen = vec3(0.0);\n"
    "    gLightN = N;\n"
    "#endif\n"
    // The primitive's own list (RVertex::lights): the grid's lights that can reach it, in the same order.
    "    if (vLights.x != 0xFFFFFFFFu)\n"
    "    {\n"
    "        for (int k = 0; k < 8; k++)\n"
    "        {\n"
    "            uint b = ((k < 4 ? vLights.x : vLights.y) >> uint(8 * (k & 3))) & 255u;\n"
    "            if (b == 0u) break;\n"
    "            AddLight(int(b) - 1, smoke, acc, spots);\n"
    "        }\n"
    "#ifndef SCENE_GROUND_ONLY\n"
    "        gSpec = min(gSpec, vec3(0.95));\n"
    "#endif\n"
    "        return acc + min(spots, vec3(0.6));\n"
    "    }\n"
    "    ivec2 cell = ivec2(floor((vWorld.xy - uLightGrid.xy) * uLightGrid.zw));\n"
    "    if (any(lessThan(cell, ivec2(0))) || any(greaterThanEqual(cell, ivec2(LIGHT_GRID)))) return vec3(0.0);\n"
    "    uvec2 range = texelFetch(uLightCell, cell, 0).rg;\n"
    "    for (uint k = range.x; k < range.x + range.y; k++)\n"
    "    {\n"
    "        AddLight(int(texelFetch(uLightIndex, ivec2(int(k % uint(LIGHT_INDEX_WIDTH)), int(k / uint(LIGHT_INDEX_WIDTH))), 0).r), smoke, acc, spots);\n"
    "    }\n"
    "#ifndef SCENE_GROUND_ONLY\n"
    "    gSpec = min(gSpec, vec3(0.95));\n"
    "#endif\n"
    "    return acc + min(spots, vec3(0.6));\n" // kSpotCap in gbh_api.cpp
    "}\n"
    // The texture's alpha averaged over a square of that radius in texels; outside the texture is transparent.
    "float SoftAlpha(vec2 uv, float radius)\n"
    "{\n"
    "    vec2 texel = 1.0 / vec2(textureSize(uTex, 0).xy);\n"
    "    int n = int(clamp(ceil(radius), 1.0, 4.0));\n"
    "    vec2 stepUV = texel * (radius / float(n));\n"
    "    float sum = 0.0;\n"
    "    for (int y = -n; y <= n; y++)\n"
    "    {\n"
    "        for (int x = -n; x <= n; x++)\n"
    "        {\n"
    "            vec2 p = uv + vec2(float(x), float(y)) * stepUV;\n"
    "            vec2 inside = step(vec2(0.0), p) * step(p, vec2(1.0));\n"
    "            sum += textureLod(uTex, vec3(p, vLayer), 0.0).a * inside.x * inside.y;\n"
    "        }\n"
    "    }\n"
    "    return sum / float((2 * n + 1) * (2 * n + 1));\n"
    "}\n"
    // Occlusion's value for a face along an axis (1 to 6: +x, -x, +y, -y, +z, -z), without its blend's arithmetic.
    "float FaceOcclusion(float face)\n"
    "{\n"
    "    vec3 q = (floor(vWorld * 64.0) + 0.5) / 64.0;\n"
    "    if (face > 5.5) return 1.0;\n"
    "    if (face > 4.5) return 1.0 - uAo * textureLod(uAoUp, (vec3(q.xy, vWorld.z) * 2.0 + 0.5) / uAoGrid, 0.0).r;\n"
    "    if (face < 2.5)\n"
    "    {\n"
    "        vec4 s = textureLod(uAoSides, (vec3(vWorld.x, q.yz) * 2.0 + 0.5) / uAoGrid, 0.0);\n"
    "        return 1.0 - uAo * (face < 1.5 ? s.r : s.g);\n"
    "    }\n"
    "    vec4 s = textureLod(uAoSides, (vec3(q.x, vWorld.y, q.z) * 2.0 + 0.5) / uAoGrid, 0.0);\n"
    "    return 1.0 - uAo * (face < 3.5 ? s.b : s.a);\n"
    "}\n"
    // Ambient occlusion from the baked volumes (kAoBakeFS), per texel of the 64 per block as the tiles are drawn.
    // Slopes blend the axes they face, so that the facing's rounding never picks one axis per pixel.
    "float Occlusion(vec3 dx, vec3 dy)\n"
    "{\n"
    // vFace: the triangle's axis, as the derivatives' normal would give it (GLRenderer::DrawTriangles).
    "    if (vFace > 0.5) return FaceOcclusion(vFace);\n"
    "    vec3 n = cross(dx, dy);\n"
    "    if (dot(n, n) < 1e-24) return 1.0;\n"
    "    vec3 an = abs(n);\n"
    "    float major = max(an.x, max(an.y, an.z));\n"
    "    if (an.x + an.y + an.z - major < major * 1e-6)\n"
    "        return FaceOcclusion(an.x == major ? (n.x > 0.0 ? 1.0 : 2.0) : an.y == major ? (n.y > 0.0 ? 3.0 : 4.0) : (n.z > 0.0 ? 5.0 : 6.0));\n"
    "    vec3 a = abs(normalize(n));\n"
    "    vec3 w = a * a;\n"
    "    w *= w;\n"
    "    w *= w;\n"
    "    w /= w.x + w.y + w.z;\n"
    "    vec3 p = (floor(vWorld * 64.0) + 0.5) / 64.0;\n"
    "    float occ = 0.0;\n"
    "    if (w.z > 0.01 && n.z > 0.0) occ += w.z * textureLod(uAoUp, (vec3(p.xy, vWorld.z) * 2.0 + 0.5) / uAoGrid, 0.0).r;\n"
    "    if (w.x > 0.01)\n"
    "    {\n"
    "        vec4 s = textureLod(uAoSides, (vec3(vWorld.x, p.yz) * 2.0 + 0.5) / uAoGrid, 0.0);\n"
    "        occ += w.x * (n.x > 0.0 ? s.r : s.g);\n"
    "    }\n"
    "    if (w.y > 0.01)\n"
    "    {\n"
    "        vec4 s = textureLod(uAoSides, (vec3(p.x, vWorld.y, p.z) * 2.0 + 0.5) / uAoGrid, 0.0);\n"
    "        occ += w.y * (n.y > 0.0 ? s.b : s.a);\n"
    "    }\n"
    "    return 1.0 - uAo * occ;\n"
    "}\n"
    "#ifndef SCENE_GROUND_ONLY\n"
    // Y2K Madness: the sun's colour, #FFC890 at its lowest (12 degrees), #FFF4E0 at noon.
    "vec3 SunColour()\n"
    "{\n"
    "    return mix(vec3(1.0, 0.784, 0.565), vec3(1.0, 0.957, 0.878), smoothstep(0.21, 0.70, uSunDir.z));\n"
    "}\n"
    // SUN ON CARS (P19): the sun's highlight on a glossy surface of normal n seen from straight above: the clear coat's
    // or the glass's small sharp glint, and on paint a wide, faint glow under it in the paint's own colour (base). spread
    // is the length of the normal the mask's mipmap averaged: where it is short the surface is rough at this size, and
    // the glint wider and weaker (Toksvig), so that it does not shimmer.
    "vec3 SunHighlight(vec3 n, float spread, float gloss, float glass, vec3 base)\n"
    "{\n"
    "    float sharp = mix(90.0, 130.0, glass);\n"
    "    float soft = sharp * spread / (spread + sharp * (1.0 - spread));\n"
    "    float ndh = max(dot(n, normalize(uSunDir + vec3(0.0, 0.0, 1.0))), 0.0);\n"
    "    float tight = mix(0.95, 1.05, glass) * (1.0 + soft) / (1.0 + sharp) * pow(ndh, soft);\n"
    "    return SunColour() * gloss * (vec3(tight) + base * (0.55 * (1.0 - glass) * pow(ndh, 9.0)));\n"
    "}\n"
    // What a car's window mirrors: a smooth patch of open sky, sky its mean colour, brighter toward the sun. A tilted,
    // curved window squeezes a wide strip of the sky's picture, and its skyline swept round like a panorama as the car
    // turned.
    "vec3 DayMean()\n"
    "{\n"
    "    return (textureLod(uDayEnv, vec2(0.0, 0.25), 8.0).rgb + textureLod(uDayEnv, vec2(0.5, 0.25), 8.0).rgb) * 0.5;\n"
    "}\n"
    "vec3 GlassSky(vec3 sky, vec3 r, float sunVis)\n"
    "{\n"
    "    float sunward = uSun > 0.0 ? dot(r.xy, normalize(uSunDir.xy)) * (1.0 - uNight) : 0.0;\n"
    "    return sky * (1.0 + 0.45 * sunward * mix(0.4, 1.0, sunVis)) * mix(1.12, 0.92, clamp(r.z, 0.0, 1.0));\n"
    "}\n"
    // The window over its dark cabin c, with reflected env: two surfaces of glass send back 8 % seen square on, more at a
    // slant. The sky is several times brighter than a cabin, which the pictures' range does not hold (3.2).
    "vec3 Window(vec3 c, vec3 env, float nz, float share)\n"
    "{\n"
    "    float f = 0.08 + 0.92 * pow(1.0 - clamp(nz, 0.0, 1.0), 5.0);\n"
    "    return mix(c, min(c * 0.70 * (1.0 - f) + env * min(f * 3.2, 0.7), vec3(0.95)), share);\n"
    "}\n"
    // REFLECTIONS set to FULL (P22): what a surface of normal n mirrors to an eye straight above it. The hour's sky, as
    // much of it as is open above; below the roofs of the buildings within three blocks, their walls' mean colour in the
    // hour's light, a wall in the sun brighter than one in shade, and by night the glow of their windows and signs.
    "vec3 Mirrored(vec3 n, float sunVis, float glass)\n"
    "{\n"
    "    vec3 r = reflect(vec3(0.0, 0.0, -1.0), n);\n"
    "    float turn = abs(r.x) + abs(r.y) > 1e-5 ? atan(r.y, r.x) * 0.15915494 : 0.0;\n"
    "    float up = asin(clamp(r.z, -0.9999, 0.9999)) * 0.63661977;\n"
    "    float v = 0.5 - up * 0.5;\n"
    // Straight up the picture's columns meet: the nearer to it, the wider the read, or a flat roof shows them as wedges.
    "    float lod = clamp(1.0 - 4.0 * log2(clamp(length(r.xy), 0.05, 1.0)), 3.0, 8.0);\n"
    "    vec3 sky = textureLod(uSkies, vec3(turn + uSky.y, v, uSky.x), lod).rgb;\n"
    "    if (uSkyBlend > 0.0) sky = mix(sky, textureLod(uSkies, vec3(turn + uSky.w, v, uSky.z), lod).rgb, uSkyBlend);\n"
    "    if (glass > 0.0)\n"
    "    {\n"
    "        vec3 mean = (textureLod(uSkies, vec3(0.0, 0.25, uSky.x), 8.0).rgb + textureLod(uSkies, vec3(0.5, 0.25, uSky.x), 8.0).rgb) * 0.5;\n"
    "        if (uSkyBlend > 0.0) mean = mix(mean, (textureLod(uSkies, vec3(0.0, 0.25, uSky.z), 8.0).rgb + textureLod(uSkies, vec3(0.5, 0.25, uSky.z), 8.0).rgb) * 0.5, uSkyBlend);\n"
    "        sky = mix(sky, GlassSky(mean, r, sunVis), glass);\n"
    "    }\n"
    "    float open = uAo > 0.0 ? 1.0 - 0.7 * textureLod(uAoUp, (vWorld * 2.0 + 0.5) / uAoGrid, 0.0).r : 1.0;\n"
    "    sky *= open * mix(0.60, 1.0, sunVis);\n"
    "    if (uHasWalls == 0) return sky;\n"
    "    float at = fract(turn) * 8.0;\n"
    "    float a = floor(at);\n"
    "    float b = mod(a + 1.0, 8.0);\n"
    "    a = mod(a, 8.0);\n"
    "    float f = fract(at);\n"
    "    vec2 uv = vWorld.xy / 256.0;\n"
    "    vec4 wall = mix(textureLod(uWalls, vec3(uv, a), 0.0), textureLod(uWalls, vec3(uv, b), 0.0), f);\n"
    "    float hit = smoothstep(-0.05 - 0.20 * glass, 0.05 + 0.20 * glass, wall.a - up) * smoothstep(0.02, 0.10, wall.a);\n"
    "    if (hit <= 0.0) return sky;\n"
    "    vec3 light = uAmbient / 255.0;\n"
    "    if (uSun > 0.0)\n"
    "    {\n"
    "        vec2 to = vec2(cos(turn * 6.2831853), sin(turn * 6.2831853));\n"
    "        light *= mix(uSunShade, vec3(1.0), clamp(-dot(to, normalize(uSunDir.xy)) * 1.5, 0.0, 1.0));\n"
    "    }\n"
    "    vec3 seen = wall.rgb * light;\n"
    "    if (uNight > 0.001) seen += mix(textureLod(uWalls, vec3(uv, a + 8.0), 0.0), textureLod(uWalls, vec3(uv, b + 8.0), 0.0), f).rgb * (uNight * 2.0);\n"
    "    return mix(sky, min(seen, vec3(1.0)), hit);\n"
    "}\n"
    "#endif\n"
    // SUN SHADOWS: how much of the sun reaches the pixel, 1 in the sun, 0 in shade. The ray from just off the surface
    // toward the sun is walked column by column over the map (an exact grid walk, so no column is stepped over). Each
    // column holds its highest run of solid blocks (uSunSpans: its bottom, its top and its solidity, from SetSunVolume);
    // the length of ray inside it, times its solidity, over a width that grows with the distance, adds to the shade:
    // a ray that only grazes a roof's edge or a wall's corner shades a little, so the shade's edges are soft, the more so
    // the further the block that casts it. In the pixel's own column only a run wholly above it counts (a bridge), so
    // roofs, streets and walls do not shade themselves. The walk ends 8 blocks out or above the highest block.
    // lift (Y2K Madness): how far above its flat quad the ground is read, for a sprite's shadow.
    "float SunLight(vec3 dx, vec3 dy, float lift)\n"
    "{\n"
    "    vec3 n = cross(dx, dy);\n"
    "    n = dot(n, n) > 1e-24 ? normalize(n) : vec3(0.0, 0.0, 1.0);\n"
    "    vec3 p = vWorld + n * 0.02 + vec3(0.0, 0.0, lift);\n"
    "    vec3 d = uSunDir;\n"
    "    float reach = min(8.0, (uSunGrid.w - p.z) / d.z);\n"
    "    ivec2 c = ivec2(floor(p.xy));\n"
    "    ivec2 s = ivec2(d.x < 0.0 ? -1 : 1, d.y < 0.0 ? -1 : 1);\n"
    "    vec2 delta = 1.0 / max(abs(d.xy), vec2(1e-4));\n"
    "    vec2 f = p.xy - floor(p.xy);\n"
    "    vec2 next = vec2(d.x < 0.0 ? f.x : 1.0 - f.x, d.y < 0.0 ? f.y : 1.0 - f.y) * delta;\n"
    "    ivec2 grid = ivec2(uSunGrid.xy);\n"
    "    float t = 0.0;\n"
    "    float sum = 0.0;\n"
    "    for (int i = 0; i < 24; i++)\n"
    "    {\n"
    "        if (t >= reach || any(lessThan(c, ivec2(0))) || any(greaterThanEqual(c, grid))) break;\n"
    "        float t1 = min(min(next.x, next.y), reach);\n"
    "        vec3 span = texelFetch(uSunSpans, c, 0).rgb * 255.0;\n"
    "        if (span.z > 0.5 && (i > 0 || span.x > p.z))\n"
    "        {\n"
    "            float a = max(t, (span.x - p.z) / d.z);\n"
    "            float b = min(t1, (span.y - p.z) / d.z);\n"
    "            sum += max(b - a, 0.0) * span.z / (255.0 * (0.05 + 0.03 * t));\n"
    "            if (sum >= 1.0) break;\n"
    "        }\n"
    "        t = t1;\n"
    "        if (next.x <= next.y) { c.x += s.x; next.x += delta.x; }\n"
    "        else { c.y += s.y; next.y += delta.y; }\n"
    "    }\n"
    "    return 1.0 - clamp(sum, 0.0, 1.0);\n"
    "}\n"
    "void main()\n"
    "{\n"
    "    vec3 worldDx = vec3(0.0);\n"
    "    vec3 worldDy = vec3(0.0);\n"
    // Occlusion's blend reads them, and (Y2K Madness) SunLight's normal and the gloss and normal masks' tangents; vFace is
    // the same over the primitive and the others uniform, so its quads all take this or not.
    "#ifdef SCENE_GROUND_ONLY\n"
    "    if (vFace < 0.5 || vFace > 4.5 || uSun > 0.0)\n"
    "#else\n"
    "    if (vFace < 0.5 || uSun > 0.0 || uHasGloss != 0 || uHasNormal != 0)\n"
    "#endif\n"
    "    {\n"
    "        worldDx = dFdx(vWorld);\n"
    "        worldDy = dFdy(vWorld);\n"
    "    }\n"
    "    vec2 uvDx = dFdx(vUV);\n"
    "    vec2 uvDy = dFdy(vUV);\n"
    "    vec2 uv = vUV - (uvDx + uvDy) * uSampleShift;\n"
    "#ifndef SCENE_GROUND_ONLY\n"
    "    gGloss = vec3(0.0);\n"
    "    gSpec = vec3(0.0);\n"
    "    gSheen = vec3(0.0);\n"
    "#endif\n"
    "#ifdef SCENE_SHADOW\n"
    "    {\n"
    // A shadow takes away the ambient light and half of the lights' (as in gbh_api.cpp).
    "        float a = SoftAlpha(uv, vCol.r * 255.0 / 32.0) * vCol.a;\n"
    "        if (uPerPixel != 0 && vLit > 0.5)\n"
    "        {\n"
    "            vec3 l = min(255.0 * LightSum(0.0, vec3(0.0, 0.0, 1.0)) + uAmbient, vec3(255.0));\n"
    "            a *= 0.5 + 0.5 * min((uAmbient.r + uAmbient.g + uAmbient.b) / max(l.r + l.g + l.b, 1.0), 1.0);\n"
    "        }\n"
    // SUN SHADOWS: the ground under it may already be in a building's shade. The two are one shape of one darkness:
    // the sprite's shadow adds only what it takes beyond the shade's (the larger of the two, not their sum).
    "        if (uSun > 0.0 && vAo > 0.0 && a > 0.004)\n"
    "        {\n"
    "            float g = dot(mix(uSunShade, vec3(1.0), SunLight(worldDx, worldDy, 1.0 / 16.0)), vec3(1.0 / 3.0));\n"
    "            a = max(a - (1.0 - g), 0.0) / max(g, 0.01);\n"
    "        }\n"
    "        oColor = vec4(0.0);\n"
    "        oBloom = vec4(0.0);\n"
    "        oShadow = vec4(a);\n"
    "        return;\n"
    "    }\n"
    "#else\n"
    "#ifdef SCENE_GROUND_CONST\n"
    "    vec4 t;\n"
    "    if (uGroundOpaque != 0 && uAdditive == 0 && vFace > 4.5)\n"
    "        t = vec4(GroundColourConst(uGroundConst, vWorld.xy, worldDx.xy, worldDy.xy), 1.0);\n"
    "    else\n"
    "    {\n"
    "        t = uUseTex != 0 ? SmoothSample(uv) : vec4(1.0);\n"
    "        if (uAdditive == 0 && (vFace > 4.5 || (vFace < 0.5 && abs(normalize(cross(worldDx, worldDy) + vec3(0.0, 0.0, 1e-12)).z) > 0.5)))\n"
    "            t.rgb = GroundColourConst(uGroundConst, vWorld.xy, worldDx.xy, worldDy.xy);\n"
    "    }\n"
    "#else\n"
    "    vec4 t = uUseTex != 0 ? SmoothSample(uv) : vec4(1.0);\n"
    // Only on what faces up: a tile may be on a wall as well.
    "#ifdef SCENE_GROUND\n"
    "    if (uAdditive == 0 && (vFace > 4.5 || (vFace < 0.5 && abs(normalize(cross(worldDx, worldDy) + vec3(0.0, 0.0, 1e-12)).z) > 0.5)))\n"
    "        t.rgb = GroundAt(t.rgb, uv, uvDx, uvDy, vWorld.xy, worldDx.xy, worldDy.xy);\n"
    "#endif\n"
    "#endif\n"
    "#ifndef SCENE_GROUND_ONLY\n"
    // WET BLOOD (P18b): the highlights painted into the HD art go, or it reads as plastic (more of them stay on fresh
    // blood the higher WET LOOK is), and it dries from the game's red to a dark brown red.
    "    if (uBloodDry >= 0.0)\n"
    "    {\n"
    "        if (t.a < 0.004) discard;\n"
    "        float shine = max(min(t.g, t.b) - 0.10 * t.r, 0.0);\n"
    "        t.rgb = max(t.rgb - shine * (0.95 - uWet * min(uWetLook * 0.2, 0.8)), 0.0);\n"
    "        t.rgb = mix(t.rgb, vec3(t.r) * vec3(0.52, 0.15, 0.09), uBloodDry);\n"
    "    }\n"
    "    vec3 gNorm = vec3(0.0, 0.0, 1.0);\n"
    "    if (uHasGloss != 0)\n"
    "    {\n"
    "        gGloss = texture(uGloss, uv).rgb;\n"
    // WET BLOOD: the pool's wetness, from its age, takes the gloss with it (uWet below 0 for any other draw).
    "        if (uWet >= 0.0) gGloss.r *= uWet;\n"
    "        float det = uvDx.x * uvDy.y - uvDx.y * uvDy.x;\n"
    "        if (abs(det) > 1e-10 && gGloss.r > 0.01)\n"
    "        {\n"
    "            vec2 tU = normalize((worldDx.xy * uvDy.y - worldDy.xy * uvDx.y) / det);\n"
    "            vec2 tV = normalize((-worldDx.xy * uvDy.x + worldDy.xy * uvDx.x) / det);\n"
    "            vec2 nxy = (gGloss.gb - 0.5) * 1.50;\n"
    "            float nz = sqrt(max(1.0 - min(dot(nxy, nxy) * 0.65, 0.80), 0.20));\n"
    "            gNorm = normalize(vec3(tU * nxy.x + tV * nxy.y, nz));\n"
    "        }\n"
    "    }\n"
    // SHATTERED GLASS (P23): the glass over the car's colour (the texture's upper half), and in the lower half's red how
    // much of its gloss is left: less on a cracked pane, none in a hole.
    "    float glassKeep = 1.0;\n"
    "    if (uGlass != 0)\n"
    "    {\n"
    "        vec4 g = texture(uGlassTex, vec2(uv.x, uv.y * 0.5));\n"
    "        glassKeep = texture(uGlassTex, vec2(uv.x, uv.y * 0.5 + 0.5)).r;\n"
    "        t.rgb = mix(t.rgb, g.rgb, g.a);\n"
    "        gGloss.r *= glassKeep;\n"
    "    }\n"
    "#else\n"
    "    vec3 gNorm = vec3(0.0, 0.0, 1.0);\n"
    "#endif\n"
    "    vec4 c = vCol;\n"
    // A tinted particle is alpha blended: where its texture is transparent it changes no target.
    "    if (vLit > 1.5 && t.a == 0.0) discard;\n"
    "    float ao = uAo > 0.0 && vAo > 0.0 ? Occlusion(worldDx, worldDy) : 1.0;\n"
    // SUN SHADOWS take the sun's share of the ambient light; the sky's stays, a little bluer. Not the lights.
    "    vec3 sun = vec3(1.0);\n"
    "    float sunVis = 1.0;\n"
    "    if (uSun > 0.0 && vAo > 0.0 && uAdditive == 0 && t.a > 0.004) { sunVis = SunLight(worldDx, worldDy, 0.0); sun = mix(uSunShade, vec3(1.0), sunVis); }\n"
    "    if (PIXEL_LIT)\n"
    "    {\n"
    // Ambient occlusion takes the ambient light and a quarter of the lights' (kAoOfLights in gbh_api.cpp). A tinted
    // particle (lit 2, FLAG_TINTED) has its colour multiplied by the ambient light too, takes twice the lights (they
    // light it through, not only its surface) and may be lit up to 3 times its colour (overbright, as Quake 3's).
    "        c = vec4(min((vShade * vUnlit.rgb * 255.0 * LightSum(vLit > 1.5 ? 1.0 : 0.0, gNorm) * (vLit > 1.5 ? 2.0 : 1.0) * mix(1.0, ao, 0.25) + uAmbient * ao * sun * (1.0 - (vLit > 1.5 ? 1.0 : uUnlitAmbient) * (1.0 - vUnlit.rgb))) / 255.0, vec3(vLit > 1.5 ? 3.0 : 1.0)), vUnlit.a);\n"
    "    }\n"
    "    else\n"
    "    {\n"
    "        c.rgb *= 1.0 - (1.0 - ao) * vAo;\n"
    "        c.rgb *= sun;\n"
    "    }\n"
    "    oColor = t * c;\n"
    "    if (uAoDebug != 0 && vAo > 0.0) oColor.rgb = vec3(ao) * t.a;\n"
    // GTA2_SUN_DEBUG=1: the sun reaching each pixel in grey; 2: the world position (x, y in blocks, z in eighths).
    "    if (uSunDebug != 0 && uSunDebug < 3 && uSun > 0.0 && vAo > 0.0) oColor.rgb = (uSunDebug == 1 ? vec3(SunLight(worldDx, worldDy, 0.0)) : vec3(fract(vWorld.xy), vWorld.z / 8.0)) * t.a;\n"
    "    if (PIXEL_LIT) oColor.rgb += min(gHaze, vec3(0.3)) * t.a;\n"
    "#ifndef SCENE_GROUND_ONLY\n"
    "    vec3 emissive = vec3(0.0);\n"
    "    if (uHasEmissive != 0 && uNight > 0.001)\n"
    "    {\n"
    "        vec4 e = texture(uEmissive, uv);\n"
    "        emissive = e.rgb * e.a * uNight * t.a;\n"
    "        oColor.rgb = min(oColor.rgb + emissive, vec3(1.0));\n"
    "    }\n"
    "    float dayShare = clamp(1.0 - uNight, 0.0, 1.0);\n"
    "    bool glint = (uSunGlint > 0.001 && uHasNormal != 0 && uWet < 0.0 && uAdditive == 0);\n"
    "    vec3 glintGlow = vec3(0.0);\n"
    "    bool carLight = glint || uDayReflections == 2;\n"
    "    bool dayReflActive = (uDayReflections != 0 && uHasDayEnv != 0 && uHasNormal != 0 && uWet < 0.0 && uAdditive == 0 && (dayShare > 0.001 || uDayReflections == 2));\n"
    "    vec3 specGlow = vec3(0.0);\n"
    // WET BLOOD (P18b): a dull, wide sheen on fresh blood only, no more than about 8 % of a light's colour at WET LOOK 25
    // (a satin lift under the sun), with no sky in it and no bloom.
    "    if (uWet >= 0.0)\n"
    "    {\n"
    "        float fresh = clamp(gGloss.r / 0.12, 0.0, 1.0) * uWetLook * t.a;\n"
    "        if (fresh > 0.0)\n"
    "        {\n"
    "            vec3 sheen = min(gSpec, vec3(1.0)) * 0.08;\n"
    "            if (uSun > 0.0)\n"
    "            {\n"
    "                float ndh = max(dot(gNorm, normalize(uSunDir + vec3(0.0, 0.0, 1.0))), 0.0);\n"
    "                sheen += SunColour() * (pow(ndh, 5.0) * 0.05 * sunVis * dayShare);\n"
    "            }\n"
    "            oColor.rgb = min(oColor.rgb + sheen * fresh, vec3(1.0));\n"
    "        }\n"
    "    }\n"
    "    else if (uSpriteSpecular != 0 && uHasGloss != 0 && gGloss.r > 0.01)\n"
    "    {\n"
    "        float fresnel = pow(1.0 - clamp(gNorm.z, 0.0, 1.0), 1.35);\n"
    "        float skyGrad = clamp(0.42 + 0.58 * (-gNorm.y * 0.65 + gNorm.x * 0.35), 0.0, 1.0);\n"
    "        float glassMask = smoothstep(0.58, 0.95, gGloss.r);\n"
    "        float nightTintShare = dayReflActive ? (1.0 - dayShare) : 1.0;\n"
    "        if (uDayReflections == 2) nightTintShare = 0.0;\n"
    "        vec3 skyTint = (uAmbient / 255.0) * gGloss.r * (0.04 + 0.38 * fresnel * skyGrad + 0.24 * glassMask * skyGrad) * t.a * nightTintShare;\n"
    "        specGlow = gSpec * t.a;\n"
    "        if (uDayReflections == 2) specGlow = min(gSpec + min(gSheen * 0.35, vec3(0.22)), vec3(0.95)) * t.a;\n"
    "        oColor.rgb = min(oColor.rgb + specGlow + skyTint, vec3(1.0));\n"
    "    }\n"
    // CLASSIC (P14) alone, kept as it was but for the windows and the sky straight up.
    "    if (dayReflActive && !carLight)\n"
    "    {\n"
    "        vec4 nSample = texture(uNormal, uv);\n"
    "        float nCov = nSample.a;\n"
    "        float glossW = (uHasGloss != 0) ? gGloss.r : (nCov * 0.72);\n"
    "        if (uGlass != 0 && uHasGloss == 0) glossW *= glassKeep;\n"
    "        float detN = uvDx.x * uvDy.y - uvDx.y * uvDy.x;\n"
    "        if (nCov > 0.05 && glossW > 0.01 && abs(detN) > 1e-10)\n"
    "        {\n"
    "            vec2 tU = normalize((worldDx.xy * uvDy.y - worldDy.xy * uvDx.y) / detN);\n"
    "            vec2 tV = normalize((-worldDx.xy * uvDy.x + worldDy.xy * uvDx.x) / detN);\n"
    "            vec2 nxy = (nSample.xy - vec2(128.0 / 255.0)) * (255.0 / 127.0);\n"
    "            float nz = max((nSample.z - 128.0 / 255.0) * (255.0 / 127.0), 0.05);\n"
    "            vec3 worldN = normalize(vec3(tU * nxy.x + tV * nxy.y, nz));\n"
    "            vec3 refl = reflect(vec3(0.0, 0.0, -1.0), worldN);\n"
    "            float az = (abs(refl.x) + abs(refl.y) > 1e-5) ? atan(refl.y, refl.x) : 0.0;\n"
    "            float envU = az * 0.15915494 + 0.5 + vWorld.x * 0.065 + vWorld.y * 0.045;\n"
    "            float envV = 0.5 - asin(clamp(refl.z, -0.9999, 0.9999)) * 0.31830989;\n"
    "            vec3 envCol = textureLod(uDayEnv, vec2(envU, envV), clamp(-4.0 * log2(clamp(length(refl.xy), 0.05, 1.0)), 0.60, 8.0)).rgb;\n"
    "            float fresnel = 0.52 + 0.48 * pow(1.0 - clamp(worldN.z, 0.0, 1.0), 1.25);\n"
    "            float glass = smoothstep(0.58, 0.95, glossW);\n"
    "            float mixW = clamp(glossW * (0.40 + 0.36 * glass) * fresnel * dayShare * nCov, 0.0, 0.72);\n"
    "            float sheenStr = glossW * (0.14 + 0.16 * glass) * fresnel * dayShare * nCov * t.a;\n"
    "            vec3 bare = oColor.rgb;\n"
    "            float basePeak = max(oColor.r, max(oColor.g, oColor.b));\n"
    "            float headroom = max(0.95 - basePeak, 0.0);\n"
    "            vec3 mixed = mix(oColor.rgb, envCol, mixW);\n"
    "            vec3 sheen = min(envCol * sheenStr, vec3(headroom * 0.75));\n"
    "            vec3 cap = max(oColor.rgb, vec3(0.95));\n"
    "            oColor.rgb = min(mixed + sheen, cap);\n"
    "            if (glass > 0.0) oColor.rgb = mix(oColor.rgb, Window(bare, GlassSky(DayMean(), refl, 1.0) * t.a, worldN.z, dayShare * nCov), glass);\n"
    "        }\n"
    "    }\n"
    // SUN ON CARS (P19) and FULL (P22).
    "    else if ((dayReflActive || glint) && t.a > 0.004)\n"
    "    {\n"
    "        vec4 nSample = texture(uNormal, uv);\n"
    "        float nCov = nSample.a;\n"
    "        float glossW = (uHasGloss != 0) ? gGloss.r : (nCov * 0.72);\n"
    "        if (uGlass != 0 && uHasGloss == 0) glossW *= glassKeep;\n"
    "        float detN = uvDx.x * uvDy.y - uvDx.y * uvDy.x;\n"
    "        if (nCov > 0.05 && glossW > 0.01 && abs(detN) > 1e-10)\n"
    "        {\n"
    "            vec2 tU = normalize((worldDx.xy * uvDy.y - worldDy.xy * uvDx.y) / detN);\n"
    "            vec2 tV = normalize((-worldDx.xy * uvDy.x + worldDy.xy * uvDx.x) / detN);\n"
    "            vec2 nxy = (nSample.xy - vec2(128.0 / 255.0)) * (255.0 / 127.0);\n"
    "            float nz = max((nSample.z - 128.0 / 255.0) * (255.0 / 127.0), 0.05);\n"
    "            vec3 worldN = normalize(vec3(tU * nxy.x + tV * nxy.y, nz));\n"
    "            float glass = smoothstep(0.58, 0.95, glossW);\n"
    // A window's glint is so sharp that it would show the mask's 8 bit steps as dots: its normal is read smoothed (and its length, which the same steps change, not at all).
    "            if (glass > 0.9)\n"
    "            {\n"
    "                vec3 g = (textureLod(uNormal, uv, 2.0).xyz - vec3(128.0 / 255.0)) * (255.0 / 127.0);\n"
    "                worldN = normalize(vec3(tU * g.x + tV * g.y, max(g.z, 0.05)));\n"
    "            }\n"
    "            bool full = uDayReflections == 2;\n"
    "            if (dayReflActive)\n"
    "            {\n"
    // FULL is on by night too, where its sky and walls are dark.
    "            float reflShare = full ? mix(0.55, 1.0, dayShare) : dayShare;\n"
    "            vec3 refl = reflect(vec3(0.0, 0.0, -1.0), worldN);\n"
    "            float az = (abs(refl.x) + abs(refl.y) > 1e-5) ? atan(refl.y, refl.x) : 0.0;\n"
    // With SUN ON CARS the sky stands still: its brightest part is where the sun is, and a car in shade mirrors less.
    "            float envU = az * 0.15915494 + 0.5 + (glint ? uEnvTurn : vWorld.x * 0.065 + vWorld.y * 0.045);\n"
    "            float envV = 0.5 - asin(clamp(refl.z, -0.9999, 0.9999)) * 0.31830989;\n"
    "            vec3 envCol = full ? Mirrored(worldN, sunVis, glass) : textureLod(uDayEnv, vec2(envU, envV), clamp(1.0 - 4.0 * log2(clamp(length(refl.xy), 0.05, 1.0)), 3.0, 8.0)).rgb;\n"
    "            if (!full && glass > 0.0) envCol = mix(envCol, GlassSky(DayMean(), refl, sunVis), glass);\n"
    "            if (glint && !full) envCol *= mix(0.60, 1.0, sunVis);\n"
    "            float fresnel = 0.52 + 0.48 * pow(1.0 - clamp(worldN.z, 0.0, 1.0), 1.25);\n"
    "            vec3 bare = oColor.rgb;\n"
    "            float mixW = clamp(glossW * (0.40 + 0.04 * glass) * fresnel * reflShare * nCov, 0.0, 0.72);\n"
    "            float sheenStr = glossW * (0.12 - 0.05 * glass) * fresnel * reflShare * nCov * t.a;\n"
    "            float basePeak = max(oColor.r, max(oColor.g, oColor.b));\n"
    "            float headroom = max(0.95 - basePeak, 0.0);\n"
    "            vec3 mixed = mix(oColor.rgb, envCol, mixW);\n"
    "            vec3 sheen = min(envCol * sheenStr, vec3(headroom * 0.75));\n"
    "            vec3 cap = max(oColor.rgb, vec3(0.95));\n"
    "            oColor.rgb = min(mixed + sheen, cap);\n"
    "            if (glass > 0.0) oColor.rgb = mix(oColor.rgb, Window(bare, envCol * t.a, worldN.z, reflShare * nCov), glass);\n"
    "            }\n"
    "            if (glint && sunVis > 0.0)\n"
    "            {\n"
    // Added to what is left below white, so that white paint and chrome keep their shape.
    "                vec3 light = min(SunHighlight(worldN, glass > 0.9 ? 1.0 : min(length(vec3(nxy, nSample.z * 2.0 - 1.0)), 1.0), glossW, glass, oColor.rgb), vec3(1.0)) * (uSunGlint * sunVis * nCov * t.a);\n"
    "                oColor.rgb += light * max(vec3(0.97) - oColor.rgb, vec3(0.0));\n"
    "                glintGlow = max(light - 0.35, vec3(0.0)) * 0.20;\n"
    "            }\n"
    "        }\n"
    "    }\n"
    "    oShadow = vec4(0.0, 0.0, 0.0, oColor.a);\n"
    // With a shadow mask, additive draws blend with (1, 1 - alpha): no alpha keeps them additive, and the
    // mask is lightened by their brightness, as a shadow under them would have been.
    "    if (uAdditive == 2)\n"
    "    {\n"
    "        oShadow.a = max(oColor.r, max(oColor.g, oColor.b));\n"
    "        oColor.a = 0.0;\n"
    "    }\n"
    "    oBloom = uAdditive != 0 ? oColor : vec4(emissive * 0.55 + specGlow * 0.45 + glintGlow, oColor.a);\n"
    "#else\n"
    "    oShadow = vec4(0.0, 0.0, 0.0, oColor.a);\n"
    "    if (uAdditive == 2)\n"
    "    {\n"
    "        oShadow.a = max(oColor.r, max(oColor.g, oColor.b));\n"
    "        oColor.a = 0.0;\n"
    "    }\n"
    "    oBloom = uAdditive != 0 ? oColor : vec4(0.0, 0.0, 0.0, oColor.a);\n"
    "#endif\n"
    "#endif\n"
    "}\n";

// Fullscreen triangle; also composites the CPU surface (alpha 0 where the game did not write).
const char* kPresentVS =
    "out vec2 vUV;\n"
    "void main()\n"
    "{\n"
    "    vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);\n"
    "    vUV = p;\n"
    "    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);\n"
    "}\n";

const char* kPresentFS =
    "uniform sampler2D uTex;\n"
    "uniform vec3 uGamma;\n"
    "uniform int uFlipY;\n"
    "in vec2 vUV;\n"
    "layout(location = 0) out vec4 oColor;\n"
    "layout(location = 2) out vec4 oShadow;\n"
    "void main()\n"
    "{\n"
    "    vec2 uv = uFlipY != 0 ? vec2(vUV.x, 1.0 - vUV.y) : vUV;\n"
    "    vec4 c = texture(uTex, uv);\n"
    "    if (uGamma != vec3(1.0)) c.rgb = pow(c.rgb, 1.0 / uGamma);\n"
    "    oColor = c;\n"
    "    oShadow = vec4(0.0, 0.0, 0.0, c.a);\n"
    "}\n";

// Bloom: 4x4 box downsample (four bilinear taps), separable 9 tap gaussian, additive compose.
const char* kDownFS =
    "uniform sampler2D uTex;\n"
    "uniform vec2 uTexel;\n"
    "in vec2 vUV;\n"
    "out vec4 oColor;\n"
    "void main()\n"
    "{\n"
    "    oColor = 0.25 * (texture(uTex, vUV + uTexel * vec2(-1.0, -1.0)) + texture(uTex, vUV + uTexel * vec2(1.0, -1.0)) +\n"
    "                     texture(uTex, vUV + uTexel * vec2(-1.0, 1.0)) + texture(uTex, vUV + uTexel * vec2(1.0, 1.0)));\n"
    "}\n";

const char* kBlurFS =
    "uniform sampler2D uTex;\n"
    "uniform vec2 uStep;\n"
    "in vec2 vUV;\n"
    "out vec4 oColor;\n"
    "void main()\n"
    "{\n"
    "    const float w[5] = float[](0.227027, 0.1945946, 0.1216216, 0.054054, 0.016216);\n"
    "    vec4 c = texture(uTex, vUV) * w[0];\n"
    "    for (int i = 1; i < 5; i++)\n"
    "    {\n"
    "        c += (texture(uTex, vUV + uStep * float(i)) + texture(uTex, vUV - uStep * float(i))) * w[i];\n"
    "    }\n"
    "    oColor = c;\n"
    "}\n";

// The finished frame in one pass, as it is presented: the soft shadow mask, then the bloom, then the gamma.
const char* kComposeFS =
    "uniform sampler2D uTex;\n"
    "uniform sampler2D uBloom;\n"
    "uniform sampler2D uShadow;\n"
    "uniform float uIntensity;\n" // 0 without bloom
    "uniform int uShadows;\n"
    "uniform vec3 uGamma;\n"
    "uniform int uFlipY;\n"
    "in vec2 vUV;\n"
    "out vec4 oColor;\n"
    "void main()\n"
    "{\n"
    "    vec2 uv = uFlipY != 0 ? vec2(vUV.x, 1.0 - vUV.y) : vUV;\n"
    "    vec3 c = texture(uTex, uv).rgb;\n"
    "    if (uShadows != 0) c *= 1.0 - texture(uShadow, uv).r;\n"
    "    if (uIntensity > 0.0) c = min(c + texture(uBloom, uv).rgb * (uIntensity * 2.0), vec3(1.0));\n"
    "    if (uGamma != vec3(1.0)) c = pow(c, 1.0 / uGamma);\n"
    "    oColor = vec4(c, 1.0);\n"
    "}\n";

// Ambient occlusion baked on a grid of half blocks, one z slice per draw: for each axis facing, how solid the map is
// on a ring of half a block round the point half a block out (never its own block): 0.5 on a wall's contact line,
// 0.75 in an inner corner, nothing a block away.
const char* kAoBakeFS =
    "uniform sampler3D uOcc;\n"
    "uniform vec3 uOccScale;\n"
    "uniform float uZ;\n"
    "layout(location = 0) out vec4 oSides;\n"
    "layout(location = 1) out vec4 oUp;\n"
    // How solid the map is at a point, trilinear between block centres.
    "float Solid(vec3 p)\n"
    "{\n"
    "    return textureLod(uOcc, p * uOccScale, 0.0).r;\n"
    "}\n"
    "float Occlusion(vec3 p, vec3 n, vec3 t1, vec3 t2)\n"
    "{\n"
    "    const vec2 ring[8] = vec2[](vec2(0.92388, 0.38268), vec2(0.38268, 0.92388), vec2(-0.38268, 0.92388), vec2(-0.92388, 0.38268),\n"
    "                                vec2(-0.92388, -0.38268), vec2(-0.38268, -0.92388), vec2(0.38268, -0.92388), vec2(0.92388, -0.38268));\n"
    "    float sum = 0.0;\n"
    "    for (int k = 0; k < 8; k++)\n"
    "    {\n"
    "        sum += Solid(p + n * 0.5 + (t1 * ring[k].x + t2 * ring[k].y) * 0.5);\n"
    "    }\n"
    "    return sum * 0.125;\n"
    "}\n"
    "void main()\n"
    "{\n"
    "    vec3 p = vec3(floor(gl_FragCoord.xy), uZ) * 0.5;\n"
    "    vec3 x = vec3(1.0, 0.0, 0.0), y = vec3(0.0, 1.0, 0.0), z = vec3(0.0, 0.0, 1.0);\n"
    "    oSides = vec4(Occlusion(p, x, y, z), Occlusion(p, -x, y, z), Occlusion(p, y, x, z), Occlusion(p, -y, x, z));\n"
    "    oUp = vec4(Occlusion(p, z, x, y));\n"
    "}\n";

const s32 kMaxBatchVerts = 6 * 4096;
const s32 kMaxLights = 256;
// Ambient occlusion textures' units (0 is the batch's texture, 1 the bloom's): the baked sides and up volumes, and
// the map's blocks they are baked from.
const s32 kAoSidesUnit = 2;
const s32 kAoUpUnit = 3;
const s32 kOcclusionUnit = 4;
// The light grid's (BinLights): cells a side, its two textures' units, the index texture's width.
const s32 kLightGrid = 32;
const s32 kLightCellUnit = 5;
const s32 kLightIndexUnit = 6;
const s32 kEmissiveUnit = 7;
const s32 kGlossUnit = 8;
const s32 kNormalUnit = 9;
const s32 kDayEnvUnit = 10;
// SUN SHADOWS: the map's blocks (SetSunVolume).
const s32 kSunUnit = 11;
const s32 kLightIndexWidth = 1024;
// The soft shadow mask's unit in the final pass (kComposeFS). Y2K Madness: 12, past the scene program's units 0 to 11, so
// that the mask (the scene target's attachment 2) is never left bound on a unit the scene program samples.
const s32 kComposeShadowUnit = 12;
// REFLECTIONS set to FULL (UploadSkies, SetWalls).
const s32 kSkyUnit = 13;
const s32 kWallUnit = 14;
const s32 kGlassUnit = 15;
// GROUND PHOTOS (P20). The scene program must stay within 16 units (OpenGL 3.3 and ES 3.0 grant no more). 1 and 4 are
// free in it: Compose binds its own sampler on 1, the occlusion bake clears 4's. 15 is shared with another sampler2D
// that no map tile uses (cars' shattered glass).
const s32 kGroundUnit = 1;
const s32 kGroundMapUnit = 4;
const s32 kGroundMaskUnit = 15;
const u32 kStateMipmap = 1u << 31;      // the batch's texture has mip levels and is filtered
const u32 kStateUnlit = 1u << 30;       // no per pixel lighting (RVertex::lit 0): the enhanced program without it
const u32 kStateNoBeam = 1u << 29;      // per pixel lighting without beams in RVertex::lights: the program without them
const u32 kStateGroundConst = 1u << 28; // pure ground tile, single resolved material (no mask/map)
const u32 kStateGroundPlain = 1u << 27; // pure ground tile, masked on warp-free/soil-free block
const u32 kStateGroundFull = 1u << 26;  // pure ground tile, ragged-line or soil border block
const u32 kStateGroundAny = kStateGroundConst | kStateGroundPlain | kStateGroundFull;

const GLenum kTextureMaxAnisotropy = 0x84FE;
const GLenum kMaxTextureMaxAnisotropy = 0x84FF;

// kSceneFS's vFace for a triangle: 1 to 6 for +x, -x, +y, -y, +z, -z when its world corners lie in a plane across that
// axis, signed as the normal the shader takes from its screen derivatives (cross(dFdx, dFdy)); 0 otherwise. A
// projection keeps or flips a triangle's winding as a whole, so the sign is the world winding's times the screen's.
f32 AxisFace(const RVertex* pTri)
{
    const f32 sx1 = pTri[1].x - pTri[0].x, sy1 = pTri[1].y - pTri[0].y;
    const f32 sx2 = pTri[2].x - pTri[0].x, sy2 = pTri[2].y - pTri[0].y;
    const f32 screen = sx1 * sy2 - sy1 * sx2;
    const f32 x1 = pTri[1].wx - pTri[0].wx, y1 = pTri[1].wy - pTri[0].wy, z1 = pTri[1].wz - pTri[0].wz;
    const f32 x2 = pTri[2].wx - pTri[0].wx, y2 = pTri[2].wy - pTri[0].wy, z2 = pTri[2].wz - pTri[0].wz;
    const f32 across[3] = {y1 * z2 - z1 * y2, z1 * x2 - x1 * z2, x1 * y2 - y1 * x2};
    if (screen == 0.0f)
    {
        return 0.0f;
    }
    for (int axis = 0; axis < 3; axis++)
    {
        if (across[axis] != 0.0f && across[(axis + 1) % 3] == 0.0f && across[(axis + 2) % 3] == 0.0f)
        {
            return (f32)(axis * 2 + ((across[axis] > 0.0f) == (screen > 0.0f) ? 1 : 2));
        }
    }
    return 0.0f;
}

// A mip level from the one above it: 2x2 boxes, edges clamped. With alpha, transparent texels lend
// no colour, and fully transparent ones take their neighbours' so filtering adds no dark fringe.
void Downsample(const u32* src, s32 sw, s32 sh, u32* dst, s32 dw, s32 dh, bool alpha)
{
    for (s32 y = 0; y < dh; y++)
    {
        const s32 ys[2] = {2 * y < sh ? 2 * y : sh - 1, 2 * y + 1 < sh ? 2 * y + 1 : sh - 1};
        for (s32 x = 0; x < dw; x++)
        {
            const s32 xs[2] = {2 * x < sw ? 2 * x : sw - 1, 2 * x + 1 < sw ? 2 * x + 1 : sw - 1};
            u32 sum[3] = {0, 0, 0}, weighted[3] = {0, 0, 0}, a = 0;
            for (int i = 0; i < 4; i++)
            {
                const u32 c = src[(size_t)ys[i >> 1] * sw + xs[i & 1]];
                const u32 ca = c >> 24;
                for (int k = 0; k < 3; k++)
                {
                    const u32 v = (c >> (8 * k)) & 0xFF;
                    sum[k] += v;
                    weighted[k] += v * ca;
                }
                a += ca;
            }
            u32 out = ((a + 2) / 4) << 24;
            for (int k = 0; k < 3; k++)
            {
                const u32 v = alpha && a ? (weighted[k] + a / 2) / a : (sum[k] + 2) / 4;
                out |= v << (8 * k);
            }
            dst[(size_t)y * dw + x] = out;
        }
    }
    if (!alpha)
    {
        return;
    }
    static std::vector<u32> sCopy;
    sCopy.assign(dst, dst + (size_t)dw * dh);
    for (s32 y = 0; y < dh; y++)
    {
        for (s32 x = 0; x < dw; x++)
        {
            if (sCopy[(size_t)y * dw + x] >> 24)
            {
                continue;
            }
            u32 weighted[3] = {0, 0, 0}, a = 0;
            for (s32 ny = y - 1; ny <= y + 1; ny++)
            {
                for (s32 nx = x - 1; nx <= x + 1; nx++)
                {
                    if (nx < 0 || ny < 0 || nx >= dw || ny >= dh)
                    {
                        continue;
                    }
                    const u32 c = sCopy[(size_t)ny * dw + nx];
                    const u32 ca = c >> 24;
                    for (int k = 0; k < 3; k++)
                    {
                        weighted[k] += ((c >> (8 * k)) & 0xFF) * ca;
                    }
                    a += ca;
                }
            }
            if (a)
            {
                dst[(size_t)y * dw + x] = ((weighted[0] + a / 2) / a) | (((weighted[1] + a / 2) / a) << 8) | (((weighted[2] + a / 2) / a) << 16);
            }
        }
    }
}
} // namespace

GLRenderer::GLRenderer()
    : mReady(false), mLogicalW(640), mLogicalH(480), mTargetW(640), mTargetH(480), mDrawableW(0), mDrawableH(0), mFbo(0), mFboTex(0), mBloomSrcTex(0), mShadowTex(0), mPostFbo(0), mPostTex(0), mBlurW(0),
      mBlurH(0), mTargetsTrueColour(false), mTargetsBloom(false), mTargetsShadows(false), mPostValid(false), mFrameFence(0), mMsFbo(0), mTargetsSamples(0), mMaxSamples(0), mProgram(0), mPresentProgram(0),
      mDownProgram(0), mBlurProgram(0), mComposeProgram(0), mVao(0), mVbo(0), mLightUbo(0), mSamplerNearest(0), mSamplerLinear(0),
      mSamplerMip(0), mMaxAnisotropy(1.0f), mWhiteTex(0), mSurfaceTex(0), mSurfaceW(0), mSurfaceH(0), mBatchTex(0), mBatchState(0), mAppliedState(0), mStateValid(false),
      mOffsetX(0.5f - 1.0f / 2048.0f), mOffsetY(0.5f - 1.0f / 2048.0f), mSampleShift(1.0f / 1024.0f), mNumLights(0),
      mAmbient{255.0f, 255.0f, 255.0f}, mUnlitAmbient(0.0f), mOccTex(0), mAoTex{0, 0}, mAoFbo(0), mAoGrid{1, 1, 1}, mAoStrength(0.0f),
      mAoBakeProgram(0), mUniBakeOccScale(-1), mUniBakeZ(-1), mDrawCalls(0), mUploads(0), mVertices(0)
{
    memset(mScene, 0, sizeof(mScene));
    mClipping = false;
    mActiveScene = 0;
    memset(&gl, 0, sizeof(gl));
    mGamma[0] = mGamma[1] = mGamma[2] = 1.0f;
    mBlurFbo[0] = mBlurFbo[1] = 0;
    mBlurTex[0] = mBlurTex[1] = 0;
    mMsColour[0] = mMsColour[1] = mMsColour[2] = 0;
}

GLRenderer::~GLRenderer()
{
    Shutdown();
}

// The shaders are GLSL ES 3.00 (OpenGL ES 3.0, WebGL2) and GLSL 3.30 alike; only the first line differs.
GLuint GLRenderer::CompileProgram(const char* vs, const char* fs, const char** ppError)
{
    static char log[1024];
    const char* version = reinterpret_cast<const char*>(gl.glGetString(GL_VERSION));
    const char* header = (version && strncmp(version, "OpenGL ES", 9) == 0)
        ? "#version 300 es\nprecision highp float;\nprecision highp int;\nprecision highp sampler3D;\nprecision highp sampler2DArray;\n"
        : "#version 330 core\n";
    GLuint shaders[2];
    const char* srcs[2] = {vs, fs};
    const GLenum types[2] = {GL_VERTEX_SHADER, GL_FRAGMENT_SHADER};
    for (int i = 0; i < 2; i++)
    {
        shaders[i] = gl.glCreateShader(types[i]);
        const char* parts[2] = {header, srcs[i]};
        gl.glShaderSource(shaders[i], 2, parts, NULL);
        gl.glCompileShader(shaders[i]);
        GLint ok = 0;
        gl.glGetShaderiv(shaders[i], GL_COMPILE_STATUS, &ok);
        if (!ok)
        {
            gl.glGetShaderInfoLog(shaders[i], sizeof(log), NULL, log);
            *ppError = log;
            for (int j = 0; j <= i; j++)
            {
                gl.glDeleteShader(shaders[j]);
            }
            return 0;
        }
    }
    GLuint prog = gl.glCreateProgram();
    gl.glAttachShader(prog, shaders[0]);
    gl.glAttachShader(prog, shaders[1]);
    gl.glLinkProgram(prog);
    gl.glDeleteShader(shaders[0]);
    gl.glDeleteShader(shaders[1]);
    GLint ok = 0;
    gl.glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok)
    {
        gl.glGetProgramInfoLog(prog, sizeof(log), NULL, log);
        *ppError = log;
        gl.glDeleteProgram(prog);
        return 0;
    }
    return prog;
}

// The enhanced scene program and its variants (mScene from kSceneEnhanced) with as many lights as the driver takes, up
// to kMaxLights: the lights' uniform block within GL_MAX_UNIFORM_BLOCK_SIZE, else within the fragment uniforms (some
// translators count the block there), else fewer again. Returns the enhanced one, 0 if any fails: mLightsError says why.
GLuint GLRenderer::CompileSceneProgram()
{
    GLint blockBytes = 16384;
    GLint fragmentVectors = 224;
    gl.glGetIntegerv(GL_MAX_UNIFORM_BLOCK_SIZE, &blockBytes);
    gl.glGetIntegerv(GL_MAX_FRAGMENT_UNIFORM_VECTORS, &fragmentVectors);
    // Each light is 3 vec4s; the scene program's other uniforms take about 32 vectors.
    const s32 byBlock = blockBytes / 48;
    const s32 byVectors = (fragmentVectors - 32) / 3;
    s32 tries[8];
    s32 numTries = 0;
    tries[numTries++] = byBlock < kMaxLights ? byBlock : kMaxLights;
    for (s32 n = byVectors < tries[0] ? byVectors : tries[0] / 2; n >= 8 && numTries < 8; n /= 2)
    {
        tries[numTries++] = n;
    }
    for (s32 i = 0; i < numTries; i++)
    {
        const std::string fs = "#define MAX_LIGHTS " + std::to_string(tries[i]) + "\n#define LIGHT_GRID " +
                               std::to_string(kLightGrid) + "\n#define LIGHT_INDEX_WIDTH " + std::to_string(kLightIndexWidth) +
                               "\n" + kSceneFS;
        const char* pError = "";
        static const char* const kDefines[kSceneCount] = {
            "",
            "",
            "#define SCENE_SHADOW\n",
            "#define SCENE_UNLIT\n",
            "#define SCENE_NOBEAM\n",
            "#define SCENE_GROUND\n#define SCENE_GROUND_ONLY\n#define SCENE_GROUND_CONST\n",
            "#define SCENE_UNLIT\n#define SCENE_GROUND\n#define SCENE_GROUND_ONLY\n#define SCENE_GROUND_CONST\n",
            "#define SCENE_NOBEAM\n#define SCENE_GROUND\n#define SCENE_GROUND_ONLY\n#define SCENE_GROUND_CONST\n",
            "#define SCENE_GROUND\n#define SCENE_GROUND_ONLY\n#define SCENE_GROUND_PLAIN\n",
            "#define SCENE_UNLIT\n#define SCENE_GROUND\n#define SCENE_GROUND_ONLY\n#define SCENE_GROUND_PLAIN\n",
            "#define SCENE_NOBEAM\n#define SCENE_GROUND\n#define SCENE_GROUND_ONLY\n#define SCENE_GROUND_PLAIN\n",
            "#define SCENE_GROUND\n#define SCENE_GROUND_ONLY\n",
            "#define SCENE_UNLIT\n#define SCENE_GROUND\n#define SCENE_GROUND_ONLY\n",
            "#define SCENE_NOBEAM\n#define SCENE_GROUND\n#define SCENE_GROUND_ONLY\n"};
        s32 built = kSceneEnhanced;
        while (built < kSceneCount && (mScene[built].mId = CompileProgram(kSceneVS, (kDefines[built] + fs).c_str(), &pError)) != 0)
        {
            built++;
        }
        if (built == kSceneCount)
        {
            mMaxLights = tries[i];
            return mScene[kSceneEnhanced].mId;
        }
        for (s32 k = kSceneEnhanced; k < built; k++)
        {
            gl.glDeleteProgram(mScene[k].mId);
            mScene[k].mId = 0;
        }
        mLightsError = pError;
    }
    mMaxLights = 0;
    return 0;
}

bool GLRenderer::Init(GLFuncs::Loader loader, const char** ppError)
{
    const char* missing = gl.Load(loader);
    if (missing)
    {
        *ppError = missing;
        return false;
    }

    mScene[0].mId = CompileProgram(kFaithfulVS, kFaithfulFS, ppError);
    mProgram = mScene[0].mId ? CompileSceneProgram() : 0;
    // Without it, the original's rendering: no per pixel lighting, bloom, soft shadows or ambient occlusion.
    for (s32 i = kSceneEnhanced; !mProgram && i < kSceneCount; i++)
    {
        mScene[i].mId = mScene[0].mId;
    }
    mPresentProgram = mScene[0].mId ? CompileProgram(kPresentVS, kPresentFS, ppError) : 0;
    mDownProgram = mPresentProgram ? CompileProgram(kPresentVS, kDownFS, ppError) : 0;
    mBlurProgram = mDownProgram ? CompileProgram(kPresentVS, kBlurFS, ppError) : 0;
    mComposeProgram = mBlurProgram ? CompileProgram(kPresentVS, kComposeFS, ppError) : 0;
    mAoBakeProgram = mComposeProgram ? CompileProgram(kPresentVS, kAoBakeFS, ppError) : 0;
    if (!mAoBakeProgram)
    {
        return false;
    }
    for (int i = 0; i < kSceneCount; i++)
    {
        SceneProgram& sp = mScene[i];
        sp.mScale = gl.glGetUniformLocation(sp.mId, "uScale");
        sp.mOffset = gl.glGetUniformLocation(sp.mId, "uOffset");
        sp.mUseTex = gl.glGetUniformLocation(sp.mId, "uUseTex");
        sp.mSampleShift = gl.glGetUniformLocation(sp.mId, "uSampleShift");
        sp.mSmooth = gl.glGetUniformLocation(sp.mId, "uSmooth");
        sp.mAdditive = gl.glGetUniformLocation(sp.mId, "uAdditive");
        sp.mPerPixel = gl.glGetUniformLocation(sp.mId, "uPerPixel");
        sp.mNumLights = gl.glGetUniformLocation(sp.mId, "uNumLights");
        sp.mAmbient = gl.glGetUniformLocation(sp.mId, "uAmbient");
        sp.mUnlitAmbient = gl.glGetUniformLocation(sp.mId, "uUnlitAmbient");
        sp.mLightGrid = gl.glGetUniformLocation(sp.mId, "uLightGrid");
        sp.mAoGrid = gl.glGetUniformLocation(sp.mId, "uAoGrid");
        sp.mAo = gl.glGetUniformLocation(sp.mId, "uAo");
        sp.mAoDebug = gl.glGetUniformLocation(sp.mId, "uAoDebug");
        sp.mHasEmissive = gl.glGetUniformLocation(sp.mId, "uHasEmissive");
        sp.mHasGloss = gl.glGetUniformLocation(sp.mId, "uHasGloss");
        sp.mWet = gl.glGetUniformLocation(sp.mId, "uWet");
        sp.mGlass = gl.glGetUniformLocation(sp.mId, "uGlass");
        sp.mBloodDry = gl.glGetUniformLocation(sp.mId, "uBloodDry");
        sp.mWetLook = gl.glGetUniformLocation(sp.mId, "uWetLook");
        sp.mHasNormal = gl.glGetUniformLocation(sp.mId, "uHasNormal");
        sp.mHasDayEnv = gl.glGetUniformLocation(sp.mId, "uHasDayEnv");
        sp.mHasGround = gl.glGetUniformLocation(sp.mId, "uHasGround");
        sp.mGroundConst = gl.glGetUniformLocation(sp.mId, "uGroundConst");
        sp.mGroundOpaque = gl.glGetUniformLocation(sp.mId, "uGroundOpaque");
        sp.mNight = gl.glGetUniformLocation(sp.mId, "uNight");
        sp.mDayReflections = gl.glGetUniformLocation(sp.mId, "uDayReflections");
        sp.mSpriteSpecular = gl.glGetUniformLocation(sp.mId, "uSpriteSpecular");
        sp.mSun = gl.glGetUniformLocation(sp.mId, "uSun");
        sp.mSunDir = gl.glGetUniformLocation(sp.mId, "uSunDir");
        sp.mSunShade = gl.glGetUniformLocation(sp.mId, "uSunShade");
        sp.mSunGrid = gl.glGetUniformLocation(sp.mId, "uSunGrid");
        sp.mSunDebug = gl.glGetUniformLocation(sp.mId, "uSunDebug");
        sp.mSkies = gl.glGetUniformLocation(sp.mId, "uSky");
        sp.mSkyBlend = gl.glGetUniformLocation(sp.mId, "uSkyBlend");
        sp.mHasWalls = gl.glGetUniformLocation(sp.mId, "uHasWalls");
        sp.mSunGlint = gl.glGetUniformLocation(sp.mId, "uSunGlint");
        sp.mEnvTurn = gl.glGetUniformLocation(sp.mId, "uEnvTurn");
        gl.glUseProgram(sp.mId);
        gl.glUniform1i(gl.glGetUniformLocation(sp.mId, "uTex"), 0);
    }
    mUniGamma = gl.glGetUniformLocation(mPresentProgram, "uGamma");
    mUniFlipY = gl.glGetUniformLocation(mPresentProgram, "uFlipY");
    mUniDownTexel = gl.glGetUniformLocation(mDownProgram, "uTexel");
    mUniBlurStep = gl.glGetUniformLocation(mBlurProgram, "uStep");
    mUniBloomIntensity = gl.glGetUniformLocation(mComposeProgram, "uIntensity");
    mUniComposeShadows = gl.glGetUniformLocation(mComposeProgram, "uShadows");
    mUniComposeGamma = gl.glGetUniformLocation(mComposeProgram, "uGamma");
    mUniComposeFlipY = gl.glGetUniformLocation(mComposeProgram, "uFlipY");
    if (mProgram)
    {
        for (int i = kSceneEnhanced; i < kSceneCount; i++)
        {
            const GLuint prog = mScene[i].mId;
            gl.glUseProgram(prog);
            gl.glUniformBlockBinding(prog, gl.glGetUniformBlockIndex(prog, "Lights"), 0);
            gl.glUniform1i(gl.glGetUniformLocation(prog, "uAoSides"), kAoSidesUnit);
            gl.glUniform1i(gl.glGetUniformLocation(prog, "uAoUp"), kAoUpUnit);
            gl.glUniform1i(gl.glGetUniformLocation(prog, "uLightCell"), kLightCellUnit);
            gl.glUniform1i(gl.glGetUniformLocation(prog, "uLightIndex"), kLightIndexUnit);
            gl.glUniform1i(gl.glGetUniformLocation(prog, "uEmissive"), kEmissiveUnit);
            gl.glUniform1i(gl.glGetUniformLocation(prog, "uGloss"), kGlossUnit);
            gl.glUniform1i(gl.glGetUniformLocation(prog, "uNormal"), kNormalUnit);
            gl.glUniform1i(gl.glGetUniformLocation(prog, "uDayEnv"), kDayEnvUnit);
            gl.glUniform1i(gl.glGetUniformLocation(prog, "uSunSpans"), kSunUnit);
            gl.glUniform1i(gl.glGetUniformLocation(prog, "uSkies"), kSkyUnit);
            gl.glUniform1i(gl.glGetUniformLocation(prog, "uWalls"), kWallUnit);
            gl.glUniform1i(gl.glGetUniformLocation(prog, "uGlassTex"), kGlassUnit);
            gl.glUniform1i(gl.glGetUniformLocation(prog, "uGround"), kGroundUnit);
            gl.glUniform1i(gl.glGetUniformLocation(prog, "uGroundMap"), kGroundMapUnit);
            gl.glUniform1i(gl.glGetUniformLocation(prog, "uGroundMask"), kGroundMaskUnit);
        }
        CreateLightGrid();
    }
    GLuint posts[4] = {mPresentProgram, mDownProgram, mBlurProgram, mComposeProgram};
    for (int i = 0; i < 4; i++)
    {
        gl.glUseProgram(posts[i]);
        gl.glUniform1i(gl.glGetUniformLocation(posts[i], "uTex"), 0);
    }
    gl.glUniform1i(gl.glGetUniformLocation(mComposeProgram, "uBloom"), 1);
    gl.glUniform1i(gl.glGetUniformLocation(mComposeProgram, "uShadow"), kComposeShadowUnit);
    gl.glUseProgram(mAoBakeProgram);
    gl.glUniform1i(gl.glGetUniformLocation(mAoBakeProgram, "uOcc"), kOcclusionUnit);
    mUniBakeOccScale = gl.glGetUniformLocation(mAoBakeProgram, "uOccScale");
    mUniBakeZ = gl.glGetUniformLocation(mAoBakeProgram, "uZ");

    gl.glGenBuffers(1, &mLightUbo);
    gl.glBindBuffer(GL_UNIFORM_BUFFER, mLightUbo);
    gl.glBufferData(GL_UNIFORM_BUFFER, (mMaxLights ? mMaxLights : 1) * 3 * 16, NULL, GL_DYNAMIC_DRAW);
    gl.glBindBufferBase(GL_UNIFORM_BUFFER, 0, mLightUbo);

    gl.glGenVertexArrays(1, &mVao);
    gl.glBindVertexArray(mVao);
    gl.glGenBuffers(1, &mVbo);
    gl.glBindBuffer(GL_ARRAY_BUFFER, mVbo);
    gl.glBufferData(GL_ARRAY_BUFFER, kMaxBatchVerts * sizeof(RVertex), NULL, GL_STREAM_DRAW);
    gl.glEnableVertexAttribArray(0);
    gl.glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(RVertex), (void*)offsetof(RVertex, x));
    gl.glEnableVertexAttribArray(1);
    gl.glVertexAttribPointer(1, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(RVertex), (void*)offsetof(RVertex, rgba));
    gl.glEnableVertexAttribArray(2);
    gl.glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(RVertex), (void*)offsetof(RVertex, u));
    gl.glEnableVertexAttribArray(3);
    gl.glVertexAttribPointer(3, 3, GL_FLOAT, GL_FALSE, sizeof(RVertex), (void*)offsetof(RVertex, wx));
    gl.glEnableVertexAttribArray(4);
    gl.glVertexAttribPointer(4, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(RVertex), (void*)offsetof(RVertex, unlit));
    gl.glEnableVertexAttribArray(5);
    gl.glVertexAttribPointer(5, 1, GL_FLOAT, GL_FALSE, sizeof(RVertex), (void*)offsetof(RVertex, shade));
    gl.glEnableVertexAttribArray(6);
    gl.glVertexAttribPointer(6, 1, GL_FLOAT, GL_FALSE, sizeof(RVertex), (void*)offsetof(RVertex, lit));
    gl.glEnableVertexAttribArray(7);
    gl.glVertexAttribPointer(7, 1, GL_FLOAT, GL_FALSE, sizeof(RVertex), (void*)offsetof(RVertex, ao));
    gl.glEnableVertexAttribArray(8);
    gl.glVertexAttribIPointer(8, 2, GL_UNSIGNED_INT, sizeof(RVertex), (void*)offsetof(RVertex, lights));
    gl.glEnableVertexAttribArray(9);
    gl.glVertexAttribPointer(9, 1, GL_FLOAT, GL_FALSE, sizeof(RVertex), (void*)offsetof(RVertex, layer));
    gl.glEnableVertexAttribArray(10);
    gl.glVertexAttribPointer(10, 1, GL_FLOAT, GL_FALSE, sizeof(RVertex), (void*)offsetof(RVertex, face));

    gl.glGenSamplers(1, &mSamplerNearest);
    gl.glGenSamplers(1, &mSamplerLinear);
    GLuint samplers[2] = {mSamplerNearest, mSamplerLinear};
    for (int i = 0; i < 2; i++)
    {
        const GLint f = i ? GL_LINEAR : GL_NEAREST;
        gl.glSamplerParameteri(samplers[i], GL_TEXTURE_MIN_FILTER, f);
        gl.glSamplerParameteri(samplers[i], GL_TEXTURE_MAG_FILTER, f);
        gl.glSamplerParameteri(samplers[i], GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        gl.glSamplerParameteri(samplers[i], GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }
    gl.glGenSamplers(1, &mSamplerMip);
    gl.glSamplerParameteri(mSamplerMip, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    gl.glSamplerParameteri(mSamplerMip, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    gl.glSamplerParameteri(mSamplerMip, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    gl.glSamplerParameteri(mSamplerMip, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    gl.glGenSamplers(1, &mDayEnvSampler);
    gl.glSamplerParameteri(mDayEnvSampler, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    gl.glSamplerParameteri(mDayEnvSampler, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    gl.glSamplerParameteri(mDayEnvSampler, GL_TEXTURE_WRAP_S, GL_REPEAT);
    gl.glSamplerParameteri(mDayEnvSampler, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    GLint numExtensions = 0;
    gl.glGetIntegerv(GL_NUM_EXTENSIONS, &numExtensions);
    const char* pCopyImage = NULL;
    for (GLint i = 0; i < numExtensions; i++)
    {
        const char* pName = reinterpret_cast<const char*>(gl.glGetStringi(GL_EXTENSIONS, i));
        // GTA2GL_MSAA_BLIT=1: the resolve by blit even so, to compare.
        if (pName && !strcmp(pName, "GL_EXT_multisampled_render_to_texture") && !getenv("GTA2GL_MSAA_BLIT"))
        {
            mFramebufferTexture2DMultisample =
                reinterpret_cast<PFNFRAMEBUFFERTEXTURE2DMULTISAMPLE>(loader("glFramebufferTexture2DMultisampleEXT"));
        }
        if (pName && (!strcmp(pName, "GL_EXT_copy_image") || !strcmp(pName, "GL_OES_copy_image")))
        {
            pCopyImage = pName[3] == 'E' ? "glCopyImageSubDataEXT" : "glCopyImageSubDataOES";
        }
        if (pName && !strcmp(pName, "GL_ARB_copy_image"))
        {
            pCopyImage = "glCopyImageSubData";
        }
        if (pName && (!strcmp(pName, "GL_EXT_texture_filter_anisotropic") || !strcmp(pName, "GL_ARB_texture_filter_anisotropic")))
        {
            GLint maxAnisotropy = 1;
            gl.glGetIntegerv(kMaxTextureMaxAnisotropy, &maxAnisotropy);
            mMaxAnisotropy = (f32)(maxAnisotropy < 16 ? maxAnisotropy : 16);
        }
        if (pName && !strcmp(pName, "GL_EXT_texture_compression_s3tc"))
        {
            mGroundS3tc = true;
        }
    }
    // OpenGL ES 3.0 and OpenGL 4.3 have it; GLX hands out an address for any name.
    GLint major = 0;
    gl.glGetIntegerv(GL_MAJOR_VERSION, &major);
    GLint minor = 0;
    gl.glGetIntegerv(GL_MINOR_VERSION, &minor);
    const char* pVersion = reinterpret_cast<const char*>(gl.glGetString(GL_VERSION));
    const bool es = pVersion && !strncmp(pVersion, "OpenGL ES", 9);
    if (es || major * 10 + minor >= 43)
    {
        mInvalidateFramebuffer = reinterpret_cast<PFNINVALIDATEFRAMEBUFFER>(loader("glInvalidateFramebuffer"));
    }
    if (es)
    {
        // Runtime driver compression from uncompressed RGBA is desktop-GL only; ES/ANGLE stays RGBA8.
        mGroundS3tc = false;
    }
    if (major * 10 + minor >= (es ? 32 : 43))
    {
        pCopyImage = "glCopyImageSubData";
    }
    mCopyImageSubData = pCopyImage ? reinterpret_cast<PFNCOPYIMAGESUBDATA>(loader(pCopyImage)) : NULL;
    ApplyTextureFilter();
    gl.glGetIntegerv(GL_MAX_SAMPLES, &mMaxSamples);

    const u32 white = 0xFFFFFFFFu;
    gl.glGenTextures(1, &mWhiteTex);
    gl.glBindTexture(GL_TEXTURE_2D_ARRAY, mWhiteTex);
    gl.glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, GL_RGBA8, 1, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, &white);
    gl.glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAX_LEVEL, 0);
    gl.glGetIntegerv(GL_MAX_ARRAY_TEXTURE_LAYERS, &mMaxLayers);
    mPools.clear();

    gl.glGenTextures(1, &mSurfaceTex);
    gl.glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    gl.glPixelStorei(GL_PACK_ALIGNMENT, 1);

    gl.glGenFramebuffers(1, &mFbo);
    gl.glGenTextures(1, &mFboTex);
    gl.glGenTextures(1, &mBloomSrcTex);
    gl.glGenTextures(1, &mShadowTex);
    gl.glGenFramebuffers(1, &mPostFbo);
    gl.glGenTextures(1, &mPostTex);
    gl.glGenFramebuffers(2, mBlurFbo);
    gl.glGenTextures(2, mBlurTex);
    gl.glGenFramebuffers(1, &mMsFbo);
    gl.glGenRenderbuffers(3, mMsColour);
    gl.glGenFramebuffers(2, mBlitFbo);

    mBatch.reserve(kMaxBatchVerts);
    mReady = true;
    CreateTargets();
    Clear(0, 0, 0, 0, 0, 0, 0);
    return true;
}

void GLRenderer::ThrottleFrames()
{
#if defined(__EMSCRIPTEN__)
    // The browser keeps the GPU at most a frame or two behind, and WebGL cannot wait on a fence.
    return;
#endif
    if (mFrameFence)
    {
        gl.glClientWaitSync(mFrameFence, GL_SYNC_FLUSH_COMMANDS_BIT, 1000000000ull);
        gl.glDeleteSync(mFrameFence);
    }
    mFrameFence = gl.glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
}

void GLRenderer::Shutdown()
{
    if (!mReady)
    {
        return;
    }
    if (mFrameFence)
    {
        gl.glDeleteSync(mFrameFence);
        mFrameFence = 0;
    }
    gl.glDeleteFramebuffers(1, &mFbo);
    gl.glDeleteFramebuffers(1, &mPostFbo);
    gl.glDeleteFramebuffers(2, mBlurFbo);
    gl.glDeleteTextures(1, &mFboTex);
    gl.glDeleteTextures(1, &mBloomSrcTex);
    gl.glDeleteTextures(1, &mShadowTex);
    gl.glDeleteTextures(1, &mPostTex);
    gl.glDeleteTextures(2, mBlurTex);
    gl.glDeleteFramebuffers(1, &mMsFbo);
    gl.glDeleteRenderbuffers(3, mMsColour);
    gl.glDeleteFramebuffers(2, mBlitFbo);
    gl.glDeleteSamplers(1, &mSamplerMip);
    gl.glDeleteSamplers(1, &mDayEnvSampler);
    UploadGroundLayer(0, 0, 0, NULL);
    UploadGroundMap(0, 0, NULL);
    if (mGroundSampler)
    {
        gl.glDeleteSamplers(1, &mGroundSampler);
        mGroundSampler = 0;
    }
    gl.glDeleteTextures(1, &mSkyTex);
    gl.glDeleteTextures(1, &mWallTex);
    mSkyTex = mWallTex = 0;
    if (mDayEnvId)
    {
        gl.glDeleteTextures(1, &mDayEnvId);
        mDayEnvId = 0;
        mDayEnvW = mDayEnvH = 0;
        mDayEnvLevels = 1;
    }
    mDayEnvSampler = 0;
    gl.glDeleteTextures(1, &mWhiteTex);
    CopyStagedTextures();
    for (const TexPool& pool : mPools)
    {
        for (const TexChunk& chunk : pool.mChunks)
        {
            gl.glDeleteTextures(1, &chunk.mId);
        }
    }
    mPools.clear();
    gl.glDeleteTextures(1, &mOccTex);
    gl.glDeleteTextures(2, mAoTex);
    gl.glDeleteFramebuffers(1, &mAoFbo);
    gl.glDeleteProgram(mAoBakeProgram);
    mOccTex = 0;
    mAoTex[0] = mAoTex[1] = 0;
    mAoFbo = 0;
    mAoGrid[0] = mAoGrid[1] = mAoGrid[2] = 1;
    gl.glDeleteTextures(1, &mSunTex);
    mSunTex = 0;
    mSunVolume = false;
    gl.glDeleteTextures(1, &mSurfaceTex);
    gl.glDeleteSamplers(1, &mSamplerNearest);
    gl.glDeleteSamplers(1, &mSamplerLinear);
    gl.glDeleteBuffers(1, &mVbo);
    gl.glDeleteBuffers(1, &mLightUbo);
    gl.glDeleteTextures(1, &mLightCellTex);
    gl.glDeleteTextures(1, &mLightIndexTex);
    mLightCellTex = mLightIndexTex = 0;
    gl.glDeleteVertexArrays(1, &mVao);
    gl.glDeleteProgram(mScene[0].mId);
    for (int i = kSceneEnhanced; mProgram && i < kSceneCount; i++)
    {
        gl.glDeleteProgram(mScene[i].mId);
    }
    gl.glDeleteProgram(mPresentProgram);
    gl.glDeleteProgram(mDownProgram);
    gl.glDeleteProgram(mBlurProgram);
    gl.glDeleteProgram(mComposeProgram);
    FreeHaze();
    mReady = false;
}

void GLRenderer::SetOptions(const RenderOptions& asked)
{
    RenderOptions options = asked;
    if (mReady && !mProgram)
    {
        // Bloom and soft shadows read what the enhanced scene program writes.
        options.mBloom = 0.0f;
        options.mPerPixelLighting = false;
        options.mSoftShadows = false;
    }
    const bool targetsChanged = options.mTrueColour != mOptions.mTrueColour || (options.mBloom > 0.0f) != (mOptions.mBloom > 0.0f) ||
                                options.mMsaa != mOptions.mMsaa || options.mSoftShadows != mOptions.mSoftShadows;
    Flush();
    mOptions = options;
    if (mReady)
    {
        ApplyTextureFilter();
    }
    if (targetsChanged && mReady)
    {
        CreateTargets();
        Clear(0, 0, 0, 0, 0, 0, 0);
    }
    mStateValid = false;
}

void GLRenderer::SetLogicalSize(s32 width, s32 height)
{
    if (width <= 0 || height <= 0)
    {
        return;
    }
    Flush();
    mLogicalW = width;
    mLogicalH = height;
    UpdateTargetSize();
}

void GLRenderer::UpdateTargetSize()
{
    static const char* sNative = getenv("GTA2GL_NATIVE");
    s32 w = mLogicalW;
    s32 h = mLogicalH;
    if ((!sNative || atoi(sNative)) && mDrawableW > 0 && mDrawableH > 0)
    {
        // The logical frame fitted into the window, keeping its shape; never smaller than logical.
        w = mDrawableW;
        h = (s32)((long long)mDrawableW * mLogicalH / mLogicalW);
        if (h > mDrawableH)
        {
            h = mDrawableH;
            w = (s32)((long long)mDrawableH * mLogicalW / mLogicalH);
        }
        if (w < mLogicalW || h < mLogicalH)
        {
            w = mLogicalW;
            h = mLogicalH;
        }
    }
    const bool changed = w != mTargetW || h != mTargetH;
    mTargetW = w;
    mTargetH = h;
    if (mReady && changed)
    {
        CreateTargets();
    }
}

void GLRenderer::CreateTargets()
{
    const s32 width = mTargetW, height = mTargetH;
    gl.glBindTexture(GL_TEXTURE_2D, mFboTex);
    gl.glBindFramebuffer(GL_FRAMEBUFFER, mFbo);
    bool complete = false;
    GLenum colourFormat = GL_RGB565;
    if (!mOptions.mTrueColour)
    {
        // The original's 16-bit back buffer.
        gl.glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB565, width, height, 0, GL_RGB, GL_UNSIGNED_SHORT_5_6_5, NULL);
        gl.glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, mFboTex, 0);
        complete = gl.glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    }
    if (!complete)
    {
        colourFormat = GL_RGBA8;
        gl.glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
        gl.glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, mFboTex, 0);
    }
    mColourFormat = colourFormat;
    mTargetsTrueColour = mOptions.mTrueColour;
    mTargetsBloom = mOptions.mBloom > 0.0f;
    const GLenum one[1] = {GL_COLOR_ATTACHMENT0};
    if (mTargetsBloom)
    {
        gl.glBindTexture(GL_TEXTURE_2D, mBloomSrcTex);
        gl.glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
        gl.glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, mBloomSrcTex, 0);
        const GLenum two[2] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1};
        gl.glDrawBuffers(2, two);

        mBlurW = (width + 3) / 4;
        mBlurH = (height + 3) / 4;
        for (int i = 0; i < 2; i++)
        {
            gl.glBindTexture(GL_TEXTURE_2D, mBlurTex[i]);
            gl.glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, mBlurW, mBlurH, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
            gl.glBindFramebuffer(GL_FRAMEBUFFER, mBlurFbo[i]);
            gl.glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, mBlurTex[i], 0);
        }
    }
    else
    {
        gl.glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, 0, 0);
        gl.glDrawBuffers(1, one);
    }
    mTargetsShadows = mOptions.mSoftShadows;
    gl.glBindFramebuffer(GL_FRAMEBUFFER, mFbo);
    if (mTargetsShadows)
    {
        gl.glBindTexture(GL_TEXTURE_2D, mShadowTex);
        gl.glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, width, height, 0, GL_RED, GL_UNSIGNED_BYTE, NULL);
    }
    gl.glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT2, GL_TEXTURE_2D, mTargetsShadows ? mShadowTex : 0, 0);
    SetDrawBuffers();
    CreateMultisampleTarget(colourFormat);
    mPostValid = false;
    mPostTexSized = false;
    mComposeShadows = mComposeBloom = false;
    mShadowClearPending = false;
    mStateValid = false;
}

void GLRenderer::CreateMultisampleTarget(GLenum colourFormat)
{
    gl.glBindFramebuffer(GL_FRAMEBUFFER, mMsFbo);
    // New names free the old storage; deleting detaches them from the bound framebuffer.
    gl.glDeleteRenderbuffers(3, mMsColour);
    gl.glGenRenderbuffers(3, mMsColour);
    mTargetsSamples = 0;
    mImplicitResolve = false;
    // A tiler's GPU keeps the samples in its tile memory and writes the single sample textures once
    // (EXT_multisampled_render_to_texture): no multisample buffers in memory, no resolve blit.
    for (s32 samples = mOptions.mMsaa < mMaxSamples ? mOptions.mMsaa : mMaxSamples; mFramebufferTexture2DMultisample && samples > 1;
         samples /= 2)
    {
        for (int i = 0; i < 16 && gl.glGetError() != GL_NO_ERROR; i++)
        {
        }
        const GLuint textures[3] = {mFboTex, mTargetsBloom ? mBloomSrcTex : 0u, mTargetsShadows ? mShadowTex : 0u};
        for (s32 i = 0; i < 3; i++)
        {
            mFramebufferTexture2DMultisample(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0 + i, GL_TEXTURE_2D, textures[i], 0, samples);
        }
        SetDrawBuffers();
        if (gl.glGetError() == GL_NO_ERROR && gl.glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE)
        {
            mTargetsSamples = samples;
            mImplicitResolve = true;
            return;
        }
        for (s32 i = 0; i < 3; i++)
        {
            gl.glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0 + i, GL_TEXTURE_2D, 0, 0);
        }
    }
    // The resolve blit needs the same formats as the single sample target's.
    for (s32 samples = mOptions.mMsaa < mMaxSamples ? mOptions.mMsaa : mMaxSamples; samples > 1; samples /= 2)
    {
        for (int i = 0; i < 16 && gl.glGetError() != GL_NO_ERROR; i++)
        {
        }
        const GLenum formats[3] = {colourFormat, GL_RGBA8, GL_R8};
        const bool used[3] = {true, mTargetsBloom, mTargetsShadows};
        for (s32 i = 0; i < 3; i++)
        {
            gl.glBindRenderbuffer(GL_RENDERBUFFER, mMsColour[i]);
            if (used[i])
            {
                gl.glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples, formats[i], mTargetW, mTargetH);
            }
            gl.glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0 + i, GL_RENDERBUFFER, used[i] ? mMsColour[i] : 0);
        }
        SetDrawBuffers();
        if (gl.glGetError() == GL_NO_ERROR && gl.glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE)
        {
            mTargetsSamples = samples;
            break;
        }
    }
    gl.glBindRenderbuffer(GL_RENDERBUFFER, 0);
}

void GLRenderer::ResolveMultisample()
{
    if (!mTargetsSamples || mImplicitResolve)
    {
        return;
    }
    const bool used[3] = {true, mTargetsBloom, mTargetsShadows};
    const GLuint targets[3] = {mFboTex, mBloomSrcTex, mShadowTex};
    for (s32 i = 0; i < 3; i++)
    {
        if (used[i])
        {
            BlitColour(mMsColour[i], true, targets[i], 0, 0, mTargetW, mTargetH);
        }
    }
    gl.glBindFramebuffer(GL_FRAMEBUFFER, mFbo);
}

// Through framebuffers with only these two attached: Apple's AMD driver crashes in blits from or to framebuffers
// with several colour attachments (issue 17).
void GLRenderer::BlitColour(GLuint src, bool srcRenderbuffer, GLuint dstTex, s32 x0, s32 y0, s32 x1, s32 y1)
{
    gl.glBindFramebuffer(GL_READ_FRAMEBUFFER, mBlitFbo[0]);
    gl.glBindFramebuffer(GL_DRAW_FRAMEBUFFER, mBlitFbo[1]);
    if (srcRenderbuffer)
    {
        gl.glFramebufferRenderbuffer(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, src);
    }
    else
    {
        gl.glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, src, 0);
    }
    gl.glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, dstTex, 0);
    gl.glBlitFramebuffer(x0, y0, x1, y1, x0, y0, x1, y1, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    // Detached so that freed buffers aren't kept alive by these framebuffers.
    gl.glFramebufferRenderbuffer(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, 0);
    gl.glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, 0, 0);
}

// For the bound scene target: colour, bloom source and shadow mask, as the options have them.
void GLRenderer::SetDrawBuffers()
{
    const GLenum buffers[3] = {GL_COLOR_ATTACHMENT0, mTargetsBloom ? (GLenum)GL_COLOR_ATTACHMENT1 : (GLenum)GL_NONE, GL_COLOR_ATTACHMENT2};
    gl.glDrawBuffers(mTargetsShadows ? 3 : (mTargetsBloom ? 2 : 1), buffers);
}

void GLRenderer::ApplyTextureFilter()
{
    if (mMaxAnisotropy > 1.0f)
    {
        gl.glSamplerParameterf(mSamplerMip, kTextureMaxAnisotropy, mOptions.mTextureFilter >= 2 ? mMaxAnisotropy : 1.0f);
    }
}

void GLRenderer::BindTarget()
{
    gl.glBindFramebuffer(GL_FRAMEBUFFER, mTargetsSamples ? mMsFbo : mFbo);
    gl.glViewport(0, 0, mTargetW, mTargetH);
    if (mNewFrame)
    {
        // The game draws every pixel of its frames without clearing: a tiler's GPU need not load the last frame's.
        mNewFrame = false;
        if (mInvalidateFramebuffer)
        {
            const GLenum colour = GL_COLOR_ATTACHMENT0;
            mInvalidateFramebuffer(GL_FRAMEBUFFER, 1, &colour);
        }
        // The bloom source is cleared, not invalidated: under the menus the CPU surface (CompositeSurface) covers the
        // colour but writes no bloom.
        if (mTargetsBloom)
        {
            ClearDrawBuffer(1);
        }
    }
    // The last frame's shadow mask, read by its final pass, is cleared as this frame's drawing starts: a tiling GPU
    // then clears it in its tile memory.
    if (mShadowClearPending)
    {
        mShadowClearPending = false;
        if (mTargetsShadows)
        {
            ClearDrawBuffer(2);
        }
    }
}

void GLRenderer::ClearDrawBuffer(GLint buffer)
{
    gl.glDisable(GL_SCISSOR_TEST);
    const GLfloat zero[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    gl.glClearBufferfv(GL_COLOR, buffer, zero);
    ApplyClip();
}

void GLRenderer::Clear(u8 r, u8 g, u8 b, s32 left, s32 top, s32 right, s32 bottom)
{
    if (!mReady)
    {
        return;
    }
    Flush();
    BindTarget();
    const bool full = (left == 0 && top == 0 && right == 0 && bottom == 0) ||
                      (left <= 0 && top <= 0 && right >= mLogicalW && bottom >= mLogicalH);
    if (!full)
    {
        gl.glEnable(GL_SCISSOR_TEST);
        const f32 sx = (f32)mTargetW / mLogicalW;
        const f32 sy = (f32)mTargetH / mLogicalH;
        gl.glScissor((GLint)(left * sx), (GLint)(top * sy), (GLsizei)((right - left) * sx), (GLsizei)((bottom - top) * sy));
    }
    const GLfloat colour[4] = {r / 255.0f, g / 255.0f, b / 255.0f, 1.0f};
    gl.glClearBufferfv(GL_COLOR, 0, colour);
    const GLfloat zero[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    if (mTargetsBloom)
    {
        gl.glClearBufferfv(GL_COLOR, 1, zero);
    }
    if (mTargetsShadows)
    {
        gl.glClearBufferfv(GL_COLOR, 2, zero);
    }
    ApplyClip();
}

RTexture* GLRenderer::CreateTexture()
{
    RTexture* pTex = new RTexture;
    pTex->mId = 0;
    pTex->mLayer = 0;
    pTex->mPool = -1;
    pTex->mChunk = 0;
    pTex->mStage = 0;
    pTex->mWidth = 0;
    pTex->mHeight = 0;
    pTex->mLevels = 1;
    // Y2K Madness: no sidecar masks yet (RTexture is plain data, so new leaves them undefined).
    pTex->mEmissiveId = pTex->mGlossId = pTex->mNormalId = pTex->mGroundId = 0;
    pTex->mEmissiveW = pTex->mEmissiveH = pTex->mGlossW = pTex->mGlossH = pTex->mNormalW = pTex->mNormalH = pTex->mGroundW = pTex->mGroundH = 0;
    pTex->mEmissiveLevels = pTex->mGlossLevels = pTex->mNormalLevels = pTex->mGroundLevels = 1;
#if defined(GTA2GL_KEEP_TEXTURES)
    pTex->mMipmaps = RMIP_NONE;
    mTextures.insert(pTex);
#endif
    return pTex;
}

void GLRenderer::RestoreTextures()
{
#if defined(GTA2GL_KEEP_TEXTURES)
    for (RTexture* pTex : mTextures)
    {
        const s32 width = pTex->mWidth;
        const s32 height = pTex->mHeight;
        std::vector<u32> copy;
        copy.swap(pTex->mCopy);
        pTex->mId = 0;
        pTex->mPool = -1;
        pTex->mWidth = 0;
        pTex->mHeight = 0;
        if (!copy.empty())
        {
            UploadTexture(pTex, width, height, copy.data(), pTex->mMipmaps);
        }
    }
#endif
}

// A pool's arrays hold kPoolChunkBytes of base level each, up to 256 layers. A new pool makes kPoolReserve arrays at
// once, as pools start with a level or the frontend: a new array's first write is slow.
const s32 kPoolChunkBytes = 4 << 20;
const s32 kPoolReserve = 3;

void GLRenderer::NewPoolArray(TexPool& pool)
{
    TexChunk chunk;
    for (s32 i = pool.mLayers - 1; i >= 0; i--)
    {
        chunk.mFree.push_back(i);
    }
    gl.glGenTextures(1, &chunk.mId);
    gl.glBindTexture(GL_TEXTURE_2D_ARRAY, chunk.mId);
    const u32 texel = 0;
    for (s32 l = 0; l < pool.mLevels; l++)
    {
        const s32 w = pool.mSize >> l > 1 ? pool.mSize >> l : 1;
        gl.glTexImage3D(GL_TEXTURE_2D_ARRAY, l, GL_RGBA8, w, w, pool.mLayers, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
        // The driver may only reserve the memory at a first write.
        gl.glTexSubImage3D(GL_TEXTURE_2D_ARRAY, l, 0, 0, 0, 1, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, &texel);
    }
    gl.glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAX_LEVEL, pool.mLevels - 1);
    pool.mChunks.push_back(chunk);
}

bool GLRenderer::AllocTexture(RTexture* pTex, s32 width, s32 height, s32 levels, bool pooled)
{
    pTex->mWidth = width;
    pTex->mHeight = height;
    pTex->mLevels = levels;
    pTex->mPool = -1;
    pTex->mLayer = 0;
    if (pooled)
    {
        size_t p = 0;
        while (p < mPools.size() && (mPools[p].mSize != width || mPools[p].mLevels != levels))
        {
            p++;
        }
        if (p == mPools.size())
        {
            const s32 maxLayers = mMaxLayers < 256 ? mMaxLayers : 256;
            const s32 fit = kPoolChunkBytes / (width * width * 4);
            const TexPool pool = {width, levels, fit < 1 ? 1 : fit > maxLayers ? maxLayers : fit, {}};
            mPools.push_back(pool);
            for (s32 i = 0; i < kPoolReserve; i++)
            {
                NewPoolArray(mPools.back());
            }
        }
        TexPool& pool = mPools[p];
        size_t c = 0;
        while (c < pool.mChunks.size() && pool.mChunks[c].mFree.empty())
        {
            c++;
        }
        const bool fresh = c == pool.mChunks.size();
        if (fresh)
        {
            NewPoolArray(pool);
        }
        pTex->mPool = (s32)p;
        pTex->mChunk = (s32)c;
        pTex->mId = pool.mChunks[c].mId;
        pTex->mLayer = pool.mChunks[c].mFree.back();
        pool.mChunks[c].mFree.pop_back();
        return fresh;
    }
    gl.glGenTextures(1, &pTex->mId);
    gl.glBindTexture(GL_TEXTURE_2D_ARRAY, pTex->mId);
    for (s32 l = 0; l < levels; l++)
    {
        const s32 w = width >> l > 1 ? width >> l : 1, h = height >> l > 1 ? height >> l : 1;
        gl.glTexImage3D(GL_TEXTURE_2D_ARRAY, l, GL_RGBA8, w, h, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    }
    gl.glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAX_LEVEL, levels - 1);
    return true;
}

void GLRenderer::ReleaseTexture(RTexture* pTex)
{
    if (!pTex->mId)
    {
        return;
    }
    // A draw waiting for Flush may sample the layer or array.
    Flush();
    DropStage(pTex);
    if (pTex->mPool >= 0)
    {
        mPools[pTex->mPool].mChunks[pTex->mChunk].mFree.push_back(pTex->mLayer);
    }
    else
    {
        gl.glDeleteTextures(1, &pTex->mId);
    }
    pTex->mId = 0;
    pTex->mPool = -1;
}

// Staging: frames the GPU has queued may still sample a layer of a shared array, and writing it would make the driver
// wait for them. So an upload into storage already in use goes to a stage, a one layer array of its own that this
// frame's draws sample instead (RTexture::DrawId, DrawLayer), and FinishFrame copies it into the layer.
void GLRenderer::UploadTexture(RTexture* pTex, s32 width, s32 height, const u32* pRgba, RMipmaps mipmaps)
{
    if (!mReady || !pTex || width <= 0 || height <= 0 || !pRgba)
    {
        return;
    }
    // The draws so far go out before the upload, in the game's order: a driver may otherwise draw some pixels
    // differently, even where they sample other textures.
    Flush();
#if defined(GTA2GL_KEEP_TEXTURES)
    if (pTex->mCopy.data() != pRgba)
    {
        pTex->mCopy.assign(pRgba, pRgba + (size_t)width * height);
    }
    pTex->mMipmaps = mipmaps;
#endif
    mUploads++;
    bool opaque = true;
    const size_t nTex = static_cast<size_t>(width) * height;
    for (size_t i = 0; i < nTex; i++)
    {
        if ((pRgba[i] >> 24) != 255u)
        {
            opaque = false;
            break;
        }
    }
    pTex->mOpaque = opaque;
    s32 levels = 1;
    if (mipmaps != RMIP_NONE && mOptions.Mipmaps())
    {
        for (s32 w = width, h = height; w > 1 || h > 1; levels++)
        {
            w = w > 1 ? w / 2 : 1;
            h = h > 1 ? h / 2 : 1;
        }
    }
    const bool pooled = mipmaps != RMIP_NONE && width == height && width >= 8 && width <= 256 && !(width & (width - 1));
    bool fresh = false;
    if (!pTex->mId || pTex->mWidth != width || pTex->mHeight != height || pTex->mLevels != levels || (pTex->mPool >= 0) != pooled)
    {
        ReleaseTexture(pTex);
        fresh = AllocTexture(pTex, width, height, levels, pooled);
    }
    const bool stage = !fresh && mCopyImageSubData;
    if (stage)
    {
        DropStage(pTex);
        gl.glGenTextures(1, &pTex->mStage);
        mStages.push_back({pTex, pTex->mStage});
        gl.glBindTexture(GL_TEXTURE_2D_ARRAY, pTex->mStage);
        gl.glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAX_LEVEL, levels - 1);
    }
    else
    {
        gl.glBindTexture(GL_TEXTURE_2D_ARRAY, pTex->mId);
    }
    auto upload = [&](s32 level, s32 w, s32 h, const u32* pLevel)
    {
        if (stage)
        {
            gl.glTexImage3D(GL_TEXTURE_2D_ARRAY, level, GL_RGBA8, w, h, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, pLevel);
        }
        else
        {
            gl.glTexSubImage3D(GL_TEXTURE_2D_ARRAY, level, 0, 0, pTex->mLayer, w, h, 1, GL_RGBA, GL_UNSIGNED_BYTE, pLevel);
        }
    };
    upload(0, width, height, pRgba);
    if (levels > 1)
    {
        // The levels below the base hold about a third of its texels; the margin covers thin sizes.
        mMipBuffer.resize((size_t)width * height / 2 + width + height + 8);
        const u32* pSrc = pRgba;
        u32* pDst = &mMipBuffer[0];
        s32 level = 1;
        for (s32 w = width, h = height; w > 1 || h > 1; level++)
        {
            const s32 dw = w > 1 ? w / 2 : 1;
            const s32 dh = h > 1 ? h / 2 : 1;
            Downsample(pSrc, w, h, pDst, dw, dh, mipmaps == RMIP_ALPHA);
            upload(level, dw, dh, pDst);
            pSrc = pDst;
            pDst += (size_t)dw * dh;
            w = dw;
            h = dh;
        }
    }
}

void GLRenderer::DropStage(RTexture* pTex)
{
    for (Stage& s : mStages)
    {
        if (s.mTex == pTex)
        {
            s.mTex = NULL;
        }
    }
    pTex->mStage = 0;
}

// After the scene, so that a tiling GPU need not interrupt its pass. glCopyImageSubData: a blit into an array layer is
// not reliable on every driver.
void GLRenderer::CopyStagedTextures()
{
    for (const Stage& s : mStages)
    {
        for (s32 l = 0; s.mTex && l < s.mTex->mLevels; l++)
        {
            mCopyImageSubData(s.mId, GL_TEXTURE_2D_ARRAY, l, 0, 0, 0, s.mTex->mId, GL_TEXTURE_2D_ARRAY, l, 0, 0, s.mTex->mLayer,
                              std::max(s.mTex->mWidth >> l, 1), std::max(s.mTex->mHeight >> l, 1), 1);
        }
        if (s.mTex)
        {
            s.mTex->mStage = 0;
        }
        gl.glDeleteTextures(1, &s.mId);
    }
    mStages.clear();
}

// Y2K Madness: a sidecar mask (UploadSidecar) or the day reflections' sky (UploadEnvMap) is a plain 2D texture of its own,
// not pooled in the arrays; bound on the active unit, which the caller leaves at 0.
void GLRenderer::UploadTexture2D(GLuint* pId, s32* pW, s32* pH, s32* pLevels, s32 width, s32 height, const u32* pRgba, RMipmaps mipmaps)
{
    if (!*pId)
    {
        gl.glGenTextures(1, pId);
    }
    mUploads++;
    gl.glBindTexture(GL_TEXTURE_2D, *pId);
    if (*pW != width || *pH != height)
    {
        gl.glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, pRgba);
        *pW = width;
        *pH = height;
    }
    else
    {
        gl.glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, pRgba);
    }
    s32 levels = 1;
    if (mipmaps != RMIP_NONE && mOptions.Mipmaps())
    {
        // The levels below the base hold about a third of its texels; the margin covers thin sizes.
        mMipBuffer.resize((size_t)width * height / 2 + width + height + 8);
        const u32* pSrc = pRgba;
        u32* pDst = &mMipBuffer[0];
        for (s32 w = width, h = height; w > 1 || h > 1; levels++)
        {
            const s32 dw = w > 1 ? w / 2 : 1;
            const s32 dh = h > 1 ? h / 2 : 1;
            Downsample(pSrc, w, h, pDst, dw, dh, mipmaps == RMIP_ALPHA);
            gl.glTexImage2D(GL_TEXTURE_2D, levels, GL_RGBA8, dw, dh, 0, GL_RGBA, GL_UNSIGNED_BYTE, pDst);
            pSrc = pDst;
            pDst += (size_t)dw * dh;
            w = dw;
            h = dh;
        }
    }
    gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, levels - 1);
    *pLevels = levels;
}

void GLRenderer::UploadSidecar(RTexture* pTex, s32 slot, s32 width, s32 height, const u32* pRgba, RMipmaps mipmaps)
{
    if (!mReady || !pTex || (slot < 0 || slot > 3))
    {
        return;
    }
    // A draw waiting for Flush may sample the old mask.
    Flush();
    GLuint* pId = (slot == 0) ? &pTex->mEmissiveId : (slot == 1) ? &pTex->mGlossId : (slot == 2) ? &pTex->mNormalId : &pTex->mGroundId;
    s32* pW = (slot == 0) ? &pTex->mEmissiveW : (slot == 1) ? &pTex->mGlossW : (slot == 2) ? &pTex->mNormalW : &pTex->mGroundW;
    s32* pH = (slot == 0) ? &pTex->mEmissiveH : (slot == 1) ? &pTex->mGlossH : (slot == 2) ? &pTex->mNormalH : &pTex->mGroundH;
    s32* pLevels = (slot == 0) ? &pTex->mEmissiveLevels : (slot == 1) ? &pTex->mGlossLevels : (slot == 2) ? &pTex->mNormalLevels : &pTex->mGroundLevels;
    if (!pRgba || width <= 0 || height <= 0)
    {
        if (slot == 3)
        {
            pTex->mGroundConst = -1;
            pTex->mGroundMaskBits = 0;
        }
        if (*pId)
        {
            gl.glDeleteTextures(1, pId);
            *pId = 0;
            *pW = *pH = 0;
            *pLevels = 1;
        }
        return;
    }
    if (slot == 3)
    {
        const size_t n = static_cast<size_t>(width) * height;
        const u8 first = static_cast<u8>(pRgba[0] & 255u);
        bool allSame = true;
        u8 bits = 0;
        for (size_t i = 0; i < n; i++)
        {
            const u8 v = static_cast<u8>(pRgba[i] & 255u);
            if (v != first)
            {
                allSame = false;
            }
            if (v < 4)
            {
                bits |= static_cast<u8>(1u << v);
            }
            else if (v == 5 || v == 8)
            {
                bits |= 0x20u;
            }
            else if (v >= 4 && v <= 7)
            {
                bits |= 0x10u;
            }
            else if (v >= 9 && v <= 12)
            {
                bits |= 0x40u;
            }
            else if (v == 13)
            {
                bits |= 0x80u;
            }
        }
        pTex->mGroundConst = allSame ? static_cast<s32>(first) : -1;
        pTex->mGroundMaskBits = bits;
        if (!*pId)
        {
            gl.glGenTextures(1, pId);
        }
        mUploads++;
        gl.glBindTexture(GL_TEXTURE_2D, *pId);
        const s32 upW = allSame ? 1 : width;
        const s32 upH = allSame ? 1 : height;
        static std::vector<u8> sMaskR8;
        const u8* pSrc = &first;
        if (!allSame)
        {
            sMaskR8.resize(n);
            for (size_t i = 0; i < n; i++)
            {
                sMaskR8[i] = static_cast<u8>(pRgba[i] & 255u);
            }
            pSrc = &sMaskR8[0];
        }
        if (*pW != upW || *pH != upH)
        {
            gl.glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, upW, upH, 0, GL_RED, GL_UNSIGNED_BYTE, pSrc);
            *pW = upW;
            *pH = upH;
        }
        else
        {
            gl.glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, upW, upH, GL_RED, GL_UNSIGNED_BYTE, pSrc);
        }
        gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
        *pLevels = 1;
        gl.glBindTexture(GL_TEXTURE_2D, 0);
        return;
    }
    UploadTexture2D(pId, pW, pH, pLevels, width, height, pRgba, mipmaps);
    gl.glBindTexture(GL_TEXTURE_2D, 0);
}

// GROUND PHOTOS (P20): one photo of the array, with its mip levels. The first one of a new size or count makes the array.
void GLRenderer::UploadGroundLayer(s32 layer, s32 count, s32 size, const u32* pRgba)
{
    if (!mReady)
    {
        return;
    }
    Flush();
    if (!count || !pRgba || count != mGroundCount || size != mGroundSize)
    {
        if (mGroundTex)
        {
            gl.glDeleteTextures(1, &mGroundTex);
            mGroundTex = 0;
        }
        mGroundCount = mGroundSize = 0;
        if (!count || !pRgba)
        {
            return;
        }
        gl.glGenTextures(1, &mGroundTex);
        gl.glBindTexture(GL_TEXTURE_2D_ARRAY, mGroundTex);
        static const char* sBc1Env = getenv("GTA2_GROUND_BC1");
        const bool wantBc1 = mGroundS3tc && !(sBc1Env && !atoi(sBc1Env));
        GLenum internalFmt = wantBc1 ? GL_COMPRESSED_RGB_S3TC_DXT1_EXT : GL_RGBA8;
        s32 levels = 0;
        for (s32 w = size; w > 0; w /= 2, levels++)
        {
        }
        if (wantBc1)
        {
            while (gl.glGetError() != GL_NO_ERROR) {}
            for (s32 l = 0, w = size; w > 0; w /= 2, l++)
            {
                gl.glTexImage3D(GL_TEXTURE_2D_ARRAY, l, internalFmt, w, w, count, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
            }
            if (gl.glGetError() != GL_NO_ERROR)
            {
                internalFmt = GL_RGBA8;
            }
        }
        if (internalFmt == GL_RGBA8)
        {
            for (s32 l = 0, w = size; w > 0; w /= 2, l++)
            {
                gl.glTexImage3D(GL_TEXTURE_2D_ARRAY, l, GL_RGBA8, w, w, count, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
            }
        }
        gl.glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAX_LEVEL, levels - 1);
        mGroundCount = count;
        mGroundSize = size;
        if (!mGroundSampler)
        {
            gl.glGenSamplers(1, &mGroundSampler);
            gl.glSamplerParameteri(mGroundSampler, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
            gl.glSamplerParameteri(mGroundSampler, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            gl.glSamplerParameteri(mGroundSampler, GL_TEXTURE_WRAP_S, GL_REPEAT);
            gl.glSamplerParameteri(mGroundSampler, GL_TEXTURE_WRAP_T, GL_REPEAT);
        }
    }
    mUploads++;
    gl.glBindTexture(GL_TEXTURE_2D_ARRAY, mGroundTex);
    gl.glTexSubImage3D(GL_TEXTURE_2D_ARRAY, 0, 0, 0, layer, size, size, 1, GL_RGBA, GL_UNSIGNED_BYTE, pRgba);
    mMipBuffer.resize((size_t)size * size / 2 + 2 * size + 8);
    const u32* pSrc = pRgba;
    u32* pDst = &mMipBuffer[0];
    s32 level = 1;
    for (s32 w = size; w > 1; w /= 2, level++)
    {
        const s32 d = w / 2;
        Downsample(pSrc, w, w, pDst, d, d, false);
        gl.glTexSubImage3D(GL_TEXTURE_2D_ARRAY, level, 0, 0, layer, d, d, 1, GL_RGBA, GL_UNSIGNED_BYTE, pDst);
        pSrc = pDst;
        pDst += (size_t)d * d;
    }
    gl.glBindTexture(GL_TEXTURE_2D_ARRAY, 0);
    mStateValid = false;
}

// The map's materials, or one texel (size 1: no map, the masks alone) with NULL pixels.
void GLRenderer::UploadGroundMap(s32 width, s32 height, const u32* pRgba)
{
    if (!mReady)
    {
        return;
    }
    Flush();
    if (width <= 0 && mGroundMapId)
    {
        gl.glDeleteTextures(1, &mGroundMapId);
        mGroundMapId = 0;
        mGroundMapW = mGroundMapH = 0;
        mGroundBlocks.clear();
        mGroundHasBlocks = false;
    }
    if (width > 0)
    {
        static const u32 kNone = 0x200000FFu;
        s32 levels = 1;
        UploadTexture2D(&mGroundMapId, &mGroundMapW, &mGroundMapH, &levels, pRgba ? width : 1, pRgba ? height : 1, pRgba ? pRgba : &kNone, RMIP_NONE);
        gl.glBindTexture(GL_TEXTURE_2D, 0);
        if (pRgba && width == height && width >= 256 && (width % 256) == 0)
        {
            const s32 step = width / 256;
            mGroundBlocks.resize(256 * 256);
            for (s32 by = 0; by < 256; by++)
            {
                for (s32 bx = 0; bx < 256; bx++)
                {
                    const u32 first = pRgba[static_cast<size_t>(by * step) * width + bx * step];
                    const u8 r0 = static_cast<u8>(first & 255u);
                    const u8 g0 = static_cast<u8>((first >> 8) & 255u);
                    const u8 b0 = static_cast<u8>((first >> 16) & 255u);
                    u8 flags = 0;
                    for (s32 dy = 0; dy < step; dy++)
                    {
                        const u32* row = &pRgba[static_cast<size_t>(by * step + dy) * width + bx * step];
                        for (s32 dx = 0; dx < step; dx++)
                        {
                            const u32 c = row[dx];
                            flags |= static_cast<u8>(c >> 24);
                            if (static_cast<u8>(c >> 16) != b0)
                            {
                                flags |= 1u;
                            }
                            if (static_cast<u8>(c >> 8) != g0)
                            {
                                flags |= 64u;
                            }
                        }
                    }
                    mGroundBlocks[static_cast<size_t>(by) * 256 + bx] = {flags, b0, g0, r0};
                }
            }
            mGroundHasBlocks = true;
        }
        else
        {
            mGroundBlocks.clear();
            mGroundHasBlocks = false;
        }
    }
    mStateValid = false;
}

// Where along a panorama's width its sky (the upper half) is brightest, over a window of 20 degrees; 0 to 1.
static f32 BrightestU(s32 width, s32 height, const u32* pRgba)
{
    std::vector<f32> column(width, 0.0f);
    for (s32 y = 0; y < height / 2; y++)
    {
        for (s32 x = 0; x < width; x++)
        {
            const u32 c = pRgba[y * width + x];
            column[x] += (c & 0xFF) * 0.3f + (c >> 8 & 0xFF) * 0.6f + (c >> 16 & 0xFF) * 0.1f;
        }
    }
    const s32 half = width / 36;
    s32 best = 0;
    f32 most = -1.0f;
    for (s32 x = 0; x < width; x++)
    {
        f32 sum = 0.0f;
        for (s32 i = -half; i <= half; i++)
        {
            sum += column[(x + i + width) % width];
        }
        if (sum > most)
        {
            most = sum;
            best = x;
        }
    }
    return (best + 0.5f) / width;
}

void GLRenderer::UploadSkies(s32 width, s32 height, s32 layers, const u32* pRgba)
{
    if (!mReady)
    {
        return;
    }
    Flush();
    mStateValid = false;
    if (mSkyTex)
    {
        gl.glDeleteTextures(1, &mSkyTex);
        mSkyTex = 0;
    }
    if (!pRgba || layers > kMaxSkies)
    {
        return;
    }
    gl.glGenTextures(1, &mSkyTex);
    gl.glActiveTexture(GL_TEXTURE0 + kSkyUnit);
    gl.glBindTexture(GL_TEXTURE_2D_ARRAY, mSkyTex);
    std::vector<u32> level(pRgba, pRgba + (size_t)width * height * layers), next;
    s32 levels = 0;
    for (s32 w = width, h = height;; levels++)
    {
        gl.glTexImage3D(GL_TEXTURE_2D_ARRAY, levels, GL_RGBA8, w, h, layers, 0, GL_RGBA, GL_UNSIGNED_BYTE, &level[0]);
        // To the end of the chain: windows and flat roofs mirror the sky's mean colour.
        if (w == 1 || h == 1)
        {
            break;
        }
        const s32 dw = w / 2, dh = h / 2;
        next.resize((size_t)dw * dh * layers);
        for (s32 i = 0; i < layers; i++)
        {
            Downsample(&level[(size_t)w * h * i], w, h, &next[(size_t)dw * dh * i], dw, dh, false);
        }
        level.swap(next);
        w = dw, h = dh;
    }
    for (s32 i = 0; i < layers; i++)
    {
        mSkySunU[i] = BrightestU(width, height, pRgba + (size_t)width * height * i);
    }
    gl.glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    gl.glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    gl.glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_S, GL_REPEAT);
    gl.glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    gl.glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAX_LEVEL, levels);
    gl.glActiveTexture(GL_TEXTURE0);
}

void GLRenderer::SetSky(s32 from, s32 to, f32 blend, f32 sunTurn)
{
    if (!mReady || (from == mSkyFrom && to == mSkyTo && blend == mSkyBlend && sunTurn == mSkySunTurn))
    {
        return;
    }
    Flush();
    mStateValid = false;
    mSkyFrom = from, mSkyTo = to, mSkyBlend = blend, mSkySunTurn = sunTurn;
}

void GLRenderer::SetWalls(const u8* pRgba, s32 size, s32 layers)
{
    if (!mReady)
    {
        return;
    }
    Flush();
    mStateValid = false;
    if (mWallTex)
    {
        gl.glDeleteTextures(1, &mWallTex);
        mWallTex = 0;
    }
    if (!pRgba)
    {
        return;
    }
    gl.glGenTextures(1, &mWallTex);
    gl.glActiveTexture(GL_TEXTURE0 + kWallUnit);
    gl.glBindTexture(GL_TEXTURE_2D_ARRAY, mWallTex);
    gl.glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, GL_RGBA8, size, size, layers, 0, GL_RGBA, GL_UNSIGNED_BYTE, pRgba);
    gl.glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    gl.glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    gl.glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    gl.glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    gl.glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAX_LEVEL, 0);
    gl.glActiveTexture(GL_TEXTURE0);
}

void GLRenderer::UploadEnvMap(s32 width, s32 height, const u32* pRgba)
{
    if (!mReady)
    {
        return;
    }
    Flush();
    if (!pRgba || width <= 0 || height <= 0)
    {
        if (mDayEnvId)
        {
            gl.glDeleteTextures(1, &mDayEnvId);
            mDayEnvId = 0;
            mDayEnvW = mDayEnvH = 0;
            mDayEnvLevels = 1;
        }
        return;
    }
    if (!mDayEnvId)
    {
        gl.glGenTextures(1, &mDayEnvId);
    }
    mDayEnvSunU = BrightestU(width, height, pRgba);
    mUploads++;
    gl.glBindTexture(GL_TEXTURE_2D, mDayEnvId);
    if (mDayEnvW != width || mDayEnvH != height)
    {
        gl.glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, pRgba);
        mDayEnvW = width;
        mDayEnvH = height;
    }
    else
    {
        gl.glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, pRgba);
    }
    mMipBuffer.resize((size_t)width * height / 2 + width + height + 8);
    const u32* pSrc = pRgba;
    u32* pDst = &mMipBuffer[0];
    s32 levels = 1;
    for (s32 w = width, h = height; w > 1 || h > 1; levels++)
    {
        const s32 dw = w > 1 ? w / 2 : 1;
        const s32 dh = h > 1 ? h / 2 : 1;
        Downsample(pSrc, w, h, pDst, dw, dh, false);
        gl.glTexImage2D(GL_TEXTURE_2D, levels, GL_RGBA8, dw, dh, 0, GL_RGBA, GL_UNSIGNED_BYTE, pDst);
        pSrc = pDst;
        pDst += (size_t)dw * dh;
        w = dw;
        h = dh;
    }
    gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, levels - 1);
    mDayEnvLevels = levels;
    gl.glBindTexture(GL_TEXTURE_2D, 0);
}

void GLRenderer::FreeTexture(RTexture* pTex)
{
    if (!pTex)
    {
        return;
    }
    if (mReady)
    {
        ReleaseTexture(pTex);
    }
    if (mReady && (pTex->mEmissiveId || pTex->mGlossId || pTex->mNormalId || pTex->mGroundId))
    {
        // A draw waiting for Flush may sample them.
        Flush();
    }
    if (mReady && pTex->mGroundId)
    {
        gl.glDeleteTextures(1, &pTex->mGroundId);
    }
    if (mReady && pTex->mEmissiveId)
    {
        gl.glDeleteTextures(1, &pTex->mEmissiveId);
    }
    if (mReady && pTex->mGlossId)
    {
        gl.glDeleteTextures(1, &pTex->mGlossId);
    }
    if (mReady && pTex->mNormalId)
    {
        gl.glDeleteTextures(1, &pTex->mNormalId);
    }
#if defined(GTA2GL_KEEP_TEXTURES)
    mTextures.erase(pTex);
#endif
    delete pTex;
}

void GLRenderer::BeginScene()
{
    mStateValid = false;
    mHeatVerts.clear();
    mHeatDraws.clear();
}

void GLRenderer::EndScene()
{
    Flush();
}

// Draws after this only inside the rectangle (logical pixels, top left origin, as Clear's), the whole frame again for
// one that covers it.
void GLRenderer::SetClipRect(f32 left, f32 top, f32 right, f32 bottom)
{
    if (!mReady)
    {
        return;
    }
    mClipping = left > 0 || top > 0 || right < mLogicalW || bottom < mLogicalH;
    mClip[0] = left;
    mClip[1] = top;
    mClip[2] = right;
    mClip[3] = bottom;
    mBatchClip = -1;
    if (mBatch.empty())
    {
        ApplyClip();
    }
}

void GLRenderer::ApplyClip()
{
    ApplyClipRect(mClipping, mClip);
}

void GLRenderer::ApplyClipRect(bool clipping, const f32* pRect)
{
    if (!clipping)
    {
        gl.glDisable(GL_SCISSOR_TEST);
        return;
    }
    const f32 sx = (f32)mTargetW / mLogicalW;
    const f32 sy = (f32)mTargetH / mLogicalH;
    // Rounded outward: every pixel the rectangle touches stays drawable.
    const GLint x0 = (GLint)floorf(pRect[0] * sx), y0 = (GLint)floorf(pRect[1] * sy);
    const GLint x1 = (GLint)ceilf(pRect[2] * sx), y1 = (GLint)ceilf(pRect[3] * sy);
    gl.glEnable(GL_SCISSOR_TEST);
    gl.glScissor(x0, y0, x1 - x0, y1 - y0);
}

void GLRenderer::CreateLightGrid()
{
    GLuint* pTex[2] = {&mLightCellTex, &mLightIndexTex};
    for (int i = 0; i < 2; i++)
    {
        gl.glGenTextures(1, pTex[i]);
        gl.glActiveTexture(GL_TEXTURE0 + (i ? kLightIndexUnit : kLightCellUnit));
        gl.glBindTexture(GL_TEXTURE_2D, *pTex[i]);
        gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
    }
    // Every light in every cell at most.
    const s32 rows = kMaxLights * kLightGrid * kLightGrid / kLightIndexWidth;
    mLightCells.assign((size_t)kLightGrid * kLightGrid * 2, 0);
    mLightIndices.assign((size_t)kLightIndexWidth * rows, 0);
    gl.glActiveTexture(GL_TEXTURE0 + kLightCellUnit);
    gl.glTexImage2D(GL_TEXTURE_2D, 0, GL_RG32UI, kLightGrid, kLightGrid, 0, GL_RG_INTEGER, GL_UNSIGNED_INT, &mLightCells[0]);
    gl.glActiveTexture(GL_TEXTURE0 + kLightIndexUnit);
    gl.glTexImage2D(GL_TEXTURE_2D, 0, GL_R8UI, kLightIndexWidth, rows, 0, GL_RED_INTEGER, GL_UNSIGNED_BYTE, &mLightIndices[0]);
    gl.glActiveTexture(GL_TEXTURE0);
    mLightGrid[0] = mLightGrid[1] = mLightGrid[2] = mLightGrid[3] = 0.0f;
}

// Each grid cell's lights: those whose reach (a square round the sphere's disc, a little wider for the fragments'
// rounding) overlaps it, in their order, so that a pixel sums the same lights in the same order as over all of them.
void GLRenderer::BinLights(const RLight* pLights, s32 count)
{
    if (!mLightCellTex)
    {
        return;
    }
    const f32 kMargin = 0.01f;
    f32 x0 = 0.0f, y0 = 0.0f, x1 = 0.0f, y1 = 0.0f;
    for (s32 i = 0; i < count; i++)
    {
        const RLight& l = pLights[i];
        const f32 r = l.radius + kMargin;
        x0 = i ? std::min(x0, l.x - r) : l.x - r;
        y0 = i ? std::min(y0, l.y - r) : l.y - r;
        x1 = i ? std::max(x1, l.x + r) : l.x + r;
        y1 = i ? std::max(y1, l.y + r) : l.y + r;
    }
    const f32 sx = count ? kLightGrid / std::max(x1 - x0, 1e-3f) : 0.0f;
    const f32 sy = count ? kLightGrid / std::max(y1 - y0, 1e-3f) : 0.0f;
    const auto cellOf = [](f32 v) { return v < 0.0f ? 0 : (v >= kLightGrid ? kLightGrid - 1 : (s32)v); };
    u32* pCells = &mLightCells[0];
    memset(pCells, 0, mLightCells.size() * sizeof(u32));
    for (int pass = 0; pass < 2; pass++)
    {
        for (s32 i = 0; i < count; i++)
        {
            const RLight& l = pLights[i];
            const f32 r = l.radius + kMargin;
            const s32 cx0 = cellOf((l.x - r - x0) * sx), cx1 = cellOf((l.x + r - x0) * sx);
            const s32 cy0 = cellOf((l.y - r - y0) * sy), cy1 = cellOf((l.y + r - y0) * sy);
            for (s32 cy = cy0; cy <= cy1; cy++)
            {
                for (s32 cx = cx0; cx <= cx1; cx++)
                {
                    u32* pCell = &pCells[(cy * kLightGrid + cx) * 2];
                    if (pass == 0)
                    {
                        pCell[1]++;
                    }
                    else
                    {
                        mLightIndices[pCell[0] + pCell[1]++] = (u8)i;
                    }
                }
            }
        }
        if (pass == 0)
        {
            // Each cell's first index, then its count again from 0 for the second pass.
            u32 start = 0;
            for (s32 c = 0; c < kLightGrid * kLightGrid; c++)
            {
                pCells[c * 2] = start;
                start += pCells[c * 2 + 1];
                pCells[c * 2 + 1] = 0;
            }
        }
    }
    const u32 total = pCells[(kLightGrid * kLightGrid - 1) * 2] + pCells[(kLightGrid * kLightGrid - 1) * 2 + 1];
    gl.glActiveTexture(GL_TEXTURE0 + kLightCellUnit);
    gl.glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, kLightGrid, kLightGrid, GL_RG_INTEGER, GL_UNSIGNED_INT, pCells);
    if (total)
    {
        gl.glActiveTexture(GL_TEXTURE0 + kLightIndexUnit);
        gl.glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, kLightIndexWidth, (total + kLightIndexWidth - 1) / kLightIndexWidth,
                           GL_RED_INTEGER, GL_UNSIGNED_BYTE, &mLightIndices[0]);
    }
    gl.glActiveTexture(GL_TEXTURE0);
    mLightGrid[0] = x0;
    mLightGrid[1] = y0;
    mLightGrid[2] = sx;
    mLightGrid[3] = sy;
}

void GLRenderer::SetLights(const RLight* pLights, s32 count, const f32* pAmbient, f32 unlitAmbient)
{
    if (!mReady)
    {
        return;
    }
    Flush();
    if (count > mMaxLights)
    {
        count = mMaxLights;
    }
    // The block's three arrays, each mMaxLights long.
    static f32 data[kMaxLights * 12];
    const s32 max = mMaxLights;
    for (s32 i = 0; i < count; i++)
    {
        const RLight& l = pLights[i];
        f32* pos = &data[i * 4];
        f32* col = &data[max * 4 + i * 4];
        pos[0] = l.x, pos[1] = l.y, pos[2] = l.z, pos[3] = l.radius;
        col[0] = l.r, col[1] = l.g, col[2] = l.b, col[3] = l.ceiling;
        f32* dir = &data[max * 8 + i * 4];
        dir[0] = l.dx, dir[1] = l.dy, dir[2] = l.width, dir[3] = l.beam;
        mBeamLight[i] = l.beam > 0.0f;
    }
    if (max > 0)
    {
        gl.glBindBuffer(GL_UNIFORM_BUFFER, mLightUbo);
        // Only the lights given: the shader reads none past count (its lists and grid index them).
        for (s32 a = 0; a < 3 && count > 0; a++)
        {
            gl.glBufferSubData(GL_UNIFORM_BUFFER, a * max * 16, count * 16, &data[a * max * 4]);
        }
        BinLights(pLights, count);
    }
    mNumLights = count;
    mAmbient[0] = pAmbient[0], mAmbient[1] = pAmbient[1], mAmbient[2] = pAmbient[2];
    mUnlitAmbient = unlitAmbient;
    mNight = 1.0f - unlitAmbient;
    if (mNight < 0.0f) mNight = 0.0f;
    if (mNight > 1.0f) mNight = 1.0f;
    mStateValid = false;
}

namespace
{
void SetVolumeParameters(const GLFuncs& gl)
{
    gl.glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    gl.glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    gl.glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    gl.glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    gl.glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
    gl.glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MAX_LEVEL, 0);
}
} // namespace

void GLRenderer::SetOcclusion(const u8* pCells, s32 width, s32 height, s32 depth, f32 strength)
{
    if (!mReady)
    {
        return;
    }
    Flush();
    mAoStrength = strength;
    mStateValid = false;
    if (!pCells)
    {
        return;
    }
    if (!mOccTex)
    {
        gl.glGenTextures(1, &mOccTex);
        gl.glGenTextures(2, mAoTex);
        gl.glGenFramebuffers(1, &mAoFbo);
    }
    gl.glActiveTexture(GL_TEXTURE0 + kOcclusionUnit);
    gl.glBindSampler(kOcclusionUnit, 0); // GROUND PHOTOS (P20) leave their nearest one here
    gl.glBindTexture(GL_TEXTURE_3D, mOccTex);
    gl.glTexImage3D(GL_TEXTURE_3D, 0, GL_R8, width, height, depth, 0, GL_RED, GL_UNSIGNED_BYTE, pCells);
    SetVolumeParameters(gl);

    // The baked volumes: a point every half block, the map's edges and the top of its levels included.
    const s32 grid[3] = {width * 2 + 1, height * 2 + 1, depth + 1};
    const bool resized = grid[0] != mAoGrid[0] || grid[1] != mAoGrid[1] || grid[2] != mAoGrid[2];
    const GLenum formats[2] = {GL_RGBA8, GL_R8};
    const GLenum layouts[2] = {GL_RGBA, GL_RED};
    const s32 units[2] = {kAoSidesUnit, kAoUpUnit};
    for (s32 i = 0; i < 2; i++)
    {
        gl.glActiveTexture(GL_TEXTURE0 + units[i]);
        gl.glBindTexture(GL_TEXTURE_3D, mAoTex[i]);
        if (resized)
        {
            gl.glTexImage3D(GL_TEXTURE_3D, 0, formats[i], grid[0], grid[1], grid[2], 0, layouts[i], GL_UNSIGNED_BYTE, NULL);
            SetVolumeParameters(gl);
        }
    }
    gl.glActiveTexture(GL_TEXTURE0);
    mAoGrid[0] = grid[0], mAoGrid[1] = grid[1], mAoGrid[2] = grid[2];

    gl.glBindFramebuffer(GL_FRAMEBUFFER, mAoFbo);
    const GLenum two[2] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1};
    gl.glDrawBuffers(2, two);
    gl.glViewport(0, 0, grid[0], grid[1]);
    gl.glDisable(GL_BLEND);
    gl.glUseProgram(mAoBakeProgram);
    gl.glUniform3f(mUniBakeOccScale, 1.0f / width, 1.0f / height, 1.0f / depth);
    for (s32 z = 0; z < grid[2]; z++)
    {
        gl.glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, mAoTex[0], 0, z);
        gl.glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, mAoTex[1], 0, z);
        gl.glUniform1f(mUniBakeZ, (f32)z);
        DrawFullscreen();
    }
    BindTarget();
}

void GLRenderer::SetSunVolume(const u8* pCells, s32 width, s32 height, s32 depth)
{
    if (!mReady)
    {
        return;
    }
    Flush();
    mStateValid = false;
    mSunVolume = pCells != NULL;
    if (!pCells)
    {
        return;
    }
    if (!mSunTex)
    {
        gl.glGenTextures(1, &mSunTex);
    }
    // Each column's highest run of blocks that are any solid: its bottom and top level and its most solid block's value.
    // The rays walk the columns only, not the levels, and stop above the highest block.
    const size_t level = (size_t)width * height;
    mSunSpans.assign(level * 4, 0);
    s32 top = 0;
    for (size_t i = 0; i < level; i++)
    {
        s32 z = depth - 1;
        while (z >= 0 && !pCells[z * level + i])
        {
            z--;
        }
        if (z < 0)
        {
            continue;
        }
        const s32 spanTop = z + 1;
        u8 solid = 0;
        while (z >= 0 && pCells[z * level + i])
        {
            solid = pCells[z * level + i] > solid ? pCells[z * level + i] : solid;
            z--;
        }
        mSunSpans[i * 4 + 0] = (u8)(z + 1);
        mSunSpans[i * 4 + 1] = (u8)spanTop;
        mSunSpans[i * 4 + 2] = solid;
        top = spanTop > top ? spanTop : top;
    }
    gl.glActiveTexture(GL_TEXTURE0 + kSunUnit);
    gl.glBindTexture(GL_TEXTURE_2D, mSunTex);
    gl.glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, &mSunSpans[0]);
    gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
    gl.glActiveTexture(GL_TEXTURE0);
    mSunGrid[0] = width, mSunGrid[1] = height, mSunGrid[2] = depth;
    mSunTop = top;
}

void GLRenderer::SetWet(f32 wetness, f32 dryness)
{
    mWet = wetness < 0.0f ? -1 : 4 * static_cast<s32>(fminf(wetness, 1.0f) * 8.0f + 0.5f) +
                                    (dryness < 0.0f ? 0 : 64 * (1 + static_cast<s32>(fminf(dryness, 1.0f) * 8.0f + 0.5f)));
    mWetDraws += wetness >= 0.0f ? 1 : 0;
}

void GLRenderer::SetSun(const f32* pDir, f32 share, const f32* pShade, f32 glint)
{
    if (!mReady || (share == mSunShare && glint == mSunGlint && ((share <= 0.0f && glint <= 0.0f) || (!memcmp(pDir, mSunDir, sizeof(mSunDir)) && !memcmp(pShade, mSunShade, sizeof(mSunShade))))))
    {
        return;
    }
    Flush();
    mStateValid = false;
    mSunShare = share;
    mSunGlint = glint;
    if (share > 0.0f || glint > 0.0f)
    {
        memcpy(mSunDir, pDir, sizeof(mSunDir));
        memcpy(mSunShade, pShade, sizeof(mSunShade));
    }
}

void GLRenderer::ApplyState(u32 state, int smooth)
{
    // The blend and the sampler belong to the context, the uniforms to the program in use (mBoundScene).
    if (!mStateValid || state != mAppliedState)
    {
        // A shadow keeps the colour (it writes zero) and takes the larger of the shadow masks.
        gl.glBlendEquation((state & RS_SHADOW) ? GL_MAX : GL_FUNC_ADD);
        if (state & RS_BLEND_ADD)
        {
            gl.glEnable(GL_BLEND);
            gl.glBlendFunc(GL_ONE, mTargetsShadows ? GL_ONE_MINUS_SRC_ALPHA : GL_ONE);
        }
        else if (state & RS_BLEND_ALPHA)
        {
            gl.glEnable(GL_BLEND);
            gl.glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        }
        else
        {
            gl.glDisable(GL_BLEND);
        }
        gl.glBindSampler(0, (state & kStateMipmap) ? mSamplerMip : (state & RS_FILTER_LINEAR) ? mSamplerLinear : mSamplerNearest);
        mAppliedState = state;
        mStateValid = true;
    }
    SceneProgram& sp = mScene[mBoundScene];
    const bool fresh = sp.mEpoch != mEpoch;
    sp.mEpoch = mEpoch;
    if (fresh || sp.mScaleSet[0] != 2.0f / mLogicalW || sp.mScaleSet[1] != 2.0f / mLogicalH)
    {
        sp.mScaleSet[0] = 2.0f / mLogicalW;
        sp.mScaleSet[1] = 2.0f / mLogicalH;
        gl.glUniform2f(sp.mScale, sp.mScaleSet[0], sp.mScaleSet[1]);
    }
    if (fresh || smooth != sp.mSmoothSet)
    {
        sp.mSmoothSet = smooth;
        gl.glUniform1i(sp.mSmooth, smooth);
    }
    // The values that do not depend on the state: their changes all clear mStateValid.
    if (fresh && mActiveScene == kSceneEnhanced)
    {
        gl.glUniform1i(sp.mPerPixel, mOptions.mPerPixelLighting ? 1 : 0);
        gl.glUniform1i(sp.mNumLights, mNumLights);
        gl.glUniform4f(sp.mLightGrid, mLightGrid[0], mLightGrid[1], mLightGrid[2], mLightGrid[3]);
        gl.glUniform3f(sp.mAmbient, mAmbient[0], mAmbient[1], mAmbient[2]);
        gl.glUniform1f(sp.mUnlitAmbient, mUnlitAmbient);
        static const char* sAoDebug = getenv("GTA2_AO_DEBUG");
        gl.glUniform1f(sp.mAo, mAoStrength);
        gl.glUniform1i(sp.mAoDebug, sAoDebug && atoi(sAoDebug) ? 1 : 0);
        gl.glUniform3f(sp.mAoGrid, (f32)mAoGrid[0], (f32)mAoGrid[1], (f32)mAoGrid[2]);
        // Y2K Madness: SetLights, SetOptions, SetSun and SetSunVolume all clear mStateValid.
        gl.glUniform1f(sp.mNight, mNight);
        const bool full = mOptions.mFullReflections && mSkyTex;
        gl.glUniform1i(sp.mDayReflections, full ? 2 : mOptions.mDayReflections ? 1 : 0);
        gl.glUniform1i(sp.mHasWalls, full && mWallTex ? 1 : 0);
        if (full)
        {
            // The night's sky has no sun to turn to.
            const f32 turns[2] = {mSkyFrom == 3 ? 0.0f : mSkySunU[mSkyFrom] - mSkySunTurn, mSkyTo == 3 ? 0.0f : mSkySunU[mSkyTo] - mSkySunTurn};
            gl.glUniform4f(sp.mSkies, (f32)mSkyFrom, turns[0], (f32)mSkyTo, turns[1]);
            gl.glUniform1f(sp.mSkyBlend, mSkyFrom == mSkyTo ? 0.0f : mSkyBlend);
        }
        gl.glUniform1i(sp.mSpriteSpecular, mOptions.mSpriteSpecular ? 1 : 0);
        gl.glUniform1f(sp.mWetLook, mOptions.mWetLook);
        const bool sun = mSunVolume && mSunShare > 0.0f;
        gl.glUniform1f(sp.mSun, sun ? mSunShare : 0.0f);
        const f32 glint = mOptions.mSunGlint ? mSunGlint : 0.0f;
        gl.glUniform1f(sp.mSunGlint, glint);
        if (sun || glint > 0.0f)
        {
            gl.glUniform3f(sp.mSunDir, mSunDir[0], mSunDir[1], mSunDir[2]);
        }
        if (glint > 0.0f)
        {
            gl.glUniform1f(sp.mEnvTurn, mDayEnvSunU - atan2f(mSunDir[1], mSunDir[0]) / 6.2831853f - 0.5f);
        }
        if (sun)
        {
            gl.glUniform3f(sp.mSunShade, mSunShade[0], mSunShade[1], mSunShade[2]);
            gl.glUniform4f(sp.mSunGrid, (f32)mSunGrid[0], (f32)mSunGrid[1], (f32)mSunGrid[2], (f32)mSunTop);
        }
        static const char* sSunDebug = getenv("GTA2_SUN_DEBUG");
        gl.glUniform1i(sp.mSunDebug, sSunDebug ? atoi(sSunDebug) : 0);
        sp.mSidecarsSet = -1;
        sp.mWetSet = -2;
        sp.mGlassSet = -2;
        sp.mGroundConstSet = -2;
        sp.mGroundOpaqueSet = -2;
    }
    if (!fresh && state == sp.mState)
    {
        return;
    }
    sp.mState = state;
    gl.glUniform1i(sp.mUseTex, (state & RS_NO_TEXTURE) ? 0 : 1);
    if (mActiveScene == kSceneEnhanced)
    {
        gl.glUniform1i(sp.mAdditive, (state & RS_BLEND_ADD) ? (mTargetsShadows ? 2 : 1) : 0);
    }
    if (state & RS_PIXEL_EXACT)
    {
        gl.glUniform2f(sp.mOffset, 0.0f, 0.0f);
        gl.glUniform1f(sp.mSampleShift, 0.0f);
    }
    else if (mTargetsSamples)
    {
        // Edges of integer quads on pixel boundaries, so MSAA leaves them sharp; texels sampled
        // where D3D's pixel centres would see them.
        gl.glUniform2f(sp.mOffset, mOffsetX - 0.5f, mOffsetY - 0.5f);
        gl.glUniform1f(sp.mSampleShift, mSampleShift + 0.5f * mTargetW / mLogicalW);
    }
    else
    {
        gl.glUniform2f(sp.mOffset, mOffsetX, mOffsetY);
        gl.glUniform1f(sp.mSampleShift, mSampleShift);
    }
}

bool GLRenderer::ListsBeam(const u32* pLights) const
{
    if (pLights[0] == 0xFFFFFFFFu)
    {
        return true;
    }
    for (int k = 0; k < 8; k++)
    {
        const u32 b = (pLights[k >> 2] >> (8 * (k & 3))) & 255u;
        if (!b)
        {
            return false;
        }
        if (mBeamLight[b - 1])
        {
            return true;
        }
    }
    return false;
}

void GLRenderer::DrawTriangles(const RVertex* pVerts, s32 count, RTexture* pTex, u32 state)
{
    if (!mReady || count <= 0)
    {
        return;
    }
    if (!pTex || !pTex->mId)
    {
        state |= RS_NO_TEXTURE;
        pTex = 0;
    }
    if (pVerts[0].lit <= 0.5f)
    {
        state |= kStateUnlit;
    }
    else if (!ListsBeam(pVerts[0].lights))
    {
        state |= kStateNoBeam;
    }
    const GLuint id = pTex ? pTex->DrawId() : 0;
    if ((s32)mBatch.size() + count > kMaxBatchVerts)
    {
        Flush();
    }
    if (mBatchClip < 0)
    {
        const BatchClip clip = {mClipping, {mClip[0], mClip[1], mClip[2], mClip[3]}};
        mClips.push_back(clip);
        mBatchClip = (s32)mClips.size() - 1;
    }
    GLuint sidecars[4];
    s32 sidecarLevels[4];
    Sidecars(pTex, sidecars, sidecarLevels);
    s32 groundConst = -1;
    // Classify pure ground tiles into const (no mask/map), plain (warp-free/soil-free masked), or full (borders).
    if (sidecars[3] && !sidecars[0] && !sidecars[1] && !sidecars[2] && mWet < 0 && mGlass < 0)
    {
        u8 flags = 32, bConst = 0, gConst = 0, rConst = 255;
        if (mGroundHasBlocks)
        {
            f32 minX = pVerts[0].wx, maxX = minX, minY = pVerts[0].wy, maxY = minY;
            for (s32 i = 1; i < count; i++)
            {
                minX = std::min(minX, pVerts[i].wx);
                maxX = std::max(maxX, pVerts[i].wx);
                minY = std::min(minY, pVerts[i].wy);
                maxY = std::max(maxY, pVerts[i].wy);
            }
            const auto clampB = [](s32 v) { return v < 0 ? 0 : (v > 255 ? 255 : v); };
            const s32 bx0 = clampB(static_cast<s32>(floorf(minX + 1e-4f)));
            s32 bx1 = clampB(static_cast<s32>(floorf(maxX - 1e-4f)));
            if (bx1 < bx0) bx1 = bx0;
            const s32 by0 = clampB(static_cast<s32>(floorf(minY + 1e-4f)));
            s32 by1 = clampB(static_cast<s32>(floorf(maxY - 1e-4f)));
            if (by1 < by0) by1 = by0;
            const GroundBlock& b0 = mGroundBlocks[static_cast<size_t>(by0) * 256 + bx0];
            flags = b0.mFlags;
            bConst = b0.mBConst;
            gConst = b0.mGConst;
            rConst = b0.mRConst;
            for (s32 by = by0; by <= by1; by++)
            {
                for (s32 bx = bx0; bx <= bx1; bx++)
                {
                    const GroundBlock& blk = mGroundBlocks[static_cast<size_t>(by) * 256 + bx];
                    flags |= blk.mFlags;
                    if (blk.mBConst != bConst) flags |= 1u;
                    if (blk.mGConst != gConst) flags |= 64u;
                }
            }
        }
        const bool lotVaries = (flags & 1u) != 0;
        const u8 rMask = static_cast<u8>((flags >> 1) & 31u);
        const bool gVaries = (flags & 64u) != 0;
        const auto resolvePlain = [&](s32 c, s32* outM) -> bool
        {
            if (c == 255 || c == 4 || c == 6 || c == 7) { *outM = c; return true; }
            if (c == 5 || c == 8) { if (gVaries) return false; *outM = gConst > 0 ? 2000 + gConst : c; return true; }
            if (c == 13) { if (gVaries) return false; *outM = gConst > 0 ? 1000 + gConst : 255; return true; }
            if (lotVaries) return false;
            if (c >= 9 && c <= 12) { *outM = bConst > 0 ? 500 + bConst : c; return true; }
            if (c < 4)
            {
                if ((rMask & (15u & ~(1u << c))) == 0) { *outM = bConst > 0 ? 500 + bConst : c; return true; }
                if (rConst < 4 && rMask == (1u << rConst)) { *outM = bConst > 0 ? 500 + bConst : rConst; return true; }
            }
            return false;
        };
        s32 resolvedM = -1;
        if (pTex->mGroundConst >= 0 && resolvePlain(pTex->mGroundConst, &resolvedM))
        {
            sidecars[3] = 0; // no mask/map texture bind; identical resolvedM batches across tiles
            if (resolvedM != 255)
            {
                groundConst = resolvedM;
                state |= kStateGroundConst;
            }
        }
        else
        {
            const u8 mb = pTex->mGroundMaskBits;
            bool plainOk = true;
            for (s32 c = 0; c < 4 && plainOk; c++)
            {
                if ((mb & (1u << c)) && !resolvePlain(c, &resolvedM))
                {
                    plainOk = false;
                }
                else if ((mb & (1u << c)) && resolvedM == 3 && (rMask & 3u) != 0)
                {
                    plainOk = false;
                }
            }
            if (plainOk && (mb & 0x40u) && lotVaries) plainOk = false;
            if (plainOk && (mb & 0xA0u) && gVaries) plainOk = false;
            state |= plainOk ? kStateGroundPlain : kStateGroundFull;
        }
    }
    const s32 groundOpaque = (state & kStateGroundConst) && pTex && pTex->mOpaque ? 1 : 0;
    if (mDraws.empty() || id != mBatchTex || state != mBatchState || mDraws.back().mClip != mBatchClip ||
        memcmp(mDraws.back().mSidecar, sidecars, sizeof(sidecars)) != 0 || mDraws.back().mWet != mWet || mDraws.back().mGlass != mGlass ||
        mDraws.back().mGroundConst != groundConst || mDraws.back().mGroundOpaque != groundOpaque)
    {
        const BatchDraw draw = {(s32)mBatch.size(), 0, id, pTex ? pTex->mLevels : 1, state, mBatchClip,
                                {sidecars[0], sidecars[1], sidecars[2], sidecars[3]}, {sidecarLevels[0], sidecarLevels[1], sidecarLevels[2], sidecarLevels[3]}, mWet, mGlass, groundConst, groundOpaque};
        mDraws.push_back(draw);
        mBatchTex = id;
        mBatchState = state;
    }
    mDraws.back().mCount += count;
    const size_t first = mBatch.size();
    mBatch.insert(mBatch.end(), pVerts, pVerts + count);
    const f32 layer = pTex ? (f32)pTex->DrawLayer() : 0.0f;
    for (size_t i = first; i + 2 < mBatch.size(); i += 3)
    {
        RVertex* pTri = &mBatch[i];
        // A triangle of one depth interpolates alike at any w; w 1 keeps clip coordinates and 1/w in range for low
        // precision GPUs (the HUD comes with 1/w 0.0001).
        if (pTri[0].rhw == pTri[1].rhw && pTri[0].rhw == pTri[2].rhw)
        {
            pTri[0].rhw = pTri[1].rhw = pTri[2].rhw = 1.0f;
        }
        const f32 face = pTri[0].ao > 0.0f || (state & kStateGroundAny) ? AxisFace(pTri) : 0.0f;
        for (int c = 0; c < 3; c++)
        {
            pTri[c].layer = layer;
            pTri[c].face = face;
        }
    }
}

// Y2K Madness: the masks Flush binds for pTex: emissive with EMISSIVE, gloss with SPRITE SPECULAR, DAY REFLECTIONS or SUN ON
// CARS, normal with the last two; all 0 with the options off, so draws then split as upstream's.
void GLRenderer::Sidecars(const RTexture* pTex, GLuint* pIds, s32* pLevels) const
{
    // Dry blood (SetWet) has no sheen: without masks its shapes and ages share draws.
    if (mWet >= 0 && !(mWet & 63))
    {
        pTex = NULL;
    }
    pIds[0] = pTex && mOptions.mEmissive ? pTex->mEmissiveId : 0;
    pIds[1] = pTex && (mOptions.mSpriteSpecular || mOptions.Normals()) ? pTex->mGlossId : 0;
    pIds[2] = pTex && mOptions.Normals() ? pTex->mNormalId : 0;
    pIds[3] = pTex && mGroundTex && mGroundMapId ? pTex->mGroundId : 0;
    pLevels[3] = 1;
    pLevels[0] = pIds[0] ? pTex->mEmissiveLevels : 1;
    pLevels[1] = pIds[1] ? pTex->mGlossLevels : 1;
    pLevels[2] = pIds[2] ? pTex->mNormalLevels : 1;
}

// A shadow draw writes only the mask; a primitive without per pixel lighting needs no lights at all.
int GLRenderer::EnhancedVariant(u32 state)
{
    if (state & RS_SHADOW)
    {
        return kSceneShadow;
    }
    const int offset = (state & kStateUnlit) ? 1 : (state & kStateNoBeam) ? 2 : 0;
    if (state & kStateGroundConst)
    {
        return kSceneEnhancedGroundConst + offset;
    }
    if (state & kStateGroundPlain)
    {
        return kSceneEnhancedGroundPlain + offset;
    }
    if (state & kStateGroundFull)
    {
        return kSceneEnhancedGroundFull + offset;
    }
    if (state & kStateUnlit)
    {
        return kSceneUnlit;
    }
    return (state & kStateNoBeam) ? kSceneNoBeam : kSceneEnhanced;
}

// SHATTERED GLASS (P23). The pending draws go first: one of them may sample the slot.
void GLRenderer::UploadGlass(s32 slot, s32 width, s32 height, const u32* pRgba)
{
    if (!mReady || slot < 0 || slot >= kGlassSlots)
    {
        return;
    }
    Flush();
    gl.glActiveTexture(GL_TEXTURE0 + kGlassUnit);
    UploadTexture2D(&mGlassTex[slot], &mGlassW[slot], &mGlassH[slot], &mGlassLevels[slot], width, height, pRgba, RMIP_ALPHA);
    gl.glActiveTexture(GL_TEXTURE0);
    mHasGlass = true;
    mStateValid = false;
}

void GLRenderer::SetGlass(s32 slot)
{
    mGlass = slot >= 0 && slot < kGlassSlots && mGlassTex[slot] ? slot : -1;
}

void GLRenderer::Flush()
{
    if (mBatch.empty() || !mReady)
    {
        ResetBatch();
        return;
    }
    const bool enhanced = mProgram && (mGroundTex || mOptions.mBloom > 0.0f || mOptions.mPerPixelLighting || mTargetsShadows || mAoStrength > 0.0f || mOptions.mEmissive ||
                                       mOptions.mSpriteSpecular || mOptions.Normals() || (mSunVolume && mSunShare > 0.0f) || mHasGlass);
    const int scene = enhanced ? kSceneEnhanced : kSceneFaithful;
    if (scene != mActiveScene)
    {
        mActiveScene = scene;
        mStateValid = false;
    }
    // The target, program and vertex array stay from the last batch unless something else drew since (mStateValid).
    if (!mStateValid)
    {
        BindTarget();
        gl.glBindVertexArray(mVao);
        gl.glActiveTexture(GL_TEXTURE0);
        mBoundScene = -1;
        mGroundPhotoBound = false;
        mGroundMapBound = false;
        mEpoch++;
    }
    gl.glBindBuffer(GL_ARRAY_BUFFER, mVbo);
    gl.glBufferData(GL_ARRAY_BUFFER, mBatch.size() * sizeof(RVertex), &mBatch[0], GL_STREAM_DRAW);
    s32 appliedClip = -1;
    for (const BatchDraw& d : mDraws)
    {
        if (d.mClip != appliedClip)
        {
            appliedClip = d.mClip;
            ApplyClipRect(mClips[d.mClip].mClipping, mClips[d.mClip].mRect);
        }
        const int program = enhanced ? EnhancedVariant(d.mState) : kSceneFaithful;
        if (program != mBoundScene)
        {
            mBoundScene = program;
            gl.glUseProgram(mScene[program].mId);
        }
        const int smooth = mSmoothMagnify ? !(d.mState & RS_TEXELS)
                           : mOptions.mTextureFilter == 4 && (d.mState & RS_FILTER_LINEAR) ? 2
                                                                                            : 0;
        gl.glBindTexture(GL_TEXTURE_2D_ARRAY, d.mTex ? d.mTex : mWhiteTex);
        const u32 state = mOptions.mTextureFilter == 3 && !mSmoothMagnify ? d.mState & ~RS_FILTER_LINEAR : d.mState;
        const bool mipmap = mOptions.Mipmaps() && d.mTex && d.mLevels > 1 && (state & (RS_FILTER_LINEAR | RS_PIXEL_EXACT)) == RS_FILTER_LINEAR;
        ApplyState(mipmap ? state | kStateMipmap : state, smooth);
        if (enhanced && program != kSceneShadow)
        {
            // Y2K Madness: the texture's sidecar masks (Sidecars) on their units, and the day reflections' sky with a normal
            // mask; the shader's uHas* say which.
            SceneProgram& sp = mScene[program];
            const GLuint envId = d.mSidecar[2] ? mDayEnvId : 0;
            const int bits = (d.mSidecar[0] ? 1 : 0) | (d.mSidecar[1] ? 2 : 0) | (d.mSidecar[2] ? 4 : 0) | (envId ? 8 : 0) | (d.mSidecar[3] ? 16 : 0);
            if (bits != sp.mSidecarsSet)
            {
                sp.mSidecarsSet = bits;
                gl.glUniform1i(sp.mHasEmissive, bits & 1 ? 1 : 0);
                gl.glUniform1i(sp.mHasGloss, bits & 2 ? 1 : 0);
                gl.glUniform1i(sp.mHasNormal, bits & 4 ? 1 : 0);
                gl.glUniform1i(sp.mHasDayEnv, bits & 8 ? 1 : 0);
                gl.glUniform1i(sp.mHasGround, bits & 16 ? 1 : 0);
            }
            if (d.mWet != sp.mWetSet)
            {
                sp.mWetSet = d.mWet;
                gl.glUniform1f(sp.mWet, d.mWet < 0 ? -1.0f : (d.mWet & 63) / 32.0f);
                gl.glUniform1f(sp.mBloodDry, d.mWet < 0 ? -1.0f : ((d.mWet >> 6) - 1) / 8.0f);
            }
            if (d.mGlass != sp.mGlassSet)
            {
                sp.mGlassSet = d.mGlass;
                gl.glUniform1i(sp.mGlass, d.mGlass >= 0 ? 1 : 0);
            }
            if (d.mGlass >= 0)
            {
                gl.glActiveTexture(GL_TEXTURE0 + kGlassUnit);
                gl.glBindTexture(GL_TEXTURE_2D, mGlassTex[d.mGlass]);
                gl.glBindSampler(kGlassUnit, mSamplerLinear);
                gl.glActiveTexture(GL_TEXTURE0);
            }
            static const s32 kSidecarUnits[3] = {kEmissiveUnit, kGlossUnit, kNormalUnit};
            for (int k = 0; k < 3; k++)
            {
                if (d.mSidecar[k])
                {
                    gl.glActiveTexture(GL_TEXTURE0 + kSidecarUnits[k]);
                    gl.glBindTexture(GL_TEXTURE_2D, d.mSidecar[k]);
                    const bool sideMip = mOptions.Mipmaps() && d.mSidecarLevels[k] > 1 &&
                                         (state & (RS_FILTER_LINEAR | RS_PIXEL_EXACT)) == RS_FILTER_LINEAR;
                    gl.glBindSampler(kSidecarUnits[k], sideMip ? mSamplerMip : (state & RS_FILTER_LINEAR) ? mSamplerLinear : mSamplerNearest);
                }
            }
            if (d.mGroundConst >= 0 && d.mGroundConst != sp.mGroundConstSet)
            {
                sp.mGroundConstSet = d.mGroundConst;
                gl.glUniform1i(sp.mGroundConst, d.mGroundConst);
            }
            if (d.mGroundConst >= 0 && d.mGroundOpaque != sp.mGroundOpaqueSet)
            {
                sp.mGroundOpaqueSet = d.mGroundOpaque;
                gl.glUniform1i(sp.mGroundOpaque, d.mGroundOpaque);
            }
            if (d.mGroundConst >= 0 || d.mSidecar[3])
            {
                if (!mGroundPhotoBound)
                {
                    gl.glActiveTexture(GL_TEXTURE0 + kGroundUnit);
                    gl.glBindTexture(GL_TEXTURE_2D_ARRAY, mGroundTex);
                    gl.glBindSampler(kGroundUnit, mGroundSampler);
                    mGroundPhotoBound = true;
                }
                if (d.mSidecar[3])
                {
                    if (!mGroundMapBound)
                    {
                        gl.glActiveTexture(GL_TEXTURE0 + kGroundMapUnit);
                        gl.glBindTexture(GL_TEXTURE_2D, mGroundMapId);
                        gl.glBindSampler(kGroundMapUnit, mSamplerNearest);
                        mGroundMapBound = true;
                    }
                    gl.glActiveTexture(GL_TEXTURE0 + kGroundMaskUnit);
                    gl.glBindTexture(GL_TEXTURE_2D, d.mSidecar[3]);
                    gl.glBindSampler(kGroundMaskUnit, mSamplerNearest);
                }
                gl.glActiveTexture(GL_TEXTURE0);
            }
            if (envId)
            {
                gl.glActiveTexture(GL_TEXTURE0 + kDayEnvUnit);
                gl.glBindTexture(GL_TEXTURE_2D, envId);
                gl.glBindSampler(kDayEnvUnit, mDayEnvSampler);
            }
            if (bits)
            {
                gl.glActiveTexture(GL_TEXTURE0);
            }
        }
        gl.glDrawArrays(GL_TRIANGLES, d.mFirst, (GLsizei)d.mCount);
        mDrawCalls++;
    }
    mVertices += (u32)mBatch.size();
    // GL's clip as SetClipRect last asked, for what draws next without a batch.
    const BatchClip& last = mClips[appliedClip];
    if (last.mClipping != mClipping || (mClipping && memcmp(last.mRect, mClip, sizeof(mClip)) != 0))
    {
        ApplyClip();
    }
    ResetBatch();
}

void GLRenderer::ResetBatch()
{
    mBatch.clear();
    mDraws.clear();
    mClips.clear();
    mBatchClip = -1;
    mBatchTex = 0;
}

void GLRenderer::DrawFullscreen()
{
    gl.glBindVertexArray(mVao);
    gl.glDrawArrays(GL_TRIANGLES, 0, 3);
}

void GLRenderer::CompositeSurface(const u16* pPixels, s32 pitchBytes, s32 width, s32 height, u16 key)
{
    if (!mReady || !pPixels)
    {
        return;
    }
    Flush();
    mSurfaceRgba.resize((size_t)width * height);
    for (s32 y = 0; y < height; y++)
    {
        const u16* row = (const u16*)((const u8*)pPixels + (size_t)y * pitchBytes);
        u32* out = &mSurfaceRgba[(size_t)y * width];
        for (s32 x = 0; x < width; x++)
        {
            const u16 p = row[x];
            if (p == key)
            {
                out[x] = 0;
                continue;
            }
            const u32 r = (p >> 11) & 31, g = (p >> 5) & 63, b = p & 31;
            out[x] = ((r << 3) | (r >> 2)) | (((g << 2) | (g >> 4)) << 8) | (((b << 3) | (b >> 2)) << 16) | 0xFF000000u;
        }
    }
    gl.glBindTexture(GL_TEXTURE_2D, mSurfaceTex);
    if (mSurfaceW != width || mSurfaceH != height)
    {
        gl.glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, &mSurfaceRgba[0]);
        mSurfaceW = width;
        mSurfaceH = height;
    }
    else
    {
        gl.glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, &mSurfaceRgba[0]);
    }

    BindTarget();
    const GLenum buffers[3] = {GL_COLOR_ATTACHMENT0, GL_NONE, GL_COLOR_ATTACHMENT2};
    gl.glDrawBuffers(mTargetsShadows ? 3 : 1, buffers);
    gl.glUseProgram(mPresentProgram);
    gl.glUniform3f(mUniGamma, 1.0f, 1.0f, 1.0f);
    gl.glUniform1i(mUniFlipY, 0);
    gl.glActiveTexture(GL_TEXTURE0);
    gl.glBindSampler(0, mSamplerNearest);
    gl.glEnable(GL_BLEND);
    gl.glBlendEquation(GL_FUNC_ADD);
    gl.glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    DrawFullscreen();
    SetDrawBuffers();
    mStateValid = false;
}

void GLRenderer::FinishFrame()
{
    if (!mReady)
    {
        return;
    }
    Flush();
    // A clip left set must not cut the frame's own passes.
    mClipping = false;
    ApplyClip();
    ResolveMultisample();
    CopyStagedTextures();
    // The shadow mask and the bloom are applied by the final pass (Compose), as the frame is presented.
    mComposeShadows = mTargetsShadows;
    mShadowClearPending = mTargetsShadows;
    mComposeBloom = mTargetsBloom && mOptions.mBloom > 0.0f;
    mPostValid = false;
    if (!mComposeBloom)
    {
        mStateValid = false;
        return;
    }
    gl.glDisable(GL_BLEND);
    gl.glActiveTexture(GL_TEXTURE0);
    gl.glBindSampler(0, mSamplerLinear);

    // Additive contributions, quarter size.
    gl.glBindFramebuffer(GL_FRAMEBUFFER, mBlurFbo[0]);
    gl.glViewport(0, 0, mBlurW, mBlurH);
    gl.glUseProgram(mDownProgram);
    gl.glUniform2f(mUniDownTexel, 1.0f / mTargetW, 1.0f / mTargetH);
    gl.glBindTexture(GL_TEXTURE_2D, mBloomSrcTex);
    DrawFullscreen();

    gl.glUseProgram(mBlurProgram);
    for (int pass = 0; pass < 2; pass++)
    {
        gl.glBindFramebuffer(GL_FRAMEBUFFER, mBlurFbo[1 - pass]);
        gl.glUniform2f(mUniBlurStep, pass == 0 ? 1.0f / mBlurW : 0.0f, pass == 0 ? 0.0f : 1.0f / mBlurH);
        gl.glBindTexture(GL_TEXTURE_2D, mBlurTex[pass]);
        DrawFullscreen();
    }
    mStateValid = false;
}

// The scene's colour with the shadow mask and bloom (FinishFrame) into the bound framebuffer's viewport.
void GLRenderer::Compose(bool flipY, const f32* pGamma, GLuint sampler)
{
    gl.glUseProgram(mComposeProgram);
    gl.glUniform1f(mUniBloomIntensity, mComposeBloom ? mOptions.mBloom : 0.0f);
    gl.glUniform1i(mUniComposeShadows, mComposeShadows ? 1 : 0);
    gl.glUniform3f(mUniComposeGamma, pGamma[0], pGamma[1], pGamma[2]);
    gl.glUniform1i(mUniComposeFlipY, flipY ? 1 : 0);
    gl.glActiveTexture(GL_TEXTURE0);
    gl.glBindTexture(GL_TEXTURE_2D, mFboTex);
    gl.glBindSampler(0, sampler);
    gl.glActiveTexture(GL_TEXTURE1);
    gl.glBindTexture(GL_TEXTURE_2D, mComposeBloom ? mBlurTex[0] : 0);
    gl.glBindSampler(1, mSamplerLinear);
    gl.glActiveTexture(GL_TEXTURE0 + kComposeShadowUnit);
    gl.glBindTexture(GL_TEXTURE_2D, mComposeShadows ? mShadowTex : 0);
    gl.glBindSampler(kComposeShadowUnit, sampler);
    gl.glDisable(GL_BLEND);
    DrawFullscreen();
    gl.glBindSampler(kComposeShadowUnit, 0);
    gl.glBindSampler(1, 0);
    gl.glActiveTexture(GL_TEXTURE0);
    mStateValid = false;
}

void GLRenderer::SetGamma(f32 r, f32 g, f32 b)
{
    mGamma[0] = r > 0.05f ? r : 0.05f;
    mGamma[1] = g > 0.05f ? g : 0.05f;
    mGamma[2] = b > 0.05f ? b : 0.05f;
}

void GLRenderer::Present(s32 drawableW, s32 drawableH)
{
    if (!mReady)
    {
        return;
    }
    Flush();
    gl.glBindFramebuffer(GL_FRAMEBUFFER, 0);
    gl.glViewport(0, 0, drawableW, drawableH);
    gl.glClearColor(0, 0, 0, 1);
    gl.glClear(GL_COLOR_BUFFER_BIT);

    // Keep the aspect ratio of the logical target.
    s32 w = drawableW;
    s32 h = (s32)((long long)drawableW * mLogicalH / mLogicalW);
    if (h > drawableH)
    {
        h = drawableH;
        w = (s32)((long long)drawableH * mLogicalW / mLogicalH);
    }
    gl.glViewport((drawableW - w) / 2, (drawableH - h) / 2, w, h);
    const bool exact = (w == mTargetW && h == mTargetH) || (w % mTargetW == 0 && h % mTargetH == 0);
    if (!mPostValid && (mComposeShadows || mComposeBloom))
    {
        Compose(true, mGamma, exact ? mSamplerNearest : mSamplerLinear);
    }
    else
    {
        gl.glUseProgram(mPresentProgram);
        gl.glUniform3f(mUniGamma, mGamma[0], mGamma[1], mGamma[2]);
        gl.glUniform1i(mUniFlipY, 1);
        gl.glActiveTexture(GL_TEXTURE0);
        gl.glBindTexture(GL_TEXTURE_2D, mPostValid ? mPostTex : mFboTex);
        gl.glBindSampler(0, exact ? mSamplerNearest : mSamplerLinear);
        gl.glDisable(GL_BLEND);
        DrawFullscreen();
    }
    mStateValid = false;
    mNewFrame = true;
    if (drawableW != mDrawableW || drawableH != mDrawableH)
    {
        mDrawableW = drawableW;
        mDrawableH = drawableH;
        UpdateTargetSize();
    }
}

void GLRenderer::PresentImage(const u8* pRgba, s32 width, s32 height, s32 drawableW, s32 drawableH)
{
    if (!mReady || !pRgba || width <= 0 || height <= 0)
    {
        return;
    }
    Flush();
    gl.glBindTexture(GL_TEXTURE_2D, mSurfaceTex);
    if (mSurfaceW != width || mSurfaceH != height)
    {
        gl.glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, pRgba);
        mSurfaceW = width;
        mSurfaceH = height;
    }
    else
    {
        gl.glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, pRgba);
    }
    gl.glBindFramebuffer(GL_FRAMEBUFFER, 0);
    gl.glViewport(0, 0, drawableW, drawableH);
    gl.glClearColor(0, 0, 0, 1);
    gl.glClear(GL_COLOR_BUFFER_BIT);
    s32 w = drawableW;
    s32 h = (s32)((long long)drawableW * height / width);
    if (h > drawableH)
    {
        h = drawableH;
        w = (s32)((long long)drawableH * width / height);
    }
    gl.glViewport((drawableW - w) / 2, (drawableH - h) / 2, w, h);
    gl.glUseProgram(mPresentProgram);
    gl.glUniform3f(mUniGamma, mGamma[0], mGamma[1], mGamma[2]);
    gl.glUniform1i(mUniFlipY, 1);
    gl.glActiveTexture(GL_TEXTURE0);
    gl.glBindSampler(0, w % width == 0 && h % height == 0 ? mSamplerNearest : mSamplerLinear);
    gl.glDisable(GL_BLEND);
    DrawFullscreen();
    mStateValid = false;
}

void GLRenderer::ReadPresented(std::vector<u8>& out, s32 drawableW, s32 drawableH)
{
    out.resize((size_t)drawableW * drawableH * 4);
    if (!mReady)
    {
        return;
    }
    gl.glBindFramebuffer(GL_FRAMEBUFFER, 0);
    gl.glReadPixels(0, 0, drawableW, drawableH, GL_RGBA, GL_UNSIGNED_BYTE, &out[0]);
    const size_t row = (size_t)drawableW * 4;
    std::vector<u8> tmp(row);
    for (s32 y = 0; y < drawableH / 2; y++)
    {
        u8* a = &out[(size_t)y * row];
        u8* b = &out[(size_t)(drawableH - 1 - y) * row];
        memcpy(&tmp[0], a, row);
        memcpy(a, b, row);
        memcpy(b, &tmp[0], row);
    }
}

void GLRenderer::ReadLogical(std::vector<u8>& out)
{
    out.resize((size_t)mTargetW * mTargetH * 4);
    if (!mReady)
    {
        return;
    }
    Flush();
    if (!mPostValid && (mComposeShadows || mComposeBloom))
    {
        if (!mPostTexSized)
        {
            gl.glBindTexture(GL_TEXTURE_2D, mPostTex);
            gl.glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, mTargetW, mTargetH, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
            gl.glBindFramebuffer(GL_FRAMEBUFFER, mPostFbo);
            gl.glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, mPostTex, 0);
            mPostTexSized = true;
        }
        gl.glBindFramebuffer(GL_FRAMEBUFFER, mPostFbo);
        gl.glViewport(0, 0, mTargetW, mTargetH);
        const f32 one[3] = {1.0f, 1.0f, 1.0f};
        Compose(false, one, mSamplerNearest);
        mPostValid = true;
    }
    gl.glBindFramebuffer(GL_FRAMEBUFFER, mPostValid ? mPostFbo : mFbo);
    gl.glReadBuffer(GL_COLOR_ATTACHMENT0);
    gl.glReadPixels(0, 0, mTargetW, mTargetH, GL_RGBA, GL_UNSIGNED_BYTE, &out[0]);
}
