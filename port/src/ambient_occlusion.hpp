// Modified for nyc1999 (2026-12-17).
// Ambient occlusion from the map's blocks: how much of each block is solid, handed to the renderer, which
// darkens the ambient light in corners and at the foot of walls (AMBIENT OCCLUSION setting).
#pragma once

#include "types.hpp"

namespace PortAmbientOcclusion
{
// Once per drawn frame, before the map: builds the volume for a new map and keeps it in step with block changes.
void Update();

// SUN SHADOWS: how much of the sun reaches the point (x, y, z in blocks), 1 in the sun, 0 in a building's shade, as the
// renderer's shadow has it; 1 while SUN SHADOWS has no volume. pSun: the unit vector toward the sun.
f32 SunLight(f32 x, f32 y, f32 z, const f32* pSun);
} // namespace PortAmbientOcclusion
