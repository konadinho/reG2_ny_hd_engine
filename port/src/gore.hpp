// GORE LEVEL (gl_gore_level), more blood than the game's, each level with those before it:
//   1  splatter thrown the way the hit went: by a car, a blast or a shot, larger the harder it was; it flies, bursts as
//      it lands and soaks in, and a pool runs out from under the body in place of the game's
//   2  larger pools, smears of the bodies run over, a trail of drops behind the wounded
//   3  blood on the walls beside a kill and on the peds' own sprites, smears where limbs land, larger sprays;
//      what hits a wall runs down it and spills out at its foot, and a shotgun tears a piece out (with GIBS)
// With GIBS on, from level 1 the parts of a ped are the port's own: larger, more, flying in an arc over their shadows.
// Purely visual, as BLOOD EFFECTS: it reads hits and health, draws no game random numbers and changes nothing the
// simulation reads. The shapes are the game's pool of blood, or data\hires\fx\blood_splat_NN.png where there are any.
#pragma once

#include "Fix16_Point.hpp"

class Char;
class Ped;
class Sprite;

namespace PortGore
{
// A car hit a ped (CarPhysics, before Char::HandleCarImpact), impact as given to it.
void CarHit(Char* pChar, const Fix16_Point& impact);
// A bullet hit a ped (Ped, before the damage): the bullet's object model and the way it flew.
void Shot(Ped* pPed, s32 model, Ang16 way);
// A blast reached a ped (Explosion), (dx, dy) from it to the ped; near: within its radius.
void Blast(Ped* pPed, Fix16 dx, Fix16 dy, bool close);
// Ped::Kill, a ped dying now.
void Death(Ped* pPed);
// And its pool of blood (with ParticleManager::SpawnBlood).
void Pool(Ped* pPed);
// In Sprite::Draw: whether this is the game's pool where the port draws its own.
bool Covers(const Sprite* pSprite);
// A drop of a blood burst landing (PortBloodEffects::Spatter) that leaves no stain there, and its way.
void Drop(const Sprite* pDrop, f32 wayX, f32 wayY);
// A ped GIBS tears apart: its parts are thrown here instead of as particles; how many, 0 for none (level 0).
s32 Pieces(Ped* pPed);
// It was revived: its parts go.
void EndPieces(u32 ped);
// The parts in the air over a layer, after its sprites (MapRenderer).
void DrawAir(s32 layer);
// A limb of GIBS landing, and the way it came.
void Limb(const Sprite* pLimb, f32 wayX, f32 wayY);
// In Sprite::Draw, after a car's quad: the bodies it drives over.
void OverBodies(Sprite* pCarSprite);
// In Sprite::Draw, after a ped's quad: the blood on it, and the drops it leaves.
void DrawPed(Sprite* pPedSprite);
// For BLOOD SKIDS: whether there is splatter within reach of a car, and under a wheel.
bool SplatterNear(f32 x, f32 y);
bool SplatterAt(f32 x, f32 y);
// And whether (x, y) is in the port's own pool at (poolX, poolY), as far as it has run out.
bool PoolAt(f32 poolX, f32 poolY, f32 x, f32 y);
// As PortBloodEffects': the layer drawn next, and its ground, once, under the game's pools.
void GroundLayer(s32 layer);
void DrawGround();
// In MapRenderer::RenderBlockAt, after a whole block's faces: the blood on its walls.
void DrawWalls(s32 x, s32 y, s32 z);
// With the game (PortEffects::EndGame).
void Reset();
} // namespace PortGore
