// Modified for Y2K Madness (2026-12-17).
// gbh_* render API on top of IRenderer. Logic ported from GTA2Hax d3ddll.cpp; portable C++.
#include "gbh_api.hpp"
#include "port_exports.hpp"
#include "cmdlog.hpp"
#include "renderer.hpp"
#include <SDL3/SDL.h>
#include <algorithm>
#include <ctype.h>
#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <map>
#include <unordered_map>
#include <unordered_set>
#include <vector>

extern bool port_ModArtOn();

namespace
{
struct SGlobals
{
    u32 mNumPolysDrawn;
    u32 mNumTextureSwaps;
    u32 mNumBatchFlushes;
    u32 mSceneTime;
    u32 mCacheSizes[12];
    u32 mCacheSizes2[12];
    u32 mCacheHitRates[12];
    u32 mCacheUnknown[12];
    void* mCaches[12];
};

const u32 kSGlobalsValues[] = {10, 62, 62, 88, 1, 0, 110, 126, 126, 40, 10, 0};

// Texture variants, as the original keeps two palettes per palette id: opaque draws use the
// opaque texture format (RGB565 in the reference), draws with alpha flags the alpha format (ARGB4444).
enum
{
    kOpaque = 0,
    kAlpha = 1,
};

// field_18_pPaltData of a texture points at m565, the start of this struct.
struct PalEntry
{
    u16 m565[512];
    u32 mRgba[2][256];
    u32 mRaw[256]; // game palette colours, 0x00RRGGBB
};

// field_1C_ptr of a texture.
const s32 kMaxSubFrames = 8;
struct TexData
{
    RTexture* mTex[2];
    bool mDirty[2];
    bool mImage; // 16-bit TGA image, already converted to mPixels
    bool mHires; // HD PNG override loaded (UVs scaled to 1/texW, 1/texH)
    std::string mImagePath; // optional data/hires/frontend/<stem>.png override path
    s32 mPalId;  // physical palette id assigned to this texture (-1 if unknown)
    u32 mEpoch;  // gTextureEpoch of the last conversion
    std::vector<u32> mPixels;
    RTexture* mSubTex[2][kMaxSubFrames - 1];
    bool mSubDirty[2][kMaxSubFrames - 1];
    bool mSubHires[2][kMaxSubFrames - 1];
    // Quad growth (width, height) of an oversize HD sprite, per variant and sub-frame (0 = base).
    f32 mGrow[2][kMaxSubFrames][2];
    TexData* mAltOf; // an alternate weapon or standing set: the texture data it stands in for
};

struct ImageEntry
{
    s32 mLoaded;
    u32 mWidth;
    u32 mHeight;
    STexture* mTexture;
};

struct LightInternal
{
    u32 mFlags;
    f32 mBrightness;
    f32 mRadius;
    f32 mRadiusSquared;
    f32 mInvRadius;
    f32 mX, mY, mZ;
    f32 mR, mG, mB;
    f32 mDx, mDy, mWidth, mBeam;
    f32 mCeiling; // the height its light fades out above (port_LampLight)
};

IRenderer* gRenderer;
// The heat of the quads being drawn (port_HeatLevel): above 0, flames that go into HEAT HAZE's heat mask.
f32 gHeatLevel;
SGlobals gGlobals;
PalEntry* gPals[16384];
std::vector<ImageEntry> gImages;
LightInternal gLights[256];
u32 gNumLights;
// Bumped whenever the lights are reset, added or removed: NearLights' grid follows it.
u32 gLightsVersion;
// Whether the last gbh_AddLight found room and kept the light, for port_LampLight.
bool gLightAdded;
// The blocks MapRenderer walks at layer 0, its widest (gbh_SetCamera): lights that reach none are left out.
f32 gLightArea[4];
bool gLightAreaSet;
// Red, green and blue; tinted only by port_SetAmbient.
f32 gAmbient[3] = {255.0f, 255.0f, 255.0f};
// The game's and the port's lights scaled by it (the DAY-NIGHT CYCLE's fade).
f32 gLightScale = 1.0f;
// Ambient occlusion (port_SetOcclusion): 0 when off.
f32 gAoStrength;
// Downward ceiling for map lights (gl_lamp_hemisphere, set via port_SetLampHemisphere; bit 18 set by Map_0x370::UpdateLights).
const u32 kMapLightBit = 0x40000;
bool gLampHemisphere = false;
// The game's tile and sprite vertices (port_SetGameVerts): pVerts[4..7] are world positions, LIGHTING or not.
const void* gpGameVerts[2];
// The HUD's quad (port_SetGameVerts): FLAG_LIGHTING on it, but nothing after its corners.
const void* gpScreenVerts;
// The last blocks port_SetOcclusion gave, sent again to a new renderer (gbh_InitDLL) at its first scene.
const u8* gpAoCells;
s32 gAoSize[3];
bool gAoResend;
// SUN SHADOWS (port_SetSunVolume, port_SetSun): the blocks last given, sent again to a new renderer as gpAoCells are,
// and the sun's share of the day's light, 0 off.
const u8* gpSunCells;
s32 gSunSize[3];
bool gSunResend;
f32 gSunShare;
f32 gSunGlint; // SUN ON CARS: the daylight while on
f32 gWindow[4];
s32 gScreenTable[1700];
u32 gTextureId;
u32 gSceneCount;
CmdLog gCmd;
const u32* gFlipCounter;

void LogCall(const char* func, u32 flags, STexture* t, u32 colour)
{
    if (!gCmd.Enabled())
    {
        return;
    }
    if (gFlipCounter)
    {
        gCmd.Update(*gFlipCounter);
    }
    gCmd.Call(func, flags, t ? t->field_0_id : 0, t ? t->field_E_width : 0, t ? t->field_10_height : 0, colour & 0xFF);
}

// Same fields as the reference log of the D3D calls: D3D render state values, texel units.
void LogPrim(const Vert* pVerts, s32 count, u32 state, STexture* t, bool blit)
{
    if (!gCmd.Active())
    {
        return;
    }
    u32 st[5] = {0, 0, 0, 2, 2};
    if (state & RS_BLEND_ADD)
    {
        st[0] = 1, st[1] = 2, st[2] = 2;
    }
    else if (state & RS_BLEND_ALPHA)
    {
        st[0] = 1, st[1] = 5, st[2] = 6;
    }
    if (!(state & RS_FILTER_LINEAR))
    {
        st[3] = st[4] = 1;
    }
    gCmd.Prim(blit ? "blit" : (count == 4 ? "fan" : "list"), count, st, t ? t->field_0_id : 0, t ? t->field_E_width : 0,
              t ? t->field_10_height : 0);
    for (s32 i = 0; i < count; i++)
    {
        gCmd.Vertex(pVerts[i].x, pVerts[i].y, pVerts[i].z, pVerts[i].w, pVerts[i].diff, pVerts[i].spec, pVerts[i].u, pVerts[i].v);
    }
}
u32 gTraceScene; // GTA2GL_TRACE=<scene>: logs the draw calls of that scene to stderr
bool gTrueColour;   // option: 8-bit palette channels instead of the original's 16-bit textures
bool gMipmaps;      // option: textures uploaded with mip levels
u32 gOptionsGeneration = ~0u;
u32 gTextureEpoch;  // bumped when every texture has to be converted again
bool gLightsDirty = true;
std::vector<u32> gConvertBuffer;
// Textures converted at the next scene (port_PreloadTexture).
std::vector<STexture*> gPreload;

// The original keeps textures in square cache slots of 8..256 texels (0xe107e0), with the last column
// and row repeated once; UVs are normalised by the slot size. Same here, so UVs match bit for bit.
s32 SlotSize(s32 w, s32 h)
{
    const s32 m = w > h ? w : h;
    s32 slot = 8;
    while (slot < m && slot < 256)
    {
        slot <<= 1;
    }
    return slot < m ? m : slot;
}

const u32 FLAG_FIT_TO_TEXTURE = 0x10000;
const u32 FLAG_NO_FILTER = 0x20000;
const u32 FLAG_LIGHTING = 0x8000;
const u32 FLAG_TILE_UV = 0x4000;
const u32 FLAG_VERTEX_DIFFUSE = 0x2000;
const u32 FLAG_BLEND_ADD = 0x200;
const u32 FLAG_BLEND_ALPHA = 0x100;
const u32 FLAG_COLOUR_KEY = 0x80;

void InitGlobals()
{
    memset(&gGlobals, 0, sizeof(gGlobals));
    for (int i = 0; i < 12; i++)
    {
        gGlobals.mCacheUnknown[i] = kSGlobalsValues[i];
    }
}

u16 To565(u32 rgb)
{
    const u32 r = (rgb >> 16) & 0xFF, g = (rgb >> 8) & 0xFF, b = rgb & 0xFF;
    return (u16)(((r * 31 / 255) << 11) | ((g * 63 / 255) << 5) | (b * 31 / 255));
}

TexData* Data(STexture* pTexture)
{
    return pTexture ? (TexData*)pTexture->field_1C_ptr : 0;
}

STexture* NewTexture(s32 width, s32 height, u8* pData)
{
    STexture* pTexture = (STexture*)malloc(sizeof(STexture));
    if (!pTexture)
    {
        return 0;
    }
    memset(pTexture, 0, sizeof(STexture));
    pTexture->field_0_id = (u16)gTextureId++;
    pTexture->field_E_width = (u16)width;
    pTexture->field_10_height = (u16)height;
    pTexture->field_14_original_pixel_data_ptr = pData;
    TexData* pData2 = new TexData();
    pData2->mTex[kOpaque] = 0;
    pData2->mTex[kAlpha] = 0;
    pData2->mDirty[kOpaque] = pData2->mDirty[kAlpha] = true;
    pData2->mImage = false;
    pData2->mHires = false;
    pData2->mPalId = -1;
    pData2->mEpoch = gTextureEpoch;
    pTexture->field_1C_ptr = pData2;
    return pTexture;
}

// HD texture pack state (gl_hires_textures): supports multiple live style caches (e.g. game wil.sty + pause fstyle.sty).
bool gHiresTextures = false;
bool gPreviousGround = false;
bool gEmissive = false;
bool gSpriteSpecular = false;
bool gDayReflections = false;
bool gNormals = false; // RenderOptions::Normals
bool gWetBlood = false;
bool gDayEnvAttempted = false;
bool gSkiesAttempted = false; // REFLECTIONS set to FULL
std::vector<u8> gWalls;       // its walls, kept for a new renderer
s32 gWallSize[2];
bool gWallsResend;
bool gPedInbetweens = false;
s32 gDrawSubFrame = 0;
// Alternate HD art of the ped being drawn (port_SetDrawAlt): its weapon (type + 1, 0 none) picks sprite_NNNN_w<type>.png,
// and a standing ped plays a slow series sprite_NNNN_i<k>.png named after its first standing frame.
s32 gDrawWeapon = 0;
s32 gDrawIdleImage = -1;
s32 gDrawIdleShift = 0; // how many sprites after the one the alternate art is named after the drawn sprite is
// Set while Resolve loads an alternate set: the file name suffix and sprite shift every loader below puts in a name.
char gAltSuffix[16] = "";
s32 gAltShift = 0;
struct HiresSpriteMeta
{
    const u8* mData;
    u16 mIdx;
    u8 mW;
    u8 mH;
    u16 mBasePal;
};
struct CarMaskState
{
    u16 mSpriteIdx = 0xFFFF;
    u32 mDeltaMask = 0;
    bool mClearMask = false;
    bool mValid = false;
    u16 mOverlayW = 0;
    u16 mOverlayH = 0;
    std::vector<u8> mOverlay;
};
struct HiresStyleBank
{
    std::string mStyle;
    const u8* mTilesBase = 0;
    std::vector<HiresSpriteMeta> mSprites;
    std::unordered_map<const u8*, u16> mSpriteByPtr;
    std::unordered_map<const STexture*, u16> mCarMaskIdx;
    std::vector<CarMaskState> mCarMasks;
    std::vector<u8> mSubFrameCounts;
};
std::unordered_map<const void*, std::string> gStyNames;
std::unordered_map<const void*, HiresStyleBank> gHiresBanks;
const void* gGameStyleCache = 0;
std::unordered_set<std::string> gHiresMissing;
std::unordered_set<std::string> gHiresPresent; // HiresFileExists' answers: it is asked for every lit car, every frame

struct HiresFontGlyph
{
    s32 mX, mY, mW, mH;
    u8 mFgIdx, mEdgeIdx;
};
struct HiresFontAtlas
{
    bool mLoaded = false;
    bool mValid = false;
    s32 mW = 0, mH = 0;
    std::vector<u32> mPixels;
    std::unordered_map<u16, HiresFontGlyph> mGlyphs;
};
std::unordered_map<std::string, HiresFontAtlas> gHiresFontAtlases;
bool gModArtCache = true;

bool LoadTextFile(const char* path, std::string* pOut)
{
    SDL_IOStream* pIo = SDL_IOFromFile(path, "rb");
    if (!pIo)
    {
        if (const char* pDir = getenv("GTA2_DIR"))
        {
            std::string full = std::string(pDir) + "/" + path;
            pIo = SDL_IOFromFile(full.c_str(), "rb");
        }
    }
    if (!pIo)
    {
        return false;
    }
    size_t sz = 0;
    void* pMem = SDL_LoadFile_IO(pIo, &sz, true);
    if (!pMem)
    {
        return false;
    }
    pOut->assign((const char*)pMem, sz);
    SDL_free(pMem);
    return true;
}

bool LoadPngRgba(const char* path, std::vector<u32>* pOut, s32* pW, s32* pH)
{
    if (gHiresMissing.count(path))
    {
        return false;
    }
    SDL_IOStream* pIo = SDL_IOFromFile(path, "rb");
    if (!pIo)
    {
        if (const char* pDir = getenv("GTA2_DIR"))
        {
            std::string full = std::string(pDir) + "/" + path;
            pIo = SDL_IOFromFile(full.c_str(), "rb");
        }
    }
    if (!pIo)
    {
        gHiresMissing.insert(path);
        return false;
    }
    SDL_Surface* pLoaded = SDL_LoadPNG_IO(pIo, true);
    SDL_Surface* pSurf = pLoaded ? SDL_ConvertSurface(pLoaded, SDL_PIXELFORMAT_RGBA32) : 0;
    SDL_DestroySurface(pLoaded);
    if (!pSurf)
    {
        gHiresMissing.insert(path);
        return false;
    }
    *pW = pSurf->w;
    *pH = pSurf->h;
    pOut->resize((size_t)pSurf->w * pSurf->h);
    for (s32 y = 0; y < pSurf->h; y++)
    {
        memcpy(&(*pOut)[(size_t)y * pSurf->w], (const u8*)pSurf->pixels + (size_t)y * pSurf->pitch, (size_t)pSurf->w * 4);
    }
    SDL_DestroySurface(pSurf);
    return true;
}

bool HiresFileExists(const char* path)
{
    if (gHiresPresent.count(path))
    {
        return true;
    }
    if (gHiresMissing.count(path))
    {
        return false;
    }
    SDL_IOStream* pIo = SDL_IOFromFile(path, "rb");
    if (!pIo)
    {
        if (const char* pDir = getenv("GTA2_DIR"))
        {
            std::string full = std::string(pDir) + "/" + path;
            pIo = SDL_IOFromFile(full.c_str(), "rb");
        }
    }
    if (!pIo)
    {
        gHiresMissing.insert(path);
        return false;
    }
    SDL_CloseIO(pIo);
    gHiresPresent.insert(path);
    return true;
}

void MirrorHorizRgba(std::vector<u32>& px, s32 w, s32 h)
{
    for (s32 y = 0; y < h; y++)
    {
        u32* row = &px[(size_t)y * w];
        for (s32 x = 0; x < w / 2; x++)
        {
            const u32 tmp = row[x];
            row[x] = row[w - 1 - x];
            row[w - 1 - x] = tmp;
        }
    }
}

struct PedZoneRgb
{
    f32 luma;
    f32 r;
    f32 g;
    f32 b;
};

// Re-colour full-24-bit pedestrian sprites independently per garment/anatomical zone
// (zones PNG: R = zone id 1..10, G = tint blend weight 0..255) while preserving untouched
// full-colour accents (boots, belts, holsters, radios, silver badge, white soles, collars).
bool TryApplyHiresPedZones(const std::string& style, const HiresSpriteMeta& meta, const PalEntry* pPal, std::vector<u32>& pixels, s32 hdW, s32 hdH, s32 subFrame)
{
    std::vector<u32> zoneMap;
    s32 zw = 0, zh = 0;
    bool loaded = false;
    if (subFrame > 0)
    {
        char subZonePath[256];
        snprintf(subZonePath, sizeof(subZonePath), "data/hires/%s/sprite_%04u%s_s%d_zones.png", style.c_str(), (unsigned)(meta.mIdx + gAltShift), gAltSuffix, subFrame);
        loaded = LoadPngRgba(subZonePath, &zoneMap, &zw, &zh);
    }
    if (!loaded)
    {
        char zonePath[256];
        snprintf(zonePath, sizeof(zonePath), "data/hires/%s/sprite_%04u%s_zones.png", style.c_str(), (unsigned)(meta.mIdx + gAltShift), gAltSuffix);
        loaded = LoadPngRgba(zonePath, &zoneMap, &zw, &zh);
    }
    if (!loaded || zw != hdW || zh != hdH)
    {
        return false;
    }

    static const u8 kZ1[] = { 72, 74, 76, 78, 80, 82, 84, 86, 88, 90, 92, 94, 95 };
    static const u8 kZ2[] = { 224, 225, 226, 227, 228, 229, 230, 231, 232 };
    static const u8 kZ3[] = { 206, 207, 208, 209, 210, 211, 212 };
    static const u8 kZ4[] = { 215, 216, 217, 218, 219, 220, 221, 222, 223 };
    static const u8 kZ5[] = { 224, 225, 226, 227, 228, 229, 230, 231, 232 };
    static const u8 kZ6[] = { 101, 102, 112, 117, 118, 119, 140, 144, 157, 161, 169 };
    static const u8 kZ7[] = { 101, 102, 112, 117, 118, 119, 140, 144, 157, 161, 169 };
    static const u8 kZ8[] = { 240, 241, 242, 243, 244, 245, 246, 247, 248, 249 };
    static const u8 kZ9[] = { 176, 177, 178, 179, 180, 181, 182 };
    static const u8 kZ10[] = { 192, 193, 194, 195, 196, 197, 198 };

    struct ZoneIndices
    {
        const u8* pIdx;
        s32 count;
        f32 outLo;
        f32 outHi;
    };
    static const ZoneIndices kTable[12] = {
        { 0, 0, 0.0f, 1.0f },
        { kZ1, (s32)sizeof(kZ1), 0.20f, 0.64f },
        { kZ2, (s32)sizeof(kZ2), 0.06f, 0.74f },
        { kZ3, (s32)sizeof(kZ3), 0.06f, 0.70f },
        { kZ4, (s32)sizeof(kZ4), 0.08f, 0.74f },
        { kZ5, (s32)sizeof(kZ5), 0.18f, 0.88f },
        { kZ6, (s32)sizeof(kZ6), 0.08f, 0.90f },
        { kZ7, (s32)sizeof(kZ7), 0.08f, 0.68f },
        { kZ8, (s32)sizeof(kZ8), 0.10f, 0.90f },
        { kZ9, (s32)sizeof(kZ9), 0.20f, 0.92f },
        { kZ10, (s32)sizeof(kZ10), 0.14f, 0.88f },
        { kZ8, (s32)sizeof(kZ8), 0.15f, 0.70f }, // civilian hair: the vanilla head uses 242..246
    };

    const size_t nPx = (size_t)hdW * hdH;
    std::vector<f32> zoneLums[12];
    for (size_t i = 0; i < nPx; i++)
    {
        const u32 px = pixels[i];
        if ((px >> 24) < 16)
        {
            continue;
        }
        const u32 zm = zoneMap[i];
        const u32 z = zm & 0xFFu;
        const u32 w8 = (zm >> 8) & 0xFFu;
        if (z == 0 || z > 11 || w8 == 0)
        {
            continue;
        }
        const f32 r = (f32)(px & 0xFFu), g = (f32)((px >> 8) & 0xFFu), b = (f32)((px >> 16) & 0xFFu);
        zoneLums[z].push_back((0.299f * r + 0.587f * g + 0.114f * b) / 255.0f);
    }

    std::vector<PedZoneRgb> ramps[12];
    f32 vLo[12] = {}, vHi[12] = {};
    bool skipZone[12] = {};
    for (s32 z = 1; z <= 11; z++)
    {
        if (zoneLums[z].empty())
        {
            skipZone[z] = true;
            continue;
        }
        std::sort(zoneLums[z].begin(), zoneLums[z].end());
        const size_t n = zoneLums[z].size();
        vLo[z] = zoneLums[z][(size_t)(0.08 * (n - 1))];
        vHi[z] = zoneLums[z][(size_t)(0.92 * (n - 1))];
        if (vHi[z] - vLo[z] < 0.06f)
        {
            vHi[z] = vLo[z] + 0.06f;
        }

        const ZoneIndices& zi = kTable[z];
        ramps[z].reserve(zi.count);
        for (s32 k = 0; k < zi.count; k++)
        {
            const u32 c = pPal->mRaw[zi.pIdx[k]];
            const f32 pr = (f32)((c >> 16) & 0xFFu);
            const f32 pg = (f32)((c >> 8) & 0xFFu);
            const f32 pb = (f32)(c & 0xFFu);
            const f32 pl = (0.299f * pr + 0.587f * pg + 0.114f * pb) / 255.0f;
            ramps[z].push_back({ pl, pr, pg, pb });
        }
        std::sort(ramps[z].begin(), ramps[z].end(), [](const PedZoneRgb& a, const PedZoneRgb& b) {
            return a.luma < b.luma;
        });

        const PedZoneRgb& mid = ramps[z][ramps[z].size() / 2];
        // Skip neon-green placeholder entries in unused CIV base slots.
        if (z == 2 && mid.r < 50.0f && mid.g > 145.0f && mid.b < 50.0f)
        {
            skipZone[z] = true;
            continue;
        }
        // Keep natural Nano Banana photography skin & brown hair untouched when the remap matches GTA2's default peach/brown.
        if (z == 9)
        {
            const f32 dr = mid.r - 186.0f, dg = mid.g - 118.0f, db = mid.b - 73.0f;
            if (dr * dr + dg * dg + db * db < 28.0f * 28.0f)
            {
                skipZone[z] = true;
            }
        }
        else if (z == 10)
        {
            const f32 dr = mid.r - 82.0f, dg = mid.g - 48.0f, db = mid.b - 24.0f;
            if (dr * dr + dg * dg + db * db < 36.0f * 36.0f)
            {
                skipZone[z] = true;
            }
        }
    }

    for (size_t i = 0; i < nPx; i++)
    {
        const u32 px = pixels[i];
        if ((px >> 24) < 16)
        {
            continue;
        }
        const u32 zm = zoneMap[i];
        const u32 z = zm & 0xFFu;
        const f32 m = ((zm >> 8) & 0xFFu) / 255.0f;
        if (z == 0 || z > 11 || skipZone[z] || m <= 0.0f || ramps[z].empty())
        {
            continue;
        }

        const f32 r = (f32)(px & 0xFFu), g = (f32)((px >> 8) & 0xFFu), b = (f32)((px >> 16) & 0xFFu);
        const f32 srcL = (0.299f * r + 0.587f * g + 0.114f * b) / 255.0f;
        f32 u = (srcL - vLo[z]) / (vHi[z] - vLo[z]);
        if (u < 0.0f) u = 0.0f;
        if (u > 1.0f) u = 1.0f;
        const ZoneIndices& zi = kTable[z];
        const f32 uMapped = zi.outLo + u * (zi.outHi - zi.outLo);

        const auto& ramp = ramps[z];
        const f32 pos = uMapped * (f32)(ramp.size() - 1);
        const s32 i0 = (s32)pos;
        const s32 i1 = i0 + 1 < (s32)ramp.size() ? i0 + 1 : i0;
        const f32 frac = pos - (f32)i0;
        f32 tr = ramp[i0].r + (ramp[i1].r - ramp[i0].r) * frac;
        f32 tg = ramp[i0].g + (ramp[i1].g - ramp[i0].g) * frac;
        f32 tb = ramp[i0].b + (ramp[i1].b - ramp[i0].b) * frac;

        // Preserve subtle bright specular sheen on clothing folds so fabric stays crisp at 4x.
        const f32 spec = srcL > 0.78f ? (srcL - 0.78f) * 60.0f : 0.0f;
        tr = tr + spec < 255.0f ? tr + spec : 255.0f;
        tg = tg + spec < 255.0f ? tg + spec : 255.0f;
        tb = tb + spec < 255.0f ? tb + spec : 255.0f;

        const u32 or_ = (u32)(r * (1.0f - m) + tr * m + 0.5f);
        const u32 og_ = (u32)(g * (1.0f - m) + tg * m + 0.5f);
        const u32 ob_ = (u32)(b * (1.0f - m) + tb * m + 0.5f);
        pixels[i] = (px & 0xFF000000u) | (or_ & 0xFFu) | ((og_ & 0xFFu) << 8) | ((ob_ & 0xFFu) << 16);
    }
    return true;
}

void ApplyHiresRemapTint(const std::string& style, const HiresSpriteMeta& meta, s32 palId, std::vector<u32>& pixels, s32 hdW, s32 hdH, u32 deltaMask = 0, s32 subFrame = 0)
{
    if (palId < 0 || palId >= 16384 || !meta.mData || meta.mW == 0 || meta.mH == 0)
    {
        return;
    }
    const PalEntry* pPal = gPals[palId];
    if (!pPal)
    {
        return;
    }
    if (deltaMask == 0 && TryApplyHiresPedZones(style, meta, pPal, pixels, hdW, hdH, subFrame))
    {
        return;
    }
    std::vector<u32> paintMask;
    s32 pw = 0, ph = 0;
    bool loadedPaint = false;
    if (subFrame > 0)
    {
        char subPaintPath[256];
        snprintf(subPaintPath, sizeof(subPaintPath), "data/hires/%s/sprite_%04u%s_s%d_paint.png", style.c_str(), (unsigned)(meta.mIdx + gAltShift), gAltSuffix, subFrame);
        loadedPaint = LoadPngRgba(subPaintPath, &paintMask, &pw, &ph);
    }
    if (!loadedPaint)
    {
        char paintPath[256];
        snprintf(paintPath, sizeof(paintPath), "data/hires/%s/sprite_%04u%s_paint.png", style.c_str(), (unsigned)(meta.mIdx + gAltShift), gAltSuffix);
        loadedPaint = LoadPngRgba(paintPath, &paintMask, &pw, &ph);
    }
    if (!loadedPaint || pw != hdW || ph != hdH)
    {
        return;
    }
    if (deltaMask & 0xFF007F80u)
    {
        for (u32 bit = 7; bit <= 31; bit++)
        {
            if (bit > 14 && bit < 24)
            {
                continue;
            }
            if (!(deltaMask & (1u << bit)))
            {
                continue;
            }
            const u32 rawBit = bit >= 24 ? (bit - 17) : bit;
            char dpPath[256], dImgPath[256];
            snprintf(dImgPath, sizeof(dImgPath), "data/hires/%s/sprite_%04u_d%u.png", style.c_str(), (unsigned)meta.mIdx, rawBit);
            snprintf(dpPath, sizeof(dpPath), "data/hires/%s/sprite_%04u_d%u_paint.png", style.c_str(), (unsigned)meta.mIdx, rawBit);
            std::vector<u32> dImg, dpMask;
            s32 diw = 0, dih = 0, dpw = 0, dph = 0;
            if (LoadPngRgba(dImgPath, &dImg, &diw, &dih) && diw == hdW && dih == hdH &&
                LoadPngRgba(dpPath, &dpMask, &dpw, &dph) && dpw == hdW && dph == hdH)
            {
                if (bit >= 24)
                {
                    MirrorHorizRgba(dImg, hdW, hdH);
                    MirrorHorizRgba(dpMask, hdW, hdH);
                }
                for (size_t i = 0; i < (size_t)hdW * hdH; i++)
                {
                    if (((dImg[i] >> 24) & 0xFFu) >= 128u)
                    {
                        paintMask[i] = dpMask[i];
                    }
                }
            }
        }
    }

    double sr = 0.0, sg = 0.0, sb = 0.0;
    s32 nPalPx = 0;
    std::vector<f32> maskVal((size_t)hdW * hdH, 0.0f);
    double sumLuma = 0.0;
    s32 nMask = 0;
    for (s32 y = 0; y < hdH; y++)
    {
        const s32 sy = (s32)((f32)y * meta.mH / hdH);
        const u8* row8 = meta.mData + (size_t)(sy < meta.mH ? sy : meta.mH - 1) * 256;
        for (s32 x = 0; x < hdW; x++)
        {
            const size_t i = (size_t)y * hdW + x;
            const u32 px = pixels[i];
            if ((px >> 24) < 16)
            {
                continue;
            }
            const u32 pm = paintMask[i];
            const f32 m = ((pm >> 24) > 0 ? (pm & 0xFF) : 0) / 255.0f;
            maskVal[i] = m;
            if (m > 0.5f)
            {
                const f32 r = (f32)(px & 0xFF), g = (f32)((px >> 8) & 0xFF), b = (f32)((px >> 16) & 0xFF);
                sumLuma += (0.299f * r + 0.587f * g + 0.114f * b) / 255.0f;
                nMask++;
            }
            // Green picks the pixels whose 8-bit colour defines the tint (red is the strength), so
            // art painted over another colour, such as a glow, stays out of the average. Grey masks
            // have green == red.
            if ((pm >> 24) > 0 && ((pm >> 8) & 0xFF) > 127)
            {
                const s32 sx = (s32)((f32)x * meta.mW / hdW);
                const u8 idx = row8[sx < meta.mW ? sx : meta.mW - 1];
                if (idx)
                {
                    const u32 c = pPal->mRaw[idx];
                    sr += (c >> 16) & 0xFF;
                    sg += (c >> 8) & 0xFF;
                    sb += c & 0xFF;
                    nPalPx++;
                }
            }
        }
    }
    if (nMask == 0 || nPalPx == 0)
    {
        return;
    }
    const f32 targetR = (f32)(sr / nPalPx);
    const f32 targetG = (f32)(sg / nPalPx);
    const f32 targetB = (f32)(sb / nPalPx);
    const f32 meanLuma = (f32)(sumLuma / nMask);
    const f32 normLuma = meanLuma > 0.25f ? meanLuma : 0.25f;
    for (size_t i = 0; i < (size_t)hdW * hdH; i++)
    {
        const f32 m = maskVal[i];
        if (m <= 0.0f)
        {
            continue;
        }
        const u32 px = pixels[i];
        const f32 r = (f32)(px & 0xFF), g = (f32)((px >> 8) & 0xFF), b = (f32)((px >> 16) & 0xFF);
        const f32 scale = ((0.299f * r + 0.587f * g + 0.114f * b) / 255.0f) / normLuma;
        const f32 tr = targetR * scale < 255.0f ? targetR * scale : 255.0f;
        const f32 tg = targetG * scale < 255.0f ? targetG * scale : 255.0f;
        const f32 tb = targetB * scale < 255.0f ? targetB * scale : 255.0f;
        const u32 or_ = (u32)(r * (1.0f - m) + tr * m + 0.5f);
        const u32 og_ = (u32)(g * (1.0f - m) + tg * m + 0.5f);
        const u32 ob_ = (u32)(b * (1.0f - m) + tb * m + 0.5f);
        pixels[i] = (px & 0xFF000000u) | (or_ & 0xFFu) | ((og_ & 0xFFu) << 8) | ((ob_ & 0xFFu) << 16);
    }
}

void BlendOverRgba(std::vector<u32>& dst, const std::vector<u32>& src)
{
    const size_t n = dst.size();
    for (size_t i = 0; i < n; i++)
    {
        const u32 s = src[i];
        const u32 sa = (s >> 24) & 0xFF;
        if (sa == 0)
        {
            continue;
        }
        if (sa == 255)
        {
            dst[i] = s;
            continue;
        }
        const u32 d = dst[i];
        const u32 ia = 255 - sa;
        const u32 r = (((s & 0xFF) * sa) + ((d & 0xFF) * ia) + 127) / 255;
        const u32 g = ((((s >> 8) & 0xFF) * sa) + (((d >> 8) & 0xFF) * ia) + 127) / 255;
        const u32 b = ((((s >> 16) & 0xFF) * sa) + (((d >> 16) & 0xFF) * ia) + 127) / 255;
        const u32 da = (d >> 24) & 0xFF;
        const u32 a = sa + (da * ia + 127) / 255;
        dst[i] = (r & 0xFF) | ((g & 0xFF) << 8) | ((b & 0xFF) << 16) | ((a & 0xFF) << 24);
    }
}

void StampCarMaskOverlay(std::vector<u32>& outPixels, s32 outW, s32 outH, const CarMaskState& state, const STexture* pTexture)
{
    if (state.mOverlay.empty() || state.mOverlayW == 0 || state.mOverlayH == 0 || !pTexture->field_18_pPaltData ||
        outW < state.mOverlayW || outH < state.mOverlayH)
    {
        return;
    }
    const u32* pal = ((const PalEntry*)pTexture->field_18_pPaltData)->mRgba[kAlpha];
    const s32 sx = outW / state.mOverlayW;
    const s32 sy = outH / state.mOverlayH;
    for (s32 y = 0; y < state.mOverlayH; y++)
    {
        for (s32 x = 0; x < state.mOverlayW; x++)
        {
            const u8 idx = state.mOverlay[(size_t)y * state.mOverlayW + x];
            if (idx == 0)
            {
                continue;
            }
            const u32 rgba = pal[idx];
            const s32 dx0 = x * sx;
            const s32 dy0 = y * sy;
            for (s32 dy = 0; dy < sy && (dy0 + dy) < outH; dy++)
            {
                u32* row = &outPixels[(size_t)(dy0 + dy) * outW + dx0];
                for (s32 dx = 0; dx < sx && (dx0 + dx) < outW; dx++)
                {
                    row[dx] = rgba;
                }
            }
        }
    }
}

// Y2K Madness: a car's lamps by delta bit: 5 brake light, 6 headlight, 15 to 20 roof lights, and 22 and 23, which are 5 and 6
// mirrored. Each has its lit picture in sprite_NNNN_dK.png, and what of it glows by night in sprite_NNNN_dK_e.png; without
// a picture the 8-bit delta is stamped as before.
const u32 kCarLightBits = 1u << 5 | 1u << 6 | 0x3Fu << 15 | 1u << 22 | 1u << 23;

bool BlendCarLights(const char* pStem, const char* pSuffix, u32 deltaMask, std::vector<u32>& pixels, s32 w, s32 h)
{
    bool any = false;
    for (u32 bit = 5; bit <= 23; bit++)
    {
        if (!(deltaMask & kCarLightBits & (1u << bit)))
        {
            continue;
        }
        char path[256];
        snprintf(path, sizeof(path), "%s_d%u%s.png", pStem, bit >= 22 ? bit - 17 : bit, pSuffix);
        std::vector<u32> lamp;
        s32 lw = 0, lh = 0;
        if (LoadPngRgba(path, &lamp, &lw, &lh) && lw == w && lh == h)
        {
            if (bit >= 22)
            {
                MirrorHorizRgba(lamp, lw, lh);
            }
            BlendOverRgba(pixels, lamp);
            any = true;
        }
    }
    return any;
}

bool TryLoadHiresFontAtlas(const std::string& style, u16 spriteIdx, s32 palId, std::vector<u32>& outPixels, s32* pW, s32* pH)
{
    if (!port_ModArtOn())
    {
        return false;
    }
    HiresFontAtlas& atlas = gHiresFontAtlases[style];
    if (!atlas.mLoaded)
    {
        atlas.mLoaded = true;
        const std::string txtPath = "data/hires/" + style + "/font_atlas.txt";
        const std::string pngPath = "data/hires/" + style + "/font_atlas.png";
        std::string txt;
        if (LoadTextFile(txtPath.c_str(), &txt) && LoadPngRgba(pngPath.c_str(), &atlas.mPixels, &atlas.mW, &atlas.mH))
        {
            const char* p = txt.c_str();
            while (*p)
            {
                while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')
                {
                    p++;
                }
                if (!*p)
                {
                    break;
                }
                if (*p == '#')
                {
                    while (*p && *p != '\n')
                    {
                        p++;
                    }
                    continue;
                }
                unsigned sidx = 0, fg = 0, edge = 0;
                s32 x = 0, y = 0, w = 0, h = 0;
                if (sscanf(p, "%u %d %d %d %d %u %u", &sidx, &x, &y, &w, &h, &fg, &edge) == 7)
                {
                    if (sidx < 65536u && fg < 256u && edge < 256u &&
                        x >= 0 && y >= 0 && w > 0 && h > 0 &&
                        x + w <= atlas.mW && y + h <= atlas.mH)
                    {
                        atlas.mGlyphs[(u16)sidx] = {x, y, w, h, (u8)fg, (u8)edge};
                    }
                }
                while (*p && *p != '\n')
                {
                    p++;
                }
            }
            atlas.mValid = !atlas.mGlyphs.empty();
        }
    }
    if (!atlas.mValid)
    {
        return false;
    }
    auto it = atlas.mGlyphs.find(spriteIdx);
    if (it == atlas.mGlyphs.end())
    {
        return false;
    }
    const PalEntry* pPal = (palId >= 0 && palId < 16384) ? gPals[palId] : 0;
    if (!pPal)
    {
        return false;
    }
    const HiresFontGlyph& g = it->second;
    const u32 fgRaw = pPal->mRaw[g.mFgIdx];
    u32 edRaw = pPal->mRaw[g.mEdgeIdx];
    if (edRaw == 0x0000FF00u)
    {
        edRaw = 0x00101010u;
    }
    const f32 fgR = (f32)((fgRaw >> 16) & 0xFFu);
    const f32 fgG = (f32)((fgRaw >> 8) & 0xFFu);
    const f32 fgB = (f32)(fgRaw & 0xFFu);
    const f32 edR = (f32)((edRaw >> 16) & 0xFFu);
    const f32 edG = (f32)((edRaw >> 8) & 0xFFu);
    const f32 edB = (f32)(edRaw & 0xFFu);

    outPixels.resize((size_t)g.mW * g.mH);
    for (s32 py = 0; py < g.mH; py++)
    {
        const u32* srcRow = &atlas.mPixels[(size_t)(g.mY + py) * atlas.mW + g.mX];
        u32* dstRow = &outPixels[(size_t)py * g.mW];
        for (s32 px = 0; px < g.mW; px++)
        {
            const u32 src = srcRow[px];
            const f32 a2 = (f32)(src & 0xFFu) / 255.0f;
            const f32 a1 = ((f32)((src >> 8) & 0xFFu) / 255.0f) * 0.88f;
            const f32 a0 = ((f32)((src >> 16) & 0xFFu) / 255.0f) * 0.72f;
            const f32 w2 = a2;
            const f32 w1 = a1 * (1.0f - a2);
            const f32 w0 = a0 * (1.0f - a1) * (1.0f - a2);
            const f32 outA = w2 + w1 + w0;
            if (outA <= 0.002f)
            {
                dstRow[px] = 0u;
                continue;
            }
            const f32 invA = 1.0f / outA;
            const s32 r = (s32)((fgR * w2 + edR * w1) * invA + 0.5f);
            const s32 gr = (s32)((fgG * w2 + edG * w1) * invA + 0.5f);
            const s32 b = (s32)((fgB * w2 + edB * w1) * invA + 0.5f);
            const s32 a = (s32)(outA * 255.0f + 0.5f);
            const u32 ur = r > 255 ? 255u : (u32)r;
            const u32 ug = gr > 255 ? 255u : (u32)gr;
            const u32 ub = b > 255 ? 255u : (u32)b;
            const u32 ua = a > 255 ? 255u : (u32)a;
            dstRow[px] = ur | (ug << 8) | (ub << 16) | (ua << 24);
        }
    }
    *pW = g.mW;
    *pH = g.mH;
    return true;
}

bool TryLoadHires(STexture* pTexture, TexData* pData, std::vector<u32>& outPixels, s32* pW, s32* pH, std::string* pSidecarStem, u32* pDmgMask, s32 subFrame = 0)
{
    if (pSidecarStem)
    {
        pSidecarStem->clear();
    }
    if (pDmgMask)
    {
        *pDmgMask = 0;
    }
    if (!gHiresTextures || gHiresBanks.empty() || !pTexture->field_14_original_pixel_data_ptr)
    {
        return false;
    }
    const u8* ptr = pTexture->field_14_original_pixel_data_ptr;
    const s32 w = pTexture->field_E_width;
    const s32 h = pTexture->field_10_height;

    for (const auto& kv : gHiresBanks)
    {
        const HiresStyleBank& bank = kv.second;
        if (bank.mStyle.empty())
        {
            continue;
        }
        if (bank.mTilesBase && ptr >= bank.mTilesBase && ptr < bank.mTilesBase + 64u * 256u * 256u && w == 64 && h == 64)
        {
            const size_t off = (size_t)(ptr - bank.mTilesBase);
            const size_t strip = off / 16384u;
            const size_t rem = off % 16384u;
            if ((rem % 64u) == 0 && (rem / 64u) < 4u)
            {
                const u32 tileIdx = (u32)(strip * 4u + rem / 64u);
                char stem[256];
                snprintf(stem, sizeof(stem), "data/hires/%s/tile_%04u", bank.mStyle.c_str(), tileIdx);
                std::string path = std::string(stem) + ".png";
                // HD GROUND set to PREVIOUS: its tiles lie in data/hires_prev, only those that differ.
                const bool previous = gPreviousGround &&
                                      LoadPngRgba(("data/hires_prev/" + bank.mStyle + path.substr(path.rfind('/'))).c_str(), &outPixels, pW, pH);
                if (previous || LoadPngRgba(path.c_str(), &outPixels, pW, pH))
                {
                    if (pSidecarStem)
                    {
                        *pSidecarStem = stem;
                    }
                    return true;
                }
                return false;
            }
        }

        auto maskIt = bank.mCarMaskIdx.find(pTexture);
        if (maskIt != bank.mCarMaskIdx.end())
        {
            const u16 slotIdx = maskIt->second;
            if (slotIdx >= bank.mCarMasks.size() || !bank.mCarMasks[slotIdx].mValid)
            {
                return false;
            }
            const CarMaskState& state = bank.mCarMasks[slotIdx];
            if (state.mSpriteIdx >= bank.mSprites.size())
            {
                return false;
            }
            const HiresSpriteMeta& meta = bank.mSprites[state.mSpriteIdx];
            if (state.mClearMask)
            {
                bool any = false;
                for (u32 bit = 0; bit < 5; bit++)
                {
                    if (!(state.mDeltaMask & (1u << bit)))
                    {
                        continue;
                    }
                    char dpath[256];
                    snprintf(dpath, sizeof(dpath), "data/hires/%s/sprite_%04u_d%u.png", bank.mStyle.c_str(), (unsigned)state.mSpriteIdx, bit);
                    std::vector<u32> dpx;
                    s32 dw = 0, dh = 0;
                    if (LoadPngRgba(dpath, &dpx, &dw, &dh))
                    {
                        if (!any)
                        {
                            *pW = dw;
                            *pH = dh;
                            outPixels.assign((size_t)dw * dh, 0);
                            any = true;
                        }
                        if (dw == *pW && dh == *pH)
                        {
                            BlendOverRgba(outPixels, dpx);
                        }
                    }
                }
                if (state.mDeltaMask & kCarLightBits)
                {
                    if (!any)
                    {
                        *pW = (s32)meta.mW * 4;
                        *pH = (s32)meta.mH * 4;
                        outPixels.assign((size_t)(*pW) * (*pH), 0);
                    }
                    char stem[256];
                    snprintf(stem, sizeof(stem), "data/hires/%s/sprite_%04u", bank.mStyle.c_str(), (unsigned)state.mSpriteIdx);
                    any = BlendCarLights(stem, "", state.mDeltaMask, outPixels, *pW, *pH) || any;
                }
                if (!state.mOverlay.empty() && state.mOverlayW > 0 && state.mOverlayH > 0)
                {
                    if (!any)
                    {
                        *pW = (s32)state.mOverlayW * 4;
                        *pH = (s32)state.mOverlayH * 4;
                        outPixels.assign((size_t)(*pW) * (*pH), 0);
                        any = true;
                    }
                    StampCarMaskOverlay(outPixels, *pW, *pH, state, pTexture);
                }
                return any;
            }
            char stem[256];
            snprintf(stem, sizeof(stem), "data/hires/%s/sprite_%04u", bank.mStyle.c_str(), (unsigned)state.mSpriteIdx);
            std::string spath = std::string(stem) + ".png";
            if (!LoadPngRgba(spath.c_str(), &outPixels, pW, pH))
            {
                return false;
            }
            // Composite HD opening doors (7..14 right, 24..31 mirrored left) before remap tinting
            for (u32 bit = 7; bit <= 31; bit++)
            {
                if (bit > 14 && bit < 24)
                {
                    continue;
                }
                if (!(state.mDeltaMask & (1u << bit)))
                {
                    continue;
                }
                const u32 rawBit = bit >= 24 ? (bit - 17) : bit;
                char dpath[256];
                snprintf(dpath, sizeof(dpath), "%s_d%u.png", stem, rawBit);
                std::vector<u32> dpx;
                s32 dw = 0, dh = 0;
                if (LoadPngRgba(dpath, &dpx, &dw, &dh) && dw == *pW && dh == *pH)
                {
                    if (bit >= 24)
                    {
                        MirrorHorizRgba(dpx, dw, dh);
                    }
                    BlendOverRgba(outPixels, dpx);
                }
            }
            ApplyHiresRemapTint(bank.mStyle, meta, pData->mPalId, outPixels, *pW, *pH, state.mDeltaMask);
            for (u32 bit = 0; bit < 5; bit++)
            {
                if (!(state.mDeltaMask & (1u << bit)))
                {
                    continue;
                }
                char dpath[256];
                snprintf(dpath, sizeof(dpath), "%s_d%u.png", stem, bit);
                std::vector<u32> dpx;
                s32 dw = 0, dh = 0;
                if (LoadPngRgba(dpath, &dpx, &dw, &dh) && dw == *pW && dh == *pH)
                {
                    BlendOverRgba(outPixels, dpx);
                }
            }
            BlendCarLights(stem, "", state.mDeltaMask, outPixels, *pW, *pH);
            StampCarMaskOverlay(outPixels, *pW, *pH, state, pTexture);
            if (pSidecarStem)
            {
                *pSidecarStem = stem;
            }
            if (pDmgMask)
            {
                *pDmgMask = state.mDeltaMask & (0x1Fu | kCarLightBits);
            }
            return true;
        }

        auto spIt = bank.mSpriteByPtr.find(ptr);
        if (spIt != bank.mSpriteByPtr.end())
        {
            const HiresSpriteMeta& meta = bank.mSprites[spIt->second];
            if (w == meta.mW && h == meta.mH)
            {
                if (subFrame == 0 && gAltSuffix[0] == 0 &&
                    TryLoadHiresFontAtlas(bank.mStyle, meta.mIdx, pData->mPalId, outPixels, pW, pH))
                {
                    return true;
                }
                char stem[256];
                if (subFrame > 0)
                {
                    snprintf(stem, sizeof(stem), "data/hires/%s/sprite_%04u%s_s%d", bank.mStyle.c_str(), (unsigned)(meta.mIdx + gAltShift), gAltSuffix, subFrame);
                }
                else
                {
                    snprintf(stem, sizeof(stem), "data/hires/%s/sprite_%04u%s", bank.mStyle.c_str(), (unsigned)(meta.mIdx + gAltShift), gAltSuffix);
                }
                std::string spath = std::string(stem) + ".png";
                if (!LoadPngRgba(spath.c_str(), &outPixels, pW, pH))
                {
                    return false;
                }
                ApplyHiresRemapTint(bank.mStyle, meta, pData->mPalId, outPixels, *pW, *pH, 0, subFrame);
                if (pSidecarStem)
                {
                    *pSidecarStem = stem;
                }
                return true;
            }
        }
    }
    return false;
}

// Converts on first use: the game registers textures whose pixels are only valid later (or never).
// Sprites listed in data/hires/<style>/oversize.txt (one index per line) may have HD PNGs larger or smaller
// than 4x the vanilla frame. They are drawn at 4 texels per original pixel, centred where the frame would be, so
// a pose does not have to be squeezed into every frame's own size. Only the picture changes, not the sprite.
static void HiresGrow(STexture* pTexture, s32 hdW, s32 hdH, f32* pGrow)
{
    pGrow[0] = pGrow[1] = 1.0f;
    if (!gGameStyleCache)
    {
        return;
    }
    auto bankIt = gHiresBanks.find(gGameStyleCache);
    if (bankIt == gHiresBanks.end() || bankIt->second.mStyle.empty())
    {
        return;
    }
    auto spIt = bankIt->second.mSpriteByPtr.find(pTexture->field_14_original_pixel_data_ptr);
    if (spIt == bankIt->second.mSpriteByPtr.end())
    {
        return;
    }
    static std::unordered_map<std::string, std::unordered_set<u32>> sLists;
    const std::string& style = bankIt->second.mStyle;
    auto listIt = sLists.find(style);
    if (listIt == sLists.end())
    {
        std::unordered_set<u32> ids;
        if (FILE* f = fopen(("data/hires/" + style + "/oversize.txt").c_str(), "r"))
        {
            unsigned id = 0;
            while (fscanf(f, "%u", &id) == 1)
            {
                ids.insert(id);
            }
            fclose(f);
        }
        listIt = sLists.insert(std::make_pair(style, ids)).first;
    }
    const HiresSpriteMeta& meta = bankIt->second.mSprites[spIt->second];
    if (listIt->second.count(meta.mIdx + gAltShift) && meta.mW && meta.mH) // the id the art is named after
    {
        pGrow[0] = (f32)hdW / (4.0f * meta.mW);
        pGrow[1] = (f32)hdH / (4.0f * meta.mH);
    }
}

// Alternate sets of one ped sprite: a texture of its own per (texture, set), made the first time a ped is drawn with
// it, and none when the set has no file (the ped then keeps the normal art). A set is a weapon (id 1..) or one image
// of the standing series (id 100 + k).
static std::map<std::pair<u16, s32>, TexData*> gAltData;

// GROUND PHOTOS (P20): data/hires/<style>/ground holds the photos, <layer>.png from 0, a map_<hash>.png per map of the
// style, and next to the tiles a tile_NNNN_g.png each. All of it is optional: without it nothing changes.
static std::string gGroundStyle; // the style whose photos the renderer has
static u32 gGroundMapHash;       // the loaded map's lids (port_SetGroundMapHash)
static bool gGroundMapDirty = true;
const s32 kGroundLayers = 12;

static bool GroundEnabled()
{
    static const char* pEnv = getenv("GTA2_GROUND");
    return !gPreviousGround && !(pEnv && !atoi(pEnv));
}

static void DropGround()
{
    if (!gGroundStyle.empty() && gRenderer)
    {
        gRenderer->UploadGroundLayer(0, 0, 0, NULL);
        gRenderer->UploadGroundMap(0, 0, NULL);
    }
    gGroundStyle.clear();
    gGroundMapDirty = true;
}

// Encodes 7-bit neighborhood flags into each texel's alpha byte so ground classification and shaders can skip
// GroundWarp() and soil checks wherever the ragged line (up to 0.135 blocks, < 3 texels at 4096) cannot change the result:
//   bit 0: B (car park / container cell) varies within 7x7 (radius 3)
//   bits 1..4: R == 0, 1, 2, 3 exists within 7x7
//   bit 5: R >= 4 exists within 7x7
//   bit 6: G (shed / container roof cell) varies within 3x3 (radius 1)
static void MarkPlainGround(std::vector<u32>& px, s32 w, s32 h)
{
    const s32 r = 3;
    std::vector<u8> rH(static_cast<size_t>(7) * w), bMinH(static_cast<size_t>(7) * w), bMaxH(static_cast<size_t>(7) * w);
    std::vector<u8> gMinH(static_cast<size_t>(7) * w), gMaxH(static_cast<size_t>(7) * w);
    std::vector<u8> r3(w), bMin3(w), bMax3(w);
    auto horizRow = [&](s32 y)
    {
        const s32 yc = y < 0 ? 0 : y >= h ? h - 1 : y;
        const u32* src = &px[static_cast<size_t>(yc) * w];
        const size_t s7 = static_cast<size_t>(y + 16) % 7 * w;
        for (s32 x = 0; x < w; x++)
        {
            const s32 x0 = x > 0 ? x - 1 : 0;
            const s32 x2 = x + 1 < w ? x + 1 : w - 1;
            const u32 p0 = src[x0], p1 = src[x], p2 = src[x2];
            const u32 v0 = p0 & 255u, v1 = p1 & 255u, v2 = p2 & 255u;
            r3[x] = static_cast<u8>((1u << (v0 < 4 ? v0 : 4)) | (1u << (v1 < 4 ? v1 : 4)) | (1u << (v2 < 4 ? v2 : 4)));
            const u8 b0 = static_cast<u8>(p0 >> 16), b1 = static_cast<u8>(p1 >> 16), b2 = static_cast<u8>(p2 >> 16);
            bMin3[x] = std::min(std::min(b0, b1), b2);
            bMax3[x] = std::max(std::max(b0, b1), b2);
            const u8 g0 = static_cast<u8>(p0 >> 8), g1 = static_cast<u8>(p1 >> 8), g2 = static_cast<u8>(p2 >> 8);
            gMinH[s7 + x] = std::min(std::min(g0, g1), g2);
            gMaxH[s7 + x] = std::max(std::max(g0, g1), g2);
        }
        for (s32 x = 0; x < w; x++)
        {
            const s32 xl = x >= 2 ? x - 2 : 0;
            const s32 xr = x + 2 < w ? x + 2 : w - 1;
            rH[s7 + x] = static_cast<u8>(r3[xl] | r3[x] | r3[xr]);
            bMinH[s7 + x] = std::min(std::min(bMin3[xl], bMin3[x]), bMin3[xr]);
            bMaxH[s7 + x] = std::max(std::max(bMax3[xl], bMax3[x]), bMax3[xr]);
        }
    };
    for (s32 y = -r; y < r; y++)
    {
        horizRow(y);
    }
    for (s32 y = 0; y < h; y++)
    {
        horizRow(y + r);
        u32* dst = &px[static_cast<size_t>(y) * w];
        const size_t s7_0 = static_cast<size_t>(y - 3 + 16) % 7 * w;
        const size_t s7_1 = static_cast<size_t>(y - 2 + 16) % 7 * w;
        const size_t s7_2 = static_cast<size_t>(y - 1 + 16) % 7 * w;
        const size_t s7_3 = static_cast<size_t>(y + 16) % 7 * w;
        const size_t s7_4 = static_cast<size_t>(y + 1 + 16) % 7 * w;
        const size_t s7_5 = static_cast<size_t>(y + 2 + 16) % 7 * w;
        const size_t s7_6 = static_cast<size_t>(y + 3 + 16) % 7 * w;
        for (s32 x = 0; x < w; x++)
        {
            const u8 rMask = static_cast<u8>(rH[s7_0 + x] | rH[s7_1 + x] | rH[s7_2 + x] | rH[s7_3 + x] | rH[s7_4 + x] | rH[s7_5 + x] | rH[s7_6 + x]);
            const u8 bMin = std::min(std::min(std::min(bMinH[s7_0 + x], bMinH[s7_1 + x]), std::min(bMinH[s7_2 + x], bMinH[s7_3 + x])),
                                     std::min(std::min(bMinH[s7_4 + x], bMinH[s7_5 + x]), bMinH[s7_6 + x]));
            const u8 bMax = std::max(std::max(std::max(bMaxH[s7_0 + x], bMaxH[s7_1 + x]), std::max(bMaxH[s7_2 + x], bMaxH[s7_3 + x])),
                                     std::max(std::max(bMaxH[s7_4 + x], bMaxH[s7_5 + x]), bMaxH[s7_6 + x]));
            const u8 gMin = std::min(std::min(gMinH[s7_2 + x], gMinH[s7_3 + x]), gMinH[s7_4 + x]);
            const u8 gMax = std::max(std::max(gMaxH[s7_2 + x], gMaxH[s7_3 + x]), gMaxH[s7_4 + x]);
            const u32 flags = (bMin != bMax ? 1u : 0u) | (static_cast<u32>(rMask) << 1) | (gMin != gMax ? 64u : 0u);
            dst[x] = (dst[x] & 0x00FFFFFFu) | (flags << 24);
        }
    }
}

static bool EnsureGround(const std::string& style)
{
    if (gGroundStyle != style)
    {
        DropGround();
        std::vector<u32> px;
        for (s32 i = 0; i < kGroundLayers; i++)
        {
            s32 w = 0, h = 0;
            static s32 sSize;
            const std::string path = "data/hires/" + style + "/ground/" + std::to_string(i) + ".png";
            if (!LoadPngRgba(path.c_str(), &px, &w, &h) || w != h || (w & (w - 1)) || (i && w != sSize))
            {
                gRenderer->UploadGroundLayer(0, 0, 0, NULL);
                return false;
            }
            sSize = w;
            gRenderer->UploadGroundLayer(i, kGroundLayers, w, &px[0]);
        }
        gGroundStyle = style;
        gGroundMapDirty = true;
    }
    if (gGroundMapDirty)
    {
        gGroundMapDirty = false;
        char name[32];
        snprintf(name, sizeof(name), "/ground/map_%08x.png", gGroundMapHash);
        std::vector<u32> px;
        s32 w = 0, h = 0;
        const bool has = LoadPngRgba(("data/hires/" + style + name).c_str(), &px, &w, &h) && w == h;
        if (has)
        {
            MarkPlainGround(px, w, h);
        }
        gRenderer->UploadGroundMap(has ? w : 1, has ? h : 1, has ? &px[0] : NULL);
    }
    return true;
}

static void LoadGroundMask(RTexture* pTex, const std::string& stem)
{
    std::vector<u32> px;
    s32 w = 0, h = 0;
    const size_t slash = stem.rfind('/');
    if (slash != std::string::npos && stem.compare(slash, 6, "/tile_") == 0 && GroundEnabled() &&
        LoadPngRgba((stem + "_g.png").c_str(), &px, &w, &h) && EnsureGround(stem.substr(11, slash - 11)))
    {
        gRenderer->UploadSidecar(pTex, 3, w, h, &px[0], RMIP_NONE);
        return;
    }
    gRenderer->UploadSidecar(pTex, 3, 0, 0, 0, RMIP_NONE);
}

struct AltScope
{
    void Set(const char* pSuffix, s32 shift)
    {
        snprintf(gAltSuffix, sizeof(gAltSuffix), "%s", pSuffix);
        gAltShift = shift;
    }
    ~AltScope()
    {
        gAltSuffix[0] = 0;
        gAltShift = 0;
    }
};

static bool HiresSpriteIndex(STexture* pTexture, std::string* pStyle, u32* pIdx)
{
    if (!gGameStyleCache || !pTexture->field_14_original_pixel_data_ptr)
    {
        return false;
    }
    auto bankIt = gHiresBanks.find(gGameStyleCache);
    if (bankIt == gHiresBanks.end() || bankIt->second.mStyle.empty())
    {
        return false;
    }
    auto spIt = bankIt->second.mSpriteByPtr.find(pTexture->field_14_original_pixel_data_ptr);
    if (spIt == bankIt->second.mSpriteByPtr.end())
    {
        return false;
    }
    *pStyle = bankIt->second.mStyle;
    *pIdx = bankIt->second.mSprites[spIt->second].mIdx;
    return true;
}

static TexData* AltData(STexture* pTexture, TexData* pBase, s32 altId, const char* pSuffix, s32 shift)
{
    const std::pair<u16, s32> key(pTexture->field_0_id, altId);
    auto it = gAltData.find(key);
    if (it != gAltData.end() && it->second && it->second->mAltOf != pBase)
    {
        it = gAltData.end(); // the id was reused by another texture
    }
    if (it == gAltData.end())
    {
        TexData* pAlt = 0;
        std::string style;
        u32 idx = 0;
        char path[256];
        if (HiresSpriteIndex(pTexture, &style, &idx))
        {
            snprintf(path, sizeof(path), "data/hires/%s/sprite_%04u%s.png", style.c_str(), (unsigned)(idx + shift), pSuffix);
            if (HiresFileExists(path))
            {
                pAlt = new TexData();
                pAlt->mDirty[kOpaque] = pAlt->mDirty[kAlpha] = true;
                pAlt->mPalId = -2; // so the first use copies the base's
                pAlt->mAltOf = pBase;
            }
        }
        it = gAltData.insert(std::make_pair(key, pAlt)).first;
    }
    TexData* pAlt = it->second;
    if (pAlt && pAlt->mPalId != pBase->mPalId)
    {
        pAlt->mPalId = pBase->mPalId; // another remap: load again
        pAlt->mDirty[kOpaque] = pAlt->mDirty[kAlpha] = true;
        for (s32 v = 0; v < 2; v++)
        {
            for (s32 s = 0; s < kMaxSubFrames - 1; s++)
            {
                pAlt->mSubDirty[v][s] = true;
            }
        }
    }
    return pAlt;
}

RTexture* Resolve(STexture* pTexture, int variant, s32 subFrame = 0, bool* pIsHires = 0, f32* pGrow = 0)
{
    TexData* pData = Data(pTexture);
    if (!pData || !gRenderer)
    {
        return 0;
    }
    if (pData->mImage)
    {
        variant = kOpaque;
        subFrame = 0;
    }
    if (subFrame < 0 || subFrame >= kMaxSubFrames || !gHiresTextures || !gPedInbetweens)
    {
        subFrame = 0;
    }
    AltScope altScope;
    if (gHiresTextures && !pData->mImage && (gDrawIdleImage >= 0 || gDrawWeapon > 0))
    {
        char suffix[16];
        s32 altId = 0, shift = 0;
        if (gDrawIdleImage >= 0)
        {
            altId = 100 + gDrawIdleImage;
            // Images from 2000 up are a weapon being drawn (100 per weapon type), from 1000 up the fidget series.
            if (gDrawIdleImage >= 2000)
            {
                snprintf(suffix, sizeof(suffix), "_w%d_d%d", (gDrawIdleImage - 2000) / 100, gDrawIdleImage % 100);
            }
            else
            {
                snprintf(suffix, sizeof(suffix), "_%c%d", gDrawIdleImage >= 1000 ? 'j' : 'i', gDrawIdleImage % 1000);
            }
            shift = -gDrawIdleShift;
            subFrame = 0;
        }
        else
        {
            // A shift borrows another sprite's weapon art (an armed ped standing still).
            shift = -gDrawIdleShift;
            altId = gDrawWeapon + (shift ? 1000 : 0);
            subFrame = shift ? 0 : subFrame;
            snprintf(suffix, sizeof(suffix), "_w%d", gDrawWeapon - 1);
        }
        if (TexData* pAlt = AltData(pTexture, pData, altId, suffix, shift))
        {
            pData = pAlt;
            altScope.Set(suffix, shift);
        }
    }
    if (pData->mEpoch != gTextureEpoch)
    {
        pData->mEpoch = gTextureEpoch;
        pData->mDirty[kOpaque] = pData->mDirty[kAlpha] = true;
        for (s32 v = 0; v < 2; v++)
        {
            for (s32 s = 0; s < kMaxSubFrames - 1; s++)
            {
                pData->mSubDirty[v][s] = true;
            }
        }
    }
    if (subFrame > 0)
    {
        const s32 sIdx = subFrame - 1;
        if (!pData->mSubTex[variant][sIdx])
        {
            pData->mSubTex[variant][sIdx] = gRenderer->CreateTexture();
            pData->mSubDirty[variant][sIdx] = true;
        }
        if (pData->mSubDirty[variant][sIdx])
        {
            std::vector<u32> hdPixels;
            s32 hdW = 0, hdH = 0;
            std::string sidecarStem;
            if (TryLoadHires(pTexture, pData, hdPixels, &hdW, &hdH, &sidecarStem, 0, subFrame))
            {
                pData->mSubHires[variant][sIdx] = true;
                HiresGrow(pTexture, hdW, hdH, pData->mGrow[variant][subFrame]);
                const RMipmaps mip = variant == kAlpha ? RMIP_ALPHA : RMIP_OPAQUE;
                gRenderer->UploadTexture(pData->mSubTex[variant][sIdx], hdW, hdH, &hdPixels[0], mip);
                gRenderer->UploadSidecar(pData->mSubTex[variant][sIdx], 0, 0, 0, 0, RMIP_NONE);
                gRenderer->UploadSidecar(pData->mSubTex[variant][sIdx], 1, 0, 0, 0, RMIP_NONE);
                gRenderer->UploadSidecar(pData->mSubTex[variant][sIdx], 2, 0, 0, 0, RMIP_NONE);
                gRenderer->UploadSidecar(pData->mSubTex[variant][sIdx], 3, 0, 0, 0, RMIP_NONE);
            }
            else
            {
                pData->mSubHires[variant][sIdx] = false;
            }
            pData->mSubDirty[variant][sIdx] = false;
        }
        if (pData->mSubHires[variant][sIdx])
        {
            if (pIsHires)
            {
                *pIsHires = true;
            }
            if (pGrow)
            {
                pGrow[0] = pData->mGrow[variant][subFrame][0];
                pGrow[1] = pData->mGrow[variant][subFrame][1];
            }
            return pData->mSubTex[variant][sIdx];
        }
        // Missing sub-frame: fall back unchanged to the base frame.
        subFrame = 0;
    }
    if (!pData->mTex[variant])
    {
        pData->mTex[variant] = gRenderer->CreateTexture();
    }
    if (pData->mDirty[variant])
    {
        const s32 w = pTexture->field_E_width;
        const s32 h = pTexture->field_10_height;
        std::vector<u32> hdPixels;
        s32 hdW = 0, hdH = 0;
        std::string sidecarStem;
        u32 dmgMask = 0;
        if (pData->mImage)
        {
            if (gHiresTextures && port_ModArtOn() && !pData->mImagePath.empty() &&
                LoadPngRgba(pData->mImagePath.c_str(), &hdPixels, &hdW, &hdH))
            {
                pData->mHires = true;
                gRenderer->UploadTexture(pData->mTex[variant], hdW, hdH, &hdPixels[0], RMIP_OPAQUE);
            }
            else
            {
                pData->mHires = false;
                gRenderer->UploadTexture(pData->mTex[variant], w, h, &pData->mPixels[0], RMIP_NONE);
            }
            gRenderer->UploadSidecar(pData->mTex[variant], 0, 0, 0, 0, RMIP_NONE);
            gRenderer->UploadSidecar(pData->mTex[variant], 1, 0, 0, 0, RMIP_NONE);
            gRenderer->UploadSidecar(pData->mTex[variant], 2, 0, 0, 0, RMIP_NONE);
            gRenderer->UploadSidecar(pData->mTex[variant], 3, 0, 0, 0, RMIP_NONE);
        }
        else if (TryLoadHires(pTexture, pData, hdPixels, &hdW, &hdH, &sidecarStem, &dmgMask))
        {
            pData->mHires = true;
            HiresGrow(pTexture, hdW, hdH, pData->mGrow[variant][0]);
            const RMipmaps mip = variant == kAlpha ? RMIP_ALPHA : RMIP_OPAQUE;
            gRenderer->UploadTexture(pData->mTex[variant], hdW, hdH, &hdPixels[0], mip);
            LoadGroundMask(pData->mTex[variant], sidecarStem);
            bool hasEm = false;
            if (gEmissive && !sidecarStem.empty())
            {
                std::string emPath = sidecarStem + "_e.png";
                std::vector<u32> emPx;
                s32 emW = 0, emH = 0;
                hasEm = LoadPngRgba(emPath.c_str(), &emPx, &emW, &emH);
                // A car's lit lamps glow by night.
                if (dmgMask & kCarLightBits)
                {
                    if (!hasEm)
                    {
                        emW = hdW, emH = hdH;
                        emPx.assign((size_t)hdW * hdH, 0);
                    }
                    hasEm = BlendCarLights(sidecarStem.c_str(), "_e", dmgMask, emPx, emW, emH) || hasEm;
                }
                if (hasEm)
                {
                    gRenderer->UploadSidecar(pData->mTex[variant], 0, emW, emH, &emPx[0], mip);
                }
            }
            if (!hasEm)
            {
                gRenderer->UploadSidecar(pData->mTex[variant], 0, 0, 0, 0, RMIP_NONE);
            }
            bool hasGloss = false;
            if ((gSpriteSpecular || gNormals) && !sidecarStem.empty())
            {
                std::string glPath = sidecarStem + "_gloss.png";
                std::vector<u32> glPx;
                s32 glW = 0, glH = 0;
                // WET BLOOD: a blood sprite's own mask, for its frame, stands in for the plain one.
                bool wet = false;
                if (gWetBlood)
                {
                    wet = LoadPngRgba((sidecarStem + "_wet.png").c_str(), &glPx, &glW, &glH);
                }
                if (wet || LoadPngRgba(glPath.c_str(), &glPx, &glW, &glH))
                {
                    for (u32 bit = 0; bit < 5; bit++)
                    {
                        if (!(dmgMask & (1u << bit)))
                        {
                            continue;
                        }
                        char dgPath[256];
                        snprintf(dgPath, sizeof(dgPath), "%s_d%u_gloss.png", sidecarStem.c_str(), bit);
                        std::vector<u32> dgPx;
                        s32 dw = 0, dh = 0;
                        if (LoadPngRgba(dgPath, &dgPx, &dw, &dh) && dw == glW && dh == glH)
                        {
                            BlendOverRgba(glPx, dgPx);
                        }
                    }
                    gRenderer->UploadSidecar(pData->mTex[variant], 1, glW, glH, &glPx[0], mip);
                    hasGloss = true;
                }
            }
            if (!hasGloss)
            {
                gRenderer->UploadSidecar(pData->mTex[variant], 1, 0, 0, 0, RMIP_NONE);
            }
            bool hasNormal = false;
            if (gNormals && !sidecarStem.empty())
            {
                std::string nPath = sidecarStem + "_n.png";
                std::vector<u32> nPx;
                s32 nW = 0, nH = 0;
                bool wetN = false;
                if (gWetBlood)
                {
                    wetN = LoadPngRgba((sidecarStem + "_wet_n.png").c_str(), &nPx, &nW, &nH);
                }
                if (wetN || LoadPngRgba(nPath.c_str(), &nPx, &nW, &nH))
                {
                    for (u32 bit = 0; bit < 5; bit++)
                    {
                        if (!(dmgMask & (1u << bit)))
                        {
                            continue;
                        }
                        char dnPath[256];
                        snprintf(dnPath, sizeof(dnPath), "%s_d%u_n.png", sidecarStem.c_str(), bit);
                        std::vector<u32> dnPx;
                        s32 dw = 0, dh = 0;
                        if (LoadPngRgba(dnPath, &dnPx, &dw, &dh) && dw == nW && dh == nH)
                        {
                            BlendOverRgba(nPx, dnPx);
                        }
                    }
                    gRenderer->UploadSidecar(pData->mTex[variant], 2, nW, nH, &nPx[0], mip);
                    hasNormal = true;
                }
            }
            if (!hasNormal)
            {
                gRenderer->UploadSidecar(pData->mTex[variant], 2, 0, 0, 0, RMIP_NONE);
            }
        }
        else if (pTexture->field_14_original_pixel_data_ptr && pTexture->field_18_pPaltData && w > 0 && h > 0)
        {
            pData->mHires = false;
            gRenderer->UploadSidecar(pData->mTex[variant], 0, 0, 0, 0, RMIP_NONE);
            gRenderer->UploadSidecar(pData->mTex[variant], 1, 0, 0, 0, RMIP_NONE);
            gRenderer->UploadSidecar(pData->mTex[variant], 2, 0, 0, 0, RMIP_NONE);
            gRenderer->UploadSidecar(pData->mTex[variant], 3, 0, 0, 0, RMIP_NONE);
            const u32* pal = ((const PalEntry*)pTexture->field_18_pPaltData)->mRgba[variant];
            const s32 slot = SlotSize(w, h);
            gConvertBuffer.assign((size_t)slot * slot, 0);
            for (s32 y = 0; y < h; y++)
            {
                // Sprite and tile pages are 256 pixels wide.
                const u8* src = pTexture->field_14_original_pixel_data_ptr + (size_t)y * 256;
                u32* dst = &gConvertBuffer[(size_t)y * slot];
                for (s32 x = 0; x < w; x++)
                {
                    dst[x] = pal[src[x]];
                }
                if (w < slot)
                {
                    dst[w] = dst[w - 1];
                }
            }
            if (h < slot)
            {
                memcpy(&gConvertBuffer[(size_t)h * slot], &gConvertBuffer[(size_t)(h - 1) * slot], (size_t)slot * 4);
            }
            gRenderer->UploadTexture(pData->mTex[variant], slot, slot, &gConvertBuffer[0], variant == kAlpha ? RMIP_ALPHA : RMIP_OPAQUE);
        }
        else
        {
            return 0;
        }
        pData->mDirty[variant] = false;
    }
    if (pIsHires)
    {
        *pIsHires = pData->mHires;
    }
    if (pGrow && pData->mHires)
    {
        pGrow[0] = pData->mGrow[variant][0][0];
        pGrow[1] = pData->mGrow[variant][0][1];
    }
    return pData->mTex[variant];
}

void ConvertPalette(PalEntry* pPal)
{
    for (s32 i = 0; i < 256; i++)
    {
        const u32 c = pPal->mRaw[i];
        const u32 r = (c >> 16) & 0xFF, g = (c >> 8) & 0xFF, b = c & 0xFF;
        const u32 a = i == 0 ? 0 : 0xFF000000u;
        if (gTrueColour)
        {
            pPal->mRgba[kOpaque][i] = pPal->mRgba[kAlpha][i] = r | (g << 8) | (b << 16) | a;
            continue;
        }
        // 16-bit textures: bits truncated, expanded by replication when sampled.
        pPal->mRgba[kOpaque][i] = ((r & 0xF8) | (r >> 5)) | (((g & 0xFC) | (g >> 6)) << 8) | (((b & 0xF8) | (b >> 5)) << 16) | a;
        pPal->mRgba[kAlpha][i] = ((r >> 4) * 17) | (((g >> 4) * 17) << 8) | (((b >> 4) * 17) << 16) | a;
    }
}

// Follows option changes (live toggle, ini edits): palettes and textures are converted again.
// REFLECTIONS set to FULL: data/hires/env/dawn, day, dusk and night.png, all of day.png's size. One that is missing (or
// of another size) is the day's, tinted.
void LoadSkies()
{
    const bool full = gRenderer->Options().mFullReflections;
    if (full == gSkiesAttempted)
    {
        return;
    }
    gSkiesAttempted = full;
    std::vector<u32> day, sky, all;
    s32 w = 0, h = 0;
    if (!full || !LoadPngRgba("data/hires/env/day.png", &day, &w, &h))
    {
        gRenderer->UploadSkies(0, 0, 0, NULL);
        return;
    }
    static const char* const kNames[] = {"dawn", "day", "dusk", "night"};
    static const f32 kTints[][3] = {{0.80f, 0.62f, 0.58f}, {1.0f, 1.0f, 1.0f}, {0.82f, 0.56f, 0.44f}, {0.11f, 0.12f, 0.18f}};
    for (s32 i = 0; i < 4; i++)
    {
        s32 sw = 0, sh = 0;
        char path[64];
        snprintf(path, sizeof(path), "data/hires/env/%s.png", kNames[i]);
        if (!LoadPngRgba(path, &sky, &sw, &sh) || sw != w || sh != h)
        {
            sky = day;
            for (size_t p = 0; p < sky.size(); p++)
            {
                const u32 c = sky[p];
                sky[p] = (u32)((c & 0xFF) * kTints[i][0]) | (u32)((c >> 8 & 0xFF) * kTints[i][1]) << 8 |
                         (u32)((c >> 16 & 0xFF) * kTints[i][2]) << 16 | (c & 0xFF000000u);
            }
        }
        all.insert(all.end(), sky.begin(), sky.end());
    }
    gRenderer->UploadSkies(w, h, 4, &all[0]);
}

void SyncOptions()
{
    if (!gRenderer)
    {
        return;
    }
    const bool modArt = port_ModArtOn();
    if (modArt != gModArtCache)
    {
        gModArtCache = modArt;
        gTextureEpoch++;
    }
    if (gRenderer->Options().mGeneration == gOptionsGeneration)
    {
        return;
    }
    gOptionsGeneration = gRenderer->Options().mGeneration;
    const bool emissive = gRenderer->Options().mEmissive;
    if (emissive != gEmissive)
    {
        gEmissive = emissive;
        gTextureEpoch++;
    }
    const bool spec = gRenderer->Options().mSpriteSpecular;
    if (spec != gSpriteSpecular)
    {
        gSpriteSpecular = spec;
        gTextureEpoch++;
    }
    const bool wetBlood = gRenderer->Options().mWetBlood;
    if (wetBlood != gWetBlood)
    {
        gWetBlood = wetBlood;
        gTextureEpoch++;
    }
    if (gRenderer->Options().Normals() != gNormals)
    {
        gNormals = !gNormals;
        gTextureEpoch++;
    }
    const bool dayRefl = gRenderer->Options().mDayReflections;
    if (dayRefl != gDayReflections)
    {
        gDayReflections = dayRefl;
        gDayEnvAttempted = false;
        if (!gDayReflections)
        {
            gRenderer->UploadEnvMap(0, 0, 0);
        }
    }
    if (gDayReflections && !gDayEnvAttempted)
    {
        gDayEnvAttempted = true;
        std::vector<u32> envPx;
        s32 ew = 0, eh = 0;
        if (LoadPngRgba("data/hires/env/day.png", &envPx, &ew, &eh))
        {
            gRenderer->UploadEnvMap(ew, eh, &envPx[0]);
        }
    }
    LoadSkies();
    const bool trueColour = gRenderer->Options().mTrueColour;
    if (trueColour != gTrueColour)
    {
        gTrueColour = trueColour;
        for (s32 i = 0; i < 16384; i++)
        {
            if (gPals[i])
            {
                ConvertPalette(gPals[i]);
            }
        }
        gTextureEpoch++;
    }
    const bool mipmaps = gRenderer->Options().Mipmaps();
    if (mipmaps != gMipmaps)
    {
        gMipmaps = mipmaps;
        gTextureEpoch++;
    }
    gLightsDirty = true;
}

// The lights that are on: those UploadLights gives the renderer.
bool Uploaded(const LightInternal& l)
{
    return (l.mFlags & 0x30000) == 0x10000;
}

void UploadLights()
{
    static RLight sLights[256];
    s32 n = 0;
    for (u32 j = 0; j < gNumLights; j++)
    {
        const LightInternal& l = gLights[j];
        if (!Uploaded(l))
        {
            continue;
        }
        RLight& o = sLights[n++];
        o.x = l.mX, o.y = l.mY, o.z = l.mZ;
        o.radius = l.mRadius;
        o.ceiling = l.mCeiling;
        o.r = l.mR * l.mBrightness, o.g = l.mG * l.mBrightness, o.b = l.mB * l.mBrightness;
        o.dx = l.mDx, o.dy = l.mDy, o.width = l.mWidth, o.beam = l.mBeam;
    }
    gRenderer->SetLights(sLights, n, gAmbient, 1.0f - gLightScale);
    gLightsDirty = false;
}

// The original's table driven square root (12 bit mantissa index, 4096 entries).
u32 gSqrtTable[4096];

void InitSqrtTable()
{
    for (u32 i = 0; i < 2048; i++)
    {
        union { u32 u; f32 f; } a, b;
        a.u = (i << 12) | 0x3F800000u; // [1, 2)
        b.u = (i << 12) | 0x40000000u; // [2, 4)
        a.f = (f32)sqrt((double)a.f);
        b.f = (f32)sqrt((double)b.f);
        gSqrtTable[i] = a.u & 0x7FFFFF;
        gSqrtTable[2048 + i] = b.u & 0x7FFFFF;
    }
}

f32 TableSqrt(f32 x)
{
    union { u32 u; f32 f; } v;
    v.f = x;
    u32 mant = v.u & 0x7FFFFF;
    u32 exp = (v.u & 0x7F800000u) >> 1;
    if (exp & 0x400000)
    {
        exp += 0x20000000u;
    }
    else
    {
        exp += 0x1F800000u;
        mant |= 0x800000;
    }
    v.u = gSqrtTable[mant >> 12] | (exp & 0x7F800000u);
    return v.f;
}

f32 SmoothStep(f32 t)
{
    t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
    return t * t * (3.0f - 2.0f * t);
}

// A beam's light at (dx, dy) from its lamp, 0 to 2: a glow on the lamp and a wide soft cone, gaussian
// across (sigma the light's width, opening about 60 degrees), fading fast along. Nothing behind the lamp.
f32 Beam(const LightInternal& light, f32 dx, f32 dy)
{
    const f32 r = light.mRadius;
    const f32 along = dx * light.mDx + dy * light.mDy;
    const f32 ahead = along > 0.0f ? along : 0.0f;
    const f32 across2 = dx * dx + dy * dy - along * along;
    const f32 sigma = light.mWidth + 0.58f * ahead;
    const f32 cone = expf(-ahead / (0.33f * r)) * expf(-across2 / (2.0f * sigma * sigma));
    const f32 glow = expf(-(dx * dx + dy * dy) / (2.0f * 0.12f * 0.12f));
    return SmoothStep((along + 0.02f) / 0.1f) * (1.0f - SmoothStep((along - 0.7f * r) / (0.3f * r))) * (cone + glow);
}

// The most the beams together add to a point (the port's headlights), so that a group of cars
// doesn't light a whole junction; the game's own lights add up freely.
const f32 kSpotCap = 0.6f;

f32 Cap(f32 v)
{
    return v > kSpotCap ? kSpotCap : v;
}

// A light is gone this far above its ceiling (also in the shader's LightSum).
const f32 kCeilingFade = 0.4f;
// The ceiling of a light for the smoke only (port_AddSmokeLight): far below anything, so the world gets none of it.
const f32 kSmokeOnly = -1e6f;

f32 BelowCeiling(const LightInternal& light, f32 z)
{
    return 1.0f - SmoothStep((z - light.mCeiling) / kCeilingFade);
}

// The ambient light on a colour channel. As the lights fade out (the DAY-NIGHT CYCLE's day) it takes on the
// unlit colour, so that at full ambient it draws as unlit.
f32 Ambient(s32 i, u32 channel)
{
    return gAmbient[i] - (1.0f - gLightScale) * (255 - channel) * (gAmbient[i] / 255.0f);
}

// The lights that can reach a primitive, in their order: those LightVertex skips at every corner are left out.
u16 gNearLights[256];
// Each light's index among those UploadLights gives the renderer (BuildNearGrid).
u8 gUploadedIndex[256];

// The lights binned by the cells of the map their reach overlaps (a bit per light), so that a primitive looks only
// at those of its cells. Rebuilt when the lights change (gLightsVersion).
struct NearGrid
{
    u32 mVersion = ~0u;
    f32 mX0, mY0, mInv;
    s32 mW, mH;
    std::vector<uint64_t> mMasks; // 4 per cell
} gNearGrid;

const s32 kMaxNearCells = 4096;

// A light's reach on the grid: a little more than the sqrt(1.001) NearLights' test allows, rounding included.
f32 GridReach(const LightInternal& light)
{
    return light.mRadius * 1.001f + 0.01f;
}

void BuildNearGrid()
{
    NearGrid& g = gNearGrid;
    g.mVersion = gLightsVersion;
    g.mW = g.mH = 0;
    f32 x0 = FLT_MAX, y0 = FLT_MAX, x1 = -FLT_MAX, y1 = -FLT_MAX;
    u32 uploaded = 0;
    for (u32 j = 0; j < gNumLights; j++)
    {
        const LightInternal& light = gLights[j];
        if (!Uploaded(light))
        {
            continue;
        }
        gUploadedIndex[j] = (u8)uploaded++;
        const f32 r = GridReach(light);
        x0 = light.mX - r < x0 ? light.mX - r : x0;
        y0 = light.mY - r < y0 ? light.mY - r : y0;
        x1 = light.mX + r > x1 ? light.mX + r : x1;
        y1 = light.mY + r > y1 ? light.mY + r : y1;
    }
    if (!(x0 <= x1 && y0 <= y1) || x1 - x0 > 1e6f || y1 - y0 > 1e6f)
    {
        return;
    }
    f32 cell = 1.0f;
    while ((x1 - x0) / cell * ((y1 - y0) / cell) > (f32)kMaxNearCells)
    {
        cell *= 2.0f;
    }
    g.mX0 = x0;
    g.mY0 = y0;
    g.mInv = 1.0f / cell;
    g.mW = (s32)((x1 - x0) * g.mInv) + 1;
    g.mH = (s32)((y1 - y0) * g.mInv) + 1;
    g.mMasks.assign((size_t)g.mW * g.mH * 4, 0);
    for (u32 j = 0; j < gNumLights; j++)
    {
        const LightInternal& light = gLights[j];
        if (!Uploaded(light))
        {
            continue;
        }
        const f32 r = GridReach(light);
        const s32 cx0 = (s32)((light.mX - r - x0) * g.mInv), cx1 = (s32)((light.mX + r - x0) * g.mInv);
        const s32 cy0 = (s32)((light.mY - r - y0) * g.mInv), cy1 = (s32)((light.mY + r - y0) * g.mInv);
        for (s32 cy = cy0 < 0 ? 0 : cy0; cy <= cy1 && cy < g.mH; cy++)
        {
            for (s32 cx = cx0 < 0 ? 0 : cx0; cx <= cx1 && cx < g.mW; cx++)
            {
                g.mMasks[((size_t)cy * g.mW + cx) * 4 + (j >> 6)] |= 1ull << (j & 63);
            }
        }
    }
}

u32 NearLights(const Vert* pWorld, s32 count)
{
    f32 x0 = pWorld[0].x, x1 = x0, y0 = pWorld[0].y, y1 = y0, z0 = pWorld[0].z, z1 = z0;
    for (s32 i = 1; i < count; i++)
    {
        x0 = pWorld[i].x < x0 ? pWorld[i].x : x0;
        x1 = pWorld[i].x > x1 ? pWorld[i].x : x1;
        y0 = pWorld[i].y < y0 ? pWorld[i].y : y0;
        y1 = pWorld[i].y > y1 ? pWorld[i].y : y1;
        z0 = pWorld[i].z < z0 ? pWorld[i].z : z0;
        z1 = pWorld[i].z > z1 ? pWorld[i].z : z1;
    }
    if (gNearGrid.mVersion != gLightsVersion)
    {
        BuildNearGrid();
    }
    const NearGrid& g = gNearGrid;
    uint64_t mask[4] = {0, 0, 0, 0};
    const f32 fx0 = (x0 - g.mX0) * g.mInv, fx1 = (x1 - g.mX0) * g.mInv;
    const f32 fy0 = (y0 - g.mY0) * g.mInv, fy1 = (y1 - g.mY0) * g.mInv;
    if (!g.mW || !(fx1 >= 0.0f && fy1 >= 0.0f && fx0 < (f32)g.mW && fy0 < (f32)g.mH))
    {
        return 0;
    }
    const s32 cx0 = fx0 > 0.0f ? (s32)fx0 : 0, cy0 = fy0 > 0.0f ? (s32)fy0 : 0;
    const s32 cx1 = fx1 < (f32)(g.mW - 1) ? (s32)fx1 : g.mW - 1, cy1 = fy1 < (f32)(g.mH - 1) ? (s32)fy1 : g.mH - 1;
    for (s32 cy = cy0; cy <= cy1; cy++)
    {
        const uint64_t* pCell = &g.mMasks[((size_t)cy * g.mW + cx0) * 4];
        for (s32 cx = cx0; cx <= cx1; cx++, pCell += 4)
        {
            mask[0] |= pCell[0], mask[1] |= pCell[1], mask[2] |= pCell[2], mask[3] |= pCell[3];
        }
    }
    u32 n = 0;
    for (u32 w = 0; w < 4; w++)
    {
        for (uint64_t m = mask[w]; m; m &= m - 1)
        {
            const u32 j = w * 64 + (u32)__builtin_ctzll(m);
            const LightInternal& light = gLights[j];
            // No corner is nearer on any axis; the margin covers rounding against LightVertex's own distance.
            const f32 dx = light.mX < x0 ? x0 - light.mX : (light.mX > x1 ? light.mX - x1 : 0.0f);
            const f32 dy = light.mY < y0 ? y0 - light.mY : (light.mY > y1 ? light.mY - y1 : 0.0f);
            const f32 dz = light.mZ < z0 ? z0 - light.mZ : (light.mZ > z1 ? light.mZ - z1 : 0.0f);
            if (dx * dx + dy * dy + dz * dz > light.mRadiusSquared * 1.001f)
            {
                continue;
            }
            gNearLights[n++] = (u16)j;
        }
    }
    return n;
}

// The share of a lit colour that ambient occlusion darkens: all of the ambient light and a little of the lights'.
const f32 kAoOfLights = 0.25f;

f32 AoShare(f32 ambient, f32 total)
{
    return total > 1.0f ? (ambient + kAoOfLights * (total - ambient)) / total : 1.0f;
}

// numNear: the primitive's NearLights. pAoShare, when given: AoShare of the result. smoke: a particle (FLAG_TINTED),
// which floats above the lights' ceilings and gets the smoke's own lights.
u32 LightVertex(const Vert& vert, u8 shade, u32 colour, u32 numNear, f32* pAoShare = NULL, bool smoke = false)
{
    f32 lr = 0.0f, lg = 0.0f, lb = 0.0f;
    f32 sr = 0.0f, sg = 0.0f, sb = 0.0f;
    for (u32 k = 0; k < numNear; k++)
    {
        const LightInternal& light = gLights[gNearLights[k]];
        if (!Uploaded(light))
        {
            continue;
        }
        const f32 dx = vert.x - light.mX;
        const f32 dy = vert.y - light.mY;
        const f32 dz = vert.z - light.mZ;
        const f32 d2 = dx * dx + dy * dy + dz * dz;
        if (d2 > light.mRadiusSquared)
        {
            continue;
        }
        const f32 dist = TableSqrt(d2);
        const f32 att = (light.mRadius - dist) * light.mInvRadius;
        if (att > 0.0f)
        {
            const bool spot = light.mBeam > 0.0f;
            const f32 k = light.mBrightness * (spot ? Beam(light, dx, dy) : att) * (smoke ? 1.0f : BelowCeiling(light, vert.z));
            (spot ? sr : lr) += light.mR * k;
            (spot ? sg : lg) += light.mG * k;
            (spot ? sb : lb) += light.mB * k;
        }
    }
    lr += Cap(sr);
    lg += Cap(sg);
    lb += Cap(sb);
    const f32 n = shade / 255.0f;
    // Rounded while the lights fade, so that it meets the unlit colour.
    const f32 round = gLightScale < 1.0f ? 0.5f : 0.0f;
    f32 r = n * ((colour >> 16) & 0xFF) * lr + Ambient(0, (colour >> 16) & 0xFF) + round;
    f32 g = n * ((colour >> 8) & 0xFF) * lg + Ambient(1, (colour >> 8) & 0xFF) + round;
    f32 b = n * (colour & 0xFF) * lb + Ambient(2, colour & 0xFF) + round;
    const u32 ri = r > 255.0f ? 255 : (u32)r;
    const u32 gi = g > 255.0f ? 255 : (u32)g;
    const u32 bi = b > 255.0f ? 255 : (u32)b;
    if (pAoShare)
    {
        const f32 ambient = Ambient(0, (colour >> 16) & 0xFF) + Ambient(1, (colour >> 8) & 0xFF) + Ambient(2, colour & 0xFF);
        const f32 total = (f32)(ri + gi + bi);
        *pAoShare = AoShare(ambient < total ? ambient : total, total);
    }
    return (colour & 0xFF000000u) | (ri << 16) | (gi << 8) | bi;
}

// D3D ARGB to the renderer's RGBA byte order.
u32 ArgbToRgba(u32 c)
{
    return ((c >> 16) & 0xFF) | (c & 0xFF00) | ((c & 0xFF) << 16) | (c & 0xFF000000u);
}

void Trace(const char* what, u32 flags, STexture* pTexture, const Vert* pVerts, s32 count, u32 colour)
{
    fprintf(stderr, "%s f=%05x tex=%u(%ux%u) c=%u", what, flags, pTexture ? pTexture->field_0_id : 0,
            pTexture ? pTexture->field_E_width : 0, pTexture ? pTexture->field_10_height : 0, colour);
    for (s32 i = 0; i < count; i++)
    {
        fprintf(stderr, " [%.3f %.3f %.6f d=%08x uv=%.3f %.3f]", pVerts[i].x, pVerts[i].y, pVerts[i].z, pVerts[i].diff,
                pVerts[i].u, pVerts[i].v);
    }
    fprintf(stderr, "\n");
}

const u32 FLAG_INTERNAL_BLIT = 0x80000000u;
// The port's sprite shadow (port/src/shadows.cpp): a quad with world positions in pVerts[4..7] and its blur
// radius in the red channel (texels * 32), drawn soft when the option is on.
const u32 FLAG_SOFT_SHADOW = 0x40000000u;
// The port's particles (port_DrawParticles), lit as the world's sprites but in their own colour: the vertex colour
// is a tint that the light, ambient included, multiplies, where the game's sprites take theirs from the texture.
const u32 FLAG_TINTED = 0x10000000u;

// Grows a sprite quad (corners in the order of increasing u, then v) by its blur radius plus a texel; the corners'
// largest, where they differ (Y2K Madness: a sun shadow softer toward its tip).
void ExpandShadow(Vert* pVerts)
{
    const f32 du = pVerts[1].u - pVerts[0].u;
    const f32 dv = pVerts[3].v - pVerts[0].v;
    if (du <= 0.0f || dv <= 0.0f)
    {
        return;
    }
    u32 blur = 0;
    for (s32 i = 0; i < 4; i++)
    {
        blur = ((pVerts[i].diff >> 16) & 0xFF) > blur ? ((pVerts[i].diff >> 16) & 0xFF) : blur;
    }
    const f32 e = blur / 32.0f + 1.0f;
    for (s32 k = 0; k < 8; k += 4)
    {
        const f32 ux = (pVerts[k + 1].x - pVerts[k].x) / du, uy = (pVerts[k + 1].y - pVerts[k].y) / du;
        const f32 vx = (pVerts[k + 3].x - pVerts[k].x) / dv, vy = (pVerts[k + 3].y - pVerts[k].y) / dv;
        for (s32 i = 0; i < 4; i++)
        {
            const f32 su = i == 1 || i == 2 ? e : -e;
            const f32 sv = i >= 2 ? e : -e;
            pVerts[k + i].x += su * ux + sv * vx;
            pVerts[k + i].y += su * uy + sv * vy;
        }
    }
    for (s32 i = 0; i < 4; i++)
    {
        pVerts[i].u += i == 1 || i == 2 ? e : -e;
        pVerts[i].v += i >= 2 ? e : -e;
    }
}

// pOwn: a texture of the port's own instead of pTexture, its UVs normalised.
void RenderVerts(u32 flags, STexture* pTexture, Vert* pVerts, s32 count, u32 baseColour, RTexture* pOwn = NULL)
{
    if (gTraceScene && gSceneCount == gTraceScene)
    {
        Trace("draw", flags, pTexture, pVerts, count, baseColour);
    }
    if (count < 3 || count > 4 || pVerts[0].z <= 0.0f || !gRenderer)
    {
        return;
    }
    const bool softShadow = (flags & FLAG_SOFT_SHADOW) && count == 4 && gRenderer->Options().mSoftShadows;
    if (softShadow)
    {
        ExpandShadow(pVerts);
    }
    // As the original: skip primitives entirely outside the gbh_SetWindow rectangle.
    f32 minX = pVerts[0].x, maxX = minX, minY = pVerts[0].y, maxY = minY;
    for (s32 i = 1; i < count; i++)
    {
        minX = pVerts[i].x < minX ? pVerts[i].x : minX;
        maxX = pVerts[i].x > maxX ? pVerts[i].x : maxX;
        minY = pVerts[i].y < minY ? pVerts[i].y : minY;
        maxY = pVerts[i].y > maxY ? pVerts[i].y : maxY;
    }
    if (!(flags & FLAG_INTERNAL_BLIT) && (minX > gWindow[2] || maxX < gWindow[0] || minY > gWindow[3] || maxY < gWindow[1]))
    {
        return;
    }
    if (flags & FLAG_FIT_TO_TEXTURE)
    {
        flags |= FLAG_NO_FILTER;
    }

    RTexture* pTex = pOwn;
    bool isHires = false;
    f32 grow[2] = {1.0f, 1.0f};
    if (!pTex && pTexture)
    {
        pTex = Resolve(pTexture, (flags & (FLAG_BLEND_ADD | FLAG_BLEND_ALPHA | FLAG_COLOUR_KEY)) ? kAlpha : kOpaque, gDrawSubFrame, &isHires, grow);
        if (isHires && Data(pTexture) && Data(pTexture)->mImage)
        {
            flags &= ~FLAG_NO_FILTER;
        }
    }
    // Oversize HD sprite: stretch the quad about its centre for this draw only; the game's corners are put back.
    struct RestoreCorners
    {
        Vert* mVerts = 0;
        f32 mXy[8];
        ~RestoreCorners()
        {
            for (s32 i = 0; mVerts && i < 4; i++)
            {
                mVerts[i].x = mXy[i * 2];
                mVerts[i].y = mXy[i * 2 + 1];
            }
        }
    } restore;
    if (isHires && count == 4 && (grow[0] != 1.0f || grow[1] != 1.0f) && grow[0] > 0.0f && grow[1] > 0.0f)
    {
        restore.mVerts = pVerts;
        f32 cx = 0.0f, cy = 0.0f;
        for (s32 i = 0; i < 4; i++)
        {
            restore.mXy[i * 2] = pVerts[i].x;
            restore.mXy[i * 2 + 1] = pVerts[i].y;
            cx += pVerts[i].x * 0.25f;
            cy += pVerts[i].y * 0.25f;
        }
        // Edge 0-1 runs along the texture's width unless the UVs are turned a quarter.
        const bool alongU = pVerts[0].u != pVerts[1].u;
        const f32 g01 = alongU ? grow[0] : grow[1];
        const f32 g03 = alongU ? grow[1] : grow[0];
        const f32 ax = (pVerts[1].x - pVerts[0].x) * 0.5f * g01, ay = (pVerts[1].y - pVerts[0].y) * 0.5f * g01;
        const f32 bx = (pVerts[3].x - pVerts[0].x) * 0.5f * g03, by = (pVerts[3].y - pVerts[0].y) * 0.5f * g03;
        static const f32 kA[4] = {-1.0f, 1.0f, 1.0f, -1.0f};
        static const f32 kB[4] = {-1.0f, -1.0f, 1.0f, 1.0f};
        for (s32 i = 0; i < 4; i++)
        {
            pVerts[i].x = cx + kA[i] * ax + kB[i] * bx;
            pVerts[i].y = cy + kA[i] * ay + kB[i] * by;
        }
    }
    const f32 texW = pTexture && pTexture->field_E_width ? (f32)pTexture->field_E_width : 1.0f;
    const f32 texH = pTexture && pTexture->field_10_height ? (f32)pTexture->field_10_height : 1.0f;
    const bool image = pOwn || (pTexture && Data(pTexture) && (Data(pTexture)->mImage || isHires));
    const f32 slotScale = image ? 1.0f : 1.0f / (f32)SlotSize((s32)texW, (s32)texH);
    const f32 scaleU = image ? 1.0f / texW : slotScale;
    const f32 scaleV = image ? 1.0f / texH : slotScale;

    if (flags & FLAG_FIT_TO_TEXTURE)
    {
        // The original's quad: (x0, y0) .. (x0 + w - 0.001, y0 + h - 0.001), UVs 0 .. w - 0.001.
        const f32 x1 = pVerts[0].x + texW - 0.001f;
        const f32 y1 = pVerts[0].y + texH - 0.001f;
        const f32 u1 = texW - 0.001f;
        const f32 v1 = texH - 0.001f;
        pVerts[1].x = x1;
        pVerts[1].y = pVerts[0].y;
        pVerts[2].x = x1;
        pVerts[2].y = y1;
        pVerts[3].x = pVerts[0].x;
        pVerts[3].y = y1;
        pVerts[1].z = pVerts[2].z = pVerts[3].z = pVerts[0].z;
        pVerts[0].u = 0.0f;
        pVerts[0].v = 0.0f;
        pVerts[1].u = u1;
        pVerts[1].v = 0.0f;
        pVerts[2].u = u1;
        pVerts[2].v = v1;
        pVerts[3].u = 0.0f;
        pVerts[3].v = v1;
    }
    for (s32 i = 0; i < count; i++)
    {
        pVerts[i].w = pVerts[i].z;
        pVerts[i].spec = 0;
    }

    const u8 shade = (u8)baseColour;
    if (!(flags & FLAG_VERTEX_DIFFUSE))
    {
        const u32 diffuse = shade | (shade << 8) | (shade << 16) | 0xFF000000u;
        for (s32 i = 0; i < count; i++)
        {
            pVerts[i].diff = diffuse;
        }
    }
    const bool fullAmbient = gAmbient[0] == 255.0f && gAmbient[1] == 255.0f && gAmbient[2] == 255.0f;
    // Particles take the lights even at full ambient, where the smoke's own are the only ones (port_AddSmokeLight).
    const bool lit = (flags & FLAG_LIGHTING) && (!fullAmbient || ((flags & FLAG_TINTED) && gNumLights));
    const bool shadowLit = softShadow && !fullAmbient;
    const bool perPixel = (lit || shadowLit) && gRenderer->Options().mPerPixelLighting;
    // Ambient occlusion needs world positions: those of FLAG_LIGHTING draws, and the game's tiles and sprites at NOON.
    const bool occluded = gAoStrength > 0.0f && ((flags & FLAG_LIGHTING) || pVerts == gpGameVerts[0] || pVerts == gpGameVerts[1]) &&
                          !softShadow && !(flags & FLAG_INTERNAL_BLIT) && pVerts != gpScreenVerts;
    // SUN SHADOWS: the same draws, by their world positions, and the sprites' soft shadows, which merge with the shade.
    const bool sunlit = gSunShare > 0.0f && gpSunCells &&
                        (softShadow || ((flags & FLAG_LIGHTING) || pVerts == gpGameVerts[0] || pVerts == gpGameVerts[1])) &&
                        !(flags & FLAG_INTERNAL_BLIT) && pVerts != gpScreenVerts;
    // SUN ON CARS turns the normal maps to the world by these positions.
    const bool placed = gSunGlint > 0.0f && ((flags & FLAG_LIGHTING) || pVerts == gpGameVerts[1]) && !(flags & FLAG_INTERNAL_BLIT);
    // GROUND PHOTOS (P20): the map's tiles need their world positions with every effect off too.
    const bool ground = pVerts == gpGameVerts[0] && !gGroundStyle.empty();
    f32 aoShare[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    u32 unlit[4];
    const u32 numNear = lit || shadowLit ? NearLights(pVerts + 4, count) : 0;
    // The shader's list of them (RVertex::lights): indices + 1 in bytes, or ~0u for its light grid.
    u32 lightList[2] = {0, 0};
    if (perPixel)
    {
        for (u32 k = 0; k < numNear; k++)
        {
            const u32 index = gUploadedIndex[gNearLights[k]];
            if (k >= 8 || index >= 255)
            {
                lightList[0] = ~0u;
                lightList[1] = 0;
                break;
            }
            lightList[k >> 2] |= (index + 1) << (8 * (k & 3));
        }
    }
    if (lit)
    {
        for (s32 i = 0; i < count; i++)
        {
            unlit[i] = pVerts[i].diff;
            // The shader lights it from the unlit colour: the lit one goes unused, the occlusion share need only be over 0.
            if (perPixel)
            {
                continue;
            }
            if (flags & FLAG_TINTED)
            {
                const u32 light = LightVertex(pVerts[i + 4], shade, 0xFFFFFFu, numNear, occluded ? &aoShare[i] : NULL, true);
                u32 tinted = unlit[i] & 0xFF000000u;
                for (s32 k = 0; k < 24; k += 8)
                {
                    tinted |= (((unlit[i] >> k) & 0xFF) * ((light >> k) & 0xFF) / 255) << k;
                }
                pVerts[i].diff = tinted;
            }
            else
            {
                pVerts[i].diff = LightVertex(pVerts[i + 4], shade, pVerts[i].diff, numNear, occluded ? &aoShare[i] : NULL);
            }
        }
    }
    else if (shadowLit)
    {
        // A shadow takes away the ambient light and half of the lights', so it fades in a lit pool but not in
        // the dark (per pixel in the shader).
        for (s32 i = 0; i < count; i++)
        {
            unlit[i] = 0xFFFFFFFFu;
            if (!perPixel)
            {
                const u32 l = LightVertex(pVerts[i + 4], 255, 0xFFFFFFu, numNear);
                const f32 sum = (f32)(((l >> 16) & 0xFF) + ((l >> 8) & 0xFF) + (l & 0xFF));
                const f32 ratio = (gAmbient[0] + gAmbient[1] + gAmbient[2]) / (sum > 1.0f ? sum : 1.0f);
                const u32 a = (u32)((pVerts[i].diff >> 24) * (0.5f + 0.5f * (ratio < 1.0f ? ratio : 1.0f)));
                pVerts[i].diff = (pVerts[i].diff & 0xFFFFFFu) | (a << 24);
            }
        }
    }
    if (perPixel && gLightsDirty)
    {
        UploadLights();
    }

    // As the original: additive is ONE/ONE, the colour key and alpha flags both use alpha blending
    // with the (filtered) texture alpha times the vertex alpha. No alpha test.
    u32 state = 0;
    if (flags & FLAG_BLEND_ADD)
    {
        state |= RS_BLEND_ADD;
    }
    else if (flags & (FLAG_BLEND_ALPHA | FLAG_COLOUR_KEY))
    {
        state |= RS_BLEND_ALPHA;
    }
    if (!(flags & FLAG_NO_FILTER))
    {
        state |= RS_FILTER_LINEAR;
    }
    if (flags & FLAG_INTERNAL_BLIT)
    {
        state |= RS_PIXEL_EXACT;
    }
    if (softShadow)
    {
        state |= RS_SHADOW;
    }

    LogPrim(pVerts, count, state, pTexture, (flags & FLAG_INTERNAL_BLIT) != 0);

    RVertex rv[4];
    for (s32 i = 0; i < count; i++)
    {
        rv[i].x = pVerts[i].x;
        rv[i].y = pVerts[i].y;
        rv[i].rhw = pVerts[i].z;
        rv[i].rgba = ArgbToRgba(pVerts[i].diff);
        rv[i].u = pVerts[i].u * scaleU;
        rv[i].v = pVerts[i].v * scaleV;
        if (perPixel)
        {
            rv[i].unlit = ArgbToRgba(unlit[i]);
            rv[i].shade = shade / 255.0f;
            rv[i].lit = (flags & FLAG_TINTED) ? 2.0f : 1.0f;
        }
        else
        {
            rv[i].unlit = 0;
            rv[i].shade = 0.0f;
            rv[i].lit = 0.0f;
        }
        if (perPixel || occluded || sunlit || placed || ground)
        {
            rv[i].wx = pVerts[i + 4].x;
            rv[i].wy = pVerts[i + 4].y;
            rv[i].wz = pVerts[i + 4].z;
        }
        else
        {
            rv[i].wx = rv[i].wy = rv[i].wz = 0.0f;
        }
        rv[i].ao = occluded ? aoShare[i] : (sunlit ? 1.0f : 0.0f);
        rv[i].lights[0] = lightList[0];
        rv[i].lights[1] = lightList[1];
    }
    RVertex tris[6];
    s32 n = 3;
    tris[0] = rv[0];
    tris[1] = rv[1];
    tris[2] = rv[2];
    if (count == 4)
    {
        tris[3] = rv[0];
        tris[4] = rv[2];
        tris[5] = rv[3];
        n = 6;
    }
    if (gTraceScene && gSceneCount == gTraceScene)
    {
        fprintf(stderr, "  -> amb=%.1f lights=%u state=%x diff=%08x %08x %08x %08x\n", gAmbient[0], gNumLights, state, pVerts[0].diff,
                pVerts[1].diff, pVerts[2].diff, count > 3 ? pVerts[3].diff : 0);
    }
    gRenderer->DrawTriangles(tris, n, pTex, state);
    if (gHeatLevel > 0.0f)
    {
        gRenderer->AddHeat(tris, n, pTex, gHeatLevel);
    }
    gGlobals.mNumPolysDrawn += count - 2;
}

void DrawColouredQuad(f32 l, f32 t, f32 r, f32 b, u32 argb)
{
    if (!gRenderer)
    {
        return;
    }
    RVertex v[6];
    const f32 xs[6] = {l, r, r, l, r, l};
    const f32 ys[6] = {t, t, b, t, b, b};
    for (int i = 0; i < 6; i++)
    {
        v[i].x = xs[i];
        v[i].y = ys[i];
        v[i].rhw = 1.0f;
        v[i].rgba = ArgbToRgba(argb);
        v[i].u = v[i].v = 0.0f;
        v[i].wx = v[i].wy = v[i].wz = 0.0f;
        v[i].unlit = 0;
        v[i].shade = 0.0f;
        v[i].lit = 0.0f;
        v[i].ao = 0.0f;
        v[i].lights[0] = v[i].lights[1] = 0;
    }
    gRenderer->DrawTriangles(v, 6, 0, 0);
}
} // namespace

GBH_EXPORT void GTA2_CC ConvertColourBank(void*)
{
}

GBH_EXPORT s32 GTA2_CC DrawLine(s32, s32 a2, s32, s32 a4, s32)
{
    return abs(a4 - a2);
}

GBH_EXPORT void GTA2_CC SetShadeTableA(s32, s32, s32, s32, s32)
{
}

GBH_EXPORT s32* GTA2_CC MakeScreenTable(s32 value, s32 elementSize, u32 size)
{
    if (size > sizeof(gScreenTable) / sizeof(gScreenTable[0]))
    {
        size = sizeof(gScreenTable) / sizeof(gScreenTable[0]);
    }
    s32* p = gScreenTable;
    for (u32 i = 0; i < size; i++)
    {
        *p++ = value;
        value += elementSize;
    }
    return p;
}

GBH_EXPORT u32 GTA2_CC gbh_InitDLL(SVideo* pVideo)
{
    InitGlobals();
    InitSqrtTable();
#if defined(__i386__) || defined(_M_IX86)
    // As DMA's d3ddll: x87 single precision, rounding down, for the whole process (game code included).
    const char* pFpu = getenv("GTA2GL_KEEP_FPU");
    if (!pFpu || !atoi(pFpu))
    {
        unsigned short cw;
        __asm__ __volatile__("fnstcw %0" : "=m"(cw));
        cw = (unsigned short)((cw & ~0x0F00) | 0x0400);
        __asm__ __volatile__("fldcw %0" : : "m"(cw));
    }
#endif
    const char* pTrace = getenv("GTA2GL_TRACE");
    gTraceScene = pTrace ? (u32)atoi(pTrace) : 0;
    GLVideoHeader* pHeader = (GLVideoHeader*)pVideo;
    if (!pHeader || pHeader->mMagic != kGLVideoMagic)
    {
        gRenderer = 0;
        return 0;
    }
    gRenderer = pHeader->mRenderer;
    gFlipCounter = pHeader->mFlipCounter;
    gAoResend = gpAoCells != NULL;
    gSunResend = gpSunCells != NULL;
    gDayEnvAttempted = false;
    gSkiesAttempted = false;
    gWallsResend = !gWalls.empty();
    gCmd.Init("gl");
    return 1;
}

// The renderer was made again on a new context: the occlusion grid it had goes to it again.
void port_GbhContextRestored()
{
    gAoResend = gpAoCells != NULL;
    gSunResend = gpSunCells != NULL;
    gDayEnvAttempted = false;
    gSkiesAttempted = false;
    gWallsResend = !gWalls.empty();
}

GBH_EXPORT void GTA2_CC gbh_CloseDLL()
{
}

GBH_EXPORT s32 GTA2_CC gbh_Init(s32)
{
    return 0;
}

GBH_EXPORT void GTA2_CC gbh_CloseScreen(SVideo*)
{
}

GBH_EXPORT void GTA2_CC gbh_BeginLevel()
{
}

GBH_EXPORT void GTA2_CC gbh_EndLevel()
{
}

GBH_EXPORT void GTA2_CC gbh_SetBeginSceneCB(void*)
{
}

GBH_EXPORT void GTA2_CC gbh_BeginScene()
{
    gGlobals.mNumPolysDrawn = 0;
    gSceneCount++;
    SyncOptions();
    for (size_t i = 0; i < gPreload.size(); i++)
    {
        Resolve(gPreload[i], kAlpha);
    }
    gPreload.clear();
#if defined(__i386__)
    if (gTraceScene && gSceneCount == gTraceScene)
    {
        unsigned short cw;
        __asm__ __volatile__("fnstcw %0" : "=m"(cw));
        fprintf(stderr, "scene %u fpu cw %04x\n", gSceneCount, cw);
    }
#endif
    if (gRenderer)
    {
        if (gAoResend)
        {
            gAoResend = false;
            gRenderer->SetOcclusion(gpAoCells, gAoSize[0], gAoSize[1], gAoSize[2], gAoStrength);
        }
        if (gSunResend)
        {
            gSunResend = false;
            gRenderer->SetSunVolume(gpSunCells, gSunSize[0], gSunSize[1], gSunSize[2]);
        }
        if (gWallsResend)
        {
            gWallsResend = false;
            gRenderer->SetWalls(&gWalls[0], gWallSize[0], gWallSize[1]);
        }
        gRenderer->BeginScene();
    }
}

void (*gPortSceneOverlay)();

GBH_EXPORT void GTA2_CC gbh_EndScene()
{
    if (gRenderer)
    {
        if (gPortSceneOverlay)
        {
            gPortSceneOverlay(); // the touch controls, over the frontend's frames and the game's
        }
        gRenderer->EndScene();
        gGlobals.mNumBatchFlushes = gRenderer->GetDrawCallCount();
    }
}

GBH_EXPORT u32* GTA2_CC gbh_GetGlobals()
{
    return (u32*)&gGlobals;
}

GBH_EXPORT s32 GTA2_CC gbh_GetUsedCache(s32)
{
    return 0;
}

GBH_EXPORT s32 GTA2_CC gbh_SetColourDepth()
{
    return 1;
}

GBH_EXPORT s32 GTA2_CC gbh_SetCamera(f32 minX, f32 minY, f32 maxX, f32 maxY)
{
    gLightArea[0] = minX, gLightArea[1] = minY, gLightArea[2] = maxX + 1.0f, gLightArea[3] = maxY + 1.0f;
    gLightAreaSet = true;
    return 0;
}

GBH_EXPORT void GTA2_CC gbh_SetWindow(f32 left, f32 top, f32 right, f32 bottom)
{
    gWindow[0] = left;
    gWindow[1] = top;
    gWindow[2] = right;
    gWindow[3] = bottom;
}

GBH_EXPORT u32 GTA2_CC gbh_ConvertColour(u8 r, u8 g, u8 b)
{
    return ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3);
}

GBH_EXPORT u32 GTA2_CC gbh_Convert16BitGraphic(s32, u32, u16*, s32)
{
    return 0;
}

GBH_EXPORT u32 GTA2_CC gbh_RegisterPalette(s32 palId, u32* pData)
{
    if (palId < 0 || palId >= 16384 || !pData)
    {
        return 0;
    }
    // Entries are stored in columns: entry i of a palette is 64 dwords after entry i - 1.
    u32* p = pData;
    for (s32 i = 0; i < 256; i++, p += 64)
    {
        if (i == 0)
        {
            *p = 0;
        }
        else if (*p == 0)
        {
            *p = 0x10000;
        }
    }
    PalEntry* pPal = gPals[palId];
    if (!pPal)
    {
        pPal = new PalEntry();
        gPals[palId] = pPal;
    }
    p = pData;
    for (s32 i = 0; i < 256; i++, p += 64)
    {
        pPal->mRaw[i] = *p & 0xFFFFFF;
        pPal->m565[i] = To565(*p);
        pPal->m565[i + 256] = pPal->m565[i];
    }
    ConvertPalette(pPal);
    return palId;
}

GBH_EXPORT void GTA2_CC gbh_FreePalette(s32 palId)
{
    if (palId >= 0 && palId < 16384)
    {
        delete gPals[palId];
        gPals[palId] = 0;
    }
}

GBH_EXPORT STexture* GTA2_CC gbh_LockTexture(STexture* pTexture)
{
    pTexture->field_8_locked_pixels_ptr = pTexture->field_14_original_pixel_data_ptr;
    pTexture->field_13_flags |= 1;
    pTexture->field_6_pal_size = 256;
    return pTexture;
}

GBH_EXPORT STexture* GTA2_CC gbh_UnlockTexture(STexture* pTexture)
{
    pTexture->field_6_pal_size = 0;
    pTexture->field_8_locked_pixels_ptr = 0;
    pTexture->field_13_flags &= 0xFE;
    TexData* pData = Data(pTexture);
    if (pData)
    {
        pData->mDirty[kOpaque] = pData->mDirty[kAlpha] = true;
    }
    return pTexture;
}

GBH_EXPORT void GTA2_CC gbh_AssignPalette(STexture* pTexture, s32 palId)
{
    const bool needUnlock = !(pTexture->field_13_flags & 1);
    if (needUnlock)
    {
        gbh_LockTexture(pTexture);
    }
    PalEntry* pPal = (palId >= 0 && palId < 16384) ? gPals[palId] : 0;
    pTexture->field_18_pPaltData = pPal ? pPal->m565 : 0;
    pTexture->field_12_bPalIsValid = pPal ? 1 : 0;
    if (TexData* pData = Data(pTexture))
    {
        pData->mPalId = palId;
    }
    if (needUnlock)
    {
        gbh_UnlockTexture(pTexture);
    }
}

GBH_EXPORT STexture* GTA2_CC gbh_RegisterTexture(s32 width, s32 height, u8* pData, s32 palId, char)
{
    STexture* pTexture = NewTexture(width, height, pData);
    if (pTexture)
    {
        PalEntry* pPal = (palId >= 0 && palId < 16384) ? gPals[palId] : 0;
        pTexture->field_18_pPaltData = pPal ? pPal->m565 : 0;
        pTexture->field_12_bPalIsValid = pPal ? 1 : 0;
        if (TexData* pData = Data(pTexture))
        {
            pData->mPalId = palId;
        }
    }
    return pTexture;
}

GBH_EXPORT void GTA2_CC gbh_FreeTexture(STexture* pTexture)
{
    if (!pTexture)
    {
        return;
    }
    gPreload.erase(std::remove(gPreload.begin(), gPreload.end(), pTexture), gPreload.end());
    TexData* pData = Data(pTexture);
    if (pData)
    {
        for (int v = 0; v < 2; v++)
        {
            if (gRenderer && pData->mTex[v])
            {
                gRenderer->FreeTexture(pData->mTex[v]);
            }
            for (s32 s = 0; s < kMaxSubFrames - 1; s++)
            {
                if (gRenderer && pData->mSubTex[v][s])
                {
                    gRenderer->FreeTexture(pData->mSubTex[v][s]);
                }
            }
        }
        delete pData;
    }
    for (auto it = gAltData.begin(); it != gAltData.end();)
    {
        if (it->first.first != pTexture->field_0_id)
        {
            ++it;
            continue;
        }
        if (TexData* pAlt = it->second)
        {
            for (int v = 0; v < 2; v++)
            {
                if (gRenderer && pAlt->mTex[v])
                {
                    gRenderer->FreeTexture(pAlt->mTex[v]);
                }
                for (s32 s = 0; s < kMaxSubFrames - 1; s++)
                {
                    if (gRenderer && pAlt->mSubTex[v][s])
                    {
                        gRenderer->FreeTexture(pAlt->mSubTex[v][s]);
                    }
                }
            }
            delete pAlt;
        }
        it = gAltData.erase(it);
    }
    free(pTexture);
}

GBH_EXPORT void GTA2_CC gbh_ResetLights()
{
    gNumLights = 0;
    gLightsDirty = true;
    gLightsVersion++;
}

GBH_EXPORT s32 GTA2_CC gbh_AddLight(SLight* pLight)
{
    gLightAdded = gNumLights < 256;
    if (!gLightAdded)
    {
        return 0;
    }
    const u32 idx = gNumLights++;
    gLightsDirty = true;
    gLightsVersion++;
    LightInternal& l = gLights[idx];
    const f32 k = 1.0f / 255.0f;
    l.mFlags = pLight->field_0;
    l.mBrightness = (pLight->field_0 & 0xFF) * k * gLightScale;
    l.mX = pLight->field_4_x;
    l.mY = pLight->field_8_y;
    l.mZ = pLight->field_C_z;
    l.mR = ((pLight->field_10_colour >> 16) & 0xFF) * k;
    l.mG = ((pLight->field_10_colour >> 8) & 0xFF) * k;
    l.mB = (pLight->field_10_colour & 0xFF) * k;
    l.mRadius = ((pLight->field_0 >> 8) & 0xFF) * k * 8.0f;
    l.mRadiusSquared = l.mRadius * l.mRadius;
    l.mInvRadius = l.mRadius > 0.0f ? 1.0f / l.mRadius : 0.0f;
    l.mDx = l.mDy = l.mWidth = l.mBeam = 0.0f;
    l.mCeiling = (gLampHemisphere && (pLight->field_0 & kMapLightBit)) ? (l.mZ + 0.1f) : 1e6f;
    // The game submits the lights of 8 to 12 blocks around the walk; a sprite may stick out of it by a block or two.
    const f32 kMargin = 2.0f;
    const f32 dx = l.mX < gLightArea[0] ? gLightArea[0] - l.mX : (l.mX > gLightArea[2] ? l.mX - gLightArea[2] : 0.0f);
    const f32 dy = l.mY < gLightArea[1] ? gLightArea[1] - l.mY : (l.mY > gLightArea[3] ? l.mY - gLightArea[3] : 0.0f);
    const f32 reach = l.mRadius + kMargin;
    if (gLightAreaSet && dx * dx + dy * dy > reach * reach)
    {
        gNumLights--;
        gLightAdded = false;
        return 0;
    }
    return idx * 0x2C;
}

// The port's lamps, near the ground: the last light added lights little more than half a block above it (not
// a bridge over a car), and becomes a beam along (dx, dy) when width > 0, its range the light's radius.
void port_LampLight(f32 dx, f32 dy, f32 width)
{
    if (gLightAdded)
    {
        LightInternal& l = gLights[gNumLights - 1];
        l.mCeiling = l.mZ + 0.5f;
        if (width > 0.0f)
        {
            l.mDx = dx, l.mDy = dy, l.mWidth = width, l.mBeam = 1.0f;
        }
    }
}

void port_SetLastLightCeiling(f32 ceiling)
{
    if (gLightAdded)
    {
        gLights[gNumLights - 1].mCeiling = ceiling;
    }
}

u32 port_NumLights()
{
    return gNumLights;
}

const char* port_GetStyleName(const void* pSty)
{
    auto it = gStyNames.find(pSty);
    return it != gStyNames.end() ? it->second.c_str() : "";
}

void port_SetLampHemisphere(bool enabled)
{
    gLampHemisphere = enabled;
    gLightsDirty = true;
}

void port_SetHiresTextures(bool enabled)
{
    if (gHiresTextures != enabled)
    {
        gHiresTextures = enabled;
        gHiresMissing.clear();
        gHiresPresent.clear();
        for (auto& kv : gHiresBanks)
        {
            std::fill(kv.second.mSubFrameCounts.begin(), kv.second.mSubFrameCounts.end(), 0xFF);
        }
        gTextureEpoch++;
    }
}

void port_SetHiresGroundSet(bool previous)
{
    if (gPreviousGround != previous)
    {
        gPreviousGround = previous;
        DropGround();
        gTextureEpoch++;
    }
}

void port_SetPedInbetweens(bool enabled)
{
    if (gPedInbetweens != enabled)
    {
        gPedInbetweens = enabled;
        gHiresMissing.clear();
        gHiresPresent.clear();
        for (auto& kv : gHiresBanks)
        {
            std::fill(kv.second.mSubFrameCounts.begin(), kv.second.mSubFrameCounts.end(), 0xFF);
        }
        gTextureEpoch++;
    }
}

// WET BLOOD (port/src/wet_blood.cpp): the draws that follow are blood at that wetness, 0..1 (below 0 for none),
// and that dry, 0..1 (below 0 for a matte draw that is no blood).
void port_SetWetScale(f32 wetness, f32 dryness)
{
    if (gRenderer)
    {
        gRenderer->SetWet(wetness, dryness);
    }
}

void port_SetDrawSubFrame(s32 subIdx)
{
    gDrawSubFrame = (subIdx > 0 && subIdx < kMaxSubFrames) ? subIdx : 0;
}

void port_SetDrawAlt(s32 weaponPlusOne, s32 idleImage, s32 idleShift)
{
    gDrawWeapon = weaponPlusOne > 0 ? weaponPlusOne : 0;
    gDrawIdleImage = idleImage >= 0 ? idleImage : -1;
    gDrawIdleShift = idleShift;
}

// The frames of a ped's slow standing series, sprite_NNNN_i0.png, _i1.png, ... (or its occasional fidget, _j0.png,
// ...) named after the sprite of its first standing frame; 0 when there is none.
s32 port_GetHiresIdleCount(u16 trueSpriteIdx, bool bFidget)
{
    static std::map<u32, s32> sCounts;
    if (!gHiresTextures || !gGameStyleCache)
    {
        return 0;
    }
    auto it = gHiresBanks.find(gGameStyleCache);
    if (it == gHiresBanks.end() || it->second.mStyle.empty())
    {
        return 0;
    }
    const u32 key = (((u32)(uintptr_t)gGameStyleCache << 12) ^ trueSpriteIdx) * 2u + (bFidget ? 1u : 0u);
    auto found = sCounts.find(key);
    if (found != sCounts.end())
    {
        return found->second;
    }
    s32 count = 0;
    for (; count < 256; count++)
    {
        char path[256];
        snprintf(path, sizeof(path), "data/hires/%s/sprite_%04u_%c%d.png", it->second.mStyle.c_str(), (unsigned)trueSpriteIdx, bFidget ? 'j' : 'i', count);
        if (!HiresFileExists(path))
        {
            break;
        }
    }
    sCounts[key] = count;
    return count;
}

// The pictures of a ped taking out a weapon, sprite_NNNN_w<type>_d0.png, _d1.png, ... named after the sprite of its
// first standing frame; 0 when there are none.
s32 port_GetHiresDrawCount(u16 trueSpriteIdx, s32 weaponPlusOne)
{
    static std::map<u32, s32> sCounts;
    if (!gHiresTextures || !gGameStyleCache || weaponPlusOne <= 0)
    {
        return 0;
    }
    auto it = gHiresBanks.find(gGameStyleCache);
    if (it == gHiresBanks.end() || it->second.mStyle.empty())
    {
        return 0;
    }
    const u32 key = (((u32)(uintptr_t)gGameStyleCache << 12) ^ trueSpriteIdx) * 16u + (u32)weaponPlusOne;
    auto found = sCounts.find(key);
    if (found != sCounts.end())
    {
        return found->second;
    }
    s32 count = 0;
    for (; count < 100; count++)
    {
        char path[256];
        snprintf(path, sizeof(path), "data/hires/%s/sprite_%04u_w%d_d%d.png", it->second.mStyle.c_str(), (unsigned)trueSpriteIdx, weaponPlusOne - 1, count);
        if (!HiresFileExists(path))
        {
            break;
        }
    }
    sCounts[key] = count;
    return count;
}

// How many sub-frames a ped's weapon set of a sprite has (sprite_NNNN_w<type>_s1.png ...); 0 when it has no such set.
s32 port_GetHiresWeaponSubFrameCount(u16 trueSpriteIdx, s32 weaponPlusOne)
{
    static std::map<u32, s32> sCounts;
    if (!gHiresTextures || !gGameStyleCache || weaponPlusOne <= 0)
    {
        return 0;
    }
    auto it = gHiresBanks.find(gGameStyleCache);
    if (it == gHiresBanks.end() || it->second.mStyle.empty())
    {
        return 0;
    }
    const u32 key = (((u32)(uintptr_t)gGameStyleCache << 12) ^ trueSpriteIdx) * 16u + (u32)weaponPlusOne;
    auto found = sCounts.find(key);
    if (found != sCounts.end())
    {
        return found->second;
    }
    char path[256];
    snprintf(path, sizeof(path), "data/hires/%s/sprite_%04u_w%d.png", it->second.mStyle.c_str(), (unsigned)trueSpriteIdx, weaponPlusOne - 1);
    s32 count = 0;
    if (HiresFileExists(path))
    {
        count = 1;
        for (s32 k = 1; k < kMaxSubFrames; k++)
        {
            snprintf(path, sizeof(path), "data/hires/%s/sprite_%04u_w%d_s%d.png", it->second.mStyle.c_str(), (unsigned)trueSpriteIdx, weaponPlusOne - 1, k);
            if (!HiresFileExists(path))
            {
                break;
            }
            count++;
        }
    }
    sCounts[key] = count;
    return count;
}

bool port_HasHiresSprite(u16 trueSpriteIdx)
{
    if (!gHiresTextures || !gGameStyleCache)
    {
        return false;
    }
    auto it = gHiresBanks.find(gGameStyleCache);
    if (it == gHiresBanks.end() || it->second.mStyle.empty())
    {
        return false;
    }
    char path[256];
    snprintf(path, sizeof(path), "data/hires/%s/sprite_%04u.png", it->second.mStyle.c_str(), (unsigned)trueSpriteIdx);
    return HiresFileExists(path);
}

s32 port_GetHiresSubFrameCount(u16 trueSpriteIdx)
{
    if (!gHiresTextures || !gPedInbetweens || !gGameStyleCache)
    {
        return 1;
    }
    auto it = gHiresBanks.find(gGameStyleCache);
    if (it == gHiresBanks.end() || trueSpriteIdx >= it->second.mSubFrameCounts.size() || it->second.mStyle.empty())
    {
        return 1;
    }
    HiresStyleBank& bank = it->second;
    if (bank.mSubFrameCounts[trueSpriteIdx] != 0xFF)
    {
        return static_cast<s32>(bank.mSubFrameCounts[trueSpriteIdx]);
    }
    s32 count = 1;
    for (s32 k = 1; k < kMaxSubFrames; k++)
    {
        char subPath[256];
        snprintf(subPath, sizeof(subPath), "data/hires/%s/sprite_%04u_s%d.png", bank.mStyle.c_str(), (unsigned)trueSpriteIdx, k);
        if (!HiresFileExists(subPath))
        {
            break;
        }
        count++;
    }
    bank.mSubFrameCounts[trueSpriteIdx] = static_cast<u8>(count);
    return count;
}

void port_SetStyleName(const void* pSty, const char* pStyFileName)
{
    std::string stem;
    if (pStyFileName)
    {
        const char* pSlash = strrchr(pStyFileName, '\\');
        const char* pFwd = strrchr(pStyFileName, '/');
        const char* pBase = pSlash > pFwd ? pSlash + 1 : (pFwd ? pFwd + 1 : pStyFileName);
        for (const char* p = pBase; *p && *p != '.'; p++)
        {
            stem.push_back((char)tolower((unsigned char)*p));
        }
    }
    gStyNames[pSty] = stem;
    gHiresFontAtlases.erase(stem);
    gHiresMissing.clear();
    gHiresPresent.clear();
    gTextureEpoch++;
}

void port_BeginStyleLayout(const void* pCache, const void* pSty, const u8* pTiles, u16 spriteCount, STexture* const* pCarDamageTextures, u32 carDamageCount)
{
    HiresStyleBank& bank = gHiresBanks[pCache];
    auto stIt = gStyNames.find(pSty);
    bank.mStyle = stIt != gStyNames.end() ? stIt->second : std::string();
    bank.mTilesBase = pTiles;
    bank.mSprites.clear();
    bank.mSprites.resize(spriteCount);
    bank.mSubFrameCounts.assign(spriteCount, 0xFF);
    bank.mSpriteByPtr.clear();
    bank.mCarMaskIdx.clear();
    bank.mCarMasks.assign(carDamageCount, CarMaskState());
    for (u32 i = 0; i < carDamageCount; i++)
    {
        if (pCarDamageTextures && pCarDamageTextures[i])
        {
            bank.mCarMaskIdx[pCarDamageTextures[i]] = (u16)i;
        }
    }
    if (carDamageCount > 0 && pCarDamageTextures && pCarDamageTextures[0])
    {
        gGameStyleCache = pCache;
    }
    gHiresMissing.clear();
    gHiresPresent.clear();
}

void port_AddStyleSprite(const void* pCache, u16 spriteIdx, const u8* pData, u8 width, u8 height, u16 basePhysPal)
{
    auto it = gHiresBanks.find(pCache);
    if (it == gHiresBanks.end() || spriteIdx >= it->second.mSprites.size() || !pData)
    {
        return;
    }
    HiresSpriteMeta& meta = it->second.mSprites[spriteIdx];
    meta.mData = pData;
    meta.mIdx = spriteIdx;
    meta.mW = width;
    meta.mH = height;
    meta.mBasePal = basePhysPal;
    it->second.mSpriteByPtr[pData] = spriteIdx;
}

void port_EndStyleLayout(const void*)
{
    gTextureEpoch++;
}

void port_ClearStyleLayout(const void* pCache)
{
    gHiresBanks.erase(pCache);
    if (gGameStyleCache == pCache)
    {
        gGameStyleCache = 0;
    }
    gHiresMissing.clear();
    gHiresPresent.clear();
}

bool port_HiresTexturesEnabled()
{
    return gHiresTextures;
}

bool port_LoadHiresSpriteRgba(const void* pSty, u16 spriteIdx, std::vector<u32>* pOut, s32* pW, s32* pH)
{
    if (!port_HiresTexturesEnabled() || !pSty || !pOut || !pW || !pH)
    {
        return false;
    }
    auto it = gStyNames.find(pSty);
    if (it == gStyNames.end() || it->second.empty())
    {
        return false;
    }
    char path[256];
    snprintf(path, sizeof(path), "data/hires/%s/sprite_%04u.png", it->second.c_str(), (unsigned)spriteIdx);
    return LoadPngRgba(path, pOut, pW, pH);
}

bool port_HasHiresDoor(u16 sprite_idx, u8 delta_bit)
{
    if (!gHiresTextures || !gGameStyleCache)
    {
        return false;
    }
    const u8 rawBit = delta_bit >= 22 ? static_cast<u8>(delta_bit - 17) : delta_bit;
    if (rawBit < 5 || rawBit > 20)
    {
        return false;
    }
    auto bIt = gHiresBanks.find(gGameStyleCache);
    if (bIt == gHiresBanks.end() || bIt->second.mStyle.empty())
    {
        return false;
    }
    char path[256];
    snprintf(path, sizeof(path), "data/hires/%s/sprite_%04u_d%u.png", bIt->second.mStyle.c_str(), (unsigned)sprite_idx, (unsigned)rawBit);
    return HiresFileExists(path);
}

bool port_NeedsCarMaskOverlay(u16 mask_idx, u16 sprite_idx, u32 delta_mask, bool clear_mask)
{
    if (!gHiresTextures || !gGameStyleCache)
    {
        return false;
    }
    auto bIt = gHiresBanks.find(gGameStyleCache);
    if (bIt == gHiresBanks.end() || mask_idx >= bIt->second.mCarMasks.size())
    {
        return false;
    }
    const CarMaskState& s = bIt->second.mCarMasks[mask_idx];
    return !s.mValid || s.mSpriteIdx != sprite_idx || s.mDeltaMask != delta_mask || s.mClearMask != clear_mask;
}

void port_SetCarMaskOverlay(u16 mask_idx, const u8* pOverlay256, u16 w, u16 h)
{
    if (!gHiresTextures || !gGameStyleCache || !pOverlay256 || w == 0 || h == 0)
    {
        return;
    }
    auto bIt = gHiresBanks.find(gGameStyleCache);
    if (bIt == gHiresBanks.end() || mask_idx >= bIt->second.mCarMasks.size())
    {
        return;
    }
    CarMaskState& s = bIt->second.mCarMasks[mask_idx];
    s.mOverlayW = w;
    s.mOverlayH = h;
    s.mOverlay.resize((size_t)w * h);
    for (u16 y = 0; y < h; y++)
    {
        memcpy(&s.mOverlay[(size_t)y * w], pOverlay256 + (size_t)y * 256u, w);
    }
}

void port_SetCarMaskInfo(u16 mask_idx, u16 sprite_idx, u32 delta_mask, bool clear_mask)
{
    if (!gHiresTextures || !gGameStyleCache)
    {
        return;
    }
    auto bIt = gHiresBanks.find(gGameStyleCache);
    if (bIt == gHiresBanks.end() || mask_idx >= bIt->second.mCarMasks.size())
    {
        return;
    }
    HiresStyleBank& bank = bIt->second;
    CarMaskState& s = bank.mCarMasks[mask_idx];
    if (!s.mValid || s.mSpriteIdx != sprite_idx || s.mDeltaMask != delta_mask || s.mClearMask != clear_mask)
    {
        s.mSpriteIdx = sprite_idx;
        s.mDeltaMask = delta_mask;
        s.mClearMask = clear_mask;
        s.mValid = true;
        if ((delta_mask & ~0x1Fu) == 0)
        {
            s.mOverlay.clear();
            s.mOverlayW = 0;
            s.mOverlayH = 0;
        }
        for (auto it = bank.mCarMaskIdx.begin(); it != bank.mCarMaskIdx.end(); ++it)
        {
            if (it->second == mask_idx)
            {
                if (TexData* pData = Data(const_cast<STexture*>(it->first)))
                {
                    pData->mDirty[kOpaque] = pData->mDirty[kAlpha] = true;
                }
                break;
            }
        }
    }
}

GBH_EXPORT void GTA2_CC gbh_SetAmbient(f32 ambient)
{
    gAmbient[0] = gAmbient[1] = gAmbient[2] = ambient * 255.0f;
    gLightsDirty = true;
}

// The map's solid blocks (port/src/ambient_occlusion.cpp), width x height x depth bytes, x fastest, 255 solid;
// strength is how much of the ambient light the most occluded surfaces lose. NULL blocks only set the strength.
void port_SetOcclusion(const u8* pCells, s32 width, s32 height, s32 depth, f32 strength)
{
    gAoStrength = strength;
    if (pCells)
    {
        gpAoCells = pCells;
        gAoSize[0] = width, gAoSize[1] = height, gAoSize[2] = depth;
    }
    if (gRenderer)
    {
        gRenderer->SetOcclusion(pCells, width, height, depth, strength);
    }
}

// SUN SHADOWS (port/src/ambient_occlusion.cpp): the map's blocks as port_SetOcclusion takes them; NULL drops them.
void port_SetSunVolume(const u8* pCells, s32 width, s32 height, s32 depth)
{
    gpSunCells = pCells;
    gSunSize[0] = width, gSunSize[1] = height, gSunSize[2] = depth;
    if (gRenderer)
    {
        gRenderer->SetSunVolume(pCells, width, height, depth);
    }
}

// SUN SHADOWS (port/src/day_night.cpp), once a frame while on: the unit vector toward the sun in map space, its share
// of the day's light (0 off) and the ambient light's factor in full shade; with SUN ON CARS, the daylight as glint.
void port_SetSky(s32 from, s32 to, f32 blend, f32 sunTurn)
{
    if (gRenderer)
    {
        gRenderer->SetSky(from, to, blend, sunTurn);
    }
}

// REFLECTIONS set to FULL (port/src/reflections.cpp): layers of size x size RGBA; NULL drops them.
void port_SetWalls(const u8* pRgba, s32 size, s32 layers)
{
    gWalls.clear();
    if (pRgba)
    {
        gWalls.assign(pRgba, pRgba + static_cast<size_t>(size) * size * layers * 4);
    }
    gWallSize[0] = size, gWallSize[1] = layers;
    if (gRenderer)
    {
        gRenderer->SetWalls(pRgba, size, layers);
    }
}

// The loaded map (port/src/ambient_occlusion.cpp): FNV-1a over its topmost lids' tiles, row by row.
void port_SetGroundMapHash(u32 hash)
{
    if (hash != gGroundMapHash)
    {
        gGroundMapHash = hash;
        gGroundMapDirty = true;
        if (!gGroundStyle.empty() && gRenderer)
        {
            const std::string style = gGroundStyle;
            EnsureGround(style);
        }
    }
}

void port_SetSun(const f32* pDir, f32 share, const f32* pShade, f32 glint)
{
    gSunShare = share;
    gSunGlint = glint;
    if (gRenderer)
    {
        gRenderer->SetSun(pDir, share, pShade, glint);
    }
}

// The game's tile and sprite vertex arrays, for ambient occlusion without LIGHTING's flag, and its HUD quad, without
// world positions.
void port_SetGameVerts(const void* pTileVerts, const void* pSpriteVerts, const void* pScreenVerts)
{
    gpGameVerts[0] = pTileVerts;
    gpGameVerts[1] = pSpriteVerts;
    gpScreenVerts = pScreenVerts;
}

// The level's ambient light in colour, and the scale of the lights added after it.
void port_SetAmbient(f32 r, f32 g, f32 b, f32 lights)
{
    gAmbient[0] = r * 255.0f;
    gAmbient[1] = g * 255.0f;
    gAmbient[2] = b * 255.0f;
    gLightScale = lights;
    gLightsDirty = true;
}

// The heat of the sprite about to be drawn (port/src/heat_haze.cpp): above 0, flames that go into the heat mask.
void port_HeatLevel(f32 level)
{
    gHeatLevel = level;
}

// Whether lit draws take their light per pixel (FIRE SMOKE trims its particles' quads only then).
bool port_PerPixelLighting()
{
    return gRenderer && gRenderer->Options().mPerPixelLighting;
}

// FIRE SMOKE's lights (port/src/lights.cpp's SmokeLights), for the particles only: kept at their brightness
// whatever the DAY-NIGHT CYCLE's fade of the lights, and with a ceiling no world surface is under.
void port_AddSmokeLight(SLight* pLight)
{
    gbh_AddLight(pLight);
    if (gLightAdded)
    {
        LightInternal& l = gLights[gNumLights - 1];
        l.mBrightness = (pLight->field_0 & 0xFF) / 255.0f;
        l.mCeiling = kSmokeOnly;
    }
}

// The last frame's smoke lights out of the list (the game resets its own only when it has LIGHTING).
void port_ClearSmokeLights()
{
    u32 kept = 0;
    for (u32 i = 0; i < gNumLights; i++)
    {
        if (gLights[i].mCeiling != kSmokeOnly)
        {
            gLights[kept++] = gLights[i];
        }
    }
    gLightsDirty = gLightsDirty || kept != gNumLights;
    gLightsVersion += kept != gNumLights;
    gNumLights = kept;
}

// HEAT HAZE (port/src/heat_haze.cpp) over the flames drawn so far.
void port_Haze(f32 texel, f32 worldX, f32 worldY, f32 time, f32 amplitude, f32 ripple, f32 speed, f32 rise)
{
    if (gRenderer)
    {
        const RHazeParams params = {texel, worldX, worldY, time, amplitude, ripple, speed, rise};
        gRenderer->DrawHaze(params);
    }
}

// The HUD's groups (port/src/hud_screen.hpp), for a renderer with a screen of its own for the HUD.
bool port_SetHudGroup(s32 group)
{
    return gRenderer && gRenderer->SetHudGroup(group);
}

bool port_HudScreenDue()
{
    return !gRenderer || gRenderer->HudScreenDue();
}

bool port_KeepHudGroup(u32 key)
{
    return gRenderer && gRenderer->KeepHudGroup(key);
}

s32 port_HudScreenWidth()
{
    return gRenderer ? gRenderer->HudScreenWidth() : 0;
}

bool port_HudScreenPlace(s32 group, f32* pRect)
{
    return gRenderer && gRenderer->HudScreenPlace(group, pRect);
}

bool port_HudScreenPointer(f32* pX, f32* pY)
{
    return gRenderer && gRenderer->HudScreenPointer(pX, pY);
}

// TWIN STICK's reticle (port/src/twin_stick.cpp): an aged bronze ring round a red lamp, shaded as the HUD's sprites
// (lit from the top left), size pixels wide at (x, y).
void port_DrawReticle(f32 x, f32 y, f32 size, f32 alpha)
{
    static RTexture* spTex;
    static IRenderer* spOwner;
    if (!gRenderer)
    {
        return;
    }
    const s32 n = 32;
    if (spOwner != gRenderer)
    {
        u32 pixels[n * n];
        const f32 lx = -0.55f, ly = -0.55f, lz = 0.63f; // the light
        for (s32 i = 0; i < n * n; i++)
        {
            const f32 dx = i % n + 0.5f - n / 2, dy = i / n + 0.5f - n / 2;
            const f32 r = sqrtf(dx * dx + dy * dy) + 1e-4f;
            const bool lamp = r < 6.0f;
            // Half round profiles: the lamp's radius 2.2, the ring's 1.4 about radius 11; t the normal's tilt.
            const f32 t = lamp ? r / 2.2f : (r - 11.0f) / 1.4f;
            const f32 a = 0.85f * fminf(fmaxf((lamp ? 2.2f - r : 1.4f - fabsf(r - 11.0f)) + 0.5f, 0.0f), 1.0f);
            const f32 tc = fminf(fabsf(t), 1.0f) * (t < 0 ? -1.0f : 1.0f);
            const f32 nx = dx / r * tc, ny = dy / r * tc, nz = sqrtf(1.0f - tc * tc);
            const f32 diffuse = fmaxf(nx * lx + ny * ly + nz * lz, 0.0f);
            const f32 spec = powf(fmaxf((nx * lx + ny * ly + nz * (lz + 1.0f)) / sqrtf(lx * lx + ly * ly + (lz + 1) * (lz + 1)), 0.0f), 24.0f);
            const f32 base[3] = {lamp ? 230.0f : 105.0f, lamp ? 40.0f : 78.0f, lamp ? 25.0f : 45.0f};
            u32 c = static_cast<u32>(a * 255.0f) << 24;
            for (s32 k = 0; k < 3; k++)
            {
                c |= static_cast<u32>(fminf(base[k] * (0.25f + 0.85f * diffuse) + 200.0f * spec, 255.0f)) << (8 * k);
            }
            pixels[i] = c;
        }
        spTex = gRenderer->CreateTexture();
        gRenderer->UploadTexture(spTex, n, n, pixels, RMIP_ALPHA);
        spOwner = gRenderer;
    }
    const u32 rgba = 0xFFFFFFu | (static_cast<u32>(fminf(fmaxf(alpha, 0.0f), 1.0f) * 255.0f) << 24);
    const f32 h = size / 2;
    const f32 corners[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
    RVertex v[4] = {};
    for (s32 i = 0; i < 4; i++)
    {
        v[i].x = x + h * corners[i][0];
        v[i].y = y + h * corners[i][1];
        v[i].rhw = 1.0f;
        v[i].rgba = rgba;
        v[i].u = corners[i][0] > 0 ? 1.0f : 0.0f;
        v[i].v = corners[i][1] > 0 ? 1.0f : 0.0f;
    }
    const RVertex tris[6] = {v[0], v[1], v[2], v[0], v[2], v[3]};
    gRenderer->DrawTriangles(tris, 6, spTex, RS_BLEND_ALPHA | RS_FILTER_LINEAR);
}

// Triangles from x, y, u, v in pXyuv and a colour (bytes r, g, b, a) per vertex, in batches of whole triangles.
static void DrawXyuv(RTexture* pTex, u32 state, const f32* pXyuv, const u32* pColours, s32 count)
{
    const s32 kBatch = 96;
    RVertex v[kBatch];
    for (s32 start = 0; start < count; start += kBatch)
    {
        const s32 n = count - start < kBatch ? count - start : kBatch;
        memset(v, 0, sizeof(v));
        for (s32 i = 0; i < n; i++)
        {
            const f32* p = &pXyuv[(start + i) * 4];
            v[i].x = p[0];
            v[i].y = p[1];
            v[i].u = p[2];
            v[i].v = p[3];
            v[i].rhw = 1.0f;
            v[i].rgba = pColours[start + i];
        }
        gRenderer->DrawTriangles(v, n, pTex, state);
    }
}

namespace
{
// The port's own pictures: first those of port/src/welcome.cpp, port/src/prompts.cpp and port/src/touch_controls.cpp
// (port_DrawPicture), then the MINIMAP's (port_DrawMinimap, two per PortMinimap slot, one per scale). A texture is
// uploaded from its pixels the first time and again when their version changes.
const s32 kNumPictures = 7;
const s32 kNumMinimapTextures = 64;
RTexture* gPictures[kNumPictures + kNumMinimapTextures];
u32 gPictureVersions[kNumPictures + kNumMinimapTextures];
IRenderer* gPicturesOwner;

RTexture* Picture(s32 i, s32 width, s32 height, const u32* pRgba, u32 version)
{
    if (gPicturesOwner != gRenderer)
    {
        memset(gPictures, 0, sizeof(gPictures));
        gPicturesOwner = gRenderer;
    }
    if (pRgba && (!gPictures[i] || gPictureVersions[i] != version))
    {
        if (!gPictures[i])
        {
            gPictures[i] = gRenderer->CreateTexture();
        }
        gRenderer->UploadTexture(gPictures[i], width, height, pRgba, RMIP_ALPHA);
        gPictureVersions[i] = version;
    }
    return gPictures[i];
}
} // namespace

// Triangles with a colour (bytes r, g, b, a) per vertex and x, y, u, v from pXyuv, of a picture uploaded from
// pRgba (RGBA8, top row first) the first time, or with no texture for slot -1; none without pixels. Nearest: texels
// copied as they are, for a picture at a whole multiple of its size on whole pixels.
void port_DrawPicture(s32 slot, s32 width, s32 height, const u32* pRgba, const f32* pXyuv, const u32* pColours, s32 count, bool nearest)
{
    if (!gRenderer || slot >= kNumPictures)
    {
        return;
    }
    RTexture* pTex = slot >= 0 ? Picture(slot, width, height, pRgba, 0) : NULL;
    if (slot < 0 || pTex)
    {
        DrawXyuv(pTex, RS_BLEND_ALPHA | (nearest ? RS_PIXEL_EXACT | RS_TEXELS : RS_FILTER_LINEAR), pXyuv, pColours, count);
    }
}

void port_FreePictures()
{
    for (s32 i = 0; i < kNumPictures && gRenderer == gPicturesOwner && gRenderer; i++)
    {
        if (gPictures[i])
        {
            gRenderer->FreeTexture(gPictures[i]);
        }
        gPictures[i] = NULL;
    }
}

static bool gMinimapAdd;

// Triangles as port_DrawPicture's, of a minimap texture uploaded again when its version changes; none for count 0,
// which only uploads it.
void port_DrawMinimap(s32 slot, s32 width, s32 height, const u32* pRgba, u32 version, const f32* pXyuv, const u32* pColours, s32 count)
{
    if (!gRenderer || slot >= kNumMinimapTextures || count < 0 || (count == 0 && slot < 0))
    {
        return;
    }
    RTexture* pTex = slot >= 0 ? Picture(kNumPictures + slot, width, height, pRgba, version) : NULL;
    if (count > 0 && (slot < 0 || pTex))
    {
        DrawXyuv(pTex, (gMinimapAdd ? RS_BLEND_ADD : RS_BLEND_ALPHA) | RS_FILTER_LINEAR, pXyuv, pColours, count);
    }
}

// What the minimap draws next adds to the screen (glows) instead of covering it.
void port_AddMinimap(bool add)
{
    gMinimapAdd = add;
}

// What the minimap draws next is clipped to that rectangle (left, top, right, bottom), or with NULL not at all.
void port_ClipMinimap(const f32* pRect)
{
    if (gRenderer)
    {
        if (pRect)
        {
            gRenderer->SetClipRect(pRect[0], pRect[1], pRect[2], pRect[3]);
        }
        else
        {
            gRenderer->SetClipRect(0, 0, FLT_MAX, FLT_MAX);
        }
    }
}

namespace
{
// The port's particle textures (port/src/fire_smoke.cpp), by slot.
const s32 kNumParticleTextures = 4;
RTexture* gParticleTextures[kNumParticleTextures];
u32 gParticleVersions[kNumParticleTextures];
IRenderer* gParticleTexturesOwner;
} // namespace

// Converted at the next scene rather than on its first draw, as draws with alpha take it: the render options reach
// the renderer only as the frame loop starts, and a change would convert it again.
void port_PreloadTexture(STexture* pTexture)
{
    gPreload.push_back(pTexture);
}

// SHATTERED GLASS (port/src/glass.cpp): a car sprite's own art of the game's style, data/hires/<style>/sprite_NNNN
// + suffix + .png; false with HD TEXTURES off or without the file.
bool port_LoadHiresSidecar(u16 spriteIdx, const char* pSuffix, std::vector<u32>* pOut, s32* pW, s32* pH)
{
    if (!gHiresTextures || !gGameStyleCache)
    {
        return false;
    }
    auto it = gHiresBanks.find(gGameStyleCache);
    if (it == gHiresBanks.end() || it->second.mStyle.empty())
    {
        return false;
    }
    char path[256];
    snprintf(path, sizeof(path), "data/hires/%s/sprite_%04u%s.png", it->second.mStyle.c_str(), (unsigned)spriteIdx, pSuffix);
    return LoadPngRgba(path, pOut, pW, pH);
}

// Changes when the art behind a sprite may have (a style loaded, HD TEXTURES).
u32 port_HiresStyleEpoch()
{
    return gTextureEpoch;
}

// The broken glass of the car about to be drawn (slot below 0: none again), uploaded when its version changes.
void port_SetGlass(s32 slot, s32 width, s32 height, const u32* pRgba, u32 version)
{
    static u32 sVersions[48];
    static IRenderer* spOwner;
    if (!gRenderer)
    {
        return;
    }
    if (spOwner != gRenderer)
    {
        memset(sVersions, 0, sizeof(sVersions));
        spOwner = gRenderer;
    }
    if (slot >= 0 && slot < 48 && sVersions[slot] != version)
    {
        gRenderer->UploadGlass(slot, width, height, pRgba);
        sVersions[slot] = version;
    }
    gRenderer->SetGlass(slot);
}

// Quads of a particle texture uploaded from pRgba (RGBA8, top row first) the first time and again when its version
// changes: per quad, four corners of
// x, y (screen), u, v and the world position x, y, z in blocks; a colour (ARGB) each. Alpha blended in that colour,
// lit as the world's sprites are (FLAG_TINTED), or additive and unlit.
void port_DrawParticles(s32 slot, s32 width, s32 height, const u32* pRgba, u32 version, const f32* pCorners, const u32* pColours,
                        s32 count, bool additive)
{
    if (!gRenderer || slot < 0 || slot >= kNumParticleTextures)
    {
        return;
    }
    if (gParticleTexturesOwner != gRenderer)
    {
        memset(gParticleTextures, 0, sizeof(gParticleTextures));
        gParticleTexturesOwner = gRenderer;
    }
    if (!gParticleTextures[slot] || gParticleVersions[slot] != version)
    {
        if (!gParticleTextures[slot])
        {
            gParticleTextures[slot] = gRenderer->CreateTexture();
        }
        gRenderer->UploadTexture(gParticleTextures[slot], width, height, pRgba, RMIP_ALPHA);
        gParticleVersions[slot] = version;
    }
    const u32 flags = FLAG_VERTEX_DIFFUSE | (additive ? FLAG_BLEND_ADD : FLAG_BLEND_ALPHA | FLAG_LIGHTING | FLAG_TINTED);
    for (s32 q = 0; q < count; q++)
    {
        Vert v[8] = {};
        for (s32 i = 0; i < 4; i++)
        {
            const f32* c = &pCorners[(q * 4 + i) * 7];
            v[i].x = c[0];
            v[i].y = c[1];
            v[i].z = 1.0f;
            v[i].diff = pColours[q];
            v[i].u = c[2];
            v[i].v = c[3];
            v[i + 4].x = c[4];
            v[i + 4].y = c[5];
            v[i + 4].z = c[6];
        }
        RenderVerts(flags, NULL, v, 4, 255, gParticleTextures[slot]);
    }
}

// GORE LEVEL's own art (port/src/gore.cpp): data/hires/fx/blood_splat_00.png and on, each with a _gloss.png and _n.png
// where there are any, loaded once. With HD TEXTURES off there are none.
static std::vector<RTexture*> gBloodSplats;
static const void* gBloodSplatsOwner;

s32 port_NumBloodSplats()
{
    if (!gHiresTextures || !gRenderer)
    {
        return 0;
    }
    if (gBloodSplatsOwner != gRenderer)
    {
        gBloodSplatsOwner = gRenderer;
        gBloodSplats.clear();
        std::vector<u32> px;
        s32 w = 0, h = 0;
        for (s32 n = 0; n < 32; n++)
        {
            char stem[64];
            snprintf(stem, sizeof(stem), "data/hires/fx/blood_splat_%02d", n);
            if (!LoadPngRgba((std::string(stem) + ".png").c_str(), &px, &w, &h))
            {
                break;
            }
            RTexture* pTex = gRenderer->CreateTexture();
            gRenderer->UploadTexture(pTex, w, h, &px[0], RMIP_ALPHA);
            if (LoadPngRgba((std::string(stem) + "_gloss.png").c_str(), &px, &w, &h))
            {
                gRenderer->UploadSidecar(pTex, 1, w, h, &px[0], RMIP_ALPHA);
            }
            if (LoadPngRgba((std::string(stem) + "_n.png").c_str(), &px, &w, &h))
            {
                gRenderer->UploadSidecar(pTex, 2, w, h, &px[0], RMIP_ALPHA);
            }
            gBloodSplats.push_back(pTex);
        }
    }
    return static_cast<s32>(gBloodSplats.size());
}

// One of them on a quad, its UVs 0 to 1.
void port_DrawBloodSplat(s32 n, u32 flags, Vert* pVerts)
{
    if (n >= 0 && n < static_cast<s32>(gBloodSplats.size()))
    {
        RenderVerts(flags, NULL, pVerts, 4, 255, gBloodSplats[n]);
    }
}

GBH_EXPORT void GTA2_CC gbh_DrawQuad(s32 flags, STexture* pTexture, Vert* pVerts, s32 baseColour)
{
    LogCall("DrawQuad", flags, pTexture, baseColour);
    RenderVerts((u32)flags, pTexture, pVerts, 4, (u32)baseColour & 0xFF);
}

GBH_EXPORT void GTA2_CC gbh_DrawTriangle(s32 flags, STexture* pTexture, Vert* pVerts, s32 diffuseColour)
{
    LogCall("DrawTriangle", flags, pTexture, diffuseColour);
    RenderVerts((u32)flags, pTexture, pVerts, 3, (u32)diffuseColour & 0xFF);
}

static s32 DrawTileImpl(u32 flags, STexture* pTexture, Vert* pData, s32 diffuseColour);

GBH_EXPORT s32 GTA2_CC gbh_DrawTilePart(u32 flags, STexture* pTexture, Vert* pData, s32 diffuseColour)
{
    LogCall("DrawTilePart", flags, pTexture, diffuseColour);
    return DrawTileImpl(flags, pTexture, pData, diffuseColour);
}

static s32 DrawTileImpl(u32 flags, STexture* pTexture, Vert* pData, s32 diffuseColour)
{
    u32 drawFlags = flags;
    if (!(flags & FLAG_TILE_UV))
    {
        // Half texel inset against bleeding at the tile edges.
        pData[0].u = 0.5f;
        pData[0].v = 0.5f;
        pData[1].u = 63.499901f;
        pData[1].v = 0.5f;
        pData[2].u = 63.499901f;
        pData[2].v = 63.499901f;
        pData[3].u = 0.5f;
        pData[3].v = 63.499901f;
    }

    // Rotation in 90 degree steps (0x40 is a 180 degree turn, done as two flips), then the flips (8: u, 0x10: v):
    // corner i takes the UVs of corner pRot[i ^ flip].
    static const u8 kRot[4][4] = {{0, 1, 2, 3}, {3, 0, 1, 2}, {0, 1, 2, 3}, {1, 2, 3, 0}};
    const u8* pRot = kRot[(flags & 0x60) >> 5];
    if ((flags & 0x60) == 0x40)
    {
        drawFlags = flags ^ 0x18;
    }
    const u32 flip = (drawFlags & 8 ? 1 : 0) ^ (drawFlags & 0x10 ? 3 : 0);
    const f32 us[4] = {pData[0].u, pData[1].u, pData[2].u, pData[3].u};
    const f32 vs[4] = {pData[0].v, pData[1].v, pData[2].v, pData[3].v};
    for (int i = 0; i < 4; i++)
    {
        const u32 k = pRot[i ^ flip];
        pData[i].u = us[k];
        pData[i].v = vs[k];
    }

    RenderVerts(drawFlags, pTexture, pData, 4, (u32)diffuseColour & 0xFF);
    return 0;
}

GBH_EXPORT void GTA2_CC gbh_DrawQuadClipped(s32, s32, s32, s32, s32)
{
}

GBH_EXPORT s32 GTA2_CC gbh_DrawFlatRect(Vert* pVerts, s32 colour)
{
    LogCall("DrawFlatRect", 0, 0, colour);
    if (!pVerts)
    {
        return 0;
    }
    // As the original: untextured, no blending, colour as given.
    DrawColouredQuad(pVerts[0].x, pVerts[0].y, pVerts[2].x, pVerts[2].y, (u32)colour);
    return 0;
}

// A no-op in DMA's d3ddll.dll as well.
GBH_EXPORT void GTA2_CC gbh_Plot(f32, f32, s32, s32)
{
}

GBH_EXPORT s32 GTA2_CC gbh_PrintBitmap(s32, s32)
{
    return 0;
}

GBH_EXPORT s32 GTA2_CC gbh_BlitBuffer(s32, s32, s32, s32, s32, s32)
{
    return 0;
}

GBH_EXPORT s32 GTA2_CC gbh_InitImageTable(s32 tableSize)
{
    if (tableSize < 0)
    {
        return -1;
    }
    gImages.assign(tableSize, ImageEntry());
    for (size_t i = 0; i < gImages.size(); i++)
    {
        memset(&gImages[i], 0, sizeof(ImageEntry));
    }
    return 0;
}

GBH_EXPORT s32 GTA2_CC gbh_FreeImageTable()
{
    for (size_t i = 0; i < gImages.size(); i++)
    {
        if (gImages[i].mLoaded)
        {
            gbh_FreeTexture(gImages[i].mTexture);
        }
    }
    gImages.clear();
    return 0;
}

static std::string gNextImagePath;

void port_SetNextImageName(const char* pName)
{
    gNextImagePath.clear();
    if (!pName || !pName[0])
    {
        return;
    }
    const char* base = pName;
    for (const char* p = pName; *p; p++)
    {
        if (*p == '\\' || *p == '/')
        {
            base = p + 1;
        }
    }
    std::string stem(base);
    const size_t dot = stem.rfind('.');
    if (dot != std::string::npos)
    {
        stem.resize(dot);
    }
    if (!stem.empty())
    {
        gNextImagePath = "data/hires/frontend/" + stem + ".png";
    }
}

// The buffer is a whole TGA file (type 2, 16 bpp X1R5G5B5); the game frees it right after the call.
GBH_EXPORT s32 GTA2_CC gbh_LoadImage(SImage* pImage)
{
    s32 slot = -1;
    for (size_t i = 0; i < gImages.size(); i++)
    {
        if (!gImages[i].mLoaded)
        {
            slot = (s32)i;
            break;
        }
    }
    if (slot < 0)
    {
        return -1;
    }
    if (!pImage || pImage->field_1_cmap_type || pImage->field_2_image_type != 2 || pImage->field_10_bpp != 16)
    {
        return -2;
    }
    const s32 w = pImage->field_C_width;
    const s32 h = pImage->field_E_height;
    STexture* pTexture = NewTexture(w, h, 0);
    if (!pTexture)
    {
        return -3;
    }
    TexData* pData = Data(pTexture);
    pData->mImage = true;
    pData->mImagePath = gNextImagePath;
    gNextImagePath.clear();
    pData->mPixels.resize((size_t)w * h);
    const u16* src = (const u16*)((const u8*)pImage + offsetof(SImage, field_12) + pImage->field_0_id_len);
    const bool topDown = (pImage->field_11_descriptor & 0x20) != 0;
    for (s32 y = 0; y < h; y++)
    {
        const u16* row = src + (size_t)(topDown ? y : (h - 1 - y)) * w;
        u32* dst = &pData->mPixels[(size_t)y * w];
        for (s32 x = 0; x < w; x++)
        {
            const u32 p = row[x];
            // Green goes 5 -> 6 bits by a shift, as the original's 555 to 565 conversion.
            const u32 r = (p >> 10) & 31, g = ((p >> 5) & 31) << 1, b = p & 31;
            dst[x] = ((r << 3) | (r >> 2)) | (((g << 2) | (g >> 4)) << 8) | (((b << 3) | (b >> 2)) << 16) | 0xFF000000u;
        }
    }
    gImages[slot].mLoaded = 1;
    gImages[slot].mWidth = w;
    gImages[slot].mHeight = h;
    gImages[slot].mTexture = pTexture;
    return slot;
}

GBH_EXPORT s32 GTA2_CC gbh_BlitImage(s32 imageIndex, s32 srcLeft, s32 srcTop, s32 srcRight, s32 srcBottom, s32 dstX, s32 dstY)
{
    LogCall("BlitImage", imageIndex, 0, 0);
    if (imageIndex < 0 || imageIndex >= (s32)gImages.size() || !gImages[imageIndex].mLoaded)
    {
        return -1;
    }
    const ImageEntry& img = gImages[imageIndex];
    if (srcLeft < 0 || srcTop < 0 || srcRight <= srcLeft || srcBottom <= srcTop || srcRight > (s32)img.mWidth ||
        srcBottom > (s32)img.mHeight)
    {
        return -2;
    }
    Vert verts[4];
    memset(verts, 0, sizeof(verts));
    const f32 w = (f32)(srcRight - srcLeft);
    const f32 h = (f32)(srcBottom - srcTop);
    const f32 xs[4] = {0, w, w, 0};
    const f32 ys[4] = {0, 0, h, h};
    for (int i = 0; i < 4; i++)
    {
        verts[i].x = dstX + xs[i];
        verts[i].y = dstY + ys[i];
        verts[i].z = 1.0f;
        verts[i].w = 1.0f;
        verts[i].u = srcLeft + xs[i];
        verts[i].v = srcTop + ys[i];
    }
    // The original does a DirectDraw Blt here: an exact copy.
    RenderVerts(FLAG_NO_FILTER | FLAG_INTERNAL_BLIT, img.mTexture, verts, 4, 255);
    return 0;
}

GBH_EXPORT s32 GTA2_CC gbh_DrawTile(u32 flags, STexture* pTexture, Vert* pData, s32 diffuseColour)
{
    LogCall("DrawTile", flags, pTexture, diffuseColour);
    return DrawTileImpl(flags, pTexture, pData, diffuseColour);
}

// The render DLL's export table, which the game reaches through LoadLibrary/GetProcAddress.
const PortExport kGbhExports[] = {
    {"ConvertColourBank", reinterpret_cast<void*>(&ConvertColourBank)},
    {"DrawLine", reinterpret_cast<void*>(&DrawLine)},
    {"SetShadeTableA", reinterpret_cast<void*>(&SetShadeTableA)},
    {"MakeScreenTable", reinterpret_cast<void*>(&MakeScreenTable)},
    {"gbh_InitDLL", reinterpret_cast<void*>(&gbh_InitDLL)},
    {"gbh_CloseDLL", reinterpret_cast<void*>(&gbh_CloseDLL)},
    {"gbh_Init", reinterpret_cast<void*>(&gbh_Init)},
    {"gbh_CloseScreen", reinterpret_cast<void*>(&gbh_CloseScreen)},
    {"gbh_BeginLevel", reinterpret_cast<void*>(&gbh_BeginLevel)},
    {"gbh_EndLevel", reinterpret_cast<void*>(&gbh_EndLevel)},
    {"gbh_SetBeginSceneCB", reinterpret_cast<void*>(&gbh_SetBeginSceneCB)},
    {"gbh_BeginScene", reinterpret_cast<void*>(&gbh_BeginScene)},
    {"gbh_EndScene", reinterpret_cast<void*>(&gbh_EndScene)},
    {"gbh_GetGlobals", reinterpret_cast<void*>(&gbh_GetGlobals)},
    {"gbh_GetUsedCache", reinterpret_cast<void*>(&gbh_GetUsedCache)},
    {"gbh_SetColourDepth", reinterpret_cast<void*>(&gbh_SetColourDepth)},
    {"gbh_SetCamera", reinterpret_cast<void*>(&gbh_SetCamera)},
    {"gbh_SetWindow", reinterpret_cast<void*>(&gbh_SetWindow)},
    {"gbh_ConvertColour", reinterpret_cast<void*>(&gbh_ConvertColour)},
    {"gbh_Convert16BitGraphic", reinterpret_cast<void*>(&gbh_Convert16BitGraphic)},
    {"gbh_RegisterPalette", reinterpret_cast<void*>(&gbh_RegisterPalette)},
    {"gbh_FreePalette", reinterpret_cast<void*>(&gbh_FreePalette)},
    {"gbh_LockTexture", reinterpret_cast<void*>(&gbh_LockTexture)},
    {"gbh_UnlockTexture", reinterpret_cast<void*>(&gbh_UnlockTexture)},
    {"gbh_AssignPalette", reinterpret_cast<void*>(&gbh_AssignPalette)},
    {"gbh_RegisterTexture", reinterpret_cast<void*>(&gbh_RegisterTexture)},
    {"gbh_FreeTexture", reinterpret_cast<void*>(&gbh_FreeTexture)},
    {"gbh_ResetLights", reinterpret_cast<void*>(&gbh_ResetLights)},
    {"gbh_AddLight", reinterpret_cast<void*>(&gbh_AddLight)},
    {"gbh_SetAmbient", reinterpret_cast<void*>(&gbh_SetAmbient)},
    {"gbh_DrawQuad", reinterpret_cast<void*>(&gbh_DrawQuad)},
    {"gbh_DrawTriangle", reinterpret_cast<void*>(&gbh_DrawTriangle)},
    {"gbh_DrawTilePart", reinterpret_cast<void*>(&gbh_DrawTilePart)},
    {"gbh_DrawQuadClipped", reinterpret_cast<void*>(&gbh_DrawQuadClipped)},
    {"gbh_DrawFlatRect", reinterpret_cast<void*>(&gbh_DrawFlatRect)},
    {"gbh_Plot", reinterpret_cast<void*>(&gbh_Plot)},
    {"gbh_PrintBitmap", reinterpret_cast<void*>(&gbh_PrintBitmap)},
    {"gbh_BlitBuffer", reinterpret_cast<void*>(&gbh_BlitBuffer)},
    {"gbh_InitImageTable", reinterpret_cast<void*>(&gbh_InitImageTable)},
    {"gbh_FreeImageTable", reinterpret_cast<void*>(&gbh_FreeImageTable)},
    {"gbh_LoadImage", reinterpret_cast<void*>(&gbh_LoadImage)},
    {"gbh_BlitImage", reinterpret_cast<void*>(&gbh_BlitImage)},
    {"gbh_DrawTile", reinterpret_cast<void*>(&gbh_DrawTile)},
};
const int kGbhExportCount = sizeof(kGbhExports) / sizeof(kGbhExports[0]);
