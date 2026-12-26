// GIBS (gibs, gibs_car): a ped killed by an explosion, and with GIBS BY CARS one run down by a
// fast car, comes apart into the six limb
// sprites the style files ship and nothing else draws (code_obj 394 to 399). The idea and the limits are from the MIT
// licensed gta2-rtx-remix-upgraded mod (dll/src/gibs.cpp, Copyright (c) 2026 gebdag); the code here is written anew
// against the game's source. Purely visual: no game random numbers, off in network games.
//
// Test hooks: GTA2_GIBS_LOG=<file> logs the gibbed deaths and, every 10 seconds, the pools' use. GTA2_GIBS_STRESS=<n>
// spawns peds beside the player and blows them up until n have been gibbed (port/src/gibs.cpp).
#pragma once

#include "Fix16_Point.hpp"
#include "types.hpp"

class Char;
class Particle_4C;
class Ped;
class Sprite;

namespace PortGibs
{
// Particle_4C::mState of a limb: no state of the game's.
const s32 kParticleState = 100;

// A level's particle manager is new (ParticleManager::ParticleManager).
void Reset();
// A car hit a ped (CarPhysics), and the car's velocity.
void CarHit(const Char* pChar, const Fix16_Point& velocity);
// Ped::Kill, a ped dying now.
void Death(Ped* pPed);
// A limb's Particle_4C::PoolUpdate: flies, lies, and ends here alone, out of the sprite grid.
bool Update(Particle_4C* pParticle);
// In Sprite::Draw: the body of a gibbed ped, not drawn.
bool Hidden(const Sprite* pSprite);
// Once a game tick (ParticleManager::ParticlesService).
void Tick();
} // namespace PortGibs
