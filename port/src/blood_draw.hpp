// What the port's blood on the ground and walls is drawn with (blood_effects.cpp, gore.cpp).
#pragma once

#include "Camera.hpp"
#include "gbh_graphics.hpp"
#include "gtx_0x106C.hpp"
#include "types.hpp"
#include <math.h>

namespace PortBloodDraw
{
inline const sprite_index* SpriteIndex(s32 type, s16 idx)
{
    return gGtx_0x106C->get_sprite_index(gGtx_0x106C->GetSpriteTrueIndex(type, idx));
}

// The map's layer whose sprites a point at z is drawn with (a sprite at z is in the pass of z's whole part).
inline s32 Layer(f32 z)
{
    return static_cast<s32>(z) < 7 ? static_cast<s32>(z) : 7;
}

// The camera's projection, as the game projects a sprite's corner.
struct View
{
    f32 mScale, mX, mY, mZ, mCentreX, mCentreY, mW, mH;
};

inline View CameraView(const Camera* pCam)
{
    const View view = {pCam->mScreenScale.x.ToFloat(),
                       pCam->mCurPos.mX.ToFloat(),
                       pCam->mCurPos.mY.ToFloat(),
                       pCam->mCurPos.mZ.ToFloat(),
                       static_cast<f32>(pCam->mScreenPxCenterX),
                       static_cast<f32>(pCam->mScreenPxCenterY),
                       static_cast<f32>(pCam->mScreenPxWidth),
                       static_cast<f32>(pCam->mScreenPxHeight)};
    return view;
}

inline f32 Rhw(const View& v, f32 z)
{
    return 1.0f / (v.mZ + (8.0f - z));
}

// A ground point at rhw: the screen's in out, the world's in out[4].
inline void GroundVert(const View& v, f32 rhw, f32 wx, f32 wy, f32 z, Vert* out)
{
    out->x = v.mScale * (wx - v.mX) * rhw + v.mCentreX;
    out->y = v.mScale * (wy - v.mY) * rhw + v.mCentreY;
    out->z = rhw;
    out->w = rhw;
    out->spec = 0;
    out[4] = *out;
    out[4].x = wx;
    out[4].y = wy;
    out[4].z = z;
}

// Off the screen by more than a block, for a mark, print or stain whose quads are all within a block of (x, y).
inline bool OffScreen(const View& v, f32 rhw, f32 x, f32 y)
{
    const f32 sx = v.mScale * (x - v.mX) * rhw + v.mCentreX, sy = v.mScale * (y - v.mY) * rhw + v.mCentreY;
    const f32 block = fabsf(v.mScale * rhw);
    return sx < -block || sx > v.mW + block || sy < -block || sy > v.mH + block;
}
} // namespace PortBloodDraw
