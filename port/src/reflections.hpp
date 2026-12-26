// REFLECTIONS set to FULL (P22): what cars mirror around them. For each column of the map and eight directions, how high
// the buildings within three blocks rise as seen from its ground, and the mean colour and glow of the walls that face it;
// handed to the renderer once per level. Purely visual: reads the map, writes nothing the simulation reads.
#pragma once

namespace PortReflections
{
// Once per drawn frame, before the map: the hour's skies, and the walls of a new map.
void Update();
} // namespace PortReflections
