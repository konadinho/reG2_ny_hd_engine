// SHATTERED GLASS (Y2K Madness P23): the window a bullet meets cracks, then shatters. Purely drawn: no damage bit, no game
// random numbers, nothing the simulation reads, so scripts, saves, replays and network games are as without it.
#pragma once

#include "types.hpp"

class Car;
class Object;
class Sprite;

namespace PortGlass
{
// A pistol, machine gun or shotgun bullet hit a car (Car::HandleCarHitByObject).
void Hit(Car* pCar, Object* pBullet);
// The car repaired or resprayed (Car::RepairDamage), or about to explode: its glass whole again.
void Clean(Car* pCar);
// Around the car's quad (Sprite::Draw): its broken glass drawn into it by the renderer.
void Begin(Sprite* pCarSprite);
void End();
// Just after that quad: the glass still falling from this car.
void Over(Sprite* pSprite);
// Among the map's draw, after the ground of a layer (PortBloodEffects::DrawGround): its flying and lying shards.
void DrawGround(s32 layer);
// With the game (PortEffects::EndGame).
void Reset();
} // namespace PortGlass
