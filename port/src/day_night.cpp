// Modified for Y2K Madness (2026-12-17).
#include "day_night.hpp"
#include "explored.hpp"
#include "saves.hpp"
#include "Camera.hpp"
#include "Draw.hpp"
#include "TextureCache.hpp"
#include "gbh_graphics.hpp"
#include "gtx_0x106C.hpp"
#include "registry.hpp"
#include "rng.hpp"
#include "settings.hpp"
#include "sprite.hpp"
#include "winmain.hpp"
#include <stdio.h>
#include <string.h>

#include <math.h>
#include <stdlib.h>

#if defined(GTA2_PORT_SDL)
void port_SetAmbient(f32 r, f32 g, f32 b, f32 lights);
void port_SetSun(const f32* pDir, f32 share, const f32* pShade, f32 glint);
void port_SetSky(s32 from, s32 to, f32 blend, f32 sunTurn);
unsigned port_RegistryGeneration();
#endif

namespace PortDayNight
{
namespace
{
// Ticks of 33 ms.
const u32 kTicksPerMinute = 60000 / 33;

// 1 by day, 0 by night, as of the frame's SetAmbient.
f32 sDay;
// The share of their light the lights give, as of the frame's SetAmbient.
f32 sLights;

f32 SmoothStep(f32 from, f32 to, f32 x)
{
    f32 t = (x - from) / (to - from);
    t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
    return t * t * (3.0f - 2.0f * t);
}

// The hour the level started at, in minutes from midnight; -1 for START TIME.
s32 sSavedMinute = -1;

// The time of day in [0, 1).
f32 DayFraction(u32* pMinute = NULL)
{
    const u32 dayTicks = PortSettings::DayLength() * kTicksPerMinute;
    const u32 startMinute = sSavedMinute >= 0 ? sSavedMinute : PortSettings::StartTime() * 60;
    const u32 tick = (static_cast<u32>(gpRng->get_cur_rng()) + startMinute * dayTicks / 1440) % dayTicks;
    if (pMinute)
    {
        *pMinute = tick * 1440 / dayTicks;
    }
    return static_cast<f32>(tick) / dayTicks;
}

// Dawn from 5 to 7, dusk configurable via day_dusk_start / day_dusk_end (default 18 to 20).
f32 sDuskStart = 18.0f;
f32 sDuskEnd = 20.0f;
f32 sNightTint[3] = {0.95f, 0.98f, 1.06f};
unsigned sConfigGen;

f32 ParseDuskHour(s32 raw, f32 fallback)
{
    if (raw >= 0 && raw <= 24)
    {
        return static_cast<f32>(raw);
    }
    if (raw > 24 && raw <= 240)
    {
        return static_cast<f32>(raw) / 10.0f;
    }
    if (raw > 240 && raw <= 2400)
    {
        const s32 hh = raw / 100;
        const s32 mm = raw % 100;
        if (mm < 60)
        {
            return static_cast<f32>(hh) + static_cast<f32>(mm) / 60.0f;
        }
    }
    return fallback;
}

void RefreshConfig()
{
#if defined(GTA2_PORT_SDL)
    const unsigned gen = port_RegistryGeneration() + 1;
    if (sConfigGen == gen)
    {
        return;
    }
    sConfigGen = gen;
#else
    if (sConfigGen != 0)
    {
        return;
    }
    sConfigGen = 1;
#endif
    const f32 start = ParseDuskHour(gRegistry.Get_Screen_Setting("day_dusk_start", 18), 18.0f);
    const f32 end = ParseDuskHour(gRegistry.Get_Screen_Setting("day_dusk_end", 20), 20.0f);
    if (end > start && start >= 7.0f && end <= 24.0f)
    {
        sDuskStart = start;
        sDuskEnd = end;
    }
    else
    {
        sDuskStart = 18.0f;
        sDuskEnd = 20.0f;
    }
    BYTE tintBuf[64];
    strcpy(reinterpret_cast<char*>(tintBuf), "0.95,0.98,1.06");
    gRegistry.Get_Screen_String("day_night_tint", tintBuf, sizeof(tintBuf));
    f32 tr = 0.95f;
    f32 tg = 0.98f;
    f32 tb = 1.06f;
    if (sscanf(reinterpret_cast<const char*>(tintBuf), "%f , %f , %f", &tr, &tg, &tb) == 3)
    {
        sNightTint[0] = tr < 0.5f ? 0.5f : (tr > 1.5f ? 1.5f : tr);
        sNightTint[1] = tg < 0.5f ? 0.5f : (tg > 1.5f ? 1.5f : tg);
        sNightTint[2] = tb < 0.5f ? 0.5f : (tb > 1.5f ? 1.5f : tb);
    }
}

f32 Daylight()
{
    RefreshConfig();
    const f32 hour = 24.0f * DayFraction();
    return SmoothStep(5.0f, 7.0f, hour) - SmoothStep(sDuskStart, sDuskEnd, hour);
}

// SUN SHADOWS' hidden settings, read only while it is on (a missing key read is written to the registry):
// gl_sun_day_of_year (1 to 365, the date the sun's path is that of), gl_sun_flip (1 mirrors the map's x, 2 its y, 3
// both, for a map turned against north -y), gl_sun_strength (the sun's share of the day's light in percent) and
// gl_sun_shade_tint (what the sky's light left in the shade is multiplied by, RRGGBB).
s32 sSunDay = 266;
s32 sSunFlip;
f32 sSunStrength = 0.45f;
f32 sSunTint[3] = {0xDC / 255.0f, 0xE4 / 255.0f, 0xF0 / 255.0f};
unsigned sSunConfigGen;

void RefreshSunConfig()
{
#if defined(GTA2_PORT_SDL)
    const unsigned gen = port_RegistryGeneration() + 1;
    if (sSunConfigGen == gen)
    {
        return;
    }
    sSunConfigGen = gen;
#else
    if (sSunConfigGen != 0)
    {
        return;
    }
    sSunConfigGen = 1;
#endif
    const s32 day = gRegistry.Get_Screen_Setting("gl_sun_day_of_year", 266);
    sSunDay = day >= 1 && day <= 366 ? day : 266;
    sSunFlip = gRegistry.Get_Screen_Setting("gl_sun_flip", 0) & 3;
    const s32 strength = gRegistry.Get_Screen_Setting("gl_sun_strength", 45);
    sSunStrength = (strength < 0 ? 0 : (strength > 100 ? 100 : strength)) / 100.0f;
    BYTE tintBuf[64];
    strcpy(reinterpret_cast<char*>(tintBuf), "DCE4F0");
    gRegistry.Get_Screen_String("gl_sun_shade_tint", tintBuf, sizeof(tintBuf));
    const char* pTint = reinterpret_cast<const char*>(tintBuf);
    pTint += *pTint == '#';
    char* pEnd = NULL;
    const unsigned long rgb = strtoul(pTint, &pEnd, 16);
    if (pEnd == pTint + 6)
    {
        for (s32 i = 0; i < 3; i++)
        {
            sSunTint[i] = ((rgb >> (16 - 8 * i)) & 0xFF) / 255.0f;
        }
    }
}

// The clock: the money's digits (user sprite 158, rows 9 to 0 under a blank one) at 3/4 of their size,
// left of the money, its colon two squares cut from the 0's left side.
const s16 kMoneyDigits = 158;
const f32 kClockScale = 0.75f;
const f32 kClockRight = 484.0f;
const f32 kClockY = 14.0f;
const s32 kClockSlots = 5;
TextureCache* spClockCache;
s16 sClockSlot;

void DrawGlyph(s32 slot, s32 row, s32 width, s32 height, f32 x, f32 y)
{
    STexture* pTexture = gTextureCache_15D8->GetDigitTexture(sClockSlot + slot, row, height);
    // Kept at its distance from the screen's right edge, with the money.
    const Fix16 screenX = UI_X(Fix16(640)) - Fix16(640.0f - x) * gViewCamera->mUiScale;
    DrawTexture(pTexture, screenX, UI_Y(Fix16(y)), width, height, Ang16(0), gViewCamera->mUiScale * Fix16(kClockScale), 0, 0);
}

// A car's sprite masks are cached by its delta flags only, with or without its lights apart (Lit), so
// they are built again when that changes, as the game does when LIGHTING changes.
void SetDay(f32 day)
{
    if ((day < 1.0f) != (sDay < 1.0f) && gSpriteMaskCache)
    {
        gSpriteMaskCache->InvalidateAllMasks();
    }
    sDay = day;
}
} // namespace

void Start(const char_type* pSaveName)
{
    sSavedMinute = -1;
    struct
    {
        u8 mExplored[PortExplored::kBytes];
        u16 mMinute;
    } extra;
    if (pSaveName && *pSaveName && PortSaves::IsValid(pSaveName) &&
        PortSaves::ReadExtra(pSaveName, &extra, PortExplored::kBytes + sizeof(extra.mMinute)) ==
            PortExplored::kBytes + sizeof(extra.mMinute) &&
        extra.mMinute < 1440)
    {
        sSavedMinute = extra.mMinute;
    }
}

void ForgetSavedHour()
{
    sSavedMinute = -1;
}

u16 Minute()
{
    if (!gpRng)
    {
        return static_cast<u16>(sSavedMinute >= 0 ? sSavedMinute : PortSettings::StartTime() * 60);
    }
    u32 minute;
    DayFraction(&minute);
    return static_cast<u16>(minute);
}

void SetAmbient(f32 ambient)
{
#if defined(GTA2_PORT_SDL)
    // A network game: the original's lighting, not each player's own cycle (some at night, some by day)
    if (!PortSettings::DayNightCycle() || !gpRng || bStartNetworkGame)
    {
        SetDay(0.0f);
        sLights = 1.0f;
        port_SetAmbient(ambient, ambient, ambient, 1.0f);
        return;
    }
    SetDay(Daylight());
    const f32 night = 1.0f - sDay;
    sLights = night;
    const f32 warm = 4.0f * sDay * night;
    const f32 level = ambient * night + sDay;
    port_SetAmbient(level * (1.0f + 0.10f * warm + (sNightTint[0] - 1.0f) * night),
                    level * (1.0f - 0.01f * warm + (sNightTint[1] - 1.0f) * night),
                    level * (1.0f - 0.12f * warm + (sNightTint[2] - 1.0f) * night), night);
#else
    pgbh_SetAmbient(ambient);
#endif
}

void DrawClock()
{
    if (!PortSettings::Clock() || !gpRng || !gTextureCache_15D8 || bStartNetworkGame)
    {
        return;
    }
    // The cache is new with each level, and its digit textures are handed out in turn.
    if (spClockCache != gTextureCache_15D8 || gTextureCache_15D8->mNextDigitIdx != sClockSlot + kClockSlots)
    {
        if (gTextureCache_15D8->mNextDigitIdx + kClockSlots > GTA2_COUNTOF(gTextureCache_15D8->mDigitTextures))
        {
            return;
        }
        sClockSlot = gTextureCache_15D8->RegisterDigits(kClockSlots, kMoneyDigits);
        spClockCache = gTextureCache_15D8;
    }
    const sprite_index* pSprite = gGtx_0x106C->get_sprite_index(gGtx_0x106C->GetSpriteTrueIndex(sprite_types_enum::user_6, kMoneyDigits));
    const s32 w = pSprite->mWidth;
    const s32 h = pSprite->mHeight / 11;
    const s32 dot = (w + 2) / 3;
    u32 minute;
    DayFraction(&minute);
    const s32 digits[4] = {static_cast<s32>(minute / 600), static_cast<s32>(minute / 60 % 10), static_cast<s32>(minute % 60 / 10),
                           static_cast<s32>(minute % 10)};
    const f32 k = kClockScale;
    f32 x = kClockRight - k * (4 * w + 2 * dot);
    for (s32 i = 0; i < 4; i++)
    {
        if (i == 2)
        {
            const s32 row = 10 * h + (h - dot) / 2;
            DrawGlyph(4, row, dot, dot, x + k * dot, kClockY - k * dot);
            DrawGlyph(4, row, dot, dot, x + k * dot, kClockY + k * dot);
            x += k * 2 * dot;
        }
        DrawGlyph(i, ('9' + 1 - '0' - digits[i]) * h, w, h, x + k * w / 2, kClockY);
        x += k * w;
    }
}

f32 LightsShare()
{
    return gLighting ? sLights : 0.0f;
}

bool Lit()
{
    return gLighting && sDay < 1.0f;
}

void SunDirection(f32* pDir)
{
    RefreshSunConfig();
    const f32 kDegree = 3.14159265f / 180.0f;
    const f32 hour = 24.0f * DayFraction();
    // New York, 40.7 degrees north; the clock read as solar time.
    const f32 latitude = 40.7f * kDegree;
    const f32 declination = -23.44f * kDegree * cosf(2.0f * 3.14159265f / 365.0f * (sSunDay + 10));
    const f32 hourAngle = (hour - 12.0f) * 15.0f * kDegree;
    f32 sinElevation = sinf(latitude) * sinf(declination) + cosf(latitude) * cosf(declination) * cosf(hourAngle);
    sinElevation = sinElevation < -1.0f ? -1.0f : (sinElevation > 1.0f ? 1.0f : sinElevation);
    f32 elevation = asinf(sinElevation);
    // The azimuth from north toward east: the sun rises in the east, stands in the south at noon.
    f32 cosAzimuth = (sinf(declination) - sinElevation * sinf(latitude)) / (cosf(elevation) * cosf(latitude));
    cosAzimuth = cosAzimuth < -1.0f ? -1.0f : (cosAzimuth > 1.0f ? 1.0f : cosAzimuth);
    f32 azimuth = acosf(cosAzimuth);
    if (hourAngle > 0.0f)
    {
        azimuth = 2.0f * 3.14159265f - azimuth;
    }
    // Low suns would draw shades across the whole map.
    if (elevation < 12.0f * kDegree)
    {
        elevation = 12.0f * kDegree;
    }
    // The map: x east, y south.
    pDir[0] = cosf(elevation) * sinf(azimuth) * (sSunFlip & 1 ? -1.0f : 1.0f);
    pDir[1] = -cosf(elevation) * cosf(azimuth) * (sSunFlip & 2 ? -1.0f : 1.0f);
    pDir[2] = sinf(elevation);
}

void UpdateSun()
{
#if defined(GTA2_PORT_SDL)
    // Whether the renderer has a sun, so that it is told once when it goes.
    static bool sSent;
    f32 share = 0.0f;
    f32 day = 0.0f;
    f32 glint = 0.0f;
    if ((PortSettings::SunShadows() || PortSettings::SunOnCars()) && gLighting && gpRng && !bStartNetworkGame)
    {
        RefreshSunConfig();
        day = Daylight();
        share = PortSettings::SunShadows() ? sSunStrength * day : 0.0f;
        glint = PortSettings::SunOnCars() ? day : 0.0f;
    }
    if (share <= 0.0f && glint <= 0.0f && !sSent)
    {
        return;
    }
    sSent = share > 0.0f || glint > 0.0f;
    f32 dir[3] = {0.0f, 0.0f, 1.0f};
    f32 shade[3] = {1.0f, 1.0f, 1.0f};
    if (sSent)
    {
        SunDirection(dir);
        // In the shade the sky's share is left, tinted as fully as the day is.
        for (s32 i = 0; i < 3; i++)
        {
            shade[i] = (1.0f - share) * (1.0f + (sSunTint[i] - 1.0f) * day);
        }
    }
    port_SetSun(dir, share, shade, glint);
#endif
}

void UpdateSky()
{
#if defined(GTA2_PORT_SDL)
    enum
    {
        kDawn,
        kDay,
        kDusk,
        kNight
    };
    s32 from = kNight, to = kNight;
    f32 blend = 0.0f, turn = 0.0f;
    if (!gLighting)
    {
        from = to = kDay;
    }
    else if (PortSettings::DayNightCycle() && gpRng && !bStartNetworkGame)
    {
        RefreshConfig();
        const f32 hour = 24.0f * DayFraction();
        const f32 middle = 0.5f * (sDuskStart + sDuskEnd);
        const f32 at[] = {5.0f, 6.0f, 7.0f, sDuskStart, middle, sDuskEnd};
        const s32 skies[] = {kNight, kDawn, kDay, kDay, kDusk, kNight};
        for (s32 i = 0; i < 5; i++)
        {
            if (hour >= at[i] && hour < at[i + 1])
            {
                from = skies[i], to = skies[i + 1];
                blend = SmoothStep(at[i], at[i + 1], hour);
            }
        }
        f32 sun[3];
        SunDirection(sun);
        turn = atan2f(sun[1], sun[0]) / 6.2831853f;
    }
    port_SetSky(from, to, blend, turn);
#endif
}

f32 SpriteSun(f32* pSun, f32* pStrength)
{
#if defined(GTA2_PORT_SDL)
    if (!PortSettings::SpriteSunShadows() || !gLighting || !gpRng || bStartNetworkGame)
    {
        return 0.0f;
    }
    const f32 day = Daylight();
    if (day > 0.0f)
    {
        SunDirection(pSun);
        RefreshSunConfig();
        // What the buildings' full shade takes by day: the sun's share, and the tint of the sky's light left.
        *pStrength = 1.0f - (1.0f - sSunStrength) * (sSunTint[0] + sSunTint[1] + sSunTint[2]) / 3.0f;
    }
    return day > 0.0f ? day : 0.0f;
#else
    (void)pSun, (void)pStrength;
    return 0.0f;
#endif
}
} // namespace PortDayNight
