#include "glyph_paint.hpp"
#include <map>
#include <sstream>
#include <string>
#include <vector>

using PortGlyphCompose::Canvas;
using PortGlyphCompose::GetGlyphFn;
using PortGlyphCompose::View;

namespace PortGlyphPaint
{
namespace
{
const char kMasks[] = {
#embed "../resources/glyphs/big_font.txt" suffix(, )
    0};

const s32 kHeight = 64;

struct Masks
{
    std::vector<s32> mWidths; // the glyph height, then the widths of A to Z
    std::map<u16, std::vector<std::string>> mLetters;
};

const Masks& LoadMasks()
{
    static Masks masks;
    if (!masks.mWidths.empty())
    {
        return masks;
    }
    std::istringstream in(kMasks);
    std::string line;
    while (std::getline(in, line))
    {
        std::istringstream words(line);
        std::string key;
        words >> key;
        if (key == "metrics")
        {
            s32 v;
            while (words >> v)
            {
                masks.mWidths.push_back(v);
            }
        }
        else if (key == "letter")
        {
            std::string code;
            words >> code;
            std::vector<std::string>& rows = masks.mLetters[static_cast<u16>(std::stoi(code, NULL, 16))];
            for (s32 y = 0; y < kHeight && std::getline(in, line); y++)
            {
                rows.push_back(line);
            }
        }
    }
    return masks;
}

u8 At(const View& v, s32 x, s32 y)
{
    return x >= 0 && y >= 0 && x < v.mWidth && y < v.mHeight ? v.mpPixels[y * v.mStride + x] : 0;
}

s32 Clamp(s32 v, s32 lo, s32 hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

// The font's look, by where a pixel lies in a stroke: H's stems, edges and shadows, E's and T's arms.
struct Painter
{
    View h, e, t;
    s32 w;
    std::vector<std::vector<bool>> ink;

    bool In(s32 x, s32 y) const
    {
        return y >= 0 && y < kHeight && x >= 0 && x < w && ink[y][x];
    }
    s32 Run(s32 x, s32 y, s32 dx, s32 dy) const
    {
        s32 d = 0;
        while (In(x + dx * (d + 1), y + dy * (d + 1)))
        {
            d++;
        }
        return d;
    }
    // A blank run of at most 3 pixels between ink: a slit.
    bool Slit(s32 x, s32 y) const
    {
        if (y < 0 || y >= kHeight || In(x, y))
        {
            return false;
        }
        s32 a = x, b = x;
        while (a >= 0 && !In(a, y))
        {
            a--;
        }
        while (b < w && !In(b, y))
        {
            b++;
        }
        return a >= 0 && b < w && b - a - 1 <= 3;
    }
    bool InkWithin(s32 x, s32 y, s32 dy, s32 n) const
    {
        for (s32 i = 1; i < n; i++)
        {
            if (In(x, y + dy * i))
            {
                return true;
            }
        }
        return false;
    }
    static s32 FillX(s32 x)
    {
        return 4 + x % 6;
    }
    // H's column for the pixel: outline, edge and bevel on each side of a stem or a slit, else fill.
    s32 XRole(s32 x, s32 y) const
    {
        const s32 dl = Run(x, y, -1, 0), dr = Run(x, y, 1, 0);
        if (dl <= 1 && dl <= dr)
        {
            return (Slit(x - dl - 1, y) ? 16 : 1) + dl;
        }
        if (dr <= 1)
        {
            return (Slit(x + dr + 1, y) ? 12 : 27) - dr;
        }
        return FillX(x);
    }
    u8 Ink(s32 x, s32 y) const
    {
        s32 xm = XRole(x, y);
        const s32 du = Run(x, y, 0, -1), dd = Run(x, y, 0, 1);
        const s32 top = y - du, bottom = y + dd;
        if (du <= 1 && du <= dd)
        {
            if (top <= 13)
            {
                return At(h, xm, 12 + du);
            }
            if (du == 0)
            {
                return Slit(x, top - 1) ? At(h, 13, 29) : At(e, 15, 28);
            }
        }
        if (dd <= 3)
        {
            if (bottom >= 55)
            {
                return At(h, xm, 56 - dd);
            }
            if (dd == 0)
            {
                return Slit(x, bottom + 1) ? At(h, 12, 27) : At(t, 3, 21);
            }
            if (dd == 1 && !Slit(x, bottom + 1))
            {
                return At(h, 26, Clamp(y, 14, 52));
            }
        }
        s32 ym = Clamp(y, 14, 52);
        // H's crossbar rows: a slit's edges take the stem rows around them, its fill the fill beside.
        if ((xm == 12 || xm == 16) && ym >= 26 && ym <= 41)
        {
            ym = ym < 34 ? 26 : 41;
        }
        else if (xm >= 11 && xm <= 17 && ym >= 26 && ym <= 41)
        {
            xm = FillX(x);
        }
        return At(h, xm, ym);
    }
    u8 Outside(s32 x, s32 y) const
    {
        if (Slit(x, y) && (InkWithin(x, y, 1, 40) || InkWithin(x, y, -1, 40)))
        {
            s32 j = 1;
            while (!In(x - j, y))
            {
                j++;
            }
            return At(h, j <= 3 ? 12 + j : 14, 20);
        }
        if (In(x + 1, y))
        {
            return At(h, 0, Clamp(y, 11, 56));
        }
        if (In(x, y + 1))
        {
            return y + 1 <= 13 ? At(h, XRole(x, y + 1), 11) : At(e, 15, 27);
        }
        if (In(x - 1, y) || In(x - 2, y))
        {
            return At(h, In(x - 1, y) ? 28 : 29, 30);
        }
        for (s32 k = 1; k <= 3; k++)
        {
            if (!In(x, y - k) && !In(x - k + 1, y - k) && !In(x - k, y - k))
            {
                continue;
            }
            if (y - k >= 55)
            {
                if (In(x, y - k))
                {
                    return At(h, XRole(x, y - k), 56 + k);
                }
                s32 xr = x - 1;
                while (!In(xr, y - k))
                {
                    xr--;
                }
                return At(h, Clamp(27 + x - xr, 0, 29), 56 + k);
            }
            return k <= 2 && !(In(x - 1, y - 1) && !In(x, y - 1)) ? At(t, 3, 21 + k) : 0;
        }
        return 0;
    }
    bool Full(s32 x, s32 y) const
    {
        return In(x, y) && In(x - 1, y) && In(x + 1, y);
    }
    // Where a slit ends against a bar: H's own slit ends, by column from the slit's left stroke.
    s32 SlitEnd(s32 x, s32 y, s32 bar) const
    {
        for (s32 i = -3; i <= 3; i++)
        {
            if (!In(x + i, bar))
            {
                return -1;
            }
        }
        if (Full(x, y))
        {
            return -1;
        }
        s32 a = x, b = x;
        while (a >= 0 && !(In(a, y) && In(a - 1, y) && In(a - 2, y)))
        {
            a--;
        }
        while (b < w && !(In(b, y) && In(b + 1, y) && In(b + 2, y)))
        {
            b++;
        }
        return a >= 0 && b - a - 1 >= 2 && b - a - 1 <= 4 && x > a ? 12 + x - a : -1;
    }
};

bool IsBigFont(GetGlyphFn getGlyph, void* pContext, const Masks& masks)
{
    for (s32 i = 0; i < 26; i++)
    {
        View v;
        if (masks.mWidths.size() != 27 || !getGlyph(pContext, static_cast<u16>('A' + i), &v) || !v.mpPixels ||
            v.mHeight != masks.mWidths[0] || v.mWidth != masks.mWidths[i + 1])
        {
            return false;
        }
    }
    return true;
}
} // namespace

bool Paint(GetGlyphFn getGlyph, void* pContext, u16 letter, Canvas* pOut)
{
    const Masks& masks = LoadMasks();
    const auto found = masks.mLetters.find(letter);
    Painter p;
    if (found == masks.mLetters.end() || !IsBigFont(getGlyph, pContext, masks) || !getGlyph(pContext, 'H', &p.h) ||
        !getGlyph(pContext, 'E', &p.e) || !getGlyph(pContext, 'T', &p.t))
    {
        return false;
    }
    p.w = 0;
    for (const std::string& row : found->second)
    {
        p.w = static_cast<s32>(row.size()) + 8 > p.w ? static_cast<s32>(row.size()) + 8 : p.w;
    }
    p.ink.assign(kHeight, std::vector<bool>(p.w, false));
    for (s32 y = 0; y < kHeight; y++)
    {
        const std::string& row = found->second[y];
        for (s32 x = 0; x < static_cast<s32>(row.size()); x++)
        {
            p.ink[y][x] = row[x] == '#';
        }
    }
    // A dot row over a stroke (at most 2 pixels wide) stands for its outline row, which the outside rule paints.
    const std::vector<std::vector<bool>> mask = p.ink;
    for (s32 y = 1; y < kHeight - 1; y++)
    {
        for (s32 x = 0; x < p.w; x++)
        {
            if (mask[y][x] && !mask[y - 1][x] && mask[y + 1][x])
            {
                s32 a = x, b = x;
                while (a > 0 && mask[y][a - 1])
                {
                    a--;
                }
                while (b + 1 < p.w && mask[y][b + 1])
                {
                    b++;
                }
                if (b - a + 1 <= 2)
                {
                    p.ink[y][x] = false;
                }
            }
        }
    }
    std::vector<u8> px(static_cast<size_t>(p.w) * kHeight, 0);
    for (s32 y = 0; y < kHeight; y++)
    {
        for (s32 x = 0; x < p.w; x++)
        {
            px[y * p.w + x] = p.In(x, y) ? p.Ink(x, y) : p.Outside(x, y);
        }
    }
    for (s32 y = 1; y < kHeight - 1; y++)
    {
        for (s32 x = 0; x < p.w; x++)
        {
            const s32 below = p.SlitEnd(x, y, y - 1), above = p.SlitEnd(x, y, y + 1);
            if (above >= 0)
            {
                px[y * p.w + x] = At(p.h, above, 39);
            }
            else if (below >= 0)
            {
                px[y * p.w + x] = At(p.h, below, 28);
            }
        }
    }
    s32 right = 0;
    for (s32 y = 0; y < kHeight; y++)
    {
        for (s32 x = 0; x < p.w; x++)
        {
            right = px[y * p.w + x] && x > right ? x : right;
        }
    }
    pOut->mWidth = right + 3;
    pOut->mHeight = kHeight;
    pOut->mPixels.assign(static_cast<size_t>(pOut->mWidth) * kHeight, 0);
    for (s32 y = 0; y < kHeight; y++)
    {
        for (s32 x = 0; x < pOut->mWidth; x++)
        {
            pOut->mPixels[y * pOut->mWidth + x] = px[y * p.w + x];
        }
    }
    return true;
}
} // namespace PortGlyphPaint
