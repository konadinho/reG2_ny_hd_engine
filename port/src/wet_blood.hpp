// WET BLOOD: a fresh pool of blood (ParticleManager::SpawnBlood) shines, wet, and dries over its 800 ticks. The shine
// is the gloss mask of the pool's frame (sprite_NNNN_wet.png, from scripts/build_wet_blood.py) times a wetness the port
// sets for the draw from the pool's age. Purely visual: no game random numbers, nothing the simulation reads.
#pragma once

#include "Fix16.hpp"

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
// For the other blood the port draws (BLOOD EFFECTS: tracks, prints, stains): the draw's wetness, 0 to 1.
void Set(float wetness);
// The same for a mark of a tyre track laid age seconds ago.
void Track(double age);
} // namespace PortWetBlood
