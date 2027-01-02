// SPORTS CARS (Y2K Madness P24): twenty extra car models, 88 to 107, a pack of ten in each district's style. Their sprites
// follow the style's last sprite, their handling is data\sports.gci, and they join the traffic only with the setting on.
#pragma once

#include "types.hpp"

class ModelPhysics;

namespace PortSports
{
const s32 kFirstModel = 88; // 87 is car_model_enum::none
const s32 kModels = 20;

// The model whose sounds this one borrows: an original sports car for the twenty, itself for every other.
s32 SoundModel(s32 model);
// The same for the police radio's description, which knows fewer models: a sports car whose donor it lacks takes one it has.
s32 RadioModel(s32 model);

// The style's cars below kFirstModel: the records data\nyc.gci has to hold.
u32 BaseCarCount();
// Reads data\sports.gci, when the style has any of the twenty, into the table of physics by model.
void LoadPhysics(ModelPhysics** pByModel);
void ConvertMass();
void FreePhysics();

// With the level's traffic lists: the district's pack, shuffled.
void Reset();
// The car the traffic chose, of the good (or else average) category: it, or a sports car in its place.
s32 Traffic(s32 model, bool bGood, s32 suppressed);
// A car of the traffic is on the road: if a sports car, its turn in the round is taken.
void Spawned(s32 model);
} // namespace PortSports
