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
// SHADOWS FOLLOW SUN. A top-down sprite has no 3D shape, so its sun shadow is its outline stretched away from the sun
// from its own sun-side edge: the shadow begins under the body (no gap at any hour) and reaches as far beyond it as a
// standing body of the sprite's kind would cast, its own height / tan(elevation) (a ped standing, a car a low box,
// any other object lower still), at most kSunMaxLength blocks. It fades and softens toward the tip, and takes away
// the sun's share of the light (gl_sun_strength), as the buildings' shade does. With Daylight() falling it blends
// back into the night's shadow (moved +x +y, 0xA0), which is unchanged.
const f32 kPedHeight = 0.3f;
const f32 kCarHeight = 0.2f;
const f32 kObjectHeight = 0.12f;
const f32 kSunMaxLength = 1.5f;
const f32 kSunTipAlpha = 0.45f;   // the tip's opacity, of the shadow's at the body
const f32 kSunTipBlur = 3.0f;     // more texels of blur at the tip, per block of length
const f32 kSunMaxBlur = 7.5f;     // the blur radius fits the vertex colour's byte (texels * 32)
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
    const f32 blur = kBlur + height * kBlurPerHeight;
    f32 sun[3] = {0.0f, 0.0f, 1.0f};
    f32 strength = 0.0f;
    f32 day = PortDayNight::SpriteSun(sun, &strength);
    if (day > 0.0f)
    {
        // In a building's shade (SUN SHADOWS) the sun casts nothing: the night's contact shadow stays.
        day *= PortAmbientOcclusion::SunLight(pSprite->mXy.x.ToFloat(), pSprite->mXy.y.ToFloat(), ground.ToFloat() + kContact, sun);
    }
    const f32 flat = sqrtf(sun[0] * sun[0] + sun[1] * sun[1]);
    day = flat > 1e-4f ? day : 0.0f;

    // The sun's shadow, in the ground's plane: away from the sun (dir), moved by the sprite's height above the ground
    // and stretched by its own, each corner by where it lies along dir (0 at the sun-side edge, 1 at the far one).
    f32 dir[2] = {0.0f, 0.0f};
    f32 shift = 0.0f, stretch = 0.0f, lo = 0.0f, span = 1.0f;
    if (day > 0.0f)
    {
        dir[0] = -sun[0] / flat;
        dir[1] = -sun[1] / flat;
        const f32 slope = flat / sun[2];
        const f32 own = pSprite->mSpriteTypeEnum == sprite_types_enum::ped_3 ? kPedHeight
                      : (pSprite->mSpriteTypeEnum == sprite_types_enum::car_2 ? kCarHeight : kObjectHeight);
        shift = height * slope;
        shift = kOffset + (shift > kSunMaxLength ? kSunMaxLength : shift);
        stretch = own * slope;
        stretch = stretch > kSunMaxLength ? kSunMaxLength : stretch;
        f32 hi = lo = gSpriteVerts[4].x * dir[0] + gSpriteVerts[4].y * dir[1];
        for (s32 i = 5; i < 8; i++)
        {
            const f32 p = gSpriteVerts[i].x * dir[0] + gSpriteVerts[i].y * dir[1];
            lo = p < lo ? p : lo;
            hi = p > hi ? p : hi;
        }
        span = hi - lo > 1e-4f ? hi - lo : 1.0f;
    }
    const f32 nightAlpha = kAlpha;
    const f32 sunAlpha = 255.0f * strength;

    // The sprite's corners moved onto the ground, projected as Sprite::Draw does.
    const Camera* pCam = gViewCamera;
    const f32 scale = pCam->mScreenScale.x.ToFloat();
    Vert verts[8];
    for (s32 i = 0; i < 4; i++)
    {
        Vert& world = verts[i + 4];
        world = gSpriteVerts[i + 4];
        f32 a = nightAlpha;
        f32 b = blur;
        if (day > 0.0f)
        {
            const f32 t = ((world.x * dir[0] + world.y * dir[1]) - lo) / span;
            const f32 along = shift + t * stretch;
            const f32 tipAlpha = sunAlpha * (1.0f + (kSunTipAlpha - 1.0f) * t);
            f32 sunBlur = blur + kSunTipBlur * stretch * t;
            sunBlur = sunBlur > kSunMaxBlur ? kSunMaxBlur : sunBlur;
            world.x += offset + (dir[0] * along - offset) * day;
            world.y += offset + (dir[1] * along - offset) * day;
            a += (tipAlpha - a) * day;
            b += (sunBlur - b) * day;
        }
        else
        {
            world.x += offset;
            world.y += offset;
        }
        world.z -= height;
        Vert& v = verts[i];
        v = gSpriteVerts[i];
        v.z = 1.0f / (pCam->mCurPos.mZ.ToFloat() + 8.0f - world.z);
        v.x = scale * (world.x - pCam->mCurPos.mX.ToFloat()) * v.z + static_cast<u32>(pCam->mScreenPxCenterX);
        v.y = scale * (world.y - pCam->mCurPos.mY.ToFloat()) * v.z + static_cast<u32>(pCam->mScreenPxCenterY);
        v.diff = (static_cast<u32>(a + 0.5f) << 24) | (static_cast<u32>(b * 32.0f) << 16);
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
