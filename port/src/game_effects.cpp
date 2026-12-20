#include "game_effects.hpp"
#include "blood_effects.hpp"
#include "fire_smoke.hpp"
#include "gun_fx.hpp"
#include "heat_haze.hpp"
#include "lights.hpp"
#include "shot_flash.hpp"
#include "wet_blood.hpp"

namespace PortEffects
{
void EndGame()
{
    PortGunFx::Reset();
    PortShotFlash::Clear();
    PortFireSmoke::Reset();
    PortHeatHaze::Reset();
    PortLights::Reset();
    PortBloodEffects::Reset();
    PortWetBlood::Reset();
}
} // namespace PortEffects
