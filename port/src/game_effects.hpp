// The port's effects keep game objects and data of the game's style between frames: all dropped with the game.
#pragma once

namespace PortEffects
{
// In Game::~Game, before its sprites, cars and style are freed.
void EndGame();
} // namespace PortEffects
