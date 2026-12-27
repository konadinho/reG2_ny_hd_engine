#include "glass.hpp"
#include "blood_draw.hpp"
#include "Car.hpp"
#include "Object_5C.hpp"
#include "ang16.hpp"
#include "enums.hpp"
#include "frame_loop.hpp"
#include "gbh_graphics.hpp"
#include "gtx_0x106C.hpp"
#include "registry.hpp"
#include "net_hooks.hpp"
#include "settings.hpp"
#include "sprite.hpp"
#include <math.h>
#include <map>
#include <string.h>
#include <vector>

#if defined(GTA2_PORT_SDL)
bool port_LoadHiresSidecar(u16 spriteIdx, const char* pSuffix, std::vector<u32>* pOut, s32* pW, s32* pH);
u32 port_HiresStyleEpoch();
void port_SetGlass(s32 slot, s32 width, s32 height, const u32* pRgba, u32 version);
void port_DrawParticles(s32 slot, s32 width, s32 height, const u32* pRgba, u32 version, const f32* pCorners, const u32* pColours,
                        s32 count, bool additive);
void port_PlayClip(const char* pPath, float gain, float pan, float rate);
#endif

namespace PortGlass
{
#if !defined(GTA2_PORT_SDL)
void Hit(Car*, Object*) {}
void Clean(Car*) {}
void Begin(Sprite*) {}
void End() {}
void Over(Sprite*) {}
void DrawGround(s32) {}
void Reset() {}
#else
using namespace PortBloodDraw;

namespace
{
const s32 kMaxCars = 48; // past them the car hit the longest ago is forgotten, one off screen first
const s32 kMaxPanes = 16;
const s32 kMaxHits = 6; // a pane's holes
// A pistol or machine gun bullet is worth 2, a shotgun pellet 4. Each pane takes 3, 4 or 5 bullets (2 or 3 pellets)
// before it shatters, by a hash of the car and the pane.
const s32 kBulletWorth = 2, kPelletWorth = 4;
const f32 kTwoPi = 6.2831853f;

u32 Hash(u32 a, u32 b)
{
    u32 h = a * 0x9E3779B1u ^ b * 0x85EBCA77u;
    h ^= h >> 15;
    h *= 0x2C1B3C6Du;
    h ^= h >> 13;
    return h;
}
f32 Frac(u32 h) // 0 to 1 from a hash's bits
{
    return (h & 0xFFFF) / 65535.0f;
}

// A car sprite's glass (sprite_NNNN_glass.png, scripts/build_glass_masks.py) and its windscreen's crack art (_d4).
struct Art
{
    s32 mW = 0, mH = 0; // 0: no glass
    std::vector<u8> mPane; // 0 none, else the pane's number
    std::vector<u8> mEdge; // texels to the pane's edge, 1 at it
    std::vector<u32> mCrack; // the _d4 layer, empty if none
    f32 mCrackX = 0, mCrackY = 0; // its star's middle
};

std::map<u16, Art> sArt;
u32 sArtEpoch;

const Art* GetArt(u16 sprite)
{
    if (sArtEpoch != port_HiresStyleEpoch())
    {
        sArtEpoch = port_HiresStyleEpoch();
        sArt.clear();
    }
    std::map<u16, Art>::iterator it = sArt.find(sprite);
    if (it != sArt.end())
    {
        return it->second.mW ? &it->second : NULL;
    }
    Art& art = sArt[sprite];
    std::vector<u32> px;
    s32 w = 0, h = 0;
    if (!port_LoadHiresSidecar(sprite, "_glass", &px, &w, &h))
    {
        return NULL;
    }
    art.mW = w;
    art.mH = h;
    art.mPane.resize(w * h);
    art.mEdge.assign(w * h, 0);
    for (s32 i = 0; i < w * h; i++)
    {
        const u32 v = px[i] & 0xFF;
        art.mPane[i] = static_cast<u8>(v <= kMaxPanes ? v : 0);
    }
    // City block distance to the pane's edge: down and right, then up and left.
    for (s32 y = 0; y < h; y++)
    {
        for (s32 x = 0; x < w; x++)
        {
            const s32 i = y * w + x;
            const u8 p = art.mPane[i];
            if (p)
            {
                const s32 left = x > 0 && art.mPane[i - 1] == p ? art.mEdge[i - 1] : 0;
                const s32 up = y > 0 && art.mPane[i - w] == p ? art.mEdge[i - w] : 0;
                const s32 d = (left < up ? left : up) + 1;
                art.mEdge[i] = static_cast<u8>(d > 255 ? 255 : d);
            }
        }
    }
    for (s32 y = h - 1; y >= 0; y--)
    {
        for (s32 x = w - 1; x >= 0; x--)
        {
            const s32 i = y * w + x;
            const u8 p = art.mPane[i];
            if (p)
            {
                const s32 right = x < w - 1 && art.mPane[i + 1] == p ? art.mEdge[i + 1] : 0;
                const s32 down = y < h - 1 && art.mPane[i + w] == p ? art.mEdge[i + w] : 0;
                const s32 d = (right < down ? right : down) + 1;
                if (d < art.mEdge[i])
                {
                    art.mEdge[i] = static_cast<u8>(d);
                }
            }
        }
    }
    std::vector<u32> crack;
    s32 cw = 0, ch = 0;
    if (port_LoadHiresSidecar(sprite, "_d4", &crack, &cw, &ch) && cw == w && ch == h)
    {
        f64 sx = 0, sy = 0, n = 0;
        for (s32 i = 0; i < w * h; i++)
        {
            const u8* c = reinterpret_cast<const u8*>(&crack[i]);
            // The bright strokes: the star's middle is where they are densest.
            if (c[3] > 128 && c[0] > 150 && c[1] > 150 && c[2] > 150)
            {
                sx += i % w;
                sy += i / w;
                n++;
            }
        }
        if (n > 0)
        {
            art.mCrack.swap(crack);
            art.mCrackX = static_cast<f32>(sx / n);
            art.mCrackY = static_cast<f32>(sy / n);
        }
    }
    return &art;
}

struct Pane
{
    u8 mDamage;
    u8 mBreak; // the damage it shatters at
    u8 mHits;
    u16 mX[kMaxHits], mY[kMaxHits]; // in the mask's texels
    u32 mSeed[kMaxHits];
};

struct Broken
{
    const Car* mpCar;
    s16 mInstanceId;
    s16 mCarSprite; // a wreck's is another
    u16 mSprite; // the hi-res one
    s16 mLastBullet;
    f64 mLastHit;
    s32 mNumHits;
    bool mShatters;
    u32 mVersion; // of mRgba, 0 never composed
    bool mDirty;
    Pane mPanes[kMaxPanes];
    std::vector<u32> mRgba; // W x 2H: the glass over the car's colour, then in red how much shine is left
};

Broken sCars[kMaxCars];
u32 sVersion;

bool Same(const Broken& b, const Car* pCar)
{
    return b.mpCar == pCar && b.mInstanceId == pCar->mCarSprite->mInstanceId && b.mCarSprite == pCar->mCarSprite->mTypeSpriteIdx;
}

// The layer being composed, clipped to one pane.
struct Canvas
{
    Broken& mB;
    const Art& mArt;
    u8 mPane;

    void Paint(s32 x, s32 y, f32 r, f32 g, f32 b, f32 a, f32 shine)
    {
        if (x < 0 || y < 0 || x >= mArt.mW || y >= mArt.mH || mArt.mPane[y * mArt.mW + x] != mPane)
        {
            return;
        }
        u8* c = reinterpret_cast<u8*>(&mB.mRgba[y * mArt.mW + x]);
        u8* s = reinterpret_cast<u8*>(&mB.mRgba[(mArt.mH + y) * mArt.mW + x]);
        a = a > 1.0f ? 1.0f : a;
        const f32 under = c[3] / 255.0f * (1.0f - a), out = a + under;
        if (out > 0.0f)
        {
            c[0] = static_cast<u8>((r * a + c[0] * under) / out + 0.5f);
            c[1] = static_cast<u8>((g * a + c[1] * under) / out + 0.5f);
            c[2] = static_cast<u8>((b * a + c[2] * under) / out + 0.5f);
            c[3] = static_cast<u8>(out * 255.0f + 0.5f);
        }
        const u8 left = static_cast<u8>(shine * 255.0f + 0.5f);
        if (a > 0.5f && left < s[0])
        {
            s[0] = left;
        }
    }

    // A stroke of the given half width, its alpha falling off over the last texel.
    void Line(f32 x0, f32 y0, f32 x1, f32 y1, f32 half, f32 r, f32 g, f32 b, f32 alpha, f32 shine)
    {
        const f32 dx = x1 - x0, dy = y1 - y0, len2 = dx * dx + dy * dy;
        const s32 lx = static_cast<s32>(floorf((x0 < x1 ? x0 : x1) - half - 1)), hx = static_cast<s32>((x0 > x1 ? x0 : x1) + half + 1);
        const s32 ly = static_cast<s32>(floorf((y0 < y1 ? y0 : y1) - half - 1)), hy = static_cast<s32>((y0 > y1 ? y0 : y1) + half + 1);
        for (s32 y = ly; y <= hy; y++)
        {
            for (s32 x = lx; x <= hx; x++)
            {
                f32 t = len2 > 0.0f ? ((x + 0.5f - x0) * dx + (y + 0.5f - y0) * dy) / len2 : 0.0f;
                t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
                const f32 ex = x + 0.5f - x0 - dx * t, ey = y + 0.5f - y0 - dy * t;
                const f32 cover = half + 0.5f - sqrtf(ex * ex + ey * ey);
                if (cover > 0.0f)
                {
                    Paint(x, y, r, g, b, alpha * (cover > 1.0f ? 1.0f : cover), shine);
                }
            }
        }
    }
};

// A white crack over a dark edge, one straight piece of it.
void Crack(Canvas& canvas, f32 x0, f32 y0, f32 x1, f32 y1, f32 unit, f32 thick)
{
    canvas.Line(x0, y0, x1, y1, unit * 0.34f * thick, 12, 12, 18, 0.55f, 0.5f);
    canvas.Line(x0, y0, x1, y1, unit * 0.15f * thick, 240, 244, 255, 0.95f, 0.5f);
}

// A crack wandering from (x, y) until it leaves the pane at its frame, sometimes with one branch.
void LongCrack(Canvas& canvas, f32 x, f32 y, f32 a, u32 seed, f32 unit, f32 thick, bool branch)
{
    for (s32 i = 0; i < 24; i++)
    {
        const u32 h = Hash(seed, 300 + i);
        a += (Frac(h) - 0.5f) * 0.8f;
        const f32 step = unit * (1.0f + 1.6f * Frac(h >> 8));
        const f32 nx = x + cosf(a) * step, ny = y + sinf(a) * step;
        Crack(canvas, x, y, nx, ny, unit, thick);
        x = nx;
        y = ny;
        thick *= 0.93f;
        if (branch && i == 1 + static_cast<s32>(h % 3))
        {
            LongCrack(canvas, x, y, a + ((h & 16) ? 0.9f : -0.9f), h, unit, thick * 0.75f, false);
        }
        const s32 ix = static_cast<s32>(x), iy = static_cast<s32>(y);
        if (x < 0 || y < 0 || ix >= canvas.mArt.mW || iy >= canvas.mArt.mH || canvas.mArt.mPane[iy * canvas.mArt.mW + ix] != canvas.mPane)
        {
            return;
        }
    }
}

// The radius at angle a (0 to 2 pi) of a ragged outline: n points round it, each between lo and hi.
f32 Ragged(u32 seed, f32 a, s32 n, f32 lo, f32 hi)
{
    const f32 at = a / kTwoPi * n;
    const s32 i = static_cast<s32>(at) % n;
    const f32 t = at - floorf(at);
    const f32 r0 = Frac(Hash(seed, i)), r1 = Frac(Hash(seed, (i + 1) % n));
    return lo + (hi - lo) * (r0 + (r1 - r0) * t);
}

// A bullet hole: a ring of glass crushed to frost, short cracks of unequal length joined here and there, one to three
// long ones to the frame, and the punched hole with its chipped rim. unit: mask texels in one of the 8-bit sprite's.
void Hole(Canvas& canvas, f32 x, f32 y, u32 seed, f32 unit)
{
    const s32 reach = static_cast<s32>(unit * 3.2f) + 1;
    const s32 cx = static_cast<s32>(x), cy = static_cast<s32>(y);
    for (s32 dy = -reach; dy <= reach; dy++)
    {
        for (s32 dx = -reach; dx <= reach; dx++)
        {
            const f32 ex = cx + dx + 0.5f - x, ey = cy + dy + 0.5f - y;
            const f32 d = sqrtf(ex * ex + ey * ey);
            const f32 edge = Ragged(seed ^ 0x51u, atan2f(ey, ex) + kTwoPi / 2.0f, 9, unit * 1.6f, unit * 3.1f);
            const f32 speck = Frac(Hash((cx + dx) * 131 + (cy + dy), seed));
            if (d < edge && speck > 0.3f)
            {
                canvas.Paint(cx + dx, cy + dy, 196 + 56 * speck, 210 + 45 * speck, 222 + 33 * speck, 0.75f * (1.0f - d / edge), 0.45f);
            }
        }
    }

    const s32 rays = 7 + static_cast<s32>(seed % 5);
    f32 knee[12][2];
    for (s32 i = 0; i < rays; i++)
    {
        const u32 h = Hash(seed, 40 + i);
        const f32 a = (i + Frac(h) * 0.8f) / rays * kTwoPi + Frac(seed >> 3) * kTwoPi;
        const f32 len = unit * (2.2f + 5.0f * Frac(h >> 7) * Frac(h >> 13));
        const f32 bend = (Frac(h >> 3) - 0.5f) * 0.7f;
        knee[i][0] = x + cosf(a) * len * 0.5f;
        knee[i][1] = y + sinf(a) * len * 0.5f;
        Crack(canvas, x, y, knee[i][0], knee[i][1], unit, 1.0f);
        Crack(canvas, knee[i][0], knee[i][1], knee[i][0] + cosf(a + bend) * len * 0.5f, knee[i][1] + sinf(a + bend) * len * 0.5f,
              unit, 0.65f);
    }
    for (s32 i = 0; i < rays; i++)
    {
        const s32 j = (i + 1) % rays;
        if (Hash(seed, 100 + i) % 5 < 2)
        {
            Crack(canvas, knee[i][0], knee[i][1], knee[j][0], knee[j][1], unit, 0.55f);
        }
    }

    const s32 longs = 1 + static_cast<s32>((seed >> 9) % 3);
    for (s32 i = 0; i < longs; i++)
    {
        const u32 h = Hash(seed, 200 + i);
        LongCrack(canvas, x, y, Frac(h) * kTwoPi, h, unit, 0.95f, (h >> 20) % 2 == 0);
    }

    for (s32 dy = -reach; dy <= reach; dy++)
    {
        for (s32 dx = -reach; dx <= reach; dx++)
        {
            const f32 ex = cx + dx + 0.5f - x, ey = cy + dy + 0.5f - y;
            const f32 d = sqrtf(ex * ex + ey * ey), a = atan2f(ey, ex) + kTwoPi / 2.0f;
            const f32 hole = Ragged(seed ^ 0xA7u, a, 11, unit * 0.55f, unit * 1.2f);
            const f32 rim = hole + Ragged(seed ^ 0x3Cu, a, 13, unit * 0.2f, unit * 0.75f);
            const f32 speck = Frac(Hash((cy + dy) * 131 + (cx + dx), seed));
            if (d < hole)
            {
                canvas.Paint(cx + dx, cy + dy, 7, 8, 11, 1.0f, 0.0f);
            }
            else if (d < rim)
            {
                canvas.Paint(cx + dx, cy + dy, 186 + 66 * speck, 200 + 55 * speck, 212 + 43 * speck, 0.96f, 0.4f);
            }
        }
    }
}

// Today's windscreen crack art with its middle at the hit, mirrored by the hash.
void CrackArt(Canvas& canvas, const Art& art, f32 x, f32 y, u32 seed)
{
    if (art.mCrack.empty())
    {
        return;
    }
    const f32 mx = (seed & 8) ? -1.0f : 1.0f, my = (seed & 16) ? -1.0f : 1.0f;
    const s32 reach = art.mW / 3;
    for (s32 dy = -reach; dy <= reach; dy++)
    {
        for (s32 dx = -reach; dx <= reach; dx++)
        {
            const s32 sx = static_cast<s32>(art.mCrackX + dx * mx), sy = static_cast<s32>(art.mCrackY + dy * my);
            if (sx < 0 || sy < 0 || sx >= art.mW || sy >= art.mH)
            {
                continue;
            }
            const u8* c = reinterpret_cast<const u8*>(&art.mCrack[sy * art.mW + sx]);
            // Its strokes only, not the specks of paint around them.
            const s32 hi = c[0] > c[1] ? (c[0] > c[2] ? c[0] : c[2]) : (c[1] > c[2] ? c[1] : c[2]);
            const s32 lo = c[0] < c[1] ? (c[0] < c[2] ? c[0] : c[2]) : (c[1] < c[2] ? c[1] : c[2]);
            if (c[3] > 64 && hi - lo < 50)
            {
                canvas.Paint(static_cast<s32>(x) + dx, static_cast<s32>(y) + dy, c[0], c[1], c[2], c[3] / 255.0f * 0.9f, 0.5f);
            }
        }
    }
}

void Compose(Broken& b, const Art& art, f32 unit)
{
    const s32 w = art.mW, h = art.mH;
    b.mRgba.assign(w * h * 2, 0);
    for (s32 i = w * h; i < w * h * 2; i++)
    {
        b.mRgba[i] = 0xFF0000FF; // full shine
    }
    for (s32 p = 0; p < kMaxPanes; p++)
    {
        const Pane& pane = b.mPanes[p];
        if (!pane.mHits)
        {
            continue;
        }
        Canvas canvas = {b, art, static_cast<u8>(p + 1)};
        if (b.mShatters && pane.mDamage >= pane.mBreak)
        {
            // Its middle and depth, for the jagged glass left along the frame.
            f64 cx = 0, cy = 0, n = 0;
            s32 deepest = 1;
            for (s32 i = 0; i < w * h; i++)
            {
                if (art.mPane[i] == p + 1)
                {
                    cx += i % w;
                    cy += i / w;
                    n++;
                    deepest = art.mEdge[i] > deepest ? art.mEdge[i] : deepest;
                }
            }
            if (n == 0)
            {
                continue;
            }
            cx /= n;
            cy /= n;
            // A narrow pane (a side window) keeps shorter teeth, or nothing of the dark inside would show.
            const bool narrow = deepest < unit * 3.0f;
            const f32 most = deepest * (narrow ? 0.35f : 0.6f);
            const f32 rim = unit * (narrow ? 0.2f : 0.45f);
            for (s32 i = 0; i < w * h; i++)
            {
                if (art.mPane[i] != p + 1)
                {
                    continue;
                }
                const s32 x = i % w, y = i / w;
                // Teeth round the frame: a sector's depth from the hash, a point in its middle.
                const f32 around = (atan2f(static_cast<f32>(y - cy), static_cast<f32>(x - cx)) / kTwoPi + 0.5f) * 28.0f;
                const s32 sector = static_cast<s32>(around) % 28;
                const u32 seed = Hash(pane.mSeed[0], sector);
                const f32 tooth = 1.0f - fabsf((around - floorf(around)) * 2.0f - 1.0f);
                f32 jag = unit * (0.35f + 2.6f * Frac(seed) * tooth);
                jag = jag > most ? most : jag;
                const f32 d = art.mEdge[i];
                const f32 noise = Frac(Hash(x * 7 + y * 131, pane.mSeed[0])) * 10.0f - 5.0f;
                if (d > jag)
                {
                    canvas.Paint(x, y, 17 + noise, 18 + noise, 22 + noise, 0.97f, 0.0f);
                }
                else if (d > jag - rim)
                {
                    canvas.Paint(x, y, 226, 240, 248, 0.95f, 0.45f);
                }
                else
                {
                    canvas.Paint(x, y, 132 + noise, 160 + noise, 170 + noise, 0.8f, 0.3f);
                }
            }
            continue;
        }
        // Cracked: the whole pane mirrors less.
        for (s32 i = 0; i < w * h; i++)
        {
            if (art.mPane[i] == p + 1)
            {
                reinterpret_cast<u8*>(&b.mRgba[w * h + i])[0] = 165;
            }
        }
        for (s32 i = 0; i < pane.mHits; i++)
        {
            if (p == 0 && i == 0)
            {
                CrackArt(canvas, art, pane.mX[i] + 0.5f, pane.mY[i] + 0.5f, pane.mSeed[i]);
            }
            Hole(canvas, pane.mX[i] + 0.5f, pane.mY[i] + 0.5f, pane.mSeed[i], unit);
        }
    }
}

// ------------------------------------------------------------------------------------------------ flying, lying glass

const s32 kMaxPatches = 24;
const s32 kMaxShards = 96;
const f64 kLie = 20.0, kFade = 3.0; // seconds a patch glitters, and fades over the last of them
const f32 kBounce = 0.18f; // seconds, the one bounce after the fall
const f32 kWindow = 0.2f; // blocks above the patch's ground a shard starts

struct Shard
{
    f32 mX, mY, mVX, mVY; // blocks, blocks a second
    f32 mSize; // half its width in blocks
    f32 mFall, mPop; // seconds it takes to come down, and its speed upward at the start
    u32 mSeed;
    f64 mBorn; // a little after the hit for some, so that they don't leave together
};

struct Patch
{
    f64 mBorn; // its first shard's, 0 none
    f32 mZ;
    const Car* mpCar;
    s32 mCount;
    Shard mShards[kMaxShards];
};

Patch sPatches[kMaxPatches];
u32 sLayers;

// Shards thrown from (x, y) toward (dx, dy), a unit vector. A shattered pane's are more, start over a wider place, and
// come with fine glitter.
void Throw(const Car* pCar, f32 x, f32 y, f32 z, f32 dx, f32 dy, s32 count, bool small, u32 seed)
{
    const f64 now = PortFrameLoop::WorldSeconds();
    const s32 glitter = small ? 0 : 20;
    Patch* p = NULL;
    Patch* pOld = &sPatches[0];
    for (s32 i = 0; i < kMaxPatches; i++)
    {
        Patch& q = sPatches[i];
        // A burst of fire on one car shares a patch.
        if (q.mBorn > 0.0 && q.mpCar == pCar && now - q.mBorn < 1.0 && q.mCount + count + glitter <= kMaxShards &&
            fabsf(q.mShards[0].mX - x) < 0.6f && fabsf(q.mShards[0].mY - y) < 0.6f)
        {
            p = &q;
        }
        if (q.mBorn < pOld->mBorn)
        {
            pOld = &q;
        }
    }
    if (!p)
    {
        p = pOld;
        p->mBorn = now;
        p->mZ = z;
        p->mpCar = pCar;
        p->mCount = 0;
    }
    sLayers |= 1u << Layer(z);
    for (s32 i = 0; i < count + glitter && p->mCount < kMaxShards; i++)
    {
        const u32 h = Hash(seed, 500 + i), h2 = Hash(h, 7);
        const bool fine = i >= count;
        const f32 spread = (Frac(h) - 0.5f) * 2.3f; // radians
        const f32 speed = (small ? 0.2f : 0.3f) + Frac(h >> 9) * (small ? 0.4f : 1.2f);
        const f32 c = cosf(spread), s = sinf(spread), wide = small ? 0.02f : 0.09f;
        Shard& sh = p->mShards[p->mCount++];
        sh.mX = x + (Frac(h2) - 0.5f) * wide;
        sh.mY = y + (Frac(h2 >> 8) - 0.5f) * wide;
        sh.mVX = (dx * c - dy * s) * speed;
        sh.mVY = (dx * s + dy * c) * speed;
        // Most are small, a few are chunks.
        const f32 big = Frac(h >> 16);
        sh.mSize = (fine ? 0.25f : (small ? 0.4f : 0.65f + big * big * 2.0f)) / 64.0f;
        sh.mFall = 0.4f + 0.35f * Frac(h2 >> 4);
        sh.mPop = 0.15f + 0.7f * Frac(h2 >> 16);
        sh.mSeed = Hash(h, i);
        sh.mBorn = now + Frac(h2 >> 11) * (small ? 0.03f : 0.14f);
    }
}

// The mask's pane under the car's texel (x, y) of the 8-bit sprite.
s32 PaneAt(const Art& art, const sprite_index* pIndex, f32 x, f32 y)
{
    const s32 mx = static_cast<s32>(floorf(x * art.mW / pIndex->mWidth)), my = static_cast<s32>(floorf(y * art.mH / pIndex->mHeight));
    return mx >= 0 && my >= 0 && mx < art.mW && my < art.mH ? art.mPane[my * art.mW + mx] : 0;
}

bool OnCar(const sprite_index* pIndex, f32 x, f32 y)
{
    const s32 ix = static_cast<s32>(floorf(x)), iy = static_cast<s32>(floorf(y));
    return ix >= 0 && iy >= 0 && ix < pIndex->mWidth && iy < pIndex->mHeight && pIndex->mpData[iy * 256 + ix] != 0;
}

bool OffView(const Car* pCar)
{
    if (!gViewCamera || !pCar->mCarSprite)
    {
        return false;
    }
    const View view = CameraView(gViewCamera);
    const f32 z = pCar->mCarSprite->mZpos.ToFloat();
    return OffScreen(view, Rhw(view, z), pCar->mCarSprite->mXy.x.ToFloat(), pCar->mCarSprite->mXy.y.ToFloat());
}

// A pane breaking (data/hires/fx/glass_smash.wav): quiet, at the SFX volume, fainter and to one side the farther the
// car is from the middle of the view.
void Smash(f32 x, f32 y, u32 seed)
{
    if (!gViewCamera)
    {
        return;
    }
    const View view = CameraView(gViewCamera);
    const f32 dx = x - view.mX, dy = y - view.mY;
    const f32 loud = 1.0f - sqrtf(dx * dx + dy * dy) / 10.0f;
    const f32 pan = dx / 8.0f;
    if (loud > 0.0f)
    {
        port_PlayClip("data/hires/fx/glass_smash.wav", 0.35f * (loud > 1.0f ? 1.0f : loud) * gRegistry.Get_Sound_Setting("SFXVol", 127) / 127.0f,
                      pan < -0.6f ? -0.6f : (pan > 0.6f ? 0.6f : pan), 0.92f + 0.18f * Frac(seed >> 5));
    }
}

const s32 kShardTex = 8;
u32 sShardPixels[kShardTex * kShardTex];
} // namespace

void Hit(Car* pCar, Object* pBullet)
{
    if (gPortNoDraw || !PortSettings::ShatteredGlass() || !pCar || !pCar->mCarSprite || !pBullet || !pBullet->mSprite || !gGtx_0x106C)
    {
        return;
    }
    const s32 model = pBullet->mModel;
    if (model != objects::pistol_bullet_265 && model != objects::machine_gun_bullet_254 && model != objects::shotgun_bullet_192)
    {
        return;
    }
    if (pCar->mWreckCountdown)
    {
        return;
    }
    const Sprite* pSprite = pCar->mCarSprite;
    const u16 sprite = static_cast<u16>(gGtx_0x106C->GetSpriteTrueIndex(pSprite->mSpriteTypeEnum, pSprite->mTypeSpriteIdx));
    const Art* pArt = GetArt(sprite);
    if (!pArt)
    {
        return;
    }
    const sprite_index* pIndex = SpriteIndex(pSprite->mSpriteTypeEnum, pSprite->mTypeSpriteIdx);

    // The bullet's place and way in the car's own space, in its 8-bit sprite's texels (64 a block), the front at +y.
    const f32 sin = Ang16::sine(pSprite->mRotation).ToFloat(), cos = Ang16::cosine(pSprite->mRotation).ToFloat();
    const f32 rx = (pBullet->mSprite->mXy.x - pSprite->mXy.x).ToFloat(), ry = (pBullet->mSprite->mXy.y - pSprite->mXy.y).ToFloat();
    const f32 lx = (rx * cos - ry * sin) * 64.0f + pIndex->mWidth / 2.0f;
    const f32 ly = (rx * sin + ry * cos) * 64.0f + pIndex->mHeight / 2.0f;
    const f32 vx = Ang16::sine(pBullet->mSprite->mRotation).ToFloat(), vy = Ang16::cosine(pBullet->mSprite->mRotation).ToFloat();
    f32 ux = vx * cos - vy * sin, uy = vx * sin + vy * cos;
    const f32 ulen = sqrtf(ux * ux + uy * uy);
    if (ulen <= 0.0f)
    {
        return;
    }
    ux /= ulen;
    uy /= ulen;

    // From outside the car along the shot: where it meets the body, then the first pane within half the car's length.
    const f32 reach = static_cast<f32>(pIndex->mWidth + pIndex->mHeight);
    f32 entry = -reach;
    while (entry < reach && !OnCar(pIndex, lx + ux * entry, ly + uy * entry))
    {
        entry += 0.25f;
    }
    s32 pane = 0;
    f32 t = entry;
    for (; t < entry + pIndex->mHeight / 2.0f && t < reach; t += 0.25f)
    {
        pane = PaneAt(*pArt, pIndex, lx + ux * t, ly + uy * t);
        if (pane)
        {
            break;
        }
    }
    if (!pane)
    {
        return;
    }
    // A little into the pane, so that its star isn't cut in half by the frame.
    for (s32 i = 0; i < 10 && PaneAt(*pArt, pIndex, lx + ux * (t + 0.25f), ly + uy * (t + 0.25f)) == pane; i++)
    {
        t += 0.25f;
    }

    const f64 now = PortFrameLoop::WorldSeconds();
    Broken* pB = NULL;
    for (s32 i = 0; i < kMaxCars && !pB; i++)
    {
        if (Same(sCars[i], pCar))
        {
            pB = &sCars[i];
        }
    }
    // A network client's resimulated tick brings the bullet again.
    if (pB && pB->mLastBullet == pBullet->mSprite->mInstanceId && now - pB->mLastHit < 0.5)
    {
        return;
    }
    if (!pB)
    {
        // A free slot, else the one hit longest ago of those off screen, else of all.
        for (s32 pass = 0; pass < 3 && !pB; pass++)
        {
            for (s32 i = 0; i < kMaxCars; i++)
            {
                Broken& c = sCars[i];
                const bool take = pass == 0 ? !c.mpCar : (pass == 2 || (c.mpCar && OffView(c.mpCar)));
                if (take && (!pB || c.mLastHit < pB->mLastHit))
                {
                    pB = &c;
                }
            }
        }
        pB->mpCar = pCar;
        pB->mInstanceId = pSprite->mInstanceId;
        pB->mCarSprite = pSprite->mTypeSpriteIdx;
        pB->mSprite = sprite;
        pB->mNumHits = 0;
        pB->mVersion = 0;
        memset(pB->mPanes, 0, sizeof(pB->mPanes));
    }
    pB->mShatters = !pCar->IsFlagSet(car_flag::Bulletproof);
    pB->mLastBullet = pBullet->mSprite->mInstanceId;
    pB->mLastHit = now;

    Pane& p = pB->mPanes[pane - 1];
    if (!p.mBreak)
    {
        const u32 h = Hash(Hash(static_cast<u16>(pSprite->mInstanceId), pB->mSprite), 1000 + pane);
        p.mBreak = static_cast<u8>(kBulletWorth * (3 + h % 3));
    }
    const bool gone = pB->mShatters && p.mDamage >= p.mBreak;
    if (gone)
    {
        return; // through the hole
    }
    const u32 seed = Hash(Hash(static_cast<u16>(pSprite->mInstanceId), pB->mSprite), pB->mNumHits++);
    const f32 hx = lx + ux * t, hy = ly + uy * t;
    if (p.mHits < kMaxHits)
    {
        p.mX[p.mHits] = static_cast<u16>(hx * pArt->mW / pIndex->mWidth);
        p.mY[p.mHits] = static_cast<u16>(hy * pArt->mH / pIndex->mHeight);
        p.mSeed[p.mHits] = seed;
        p.mHits++;
    }
    const s32 worth = model == objects::shotgun_bullet_192 ? kPelletWorth : kBulletWorth;
    p.mDamage = static_cast<u8>(p.mDamage + worth > 200 ? 200 : p.mDamage + worth);
    pB->mDirty = true;
    const bool shatters = pB->mShatters && p.mDamage >= p.mBreak;

    // The glass flies out of the car: from the car's middle through the pane's place, back where the shot came from.
    f32 ox = (hx - pIndex->mWidth / 2.0f) / pIndex->mWidth - ux * 0.5f;
    f32 oy = (hy - pIndex->mHeight / 2.0f) / pIndex->mHeight - uy * 0.5f;
    const f32 olen = sqrtf(ox * ox + oy * oy);
    if (olen > 0.0f)
    {
        ox /= olen;
        oy /= olen;
    }
    // Back to the world (the inverse of the turn above). A shattered pane's start a little out, clear of the car's side.
    const f32 wx = ox * cos + oy * sin, wy = -ox * sin + oy * cos;
    const f32 px = (hx - pIndex->mWidth / 2.0f) / 64.0f, py = (hy - pIndex->mHeight / 2.0f) / 64.0f;
    const f32 x = pSprite->mXy.x.ToFloat() + px * cos + py * sin, y = pSprite->mXy.y.ToFloat() - px * sin + py * cos;
    const s32 count = shatters ? 30 + static_cast<s32>(seed % 16) : 4 + static_cast<s32>(seed % 4);
    const f32 out = shatters ? 0.12f : 0.06f;
    if (shatters)
    {
        Smash(x, y, seed);
    }
    Throw(pCar, x + wx * out, y + wy * out, pSprite->mZpos.ToFloat(), wx, wy, count, !shatters, seed);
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

void Begin(Sprite* pSprite)
{
    if (!PortSettings::ShatteredGlass())
    {
        return;
    }
    const Car* pCar = pSprite->AsCar();
    if (!pCar)
    {
        return;
    }
    for (s32 i = 0; i < kMaxCars; i++)
    {
        Broken& b = sCars[i];
        if (b.mpCar != pCar)
        {
            continue;
        }
        // Another car in the slot, or this one a wreck: the wreck's art shows its own damage.
        if (!Same(b, pCar))
        {
            b.mpCar = NULL;
            return;
        }
        const Art* pArt = GetArt(b.mSprite);
        if (!pArt)
        {
            return;
        }
        if (b.mDirty || !b.mVersion)
        {
            const sprite_index* pIndex = SpriteIndex(pSprite->mSpriteTypeEnum, pSprite->mTypeSpriteIdx);
            Compose(b, *pArt, static_cast<f32>(pArt->mW) / pIndex->mWidth);
            b.mVersion = ++sVersion;
            b.mDirty = false;
        }
        port_SetGlass(i, pArt->mW, pArt->mH * 2, b.mRgba.data(), b.mVersion);
        return;
    }
}

void End()
{
    port_SetGlass(-1, 0, 0, NULL, 0);
}

void LoadShardArt()
{
    if (sShardPixels[kShardTex * kShardTex / 2 + kShardTex / 2])
    {
        return;
    }
    for (s32 y = 0; y < kShardTex; y++)
    {
        for (s32 x = 0; x < kShardTex; x++)
        {
            const f32 d = fabsf(x + 0.5f - kShardTex / 2) + fabsf(y + 0.5f - kShardTex / 2);
            const f32 a = d < kShardTex / 2 - 1 ? 1.0f : (d < kShardTex / 2 ? 0.5f : 0.0f);
            sShardPixels[y * kShardTex + x] = 0x00FFFFFFu | static_cast<u32>(a * 255.0f) << 24;
        }
    }
}

f32 sCorners[kMaxPatches * kMaxShards * 2 * 28];
u32 sColours[kMaxPatches * kMaxShards * 2];

// One splinter: a lopsided four cornered quad, half length r, turned.
void Quad(const View& view, s32& count, f32 x, f32 y, f32 z, f32 r, f32 turn, u32 colour)
{
    const f32 rhw = Rhw(view, z);
    const f32 ax = cosf(turn) * r * 1.7f, ay = sinf(turn) * r * 1.7f;
    const f32 bx = -sinf(turn) * r * 0.9f, by = cosf(turn) * r * 0.9f;
    const f32 wx[4] = {x - ax, x - bx * 0.5f, x + ax * 0.6f, x + bx}, wy[4] = {y - ay, y - by * 0.5f, y + ay * 0.6f, y + by};
    const f32 us[4] = {0, 1, 1, 0}, vs[4] = {0, 0, 1, 1};
    for (s32 c = 0; c < 4; c++)
    {
        f32* o = &sCorners[(count * 4 + c) * 7];
        o[0] = view.mScale * (wx[c] - view.mX) * rhw + view.mCentreX;
        o[1] = view.mScale * (wy[c] - view.mY) * rhw + view.mCentreY;
        o[2] = us[c];
        o[3] = vs[c];
        o[4] = wx[c];
        o[5] = wy[c];
        o[6] = z;
    }
    sColours[count++] = colour;
}

// A patch's shards in the air (falling) or at rest, their shadows first.
void AddShards(const View& view, const Patch& p, f64 now, bool falling, s32& count)
{
    for (s32 pass = falling ? 0 : 1; pass < 2; pass++)
    {
        for (s32 k = 0; k < p.mCount; k++)
        {
            const Shard& s = p.mShards[k];
            const f32 age = static_cast<f32>(now - s.mBorn);
            if (age < 0.0f || age >= kLie || (age < s.mFall + kBounce) != falling)
            {
                continue;
            }
            // Out and down from the window, one small bounce and slide, then at rest.
            const f32 t1 = age < s.mFall ? age : s.mFall;
            const f32 t2 = age < s.mFall ? 0.0f : (age - s.mFall < kBounce ? age - s.mFall : kBounce);
            const f32 x = s.mX + s.mVX * (t1 + t2 * 0.35f), y = s.mY + s.mVY * (t1 + t2 * 0.35f);
            f32 up = 0.0f;
            if (age < s.mFall)
            {
                const f32 g = 2.0f * (kWindow + s.mPop * s.mFall) / (s.mFall * s.mFall);
                up = kWindow + s.mPop * t1 - 0.5f * g * t1 * t1;
            }
            else if (age < s.mFall + kBounce)
            {
                up = 0.05f * 4.0f * (t2 / kBounce) * (1.0f - t2 / kBounce);
            }
            up = up > 0.0f ? up : 0.0f;
            const f32 z = p.mZ + up + 1.0f / 128.0f;
            if (OffScreen(view, Rhw(view, z), x, y))
            {
                continue;
            }
            const f32 spun = age < s.mFall ? age : s.mFall;
            const f32 turn = Frac(s.mSeed) * kTwoPi + spun * (8.0f + 16.0f * Frac(s.mSeed >> 4));
            // Higher is nearer the eye, drawn larger than the map's perspective alone would.
            const f32 r = s.mSize * (1.0f + up * 2.5f);
            if (pass == 0)
            {
                // The shadow, to the lower right, closing in on the shard as it comes down.
                const f32 a = 120.0f - 200.0f * up;
                Quad(view, count, x + up * 0.55f, y + up * 0.55f, p.mZ + 1.0f / 256.0f, s.mSize, turn,
                     static_cast<u32>(a > 40.0f ? a : 40.0f) << 24);
                continue;
            }
            // Glitter: now and then a shard catches the light, a falling one as it tumbles.
            const f32 spark = powf(0.5f + 0.5f * sinf(static_cast<f32>(now) * (2.0f + 3.0f * Frac(s.mSeed >> 8)) + turn * 3.0f), 8.0f);
            const f32 fade = age > kLie - kFade ? (kLie - age) / static_cast<f32>(kFade) : 1.0f;
            const u32 a = static_cast<u32>(fade * (falling ? 215.0f + 40.0f * spark : 185.0f + 70.0f * spark));
            const u32 v = static_cast<u32>(165.0f + 90.0f * spark);
            Quad(view, count, x, y, z, r, turn, a << 24 | (v - 20) << 16 | (v - 4) << 8 | v);
        }
    }
}

void DrawGround(s32 layer)
{
    if (layer < 0 || !(sLayers & 1u << layer) || !PortSettings::ShatteredGlass() || !gViewCamera)
    {
        return;
    }
    LoadShardArt();
    const View view = CameraView(gViewCamera);
    const f64 now = PortFrameLoop::WorldSeconds();
    bool live = false;
    s32 count = 0;
    for (s32 i = 0; i < kMaxPatches; i++)
    {
        const Patch& p = sPatches[i];
        if (p.mBorn > 0.0 && Layer(p.mZ) == layer && now - p.mBorn <= kLie + 1.0)
        {
            live = true;
            AddShards(view, p, now, false, count);
        }
    }
    if (!live)
    {
        sLayers &= ~(1u << layer);
    }
    if (count)
    {
        port_DrawParticles(3, kShardTex, kShardTex, sShardPixels, 1, sCorners, sColours, count, false);
    }
}

// Falling glass is over the car it came out of, so it is drawn after that car's quad.
void Over(Sprite* pSprite)
{
    const Car* pCar = pSprite->AsCar();
    if (!pCar || !PortSettings::ShatteredGlass() || !gViewCamera)
    {
        return;
    }
    const f64 now = PortFrameLoop::WorldSeconds();
    s32 count = 0;
    for (s32 i = 0; i < kMaxPatches; i++)
    {
        const Patch& p = sPatches[i];
        // A patch takes shards for a second, each in the air for 1.1 at most.
        if (p.mBorn > 0.0 && p.mpCar == pCar && now - p.mBorn < 2.5)
        {
            LoadShardArt();
            AddShards(CameraView(gViewCamera), p, now, true, count);
        }
    }
    if (count)
    {
        port_DrawParticles(3, kShardTex, kShardTex, sShardPixels, 1, sCorners, sColours, count, false);
    }
}

void Reset()
{
    for (s32 i = 0; i < kMaxCars; i++)
    {
        sCars[i].mpCar = NULL;
        sCars[i].mLastHit = 0.0;
    }
    for (s32 i = 0; i < kMaxPatches; i++)
    {
        sPatches[i].mBorn = 0.0;
    }
    sLayers = 0;
    sArt.clear();
}
#endif
} // namespace PortGlass
