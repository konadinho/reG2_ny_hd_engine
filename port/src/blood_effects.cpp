#include "blood_effects.hpp"
#include "glass.hpp"
#include "blood_draw.hpp"
#include "Camera.hpp"
#include "Car.hpp"
#include "CarInfoTable.hpp"
#include "CarPhysics.hpp"
#include "ObjectDefinitions.hpp"
#include "Ped.hpp"
#include "TextureCache.hpp"
#include "char.hpp"
#include "debug.hpp"
#include "enums.hpp"
#include "frame_loop.hpp"
#include "gbh_graphics.hpp"
#include "gore.hpp"
#include "gtx_0x106C.hpp"
#include "map_0x370.hpp"
#include "net_hooks.hpp"
#include "settings.hpp"
#include "sprite.hpp"
#include "wet_blood.hpp"
#include <math.h>
#include <string.h>

#if defined(GTA2_PORT_SDL)
bool port_HiresTexturesEnabled();
void port_DrawParticles(s32 slot, s32 width, s32 height, const u32* pRgba, u32 version, const f32* pCorners, const u32* pColours,
                        s32 count, bool additive);
#endif

namespace PortBloodEffects
{
using namespace PortBloodDraw;

namespace
{
// A splatter on the edge of the car the ped hit, a few drops thrown in from it: # a drop, the hit edge the top row.
const s32 kShapeW = 7, kShapeH = 7;
const char* const kShapes[] = {".####.."
                               "######."
                               ".####.#"
                               "..##..."
                               "..#..#."
                               "......."
                               "...#...",
                               "..###.."
                               ".#####."
                               "#.###.."
                               "..##..."
                               ".#.#..."
                               "...#..."
                               ".......",
                               ".#####."
                               "######."
                               ".##.##."
                               "..#..#."
                               "....#.."
                               "......."
                               "..#...."};
// The game's reds, dark to light: the blood pool's darkest (ParticleManager::SpawnBlood's last frame, from
// mDef112BaseSpriteIdx) and the blood splat's (code object sprite 4), the same in every style. A drop takes the one of
// the car's paint under it, so that it keeps the pre-rendered car's shading and highlights.
struct Red
{
    s16 mSprite; // < 0: the pool's
    u8 mColour;
};
const Red kReds[] = {{-1, 50}, {4, 44}, {4, 42}, {4, 41}, {4, 37}, {4, 35}};
const s32 kNumReds = sizeof(kReds) / sizeof(kReds[0]);
const s16 kPoolSprite = 191 + 5;
const s32 kBaseRed = 1, kLightStep = 32; // the paint's average shade, and a red lighter or darker every kLightStep
const u32 kAlpha = 0xB0; // drawn as a translucent sprite (Sprite::ComputeDrawFlags): the paint shows through
// A car's drops: a splatter adds those not there yet, past kMaxDrops over the oldest ones, so old blood wears off a
// drop at a time while new blood always shows.
const s32 kMaxDrops = 96;
const s32 kMaxCars = 32; // past them the car hit the longest ago is cleaned
const f64 kSamePed = 1.0; // seconds: the same ped hit again by the same car (or a network client's resimulated tick)
// A hit that leaves blood: hard enough to kill outright (Char::HandleCarImpact), a player from 0.3, any other ped from
// 0.2; a slower one, even one the game kills by, leaves none.
const s32 kHard = 0xCCC, kHardOnPlayer = 0x1333;

struct Splat
{
    u8 mShape;
    u8 mTurn; // quarter turns, then 4 more for mirrored
    u8 mX, mY; // its top left texel on the car's sprite
};

struct Drop
{
    u8 mX, mY; // the car's texel
    u8 mRed; // its kReds
};

struct Bloody
{
    const Car* mpCar;
    s16 mInstanceId;
    s16 mCarSprite; // the car's when hit: a wreck's is another
    u32 mLastPed;
    f64 mLastHit;
    s32 mHits;
    s32 mNumDrops;
    s32 mNextDrop; // the oldest, once full
    Drop mDrops[kMaxDrops];
};

Bloody sCars[kMaxCars];

bool Same(const Bloody& b, const Car* pCar)
{
    return b.mpCar == pCar && b.mInstanceId == pCar->mCarSprite->mInstanceId && b.mCarSprite == pCar->mCarSprite->mTypeSpriteIdx;
}

// A drop at (x, y) of a splat as turned (its shape square).
bool Pixel(const Splat& s, s32 x, s32 y)
{
    s32 tx = x, ty = y;
    switch (s.mTurn & 3)
    {
        case 1:
            tx = kShapeW - 1 - y;
            ty = x;
            break;
        case 2:
            tx = kShapeW - 1 - x;
            ty = kShapeH - 1 - y;
            break;
        case 3:
            tx = y;
            ty = kShapeH - 1 - x;
            break;
    }
    if (s.mTurn & 4)
    {
        tx = kShapeW - 1 - tx;
    }
    const char c = kShapes[s.mShape][ty * kShapeW + tx];
    return c == '#';
}

// Every drop on the car's paint, not on the road beside it.
bool Fits(const sprite_index* pCar, const Splat& s)
{
    if (s.mX + kShapeW > pCar->mWidth || s.mY + kShapeH > pCar->mHeight)
    {
        return false;
    }
    for (s32 y = 0; y < kShapeH; y++)
    {
        for (s32 x = 0; x < kShapeW; x++)
        {
            if (Pixel(s, x, y) && !pCar->mpData[(s.mY + y) * 256 + s.mX + x])
            {
                return false;
            }
        }
    }
    return true;
}

// Where the ped was hit, then a texel at a time toward the car's middle, the first place the splat fits.
bool Place(const sprite_index* pCar, s32 hitX, s32 hitY, Splat* pSplat)
{
    const s32 x0 = hitX - kShapeW / 2, y0 = hitY - kShapeH / 2;
    const s32 dx = (pCar->mWidth - kShapeW) / 2 - x0, dy = (pCar->mHeight - kShapeH) / 2 - y0;
    const s32 adx = dx < 0 ? -dx : dx, ady = dy < 0 ? -dy : dy;
    const s32 steps = adx > ady ? adx : ady;
    for (s32 i = 0; i <= steps; i++)
    {
        const s32 x = steps ? x0 + dx * i / steps : x0;
        const s32 y = steps ? y0 + dy * i / steps : y0;
        if (x < 0 || y < 0)
        {
            continue;
        }
        pSplat->mX = static_cast<u8>(x);
        pSplat->mY = static_cast<u8>(y);
        if (Fits(pCar, *pSplat))
        {
            return true;
        }
    }
    return false;
}

// Tyres through a pool of blood (a dead ped's, ParticleManager::SpawnBlood, as long as the game shows it) leave a short
// red track: the game's own medium red skid (the skid objects of a surface 1 no surface has), laid end to end, its frames
// from the second (a tyre carries little blood) to a few drops as it runs dry.
const s32 kRedSkid = objects::medium_red_skid_121;
const s32 kRedSkidSmall = objects::small_red_skid_118;
// The limits with BLOOD SKIDS; without it the first kPlainPools, kPlainMarks and kPlainTyres.
const s32 kMaxPools = 64, kPlainPools = 32;
const f64 kPoolSeconds = 800 / 30.0; // its particle's 800 ticks
const f32 kTrack = 0.75f; // blocks of track a wheel leaves
const f32 kMark = 0.25f; // the skid's length, 16 texels
const s32 kMaxMarks = 2048, kPlainMarks = 256;
const f64 kMarkSeconds = 20.0, kDrySeconds = 2.0; // a mark stays, then dries a frame every kDrySeconds
const s32 kMaxTyres = 32, kPlainTyres = 16;
const u32 kTrackAlpha = 0x90, kSkidTrackAlpha = 0xF0; // the second with BLOOD SKIDS: dark asphalt swallows the first
const f32 kSkidTrackWidth = 1.3f; // blood is pressed out beside the tyre
// BLOOD SKIDS: a tyre full of blood leaves kFullTrack blocks of it, rolling or sliding. The edge of a pool leaves it
// kTouchLoad full; kSoak blocks through one, or kSoakSeconds standing in it, fill it.
const f32 kFullTrack = 8.0f;
const f32 kTouchLoad = 0.35f;
const f32 kSplatterLoad = 0.25f; // from a splatter of GORE LEVEL's
const f32 kRunOverLoad = 0.6f; // from a ped it ran over
const f32 kSoak = 0.4f, kSoakSeconds = 1.0f;
const f32 kDenseMark = 0.125f; // its marks half over each other, so that no seam shows between them
const f32 kSmallMark = 1.0f / 16.0f; // the small skid's length: what a slide leaves short of a whole mark
const u32 kPrintAlpha = 0xB0;

struct BloodPool
{
    f32 mX, mY;
    f64 mBorn;
};

struct Mark
{
    f32 mX, mY, mZ, mAngle; // its middle, and its length's angle on the ground
    s32 mFrame; // 0 a tyre full of blood, 1 fresh to 3 drops
    bool mSmall; // the small red skid, else the medium one
    f64 mBorn;
};

struct Tyres
{
    const Car* mpCar;
    s16 mInstanceId;
    f32 mX[4], mY[4]; // each wheel at its last mark
    f32 mLeft[4]; // blocks of track it still has, rolling
    f32 mFull[4]; // what it had when it left the pool: the marks thin out from there
    bool mSliding[4];
    f32 mWasX[4], mWasY[4]; // each wheel when last drawn
    f64 mSeen;
};

BloodPool sPools[kMaxPools];
s32 sNextPool;
Mark sMarks[kMaxMarks];
s32 sNextMark;
// The layers with marks, prints or stains still to draw, a bit each.
u32 sLayersUsed;

Tyres sTyres[kMaxTyres];

// The car's wheels on the ground, as CarPhysics::UpdateWheelSkidEffects lays its skids: rear left, rear right, front
// right, front left.
void Wheels(const Car* pCar, const Sprite* pSprite, f32* pX, f32* pY)
{
    const CarInfo_2C* pInfo = gCarInfo_808->GetInfoAtIdx(const_cast<Car*>(pCar)->GetCarModelForPhysics());
    const Fix16 hw = pCar->GetCarWidth() * Fix16(7) / Fix16(16);
    const Fix16 rear = pCar->ApplyScale(pInfo->mRearWheelOffset), front = pCar->ApplyScale(pInfo->mFrontWheelOffset);
    const Fix16 xs[4] = {-hw, hw, hw, -hw};
    const Fix16 ys[4] = {rear, rear, front, front};
    for (s32 i = 0; i < 4; i++)
    {
        Fix16_Point p(xs[i], ys[i]);
        p.RotateByAngle(pSprite->mRotation);
        pX[i] = (pSprite->mXy.x + p.x).ToFloat();
        pY[i] = (pSprite->mXy.y + p.y).ToFloat();
    }
}

// A red pixel of the pool once spread out, its last frame (Particle_4C::UpdateStaticAnim_state_39: a frame every 4
// ticks, unturned, centred on it): the car that kills the ped is long past it.
bool InPool(const BloodPool& p, f64 age, f32 x, f32 y)
{
    // GORE LEVEL draws a pool of its own there, larger.
    if (PortSettings::BloodSkids() && PortGore::PoolAt(p.mX, p.mY, x, y))
    {
        return true;
    }
    const s32 frame = 5;
    if (age < frame * 4 / 30.0)
    {
        return false;
    }
    const sprite_index* pIndex =
        SpriteIndex(sprite_types_enum::code_obj2_8, static_cast<s16>(gObjectDefinitions->mDef112BaseSpriteIdx + 191 + frame));
    const s32 tx = static_cast<s32>(floorf((x - p.mX) * 64.0f + pIndex->mWidth / 2.0f));
    const s32 ty = static_cast<s32>(floorf((y - p.mY) * 64.0f + pIndex->mHeight / 2.0f));
    return tx >= 0 && tx < pIndex->mWidth && ty >= 0 && ty < pIndex->mHeight && pIndex->mpData[ty * 256 + tx] != 0;
}

s32 MaxPools()
{
    return PortSettings::BloodSkids() ? kMaxPools : kPlainPools;
}

// A mark in place of the oldest one.
void LayMark(f32 x, f32 y, f32 z, f32 angle, s32 frame, bool small)
{
    const s32 max = PortSettings::BloodSkids() ? kMaxMarks : kPlainMarks;
    Mark& m = sMarks[sNextMark % max];
    sNextMark = (sNextMark + 1) % max;
    m.mX = x;
    m.mY = y;
    m.mZ = z;
    sLayersUsed |= 1u << Layer(z);
    m.mAngle = angle;
    m.mFrame = frame;
    m.mSmall = small;
    m.mBorn = PortFrameLoop::WorldSeconds();
}

// A mark's frame, by how much of the blood it left the pool with a wheel still has. With BLOOD SKIDS a tyre more than
// half full starts with the solid frame the tracks do without otherwise.
s32 Frame(f32 left, f32 full, bool skids)
{
    const s32 frames = skids && full > kFullTrack * 0.5f ? 4 : 3;
    return 4 - frames + static_cast<s32>((full - left) * frames / full);
}

// Whether the game lays a skid under the wheel (CarPhysics::UpdateWheelSkidEffects, in the order of Wheels): it keeps
// the wheel's last place while it does. On water it lays a white one whether the wheel slides or not.
bool Sliding(const Car* pCar, s32 wheel)
{
    const CarPhysics* p = pCar->mPhysics;
    return p && !p->mLastSkidPos[wheel].IsNull() && p->mSurfaceType != car_surface_type::remapped_water_tile_7 &&
        p->mSurfaceType != car_surface_type::water_surface_8 && p->mSurfaceType != car_surface_type::water_tile_9;
}

// BLOOD SKIDS: a car that runs a ped over has it on its tyres on that side, or on both if it hit it square on. across:
// the ped off the car's middle, -1 to 1 from its left to its right side.
void RunOver(const Car* pCar, const Sprite* pSprite, f32 across)
{
    Tyres* pT = NULL;
    for (s32 i = 0; i < kMaxTyres && !pT; i++)
    {
        if (sTyres[i].mpCar == pCar && sTyres[i].mInstanceId == pSprite->mInstanceId)
        {
            pT = &sTyres[i];
        }
    }
    for (s32 i = 0; i < kMaxTyres && !pT; i++)
    {
        const Tyres& t = sTyres[i];
        if (!t.mpCar || t.mLeft[0] + t.mLeft[1] + t.mLeft[2] + t.mLeft[3] <= 0.0f)
        {
            pT = &sTyres[i];
            memset(pT, 0, sizeof(*pT));
            pT->mpCar = pCar;
            pT->mInstanceId = pSprite->mInstanceId;
        }
    }
    if (!pT)
    {
        return;
    }
    f32 wx[4], wy[4];
    Wheels(pCar, pSprite, wx, wy);
    for (s32 w = 0; w < 4; w++)
    {
        const f32 side = w == 1 || w == 2 ? 1.0f : -1.0f;
        const f32 track = kRunOverLoad * kFullTrack;
        if (side * across > -0.35f && pT->mLeft[w] < track)
        {
            pT->mX[w] = wx[w];
            pT->mY[w] = wy[w];
            pT->mLeft[w] = pT->mFull[w] = track;
        }
    }
}

// The car's wheels that rolled over a pool since the last frame start a track, and those with track left lay a mark
// every kMark blocks.
void LayTracks(const Car* pCar, const Sprite* pSprite)
{
    const f64 now = PortFrameLoop::WorldSeconds();
    const bool skids = PortSettings::BloodSkids();
    const s32 maxTyres = skids ? kMaxTyres : kPlainTyres;
    const f32 cx = pSprite->mXy.x.ToFloat(), cy = pSprite->mXy.y.ToFloat();
    bool nearPool = false;
    for (s32 i = 0; i < kMaxPools && !nearPool; i++)
    {
        nearPool = now - sPools[i].mBorn < kPoolSeconds && fabsf(sPools[i].mX - cx) < 2.0f && fabsf(sPools[i].mY - cy) < 2.0f;
    }
    // GORE LEVEL: a splatter under a wheel leaves it a little blood.
    const bool nearSplatter = skids && PortGore::SplatterNear(cx, cy);
    Tyres* pT = NULL;
    for (s32 i = 0; i < maxTyres && !pT; i++)
    {
        if (sTyres[i].mpCar == pCar && sTyres[i].mInstanceId == pSprite->mInstanceId)
        {
            pT = &sTyres[i];
        }
    }
    f32 wx[4], wy[4];
    if (!pT && (nearPool || nearSplatter))
    {
        // A free one, or one whose tracks are dry
        for (s32 k = 0; k < maxTyres && !pT; k++)
        {
            const Tyres& t = sTyres[k];
            if (!t.mpCar || t.mLeft[0] + t.mLeft[1] + t.mLeft[2] + t.mLeft[3] <= 0.0f)
            {
                pT = &sTyres[k];
            }
        }
        if (pT)
        {
            pT->mpCar = pCar;
            pT->mInstanceId = pSprite->mInstanceId;
            pT->mSeen = 0.0;
            for (s32 k = 0; k < 4; k++)
            {
                pT->mLeft[k] = 0.0f;
                pT->mFull[k] = kTrack;
                pT->mSliding[k] = false;
            }
        }
    }
    if (!pT)
    {
        return;
    }
    Wheels(pCar, pSprite, wx, wy);
    if (now - pT->mSeen > 0.2)
    {
        memcpy(pT->mWasX, wx, sizeof(wx));
        memcpy(pT->mWasY, wy, sizeof(wy));
    }
    const f32 stood = pT->mSeen > 0.0 && now - pT->mSeen < 0.2 ? static_cast<f32>(now - pT->mSeen) : 0.0f;
    pT->mSeen = now;
    for (s32 w = 0; w < 4 && nearPool; w++)
    {
        // Along its way since the last frame, a texel at a time: a fast wheel doesn't jump over a pool.
        const f32 dx = wx[w] - pT->mWasX[w], dy = wy[w] - pT->mWasY[w];
        const s32 steps = fabsf(dx) + fabsf(dy) < 1.0f ? static_cast<s32>((fabsf(dx) + fabsf(dy)) * 64.0f) + 1 : 1;
        // Its track starts at the last point in a pool: over the pool's edge, where it leaves it.
        s32 last = 0;
        s32 first = steps + 1;
        for (s32 i = 0; i < kMaxPools; i++)
        {
            const f64 age = now - sPools[i].mBorn;
            if (age >= kPoolSeconds || fabsf(sPools[i].mX - wx[w]) > 1.0f + fabsf(dx) || fabsf(sPools[i].mY - wy[w]) > 1.0f + fabsf(dy))
            {
                continue;
            }
            for (s32 k = steps; k > last; k--)
            {
                if (InPool(sPools[i], age, wx[w] - dx * (steps - k) / steps, wy[w] - dy * (steps - k) / steps))
                {
                    last = k;
                }
            }
            for (s32 k = 1; k < first && skids && last > 0; k++)
            {
                if (InPool(sPools[i], age, wx[w] - dx * (steps - k) / steps, wy[w] - dy * (steps - k) / steps))
                {
                    first = k;
                }
            }
        }
        if (last > 0)
        {
            const f32 wasLeft = pT->mLeft[w];
            pT->mX[w] = wx[w] - dx * (steps - last) / steps;
            pT->mY[w] = wy[w] - dy * (steps - last) / steps;
            pT->mLeft[w] = kTrack;
            if (skids)
            {
                // More the further through the blood, or the longer in it.
                const f32 through = sqrtf(dx * dx + dy * dy) * (last - first + 1) / steps;
                const f32 had = pT->mFull[w] > 0.0f && wasLeft > 0.0f ? wasLeft / kFullTrack : 0.0f;
                f32 load = (had > kTouchLoad ? had : kTouchLoad) + through / kSoak + stood / kSoakSeconds;
                load = load > 1.0f ? 1.0f : load;
                pT->mLeft[w] = pT->mFull[w] = load * kFullTrack;
            }
        }
    }
    for (s32 w = 0; w < 4 && nearSplatter; w++)
    {
        const f32 track = kSplatterLoad * kFullTrack;
        if (pT->mLeft[w] < track * 0.5f && PortGore::SplatterAt(wx[w], wy[w]))
        {
            pT->mX[w] = wx[w];
            pT->mY[w] = wy[w];
            pT->mLeft[w] = pT->mFull[w] = track;
        }
    }
    for (s32 w = 0; w < 4; w++)
    {
        pT->mWasX[w] = wx[w];
        pT->mWasY[w] = wy[w];
    }
    const f32 z = pSprite->mZpos.ToFloat();
    const f32 step = skids ? kDenseMark : kMark;
    for (s32 w = 0; w < 4; w++)
    {
        const f32 dx = wx[w] - pT->mX[w], dy = wy[w] - pT->mY[w];
        const f32 len = sqrtf(dx * dx + dy * dy);
        const bool wasSliding = pT->mSliding[w];
        const bool sliding = skids && Sliding(pCar, w);
        pT->mSliding[w] = sliding;
        const f32 full = skids ? pT->mFull[w] : kTrack;
        if (pT->mLeft[w] <= 0.0f || (len < step && (!wasSliding || sliding || len < kSmallMark)))
        {
            continue;
        }
        if (len > 1.0f) // a jump (a respawn, a teleport)
        {
            pT->mLeft[w] = 0.0f;
        }
        // Marks end to end along the way, from the last one's end.
        f32 x = pT->mX[w], y = pT->mY[w];
        while (pT->mLeft[w] > 0.0f && (wx[w] - x) * (wx[w] - x) + (wy[w] - y) * (wy[w] - y) >= step * step)
        {
            LayMark(x + dx / len * step * 0.5f, y + dy / len * step * 0.5f, z, atan2f(dy, dx), Frame(pT->mLeft[w], full, skids), false);
            pT->mLeft[w] -= step;
            x += dx / len * step;
            y += dy / len * step;
        }
        // A slide's end, or all of a short one: small marks for what is left of its way.
        while (skids && wasSliding && !sliding && pT->mLeft[w] > 0.0f &&
               (wx[w] - x) * (wx[w] - x) + (wy[w] - y) * (wy[w] - y) >= kSmallMark * kSmallMark)
        {
            LayMark(x + dx / len * kSmallMark * 0.5f, y + dy / len * kSmallMark * 0.5f, z, atan2f(dy, dx),
                    Frame(pT->mLeft[w], full, skids), true);
            pT->mLeft[w] -= kSmallMark;
            x += dx / len * kSmallMark;
            y += dy / len * kSmallMark;
        }
        pT->mX[w] = x;
        pT->mY[w] = y;
    }
}

u32 Hash(u32 a, u32 b)
{
    u32 h = a * 0x9E3779B1u ^ b * 0x85EBCA77u;
    h ^= h >> 15;
    h *= 0x2C1B3C6Du;
    h ^= h >> 13;
    return h;
}
// Peds' feet through a pool of blood leave a few prints: one a footstep, as sound_obj::ProcessPed plays it (frames 1
// and 5 of the walk, run or punch cycle, moving), pointing where it faces (aims), left and right of it.
const s32 kMaxPrints = 256;
const s32 kMaxWalkers = 16;
const s32 kPrintSteps = 4; // steps a wet foot prints
const f32 kFootSide = 2.0f / 64.0f; // a foot off the body's middle
const f32 kStride = 4.0f / 64.0f;
const s32 kFootW = 3, kFootL = 5; // the left shoe's sole and heel, toes on the first row
const char kFoot[] = ".##"
                     "###"
                     "##."
                     "..."
                     "##.";

struct Print
{
    f32 mX, mY, mZ, mAngle; // its middle, and the foot's angle on the ground
    s32 mSide; // 1 the left foot, -1 the right
    s32 mStep; // 0 the first out of the pool
    f64 mBorn;
};

struct Walker
{
    const Char* mpChar;
    s16 mInstanceId;
    s32 mFrame; // the cycle's frame last drawn, -1 not walking
    s32 mLeft; // prints its feet still leave
    f32 mX, mY; // at its last print
    f64 mSeen;
};

// A bullet's blood burst (ParticleManager::EmitBloodBurst, 6 drops of def112 sprite 16 thrown off the ped): one drop
// in 3 by its particle's number leaves a stain where it lands, its sprite's shape broken up and turned to its way.
const s32 kMaxStains = 128;
const s16 kDropSprite = 16;

struct Stain
{
    f32 mX, mY, mZ, mAngle; // where the drop landed, and the angle it flew at
    u32 mId;
    f64 mBorn;
};

Stain sStains[kMaxStains];
s32 sNextStain;
Print sPrints[kMaxPrints];
s32 sNextPrint;
Walker sWalkers[kMaxWalkers];

// Each red's texel in its sprite: a quad's UVs all on one texel's centre take its colour alone.
bool RedTexel(s32 k, STexture** ppTexture, f32* pU, f32* pV)
{
    const s16 sprite =
        kReds[k].mSprite < 0 ? static_cast<s16>(gObjectDefinitions->mDef112BaseSpriteIdx + kPoolSprite) : kReds[k].mSprite;
    const sprite_index* pIndex = SpriteIndex(sprite_types_enum::code_obj2_8, sprite);
    *ppTexture = gTextureCache_15D8->GetSpriteTexture(sprite_types_enum::code_obj2_8, sprite, palette_types_enum::sprites_2, 0);
    for (s32 i = 0; i < pIndex->mWidth * pIndex->mHeight; i++)
    {
        if (pIndex->mpData[(i / pIndex->mWidth) * 256 + i % pIndex->mWidth] == kReds[k].mColour)
        {
            *pU = i % pIndex->mWidth + 0.5f;
            *pV = i / pIndex->mWidth + 0.5f;
            return true;
        }
    }
    return false;
}

} // namespace

void Hit(Car* pCar, Char* pChar, const Fix16_Point& impact)
{
    if (gPortNoDraw || !pCar || !pChar || !pChar->mpPed || !pChar->mSpritePtr || !pCar->mCarSprite || !gGtx_0x106C)
    {
        return;
    }
    Ped* pPed = pChar->mpPed;
    const bool hard = pPed->mInvulnerability <= 0 &&
        impact.GetLength_41E260().mValue >= (pPed->mPedType == ped_type::player_2 && pCar->mPedType != ped_type::player_2 ? kHardOnPlayer : kHard);
    // The ped in the car's sprite, in texels: its offset turned back by the car's angle (SpriteShape's corners).
    const Sprite* pSprite = pCar->mCarSprite;
    const sprite_index* pCarIndex = SpriteIndex(pSprite->mSpriteTypeEnum, pSprite->mTypeSpriteIdx);
    const Fix16 dx = pChar->mSpritePtr->mXy.x - pSprite->mXy.x;
    const Fix16 dy = pChar->mSpritePtr->mXy.y - pSprite->mXy.y;
    const Fix16 sin = Ang16::sine(pSprite->mRotation);
    const Fix16 cos = Ang16::cosine(pSprite->mRotation);
    const s32 hitX = (dx * cos - dy * sin).mValue / 256 + pCarIndex->mWidth / 2; // 64 texels a block
    const s32 hitY = (dx * sin + dy * cos).mValue / 256 + pCarIndex->mHeight / 2;

    // A pedestrian dies of half as hard a hit (Char::HandleCarImpact): enough for the tyres, not for the bodywork.
    const bool kills = hard ||
        (pPed->mInvulnerability <= 0 && pPed->PedTypeIs(ped_type::dummy_3) && impact.GetLength_41E260().mValue >= kHard / 2);
    if (kills && PortSettings::BloodSkids())
    {
        RunOver(pCar, pSprite, (hitX - pCarIndex->mWidth / 2) / (pCarIndex->mWidth * 0.5f));
    }
    if (!hard)
    {
        return;
    }

    const f64 now = PortFrameLoop::WorldSeconds();
    Bloody* pB = NULL;
    Bloody* pOldest = &sCars[0];
    for (s32 i = 0; i < kMaxCars; i++)
    {
        if (Same(sCars[i], pCar))
        {
            pB = &sCars[i];
            break;
        }
        if (!sCars[i].mpCar || (pOldest->mpCar && sCars[i].mLastHit < pOldest->mLastHit))
        {
            pOldest = &sCars[i];
        }
    }
    if (pB && pB->mLastPed == pPed->mId && now - pB->mLastHit < kSamePed)
    {
        return;
    }
    if (!pB)
    {
        pB = pOldest;
        pB->mpCar = pCar;
        pB->mInstanceId = pCar->mCarSprite->mInstanceId;
        pB->mCarSprite = pCar->mCarSprite->mTypeSpriteIdx;
        pB->mHits = 0;
        pB->mNumDrops = 0;
        pB->mNextDrop = 0;
    }
    pB->mLastPed = pPed->mId;
    pB->mLastHit = now;

    // The hit edge on top: the nearest of the four, the drops thrown in from it.
    const s32 ex = hitX - pCarIndex->mWidth / 2, ey = hitY - pCarIndex->mHeight / 2;
    const bool side = (ex < 0 ? -ex : ex) * pCarIndex->mHeight > (ey < 0 ? -ey : ey) * pCarIndex->mWidth;
    const u32 h = Hash(static_cast<u16>(pSprite->mInstanceId), pPed->mId + pB->mHits++);
    Splat splat;
    splat.mShape = static_cast<u8>(h % (sizeof(kShapes) / sizeof(kShapes[0])));
    splat.mTurn = static_cast<u8>((side ? (ex < 0 ? 1 : 3) : (ey < 0 ? 0 : 2)) | (h & 4));
    if (!Place(pCarIndex, hitX, hitY, &splat))
    {
        return;
    }
    // The paint's light under each drop, then the reds around kBaseRed by how much lighter or darker than its average.
    const u8* pPal = gGtx_0x106C->GetPalData(gGtx_0x106C->get_phys_pal(pSprite->GetTruePalette()));
    s32 light[kShapeH][kShapeW];
    s32 sum = 0, n = 0;
    for (s32 y = 0; y < kShapeH; y++)
    {
        for (s32 x = 0; x < kShapeW; x++)
        {
            // BGRA, a page's 64 palettes side by side
            const u8* bgra = pPal + 256 * pCarIndex->mpData[(splat.mY + y) * 256 + splat.mX + x];
            light[y][x] = (bgra[2] * 3 + bgra[1] * 6 + bgra[0]) / 10;
            if (Pixel(splat, x, y))
            {
                sum += light[y][x];
                n++;
            }
        }
    }
    // Its drops not on the car yet.
    for (s32 y = 0; y < kShapeH; y++)
    {
        for (s32 x = 0; x < kShapeW; x++)
        {
            const u8 cx = static_cast<u8>(splat.mX + x), cy = static_cast<u8>(splat.mY + y);
            s32 i = 0;
            while (i < pB->mNumDrops && (pB->mDrops[i].mX != cx || pB->mDrops[i].mY != cy))
            {
                i++;
            }
            if (Pixel(splat, x, y) && i == pB->mNumDrops)
            {
                const s32 d = light[y][x] - sum / n;
                const s32 red = kBaseRed + (d < 0 ? -((-d + kLightStep / 2) / kLightStep) : (d + kLightStep / 2) / kLightStep);
                const Drop drop = {cx, cy, static_cast<u8>(red < 0 ? 0 : (red >= kNumReds ? kNumReds - 1 : red))};
                if (pB->mNumDrops < kMaxDrops)
                {
                    pB->mDrops[pB->mNumDrops++] = drop;
                }
                else
                {
                    pB->mDrops[pB->mNextDrop] = drop;
                    pB->mNextDrop = (pB->mNextDrop + 1) % kMaxDrops;
                }
            }
        }
    }
}

void Clean(Car* pCar)
{
    for (s32 i = 0; i < kMaxCars; i++)
    {
        if (sCars[i].mpCar == pCar)
        {
            sCars[i].mpCar = NULL;
        }
    }
}

void Pool(Fix16 x, Fix16 y)
{
    if (gPortNoDraw)
    {
        return;
    }
    // A network client's resimulated tick brings it again.
    for (s32 i = 0; i < kMaxPools; i++)
    {
        if (fabsf(sPools[i].mX - x.ToFloat()) < 0.05f && fabsf(sPools[i].mY - y.ToFloat()) < 0.05f &&
            PortFrameLoop::WorldSeconds() - sPools[i].mBorn < kPoolSeconds)
        {
            return;
        }
    }
    BloodPool& p = sPools[sNextPool % MaxPools()];
    sNextPool = (sNextPool + 1) % MaxPools();
    p.mX = x.ToFloat();
    p.mY = y.ToFloat();
    p.mBorn = PortFrameLoop::WorldSeconds();
}

void Feet(Sprite* pSprite)
{
    Char* pChar = pSprite->AsCharB4();
    if (!PortSettings::BloodEffects() || !bDo_blood || !pChar || pSprite->mZoom != 0 || !gObjectDefinitions)
    {
        return;
    }
    const f64 now = PortFrameLoop::WorldSeconds();
    const f32 x = pSprite->mXy.x.ToFloat(), y = pSprite->mXy.y.ToFloat();
    const Ang16 legs = pSprite->mRotation;
    Fix16_Point foot(Fix16(kFootSide), Fix16(0));
    foot.RotateByAngle(legs);
    const f32 fx = foot.x.ToFloat(), fy = foot.y.ToFloat();
    // Wet on the red under its middle or where its feet reach in a stride, kStride either way.
    const f32 sx = fx * kStride / kFootSide, sy = fy * kStride / kFootSide;
    const f32 px[5] = {x, x + sx, x - sx, x + sy, x - sy}, py[5] = {y, y + sy, y - sy, y - sx, y + sx};
    bool wet = false;
    for (s32 i = 0; i < kMaxPools && !wet; i++)
    {
        const f64 age = now - sPools[i].mBorn;
        for (s32 k = 0; k < 5 && !wet && age < kPoolSeconds && fabsf(sPools[i].mX - x) < 0.5f && fabsf(sPools[i].mY - y) < 0.5f; k++)
        {
            wet = InPool(sPools[i], age, px[k], py[k]);
        }
    }
    Walker* pW = NULL;
    for (s32 i = 0; i < kMaxWalkers && !pW; i++)
    {
        if (sWalkers[i].mpChar == pChar && sWalkers[i].mInstanceId == pSprite->mInstanceId)
        {
            pW = &sWalkers[i];
        }
    }
    for (s32 i = 0; i < kMaxWalkers && !pW && wet; i++)
    {
        if (sWalkers[i].mLeft <= 0 || now - sWalkers[i].mSeen > 1.0)
        {
            pW = &sWalkers[i];
            pW->mpChar = pChar;
            pW->mInstanceId = pSprite->mInstanceId;
            pW->mFrame = -1;
            pW->mX = pW->mY = -1.0f;
        }
    }
    if (!pW)
    {
        return;
    }
    pW->mSeen = now;
    if (wet)
    {
        pW->mLeft = kPrintSteps;
    }
    const s32 anim = pChar->mAnimationState;
    const s32 frame = pChar->mAnimationFrame;
    const bool walking = (anim == Char_Anim_state::Walking_0 || anim == Char_Anim_state::Running_1 ||
                          anim == Char_Anim_state::Punching_4) && pChar->get_velocity() > Fix16(0);
    // None on the spot, running into a wall.
    const bool moved = fabsf(x - pW->mX) + fabsf(y - pW->mY) > kFootSide * 2.0f;
    if (walking && (frame == 1 || frame == 5) && frame != pW->mFrame && pW->mLeft > 0 && moved)
    {
        const s32 side = frame == 1 ? 1 : -1;
        Fix16_Point ahead(Fix16(0), Fix16(1));
        ahead.RotateByAngle(legs);
        Print& pr = sPrints[sNextPrint];
        sNextPrint = (sNextPrint + 1) % kMaxPrints;
        pr.mX = x + side * fx;
        pr.mY = y + side * fy;
        pr.mZ = pSprite->mZpos.ToFloat();
        sLayersUsed |= 1u << Layer(pr.mZ);
        pr.mAngle = atan2f(ahead.y.ToFloat(), ahead.x.ToFloat());
        pr.mSide = side;
        pr.mStep = kPrintSteps - pW->mLeft;
        pr.mBorn = now;
        pW->mLeft--;
        pW->mX = x;
        pW->mY = y;
    }
    pW->mFrame = walking ? frame : -1;
}

void Spatter(const Sprite* pDrop, s32 id, Fix16 slowX, Fix16 slowY)
{
    if (gPortNoDraw || !gMap_0x370 || !pDrop)
    {
        return;
    }
    // GORE LEVEL: the drops that leave no stain here.
    if (id % 3 != 0 || !PortSettings::BloodEffects())
    {
        PortGore::Drop(pDrop, -slowX.ToFloat(), -slowY.ToFloat());
    }
    if (id % 3 != 0)
    {
        return;
    }
    // It falls back to the height it left the ped at: it stays on a slope there, or on a flat floor at that height, not in
    // a wall nor past a ledge or a step.
    const f32 x = pDrop->mXy.x.ToFloat(), y = pDrop->mXy.y.ToFloat(), z = pDrop->mZpos.ToFloat();
    const s32 bx = static_cast<s32>(x), by = static_cast<s32>(y), bz = static_cast<s32>(z + 0.1f);
    if (bx < 0 || bx > 255 || by < 0 || by > 255 || bz < 1 || bz > 7)
    {
        return;
    }
    const gmp_block_info* pIn = gMap_0x370->GetBlockOrNull(static_cast<u8>(bx), static_cast<u8>(by), static_cast<u8>(bz));
    const gmp_block_info* pUnder = gMap_0x370->GetBlockOrNull(static_cast<u8>(bx), static_cast<u8>(by), static_cast<u8>(bz - 1));
    const bool ramp = pIn && !IS_AIR_TYPE(pIn->mSlopeType) && IS_GRADIENT_SLOPE(pIn->mSlopeType);
    const bool floor = (!pIn || IS_AIR_TYPE(pIn->mSlopeType)) && pUnder && !IS_AIR_TYPE(pUnder->mSlopeType) &&
        !IS_GRADIENT_SLOPE(pUnder->mSlopeType) && fabsf(z - bz) < 0.1f;
    if (!ramp && !floor)
    {
        return;
    }
    Stain& st = sStains[sNextStain];
    sNextStain = (sNextStain + 1) % kMaxStains;
    st.mX = x;
    st.mY = y;
    st.mZ = z;
    sLayersUsed |= 1u << Layer(z);
    // Its slowing down is against its way.
    st.mAngle = atan2f(-slowY.ToFloat(), -slowX.ToFloat());
    st.mId = static_cast<u32>(id);
    st.mBorn = PortFrameLoop::WorldSeconds();
}

static s32 sGroundLayer = -1;

void GroundLayer(s32 layer)
{
    sGroundLayer = layer;
    PortGore::GroundLayer(layer);
}

void DrawGround()
{
    const s32 layer = sGroundLayer;
    sGroundLayer = -1;
    PortGlass::DrawGround(layer); // SHATTERED GLASS: its shards lie at the same place in the map's draw
    if (layer < 0 || !PortSettings::BloodEffects() || !bDo_blood || !gObjectDefinitions || !gViewCamera ||
        !(sLayersUsed & 1u << layer))
    {
        return;
    }
    const f64 now = PortFrameLoop::WorldSeconds();
    // Whether an entry on this layer is still to be drawn, now or later: else the layer is left out until one is laid.
    bool live = false;
    const View view = CameraView(gViewCamera);
    const ObjectDefinition* const pDefs[2] = {gObjectDefinitions->GetObjectDefinition(kRedSkid),
                                              gObjectDefinitions->GetObjectDefinition(kRedSkidSmall)};
    const sprite_index* pIndex = NULL;
    STexture* pTexture = NULL;
    s32 cached = -1;
    const bool skids = PortSettings::BloodSkids();
    // The marks to draw, by their frame and size, so that the marks of one texture are drawn at once.
    static s16 sLook[8][kMaxMarks];
    s32 count[8] = {};
    for (s32 n = 0; n < kMaxMarks; n++)
    {
        const Mark& m = sMarks[n];
        // Drawn with the sprites of its height.
        if (m.mBorn <= 0.0 || Layer(m.mZ) != layer)
        {
            continue;
        }
        const f64 age = now - m.mBorn;
        const s32 dry = age < kMarkSeconds ? 0 : static_cast<s32>((age - kMarkSeconds) / kDrySeconds) + 1;
        const s32 frame = m.mFrame + dry;
        live = live || frame <= 3 || age < 0.0;
        if (frame <= 3 && age >= 0.0)
        {
            const s32 look = frame + (m.mSmall ? 4 : 0);
            sLook[look][count[look]++] = static_cast<s16>(n);
        }
    }
    for (s32 look = 0, i = 0; look < 8; i < count[look] ? i++ : (look++, i = 0))
    {
        if (i >= count[look])
        {
            continue;
        }
        const Mark& m = sMarks[sLook[look][i]];
        const f64 age = now - m.mBorn;
        const f32 z = (static_cast<s32>(m.mZ * 64.0f + 0.5f)) / 64.0f;
        const f32 rhw = Rhw(view, z);
        if (OffScreen(view, rhw, m.mX, m.mY))
        {
            continue;
        }
        if (look != cached)
        {
            const ObjectDefinition* pDef = pDefs[look / 4];
            const s16 sprite = static_cast<s16>(pDef->mBaseSpriteIdx + look % 4);
            pIndex = SpriteIndex(pDef->mSpriteType, sprite);
            pTexture = gTextureCache_15D8->GetSpriteTexture(pDef->mSpriteType, sprite, palette_types_enum::sprites_2, 0);
            cached = look;
        }
        // As the game draws a skid object: its sprite's length along the track, centred on the mark, 64 texels a block.
        const f32 hw = pIndex->mWidth / 128.0f * (skids ? kSkidTrackWidth : 1.0f), hl = pIndex->mHeight / 128.0f;
        const f32 ax = cosf(m.mAngle), ay = sinf(m.mAngle);
        const f32 kx[4] = {-hw, hw, hw, -hw}, ky[4] = {-hl, -hl, hl, hl};
        const f32 u[4] = {0.3f, pIndex->mWidth - 0.3f, pIndex->mWidth - 0.3f, 0.3f};
        const f32 v[4] = {0.3f, 0.3f, pIndex->mHeight - 0.3f, pIndex->mHeight - 0.3f};
        Vert verts[8];
        for (s32 i = 0; i < 4; i++)
        {
            // Its length (sprite y) along the track's angle
            const f32 wx = m.mX + ky[i] * ax - kx[i] * ay, wy = m.mY + ky[i] * ay + kx[i] * ax;
            Vert& out = verts[i];
            out.x = view.mScale * (wx - view.mX) * rhw + view.mCentreX;
            out.y = view.mScale * (wy - view.mY) * rhw + view.mCentreY;
            out.z = rhw;
            out.w = rhw;
            out.diff = (skids ? kSkidTrackAlpha : kTrackAlpha) << 24 | 0xFFFFFFu;
            out.spec = 0;
            out.u = u[i];
            out.v = v[i];
            verts[i + 4] = out;
            verts[i + 4].x = wx;
            verts[i + 4].y = wy;
            verts[i + 4].z = z;
        }
        // WET BLOOD: a fresh track shines and dries with its age; its frames' masks are weaker one by one.
        PortWetBlood::Track(age);
        pgbh_DrawQuad(gLightingDrawFlag | 0x2180u, pTexture, verts, 255);
    }

    // Footprints, a quad a texel of kFoot in the pool's darkest red, fewer of them step after step and drying.
    STexture* pRed;
    f32 ru, rv;
    if (!RedTexel(0, &pRed, &ru, &rv))
    {
        PortWetBlood::End();
        return;
    }
    for (s32 n = 0; n < kMaxPrints; n++)
    {
        const Print& pr = sPrints[n];
        if (pr.mBorn <= 0.0 || Layer(pr.mZ) != layer)
        {
            continue;
        }
        const f64 age = now - pr.mBorn;
        const s32 dry = age < kMarkSeconds ? 0 : static_cast<s32>((age - kMarkSeconds) / kDrySeconds) + 1;
        // Out of 16, the texels kept: from 12 down to 4 along the steps, 4 fewer each time it dries.
        const s32 keep = 12 - 8 * pr.mStep / (kPrintSteps - 1) - 4 * dry;
        live = live || keep > 0 || age < 0.0;
        if (age < 0.0 || keep <= 0)
        {
            continue;
        }
        const f32 z = (static_cast<s32>(pr.mZ * 64.0f + 0.5f)) / 64.0f;
        const f32 rhw = Rhw(view, z);
        if (OffScreen(view, rhw, pr.mX, pr.mY))
        {
            continue;
        }
        const f32 ax = cosf(pr.mAngle), ay = sinf(pr.mAngle);
        for (s32 ty = 0; ty < kFootL; ty++)
        {
            for (s32 tx = 0; tx < kFootW; tx++)
            {
                // The left foot's shape mirrored for the right one; the toes ahead.
                if (kFoot[(kFootL - 1 - ty) * kFootW + (pr.mSide > 0 ? tx : kFootW - 1 - tx)] != '#' ||
                    static_cast<s32>(Hash(static_cast<u32>(n), ty * kFootW + tx) % 16) >= keep)
                {
                    continue;
                }
                Vert verts[8];
                for (s32 i = 0; i < 4; i++)
                {
                    const f32 lx = (tx + (i == 1 || i == 2) - kFootW / 2.0f) / 64.0f;
                    const f32 ly = (ty + (i >= 2) - kFootL / 2.0f) / 64.0f;
                    GroundVert(view, rhw, pr.mX + ly * ax - lx * ay, pr.mY + ly * ay + lx * ax, z, &verts[i]);
                    verts[i].diff = kPrintAlpha << 24 | 0xC0C0C0u;
                    verts[i].u = ru;
                    verts[i].v = rv;
                }
                PortWetBlood::Track(age);
                pgbh_DrawQuad(gLightingDrawFlag | 0x2180u, pRed, verts, 255);
            }
        }
    }

    // Stains, a quad a texel of the drop's sprite, each a texel of the grown pool's sprite as the pool is drawn (opaque,
    // lit): a few drops of the same blood. Fewer as they dry.
    const s16 poolSprite = static_cast<s16>(gObjectDefinitions->mDef112BaseSpriteIdx + kPoolSprite);
    const sprite_index* pPool = SpriteIndex(sprite_types_enum::code_obj2_8, poolSprite);
    STexture* pPoolTexture = gTextureCache_15D8->GetSpriteTexture(sprite_types_enum::code_obj2_8, poolSprite, palette_types_enum::sprites_2, 0);
    const sprite_index* pDrop = SpriteIndex(sprite_types_enum::code_obj2_8, static_cast<s16>(gObjectDefinitions->mDef112BaseSpriteIdx + kDropSprite));
    for (s32 n = 0; n < kMaxStains; n++)
    {
        const Stain& st = sStains[n];
        if (st.mBorn <= 0.0 || Layer(st.mZ) != layer)
        {
            continue;
        }
        const f64 age = now - st.mBorn;
        const s32 dry = age < kMarkSeconds ? 0 : static_cast<s32>((age - kMarkSeconds) / kDrySeconds) + 1;
        // Out of 16, the texels kept.
        const s32 keep = 8 - 2 * dry;
        live = live || keep > 0 || age < 0.0;
        if (age < 0.0 || keep <= 0)
        {
            continue;
        }
        const f32 z = (static_cast<s32>(st.mZ * 64.0f + 0.5f)) / 64.0f;
        const f32 rhw = Rhw(view, z);
        if (OffScreen(view, rhw, st.mX, st.mY))
        {
            continue;
        }
        const f32 ax = cosf(st.mAngle), ay = sinf(st.mAngle);
        // Its piece of the pool, around the middle.
        const u32 hp = Hash(st.mId, 0xB100D);
        const s32 px = pPool->mWidth / 2 - pDrop->mWidth / 2 + static_cast<s32>(hp % 7) - 3;
        const s32 py = pPool->mHeight / 2 - pDrop->mHeight / 2 + static_cast<s32>((hp >> 4) % 7) - 3;
        for (s32 ty = 0; ty < pDrop->mHeight; ty++)
        {
            for (s32 tx = 0; tx < pDrop->mWidth; tx++)
            {
                const u32 h = Hash(st.mId, ty * pDrop->mWidth + tx);
                const s32 ux = px + tx, uy = py + ty;
                if (!pDrop->mpData[ty * 256 + tx] || static_cast<s32>(h % 16) >= keep || ux < 0 || uy < 0 ||
                    ux >= pPool->mWidth || uy >= pPool->mHeight || !pPool->mpData[uy * 256 + ux])
                {
                    continue;
                }
                Vert verts[8];
                for (s32 i = 0; i < 4; i++)
                {
                    // The sprite's rows along its way
                    const f32 lx = (tx + (i == 1 || i == 2) - pDrop->mWidth / 2.0f) / 64.0f;
                    const f32 ly = (ty + (i >= 2) - pDrop->mHeight / 2.0f) / 64.0f;
                    GroundVert(view, rhw, st.mX + ly * ax - lx * ay, st.mY + ly * ay + lx * ax, z, &verts[i]);
                    verts[i].diff = 0xFFFFFFFFu;
                    verts[i].u = ux + 0.5f;
                    verts[i].v = uy + 0.5f;
                }
                PortWetBlood::Track(age);
                pgbh_DrawQuad(gLightingDrawFlag | 0x80u, pPoolTexture, verts, 255);
            }
        }
    }
    // WET BLOOD: the draws after these are not blood. (Set once per print, so the batches hold.)
    PortWetBlood::End();
    if (!live)
    {
        sLayersUsed &= ~(1u << layer);
    }
}

void Draw(Sprite* pCarSprite)
{
    Car* pCar = pCarSprite->AsCar();
    if (!PortSettings::BloodEffects() || !bDo_blood || !pCar || pCarSprite->mZoom != 0 || !gObjectDefinitions)
    {
        return;
    }
    if (gCarInfo_808 && !pCar->IsTrainModel())
    {
        LayTracks(pCar, pCarSprite);
    }
    const Bloody* pB = NULL;
    for (s32 i = 0; i < kMaxCars && !pB; i++)
    {
        if (Same(sCars[i], pCar))
        {
            pB = &sCars[i];
        }
    }
    if (!pB)
    {
        return;
    }

#if defined(GTA2_PORT_SDL)
    if (port_HiresTexturesEnabled() && pB->mNumDrops > 0)
    {
        static const s32 kBloodAtlasSz = 256;
        static u32 sBloodAtlas[kBloodAtlasSz * kBloodAtlasSz];
        static bool sBloodAtlasBuilt = false;
        if (!sBloodAtlasBuilt)
        {
            sBloodAtlasBuilt = true;
            const f32 ph1[4] = {0.4f, 1.9f, 3.7f, 5.1f};
            const f32 ph2[4] = {1.1f, 2.8f, 0.3f, 4.4f};
            const f32 ph3[4] = {2.3f, 0.7f, 4.9f, 1.6f};
            for (s32 cell = 0; cell < 4; cell++)
            {
                const s32 cx0 = (cell & 1) * 128;
                const s32 cy0 = (cell >> 1) * 128;
                // 6 crisp thrown satellite spray droplets around each main arterial splat
                const f32 satX[6] = {
                    32.0f * cosf(ph1[cell]),
                    38.0f * cosf(ph2[cell] + 1.3f),
                    29.0f * cosf(ph3[cell] + 2.7f),
                    42.0f * cosf(ph1[cell] + 4.1f),
                    35.0f * cosf(ph2[cell] + 5.2f),
                    46.0f * cosf(ph3[cell] + 0.6f),
                };
                const f32 satY[6] = {
                    32.0f * sinf(ph1[cell]),
                    38.0f * sinf(ph2[cell] + 1.3f),
                    29.0f * sinf(ph3[cell] + 2.7f),
                    42.0f * sinf(ph1[cell] + 4.1f),
                    35.0f * sinf(ph2[cell] + 5.2f),
                    46.0f * sinf(ph3[cell] + 0.6f),
                };
                const f32 satR[6] = {7.2f, 5.4f, 6.2f, 4.2f, 4.8f, 3.4f};
                for (s32 py = 0; py < 128; py++)
                {
                    for (s32 px = 0; px < 128; px++)
                    {
                        const f32 fx = px - 63.5f;
                        const f32 fy = py - 63.5f;
                        const f32 dist = sqrtf(fx * fx + fy * fy);
                        const f32 ang = atan2f(fy, fx);
                        const f32 lobe = 28.0f * (0.72f + 0.21f * sinf(3.0f * ang + ph1[cell]) +
                                                  0.14f * cosf(5.0f * ang + ph2[cell]) +
                                                  0.09f * sinf(8.0f * ang + ph3[cell]));
                        f32 cov = 0.0f;
                        if (dist < lobe + 1.4f)
                        {
                            const f32 edge = (lobe + 0.8f - dist) / 1.4f;
                            cov = edge < 0.0f ? 0.0f : (edge > 1.0f ? 1.0f : edge);
                        }
                        for (s32 s = 0; s < 6; s++)
                        {
                            const f32 sfx = fx - satX[s];
                            const f32 sfy = fy - satY[s];
                            const f32 sd = sqrtf(sfx * sfx + sfy * sfy);
                            const f32 se = (satR[s] + 0.7f - sd) / 1.2f;
                            if (se > cov)
                            {
                                cov = se > 1.0f ? 1.0f : se;
                            }
                        }
                        if (cov <= 0.01f)
                        {
                            sBloodAtlas[(cy0 + py) * kBloodAtlasSz + cx0 + px] = 0u;
                            continue;
                        }
                        // Crisp dried darker outer edge + bright glossy wet arterial interior
                        const f32 rim = dist / (lobe > 1.0f ? lobe : 1.0f);
                        const u32 lum = static_cast<u32>(255.0f * (rim > 0.86f ? 0.84f : 1.0f));
                        const u32 a = static_cast<u32>(cov * 255.0f + 0.5f);
                        sBloodAtlas[(cy0 + py) * kBloodAtlasSz + cx0 + px] = lum | (lum << 8) | (lum << 16) | (a << 24);
                    }
                }
            }
        }

        // Rich arterial crimson shades corresponding to kReds[0..5] (coagulated dark red -> bright fresh crimson)
        static const u32 kHdBloodArgbs[kNumReds] = {
            0xEC92080Cu, 0xE8AE0C10u, 0xE4C81016u, 0xE0DC161Eu, 0xDCF01E26u, 0xD8FF2630u,
        };
        const Vert* pV = gSpriteVerts;
        const f32 du = 1.0f / (pV[1].u - pV[0].u);
        const f32 dv = 1.0f / (pV[3].v - pV[0].v);
        f32 corners[kMaxDrops * 28];
        u32 colours[kMaxDrops];
        s32 count = 0;

        for (s32 n = 0; n < pB->mNumDrops && count < kMaxDrops; n++)
        {
            const Drop& d = pB->mDrops[n];
            const u32 h = static_cast<u32>(d.mX * 73u + d.mY * 139u + d.mRed * 31u + pB->mCarSprite * 17u);
            const f32 jx = ((static_cast<s32>(h & 15u) - 7.5f) / 36.0f);
            const f32 jy = ((static_cast<s32>((h >> 4) & 15u) - 7.5f) / 36.0f);
            const f32 cx = d.mX + 0.5f + jx;
            const f32 cy = d.mY + 0.5f + jy;
            const f32 rad = 1.05f + 0.70f * static_cast<f32>((h >> 8) & 15u) / 15.0f;
            const f32 ang = static_cast<f32>((h >> 12) & 63u) * (6.2831853f / 64.0f);
            const f32 ca = cosf(ang), sa = sinf(ang);
            const s32 cell = static_cast<s32>((h >> 18) & 3u);
            const f32 u0 = (cell & 1) * 0.5f + 0.01f;
            const f32 v0 = (cell >> 1) * 0.5f + 0.01f;
            const f32 u1 = u0 + 0.48f;
            const f32 v1 = v0 + 0.48f;
            const f32 qx[4] = {-rad, rad, rad, -rad};
            const f32 qy[4] = {-rad, -rad, rad, rad};
            const f32 qu[4] = {u0, u1, u1, u0};
            const f32 qv[4] = {v0, v0, v1, v1};

            for (s32 i = 0; i < 4; i++)
            {
                const f32 rx = cx + qx[i] * ca - qy[i] * sa;
                const f32 ry = cy + qx[i] * sa + qy[i] * ca;
                const f32 tu = (rx - pV[0].u) * du;
                const f32 tv = (ry - pV[0].v) * dv;
                f32* dst = &corners[(count * 4 + i) * 7];
                dst[0] = pV[0].x + tu * (pV[1].x - pV[0].x) + tv * (pV[3].x - pV[0].x);
                dst[1] = pV[0].y + tu * (pV[1].y - pV[0].y) + tv * (pV[3].y - pV[0].y);
                dst[2] = qu[i];
                dst[3] = qv[i];
                dst[4] = pV[4].x + tu * (pV[5].x - pV[4].x) + tv * (pV[7].x - pV[4].x);
                dst[5] = pV[4].y + tu * (pV[5].y - pV[4].y) + tv * (pV[7].y - pV[4].y);
                dst[6] = pV[4].z + tu * (pV[5].z - pV[4].z) + tv * (pV[7].z - pV[4].z) + 0.002f;
            }
            colours[count] = kHdBloodArgbs[d.mRed < kNumReds ? d.mRed : 0];
            count++;
        }
        if (count > 0)
        {
            port_DrawParticles(2, kBloodAtlasSz, kBloodAtlasSz, sBloodAtlas, 1, corners, colours, count, false);
        }
        return;
    }
#endif

    STexture* pTextures[kNumReds];
    f32 cu[kNumReds], cv[kNumReds];
    for (s32 k = 0; k < kNumReds; k++)
    {
        cu[k] = -1.0f;
        RedTexel(k, &pTextures[k], &cu[k], &cv[k]);
    }
    const u32 flags = (pCarSprite->ComputeDrawFlags() & ~0x2380u) | 0x2180u; // blend mode 1, translucent

    // The car's quad is flat: a texel of its sprite is at the same place on the screen and in the world, linear in
    // (u, v) from its corners (SetTileVertUVs). Each drop covers one of the car's texels.
    const Vert* pV = gSpriteVerts;
    const f32 du = 1.0f / (pV[1].u - pV[0].u);
    const f32 dv = 1.0f / (pV[3].v - pV[0].v);
    // A texture at a time, the pool's then the splat's: the renderer draws a run of quads of one texture at once.
    for (s32 n = 0; n < 2 * pB->mNumDrops; n++)
    {
        const Drop& d = pB->mDrops[n % pB->mNumDrops];
        const s32 k = d.mRed;
        if (cu[k] < 0.0f || (kReds[k].mSprite < 0) != (n < pB->mNumDrops))
        {
            continue;
        }
        Vert verts[8];
        for (s32 i = 0; i < 4; i++)
        {
            const f32 tu = (d.mX + (i == 1 || i == 2) - pV[0].u) * du;
            const f32 tv = (d.mY + (i >= 2) - pV[0].v) * dv;
            for (s32 j = 0; j < 8; j += 4)
            {
                Vert& out = verts[j + i];
                out = pV[j + i];
                out.x = pV[j].x + tu * (pV[j + 1].x - pV[j].x) + tv * (pV[j + 3].x - pV[j].x);
                out.y = pV[j].y + tu * (pV[j + 1].y - pV[j].y) + tv * (pV[j + 3].y - pV[j].y);
                out.z = pV[j].z + tu * (pV[j + 1].z - pV[j].z) + tv * (pV[j + 3].z - pV[j].z);
            }
            verts[i].u = cu[k];
            verts[i].v = cv[k];
            verts[i].diff = kAlpha << 24 | 0xC0C0C0u;
        }
        pgbh_DrawQuad(flags, pTextures[k], verts, 255);
    }
}

void Reset()
{
    memset(sCars, 0, sizeof(sCars));
    memset(sPools, 0, sizeof(sPools));
    memset(sMarks, 0, sizeof(sMarks));
    memset(sTyres, 0, sizeof(sTyres));
    memset(sStains, 0, sizeof(sStains));
    memset(sPrints, 0, sizeof(sPrints));
    memset(sWalkers, 0, sizeof(sWalkers));
    sNextPool = sNextMark = sNextStain = sNextPrint = 0;
    sLayersUsed = 0;
}
} // namespace PortBloodEffects

