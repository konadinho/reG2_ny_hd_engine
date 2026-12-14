// Modified for nyc1999 (2026-12-14).
#include "day_night.hpp"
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

#if defined(GTA2_PORT_SDL)
void port_SetAmbient(f32 r, f32 g, f32 b, f32 lights);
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

// The time of day in [0, 1).
f32 DayFraction(u32* pMinute = NULL)
{
    const u32 dayTicks = PortSettings::DayLength() * kTicksPerMinute;
    const u32 tick = (static_cast<u32>(gpRng->get_cur_rng()) + PortSettings::StartTime() * dayTicks / 24) % dayTicks;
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
} // namespace PortDayNight
