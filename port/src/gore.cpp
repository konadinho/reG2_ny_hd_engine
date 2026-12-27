#include "gore.hpp"
#include "Car.hpp"
#include "CarPhysics.hpp"
#include "ObjectDefinitions.hpp"
#include "Ped.hpp"
#include "TextureCache.hpp"
#include "block_face.hpp"
#include "blood_draw.hpp"
#include "char.hpp"
#include "debug.hpp"
#include "enums.hpp"
#include "frame_loop.hpp"
#include "map_0x370.hpp"
#include "net_hooks.hpp"
#include "ped_death_cause.hpp"
#include "settings.hpp"
#include "sprite.hpp"
#include "wet_blood.hpp"
#include "winmain.hpp"
#include <math.h>
#include <string.h>

#if defined(GTA2_PORT_SDL)
s32 port_NumBloodSplats();
void port_DrawBloodSplat(s32 n, u32 flags, Vert* pVerts);
#endif

namespace PortGore
{
using namespace PortBloodDraw;

namespace
{
// The shapes: the frames of the game's pool of blood (ParticleManager::SpawnBlood), two drops growing to a pool.
const s32 kPoolSprite = 192, kNumFrames = 5; // after the splash it begins with, frame 191
const s32 kNumDropShapes = 4; // the first ones are splatter, the last is a full pool

// Marks on the ground, each kind in a ring of its own, the oldest one's place taken: the kills' and shots' splatter with
// the smears, and the small drops, which are many.
struct Mark
{
    f32 mX, mY, mZ, mAngle; // its middle, and the angle of its length on the ground
    f32 mLength, mWidth; // in blocks
    s32 mShape;
    f64 mBorn; // when it lands
    f32 mFromX, mFromY; // where it was thrown from, mFlight seconds before
    f32 mFlight;
    f32 mGrow; // seconds it takes to run out, 0: it bursts open
};
const s32 kMaxSplatter = 768, kMaxDrops = 512;
struct Ring
{
    Mark* mpMarks;
    s32 mMax, mNext;
};
Mark sSplatterMarks[kMaxSplatter], sDropMarks[kMaxDrops];
Ring sSplatter = {sSplatterMarks, kMaxSplatter, 0}, sDrops = {sDropMarks, kMaxDrops, 0};
// As the tyre tracks: they stay, then fade as they dry.
const f64 kMarkSeconds = 20.0, kDrySeconds = 6.0;
const u32 kGroundAlpha = 0xE0;
// A drop bursts open as it lands, then seeps on; the ground takes some of it, and shows through.
const f32 kBurstSeconds = 0.13f, kSeepSeconds = 1.8f;
const f32 kSoaked = 0.3f;

// Marks on walls: on a face of a block, u along it from its lower x or y, v up it, both in blocks.
enum
{
    kLeft,
    kRight,
    kTop,
    kBottom
};
// Blood running down from a mark on a wall, v its height there.
struct Stream
{
    f32 mU, mV, mLength, mWidth;
    f32 mDelay, mSeconds; // after the mark, and until it stops
    s32 mStops; // how often it hangs on its way
};
const s32 kMaxStreams = 3;
struct WallMark
{
    s16 mX, mY, mZ;
    s16 mFace;
    f32 mU, mV, mWidth, mHeight;
    s32 mShape;
    f64 mBorn;
    s32 mNumStreams;
    Stream mStreams[kMaxStreams];
};
const s32 kMaxWallMarks = 160;
WallMark sWalls[kMaxWallMarks];
s32 sNextWall;
f64 sLastWall = -1e9; // when the last one was made: none to look for once it is dry
const f32 kWallReach = 0.6f, kBlastWallReach = 1.6f; // a ped this near a wall splatters it
const f32 kHitHeight = 0.42f; // above its feet

// The pools that spread, under the game's (800 ticks).
struct Body
{
    f32 mX, mY, mZ;
    f32 mSize; // across, once spread
    f32 mSpread; // seconds
    f32 mAngle;
    f64 mBorn;
    f64 mSmeared;
};
const s32 kMaxBodies = 64;
Body sBodies[kMaxBodies];
s32 sNextBody;
const f64 kPoolSeconds = 800 / 30.0, kPoolFade = 4.0;
const f64 kSmearAgain = 1.0;

const f32 kTyre = 0.05f; // half a tyre's width, in blocks
const s32 kNumLobes = 3; // it runs out unevenly: the pool, and two more parts of it, later

// What hit each ped last, its bleeding and the blood on its sprite.
enum
{
    kNoHit,
    kByCar,
    kByShot,
    kByBlast
};
struct Spot
{
    f32 mX, mY; // texels from the sprite's middle
    f32 mSize;
    s32 mShape;
};
const s32 kMaxSpots = 6;
struct Wound
{
    u32 mPed;
    s32 mHit;
    f32 mDirX, mDirY, mForce, mFan; // the way the blood goes, how hard (0 to 1) and how wide, in radians either side
    f64 mTime;
    f64 mDied;
    f64 mBleedsUntil;
    f32 mBleeds; // 0 to 1
    f32 mDripX, mDripY;
    Spot mSpots[kMaxSpots];
    s32 mNumSpots;
};
const s32 kMaxWounds = 96;
Wound sWounds[kMaxWounds];
const f64 kHitKills = 3.0; // seconds: a ped thrown by a hit dies as it lands
// As blood_effects.cpp's: a hit hard enough to kill outright.
const f32 kHardHit = 0.2f;
const s32 kLowHealth = 40;

// The parts of a ped GIBS tears apart, in place of the game's particles, which are small and few.
struct Piece
{
    u32 mPed;
    s32 mKind; // the limb's sprite, 0 to 5: the HD art has lumps of meat there (scripts/build_meat_chunks.py)
    f32 mSize;
    f32 mX, mY, mZ; // thrown from; the floor's height
    f32 mHitX, mHitY; // where it first lands, or the wall it hits
    f32 mRestX, mRestY;
    f32 mFly, mDrop; // seconds to there, and on to its rest
    f32 mPop; // how high it flies
    f32 mAngle, mSpin;
    bool mWall;
    f64 mBorn;
};
const s32 kMaxPieces = 96;
Piece sPieces[kMaxPieces];
s32 sNextPiece;
f64 sLastPiece = -1e9;
const s32 kLimbSprite = 89; // as gibs.cpp's
const f32 kPieceScale = 0.45f; // times the sprite's own size
const f32 kPieceHeight = 0.3f, kPieceOnWall = 0.42f; // where it leaves the body, and hits a wall

s32 sLayer = -1;
u32 sRandom = 0x1F123BB5;

f64 Now()
{
    return PortFrameLoop::WorldSeconds();
}

// 0 to 1, a stream of its own.
f32 Random()
{
    sRandom = sRandom * 1664525u + 1013904223u;
    return static_cast<f32>(sRandom >> 8) / static_cast<f32>(1 << 24);
}

// -1 to 1, mostly near 0.
f32 Around()
{
    return Random() + Random() - 1.0f;
}

s32 Level()
{
    return !gPortNoDraw && bDo_blood && gMap_0x370 && gObjectDefinitions ? PortSettings::GoreLevel() : 0;
}

f32 Unit(f32 v)
{
    return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
}

f32 Smooth(f32 t)
{
    const f32 u = Unit(t);
    return u * u * (3.0f - 2.0f * u);
}

const gmp_block_info* AnyBlock(s32 x, s32 y, s32 z)
{
    if (x < 0 || x > 255 || y < 0 || y > 255 || z < 0 || z > 7)
    {
        return NULL;
    }
    return gMap_0x370->GetBlockOrNull(static_cast<u8>(x), static_cast<u8>(y), static_cast<u8>(z));
}

const gmp_block_info* Block(s32 x, s32 y, s32 z)
{
    const gmp_block_info* p = AnyBlock(x, y, z);
    return p && !IS_AIR_TYPE(p->mSlopeType) ? p : NULL;
}

// A block's face that is a wall with a tile; most buildings are only these, on blocks of air. 0 for none.
u16 WallFace(const gmp_block_info* p, s32 face)
{
    if (!p || GET_SLOPE_BITS(p->mSlopeType) != 0)
    {
        return 0;
    }
    const u16 tile = face == kLeft ? p->mLeft : face == kRight ? p->mRight : face == kTop ? p->mTop : p->mBottom;
    return (tile & block_face::wall) && !(tile & block_face::flat) && (tile & block_face::tile_idx_mask) ? tile : 0;
}

// A flat floor at height z: blood lies nowhere else, neither past a ledge nor on a slope but under a body (Lay).
bool Floor(f32 x, f32 y, f32 z)
{
    const s32 bx = static_cast<s32>(floorf(x)), by = static_cast<s32>(floorf(y)), bz = static_cast<s32>(z + 0.1f);
    const gmp_block_info* pUnder = Block(bx, by, bz - 1);
    return fabsf(z - bz) < 0.1f && !Block(bx, by, bz) && pUnder && !IS_GRADIENT_SLOPE(pUnder->mSlopeType);
}

// Thrown from (fromX, fromY) it lands flight seconds from now; without, it lies there at once.
Mark* Lay(Ring* pRing, f32 x, f32 y, f32 z, f32 angle, f32 length, f32 width, f32 flight = 0.0f, f32 fromX = 0.0f, f32 fromY = 0.0f)
{
    if (!Floor(x, y, z))
    {
        return NULL;
    }
    const f64 now = Now();
    // A network client's resimulated tick brings it again.
    for (s32 i = 0; i < pRing->mMax && bStartNetworkGame; i++)
    {
        const Mark& m = pRing->mpMarks[i];
        if (m.mBorn > now - 1.0 && fabsf(m.mX - x) < 0.01f && fabsf(m.mY - y) < 0.01f)
        {
            return NULL;
        }
    }
    Mark& m = pRing->mpMarks[pRing->mNext];
    pRing->mNext = (pRing->mNext + 1) % pRing->mMax;
    m.mX = x;
    m.mY = y;
    m.mZ = z;
    m.mAngle = angle;
    m.mLength = length;
    m.mWidth = width;
    m.mShape = static_cast<s32>(Random() * kNumDropShapes);
    m.mBorn = now + flight;
    m.mFlight = flight;
    m.mFromX = fromX;
    m.mFromY = fromY;
    m.mGrow = 0.0f;
    return &m;
}

// The same, there only delay seconds from now; with grow, it runs out over that many.
void LayLater(Ring* pRing, f32 x, f32 y, f32 z, f32 angle, f32 length, f32 width, f32 delay, f32 grow = 0.0f)
{
    if (Mark* pMark = Lay(pRing, x, y, z, angle, length, width))
    {
        pMark->mBorn += delay;
        pMark->mGrow = grow;
    }
}

// The wall in the way from (x, y) toward (dx, dy), a unit vector, no further than reach: how far it is, or -1.
f32 WallAhead(f32 x, f32 y, s32 z, f32 dx, f32 dy, f32 reach, WallMark* pMark)
{
    const f32 step = 1.0f / 32.0f;
    s32 bx = static_cast<s32>(floorf(x)), by = static_cast<s32>(floorf(y));
    for (f32 d = step; d <= reach; d += step)
    {
        const f32 px = x + dx * d, py = y + dy * d;
        const s32 nx = static_cast<s32>(floorf(px)), ny = static_cast<s32>(floorf(py));
        if (nx == bx && ny == by)
        {
            continue;
        }
        const bool side = nx != bx;
        const s32 face = side ? (dx > 0.0f ? kLeft : kRight) : (dy > 0.0f ? kTop : kBottom);
        if (WallFace(AnyBlock(nx, ny, z), face))
        {
            if (pMark)
            {
                pMark->mX = static_cast<s16>(nx);
                pMark->mY = static_cast<s16>(ny);
                pMark->mZ = static_cast<s16>(z);
                pMark->mFace = static_cast<s16>(face);
                pMark->mU = side ? py - floorf(py) : px - floorf(px);
            }
            return d;
        }
        bx = nx;
        by = ny;
    }
    return -1.0f;
}

void MarkWall(const WallMark& at, f32 v, f32 width, f32 height, f32 flight)
{
    WallMark& m = sWalls[sNextWall];
    sNextWall = (sNextWall + 1) % kMaxWallMarks;
    m = at;
    // Whole on its face.
    const f32 hw = width * 0.5f, hh = height * 0.5f;
    m.mU = m.mU < hw ? hw : (m.mU > 1.0f - hw ? 1.0f - hw : m.mU);
    m.mV = v < hh ? hh : (v > 1.0f - hh ? 1.0f - hh : v);
    m.mWidth = width;
    m.mHeight = height;
    m.mShape = static_cast<s32>(Random() * kNumDropShapes);
    m.mBorn = sLastWall = Now() + flight;

    // It runs down, further the more of it there is, and what reaches the ground spills out there.
    m.mNumStreams = width < 0.06f || Random() < 0.25f ? 0 : 1 + (width > 0.11f ? 1 : 0) + (width > 0.16f ? 1 : 0);
    for (s32 i = 0; i < m.mNumStreams; i++)
    {
        Stream& s = m.mStreams[i];
        const f32 u = m.mU + width * 0.3f * (m.mNumStreams > 1 ? 2.0f * i / (m.mNumStreams - 1) - 1.0f + 0.4f * Around() : Around());
        s.mU = u < 0.03f ? 0.03f : (u > 0.97f ? 0.97f : u);
        s.mV = m.mV;
        s.mWidth = (0.024f + 0.17f * width) * (0.8f + 0.4f * Random());
        const f32 runs = (0.2f + 0.6f * Random()) * (width < 0.2f ? 0.4f + 5.0f * width : 1.4f);
        const bool spills = runs >= s.mV;
        s.mLength = spills ? s.mV : runs;
        s.mDelay = 0.1f + 0.7f * Random();
        s.mSeconds = 0.8f + s.mLength * (6.0f + 5.0f * Random());
        s.mStops = 2 + static_cast<s32>(Random() * 3.0f);
        if (spills)
        {
            const f32 across = s.mWidth * (4.0f + 3.0f * Random()), deep = across * 0.6f, out = deep * 0.45f;
            const f32 x = m.mFace == kLeft ? m.mX - out : m.mFace == kRight ? m.mX + 1.0f + out : m.mX + s.mU;
            const f32 y = m.mFace == kTop ? m.mY - out : m.mFace == kBottom ? m.mY + 1.0f + out : m.mY + s.mU;
            LayLater(&sSplatter, x, y, m.mZ, m.mFace == kLeft || m.mFace == kRight ? 1.5708f : 0.0f, across, deep,
                     flight + s.mDelay + 0.8f * s.mSeconds, 4.0f);
        }
    }
}

// Blood thrown from (x, y, z) toward the angle, within fan either side of it: count drops as far as reach, the near ones
// large, the far ones small and drawn out. At level 3 a wall it meets takes what it stops.
void Spray(f32 x, f32 y, f32 z, f32 angle, f32 fan, s32 count, f32 reach, f32 size, f32 wallReach = kWallReach)
{
    const bool walls = Level() >= 3;
    const s32 bz = static_cast<s32>(z + 0.1f);
    for (s32 i = 0; i < count; i++)
    {
        const f32 t = (i + Random()) / count; // 0 at the body, 1 as far as it goes
        const f32 a = angle + fan * Around();
        const f32 dx = cosf(a), dy = sinf(a);
        const f32 d = 0.06f + (reach - 0.06f) * t;
        const f32 width = size * (1.0f - 0.72f * t) * (0.75f + 0.5f * Random());
        const f32 length = width * (1.15f + 1.3f * t);
        WallMark mark = {};
        // The near ones first.
        const f32 speed = 3.2f + 2.2f * Random(); // blocks a second
        const f32 wall = WallAhead(x, y, bz, dx, dy, d + length * 0.5f, &mark);
        if (wall < 0.0f)
        {
            Lay(&sSplatter, x + dx * d, y + dy * d, z, a, length, width, 0.03f + d / speed, x, y);
        }
        else if (walls && wall <= wallReach)
        {
            // Higher and wider the longer it flew.
            MarkWall(mark, kHitHeight + 0.12f * wall + (0.22f + 0.15f * wall) * Around(), width * 1.15f, width * (0.9f + 0.5f * Random()), 0.03f + wall / speed);
        }
    }
}

Wound* FindWound(u32 ped)
{
    for (s32 i = 0; i < kMaxWounds; i++)
    {
        if (sWounds[i].mPed == ped && ped)
        {
            return &sWounds[i];
        }
    }
    return NULL;
}

// The ped's, or the one longest without a hit.
Wound* TakeWound(u32 ped)
{
    if (Wound* pW = FindWound(ped))
    {
        return pW;
    }
    Wound* pW = &sWounds[0];
    for (s32 i = 1; i < kMaxWounds; i++)
    {
        if (sWounds[i].mTime < pW->mTime)
        {
            pW = &sWounds[i];
        }
    }
    memset(pW, 0, sizeof(*pW));
    pW->mPed = ped;
    return pW;
}

bool Where(const Ped* pPed, f32* pX, f32* pY, f32* pZ)
{
    if (!pPed || !pPed->mGameObject || !pPed->mGameObject->mSpritePtr)
    {
        return false;
    }
    const Sprite* pSprite = pPed->mGameObject->mSpritePtr;
    *pX = pSprite->mXy.x.ToFloat();
    *pY = pSprite->mXy.y.ToFloat();
    *pZ = pSprite->mZpos.ToFloat();
    return true;
}

// The ground under a ped thrown into the air. Not Map_0x370's own search: that leaves the block it found in a global the
// game reads later (sBlockInfo0), so the game would go another way with GORE LEVEL than without.
f32 Ground(f32 x, f32 y, f32 z)
{
    for (s32 bz = static_cast<s32>(z + 0.1f) - 1; bz >= 0; bz--)
    {
        if (Block(static_cast<s32>(floorf(x)), static_cast<s32>(floorf(y)), bz))
        {
            return bz + 1.0f;
        }
    }
    return 0.0f;
}

void SetHit(Wound* pW, s32 hit, f32 dx, f32 dy, f32 force, f32 fan)
{
    const f32 len = sqrtf(dx * dx + dy * dy);
    pW->mHit = hit;
    pW->mDirX = len > 0.0f ? dx / len : 0.0f;
    pW->mDirY = len > 0.0f ? dy / len : 0.0f;
    pW->mForce = Unit(force);
    pW->mFan = len > 0.0f ? fan : 3.1416f;
    pW->mTime = Now();
}

// The texture a mark is drawn with, and what its UVs go up to.
struct Look
{
    s32 mArt; // a blood_splat_NN.png, or -1: the game's sprite
    STexture* mpTexture;
    f32 mU, mV;
};

Look LookOf(s32 shape)
{
    Look look = {-1, NULL, 1.0f, 1.0f};
#if defined(GTA2_PORT_SDL)
    const s32 numArt = port_NumBloodSplats();
    if (numArt > 0 && shape < kNumDropShapes)
    {
        look.mArt = shape % numArt;
        return look;
    }
#endif
    const s16 sprite = static_cast<s16>(gObjectDefinitions->mDef112BaseSpriteIdx + kPoolSprite + shape);
    const sprite_index* pIndex = SpriteIndex(sprite_types_enum::code_obj2_8, sprite);
    look.mpTexture = gTextureCache_15D8->GetSpriteTexture(sprite_types_enum::code_obj2_8, sprite, palette_types_enum::sprites_2, 0);
    look.mU = pIndex->mWidth - 0.3f;
    look.mV = pIndex->mHeight - 0.3f;
    return look;
}

void DrawMark(const Look& look, u32 flags, Vert* pVerts, u32 alpha, u32 colour = 0xFFFFFF)
{
    const f32 u0 = look.mArt >= 0 ? 0.0f : 0.3f;
    for (s32 i = 0; i < 4; i++)
    {
        pVerts[i].diff = alpha << 24 | colour;
        pVerts[i].u = i == 1 || i == 2 ? look.mU : u0;
        pVerts[i].v = i >= 2 ? look.mV : u0;
    }
#if defined(GTA2_PORT_SDL)
    if (look.mArt >= 0)
    {
        port_DrawBloodSplat(look.mArt, flags, pVerts);
        return;
    }
#endif
    pgbh_DrawQuad(flags, look.mpTexture, pVerts, 255);
}

// How much of a mark that old is left, 0 to 1.
f32 Left(f64 age)
{
    return age < 0.0 ? 0.0f : Unit(1.0f - static_cast<f32>((age - kMarkSeconds) / kDrySeconds));
}

// A rectangle on the ground: its length (sprite y) along the angle.
void DrawFlat(const View& view, const Look& look, f32 x, f32 y, f32 z, f32 angle, f32 length, f32 width, f32 alpha,
              u32 colour = 0xFFFFFF)
{
    const f32 rz = static_cast<s32>(z * 64.0f + 0.5f) / 64.0f;
    const f32 rhw = Rhw(view, rz);
    if (OffScreen(view, rhw, x, y))
    {
        return;
    }
    const f32 ax = cosf(angle), ay = sinf(angle);
    Vert verts[8];
    for (s32 i = 0; i < 4; i++)
    {
        const f32 lx = (i == 1 || i == 2 ? 0.5f : -0.5f) * width, ly = (i >= 2 ? 0.5f : -0.5f) * length;
        GroundVert(view, rhw, x + ly * ax - lx * ay, y + ly * ay + lx * ax, rz, &verts[i]);
    }
    DrawMark(look, gLightingDrawFlag | 0x2180u, verts, static_cast<u32>(kGroundAlpha * alpha), colour);
}

void DrawSplatter(const View& view, const Look& look, const Mark& m, f64 now)
{
    const f32 age = static_cast<f32>(now - m.mBorn);
    const u32 colour = PortWetBlood::Mark(age);
    if (age < 0.0f)
    {
        // In the air, in an arc, drawn out along its way.
        const f32 t = Unit(1.0f + age / m.mFlight);
        const f32 width = m.mWidth * 0.4f < 0.05f ? m.mWidth * 0.4f : 0.05f;
        DrawFlat(view, look, m.mFromX + (m.mX - m.mFromX) * t, m.mFromY + (m.mY - m.mFromY) * t, m.mZ + 0.9f * t * (1.0f - t), m.mAngle,
                 width * 2.4f, width, 1.0f, colour);
        return;
    }
    // It opens from where it hit, on along its way.
    const f32 shut = 1.0f - Unit(age / kBurstSeconds);
    const f32 burst = 1.0f - shut * shut * shut;
    const f32 seep = 1.0f - 0.16f * expf(-age / kSeepSeconds);
    if (m.mGrow > 0.0f)
    {
        const f32 grown = 0.2f + 0.8f * (1.0f - expf(-2.5f * age / m.mGrow));
        DrawFlat(view, look, m.mX, m.mY, m.mZ, m.mAngle, m.mLength * grown, m.mWidth * grown, Left(age), colour);
        return;
    }
    const f32 length = m.mLength * (0.3f + 0.7f * burst) * seep, width = m.mWidth * (0.4f + 0.6f * burst) * seep;
    const f32 back = (length - m.mLength) * 0.5f;
    DrawFlat(view, look, m.mX + cosf(m.mAngle) * back, m.mY + sinf(m.mAngle) * back, m.mZ, m.mAngle, length, width,
             Left(age) * (1.0f - kSoaked * Smooth((age - 0.5f) / 9.0f)), colour);
}

// A pool: a spot that runs out quickly at first, then slowly, over a damp edge that creeps on as the ground takes it.
void DrawPool(const View& view, const Look& look, const Body& b, f32 age)
{
    const f32 left = Unit((static_cast<f32>(kPoolSeconds) - age) / static_cast<f32>(kPoolFade));
    PortWetBlood::Body(age);
    const f32 damp = Smooth((age - 0.5f * b.mSpread) / 8.0f);
    if (damp > 0.0f)
    {
        // Fainter outward.
        for (s32 i = 0; i < 3; i++)
        {
            const f32 size = b.mSize * (0.95f + (0.4f - 0.12f * i) * damp);
            DrawFlat(view, look, b.mX, b.mY, b.mZ, b.mAngle + 0.7f + 1.3f * i, size, size, 0.15f * damp * left, 0x907070);
        }
    }
    const f32 alpha = left * (1.0f - kSoaked * Smooth((age - b.mSpread) / 12.0f));
    for (s32 i = kNumLobes - 1; i >= 0; i--)
    {
        const f32 t = age - 0.3f * i * b.mSpread;
        if (t <= 0.0f)
        {
            continue;
        }
        const f32 grown = 1.0f - expf(-t / b.mSpread);
        const f32 size = b.mSize * (i ? 0.6f : 1.0f) * (0.1f + 0.9f * grown);
        const f32 way = b.mAngle + 2.3f * i, off = i ? 0.27f * b.mSize * (0.5f + 0.5f * grown) : 0.0f;
        DrawFlat(view, look, b.mX + cosf(way) * off, b.mY + sinf(way) * off, b.mZ, b.mAngle + 1.9f * i, size, size, alpha);
    }
}

void DrawRings(const View& view, s32 layer, f64 now)
{
    // A shape at a time, oldest first: marks of one texture and one age share a draw.
    const Mark* pShown[kNumDropShapes][kMaxDrops + kMaxSplatter];
    s32 count[kNumDropShapes] = {};
    const Ring* const pRings[] = {&sDrops, &sSplatter};
    for (const Ring* pRing : pRings)
    {
        for (s32 i = 0; i < pRing->mMax; i++)
        {
            const Mark& m = pRing->mpMarks[(pRing->mNext + i) % pRing->mMax];
            if (m.mBorn > 0.0 && Layer(m.mZ) == layer && (Left(now - m.mBorn) > 0.0f || (now < m.mBorn && m.mFlight > 0.0f)))
            {
                pShown[m.mShape][count[m.mShape]++] = &m;
            }
        }
    }
    for (s32 shape = 0; shape < kNumDropShapes; shape++)
    {
        if (!count[shape])
        {
            continue;
        }
        const Look look = LookOf(shape);
        for (s32 i = 0; i < count[shape]; i++)
        {
            DrawSplatter(view, look, *pShown[shape][i], now);
        }
    }
}

// A part of a ped thrown from (x, y) over the floor at z.
void ThrowPiece(u32 ped, s32 kind, f32 x, f32 y, f32 z, f32 angle, f32 reach)
{
    const s32 bz = static_cast<s32>(z + 0.1f);
    const f32 dx = cosf(angle), dy = sinf(angle);
    WallMark mark = {};
    const f32 wall = WallAhead(x, y, bz, dx, dy, reach, &mark);
    f32 rest = wall < 0.0f ? reach : wall - 0.12f - 0.3f * Random();
    // Back from a ledge or water to where there is a floor.
    while (rest > 0.0f && !Floor(x + dx * rest, y + dy * rest, z))
    {
        rest -= 0.1f;
    }
    rest = rest < 0.0f ? 0.0f : rest;
    Piece& p = sPieces[sNextPiece];
    sNextPiece = (sNextPiece + 1) % kMaxPieces;
    p.mPed = ped;
    p.mKind = kind;
    p.mSize = 0.75f + 0.5f * Random();
    p.mX = x;
    p.mY = y;
    p.mZ = z;
    p.mWall = wall >= 0.0f && rest > wall - 0.5f;
    const f32 hit = p.mWall ? wall - 0.02f : rest * 0.78f;
    p.mHitX = x + dx * hit;
    p.mHitY = y + dy * hit;
    p.mRestX = x + dx * rest;
    p.mRestY = y + dy * rest;
    p.mFly = 0.22f + hit / (2.6f + 1.2f * Random());
    p.mDrop = p.mWall ? 0.4f : 0.3f;
    p.mPop = 0.15f + 0.3f * Random();
    p.mAngle = 6.2832f * Random();
    p.mSpin = (Random() < 0.5f ? -1.0f : 1.0f) * (5.0f + 9.0f * Random());
    p.mBorn = sLastPiece = Now();

    const f32 size = kind == 1 ? 0.24f : 0.15f;
    if (p.mWall && Level() >= 3)
    {
        MarkWall(mark, kPieceOnWall, size, size * 1.1f, p.mFly);
    }
    else if (!p.mWall)
    {
        LayLater(&sSplatter, p.mHitX, p.mHitY, z, angle, size * 1.5f, size, p.mFly);
    }
    // It drips on its way, and bleeds where it lies.
    for (s32 i = 1; i < 5; i++)
    {
        const f32 t = (i + 0.6f * Around()) / 5.0f, width = 0.03f + 0.03f * Random();
        LayLater(&sDrops, x + dx * hit * t + 0.03f * Around(), y + dy * hit * t + 0.03f * Around(), z, angle, width * 1.8f, width, t * p.mFly + 0.1f);
    }
    LayLater(&sSplatter, p.mRestX, p.mRestY, z, angle, size * 1.4f, size * 1.2f, p.mFly + p.mDrop, 5.0f);
}

// The pieces of a layer, those in the air or those at rest.
void DrawPieces(s32 layer, bool flying)
{
    const f64 now = Now();
    if (now - sLastPiece > kPoolSeconds)
    {
        return;
    }
    const View view = CameraView(gViewCamera);
    for (s32 n = 0; n < kMaxPieces; n++)
    {
        const Piece& p = sPieces[(sNextPiece + n) % kMaxPieces];
        const f32 age = static_cast<f32>(now - p.mBorn);
        if (p.mBorn <= 0.0 || age < 0.0f || age > kPoolSeconds || Layer(p.mZ) != layer || (age < p.mFly + p.mDrop) != flying)
        {
            continue;
        }
        f32 x, y, up;
        if (age < p.mFly)
        {
            const f32 t = age / p.mFly;
            x = p.mX + (p.mHitX - p.mX) * t;
            y = p.mY + (p.mHitY - p.mY) * t;
            up = kPieceHeight + ((p.mWall ? kPieceOnWall : 0.0f) - kPieceHeight) * t + 4.0f * p.mPop * t * (1.0f - t);
        }
        else
        {
            // Off the wall and down, or one low bounce.
            const f32 t = Unit((age - p.mFly) / p.mDrop);
            x = p.mHitX + (p.mRestX - p.mHitX) * t;
            y = p.mHitY + (p.mRestY - p.mHitY) * t;
            up = p.mWall ? kPieceOnWall * (1.0f - t * t) : 0.32f * t * (1.0f - t);
        }
        const f32 fast = age < p.mFly ? age : p.mFly, slow = Unit((age - p.mFly) / p.mDrop) * p.mDrop;
        const f32 turn = p.mAngle + p.mSpin * (fast + 0.4f * slow);
        const s16 sprite = static_cast<s16>(gObjectDefinitions->mDef112BaseSpriteIdx + kLimbSprite + p.mKind);
        const sprite_index* pIndex = SpriteIndex(sprite_types_enum::code_obj2_8, sprite);
        Look look = {-1, NULL, pIndex->mWidth - 0.3f, pIndex->mHeight - 0.3f};
        look.mpTexture = gTextureCache_15D8->GetSpriteTexture(sprite_types_enum::code_obj2_8, sprite, palette_types_enum::sprites_2, 0);
        // Nearer the eye the higher it is, more than the map's perspective alone would have it.
        const f32 scale = p.mSize * kPieceScale / 64.0f * (1.0f + 0.7f * up), left = Unit((static_cast<f32>(kPoolSeconds) - age) / static_cast<f32>(kPoolFade));
        const f32 length = pIndex->mHeight * scale, width = pIndex->mWidth * scale;
        const f32 off = 0.015f + 0.5f * up;
        DrawFlat(view, look, x + off, y + off, p.mZ, turn, length, width, 0.45f * left * (1.0f - 0.5f * Unit(up)), 0x000000);
        DrawFlat(view, look, x, y, p.mZ + up, turn, length, width, 1.14f * left);
    }
}
} // namespace

s32 Pieces(Ped* pPed)
{
    f32 x, y, z;
    if (Level() < 1 || bStartNetworkGame || !Where(pPed, &x, &y, &z))
    {
        return 0;
    }
    const f32 g = Ground(x, y, z);
    if (!Floor(x, y, g))
    {
        return 0; // over a slope or water the game's particles find their way
    }
    static const s32 kKinds[] = {1, 2, 3, 4, 5, 0, 2, 3, 0};
    const Wound* pW = FindWound(pPed->mId);
    const bool aimed = pW && pW->mHit != kNoHit && Now() - pW->mTime < kHitKills && (pW->mDirX != 0.0f || pW->mDirY != 0.0f);
    const bool blast = !pW || pW->mHit != kByCar;
    const s32 count = GTA2_COUNTOF_S(kKinds);
    const f32 way = aimed ? atan2f(pW->mDirY, pW->mDirX) : 6.2832f * Random();
    for (s32 i = 0; i < count; i++)
    {
        // By a car the way it drove, by a blast all around, most of them away from it.
        const f32 a = way + (blast ? (Random() < 0.35f ? 3.1416f : 1.3f) : 0.7f) * Around();
        const f32 reach = (blast ? 0.5f + 1.5f * Random() : 0.4f + 1.3f * Random()) * (kKinds[i] == 1 ? 0.5f : 1.0f);
        ThrowPiece(pPed->mId, kKinds[i], x, y, g, a, reach);
    }
    return count;
}

void EndPieces(u32 ped)
{
    for (s32 i = 0; i < kMaxPieces; i++)
    {
        if (sPieces[i].mPed == ped)
        {
            sPieces[i].mBorn = 0.0;
        }
    }
}

void DrawAir(s32 layer)
{
    if (Level() >= 1 && gViewCamera)
    {
        DrawPieces(layer, true);
    }
}

void CarHit(Char* pChar, const Fix16_Point& impact)
{
    if (Level() < 1 || !pChar || !pChar->mpPed || pChar->mpPed->mInvulnerability > 0)
    {
        return;
    }
    const f32 dx = impact.x.ToFloat(), dy = impact.y.ToFloat();
    Wound* pW = TakeWound(pChar->mpPed->mId);
    // A slower car than one that kills outright spills little.
    const f32 speed = sqrtf(dx * dx + dy * dy);
    SetHit(pW, kByCar, dx, dy, speed < kHardHit ? 0.15f : speed / 0.45f, 0.5f);
}

void Blast(Ped* pPed, Fix16 dx, Fix16 dy, bool close)
{
    if (Level() < 1 || !pPed || pPed->mInvulnerability > 0)
    {
        return;
    }
    Wound* pW = TakeWound(pPed->mId);
    // One already flying from it: its first push counts.
    if (pW->mHit != kByBlast || Now() - pW->mTime > 1.0)
    {
        SetHit(pW, kByBlast, dx.ToFloat(), dy.ToFloat(), close ? 1.0f : 0.5f, 0.85f);
    }
}

void Shot(Ped* pPed, s32 model, Ang16 way)
{
    const s32 level = Level();
    f32 x, y, z;
    if (level < 1 || !Where(pPed, &x, &y, &z) || pPed->mCar)
    {
        return;
    }
    f32 force, fan;
    s32 count;
    switch (model)
    {
        case objects::shotgun_bullet_192:
            force = 0.9f;
            fan = 0.55f;
            count = 8;
            break;
        case objects::machine_gun_bullet_254:
            force = 0.6f;
            fan = 0.35f;
            count = 5;
            break;
        case objects::pistol_bullet_265:
            force = 0.4f;
            fan = 0.25f;
            count = 3;
            break;
        default: // burnt or blown up, not shot through
            return;
    }
    Fix16_Point ahead(Fix16(0), Fix16(1));
    ahead.RotateByAngle(way);
    const f32 dx = ahead.x.ToFloat(), dy = ahead.y.ToFloat();
    const f64 now = Now();
    Wound* pW = TakeWound(pPed->mId);
    if (bStartNetworkGame && pW->mHit == kByShot && now - pW->mTime < 0.2 && fabsf(pW->mDirX - dx) + fabsf(pW->mDirY - dy) < 0.01f)
    {
        return; // a network client's resimulated tick
    }
    SetHit(pW, kByShot, dx, dy, force, fan);
    // Out on the far side, along the shot.
    const f32 g = Ground(x, y, z);
    Spray(x, y, g, atan2f(dy, dx), fan, level >= 3 ? count * 3 / 2 : count, 0.25f + 0.55f * force, 0.07f + 0.05f * force);

    const f32 lost = Unit((100 - pPed->get_health()) / 100.0f + 0.25f * force);
    pW->mBleeds = lost > pW->mBleeds ? lost : pW->mBleeds;
    pW->mBleedsUntil = now + 5.0 + 6.0 * lost;
    pW->mDripX = x;
    pW->mDripY = y;
    if (level >= 3)
    {
        // Where the shot went in, on its sprite (blood_effects.cpp's Hit turns a point the same way).
        const Ang16 turned = pPed->mGameObject->mSpritePtr->mRotation;
        const f32 s = Ang16::sine(turned).ToFloat(), c = Ang16::cosine(turned).ToFloat();
        Spot& spot = pW->mSpots[pW->mNumSpots < kMaxSpots ? pW->mNumSpots++ : static_cast<s32>(Random() * kMaxSpots)];
        spot.mX = -(dx * c - dy * s) * 1.6f + 2.4f * Around();
        spot.mY = -(dx * s + dy * c) * 1.6f + 1.2f * Around();
        spot.mSize = 2.6f + 1.6f * force + Random();
        spot.mShape = static_cast<s32>(Random() * kNumDropShapes);
    }
}

void Death(Ped* pPed)
{
    const s32 level = Level();
    f32 x, y, z;
    if (level < 1 || !Where(pPed, &x, &y, &z) || pPed->mCar)
    {
        return;
    }
    const f64 now = Now();
    Wound* pW = FindWound(pPed->mId);
    const s32 cause = pPed->mDeathCause;
    if (!pW && cause == ped_death_cause::explosion_4)
    {
        pW = TakeWound(pPed->mId);
        SetHit(pW, kByBlast, 0.0f, 0.0f, 0.8f, 3.1416f);
    }
    // Burnt, drowned or struck by lightning: none. A death comes once, but for a network client's resimulated tick.
    if (!pW || pW->mHit == kNoHit || now - pW->mTime > kHitKills || (pW->mDied > 0.0 && now - pW->mDied < 5.0))
    {
        return;
    }
    pW->mDied = now;
    pW->mBleedsUntil = 0.0;
    const f32 f = pW->mForce;
    const bool blast = pW->mHit == kByBlast;
    f32 count = 7.0f + 11.0f * f, reach = 0.35f + 0.95f * f, size = 0.15f + 0.13f * f;
    if (pW->mHit == kByShot)
    {
        count *= 0.8f;
        size *= 0.85f;
    }
    if (level >= 3)
    {
        count *= blast ? 2.0f : 1.4f;
        reach *= blast ? 1.35f : 1.15f;
    }
    const f32 g = Ground(x, y, z);
    const f32 angle = atan2f(pW->mDirY, pW->mDirX);
    Spray(x, y, g, angle, pW->mFan, static_cast<s32>(count), reach, size, blast ? kBlastWallReach : kWallReach);
    if (level >= 3 && blast)
    {
        Spray(x, y, g, angle, 3.1416f, 14, reach * 0.9f, size * 0.8f, kBlastWallReach);
    }
    // A shotgun tears a piece out.
    if (level >= 3 && cause == ped_death_cause::shotgun_19 && PortSettings::Gibs() && !bStartNetworkGame && Floor(x, y, g))
    {
        ThrowPiece(pPed->mId, Random() < 0.5f ? 2 : 3, x, y, g, angle + 0.6f * Around(), 0.6f + 0.8f * Random());
    }
}

void Pool(Ped* pPed)
{
    f32 x, y, z;
    const s32 level = Level();
    if (level < 1 || !Where(pPed, &x, &y, &z))
    {
        return;
    }
    const f64 now = Now();
    // A network client's resimulated tick brings it again.
    for (s32 i = 0; i < kMaxBodies; i++)
    {
        if (sBodies[i].mBorn > 0.0 && now - sBodies[i].mBorn < 1.0 && fabsf(sBodies[i].mX - x) < 0.05f && fabsf(sBodies[i].mY - y) < 0.05f)
        {
            return;
        }
    }
    const f32 ground = Ground(x, y, z);
    if (!Floor(x, y, ground))
    {
        return; // on a slope the game's own stays
    }
    const Wound* pW = FindWound(pPed->mId);
    const bool shot = pW && pW->mHit == kByShot;
    Body& b = sBodies[sNextBody];
    sNextBody = (sNextBody + 1) % kMaxBodies;
    b.mX = x;
    b.mY = y;
    b.mZ = ground;
    // The game's is 20 texels across, and level 1 keeps near it. One shot dead goes on bleeding.
    b.mSize = (level < 2 ? 0.36f : shot ? 0.56f : 0.46f) * (0.9f + 0.2f * Random());
    b.mSpread = level < 2 ? 1.8f : shot ? 5.0f : 2.5f;
    b.mAngle = 6.2832f * Random();
    b.mBorn = now;
    b.mSmeared = 0.0;
}

bool Covers(const Sprite* pSprite)
{
    if (pSprite->mSpriteTypeEnum != sprite_types_enum::code_obj2_8 || Level() < 1)
    {
        return false;
    }
    const s32 frame = pSprite->mTypeSpriteIdx - gObjectDefinitions->mDef112BaseSpriteIdx - kPoolSprite;
    if (frame < -1 || frame >= kNumFrames)
    {
        return false;
    }
    const f64 now = Now();
    const f32 x = pSprite->mXy.x.ToFloat(), y = pSprite->mXy.y.ToFloat(), z = pSprite->mZpos.ToFloat();
    for (s32 i = 0; i < kMaxBodies; i++)
    {
        const Body& b = sBodies[i];
        if (b.mBorn > 0.0 && now - b.mBorn < kPoolSeconds + 1.0 && fabsf(b.mX - x) < 0.1f && fabsf(b.mY - y) < 0.1f && fabsf(b.mZ - z) < 0.1f)
        {
            return true;
        }
    }
    return false;
}

void Drop(const Sprite* pDrop, f32 wayX, f32 wayY)
{
    if (Level() < 1)
    {
        return;
    }
    const f32 width = 0.045f + 0.035f * Random();
    const f32 z = pDrop->mZpos.ToFloat();
    Lay(&sDrops, pDrop->mXy.x.ToFloat(), pDrop->mXy.y.ToFloat(), z, atan2f(wayY, wayX), width * (1.2f + 0.8f * Random()), width);
}

void Limb(const Sprite* pLimb, f32 wayX, f32 wayY)
{
    if (Level() < 3)
    {
        return;
    }
    const f32 x = pLimb->mXy.x.ToFloat(), y = pLimb->mXy.y.ToFloat(), z = pLimb->mZpos.ToFloat();
    const f32 angle = atan2f(wayY, wayX);
    // Slid the last bit of its way.
    for (s32 i = 0; i < 3; i++)
    {
        const f32 back = 0.09f * i;
        const f32 width = 0.12f - 0.025f * i;
        Lay(&sSplatter, x - cosf(angle) * back, y - sinf(angle) * back, z, angle + 0.15f * Around(), width * 1.7f, width);
    }
}

void OverBodies(Sprite* pCarSprite)
{
    const Car* pCar = pCarSprite->mCarBcPtr;
    if (Level() < 2 || pCarSprite->mZoom != 0 || !pCar || !pCar->mPhysics)
    {
        return;
    }
    const f32 vx = pCar->mPhysics->mLinvel1.x.ToFloat(), vy = pCar->mPhysics->mLinvel1.y.ToFloat();
    const f32 speed = sqrtf(vx * vx + vy * vy);
    if (speed < 0.02f)
    {
        return;
    }
    const f64 now = Now();
    const f32 cx = pCarSprite->mXy.x.ToFloat(), cy = pCarSprite->mXy.y.ToFloat(), cz = pCarSprite->mZpos.ToFloat();
    const f32 s = Ang16::sine(pCarSprite->mRotation).ToFloat(), c = Ang16::cosine(pCarSprite->mRotation).ToFloat();
    const f32 hw = pCar->GetCarWidth().ToFloat() * 0.5f, hh = pCar->GetCarHeight().ToFloat() * 0.5f;
    for (s32 i = 0; i < kMaxBodies; i++)
    {
        Body& b = sBodies[i];
        const f64 age = now - b.mBorn;
        if (b.mBorn <= 0.0 || age < 0.8 || age > kPoolSeconds || now - b.mSmeared < kSmearAgain || fabsf(b.mZ - cz) > 0.3f)
        {
            continue;
        }
        const f32 dx = b.mX - cx, dy = b.mY - cy;
        if (fabsf(dx * c - dy * s) > hw || fabsf(dx * s + dy * c) > hh)
        {
            continue;
        }
        b.mSmeared = now;
        const f32 angle = atan2f(vy, vx);
        const s32 marks = 3 + static_cast<s32>(Unit(speed / 0.3f) * 3.0f);
        for (s32 k = 0; k < marks; k++)
        {
            const f32 d = 0.14f + 0.13f * k, width = 0.2f - 0.025f * k, off = 0.03f * Around();
            Lay(&sSplatter, b.mX + cosf(angle) * d - sinf(angle) * off, b.mY + sinf(angle) * d + cosf(angle) * off, b.mZ,
                angle + 0.08f * Around(), width * 1.6f, width, 0.05f * k, b.mX, b.mY);
        }
    }
}

void DrawPed(Sprite* pSprite)
{
    const s32 level = Level();
    Char* pChar = level >= 2 && pSprite->mZoom == 0 ? pSprite->AsCharB4() : NULL;
    Ped* pPed = pChar ? pChar->mpPed : NULL;
    if (!pPed)
    {
        return;
    }
    const f64 now = Now();
    const s32 health = pPed->get_health();
    const bool alive = health > 0 && pPed->mPedState1 != ped_state_1::dead_9;
    const bool low = alive && pPed->mPlayer && health <= kLowHealth;
    Wound* pW = low ? TakeWound(pPed->mId) : FindWound(pPed->mId);
    if (!pW)
    {
        return;
    }
    if (pW->mNumSpots > 0 && pPed->mPlayer && health >= 100)
    {
        pW->mNumSpots = 0; // healed
    }
    if (low)
    {
        pW->mTime = pW->mTime > now - kHitKills ? pW->mTime : now - kHitKills; // keeps its place
    }
    f32 bleeds = alive && now < pW->mBleedsUntil ? pW->mBleeds : 0.0f;
    const f32 weak = low ? static_cast<f32>(kLowHealth - health) / kLowHealth * 0.8f + 0.2f : 0.0f;
    bleeds = weak > bleeds ? weak : bleeds;
    if (bleeds > 0.0f)
    {
        const f32 x = pSprite->mXy.x.ToFloat(), y = pSprite->mXy.y.ToFloat();
        const f32 dx = x - pW->mDripX, dy = y - pW->mDripY;
        const f32 gone = sqrtf(dx * dx + dy * dy);
        // Closer together and larger the worse it is.
        if (gone >= 0.5f - 0.36f * bleeds)
        {
            const s32 drops = gone < 1.0f ? 1 + (Random() < bleeds * 0.6f ? 1 : 0) : 0; // none after a jump
            for (s32 i = 0; i < drops; i++)
            {
                const f32 width = 0.035f + 0.04f * bleeds * (0.5f + Random());
                Lay(&sDrops, x + 0.05f * Around(), y + 0.05f * Around(), pSprite->mZpos.ToFloat(), atan2f(dy, dx), width * 1.4f, width);
            }
            pW->mDripX = x;
            pW->mDripY = y;
        }
    }
    if (level < 3 || !pW->mNumSpots)
    {
        return;
    }

    // On its sprite, whose quad is flat: a texel of it is at the same place on the screen and in the world.
    const sprite_index* pIndex = SpriteIndex(pSprite->mSpriteTypeEnum, pSprite->mTypeSpriteIdx);
    const Vert* pV = gSpriteVerts;
    const f32 du = 1.0f / (pV[1].u - pV[0].u), dv = 1.0f / (pV[3].v - pV[0].v);
    const u32 flags = (pSprite->ComputeDrawFlags() & ~0x2380u) | 0x2180u;
    for (s32 n = 0; n < pW->mNumSpots; n++)
    {
        const Spot& spot = pW->mSpots[n];
        // The pose may have nothing there: toward its middle until it does.
        f32 px = 0.0f, py = 0.0f;
        bool on = false;
        for (f32 k = 1.0f; k >= 0.0f && !on; k -= 0.25f)
        {
            px = pIndex->mWidth * 0.5f + spot.mX * k;
            py = pIndex->mHeight * 0.5f + spot.mY * k;
            const s32 tx = static_cast<s32>(px), ty = static_cast<s32>(py);
            on = tx > 0 && ty > 0 && tx < pIndex->mWidth - 1 && ty < pIndex->mHeight - 1 && pIndex->mpData[ty * 256 + tx] &&
                pIndex->mpData[ty * 256 + tx - 1] && pIndex->mpData[ty * 256 + tx + 1];
        }
        if (!on)
        {
            continue;
        }
        Vert verts[8];
        for (s32 i = 0; i < 4; i++)
        {
            const f32 tu = (px + (i == 1 || i == 2 ? 0.5f : -0.5f) * spot.mSize - pV[0].u) * du;
            const f32 tv = (py + (i >= 2 ? 0.5f : -0.5f) * spot.mSize - pV[0].v) * dv;
            for (s32 j = 0; j < 8; j += 4)
            {
                Vert& out = verts[j + i];
                out = pV[j];
                out.x = pV[j].x + tu * (pV[j + 1].x - pV[j].x) + tv * (pV[j + 3].x - pV[j].x);
                out.y = pV[j].y + tu * (pV[j + 1].y - pV[j].y) + tv * (pV[j + 3].y - pV[j].y);
            }
        }
        DrawMark(LookOf(spot.mShape), flags, verts, 0xD0);
    }
}

bool SplatterNear(f32 x, f32 y)
{
    if (Level() < 1)
    {
        return false;
    }
    const f64 now = Now();
    for (s32 i = 0; i < kMaxSplatter; i++)
    {
        const Mark& m = sSplatterMarks[i];
        if (m.mBorn > now - kMarkSeconds && fabsf(m.mX - x) < 1.5f && fabsf(m.mY - y) < 1.5f)
        {
            return true;
        }
    }
    return false;
}

bool PoolAt(f32 poolX, f32 poolY, f32 x, f32 y)
{
    if (Level() < 1)
    {
        return false;
    }
    const f64 now = Now();
    for (s32 i = 0; i < kMaxBodies; i++)
    {
        const Body& b = sBodies[i];
        const f64 age = now - b.mBorn;
        if (b.mBorn <= 0.0 || age < 0.0 || age > kPoolSeconds || fabsf(b.mX - poolX) > 0.1f || fabsf(b.mY - poolY) > 0.1f)
        {
            continue;
        }
        const f32 r = b.mSize * 0.5f * (0.1f + 0.9f * (1.0f - expf(-static_cast<f32>(age) / b.mSpread))) + kTyre;
        if ((x - b.mX) * (x - b.mX) + (y - b.mY) * (y - b.mY) < r * r)
        {
            return true;
        }
    }
    return false;
}

bool SplatterAt(f32 x, f32 y)
{
    const f64 now = Now();
    for (s32 i = 0; i < kMaxSplatter; i++)
    {
        const Mark& m = sSplatterMarks[i];
        // Dry blood leaves no track, nor does a drop.
        if (m.mBorn > now - kMarkSeconds * 0.5 && m.mBorn <= now && m.mWidth > 0.08f && fabsf(m.mX - x) < m.mWidth * 0.5f + kTyre && fabsf(m.mY - y) < m.mWidth * 0.5f + kTyre)
        {
            return true;
        }
    }
    return false;
}

void GroundLayer(s32 layer)
{
    sLayer = layer;
}

void DrawGround()
{
    const s32 layer = sLayer;
    sLayer = -1;
    if (layer < 0 || Level() < 1 || !gViewCamera)
    {
        return;
    }
    const f64 now = Now();
    const View view = CameraView(gViewCamera);
    DrawRings(view, layer, now);
    Look look;
    bool looked = false;
    for (s32 i = 0; i < kMaxBodies; i++)
    {
        const Body& b = sBodies[i];
        const f64 age = now - b.mBorn;
        if (b.mBorn <= 0.0 || age < 0.0 || age > kPoolSeconds || Layer(b.mZ) != layer)
        {
            continue;
        }
        if (!looked)
        {
            look = LookOf(kNumFrames - 1);
            looked = true;
        }
        DrawPool(view, look, b, static_cast<f32>(age));
    }
    PortWetBlood::End();
    DrawPieces(layer, false);
}

void DrawWalls(s32 x, s32 y, s32 z)
{
    if (Now() - sLastWall > kMarkSeconds + kDrySeconds || Level() < 3)
    {
        return;
    }
    const f64 now = Now();
    for (s32 i = 0; i < kMaxWallMarks; i++)
    {
        const WallMark& m = sWalls[i];
        if (m.mX != x || m.mY != y || m.mZ != z || m.mBorn <= 0.0)
        {
            continue;
        }
        const f32 left = Left(now - m.mBorn);
        const View view = CameraView(gViewCamera);
        // The faces the game draws (MapRenderer::DrawLeftSide on): those turned to the camera.
        const bool seen = m.mFace == kLeft ? view.mX < x : m.mFace == kRight ? view.mX > x + 1 : m.mFace == kTop ? view.mY < y : view.mY > y + 1;
        if (left <= 0.0f || !seen)
        {
            continue;
        }
        const f32 age = static_cast<f32>(now - m.mBorn);
        const u32 colour = PortWetBlood::Mark(age);
        const Look look = LookOf(m.mShape);
        // A rectangle on the face, from up the wall down.
        const auto draw = [&](f32 u, f32 top, f32 bottom, f32 width, f32 alpha)
        {
            Vert verts[8];
            for (s32 k = 0; k < 4; k++)
            {
                const f32 along = u + (k == 1 || k == 2 ? 0.5f : -0.5f) * width;
                const f32 v = k >= 2 ? bottom : top, up = z + (v < 0.0f ? 0.0f : v);
                const f32 wx = m.mFace == kLeft ? x : m.mFace == kRight ? x + 1.0f : x + along;
                const f32 wy = m.mFace == kTop ? y : m.mFace == kBottom ? y + 1.0f : y + along;
                GroundVert(view, Rhw(view, up), wx, wy, up, &verts[k]);
            }
            DrawMark(look, gLightingDrawFlag | 0x2180u, verts, static_cast<u32>(kGroundAlpha * left * alpha), colour);
        };
        // It opens as it hits, sags a little and thins as it runs off.
        const f32 open = 0.4f + 0.6f * Smooth(age / kBurstSeconds), sag = 0.25f * m.mHeight * (1.0f - expf(-age / kSeepSeconds));
        draw(m.mU, m.mV + 0.5f * m.mHeight * open, m.mV - 0.5f * m.mHeight * open - sag, m.mWidth * open,
             1.0f - (m.mNumStreams ? 0.25f * Smooth(age / 8.0f) : 0.0f));
        for (s32 n = 0; n < m.mNumStreams; n++)
        {
            const Stream& s = m.mStreams[n];
            if (age <= s.mDelay)
            {
                continue;
            }
            // Slower and slower, hanging now and then before it runs on.
            const f32 t = Unit((age - s.mDelay) / s.mSeconds), turns = 6.2832f * s.mStops;
            const f32 way = 1.0f - powf(1.0f - Unit(t + 0.9f * sinf(turns * t) / turns), 1.4f);
            const f32 tip = s.mV - s.mLength * way;
            draw(s.mU, s.mV + s.mWidth, tip - 0.3f * s.mWidth, s.mWidth, 0.95f);
            // The drop at its tip.
            const f32 drop = s.mWidth * (1.7f - 0.5f * t);
            draw(s.mU, tip + 0.9f * drop, tip - 0.6f * drop, drop, 1.0f);
        }
        PortWetBlood::End();
    }
}

void Reset()
{
    memset(sSplatterMarks, 0, sizeof(sSplatterMarks));
    memset(sDropMarks, 0, sizeof(sDropMarks));
    memset(sWalls, 0, sizeof(sWalls));
    memset(sPieces, 0, sizeof(sPieces));
    memset(sBodies, 0, sizeof(sBodies));
    memset(sWounds, 0, sizeof(sWounds));
    sSplatter.mNext = sDrops.mNext = sNextWall = sNextBody = sNextPiece = 0;
    sLastWall = sLastPiece = -1e9;
}
} // namespace PortGore
