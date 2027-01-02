// Modified for Y2K Madness (2026-12-17).
// LIGHTING's DAY-NIGHT CYCLE: the hour from the level's ticks, the NOON look by day and the level's own
// (DUSK) ambient by night, the lights fading in at dusk and out at dawn, and a slight tint.
#pragma once

#include "types.hpp"

namespace PortDayNight
{
// A level starts: at the hour its save was written, START TIME without one or from a save written before it.
void Start(const char_type* pSaveName);
// START TIME changed: the level goes on from it.
void ForgetSavedHour();
// The time of day in minutes from midnight, as saved.
u16 Minute();

// In place of gbh_SetAmbient for the level's ambient, before anything of the frame is drawn.
void SetAmbient(f32 ambient);

// CLOCK: the hour on the HUD, by the money.
void DrawClock();

// How much of their light the level's lights give this frame: 0 at NOON, 1 with LIGHTING, 0 to 1 in the cycle.
f32 LightsShare();

// gLighting, but false by day in the cycle: cars keep their lights in their sprite, as at NOON.
bool Lit();

// The unit vector toward the sun in map space (x east, y south, z up) at the clock's hour, for New York on the day of
// the year gl_sun_day_of_year; its elevation 12 degrees at least.
void SunDirection(f32* pDir);

// SUN SHADOWS: the sun's direction and its share of the day's light to the renderer, once a frame before the map
// is drawn; none at night, at NOON, out of the cycle and in network games.
void UpdateSun();
// REFLECTIONS set to FULL, once a frame: the two of its skies (dawn, day, dusk, night) the hour lies between.
void UpdateSky();

// SHADOWS FOLLOW SUN: how far the sprite shadows follow the sun, Daylight() (0 with the setting off, at night, out of
// the cycle and in network games), and then pSun, the sun's direction (SunDirection), and *pStrength, the sun's share
// of the day's light (gl_sun_strength), what its shadow takes away.
f32 SpriteSun(f32* pSun, f32* pStrength);
} // namespace PortDayNight
