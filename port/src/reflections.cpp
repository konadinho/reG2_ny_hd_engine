#include "reflections.hpp"
#include "Globals.hpp"
#include "block_face.hpp"
#include "day_night.hpp"
#include "enums.hpp"
#include "gtx_0x106C.hpp"
#include "lights.hpp"
#include "map_0x370.hpp"
#include "settings.hpp"
#include <math.h>
#include <string.h>
#include <vector>

#if defined(GTA2_PORT_SDL)
void port_SetWalls(const u8* pRgba, s32 size, s32 layers);
#endif

namespace PortReflections
{
namespace
{
const s32 kSize = 256;
const s32 kLevels = 8;
const s32 kDirections = 8; // from +x toward +y, 45 degrees apart
const s32 kReach = 3;      // blocks
const s32 kNumTiles = 1024;
const s32 kStyleTiles = 992;
const s32 kDx[kDirections] = {1, 1, 0, -1, -1, -1, 0, 1};
const s32 kDy[kDirections] = {0, 1, 1, 1, 0, -1, -1, -1};

const void* spBlocks;
unsigned sGlowBuild;
bool sOn;

struct Colour
{
    f32 r, g, b;
};

// The mean colour of a tile's texels that are not see-through (as minimap_data.cpp's ReadTile), 8-bit: the mod's style
// is made from its HD tiles, so the two agree.
Colour TileColour(u16 tile)
{
    const Colour zero = {0.0f, 0.0f, 0.0f};
    if (tile == 0 || tile >= kStyleTiles)
    {
        return zero;
    }
    const u8* pTexels = gGtx_0x106C->get_tile(tile);
    const s16 palette = gGtx_0x106C->GetTruePalette(palette_types_enum::tiles_1, static_cast<s16>(tile));
    const u8* pPalette = gGtx_0x106C->GetPalData(gGtx_0x106C->get_phys_pal(palette));
    if (!pTexels || !pPalette)
    {
        return zero;
    }
    u32 sum[3] = {0, 0, 0};
    u32 n = 0;
    for (s32 y = 0; y < 64; y += 2)
    {
        for (s32 x = 0; x < 64; x += 2)
        {
            const u8 index = pTexels[y * 256 + x];
            if (index)
            {
                const u8* pColour = pPalette + index * 256;
                sum[0] += pColour[2], sum[1] += pColour[1], sum[2] += pColour[0];
                n++;
            }
        }
    }
    const f32 k = n ? 1.0f / (n * 255.0f) : 0.0f;
    const Colour c = {sum[0] * k, sum[1] * k, sum[2] * k};
    return c;
}

gmp_block_info* Block(s32 x, s32 y, s32 z)
{
    if (x < 0 || y < 0 || z < 0 || x >= kSize || y >= kSize || z >= kLevels)
    {
        return NULL;
    }
    return gMap_0x370->GetBlockOrNull(static_cast<u8>(x), static_cast<u8>(y), static_cast<u8>(z));
}

// The wall between a block and the one step (dx, dy) nearer: drawn as either block's face.
u16 WallTile(s32 x, s32 y, s32 z, s32 dx, s32 dy)
{
    if (const gmp_block_info* pFar = Block(x, y, z))
    {
        const u16 word = dx > 0 ? pFar->mLeft : dx < 0 ? pFar->mRight : dy > 0 ? pFar->mTop : pFar->mBottom;
        if (word & block_face::tile_idx_mask)
        {
            return word & block_face::tile_idx_mask;
        }
    }
    if (const gmp_block_info* pNear = Block(x - dx, y - dy, z))
    {
        const u16 word = dx > 0 ? pNear->mRight : dx < 0 ? pNear->mLeft : dy > 0 ? pNear->mBottom : pNear->mTop;
        return word & block_face::tile_idx_mask;
    }
    return 0;
}

u8 Byte(f32 v)
{
    return static_cast<u8>(v <= 0.0f ? 0 : v >= 1.0f ? 255 : v * 255.0f + 0.5f);
}

void Build(std::vector<u8>* pOut)
{
    // Each column's highest ground a car may stand on, and its highest lid.
    static u8 sGround[kSize][kSize], sTop[kSize][kSize];
    std::vector<Colour> colours(kNumTiles);
    std::vector<bool> known(kNumTiles, false);
    for (s32 y = 0; y < kSize; y++)
    {
        for (s32 x = 0; x < kSize; x++)
        {
            sGround[y][x] = 2;
            sTop[y][x] = 0;
            for (s32 z = 0; z < kLevels; z++)
            {
                const gmp_block_info* pBlock = Block(x, y, z);
                if (pBlock && (pBlock->mLid & block_face::tile_idx_mask) && !(pBlock->mLid & block_face::flat))
                {
                    sTop[y][x] = static_cast<u8>(z + 1);
                    if (GET_BLOCK_TYPE(pBlock->mSlopeType) == 1 || GET_BLOCK_TYPE(pBlock->mSlopeType) == 2)
                    {
                        sGround[y][x] = static_cast<u8>(z + 1);
                    }
                }
            }
        }
    }
    pOut->assign(static_cast<size_t>(kSize) * kSize * kDirections * 2 * 4, 0);
    for (s32 k = 0; k < kDirections; k++)
    {
        const f32 length = kDx[k] && kDy[k] ? 1.4142f : 1.0f;
        for (s32 y = 0; y < kSize; y++)
        {
            for (s32 x = 0; x < kSize; x++)
            {
                f32 highest = 0.0f;
                Colour colour = {0.42f, 0.41f, 0.40f}, glow = {0.0f, 0.0f, 0.0f};
                for (s32 s = 1; s <= kReach; s++)
                {
                    const s32 cx = x + kDx[k] * s, cy = y + kDy[k] * s;
                    if (cx < 0 || cy < 0 || cx >= kSize || cy >= kSize)
                    {
                        break;
                    }
                    const s32 rise = sTop[cy][cx] - sGround[y][x];
                    // Seen from the middle of the column.
                    const f32 angle = rise > 0 ? atanf(rise / ((s - 0.5f) * length)) / 1.5707963f : 0.0f;
                    if (angle <= highest)
                    {
                        continue;
                    }
                    Colour sum = {0.0f, 0.0f, 0.0f}, lit = {0.0f, 0.0f, 0.0f};
                    s32 n = 0;
                    for (s32 z = sGround[y][x]; z < sTop[cy][cx]; z++)
                    {
                        for (s32 side = 0; side < 2; side++)
                        {
                            const s32 dx = side ? 0 : kDx[k], dy = side ? kDy[k] : 0;
                            const u16 rawTile = dx || dy ? WallTile(cx, cy, z, dx, dy) : 0;
                            if (!rawTile)
                            {
                                continue;
                            }
                            const s16 mapped = gGtx_0x106C->GetTile(rawTile);
                            if (mapped <= 0 || mapped >= kStyleTiles)
                            {
                                continue;
                            }
                            const u16 tile = static_cast<u16>(mapped);
                            if (!known[tile])
                            {
                                known[tile] = true;
                                colours[tile] = TileColour(tile);
                            }
                            sum.r += colours[tile].r, sum.g += colours[tile].g, sum.b += colours[tile].b;
                            f32 e[3];
                            if (PortLights::TileGlow(tile, e))
                            {
                                lit.r += e[0], lit.g += e[1], lit.b += e[2];
                            }
                            n++;
                        }
                    }
                    highest = angle;
                    if (n)
                    {
                        colour.r = sum.r / n, colour.g = sum.g / n, colour.b = sum.b / n;
                        glow.r = lit.r / n, glow.g = lit.g / n, glow.b = lit.b / n;
                    }
                }
                u8* p = &(*pOut)[(static_cast<size_t>(k) * kSize * kSize + y * kSize + x) * 4];
                p[0] = Byte(colour.r), p[1] = Byte(colour.g), p[2] = Byte(colour.b), p[3] = Byte(highest);
                p += static_cast<size_t>(kDirections) * kSize * kSize * 4;
                p[0] = Byte(glow.r), p[1] = Byte(glow.g), p[2] = Byte(glow.b), p[3] = 255;
            }
        }
    }
}
} // namespace

void Update()
{
#if defined(GTA2_PORT_SDL)
    if (PortSettings::Reflections() != 2)
    {
        if (sOn)
        {
            sOn = false;
            spBlocks = NULL;
            port_SetWalls(NULL, 0, 0);
        }
        return;
    }
    PortDayNight::UpdateSky();
    if (!gMap_0x370 || !gMap_0x370->mpDmap || !gMap_0x370->mpDmap->mBlock || !gGtx_0x106C || !gGtx_0x106C->has_tiles())
    {
        return;
    }
    // Again once WINDOW LIGHT has read the glow of the level's tiles.
    const void* pBlocks = gMap_0x370->mpDmap->mBlock;
    const unsigned glow = PortLights::TileGlowBuild();
    if (spBlocks == pBlocks && sGlowBuild == glow)
    {
        return;
    }
    spBlocks = pBlocks;
    sGlowBuild = glow;
    sOn = true;
    std::vector<u8> walls;
    Build(&walls);
    port_SetWalls(&walls[0], kSize, kDirections * 2);
#endif
}
} // namespace PortReflections
