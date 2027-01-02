// Modified for Y2K Madness (2026-12-15).
#include "lights.hpp"
#include "Car.hpp"
#include "CarInfoTable.hpp"
#include "Char_Pool.hpp"
#include "Explosion.hpp"
#include "Fix16_Point.hpp"
#include "Globals.hpp"
#include "Object_5C.hpp"
#include "ObjectPool.hpp"
#include "Ped.hpp"
#include "char.hpp"
#include "ParticleManager.hpp"
#include "ang16.hpp"
#include "block_face.hpp"
#include "day_night.hpp"
#include "enums.hpp"
#include "explosion_type.hpp"
#include "frame_loop.hpp"
#include "gbh_graphics.hpp"
#include "gtx_0x106C.hpp"
#include "map_0x370.hpp"
#include "png.hpp"
#include "registry.hpp"
#include "settings.hpp"
#include "sprite.hpp"
#include "3rdParty/GTA2Hax/d3ddll/d3ddll.hpp"
#include <algorithm>
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <unordered_map>
#include <vector>

#if defined(GTA2_PORT_SDL)
void port_LampLight(f32 dx, f32 dy, f32 width);
void port_SetLastLightCeiling(f32 ceiling);
u32 port_NumLights();
const char* port_GetStyleName(const void* pSty);
void port_AddSmokeLight(SLight* pLight);
unsigned port_RegistryGeneration();
#endif

namespace PortLights
{
namespace
{
// A car sprite's delta 6 is its lit headlight, set as delta bit 6 and, mirrored, bit 23 (Car::SetHeadlightDeltas);
// delta 5 its brake light, bits 5 and 22. Damage on a corner clears them (Car::DamageArea).
// The deltas apply to rows of 256 pixels, as for the sprite masks.
const u8 kHeadlightDelta = 6;
const u8 kBrakeLightDelta = 5;
const u32 kHalogen = 0xFFFFDCA0;
const u32 kRed = 0xFFFF5038;
const u32 kFire = 0xFFFF9030;
const u32 kElectric = 0xFF5080FF;
const u32 kExhaust = 0xFFFFD8A0;
u8 sPixels[256 * 256];
f32 sMinX, sMinY, sMaxX, sMaxY;
// SmokeLights: AddLight's lights go to the smoke only, their intensity times this; 0 for the world's.
f32 sSmokeScale;

// Lamp centres in sprite pixels by delta, as LampPosition finds them; the delta's data identifies it.
struct LampCentre
{
    const void* mpData;
    u16 mLen;
    bool mMirrored;
    bool mFound;
    s8 mX;
    s8 mY;
};
LampCentre sLampCentres[512];

bool FindLampCentre(const sprite_delta* pDelta, const sprite_index* pIndex, bool mirrored, s8& px, s8& py)
{
    LampCentre& c = sLampCentres[((uintptr_t)pDelta->mpData / 4 * 2 + mirrored) % 512];
    if (c.mpData != pDelta->mpData || c.mLen != pDelta->mLen || c.mMirrored != mirrored)
    {
        const s32 size = 256 * pIndex->mHeight;
        memset(sPixels, 0, size);
        sprite_delta* pApply = const_cast<sprite_delta*>(pDelta);
        mirrored ? pApply->ApplyMirroredToPixels(sPixels, pIndex->mWidth) : pApply->ApplyToPixels(sPixels);
        s32 sumX = 0;
        s32 sumY = 0;
        s32 count = 0;
        for (s32 i = 0; i < size; i++)
        {
            if (sPixels[i])
            {
                sumX += i & 0xFF;
                sumY += i >> 8;
                count++;
            }
        }
        c.mpData = pDelta->mpData;
        c.mLen = pDelta->mLen;
        c.mMirrored = mirrored;
        c.mFound = count != 0;
        c.mX = count ? static_cast<s8>(sumX / count - pIndex->mWidth / 2) : 0;
        c.mY = count ? static_cast<s8>(sumY / count - pIndex->mHeight / 2) : 0;
    }
    px = c.mX;
    py = c.mY;
    return c.mFound;
}

// A lit lamp's centre on the ground in world units, from the pixels the game's delta draws on the sprite.
bool LampPosition(Sprite* pSprite, u8 delta, bool mirrored, f32& x, f32& y)
{
    const u16 spriteIdx = gGtx_0x106C->GetSpriteTrueIndex(pSprite->mSpriteTypeEnum, pSprite->mTypeSpriteIdx);
    sprite_delta* pDelta = gGtx_0x106C->get_delta(spriteIdx, delta);
    const sprite_index* pIndex = gGtx_0x106C->get_sprite_index(spriteIdx);
    s8 px;
    s8 py;
    if (!pDelta || !FindLampCentre(pDelta, pIndex, mirrored, px, py))
    {
        return false;
    }
    // From the sprite's centre to the world, as Car::GetDoorWorldPos places a door.
    Fix16_Point_POD offset;
    offset.SetXY(gPixelsToFix16.SignedPixelsToFix16(px), gPixelsToFix16.SignedPixelsToFix16(py));
    offset.RotateByAngle(pSprite->mRotation);
    x = (pSprite->mXy.x + offset.x).ToFloat();
    y = (pSprite->mXy.y + offset.y).ToFloat();
    return true;
}
// One light as Light.cpp submits the game's: bit 16 on, radius in blocks * 32, intensity. A beam along
// (dx, dy) of that length when width > 0 (port_LampLight).
void AddLight(f32 x, f32 y, f32 z, f32 radius, s32 intensity, u32 colour, f32 dx = 0.0f, f32 dy = 0.0f, f32 width = 0.0f)
{
    if (intensity <= 0 || x < sMinX || x > sMaxX || y < sMinY || y > sMaxY)
    {
        return;
    }
    if (sSmokeScale > 0.0f)
    {
        intensity = static_cast<s32>(intensity * sSmokeScale);
    }
    // The radius has 8 bits: a large blast's 8.7 blocks would wrap to under one.
    const u32 radius32 = radius * 32 > 255.0f ? 255 : static_cast<u32>(radius * 32);
    SLight light;
    light.field_0 = 0x10000 | radius32 << 8 | (intensity > 255 ? 255 : intensity);
    light.field_4_x = x;
    light.field_8_y = y;
    light.field_C_z = z;
    light.field_10_colour = colour;
#if defined(GTA2_PORT_SDL)
    if (sSmokeScale > 0.0f)
    {
        port_AddSmokeLight(&light);
        return;
    }
    pgbh_AddLight(&light);
    // Only lamps (headlights, brake lights: beams) stop just above themselves; flames and blasts light upward too.
    if (width > 0.0f)
    {
        port_LampLight(dx, dy, width);
    }
#else
    // The original renderer has no beams: a point light a third of the range ahead.
    light.field_4_x += dx * radius / 3;
    light.field_8_y += dy * radius / 3;
    pgbh_AddLight(&light);
#endif
}

// Per-model overrides from data/car_lights.ini, gated by hidden key port_car_lights_ini.
struct SirenSlotOverride
{
    bool hasCol;
    u32 col;
    bool hasX;
    s32 x;
    bool hasY;
    s32 y;
    bool hasRad;
    f32 rad;
    bool hasInt;
    s32 intensity;
};

struct CarLightOverride
{
    bool used;
    bool hasHeadCol;
    u32 headCol;
    bool hasHeadRad;
    f32 headRad;
    bool hasHeadWidth;
    f32 headWidth;
    bool hasHeadInt;
    s32 headInt;
    bool hasBrakeCol;
    u32 brakeCol;
    bool hasBrakeRad;
    f32 brakeRad;
    bool hasBrakeInt;
    s32 brakeInt;
    bool hasSirenFromArt;
    bool sirenFromArt;
    SirenSlotOverride siren[4]; // 0: light_165, 1: 171, 2: 172, 3: 173
};

const s32 kMaxCarModels = 256; // one for every model number a style can have
CarLightOverride sDefaultCarLights;
CarLightOverride sModelCarLights[kMaxCarModels];
unsigned sCarLightsReadGen;
bool sCarLightsEnabled;
bool sCarLightsIniLoaded;

const char* const kCarModelNames[] = {
    "ALFA", "ALLARD", "AMDB4", "APC", "BANK_VAN", "BMW", "BOXCAR", "BOXTRUCK", "BUG", "CAR9",
    "BUICK", "BUS", "COPCAR", "DART", "EDSEL", "CAR15", "FIAT", "FIRETRUK", "GRAHAM", "GT24640",
    "CAR20", "GTRUCK", "GUNJEEP", "HOTDOG", "HOTDOG_D1", "HOTDOG_D2", "HOTDOG_D3", "ICECREAM", "ISETLIMO", "ISETTA",
    "JEEP", "JEFFREY", "LIMO", "LIMO2", "MEDICAR", "MERC", "MESSER", "MIURA", "MONSTER", "MORGAN",
    "MORRIS", "PICKUP", "RTYPE", "CAR43", "SPIDER", "SPRITE", "STINGRAY", "STRATOS", "STRATOSB", "STRIPETB",
    "STYPE", "STYPECAB", "SWATVAN", "T2000GT", "TANK", "TANKER", "TAXI", "TBIRD", "TOWTRUCK", "TRAIN",
    "TRAINCAB", "TRAINFB", "TRANCEAM", "TRUKCAB1", "TRUKCAB2", "TRUKCONT", "TRUKTRNS", "TVVAN", "VAN", "VESPA",
    "VTYPE", "WBTWIN", "WRECK0", "WRECK1", "WRECK2", "WRECK3", "WRECK4", "WRECK5", "WRECK6", "WRECK7",
    "WRECK8", "WRECK9", "XK120", "ZCX5", "EDSELFBI", "HOTDOG_D4", "KRSNABUS",
};

char* TrimInPlace(char* pStr)
{
    while (*pStr && isspace(static_cast<unsigned char>(*pStr)))
    {
        pStr++;
    }
    size_t len = strlen(pStr);
    while (len > 0 && isspace(static_cast<unsigned char>(pStr[len - 1])))
    {
        pStr[--len] = '\0';
    }
    return pStr;
}

bool EqualsNoCase(const char* a, const char* b)
{
    while (*a && *b)
    {
        if (tolower(static_cast<unsigned char>(*a)) != tolower(static_cast<unsigned char>(*b)))
        {
            return false;
        }
        a++;
        b++;
    }
    return *a == '\0' && *b == '\0';
}

bool StartsWithNoCase(const char* s, const char* prefix, const char** pRest)
{
    const size_t n = strlen(prefix);
    for (size_t i = 0; i < n; i++)
    {
        if (!s[i] || tolower(static_cast<unsigned char>(s[i])) != tolower(static_cast<unsigned char>(prefix[i])))
        {
            return false;
        }
    }
    *pRest = s + n;
    return true;
}

s32 ParseModelSection(const char* name)
{
    if (EqualsNoCase(name, "default"))
    {
        return -1;
    }
    if (isdigit(static_cast<unsigned char>(name[0])))
    {
        char* pEnd = NULL;
        long idx = strtol(name, &pEnd, 10);
        if (pEnd && *pEnd == '\0' && idx >= 0 && idx < kMaxCarModels)
        {
            return static_cast<s32>(idx);
        }
    }
    const char* pNumber;
    if (StartsWithNoCase(name, "car", &pNumber) && isdigit(static_cast<unsigned char>(*pNumber))) // [car88]: no name in the list
    {
        char* pEnd = NULL;
        const long idx = strtol(pNumber, &pEnd, 10);
        if (*pEnd == '\0' && idx >= 0 && idx < kMaxCarModels)
        {
            return static_cast<s32>(idx);
        }
    }
    for (s32 i = 0; i < static_cast<s32>(GTA2_COUNTOF(kCarModelNames)); i++)
    {
        if (EqualsNoCase(name, kCarModelNames[i]))
        {
            return i;
        }
    }
    return -2;
}

bool ParseHexColour(const char* v, u32& outArgb)
{
    if (v[0] == '#')
    {
        v++;
    }
    else if (v[0] == '0' && (v[1] == 'x' || v[1] == 'X'))
    {
        v += 2;
    }
    const size_t len = strlen(v);
    if (len == 0)
    {
        return false;
    }
    char* pEnd = NULL;
    unsigned long raw = strtoul(v, &pEnd, 16);
    if (!pEnd || *pEnd != '\0')
    {
        return false;
    }
    if (len <= 6)
    {
        raw |= 0xFF000000ul;
    }
    outArgb = static_cast<u32>(raw);
    return true;
}

void ApplyCarLightsKey(CarLightOverride& dst, const char* key, const char* val)
{
    dst.used = true;
    if (EqualsNoCase(key, "headlight_colour"))
    {
        dst.hasHeadCol = ParseHexColour(val, dst.headCol);
    }
    else if (EqualsNoCase(key, "headlight_radius"))
    {
        f32 r = static_cast<f32>(atof(val));
        dst.headRad = r < 0.0f ? 0.0f : (r > 8.0f ? 8.0f : r);
        dst.hasHeadRad = true;
    }
    else if (EqualsNoCase(key, "headlight_width"))
    {
        f32 w = static_cast<f32>(atof(val));
        dst.headWidth = w < 0.0f ? 0.0f : w;
        dst.hasHeadWidth = true;
    }
    else if (EqualsNoCase(key, "headlight_intensity"))
    {
        s32 v = atoi(val);
        dst.headInt = v < 0 ? 0 : (v > 255 ? 255 : v);
        dst.hasHeadInt = true;
    }
    else if (EqualsNoCase(key, "brake_colour"))
    {
        dst.hasBrakeCol = ParseHexColour(val, dst.brakeCol);
    }
    else if (EqualsNoCase(key, "brake_radius"))
    {
        f32 r = static_cast<f32>(atof(val));
        dst.brakeRad = r < 0.0f ? 0.0f : (r > 8.0f ? 8.0f : r);
        dst.hasBrakeRad = true;
    }
    else if (EqualsNoCase(key, "brake_intensity"))
    {
        s32 v = atoi(val);
        dst.brakeInt = v < 0 ? 0 : (v > 255 ? 255 : v);
        dst.hasBrakeInt = true;
    }
    else if (EqualsNoCase(key, "siren_from_art"))
    {
        dst.hasSirenFromArt = true;
        dst.sirenFromArt = atoi(val) != 0;
    }
    else
    {
        static const char* const kPrefixes[8] = {"siren0_", "siren1_", "siren2_", "siren3_", "siren_165_", "siren_171_", "siren_172_", "siren_173_"};
        const char* pSub = NULL;
        for (s32 i = 0; i < 8; i++)
        {
            if (StartsWithNoCase(key, kPrefixes[i], &pSub))
            {
                SirenSlotOverride& s = dst.siren[i & 3];
                if (EqualsNoCase(pSub, "colour"))
                {
                    s.hasCol = ParseHexColour(val, s.col);
                }
                else if (EqualsNoCase(pSub, "x"))
                {
                    s.x = atoi(val);
                    s.hasX = true;
                }
                else if (EqualsNoCase(pSub, "y"))
                {
                    s.y = atoi(val);
                    s.hasY = true;
                }
                else if (EqualsNoCase(pSub, "radius"))
                {
                    f32 r = static_cast<f32>(atof(val));
                    s.rad = r < 0.0f ? 0.0f : (r > 8.0f ? 8.0f : r);
                    s.hasRad = true;
                }
                else if (EqualsNoCase(pSub, "intensity"))
                {
                    s32 v = atoi(val);
                    s.intensity = v < 0 ? 0 : (v > 255 ? 255 : v);
                    s.hasInt = true;
                }
                break;
            }
        }
    }
}

void LoadCarLightsIni()
{
    memset(&sDefaultCarLights, 0, sizeof(sDefaultCarLights));
    memset(sModelCarLights, 0, sizeof(sModelCarLights));
    FILE* f = NULL;
    if (const char* pDir = getenv("GTA2_DIR"))
    {
        char fullPath[512];
        snprintf(fullPath, sizeof(fullPath), "%s/data/car_lights.ini", pDir);
        f = fopen(fullPath, "r");
    }
    if (!f)
    {
        f = fopen("data/car_lights.ini", "r");
    }
    if (!f)
    {
        return;
    }
    CarLightOverride* pCur = &sDefaultCarLights;
    char buf[256];
    while (fgets(buf, sizeof(buf), f))
    {
        for (char* p = buf; *p; p++)
        {
            if (*p == ';' || *p == '#')
            {
                *p = '\0';
                break;
            }
        }
        char* line = TrimInPlace(buf);
        if (!*line)
        {
            continue;
        }
        const size_t len = strlen(line);
        if (line[0] == '[' && line[len - 1] == ']')
        {
            line[len - 1] = '\0';
            const s32 model = ParseModelSection(TrimInPlace(line + 1));
            pCur = model == -1 ? &sDefaultCarLights : (model >= 0 && model < kMaxCarModels ? &sModelCarLights[model] : NULL);
            continue;
        }
        char* eq = strchr(line, '=');
        if (!eq || !pCur)
        {
            continue;
        }
        *eq = '\0';
        ApplyCarLightsKey(*pCur, TrimInPlace(line), TrimInPlace(eq + 1));
    }
    fclose(f);
}

bool CarLightsIniEnabled()
{
#if defined(GTA2_PORT_SDL)
    const unsigned gen = port_RegistryGeneration() + 1;
    if (sCarLightsReadGen != gen)
    {
        sCarLightsEnabled = gRegistry.Get_Screen_Setting("port_car_lights_ini", 0) != 0;
        sCarLightsReadGen = gen;
        sCarLightsIniLoaded = false;
    }
    if (sCarLightsEnabled && !sCarLightsIniLoaded)
    {
        LoadCarLightsIni();
        sCarLightsIniLoaded = true;
    }
    return sCarLightsEnabled;
#else
    if (!sCarLightsIniLoaded)
    {
        sCarLightsEnabled = gRegistry.Get_Screen_Setting("port_car_lights_ini", 0) != 0;
        if (sCarLightsEnabled)
        {
            LoadCarLightsIni();
        }
        sCarLightsIniLoaded = true;
    }
    return sCarLightsEnabled;
#endif
}

const CarLightOverride* ModelOverride(s32 model)
{
    if (model >= 0 && model < kMaxCarModels && sModelCarLights[model].used)
    {
        return &sModelCarLights[model];
    }
    return sDefaultCarLights.used ? &sDefaultCarLights : NULL;
}

void CarLights(Car* pCar)
{
    Sprite* pSprite = pCar->mCarSprite;
    if (!pSprite || pSprite->mZoom)
    {
        return;
    }
    // Lamps are on the car's sprite, well within two blocks of its centre.
    const f32 cx = pSprite->mXy.x.ToFloat();
    const f32 cy = pSprite->mXy.y.ToFloat();
    if (cx < sMinX - 2.0f || cx > sMaxX + 2.0f || cy < sMinY - 2.0f || cy > sMaxY + 2.0f)
    {
        return;
    }
    u32 headCol = kHalogen;
    f32 headRad = 1.2f;
    f32 headWidth = 0.06f;
    s32 headInt = 110;
    u32 brakeCol = kRed;
    f32 brakeRad = 0.45f;
    s32 brakeInt = 105;
    if (CarLightsIniEnabled())
    {
        const CarLightOverride* pMod = ModelOverride(pCar->mCarInfoIdx);
        const CarLightOverride* pDef = sDefaultCarLights.used ? &sDefaultCarLights : NULL;
        if (pDef)
        {
            if (pDef->hasHeadCol) headCol = pDef->headCol;
            if (pDef->hasHeadRad) headRad = pDef->headRad;
            if (pDef->hasHeadWidth) headWidth = pDef->headWidth;
            if (pDef->hasHeadInt) headInt = pDef->headInt;
            if (pDef->hasBrakeCol) brakeCol = pDef->brakeCol;
            if (pDef->hasBrakeRad) brakeRad = pDef->brakeRad;
            if (pDef->hasBrakeInt) brakeInt = pDef->brakeInt;
        }
        if (pMod && pMod != pDef)
        {
            if (pMod->hasHeadCol) headCol = pMod->headCol;
            if (pMod->hasHeadRad) headRad = pMod->headRad;
            if (pMod->hasHeadWidth) headWidth = pMod->headWidth;
            if (pMod->hasHeadInt) headInt = pMod->headInt;
            if (pMod->hasBrakeCol) brakeCol = pMod->brakeCol;
            if (pMod->hasBrakeRad) brakeRad = pMod->brakeRad;
            if (pMod->hasBrakeInt) brakeInt = pMod->brakeInt;
        }
    }
    // The sprite's rows run from the car's back to its front: forward is (0, 1) turned as RotateByAngle.
    const f32 fx = Ang16::sine(pSprite->mRotation).ToFloat();
    const f32 fy = Ang16::cosine(pSprite->mRotation).ToFloat();
    const f32 z = pSprite->mZpos.ToFloat();
    BitSet32& bits = pCar->mDamagedAreas;
    const s32 kHead[2] = {CarDeltaBitsEnum::FrontRightHeadlight_6, CarDeltaBitsEnum::FrontLeftHeadlight_23};
    const s32 kBrake[2] = {CarDeltaBitsEnum::BackRightBrakeLight_5, CarDeltaBitsEnum::BackLeftBrakeLight_22};
    for (s32 i = 0; i < 2; i++)
    {
        f32 x;
        f32 y;
        if (bits.mask_bit(kHead[i]) && LampPosition(pSprite, kHeadlightDelta, i == 1, x, y))
        {
            AddLight(x, y, z, headRad, headInt, headCol, fx, fy, headWidth);
        }
        // A small red glow behind a brake light while the game shows it lit (Car::UpdateBrakeLights).
        if (bits.mask_bit(kBrake[i]) && LampPosition(pSprite, kBrakeLightDelta, i == 1, x, y))
        {
            AddLight(x, y, z, brakeRad, brakeInt, brakeCol, -fx, -fy, 0.06f);
        }
    }
}

// Hashed value in [0, 1] for lattice point i of a noise.
f32 Hash(u32 seed, u32 i)
{
    u32 h = seed * 0x9E3779B1u ^ i * 0x85EBCA77u;
    h ^= h >> 15;
    h *= 0x2C1B3C6Du;
    h ^= h >> 12;
    return (h & 0xFFFF) / 65535.0f;
}

// Smooth value noise in [0, 1] along t.
f32 Noise(u32 seed, f32 t)
{
    const u32 i = static_cast<u32>(t);
    const f32 f = t - i;
    const f32 a = Hash(seed, i);
    return a + (Hash(seed, i + 1) - a) * f * f * (3.0f - 2.0f * f);
}

// A flame's brightness at a logic step, 1 on average: slow and quick noises, now and then a dip or a flare.
f32 Flame(u32 seed, u32 step)
{
    f32 v = 0.5f * Noise(seed, step / 9.0f) + 0.3f * Noise(seed + 1, step / 4.0f) + 0.2f * Noise(seed + 2, step / 1.7f);
    const f32 event = Noise(seed + 3, step / 2.5f);
    v += event > 0.88f ? (event - 0.88f) * 4.0f : (event < 0.1f ? (event - 0.1f) * 4.0f : 0.0f);
    return 0.6f + 0.8f * v;
}

// Flame() between the last two logic steps, as the sprites are drawn.
f32 FlameNow(u32 seed)
{
    const f64 steps = PortFrameLoop::WorldSeconds() / 0.033;
    const u32 step = static_cast<u32>(steps);
    const f32 prev = Flame(seed, step - 1);
    return prev + (Flame(seed, step) - prev) * static_cast<f32>(steps - step);
}

// Blasts flash over their first steps (the countdown starts at 100); fires glow while they burn. Molotov
// flames carry a light of the game's own (Weapon::throwable).
void ExplosionLight(const Explosion& explosion)
{
    if (!explosion.mpObj2C || !explosion.mpObj2C->mSprite)
    {
        return;
    }
    const Sprite* pSprite = explosion.mpObj2C->mSprite;
    const f32 x = pSprite->mXy.x.ToFloat();
    const f32 y = pSprite->mXy.y.ToFloat();
    const f32 z = pSprite->mZpos.ToFloat();
    switch (explosion.mType)
    {
        case explosion_type::fire_3:
        case explosion_type::car_fire_4:
        case explosion_type::car_fire_level1_12:
        case explosion_type::car_fire_level2_13:
        case explosion_type::car_fire_level3_14:
        {
            // Brightness, size, a little drift and orange to yellow, each on its own noise.
            const u32 seed = static_cast<u16>(explosion.mId) * 8u;
            const f32 k = FlameNow(seed);
            const f32 yellow = FlameNow(seed + 4) - 0.6f;
            const u32 colour = 0xFFFF0000u | static_cast<u32>(0x80 + 0x38 * yellow) << 8 | static_cast<u32>(0x20 + 0x18 * yellow);
            AddLight(x + (FlameNow(seed + 5) - 1.0f) * 0.3f, y + (FlameNow(seed + 6) - 1.0f) * 0.3f, z, 2.3f + 0.3f * k,
                     static_cast<s32>(160 * k), colour);
            break;
        }
        case explosion_type::small_18:
        case explosion_type::item_19:
        case explosion_type::large_20:
        case explosion_type::building_45_22:
        case explosion_type::building_225_23:
        case explosion_type::building_135_24:
        case explosion_type::building_315_25:
        case explosion_type::no_ring_32:
        case explosion_type::small_33:
        {
            // As big as the blast (Explosion::GetBlastRadius: half a block for grenades, rockets and molotov bursts, a
            // block for a car's, two for the large ones): its light reaches further and is brighter.
            const f32 size = 0.55f + 0.45f * explosion.GetBlastRadius().ToFloat();
            AddLight(x, y, z, 6.0f * size,
                     static_cast<s32>((explosion.mTimer - 25) * 255 / 60 * (0.8f + 0.2f * FlameNow(explosion.mId)) * size), kFire);
            break;
        }
        default:
            break;
    }
}

#if defined(GTA2_PORT_SDL)
// P12: Light thrown by glowing window/sign emissive masks onto nearby streets and walls (gl_emissive_lights).
struct TileEmissiveInfo
{
    bool valid;
    f32 strength; // mean emissive luminance * alpha across tile pixels
    f32 r, g, b;  // normalized average colour (max channel = 1.0)
};

struct EmissiveCluster
{
    f32 x, y, z;
    f32 ceiling;
    f32 radius;
    s32 intensity;
    u32 colour;
    f32 strength;
};

const s32 kEmissiveCellSize = 8;
const s32 kEmissiveGridDim = 256 / kEmissiveCellSize;
const s32 kMaxWindowLights = 96;

unsigned sEmissiveGen;
bool sEmissiveEnabled;
const void* spEmissiveBlocks;
std::string sEmissiveStyle;
std::vector<EmissiveCluster> sEmissiveClusters;
std::vector<u32> sEmissiveGrid[kEmissiveGridDim * kEmissiveGridDim];
u32 sEmissiveStatCounter;
std::vector<TileEmissiveInfo> sTileGlow; // by tile, as of the last build
unsigned sTileGlowBuild;

bool EmissiveLightsEnabled()
{
    const unsigned gen = port_RegistryGeneration() + 1;
    if (sEmissiveGen != gen)
    {
        sEmissiveGen = gen;
        sEmissiveEnabled = gRegistry.Get_Screen_Setting("gl_emissive_lights", 0) != 0;
    }
    return sEmissiveEnabled;
}

bool LoadTileEmissivePng(const char* style, u32 tileIdx, TileEmissiveInfo& out)
{
    out = {};
    char relPath[256];
    snprintf(relPath, sizeof(relPath), "data/hires/%s/tile_%04u_e.png", style, tileIdx);
    FILE* f = NULL;
    if (const char* pDir = getenv("GTA2_DIR"))
    {
        char fullPath[512];
        snprintf(fullPath, sizeof(fullPath), "%s/%s", pDir, relPath);
        f = fopen(fullPath, "rb");
    }
    if (!f)
    {
        f = fopen(relPath, "rb");
    }
    if (!f)
    {
        return false;
    }
    fseek(f, 0, SEEK_END);
    const long fileSz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (fileSz <= 0 || fileSz > 16 * 1024 * 1024)
    {
        fclose(f);
        return false;
    }
    std::vector<u8> bytes(static_cast<size_t>(fileSz));
    const size_t nRead = fread(bytes.data(), 1, bytes.size(), f);
    fclose(f);
    if (nRead != bytes.size())
    {
        return false;
    }
    std::vector<u32> pixels;
    s32 w = 0, h = 0;
    if (!PortPng::Decode(bytes.data(), bytes.size(), &pixels, &w, &h) || w <= 0 || h <= 0)
    {
        return false;
    }
    double sumW = 0.0, sumR = 0.0, sumG = 0.0, sumB = 0.0;
    for (size_t i = 0; i < pixels.size(); i++)
    {
        const u32 px = pixels[i];
        const f32 r = static_cast<f32>(px & 0xFFu) / 255.0f;
        const f32 g = static_cast<f32>((px >> 8) & 0xFFu) / 255.0f;
        const f32 b = static_cast<f32>((px >> 16) & 0xFFu) / 255.0f;
        const f32 a = static_cast<f32>((px >> 24) & 0xFFu) / 255.0f;
        const f32 lum = 0.299f * r + 0.587f * g + 0.114f * b;
        const f32 weight = a * lum;
        if (weight > 0.0f)
        {
            sumW += weight;
            sumR += r * weight;
            sumG += g * weight;
            sumB += b * weight;
        }
    }
    if (sumW <= 1e-4)
    {
        return false;
    }
    const double maxC = sumR > sumG ? (sumR > sumB ? sumR : sumB) : (sumG > sumB ? sumG : sumB);
    const double invMax = maxC > 1e-6 ? 1.0 / maxC : 0.0;
    out.valid = true;
    out.strength = static_cast<f32>(sumW / static_cast<double>(pixels.size()));
    out.r = static_cast<f32>(sumR * invMax);
    out.g = static_cast<f32>(sumG * invMax);
    out.b = static_cast<f32>(sumB * invMax);
    return true;
}

void BuildEmissiveClusters(const char* style)
{
    sEmissiveClusters.clear();
    for (s32 i = 0; i < kEmissiveGridDim * kEmissiveGridDim; i++)
    {
        sEmissiveGrid[i].clear();
    }
    if (!style || !style[0] || !gMap_0x370 || !gMap_0x370->mpDmap || !gMap_0x370->mpDmap->mBlock || !gGtx_0x106C)
    {
        return;
    }

    std::vector<TileEmissiveInfo>& tileInfo = sTileGlow;
    tileInfo.assign(1024, TileEmissiveInfo());
    sTileGlowBuild++;
    s32 loadedTiles = 0;
    for (u32 tid = 0; tid < 1024; tid++)
    {
        if (LoadTileEmissivePng(style, tid, tileInfo[tid]))
        {
            loadedTiles++;
        }
    }
    if (loadedTiles == 0)
    {
        return;
    }

    struct ClusterAccum
    {
        f32 sumW = 0.0f;
        f32 sumX = 0.0f, sumY = 0.0f, sumZ = 0.0f;
        f32 sumR = 0.0f, sumG = 0.0f, sumB = 0.0f;
        s32 count = 0;
        s32 cz = 0;
        s32 dir = 0;
    };
    std::unordered_map<u32, ClusterAccum> accums;

    for (s32 z = 0; z < 8; z++)
    {
        for (s32 y = 0; y < 256; y++)
        {
            for (s32 x = 0; x < 256; x++)
            {
                const gmp_block_info* pBlock = gMap_0x370->GetBlockOrNull(static_cast<u8>(x), static_cast<u8>(y), static_cast<u8>(z));
                if (!pBlock)
                {
                    continue;
                }
                const u16 words[5] = {pBlock->mLeft, pBlock->mRight, pBlock->mTop, pBlock->mBottom, pBlock->mLid};
                const s32 ndx[5] = {-1, 1, 0, 0, 0};
                const s32 ndy[5] = {0, 0, -1, 1, 0};
                const s32 ndz[5] = {0, 0, 0, 0, 1};
                const f32 fx[5] = {x - 0.22f, x + 1.22f, x + 0.50f, x + 0.50f, x + 0.50f};
                const f32 fy[5] = {y + 0.50f, y + 0.50f, y - 0.22f, y + 1.22f, y + 0.50f};
                const f32 fz[5] = {z + 0.30f, z + 0.30f, z + 0.30f, z + 0.30f, z + 1.15f};

                for (s32 d = 0; d < 5; d++)
                {
                    const u16 word = words[d];
                    if (word == 0)
                    {
                        continue;
                    }
                    const u16 rawTile = word & block_face::tile_idx_mask;
                    const TileEmissiveInfo* pInfo = tileInfo[rawTile].valid ? &tileInfo[rawTile] : NULL;
                    if (!pInfo)
                    {
                        const s16 mapped = gGtx_0x106C->GetTile(rawTile);
                        if (mapped >= 0 && mapped < 1024 && tileInfo[mapped].valid)
                        {
                            pInfo = &tileInfo[mapped];
                        }
                    }
                    if (!pInfo)
                    {
                        continue;
                    }
                    if ((word & block_face::flat) == 0)
                    {
                        const s32 nx = x + ndx[d], ny = y + ndy[d], nz = z + ndz[d];
                        if (nx >= 0 && nx < 256 && ny >= 0 && ny < 256 && nz >= 0 && nz < 8)
                        {
                            const gmp_block_info* pNb =
                                gMap_0x370->GetBlockOrNull(static_cast<u8>(nx), static_cast<u8>(ny), static_cast<u8>(nz));
                            if (pNb && (pNb->mLid & block_face::tile_idx_mask) != 0 && (pNb->mLid & block_face::flat) == 0)
                            {
                                continue;
                            }
                        }
                    }
                    const u32 cx = static_cast<u32>(x >> 1);
                    const u32 cy = static_cast<u32>(y >> 1);
                    const u32 cz = static_cast<u32>(z);
                    const u32 key = (cz << 17) | (cy << 10) | (cx << 3) | static_cast<u32>(d);
                    ClusterAccum& a = accums[key];
                    const f32 w = pInfo->strength;
                    a.sumW += w;
                    a.sumX += fx[d] * w;
                    a.sumY += fy[d] * w;
                    a.sumZ += fz[d] * w;
                    a.sumR += pInfo->r * w;
                    a.sumG += pInfo->g * w;
                    a.sumB += pInfo->b * w;
                    a.count++;
                    a.cz = z;
                    a.dir = d;
                }
            }
        }
    }

    sEmissiveClusters.reserve(accums.size());
    for (const auto& kv : accums)
    {
        const ClusterAccum& a = kv.second;
        if (a.sumW <= 1e-5f || a.count <= 0)
        {
            continue;
        }
        EmissiveCluster c;
        c.x = a.sumX / a.sumW;
        c.y = a.sumY / a.sumW;
        c.z = a.sumZ / a.sumW;
        // Ceiling just above the window block keeps roofs directly above (at cz + 1.0) dark.
        c.ceiling = a.dir == 4 ? static_cast<f32>(a.cz) + 1.6f : static_cast<f32>(a.cz) + 0.6f;

        const f32 maxC = a.sumR > a.sumG ? (a.sumR > a.sumB ? a.sumR : a.sumB) : (a.sumG > a.sumB ? a.sumG : a.sumB);
        const f32 invMax = maxC > 1e-6f ? 1.0f / maxC : 0.0f;
        const u32 rb = static_cast<u32>(std::min(255.0f, std::max(0.0f, a.sumR * invMax * 255.0f + 0.5f)));
        const u32 gb = static_cast<u32>(std::min(255.0f, std::max(0.0f, a.sumG * invMax * 255.0f + 0.5f)));
        const u32 bb = static_cast<u32>(std::min(255.0f, std::max(0.0f, a.sumB * invMax * 255.0f + 0.5f)));
        c.colour = 0xFF000000u | (rb << 16) | (gb << 8) | bb;

        const f32 avgW = a.sumW / static_cast<f32>(a.count);
        const f32 eff = avgW * sqrtf(static_cast<f32>(a.count));
        c.strength = eff;
        const f32 rad = 1.15f + eff * 1.8f;
        c.radius = rad < 1.15f ? 1.15f : (rad > 1.60f ? 1.60f : rad);
        const s32 inten = static_cast<s32>(75.0f + eff * 450.0f + 0.5f);
        c.intensity = inten < 75 ? 75 : (inten > 155 ? 155 : inten);

        const u32 idx = static_cast<u32>(sEmissiveClusters.size());
        sEmissiveClusters.push_back(c);

        const s32 gx = std::max(0, std::min(kEmissiveGridDim - 1, static_cast<s32>(c.x) / kEmissiveCellSize));
        const s32 gy = std::max(0, std::min(kEmissiveGridDim - 1, static_cast<s32>(c.y) / kEmissiveCellSize));
        sEmissiveGrid[gy * kEmissiveGridDim + gx].push_back(idx);
    }
}

void SubmitEmissiveLights(s32 min_x, s32 min_y, s32 max_x, s32 max_y)
{
    if (!EmissiveLightsEnabled() || !gGtx_0x106C || !gMap_0x370 || !gMap_0x370->mpDmap || !gMap_0x370->mpDmap->mBlock)
    {
        return;
    }
    const void* pBlocks = gMap_0x370->mpDmap->mBlock;
    const char* pStyle = port_GetStyleName(gGtx_0x106C);
    if (pBlocks != spEmissiveBlocks || sEmissiveStyle != (pStyle ? pStyle : ""))
    {
        spEmissiveBlocks = pBlocks;
        sEmissiveStyle = pStyle ? pStyle : "";
        BuildEmissiveClusters(sEmissiveStyle.c_str());
    }
    if (sEmissiveClusters.empty() || PortDayNight::LightsShare() <= 0.001f)
    {
        return;
    }

    const s32 gx0 = std::max(0, (min_x - 4) / kEmissiveCellSize);
    const s32 gy0 = std::max(0, (min_y - 4) / kEmissiveCellSize);
    const s32 gx1 = std::min(kEmissiveGridDim - 1, (max_x + 4) / kEmissiveCellSize);
    const s32 gy1 = std::min(kEmissiveGridDim - 1, (max_y + 4) / kEmissiveCellSize);

    static std::vector<u32> candidates;
    candidates.clear();
    const f32 kCullMargin = 2.0f;
    const f32 fminX = static_cast<f32>(min_x), fminY = static_cast<f32>(min_y);
    const f32 fmaxX = static_cast<f32>(max_x), fmaxY = static_cast<f32>(max_y);
    for (s32 gy = gy0; gy <= gy1; gy++)
    {
        for (s32 gx = gx0; gx <= gx1; gx++)
        {
            const std::vector<u32>& cell = sEmissiveGrid[gy * kEmissiveGridDim + gx];
            for (size_t i = 0; i < cell.size(); i++)
            {
                const u32 idx = cell[i];
                const EmissiveCluster& c = sEmissiveClusters[idx];
                const f32 dx = c.x < fminX ? fminX - c.x : (c.x > fmaxX ? c.x - fmaxX : 0.0f);
                const f32 dy = c.y < fminY ? fminY - c.y : (c.y > fmaxY ? c.y - fmaxY : 0.0f);
                const f32 reach = c.radius + kCullMargin;
                if (dx * dx + dy * dy <= reach * reach)
                {
                    candidates.push_back(idx);
                }
            }
        }
    }

    const u32 inViewCount = static_cast<u32>(candidates.size());
    const u32 alreadyUsed = port_NumLights();
    const u32 room = alreadyUsed < 252 ? 252 - alreadyUsed : 0;
    const u32 cap = static_cast<u32>(kMaxWindowLights) < room ? static_cast<u32>(kMaxWindowLights) : room;
    if (candidates.size() > cap)
    {
        std::nth_element(candidates.begin(), candidates.begin() + cap, candidates.end(),
                         [](u32 a, u32 b) { return sEmissiveClusters[a].strength > sEmissiveClusters[b].strength; });
        candidates.resize(cap);
    }

    for (size_t i = 0; i < candidates.size(); i++)
    {
        const EmissiveCluster& c = sEmissiveClusters[candidates[i]];
        AddLight(c.x, c.y, c.z, c.radius, c.intensity, c.colour);
        port_SetLastLightCeiling(c.ceiling);
    }

    if (const char* pStats = getenv("GTA2GL_STATS"))
    {
        const u32 interval = static_cast<u32>(atoi(pStats));
        if (interval > 0 && (sEmissiveStatCounter++ % interval) == 0)
        {
            fprintf(stderr, "emissive_lights: in_view=%u submitted=%u total_lights=%u (clusters=%u)\n",
                    inViewCount, static_cast<u32>(candidates.size()), port_NumLights(),
                    static_cast<u32>(sEmissiveClusters.size()));
        }
    }
}
#endif
} // namespace

void SmokeLights(f32 scale)
{
    if (scale <= 0.0f || !PortSettings::LightEffects())
    {
        return;
    }
    // Every fire and blast in the map: there are few, and the smoke can be seen far from them.
    sMinX = sMinY = -8.0f, sMaxX = sMaxY = 264.0f;
    sSmokeScale = scale;
    for (s32 i = 0; gExplosionPool_7A8 && i < 40; i++)
    {
        if (gExplosionPool_7A8->mbUsed[i])
        {
            ExplosionLight(gExplosionPool_7A8->mExplosions[i]);
        }
    }
    for (s32 i = 0; gExplosionPool_3D4 && i < 20; i++)
    {
        if (gExplosionPool_3D4->mbUsed[i])
        {
            ExplosionLight(gExplosionPool_3D4->mExplosions[i]);
        }
    }
    sSmokeScale = 0.0f;
}

void Submit(s32 min_x, s32 min_y, s32 max_x, s32 max_y)
{
    const bool headlights = PortSettings::Headlights();
    const bool effects = PortSettings::LightEffects();
    if (!gGtx_0x106C)
    {
        return;
    }
    sMinX = min_x - 6.0f, sMinY = min_y - 6.0f, sMaxX = max_x + 6.0f, sMaxY = max_y + 6.0f;
    if (headlights || effects)
    {
        for (Car* pCar = headlights && gCar_BC_Pool ? gCar_BC_Pool->GetFirstCar_420E50() : NULL; pCar; pCar = pCar->mpNext)
        {
            CarLights(pCar);
        }
    }
    if (effects)
    {
        for (s32 i = 0; gExplosionPool_7A8 && i < 40; i++)
        {
            if (gExplosionPool_7A8->mbUsed[i])
            {
                ExplosionLight(gExplosionPool_7A8->mExplosions[i]);
            }
        }
        for (s32 i = 0; gExplosionPool_3D4 && i < 20; i++)
        {
            if (gExplosionPool_3D4->mbUsed[i])
            {
                ExplosionLight(gExplosionPool_3D4->mExplosions[i]);
            }
        }
        // Muzzle flashes (ParticleManager::GunMuzzelFlash): states 40 and 41, mSubState counting their few steps.
        // Flamethrower flames (ParticleManager::EmitFlameStreamSegment): state 31, a dim flickering light each.
        // Electro gun arcs (ParticleManager::EmitElectricArcParticle): state 37, fading with mCounter.
        for (Particle_4C* p = gParticle_4C_Pool ? gParticle_4C_Pool->GetFirstUsed() : NULL; p; p = p->mpNext)
        {
            const Sprite* pSprite = p->mpOwnSprite;
            if (!pSprite)
            {
                continue;
            }
            if (p->mState == 40 || p->mState == 41)
            {
                AddLight(pSprite->mXy.x.ToFloat(), pSprite->mXy.y.ToFloat(), pSprite->mZpos.ToFloat(), 2.0f,
                         220 - 45 * p->mSubState, kFire);
            }
            else if (p->mState == 31)
            {
                AddLight(pSprite->mXy.x.ToFloat(), pSprite->mXy.y.ToFloat(), pSprite->mZpos.ToFloat(), 1.2f,
                         static_cast<s32>(25 * FlameNow(p->mId * 8u)), kFire);
            }
            else if (p->mState == 37 && p->mInitialCounter)
            {
                AddLight(pSprite->mXy.x.ToFloat(), pSprite->mXy.y.ToFloat(), pSprite->mZpos.ToFloat(), 1.2f,
                         static_cast<s32>(30 * FlameNow(p->mId * 8u) * p->mCounter / p->mInitialCounter), kElectric);
            }
        }
        // Rockets in flight; thrown molotovs carry a game light already (Weapon::throwable).
        for (Object* pObj = gObject_2C_Pool ? gObject_2C_Pool->GetFirstUsed() : NULL; pObj; pObj = pObj->mpNext)
        {
            if (pObj->mModel == objects::rocket_bullet_128 && pObj->mSprite)
            {
                const Sprite* pSprite = pObj->mSprite;
                AddLight(pSprite->mXy.x.ToFloat(), pSprite->mXy.y.ToFloat(), pSprite->mZpos.ToFloat(), 1.3f,
                         static_cast<s32>(90 * FlameNow(pObj->mId * 8u)), kExhaust);
            }
        }
        // Burning peds (Ped::SetOnFire attaches a fire_197 object, without a light).
        for (Ped* pPed = gPedPool ? gPedPool->mPool.GetFirstUsed() : NULL; pPed; pPed = pPed->mpNext)
        {
            const Sprite* pSprite = pPed->mGameObject ? pPed->mGameObject->mSpritePtr : NULL;
            if (pPed->IsOnFire() && pSprite)
            {
                AddLight(pSprite->mXy.x.ToFloat(), pSprite->mXy.y.ToFloat(), pSprite->mZpos.ToFloat(), 1.4f,
                         static_cast<s32>(70 * FlameNow(pPed->mId * 8u + 3)), kFire);
            }
        }
    }
#if defined(GTA2_PORT_SDL)
    SubmitEmissiveLights(min_x, min_y, max_x, max_y);
#endif
}

#if defined(GTA2_PORT)
void OverrideSirenLight(Car* pCar, s32 objectType, s32& argb, s32& xOffset, s32& yOffset, Fix16& radius, u8& intensity)
{
    if (!pCar || !CarLightsIniEnabled())
    {
        return;
    }
    s32 slot = -1;
    u8 delta = 0;
    u8 fallbackDelta = 0;
    switch (objectType)
    {
        case objects::light_165:
            slot = 0;
            delta = CarDeltaBitsEnum::BottomRightRoofLight_16;
            fallbackDelta = CarDeltaBitsEnum::BottomLeftRoofLight_15;
            break;
        case 171:
            slot = 1;
            delta = CarDeltaBitsEnum::BottomLeftRoofLight_15;
            fallbackDelta = CarDeltaBitsEnum::BottomRightRoofLight_16;
            break;
        case 172:
            slot = 2;
            delta = CarDeltaBitsEnum::TopRightRoofLight_18;
            fallbackDelta = CarDeltaBitsEnum::TopLeftRoofLight_17;
            break;
        case 173:
            slot = 3;
            delta = CarDeltaBitsEnum::TopLeftRoofLight_17;
            fallbackDelta = CarDeltaBitsEnum::TopRightRoofLight_18;
            break;
        default:
            return;
    }

    const CarLightOverride* pDef = sDefaultCarLights.used ? &sDefaultCarLights : NULL;
    const CarLightOverride* pMod = ModelOverride(pCar->mCarInfoIdx);
    bool fromArt = pDef && pDef->hasSirenFromArt ? pDef->sirenFromArt : false;
    if (pMod && pMod->hasSirenFromArt)
    {
        fromArt = pMod->sirenFromArt;
    }

    if (fromArt && pCar->mCarSprite && gGtx_0x106C)
    {
        const u16 spriteIdx = gGtx_0x106C->GetSpriteTrueIndex(pCar->mCarSprite->mSpriteTypeEnum, pCar->mCarSprite->mTypeSpriteIdx);
        const sprite_index* pIndex = gGtx_0x106C->get_sprite_index(spriteIdx);
        sprite_delta* pDelta = gGtx_0x106C->get_delta(spriteIdx, delta);
        bool mirrored = false;
        if (!pDelta && fallbackDelta)
        {
            pDelta = gGtx_0x106C->get_delta(spriteIdx, fallbackDelta);
            mirrored = true;
        }
        s8 px = 0;
        s8 py = 0;
        if (pDelta && pIndex && FindLampCentre(pDelta, pIndex, mirrored, px, py))
        {
            xOffset = px;
            yOffset = py;
        }
    }

    const CarLightOverride* chain[2] = {pDef, (pMod && pMod != pDef) ? pMod : NULL};
    for (s32 c = 0; c < 2; c++)
    {
        if (!chain[c])
        {
            continue;
        }
        const SirenSlotOverride& s = chain[c]->siren[slot];
        if (s.hasCol) argb = static_cast<s32>(s.col);
        if (s.hasX) xOffset = s.x;
        if (s.hasY) yOffset = s.y;
        if (s.hasRad) radius = Fix16(static_cast<s32>(s.rad * 16384.0f + 0.5f), 0);
        if (s.hasInt) intensity = static_cast<u8>(s.intensity);
    }
}
#endif

void Reset()
{
    memset(sLampCentres, 0, sizeof(sLampCentres));
}

bool TileGlow(u16 tile, f32* pRgb)
{
#if defined(GTA2_PORT_SDL)
    if (tile < sTileGlow.size() && sTileGlow[tile].valid)
    {
        const TileEmissiveInfo& info = sTileGlow[tile];
        pRgb[0] = info.r * info.strength, pRgb[1] = info.g * info.strength, pRgb[2] = info.b * info.strength;
        return true;
    }
#endif
    (void)tile, (void)pRgb;
    return false;
}

unsigned TileGlowBuild()
{
#if defined(GTA2_PORT_SDL)
    return sTileGlowBuild;
#else
    return 0;
#endif
}
} // namespace PortLights
