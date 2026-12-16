// Modified for nyc1999 (2026-12-17).
#include "shadows.hpp"
#include "Camera.hpp"
#include "ambient_occlusion.hpp"
#include "day_night.hpp"
#include "Function.hpp"
#include "Globals.hpp"
#include "gbh_graphics.hpp"
#include "map_0x370.hpp"
#include "sprite.hpp"
#include "twin_stick.hpp"
#include <math.h>

#if defined(GTA2_PORT_SDL)
bool port_SoftShadows();
#endif
EXTERN_GLOBAL_ARRAY(Vert, gSpriteVerts, 8);

namespace PortShadows
{
namespace
{
// In blocks: the original's 5 pixels of the 640 wide layout at the camera's resting height over a street.
const f32 kOffset = 1.0f / 16;
// The sun's slope: offset per block of height above the ground.
const f32 kOffsetPerHeight = 0.25f;
// Blur radius in texels, wider for a sprite above the ground.
const f32 kBlur = 1.0f;
const f32 kBlurPerHeight = 2.0f;
const f32 kMaxHeight = 2.0f;
// The ground is probed this far above the sprite: drawn between two steps, a sprite on a slope can sit just
// under its surface, and the ground below that is a block lower. Heights under kContact count as none.
const Fix16 kProbe = Fix16(0x800, 0);
const f32 kContact = 1.0f / 16;
// The game's shadow flags, and the renderer's soft shadow (gbh_api.cpp FLAG_SOFT_SHADOW).
const s32 kShadowFlags = 0x2180;
const s32 kSoftShadowFlag = 0x40000000;
// SHADOWS FOLLOW SUN: the sprite's own height for the sun's slope, so a shadow on the ground lengthens as the sun
// sinks (kept small: the shadow is the sprite moved, not stretched, and comes away from it when moved far); the
// longest the height part gets, in blocks; the shadow's opacity in full sun, faded with Daylight() to the night's
// (and the setting off's) 0xA0.
const f32 kSunStand = 1.0f / 16;
const f32 kSunMaxOffset = 1.5f;
const f32 kSunAlpha = 0xB0;
const f32 kAlpha = 0xA0;
} // namespace

bool Draw(Sprite* pSprite, STexture* pTexture)
{
#if defined(GTA2_PORT_SDL)
    if (!port_SoftShadows())
    {
        return false;
    }
    const Fix16 ground = gMap_0x370->GetGroundZBelowCoord(pSprite->mXy.x, pSprite->mXy.y, pSprite->mZpos + kProbe);
    f32 height = (pSprite->mZpos - ground).ToFloat() - kContact;
    height = height < 0.0f ? 0.0f : (height > kMaxHeight ? kMaxHeight : height);
    const f32 offset = kOffset + height * kOffsetPerHeight;
    f32 offsetX = offset;
    f32 offsetY = offset;
    u32 alpha = static_cast<u32>(kAlpha);
    f32 sun[3] = {0.0f, 0.0f, 1.0f};
    f32 day = PortDayNight::SpriteSun(sun);
    if (day > 0.0f)
    {
        // In a building's shade (SUN SHADOWS) the sun casts nothing: the night's contact shadow stays.
        day *= PortAmbientOcclusion::SunLight(pSprite->mXy.x.ToFloat(), pSprite->mXy.y.ToFloat(), ground.ToFloat() + kContact, sun);
    }
    const f32 flat = sqrtf(sun[0] * sun[0] + sun[1] * sun[1]);
    if (day > 0.0f && flat > 1e-4f)
    {
        // Away from the sun, the contact offset turned the same way; blended with the night's as the day fades.
        f32 length = (height + kSunStand) * flat / sun[2];
        length = kOffset + (length > kSunMaxOffset ? kSunMaxOffset : length);
        offsetX += (-sun[0] / flat * length - offsetX) * day;
        offsetY += (-sun[1] / flat * length - offsetY) * day;
        alpha = static_cast<u32>(kAlpha + (kSunAlpha - kAlpha) * day + 0.5f);
    }
    const u32 blur = static_cast<u32>((kBlur + height * kBlurPerHeight) * 32.0f);

    // The sprite's corners moved down and right onto the ground, projected as Sprite::Draw does.
    const Camera* pCam = gViewCamera;
    const f32 scale = pCam->mScreenScale.x.ToFloat();
    Vert verts[8];
    for (s32 i = 0; i < 4; i++)
    {
        Vert& world = verts[i + 4];
        world = gSpriteVerts[i + 4];
        world.x += offsetX;
        world.y += offsetY;
        world.z -= height;
        Vert& v = verts[i];
        v = gSpriteVerts[i];
        v.z = 1.0f / (pCam->mCurPos.mZ.ToFloat() + 8.0f - world.z);
        v.x = scale * (world.x - pCam->mCurPos.mX.ToFloat()) * v.z + static_cast<u32>(pCam->mScreenPxCenterX);
        v.y = scale * (world.y - pCam->mCurPos.mY.ToFloat()) * v.z + static_cast<u32>(pCam->mScreenPxCenterY);
        v.diff = (alpha << 24) | (blur << 16);
    }
    if (!PortTwinStick::DrawLegs(pSprite, pTexture, kShadowFlags | kSoftShadowFlag, verts, 8))
    {
        pgbh_DrawQuad(kShadowFlags | kSoftShadowFlag, pTexture, verts, 255);
    }
    return true;
#else
    return false;
#endif
}
} // namespace PortShadows
