// WET BLOOD: a fresh pool of blood (ParticleManager::SpawnBlood) has a dull sheen that goes within seconds, and its colour
// darkens over its 800 ticks. The sheen is the gloss mask of the pool's frame (sprite_NNNN_wet.png, from
// scripts/build_wet_blood.py) times a wetness the port sets for the draw from the pool's age, times WET LOOK. Purely visual: no game random numbers, nothing the simulation reads.
#pragma once

#include "fix16.hpp"

class Sprite;

namespace PortWetBlood
{
// With the game (PortEffects::EndGame): the pools laid in it.
void Reset();
// A dead ped's pool under it (Ped::Kill, with ParticleManager::SpawnBlood).
void Pool(Fix16 x, Fix16 y);
// In Sprite::Draw, before a sprite's quad: if it is a frame of a pool, its wetness is set for the draw; a skid mark of
// the game's own with a wet mask is set dry.
void Begin(const Sprite* pSprite);
// After the quad: back to no wet draw.
void End();
// For the blood the port draws (BLOOD EFFECTS, GORE LEVEL), before its quads: a mark laid age seconds ago.
void Track(double age);
// The same for a mark of GORE LEVEL's: the colour its vertices take is returned, darker as it dries, so that marks of
// different ages share draws. White with WET BLOOD off.
u32 Mark(double age);
// The same for a pool under a body.
void Body(double age);
} // namespace PortWetBlood
