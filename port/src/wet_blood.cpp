#include "wet_blood.hpp"
#include "ObjectDefinitions.hpp"
#include "enums.hpp"
#include "frame_loop.hpp"
#include "net_hooks.hpp"
#include "settings.hpp"
#include "sprite.hpp"
#include <math.h>

#if defined(GTA2_PORT_SDL)
void port_SetWetScale(float wetness, float dryness);
#endif

namespace PortWetBlood
{
namespace
{
// The pool's frames from mDef112BaseSpriteIdx (ParticleManager::SpawnBlood, Particle_4C::UpdateStaticAnim_state_39).
const s32 kFirstFrame = 191, kLastFrame = 196;
const s32 kMaxPools = 32;
const f64 kPoolSeconds = 800 / 30.0; // its particle's 800 ticks
// Blood is wet for kWetSeconds, matte kMatteSeconds later, and darkens over all its stay; a pool the port did not see is
// matte and half dry.
const f64 kWetSeconds = 1.0, kMatteSeconds = 4.0;
// A tyre track is dry by the time its marks start to thin out (blood_effects.cpp's kMarkSeconds).
const f64 kTrackSeconds = 20.0;
// Frames 1..3 of the medium skid objects, the ones with a wet mask (scripts/build_wet_blood.py): the port's red tracks
// use them, and so do the game's own skids of other colours, which must stay matte.
const s32 kFirstSkidFrame = 1, kLastSkidFrame = 3;

struct Pool
{
    f32 mX, mY;
    f64 mBorn;
};
Pool sPools[kMaxPools];
s32 sNext;

f32 Smooth(f64 t)
{
    const f32 u = t < 0.0 ? 0.0f : t > 1.0 ? 1.0f : static_cast<f32>(t);
    return u * u * (3.0f - 2.0f * u);
}

void Aged(f64 age, f64 stay)
{
#if defined(GTA2_PORT_SDL)
    if (PortSettings::WetBlood())
    {
        port_SetWetScale(1.0f - Smooth((age - kWetSeconds) / kMatteSeconds), Smooth(age / stay));
    }
#endif
}
} // namespace

void Reset()
{
    for (s32 i = 0; i < kMaxPools; i++)
    {
        sPools[i] = {};
    }
    sNext = 0;
}

void Pool(Fix16 x, Fix16 y)
{
    if (!PortSettings::WetBlood() || gPortNoDraw)
    {
        return;
    }
    const f64 now = PortFrameLoop::WorldSeconds();
    // A network client's resimulated tick brings it again.
    for (s32 i = 0; i < kMaxPools; i++)
    {
        if (fabsf(sPools[i].mX - x.ToFloat()) < 0.05f && fabsf(sPools[i].mY - y.ToFloat()) < 0.05f && now - sPools[i].mBorn < kPoolSeconds)
        {
            return;
        }
    }
    sPools[sNext].mX = x.ToFloat();
    sPools[sNext].mY = y.ToFloat();
    sPools[sNext].mBorn = now;
    sNext = (sNext + 1) % kMaxPools;
}

void Begin(const Sprite* pSprite)
{
#if defined(GTA2_PORT_SDL)
    if (!gObjectDefinitions || !PortSettings::WetBlood())
    {
        return;
    }
    if (pSprite->mSpriteTypeEnum == sprite_types_enum::code_obj1_4)
    {
        // The game's own skid marks share the tracks' frames, so their wet mask: none of it shows.
        const s32 skid = pSprite->mTypeSpriteIdx -
            gObjectDefinitions->GetObjectDefinition(objects::medium_red_skid_121)->mBaseSpriteIdx;
        if (skid >= kFirstSkidFrame && skid <= kLastSkidFrame)
        {
            port_SetWetScale(0.0f, -1.0f);
        }
        return;
    }
    if (pSprite->mSpriteTypeEnum != sprite_types_enum::code_obj2_8)
    {
        return;
    }
    const s32 frame = pSprite->mTypeSpriteIdx - gObjectDefinitions->mDef112BaseSpriteIdx;
    if (frame < kFirstFrame || frame > kLastFrame)
    {
        return;
    }
    const f64 now = PortFrameLoop::WorldSeconds();
    const f32 x = pSprite->mXy.x.ToFloat(), y = pSprite->mXy.y.ToFloat();
    for (s32 i = 0; i < kMaxPools; i++)
    {
        const f64 age = now - sPools[i].mBorn;
        if (age >= 0.0 && age < kPoolSeconds && fabsf(sPools[i].mX - x) < 0.05f && fabsf(sPools[i].mY - y) < 0.05f)
        {
            Aged(age, kPoolSeconds);
            return;
        }
    }
    port_SetWetScale(0.0f, 0.5f);
#endif
}

void End()
{
#if defined(GTA2_PORT_SDL)
    port_SetWetScale(-1.0f, 0.0f);
#endif
}

void Body(f64 age)
{
    Aged(age, kPoolSeconds);
}

void Track(f64 age)
{
    Aged(age, kTrackSeconds);
}

u32 Mark(f64 age)
{
#if defined(GTA2_PORT_SDL)
    if (PortSettings::WetBlood())
    {
        port_SetWetScale(1.0f - Smooth((age - kWetSeconds) / kMatteSeconds), 0.0f);
        // What the shader's dry colour (uBloodDry) comes to on the mean colour of the game's pool frames.
        const f32 dry = Smooth(age / kTrackSeconds);
        const u32 r = static_cast<u32>(255.0f * (1.0f - 0.48f * dry));
        const u32 g = static_cast<u32>(255.0f * (1.0f - 0.29f * dry));
        const u32 b = static_cast<u32>(255.0f * (1.0f - 0.14f * dry));
        return r << 16 | g << 8 | b;
    }
#endif
    return 0xFFFFFF;
}
} // namespace PortWetBlood
