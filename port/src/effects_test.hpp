// A scripted scene for the captures of the drawn effects (BLOOD SKIDS and on), for runs nobody watches:
//   GTA2_FX_TEST=<tick>:<command>[:<number>...],...
//     tp:x:y           the player (or the car driven) to that place on the ground
//     car:x:y:angle[:model[:colour + 1]]    a car there (angle in degrees)
//     kill:x:y         a ped there, killed at once: a pool of blood
//     ped:x:y[:health] a ped there
//     shoot:x:y:angle:model   a bullet of that object model from there, the player's (265 a pistol's, 192 a shotgun's)
//     blast:x:y        a grenade's explosion there
//     health:n         the player's health
// (ped, shoot and blast at the player's height)
//     push:speed       the player's car set moving where it points, in blocks a tick
//     siren            the siren and roof lights of the car in use switched on or off
//     find:w:h         logs the flat stretches of road that big
//     where            logs the player's place, and its car's wheels sliding
// Ticks count from the level's start. Without the variable nothing here runs.
#pragma once

namespace PortEffectsTest
{
// Once a game tick (ParticleManager::ParticlesService).
void Tick();
} // namespace PortEffectsTest
