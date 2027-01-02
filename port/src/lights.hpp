// Modified for Y2K Madness (2026-12-14).
// The port's lights among the game's, with the dusk lighting: car headlights (CAR HEADLIGHTS), and brake
// lights, explosions, fires, burning peds, flamethrowers, electro gun arcs, rockets and muzzle flashes
// (LIGHT EFFECTS), where the game has none of its own.
#pragma once

#include "types.hpp"

class Car;
class Fix16;

namespace PortLights
{
// With the level's lights.
void Submit(s32 min_x, s32 min_y, s32 max_x, s32 max_y);
// FIRE SMOKE's lights: the fires' and blasts' (LIGHT EFFECTS) for the smoke only, their intensity times scale, so
// that it is lit by them where the world is not (NOON, the cycle's day).
void SmokeLights(f32 scale);
#if defined(GTA2_PORT)
// Optional overrides for emergency siren lights from data/car_lights.ini (gated on port_car_lights_ini).
void OverrideSirenLight(Car* pCar, s32 objectType, s32& argb, s32& xOffset, s32& yOffset, Fix16& radius, u8& intensity);
#endif
// WINDOW LIGHT's reading of the level's glowing tiles: a tile's mean glow (RGB), false without; and how often they were read.
bool TileGlow(u16 tile, f32* pRgb);
unsigned TileGlowBuild();
// With the game (PortEffects::EndGame): the lamp centres found in its style's sprites.
void Reset();
} // namespace PortLights
