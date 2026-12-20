#include "glyph_compose.hpp"
#include <algorithm>
#include <math.h>
#include <string.h>

namespace PortGlyphCompose
{
namespace
{
enum Mark
{
    kAcute,
    kTilde,
    kDot,
    kOgonek,
    kStroke,
};

struct Letter
{
    u16 mCodePoint;
    char mBase;
    Mark mMark;
};

const Letter kTable[] = {
    {0x0104, 'A', kOgonek}, {0x0105, 'a', kOgonek}, {0x0106, 'C', kAcute}, {0x0107, 'c', kAcute},
    {0x0118, 'E', kOgonek}, {0x0119, 'e', kOgonek}, {0x0141, 'L', kStroke}, {0x0142, 'l', kStroke},
    {0x0143, 'N', kAcute},  {0x0144, 'n', kAcute},  {0x015A, 'S', kAcute},  {0x015B, 's', kAcute},
    {0x0179, 'Z', kAcute},  {0x017A, 'z', kAcute},  {0x017B, 'Z', kDot},    {0x017C, 'z', kDot},
    {0x00C3, 'A', kTilde},  {0x00E3, 'a', kTilde},  {0x00D5, 'O', kTilde},  {0x00F5, 'o', kTilde},
};

// Accented letters of the western glyph codes and their base letters, the mark's donors: upper case, lower case.
struct Donor
{
    u16 mGlyph;
    char mBase;
};
const Donor kAcuteDonors[2][3] = {{{143, 'O'}, {129, 'A'}, {135, 'E'}}, {{166, 'o'}, {152, 'a'}, {158, 'e'}}};
const Donor kTildeDonors[2][1] = {{{173, 'N'}}, {{174, 'n'}}};
const Donor kDotDonors[2][2] = {{{145, 'O'}, {137, 'E'}}, {{168, 'o'}, {160, 'e'}}};
const Donor kCedillaDonors[2][1] = {{{133, 'C'}}, {{156, 'c'}}};

struct Pixel
{
    s32 mX;
    s32 mY;
    u8 mColour;
};

struct Ink
{
    bool mAny;
    s32 mLeft, mRight, mTop, mBottom;
};

u8 At(const View& v, s32 x, s32 y)
{
    return x >= 0 && y >= 0 && x < v.mWidth && y < v.mHeight ? v.mpPixels[y * v.mStride + x] : 0;
}

Ink InkOf(const View& v)
{
    Ink ink = {false, 0, 0, 0, 0};
    for (s32 y = 0; y < v.mHeight; y++)
    {
        for (s32 x = 0; x < v.mWidth; x++)
        {
            if (At(v, x, y))
            {
                if (!ink.mAny)
                {
                    ink = {true, x, x, y, y};
                }
                ink.mLeft = x < ink.mLeft ? x : ink.mLeft;
                ink.mRight = x > ink.mRight ? x : ink.mRight;
                ink.mTop = y < ink.mTop ? y : ink.mTop;
                ink.mBottom = y > ink.mBottom ? y : ink.mBottom;
            }
        }
    }
    return ink;
}

bool Get(GetGlyphFn getGlyph, void* pContext, u16 code, View* pOut)
{
    return getGlyph(pContext, code, pOut) && pOut->mpPixels && InkOf(*pOut).mAny;
}

// The donor's shift against its base letter over the base's rows: the accented letter can be wider.
s32 AlignX(const View& donor, const View& base, const Ink& baseInk)
{
    s32 best = 0;
    s32 bestMiss = 1 << 30;
    for (s32 dx = -4; dx <= 4; dx++)
    {
        s32 miss = 0;
        for (s32 y = baseInk.mTop; y <= baseInk.mBottom; y++)
        {
            for (s32 x = -4; x < base.mWidth + 4; x++)
            {
                miss += At(donor, x + dx, y) != At(base, x, y);
            }
        }
        if (miss < bestMiss || (miss == bestMiss && (dx < 0 ? -dx : dx) < (best < 0 ? -best : best)))
        {
            best = dx;
            bestMiss = miss;
        }
    }
    return best;
}

// The donor's mark in its base letter's coordinates: above the base's top, or from its bottom row down.
bool ExtractMark(GetGlyphFn getGlyph, void* pContext, const Donor& donor, s32 shift, bool below, std::vector<Pixel>* pMark,
                 Ink* pBaseInk)
{
    View d, b;
    if (!Get(getGlyph, pContext, static_cast<u16>(donor.mGlyph + shift), &d) || !Get(getGlyph, pContext, static_cast<u8>(donor.mBase), &b))
    {
        return false;
    }
    const Ink baseInk = InkOf(b);
    const s32 dx = AlignX(d, b, baseInk);
    pMark->clear();
    for (s32 y = 0; y < d.mHeight; y++)
    {
        const bool inRows = below ? y >= baseInk.mBottom : y < baseInk.mTop;
        for (s32 x = 0; inRows && x < d.mWidth; x++)
        {
            const u8 c = At(d, x, y);
            if (c && (y > baseInk.mBottom || y < baseInk.mTop || c != At(b, x - dx, y)))
            {
                pMark->push_back({x - dx, y, c});
            }
        }
    }
    *pBaseInk = baseInk;
    return !pMark->empty();
}

template <typename T, size_t N>
bool ExtractFrom(GetGlyphFn getGlyph, void* pContext, const T (&donors)[N], s32 shift, bool below, std::vector<Pixel>* pMark,
                 Ink* pBaseInk)
{
    for (size_t i = 0; i < N; i++)
    {
        if (ExtractMark(getGlyph, pContext, donors[i], shift, below, pMark, pBaseInk))
        {
            return true;
        }
    }
    return false;
}

void Bounds(const std::vector<Pixel>& mark, s32* pLeft, s32* pRight, s32* pTop, s32* pBottom)
{
    *pLeft = *pTop = 1 << 30;
    *pRight = *pBottom = -(1 << 30);
    for (const Pixel& p : mark)
    {
        *pLeft = p.mX < *pLeft ? p.mX : *pLeft;
        *pRight = p.mX > *pRight ? p.mX : *pRight;
        *pTop = p.mY < *pTop ? p.mY : *pTop;
        *pBottom = p.mY > *pBottom ? p.mY : *pBottom;
    }
}

// Some fonts have a plain A as glyph 128, before À: their accented letters all sit one code later.
s32 WesternShift(GetGlyphFn getGlyph, void* pContext)
{
    View a, first;
    if (!Get(getGlyph, pContext, 'A', &a) || !Get(getGlyph, pContext, 128, &first) || a.mWidth != first.mWidth ||
        a.mHeight != first.mHeight)
    {
        return 0;
    }
    for (s32 y = 0; y < a.mHeight; y++)
    {
        for (s32 x = 0; x < a.mWidth; x++)
        {
            if (At(a, x, y) != At(first, x, y))
            {
                return 0;
            }
        }
    }
    return 1;
}

// The leftmost 8-connected part of the mark: one dot of a dieresis. Where an outline joins the dots, the part left of
// the emptiest column of the mark's middle third.
std::vector<Pixel> FirstPart(const std::vector<Pixel>& mark)
{
    std::vector<bool> taken(mark.size(), false);
    size_t start = 0;
    for (size_t i = 1; i < mark.size(); i++)
    {
        start = mark[i].mX < mark[start].mX ? i : start;
    }
    std::vector<size_t> todo(1, start);
    taken[start] = true;
    std::vector<Pixel> part;
    while (!todo.empty())
    {
        const Pixel p = mark[todo.back()];
        todo.pop_back();
        part.push_back(p);
        for (size_t i = 0; i < mark.size(); i++)
        {
            const s32 ax = mark[i].mX - p.mX, ay = mark[i].mY - p.mY;
            if (!taken[i] && ax >= -1 && ax <= 1 && ay >= -1 && ay <= 1)
            {
                taken[i] = true;
                todo.push_back(i);
            }
        }
    }
    s32 l, r, t, b;
    Bounds(mark, &l, &r, &t, &b);
    if (part.size() < mark.size())
    {
        return part;
    }
    s32 split = (l + r) / 2, fewest = 1 << 30;
    for (s32 x = l + (r - l) / 3; x <= r - (r - l) / 3; x++)
    {
        s32 count = 0;
        for (const Pixel& p : mark)
        {
            count += p.mX == x;
        }
        if (count < fewest)
        {
            fewest = count;
            split = x;
        }
    }
    part.clear();
    for (const Pixel& p : mark)
    {
        if (p.mX < split)
        {
            part.push_back(p);
        }
    }
    return part;
}

// How the font draws a stroke's edges, from a reference letter's stem (L or I): the colours from the outside in on
// each side (anti-aliasing, outline, bevel, and on the shadowed sides the drop shadow), and the fill row by row (the
// font's vertical gradient).
struct Edges
{
    std::vector<u8> mSide[4]; // left, right, top, bottom
    std::vector<u8> mFill;    // by row of the glyph box
    s32 mInner;               // the stem's width inside its edges
};

enum Side
{
    kLeft,
    kRight,
    kTop,
    kBottom,
};

bool EdgesOf(const View& ref, Edges* pOut)
{
    const Ink ink = InkOf(ref);
    if (!ink.mAny)
    {
        return false;
    }
    const s32 ym = ink.mTop + (ink.mBottom - ink.mTop) * 2 / 5;
    s32 a = ink.mLeft;
    while (a <= ink.mRight && !At(ref, a, ym))
    {
        a++;
    }
    s32 b = a;
    while (At(ref, b + 1, ym))
    {
        b++;
    }
    const s32 run = b - a + 1;
    // The fill: the commonest colour inside the run's end pixels.
    s32 count[256] = {};
    for (s32 x = run >= 3 ? a + 1 : a; x <= (run >= 3 ? b - 1 : b); x++)
    {
        count[At(ref, x, ym)]++;
    }
    s32 fill = 1;
    // A two pixel stem's tie goes to the colour the letter uses most.
    s32 total[256] = {};
    for (s32 i = 0; i < ref.mWidth * ref.mHeight; i++)
    {
        total[At(ref, i % ref.mWidth, i / ref.mWidth)]++;
    }
    for (s32 i = 1; i < 256; i++)
    {
        fill = count[i] > count[fill] || (count[i] == count[fill] && total[i] > total[fill]) ? i : fill;
    }
    Edges& e = *pOut;
    for (std::vector<u8>& side : e.mSide)
    {
        side.clear();
    }
    for (s32 x = a; x <= b && At(ref, x, ym) != fill && x - a < run / 2; x++)
    {
        e.mSide[kLeft].push_back(At(ref, x, ym));
    }
    for (s32 x = b; x >= a && At(ref, x, ym) != fill && b - x < run / 2; x--)
    {
        e.mSide[kRight].push_back(At(ref, x, ym));
    }
    const s32 left = static_cast<s32>(e.mSide[kLeft].size()), right = static_cast<s32>(e.mSide[kRight].size());
    e.mInner = run - left - right > 1 ? run - left - right : 1;
    const s32 xm = (a + left + b - right) / 2;
    // Top and bottom down and up the stem's middle column, up to the colour a little further in.
    s32 top = ink.mTop, bottom = ink.mBottom;
    while (top < ink.mBottom && !At(ref, xm, top))
    {
        top++;
    }
    while (bottom > top && !At(ref, xm, bottom))
    {
        bottom--;
    }
    const u8 topInner = At(ref, xm, top + left + 2), bottomInner = At(ref, xm, bottom - right - 2);
    for (s32 i = 0; i < left + 2 && top + i < bottom && At(ref, xm, top + i) != topInner; i++)
    {
        e.mSide[kTop].push_back(At(ref, xm, top + i));
    }
    for (s32 i = 0; i < right + 2 && bottom - i > top && At(ref, xm, bottom - i) != bottomInner; i++)
    {
        e.mSide[kBottom].push_back(At(ref, xm, bottom - i));
    }
    // The fill of each row from the middle column inside the edges, the nearest such row's past them.
    const s32 from = top + static_cast<s32>(e.mSide[kTop].size());
    const s32 to = bottom - static_cast<s32>(e.mSide[kBottom].size()) > from ? bottom - static_cast<s32>(e.mSide[kBottom].size()) : from;
    e.mFill.assign(ref.mHeight > 0 ? ref.mHeight : 1, static_cast<u8>(fill));
    for (s32 y = 0; y < ref.mHeight; y++)
    {
        const s32 row = y < from ? from : (y > to ? to : y);
        const u8 c = At(ref, xm, row);
        e.mFill[y] = c ? c : static_cast<u8>(fill);
    }
    return true;
}

// A band, column x0 + i from row tops[i] to bottoms[i], drawn as the font draws its strokes: the top and bottom
// sides' colours down from the column's ends, the left and right sides' in from the band's ends, the row's fill
// inside. Over the letter's own inside (past its edges on every side) the letter is kept, so no edge of the band
// crosses it; the letter's edges under the band take the band's colours, so none crosses the band.
std::vector<Pixel> PaintBand(s32 x0, const std::vector<s32>& tops, const std::vector<s32>& bottoms, s32 h, const View& letter,
                             const Edges& edges)
{
    const s32 n = static_cast<s32>(tops.size());
    const s32 size[4] = {static_cast<s32>(edges.mSide[kLeft].size()), static_cast<s32>(edges.mSide[kRight].size()),
                         static_cast<s32>(edges.mSide[kTop].size()), static_cast<s32>(edges.mSide[kBottom].size())};
    const auto depth = [&](s32 x, s32 y, s32 dx, s32 dy)
    {
        s32 d = 0;
        while (d < 64 && At(letter, x + dx * (d + 1), y + dy * (d + 1)))
        {
            d++;
        }
        return d;
    };
    std::vector<Pixel> out;
    for (s32 i = 0; i < n; i++)
    {
        const s32 x = x0 + i;
        for (s32 y = tops[i]; y <= bottoms[i]; y++)
        {
            if (y < 0 || y >= h)
            {
                continue;
            }
            if (At(letter, x, y) && depth(x, y, -1, 0) >= size[kLeft] && depth(x, y, 1, 0) >= size[kRight] &&
                depth(x, y, 0, -1) >= size[kTop] && depth(x, y, 0, 1) >= size[kBottom])
            {
                continue;
            }
            // On a tie the shadowed sides first: a corner takes the shadow.
            const s32 d[4] = {i, n - 1 - i, y - tops[i], bottoms[i] - y};
            const s32 order[4] = {kBottom, kRight, kTop, kLeft};
            s32 best = -1;
            for (s32 k : order)
            {
                if (d[k] < size[k] && (best < 0 || d[k] < d[best]))
                {
                    best = k;
                }
            }
            const u8 c = best >= 0 ? edges.mSide[best][d[best]] : edges.mFill[y < static_cast<s32>(edges.mFill.size()) ? y : edges.mFill.size() - 1];
            out.push_back({x, y, c});
        }
    }
    return out;
}

// A wave from x0 for w columns around row mid, rising and falling amp pixels, thick pixels high: each column's span,
// joined to the previous one's on a steep part.
void Wave(s32 w, f32 mid, f32 amp, s32 thick, std::vector<s32>* pTops, std::vector<s32>* pBottoms)
{
    s32 prev = 0;
    for (s32 i = 0; i < w; i++)
    {
        const f32 t = w > 1 ? -0.1f + 1.2f * i / (w - 1) : 0.0f;
        const s32 y0 = static_cast<s32>(floorf(mid - amp * sinf(t * 6.2831853f) - (thick - 1) * 0.5f + 0.5f));
        pTops->push_back(i && prev + thick < y0 ? prev + thick : y0);
        pBottoms->push_back(i && prev > y0 + thick ? prev - 1 : y0 + thick - 1);
        prev = y0;
    }
}

// A tilde over the rows an acute takes, down to just over the letter, as wide as the acute and a half. Where the
// rows leave the font's edges no room to wave, a one pixel core with a one pixel outline instead.
std::vector<Pixel> DrawTilde(const std::vector<Pixel>& acute, s32 letterTop, s32 targetCentre2, s32 boxH, const Edges& edges)
{
    s32 left, right, top, bottom;
    Bounds(acute, &left, &right, &top, &bottom);
    const s32 thick = static_cast<s32>(edges.mSide[kTop].size()) + 1 + static_cast<s32>(edges.mSide[kBottom].size());
    const s32 lowest = letterTop - 1 > bottom ? letterTop - 1 : bottom;
    const s32 h = lowest - top + 1;
    s32 w = (right - left + 1) * 3 / 2;
    if (h >= thick + 2)
    {
        w = w < thick + 3 ? thick + 3 : w;
        std::vector<s32> tops, bottoms;
        Wave(w, lowest - (h - 1) * 0.5f, (h - thick) * 0.5f, thick, &tops, &bottoms);
        const View none = {0, 0, 0, NULL};
        return PaintBand((targetCentre2 - (w - 1)) / 2, tops, bottoms, boxH, none, edges);
    }
    const bool outlined = !edges.mSide[kTop].empty();
    const s32 ring = outlined ? 1 : 0;
    w = right - left + 3 < 5 ? 5 : right - left + 3;
    std::vector<s32> tops, bottoms;
    Wave(w, top + ring + 0.5f, 0.5f, 1, &tops, &bottoms);
    const s32 x0 = (targetCentre2 - (w - 1)) / 2;
    const auto core = [&](s32 x, s32 y) { return x >= x0 && x < x0 + w && y >= tops[x - x0] && y <= bottoms[x - x0]; };
    std::vector<Pixel> out;
    for (s32 y = top; y <= top + 2 + 2 * ring && y < boxH; y++)
    {
        for (s32 x = x0 - ring; x < x0 + w + ring; x++)
        {
            bool near = false;
            for (s32 a = 0; a < 9 && ring && !near; a++)
            {
                near = core(x + a % 3 - 1, y + a / 3 - 1);
            }
            if (core(x, y))
            {
                out.push_back({x, y, edges.mFill[y < static_cast<s32>(edges.mFill.size()) ? y : edges.mFill.size() - 1]});
            }
            else if (near)
            {
                out.push_back({x, y, edges.mSide[kTop][0]});
            }
        }
    }
    return out;
}

// Ł's stroke: a short slanted bar across the stem, as thick as the letter's foot, in the font's edges and fill; a
// foot and a half past the stem on the left, a stem and a half on the right, clear of the foot.
std::vector<Pixel> DrawStroke(const View& base, const Ink& ink, const Edges& fontEdges)
{
    // Top and bottom without the fill's first rows: an edge no deeper than the sides' less their inner bevel.
    Edges edges = fontEdges;
    const s32 sideLeft = static_cast<s32>(edges.mSide[kLeft].size()), sideRight = static_cast<s32>(edges.mSide[kRight].size());
    edges.mSide[kTop].resize(std::min(edges.mSide[kTop].size(), static_cast<size_t>(sideLeft > 2 ? sideLeft - 1 : 1)));
    edges.mSide[kBottom].resize(std::min(edges.mSide[kBottom].size(), static_cast<size_t>(sideRight > 2 ? sideRight - 1 : 1)));
    const s32 midY = (ink.mTop + ink.mBottom) / 2;
    s32 stemL = ink.mLeft;
    while (stemL <= ink.mRight && !At(base, stemL, midY))
    {
        stemL++;
    }
    s32 stemR = stemL;
    while (At(base, stemR + 1, midY))
    {
        stemR++;
    }
    const s32 edgeLeft = static_cast<s32>(edges.mSide[kLeft].size());
    const s32 edgeTop = static_cast<s32>(edges.mSide[kTop].size()), edgeBottom = static_cast<s32>(edges.mSide[kBottom].size());
    // The foot's thickness inside its edges, down the column just inside its right end.
    const s32 footX = ink.mRight - static_cast<s32>(edges.mSide[kRight].size()) - 1;
    s32 footTop = ink.mBottom;
    while (footTop > ink.mTop && At(base, footX, footTop - 1))
    {
        footTop--;
    }
    s32 core = ink.mBottom - footTop + 1 - edgeTop - edgeBottom;
    core = core < 2 ? 2 : (core > edges.mInner ? edges.mInner : core);
    const s32 thick = edgeTop + core + edgeBottom;
    const s32 x0 = stemL - edgeLeft - core * 3 / 2, x1 = stemR + edges.mInner * 3 / 2 + sideRight;
    // Gentle enough over a wide stem that the two sides still overlap and read as one bar.
    const f32 flat = 0.5f * static_cast<f32>(thick) / static_cast<f32>(stemR - stemL + 1);
    const f32 slope = flat < 0.6f ? (flat > 0.3f ? flat : 0.3f) : 0.6f;
    const f32 cx = (stemL + stemR) * 0.5f;
    f32 cy = ink.mTop + (ink.mBottom - ink.mTop + 1) * 0.55f;
    // The bar's right end ends a row over the foot.
    const f32 lowest = footTop - 2 + (x1 - cx) * slope - (thick - 1) * 0.5f;
    cy = cy > lowest ? lowest : cy;
    std::vector<s32> tops, bottoms;
    for (s32 x = x0; x <= x1; x++)
    {
        const s32 y0 = static_cast<s32>(floorf(cy - (x - cx) * slope - (thick - 1) * 0.5f + 0.5f));
        tops.push_back(y0);
        bottoms.push_back(y0 + thick - 1);
    }
    const View none = {0, 0, 0, NULL};
    return PaintBand(x0, tops, bottoms, base.mHeight, none, edges);
}

// Ł's stroke where the stem is at most two pixels inside its edges: a one pixel diagonal as a pixel artist draws it,
// left of the stem a row lower, right of it a row and two rows higher, over the stem's edges but never its fill. An
// outlined font rings it with its outline and drop shadow; others end it with the stem's right edge.
std::vector<Pixel> DrawPixelStroke(const View& base, const Ink& ink, const Edges& edges)
{
    const s32 midY = (ink.mTop + ink.mBottom) / 2;
    s32 stemL = ink.mLeft;
    while (stemL <= ink.mRight && !At(base, stemL, midY))
    {
        stemL++;
    }
    s32 stemR = stemL;
    while (At(base, stemR + 1, midY))
    {
        stemR++;
    }
    const std::vector<u8>* side = edges.mSide;
    const s32 edgeLeft = static_cast<s32>(side[kLeft].size()), edgeRight = static_cast<s32>(side[kRight].size());
    // Outlined: the left edge's colour all round, under a drop shadow on the right and bottom if any.
    const u8 outline = edgeLeft ? side[kLeft][0] : 0;
    const auto has = [&](s32 k) { return (!side[k].empty() && side[k][0] == outline) || (side[k].size() > 1 && side[k][1] == outline); };
    const bool outlined = edgeLeft && !side[kTop].empty() && side[kTop][0] == outline && has(kRight) && has(kBottom);
    const u8 shadow = outlined && side[kRight][0] != outline && side[kRight][0] == side[kBottom][0] ? side[kRight][0] : 0;
    const s32 y = ink.mTop + (ink.mBottom - ink.mTop + 1) / 2 - 1;
    const auto fill = [&](s32 row) { return edges.mFill[row < static_cast<s32>(edges.mFill.size()) ? row : edges.mFill.size() - 1]; };
    std::vector<Pixel> out;
    for (s32 x = stemL - 1; x < stemL + edgeLeft; x++)
    {
        out.push_back({x, y + 1, fill(y + 1)});
    }
    for (s32 x = stemR - edgeRight + 1; x <= stemR; x++)
    {
        out.push_back({x, y, fill(y)});
    }
    out.push_back({stemR + 1, y - 1, fill(y - 1)});
    const size_t core = out.size();
    const auto free = [&](s32 x, s32 row, u8 under)
    {
        for (size_t i = 0; i < out.size(); i++)
        {
            if (out[i].mX == x && out[i].mY == row)
            {
                return false;
            }
        }
        const u8 c = At(base, x, row);
        return (!c || (under && c == under)) && row >= 0 && row < base.mHeight;
    };
    if (outlined)
    {
        for (size_t i = 0; i < core; i++)
        {
            for (s32 a = 0; a < 9; a++)
            {
                const s32 x = out[i].mX + a % 3 - 1, row = out[i].mY + a / 3 - 1;
                if (free(x, row, shadow))
                {
                    out.push_back({x, row, outline});
                }
            }
        }
        for (size_t i = 0, n = shadow ? out.size() : 0; i < n; i++)
        {
            if (free(out[i].mX + 1, out[i].mY + 1, 0))
            {
                out.push_back({out[i].mX + 1, out[i].mY + 1, shadow});
            }
        }
    }
    else if (edgeRight && free(stemR + 2, y - 1, 0))
    {
        out.push_back({stemR + 2, y - 1, side[kRight][0]});
    }
    return out;
}

bool FontEdges(GetGlyphFn getGlyph, void* pContext, Edges* pOut)
{
    View ref;
    return (Get(getGlyph, pContext, 'L', &ref) && EdgesOf(ref, pOut)) || (Get(getGlyph, pContext, 'I', &ref) && EdgesOf(ref, pOut));
}
// Letters assembled from pieces of the font's own: rows and runs of other letters, mirrored letters, marks. Where a
// pixel's neighbourhood differs from the one it had in its letter, it is repainted in the font's edges and fill.
struct Img
{
    s32 w = 0, h = 0;
    std::vector<u8> px;
    u8 At(s32 x, s32 y) const
    {
        return x >= 0 && y >= 0 && x < w && y < h ? px[y * w + x] : 0;
    }
    void Set(s32 x, s32 y, u8 c)
    {
        if (x >= 0 && y >= 0 && x < w && y < h)
        {
            px[y * w + x] = c;
        }
    }
};

Img NewImg(s32 w, s32 h)
{
    Img g;
    g.w = w;
    g.h = h;
    g.px.assign(static_cast<size_t>(w) * h, 0);
    return g;
}

Img ImgOf(const View& v)
{
    Img g = NewImg(v.mWidth, v.mHeight);
    for (s32 y = 0; y < v.mHeight; y++)
    {
        for (s32 x = 0; x < v.mWidth; x++)
        {
            g.Set(x, y, At(v, x, y));
        }
    }
    return g;
}

View ViewOf(const Img& g)
{
    return {g.w, g.h, g.w, g.px.data()};
}

struct Run
{
    s32 l, r;
};

std::vector<Run> RunsOf(const Img& g, s32 y)
{
    std::vector<Run> runs;
    for (s32 x = 0; x < g.w; x++)
    {
        if (g.At(x, y) && !g.At(x - 1, y))
        {
            runs.push_back({x, x});
        }
        if (g.At(x, y))
        {
            runs.back().r = x;
        }
    }
    return runs;
}

// Ink pixels next to (x, y) in a direction, up to 15.
s32 Reach(const Img& g, s32 x, s32 y, s32 dx, s32 dy)
{
    s32 d = 0;
    while (d < 15 && g.At(x + dx * (d + 1), y + dy * (d + 1)))
    {
        d++;
    }
    return d;
}

const s32 kDirs[4][2] = {{-1, 0}, {1, 0}, {0, -1}, {0, 1}}; // as Side: left, right, top, bottom

// The font's metrics and stroke style.
struct Style
{
    GetGlyphFn mGet;
    void* mpContext;
    s32 mShift;
    Img mL;
    s32 mStemWidth;            // L's stem, edges and shadow included
    s32 mStemTop, mStemBottom; // L's rows of the stem alone
    std::vector<u8> mSide[4];  // left and right from L's stem, top and bottom from E's middle arm
    s32 mCapTop, mBase;        // H's ink rows
    s32 mXTop;                 // x's ink top, -1 in a font without lower case
    s32 mBearing, mGap;        // H's blank columns before and after
    f32 mSlant;                // x shift per row up of an italic font's stems
    std::vector<bool> mFillSet; // by colour
};

bool Native(const Style& st, u16 code, Img* pOut)
{
    View v;
    if (!Get(st.mGet, st.mpContext, static_cast<u16>(code >= 128 ? code + st.mShift : code), &v))
    {
        return false;
    }
    *pOut = ImgOf(v);
    return true;
}

Run StemRun(const Style& st, s32 y)
{
    const s32 row = y < st.mStemTop ? st.mStemTop : (y > st.mStemBottom ? st.mStemBottom : y);
    const std::vector<Run> runs = RunsOf(st.mL, row);
    return runs.empty() ? Run{0, 0} : runs[0];
}

u8 Fill(const Style& st, s32 y)
{
    const s32 row = y < st.mStemTop ? st.mStemTop : (y > st.mBase - static_cast<s32>(st.mSide[kBottom].size()) ? st.mBase - static_cast<s32>(st.mSide[kBottom].size()) : y);
    const std::vector<Run> runs = RunsOf(st.mL, row);
    const s32 x = runs.empty() ? 0 : runs[0].l + st.mStemWidth / 2;
    const u8 c = st.mL.At(x, row);
    return c ? c : st.mL.At(StemRun(st, y).l + st.mStemWidth / 2, StemRun(st, y).l ? st.mStemTop : st.mStemTop);
}

// The colours inside L's stem edges: the font's fill, its gradient and dithering.
bool IsFill(const Style& st, u8 c, s32 y)
{
    (void)y;
    return c && st.mFillSet[c];
}

// A colour of row from in the colour of row to: the font's vertical gradient, through L's stem.
u8 Recolour(const Style& st, u8 c, s32 from, s32 to)
{
    if (from == to || !c)
    {
        return c;
    }
    const auto clampRow = [&](s32 y) { return y < st.mStemTop ? st.mStemTop : (y > st.mStemBottom ? st.mStemBottom : y); };
    const s32 a = clampRow(from), b = clampRow(to);
    if (a == b)
    {
        return c;
    }
    const Run ra = StemRun(st, a), rb = StemRun(st, b);
    for (s32 i = 0; i <= ra.r - ra.l && i <= rb.r - rb.l; i++)
    {
        if (st.mL.At(ra.l + i, a) == c)
        {
            return st.mL.At(rb.l + i, b);
        }
    }
    return IsFill(st, c, from) ? Fill(st, to) : c;
}

u8 Paint(const Style& st, s32 y, const s32 d[4])
{
    const s32 order[4] = {kBottom, kRight, kTop, kLeft};
    s32 best = -1;
    for (s32 k : order)
    {
        if (d[k] < static_cast<s32>(st.mSide[k].size()) && (best < 0 || d[k] < d[best]))
        {
            best = k;
        }
    }
    if (best == kLeft || best == kRight)
    {
        const s32 row = y < st.mStemTop ? st.mStemTop : (y > st.mStemBottom ? st.mStemBottom : y);
        const Run run = StemRun(st, row);
        const u8 c = st.mL.At(best == kLeft ? run.l + d[best] : run.r - d[best], row);
        return c ? c : st.mSide[best][d[best]];
    }
    return best >= 0 ? st.mSide[best][d[best]] : Fill(st, y);
}

// A pixel off the fill in the font's edges and shadow: the side of its nearest fill pixel (across a counter, each half
// its stroke's) at that depth, or 0 past every side's colours.
u8 DressAt(const Style& st, const Img& fill, s32 x, s32 y)
{
    const s32 size[4] = {static_cast<s32>(st.mSide[kLeft].size()),
                         static_cast<s32>(st.mSide[kRight].size()),
                         static_cast<s32>(st.mSide[kTop].size()),
                         static_cast<s32>(st.mSide[kBottom].size())};
    const s32 rank[4] = {3, 1, 2, 0};
    s32 best = -1, bestDepth = 1 << 30;
    for (s32 dy = -size[kBottom]; dy <= size[kTop]; dy++)
    {
        for (s32 dx = -size[kRight]; dx <= size[kLeft]; dx++)
        {
            if (!fill.At(x + dx, y + dy))
            {
                continue;
            }
            const s32 ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy;
            const s32 k = ax >= ay ? (dx > 0 ? kLeft : kRight) : (dy > 0 ? kTop : kBottom);
            const s32 depth = ax >= ay ? ax : ay;
            if (depth <= size[k] && (depth < bestDepth || (depth == bestDepth && rank[k] < rank[best])))
            {
                best = k;
                bestDepth = depth;
            }
        }
    }
    if (best < 0)
    {
        return 0;
    }
    s32 d[4] = {15, 15, 15, 15};
    d[best] = size[best] - bestDepth;
    return Paint(st, y, d);
}

// The ink and blanks around a pixel, as far as the font's edges go.
u32 InkSig(const Style& st, const Img& g, s32 x, s32 y)
{
    u32 sig = 2166136261u;
    for (s32 dy = -static_cast<s32>(st.mSide[kTop].size()); dy <= static_cast<s32>(st.mSide[kBottom].size()); dy++)
    {
        for (s32 dx = -static_cast<s32>(st.mSide[kLeft].size()); dx <= static_cast<s32>(st.mSide[kRight].size()); dx++)
        {
            sig = (sig ^ (g.At(x + dx, y + dy) ? 1u : 0u)) * 16777619u;
        }
    }
    return sig;
}

// Ink with no blank pixel as near as the font's edges go: a stroke's inside, or a big font's counter.
bool Inside(const Style& st, const Img& g, s32 x, s32 y)
{
    bool inside = g.At(x, y) != 0;
    for (s32 dy = -static_cast<s32>(st.mSide[kTop].size()); dy <= static_cast<s32>(st.mSide[kBottom].size()) && inside; dy++)
    {
        for (s32 dx = -static_cast<s32>(st.mSide[kLeft].size()); dx <= static_cast<s32>(st.mSide[kRight].size()) && inside; dx++)
        {
            inside = g.At(x + dx, y + dy) != 0;
        }
    }
    return inside;
}

// The fill of row y nearest column x, the font's where the row has none.
u8 RowFill(const Style& st, const Img& g, s32 x, s32 y)
{
    for (s32 d = 1; d < g.w; d++)
    {
        for (const s32 sx : {x - d, x + d})
        {
            if (IsFill(st, g.At(sx, y), y))
            {
                return g.At(sx, y);
            }
        }
    }
    return Fill(st, y);
}

// A letter being assembled: each pixel keeps its reach and the ink around it in the letter it came from (reach -1: to
// be painted), and whether it was off the fill there inside the strokes (a counter).
struct Build
{
    Img mImg;
    std::vector<s8> mFrom;
    std::vector<u32> mSig;
    std::vector<bool> mCounter;

    Build(s32 w, s32 h) :
        mImg(NewImg(w, h)), mFrom(static_cast<size_t>(w) * h * 4, -1), mSig(static_cast<size_t>(w) * h, 0),
        mCounter(static_cast<size_t>(w) * h, false)
    {
    }

    bool mRecolour = true;

    void Put(const Style& st, const Img& g, s32 sx, s32 sy, s32 x, s32 y)
    {
        const u8 c = g.At(sx, sy);
        if (!c || x < 0 || y < 0 || x >= mImg.w || y >= mImg.h)
        {
            return;
        }
        mImg.Set(x, y, mRecolour ? Recolour(st, c, sy, y) : c);
        for (s32 k = 0; k < 4; k++)
        {
            mFrom[(y * mImg.w + x) * 4 + k] = static_cast<s8>(Reach(g, sx, sy, kDirs[k][0], kDirs[k][1]));
        }
        mSig[y * mImg.w + x] = InkSig(st, g, sx, sy);
        mCounter[y * mImg.w + x] = !IsFill(st, c, sy) && Inside(st, g, sx, sy);
    }

    // Row sy's pixels x0..x1 of g at row y, moved dx.
    void Row(const Style& st, const Img& g, s32 sy, s32 x0, s32 x1, s32 dx, s32 y)
    {
        for (s32 x = x0; x <= x1; x++)
        {
            Put(st, g, x, sy, x + dx, y);
        }
    }

    void Clear(s32 x0, s32 x1, s32 y)
    {
        for (s32 x = x0; x <= x1; x++)
        {
            mImg.Set(x, y, 0);
        }
    }

    // Run run of g's row sy drawn from l to r at row y: its first keepL and last keepR pixels as they are, its middle
    // repeated or cut.
    void Stretch(const Style& st, const Img& g, s32 sy, Run run, s32 l, s32 r, s32 keepL, s32 keepR, s32 y)
    {
        const s32 n = r - l + 1, len = run.r - run.l + 1;
        keepL = keepL > len / 2 ? len / 2 : keepL;
        keepR = keepR > len - keepL ? len - keepL : keepR;
        const s32 middle = len - keepL - keepR;
        for (s32 i = 0; i < n; i++)
        {
            s32 sx;
            if (n <= keepL + keepR)
            {
                sx = i < n / 2 ? run.l + i : run.r - (n - 1 - i);
            }
            else if (i < keepL)
            {
                sx = run.l + i;
            }
            else if (n - 1 - i < keepR)
            {
                sx = run.r - (n - 1 - i);
            }
            else
            {
                sx = run.l + keepL + (middle > 0 ? (i - keepL) % middle : -1);
            }
            Put(st, g, sx, sy, l + i, y);
            if (l + i >= 0 && l + i < mImg.w && y >= 0 && y < mImg.h && g.At(sx, sy))
            {
                s8* pFrom = &mFrom[(y * mImg.w + l + i) * 4];
                pFrom[kLeft] = static_cast<s8>(i < 15 ? i : 15);
                pFrom[kRight] = static_cast<s8>(n - 1 - i < 15 ? n - 1 - i : 15);
            }
        }
    }

    // The letter: pixels whose reach changed on a side where the font draws edges, or off the edges whose ink around
    // changed, repainted. Within a side's reach of the outside, in that side's colours; near the outside only
    // diagonally (a corner), drawn round the fill; past the edges, a closed counter keeps its colours and the rest
    // takes the fill.
    Img Finish(const Style& st) const
    {
        Img fill = NewImg(mImg.w, mImg.h);
        std::vector<s8> how(mCounter.size(), 0); // 1 by reach, 2 kept, 3 fill, 4 round the fill
        std::vector<s32> reach(mCounter.size() * 4, 0);
        for (s32 y = 0; y < mImg.h; y++)
        {
            for (s32 x = 0; x < mImg.w; x++)
            {
                const s32 i = y * mImg.w + x;
                const u8 c = mImg.At(x, y);
                if (!c)
                {
                    continue;
                }
                bool paint = false, near = false;
                for (s32 k = 0; k < 4; k++)
                {
                    const s32 d = Reach(mImg, x, y, kDirs[k][0], kDirs[k][1]), from = mFrom[i * 4 + k];
                    const s32 size = static_cast<s32>(st.mSide[k].size());
                    reach[i * 4 + k] = d;
                    paint |= from < 0 || (d != from && (d < size || from < size));
                    near |= d < size;
                }
                paint |= !near && InkSig(st, mImg, x, y) != mSig[i];
                how[i] = !paint ? 0 : near ? 1 : !Inside(st, mImg, x, y) ? 4 : mCounter[i] ? 2 : 3;
                if (how[i] == 3 || (how[i] != 1 && IsFill(st, c, y)))
                {
                    fill.Set(x, y, IsFill(st, c, y) ? c : RowFill(st, mImg, x, y));
                }
            }
        }
        Img out = mImg;
        for (s32 y = 0; y < mImg.h; y++)
        {
            for (s32 x = 0; x < mImg.w; x++)
            {
                const s32 i = y * mImg.w + x;
                if (how[i] == 1)
                {
                    out.Set(x, y, Paint(st, y, &reach[i * 4]));
                }
                else if (how[i] == 3)
                {
                    out.Set(x, y, fill.At(x, y));
                }
                else if (how[i] == 4)
                {
                    const u8 d = DressAt(st, fill, x, y);
                    out.Set(x, y, d ? d : mImg.At(x, y));
                }
            }
        }
        return out;
    }
};

Ink InkOfImg(const Img& g)
{
    return InkOf(ViewOf(g));
}

// The letter in the font's box: its ink from H's left bearing, H's gap after it.
Img Normalise(const Style& st, const Img& g)
{
    const Ink ink = InkOfImg(g);
    if (!ink.mAny)
    {
        return g;
    }
    Img out = NewImg(st.mBearing + ink.mRight - ink.mLeft + 1 + st.mGap, g.h);
    for (s32 y = 0; y < g.h; y++)
    {
        for (s32 x = ink.mLeft; x <= ink.mRight; x++)
        {
            out.Set(x - ink.mLeft + st.mBearing, y, g.At(x, y));
        }
    }
    return out;
}

std::vector<Run> Cores(const Style& st, const Img& g, s32 y);

bool InitStyle(GetGlyphFn getGlyph, void* pContext, Style* pStyle)
{
    Style& st = *pStyle;
    st.mGet = getGlyph;
    st.mpContext = pContext;
    st.mShift = WesternShift(getGlyph, pContext);
    View v;
    Edges edges;
    Img h;
    if (!Get(getGlyph, pContext, 'L', &v) || !EdgesOf(v, &edges) || !Native(st, 'H', &h))
    {
        return false;
    }
    st.mL = ImgOf(v);
    const Ink lInk = InkOfImg(st.mL);
    const s32 ym = lInk.mTop + (lInk.mBottom - lInk.mTop) * 2 / 5;
    const std::vector<Run> mid = RunsOf(st.mL, ym);
    if (mid.empty())
    {
        return false;
    }
    st.mStemWidth = mid[0].r - mid[0].l + 1;
    const auto plain = [&](s32 y)
    {
        const std::vector<Run> runs = RunsOf(st.mL, y);
        return runs.size() == 1 && runs[0].r - runs[0].l + 1 == st.mStemWidth;
    };
    st.mStemTop = st.mStemBottom = ym;
    while (st.mStemTop > lInk.mTop && plain(st.mStemTop - 1))
    {
        st.mStemTop--;
    }
    while (st.mStemBottom < lInk.mBottom && plain(st.mStemBottom + 1))
    {
        st.mStemBottom++;
    }
    st.mSide[kLeft] = edges.mSide[kLeft];
    st.mSide[kRight] = edges.mSide[kRight];
    st.mFillSet.assign(256, false);
    // Down the stem and on through the foot (the stem's columns there), short of the bottom edge.
    for (s32 y = st.mStemTop + 2; y <= lInk.mBottom - static_cast<s32>(edges.mSide[kRight].size()); y++)
    {
        const Run run = RunsOf(st.mL, y)[0];
        for (s32 x = run.l + static_cast<s32>(edges.mSide[kLeft].size()); x <= run.l + st.mStemWidth - 1 - static_cast<s32>(edges.mSide[kRight].size()); x++)
        {
            st.mFillSet[st.mL.At(x, y)] = true;
        }
    }
    // And the stems of other plain letters: their dithering.
    for (const char letter : {'I', 'E', 'H', 'T'})
    {
        Img g;
        if (!Native(st, static_cast<u16>(letter), &g))
        {
            continue;
        }
        for (s32 y = st.mStemTop + 2; y <= st.mStemBottom; y++)
        {
            const std::vector<Run> cores = RunsOf(g, y);
            if (cores.empty() || cores[0].r - cores[0].l + 1 != st.mStemWidth)
            {
                continue;
            }
            for (s32 x = cores[0].l + static_cast<s32>(edges.mSide[kLeft].size()); x <= cores[0].r - static_cast<s32>(edges.mSide[kRight].size()); x++)
            {
                st.mFillSet[g.At(x, y)] = true;
            }
        }
    }
    st.mFillSet[0] = false;
    const Ink hInk = InkOfImg(h);
    st.mCapTop = hInk.mTop;
    st.mBase = hInk.mBottom;
    st.mBearing = hInk.mLeft;
    st.mGap = h.w - 1 - hInk.mRight;
    st.mXTop = -1;
    Img x;
    if (Native(st, 'x', &x) && InkOfImg(x).mAny)
    {
        st.mXTop = InkOfImg(x).mTop;
    }
    // Italic: the H's left edge from its stem's top to its bottom.
    const std::vector<Run> top = RunsOf(h, st.mCapTop + 1), bottom = RunsOf(h, st.mBase - 1);
    st.mSlant = !top.empty() && !bottom.empty() && st.mBase - st.mCapTop > 2
                    ? static_cast<f32>(top[0].l - bottom[0].l) / static_cast<f32>(st.mBase - st.mCapTop - 2)
                    : 0.0f;
    st.mSlant = st.mSlant > -0.1f && st.mSlant < 0.1f ? 0.0f : st.mSlant;
    // Top and bottom edges down and up a column of E's middle arm, to the row's fill.
    st.mSide[kTop].clear();
    st.mSide[kBottom].clear();
    Img e;
    if (Native(st, 'E', &e))
    {
        const Ink eInk = InkOfImg(e);
        for (s32 y = eInk.mTop + (eInk.mBottom - eInk.mTop) / 3; y <= eInk.mTop + (eInk.mBottom - eInk.mTop) * 2 / 3; y++)
        {
            const std::vector<Run> runs = RunsOf(e, y);
            if (runs.size() != 1 || runs[0].r - runs[0].l + 1 <= st.mStemWidth + 1)
            {
                continue;
            }
            const s32 col = runs[0].l + st.mStemWidth + 1;
            s32 a = y, b = y;
            while (e.At(col, a - 1))
            {
                a--;
            }
            while (e.At(col, b + 1))
            {
                b++;
            }
            for (s32 i = a; i <= b && !IsFill(st, e.At(col, i), i) && st.mSide[kTop].size() < 6; i++)
            {
                st.mSide[kTop].push_back(e.At(col, i));
            }
            for (s32 i = b; i >= a && !IsFill(st, e.At(col, i), i) && st.mSide[kBottom].size() < 6; i--)
            {
                st.mSide[kBottom].push_back(e.At(col, i));
            }
            break;
        }
    }
    if (st.mSide[kTop].empty() && st.mSide[kBottom].empty())
    {
        st.mSide[kTop] = edges.mSide[kTop];
        st.mSide[kBottom] = edges.mSide[kBottom];
    }
    // A colour between two fill colours down a capital's column, never next to a blank pixel and never in the edges of
    // L's stem or E's arm, is a dithering of the gradient.
    std::vector<bool> edge(256, false), dither(256, false);
    for (const std::vector<u8>& side : st.mSide)
    {
        for (const u8 c : side)
        {
            edge[c] = true;
        }
    }
    for (s32 y = 0; y < st.mL.h; y++)
    {
        const std::vector<Run> runs = RunsOf(st.mL, y);
        for (s32 i = 0; !runs.empty() && i < static_cast<s32>(edges.mSide[kLeft].size()); i++)
        {
            edge[st.mL.At(runs[0].l + i, y)] = true;
        }
        for (s32 i = 0; !runs.empty() && i < static_cast<s32>(edges.mSide[kRight].size()); i++)
        {
            edge[st.mL.At(runs.back().r - i, y)] = true;
        }
    }
    for (s32 pass = 0; pass < 2; pass++)
    {
        for (u16 letter = 'A'; letter <= 'Z'; letter++)
        {
            Img g;
            if (!Native(st, letter, &g))
            {
                continue;
            }
            for (s32 y = 0; y < g.h; y++)
            {
                for (s32 x = 0; x < g.w; x++)
                {
                    const u8 c = g.At(x, y);
                    if (!c)
                    {
                        continue;
                    }
                    if (pass == 0)
                    {
                        edge[c] = edge[c] || !g.At(x - 1, y) || !g.At(x + 1, y) || !g.At(x, y - 1) || !g.At(x, y + 1);
                    }
                    else
                    {
                        dither[c] = dither[c] || (!edge[c] && IsFill(st, g.At(x, y - 1), y - 1) && IsFill(st, g.At(x, y + 1), y + 1));
                    }
                }
            }
        }
    }
    for (s32 c = 1; c < 256; c++)
    {
        st.mFillSet[c] = st.mFillSet[c] || dither[c];
    }
    // The gradient's rows: the stem's, under its top edge.
    st.mStemTop = st.mStemTop + static_cast<s32>(st.mSide[kTop].size()) < st.mStemBottom ? st.mStemTop + static_cast<s32>(st.mSide[kTop].size()) : st.mStemTop;
    return true;
}

// Rows of the box below the base a descender may take.
s32 DescenderBottom(const Style& st, s32 boxH)
{
    const s32 room = boxH - 1 - st.mBase;
    const s32 want = (st.mBase - st.mCapTop) / 5 > 1 ? (st.mBase - st.mCapTop) / 5 : 1;
    return st.mBase + (room < want ? room : want);
}

// A top mark (breve: the dieresis' two dots joined at the bottom; dieresis) over the letter's top.
enum TopMark
{
    kMarkBreve,
    kMarkDieresis,
    kMarkDot,
};

bool AddTopMark(const Style& st, Img* pLetter, TopMark kind, bool lower)
{
    if (!InkOfImg(*pLetter).mAny)
    {
        // A blank letter (lower case in a font of capitals) stays blank.
        return true;
    }
    std::vector<Pixel> mark;
    Ink donorInk;
    if (!ExtractFrom(st.mGet, st.mpContext, kDotDonors[lower], st.mShift, false, &mark, &donorInk))
    {
        return false;
    }
    if (kind == kMarkDot)
    {
        mark = FirstPart(mark);
    }
    if (kind == kMarkBreve)
    {
        // The dots' lower rows joined: each row's run from the first dot's left to the last dot's right.
        s32 l, r, t, bt;
        Bounds(mark, &l, &r, &t, &bt);
        const s32 join = t + (bt - t + 1) / 2;
        std::vector<Pixel> cup;
        for (s32 y = t; y <= bt; y++)
        {
            std::vector<Pixel> row;
            for (const Pixel& p : mark)
            {
                if (p.mY == y)
                {
                    row.push_back(p);
                }
            }
            if (row.empty())
            {
                continue;
            }
            std::sort(row.begin(), row.end(), [](const Pixel& a, const Pixel& b) { return a.mX < b.mX; });
            if (y < join)
            {
                cup.insert(cup.end(), row.begin(), row.end());
                continue;
            }
            // The first dot's colours on the left, the last dot's on the right, the middle colour between.
            const s32 n = static_cast<s32>(row.size());
            const s32 half = (n + 1) / 2;
            const s32 x0 = row[0].mX + (y == bt && row.back().mX - row[0].mX > 3 ? 1 : 0);
            const s32 x1 = row.back().mX - (y == bt && row.back().mX - row[0].mX > 3 ? 1 : 0);
            for (s32 x = x0; x <= x1; x++)
            {
                const s32 fromLeft = x - x0, fromRight = x1 - x;
                u8 c = row[half / 2 < n ? half / 2 : 0].mColour;
                if (fromLeft < half / 2)
                {
                    c = row[fromLeft].mColour;
                }
                else if (fromRight < half / 2)
                {
                    c = row[n - 1 - fromRight].mColour;
                }
                cup.push_back({x, y, c});
            }
        }
        mark = cup;
    }
    const Ink ink = InkOfImg(*pLetter);
    s32 l, r, t, bt;
    Bounds(mark, &l, &r, &t, &bt);
    const s32 shiftX = (ink.mLeft + ink.mRight - (l + r)) / 2;
    const s32 shiftY = ink.mTop - donorInk.mTop;
    for (const Pixel& p : mark)
    {
        const s32 y = p.mY + shiftY;
        if (y >= 0 && y < ink.mTop)
        {
            pLetter->Set(p.mX + shiftX, y, p.mColour);
        }
    }
    return true;
}

// A row's runs of fill: the strokes' insides. Letters are cut and joined there, where the colour is the row's fill
// whatever the letter (big fonts fill their counters with outline colours, so the ink alone does not part strokes).
std::vector<Run> Cores(const Style& st, const Img& g, s32 y)
{
    std::vector<Run> runs;
    bool in = false;
    for (s32 x = 0; x < g.w; x++)
    {
        const u8 c = g.At(x, y);
        const bool core = c && IsFill(st, c, y);
        if (core && !in)
        {
            runs.push_back({x, x});
        }
        if (core)
        {
            runs.back().r = x;
        }
        in = core;
    }
    return runs;
}

// An italic font's columns move along its slant: column x of row ref is x + Slant(y, ref) on row y.
s32 Slant(const Style& st, s32 y, s32 ref)
{
    return static_cast<s32>(floorf(st.mSlant * (ref - y) + 0.5f));
}

// Mirrored left to right, inner edges included (a slanted slit keeps its shape only mirrored as a whole); the letter's
// outer edges take the outer edges' colours of their new side.
Img Mirror(const Style& st, const Img& g)
{
    Img out = NewImg(g.w + 2 * g.h, g.h);
    const s32 off = g.h;
    const s32 W = g.w;
    for (s32 y = 0; y < g.h; y++)
    {
        const std::vector<Run> ink = RunsOf(g, y);
        if (ink.empty())
        {
            continue;
        }
        const s32 shear = static_cast<s32>(floorf(2.0f * st.mSlant * (st.mBase - y) + 0.5f));
        const auto put = [&](s32 x, u8 c) { out.Set(off + shear + x, y, c); };
        const s32 inkL = ink.front().l, inkR = ink.back().r;
        const std::vector<Run> cores = Cores(st, g, y);
        if (cores.empty())
        {
            for (s32 x = inkL; x <= inkR; x++)
            {
                put(W - 1 - inkR + (x - inkL), g.At(x, y));
            }
            continue;
        }
        for (s32 x = inkL; x <= inkR; x++)
        {
            put(W - 1 - x, g.At(x, y));
        }
        // Edges where the row meets the outside (the outer edges, an open counter's): the colours of their new side
        // by depth from the outside. Fill and a closed counter keep theirs.
        const s32 sizeL = static_cast<s32>(st.mSide[kLeft].size()), sizeR = static_cast<s32>(st.mSide[kRight].size());
        const s32 x0 = off + shear;
        for (s32 x = x0 + W - 1 - inkR; x <= x0 + W - 1 - inkL; x++)
        {
            const u8 c = out.At(x, y);
            if (!c || IsFill(st, c, y))
            {
                continue;
            }
            const s32 d[4] = {Reach(out, x, y, -1, 0), Reach(out, x, y, 1, 0), 15, 15};
            if (d[kLeft] < sizeL || d[kRight] < sizeR)
            {
                out.Set(x, y, Paint(st, y, d));
            }
        }
    }
    return out;
}

// Rows top to bottom brought to newTop to newBottom: repeated rows (a straight stretch) dropped or doubled, colours
// moved along the font's gradient. Other rows are left empty.
Img FitRows(const Style& st, const Img& g, s32 top, s32 bottom, s32 newTop, s32 newBottom)
{
    Img out = NewImg(g.w, g.h);
    const s32 n = bottom - top + 1, m = newBottom - newTop + 1;
    if (n <= 0 || m <= 0)
    {
        return out;
    }
    std::vector<s32> repeats;
    for (s32 y = top + 1; y < bottom; y++)
    {
        bool same = true;
        for (s32 x = 0; x < g.w && same; x++)
        {
            same = (g.At(x, y) != 0) == (g.At(x, y - 1) != 0) && (IsFill(st, g.At(x, y), y) == IsFill(st, g.At(x, y - 1), y - 1));
        }
        if (same)
        {
            repeats.push_back(y);
        }
    }
    std::vector<s32> count(n, 1);
    const s32 change = m - n;
    const s32 k = change < 0 ? -change : change;
    for (s32 i = 0; i < k; i++)
    {
        const s32 row = !repeats.empty() ? repeats[(2 * i + 1) * repeats.size() / (2 * k)] : top + 1 + (2 * i + 1) * (n - 2 > 0 ? n - 2 : 1) / (2 * k);
        count[row - top] += change < 0 ? -1 : 1;
    }
    s32 y = newTop;
    for (s32 sy = top; sy <= bottom; sy++)
    {
        for (s32 c = 0; c < count[sy - top] && y <= newBottom; c++, y++)
        {
            for (s32 x = 0; x < g.w; x++)
            {
                out.Set(x, y, Recolour(st, g.At(x, sy), sy, y));
            }
        }
    }
    return out;
}

// Column col repeated n more times after itself, or columns col to col - n - 1 removed for a negative n.
Img Widen(const Img& g, s32 col, s32 n)
{
    Img out = NewImg(g.w + n, g.h);
    for (s32 y = 0; y < g.h; y++)
    {
        for (s32 x = 0; x < out.w; x++)
        {
            const s32 sx = n >= 0 ? (x <= col ? x : (x <= col + n ? col : x - n)) : (x < col ? x : x - n);
            out.Set(x, y, g.At(sx, y));
        }
    }
    return out;
}

// Copies of whole images into a build: rows top to bottom of g, moved dx.
void Paste(Build& b, const Style& st, const Img& g, s32 top, s32 bottom, s32 dx)
{
    for (s32 y = top; y <= bottom; y++)
    {
        b.Row(st, g, y, 0, g.w - 1, dx, y);
    }
}

// A letter with two stems (H, U, N): their fill runs on a row of the stems alone.
struct Stems
{
    s32 mRow;
    Run mLeft, mRight;
};

bool StemsOf(const Style& st, const Img& g, s32 fromRow, Stems* pOut)
{
    const Ink ink = InkOfImg(g);
    for (s32 y = fromRow; y < ink.mBottom; y++)
    {
        const std::vector<Run> cores = Cores(st, g, y);
        if (cores.size() == 2)
        {
            *pOut = {y, cores[0], cores[1]};
            return true;
        }
    }
    return false;
}

// H without its crossbar: the rows where the middle of its counter differs from a row of the stems alone take that
// row's pixels.
Img NoCrossbar(const Style& st, const Img& h, const Stems& s)
{
    const s32 mid = (s.mLeft.r + s.mRight.l) / 2;
    const u8 counter = h.At(mid, s.mRow);
    Img out = h;
    s32 z0 = -1, z1 = -1;
    const s32 from = st.mCapTop + static_cast<s32>(st.mSide[kTop].size()) + 1, to = st.mBase - static_cast<s32>(st.mSide[kBottom].size()) - 1;
    for (s32 y = from; y <= to; y++)
    {
        if (h.At(mid + Slant(st, y, s.mRow), y) != counter)
        {
            z0 = z0 < 0 ? y : z0;
            z1 = y;
        }
    }
    for (s32 y = z0; z0 >= 0 && y <= z1; y++)
    {
        const s32 sy = y < (z0 + z1) / 2 ? z0 - 1 : z1 + 1;
        const s32 o = Slant(st, y, sy);
        for (s32 x = 0; x < h.w; x++)
        {
            out.Set(x, y, Recolour(st, h.At(x - o, sy), sy, y));
        }
    }
    return out;
}

// A free stem's bottom (H's left stem, its right edge painted) down to row bottom, columns from x0, from row top.
void StemDown(Build& b, const Style& st, const Img& h, const Stems& s, s32 x0, s32 top, s32 bottom)
{
    const Ink hInk = InkOfImg(h);
    const s32 right = s.mLeft.r + static_cast<s32>(st.mSide[kRight].size());
    for (s32 y = top; y <= bottom; y++)
    {
        s32 sy = hInk.mBottom - (bottom - y);
        sy = sy < s.mRow ? s.mRow : sy;
        b.Row(st, h, sy, 0, right, x0, y);
    }
}
// The rows from a letter's top that reach past its stem (F's and E's top arm, T's bar), edges and shadow included.
// The groups of rows whose fill reaches past the stem's (F's and E's arms, T's bar), and where the rows between
// two groups part: halfway, each group's edges and shadow on its side.
std::vector<Run> ArmGroups(const Style& st, const Img& g)
{
    const std::vector<Run> lc = Cores(st, st.mL, st.mStemTop + (st.mStemBottom - st.mStemTop) / 2);
    const s32 coreW = lc.empty() ? 1 : lc[0].r - lc[0].l + 1;
    std::vector<Run> groups;
    for (s32 y = 0; y < g.h; y++)
    {
        const std::vector<Run> cores = Cores(st, g, y);
        s32 widest = 0;
        for (const Run& c : cores)
        {
            widest = c.r - c.l + 1 > widest ? c.r - c.l + 1 : widest;
        }
        if (widest > coreW + 1)
        {
            if (!groups.empty() && groups.back().r == y - 1)
            {
                groups.back().r = y;
            }
            else
            {
                groups.push_back({y, y});
            }
        }
    }
    return groups;
}

// The last row of the top block: up to halfway to the next arm, or with no other arm to where the letter narrows to
// its stem.
s32 TopBlockEnd(const Style& st, const Img& g)
{
    const std::vector<Run> groups = ArmGroups(st, g);
    if (groups.size() >= 2)
    {
        return (groups[0].r + groups[1].l) / 2;
    }
    const Ink ink = InkOfImg(g);
    s32 narrow = g.w;
    for (s32 y = ink.mTop + (ink.mBottom - ink.mTop) / 4; y <= ink.mBottom - (ink.mBottom - ink.mTop) / 4; y++)
    {
        const std::vector<Run> runs = RunsOf(g, y);
        narrow = runs.size() == 1 && runs[0].r - runs[0].l + 1 < narrow ? runs[0].r - runs[0].l + 1 : narrow;
    }
    s32 y = groups.empty() ? ink.mTop : groups[0].r;
    while (y < ink.mBottom)
    {
        const std::vector<Run> runs = RunsOf(g, y);
        if (runs.size() == 1 && runs[0].r - runs[0].l + 1 <= narrow + 1)
        {
            break;
        }
        y++;
    }
    return y - 1;
}

// The fill run ending a letter's stem on a row of the stem alone, from the first row under fromRow with one.
s32 StemCoreEnd(const Style& st, const Img& g, s32 fromRow)
{
    const Ink ink = InkOfImg(g);
    const std::vector<Run> lc = Cores(st, st.mL, st.mStemTop + (st.mStemBottom - st.mStemTop) / 2);
    const s32 coreW = lc.empty() ? 1 : lc[0].r - lc[0].l + 1;
    for (s32 y = fromRow; y < ink.mBottom; y++)
    {
        const std::vector<Run> cores = Cores(st, g, y);
        if (!cores.empty() && cores[0].r - cores[0].l <= coreW)
        {
            return cores[0].r;
        }
    }
    return 0;
}

// g's rows with the stem alone left of column cut, and L's stem's right edge after it (the parts right of the stem
// removed), on rows from to to.
void StemAlone(Build& b, const Style& st, const Img& g, s32 cut, s32 ref, s32 from, s32 to, s32 dx)
{
    const s32 lRef = st.mStemTop + (st.mStemBottom - st.mStemTop) / 2;
    const s32 qL = StemCoreEnd(st, st.mL, lRef);
    for (s32 y = from; y <= to; y++)
    {
        const s32 o = Slant(st, y, ref);
        b.Row(st, g, y, 0, cut + o, dx, y);
        const s32 sy = y > st.mStemBottom ? st.mStemBottom : y;
        const s32 oL = Slant(st, sy, lRef);
        const std::vector<Run> runs = RunsOf(st.mL, sy);
        if (!runs.empty())
        {
            b.Row(st, st.mL, sy, qL + oL + 1, runs[0].r, cut + o - (qL + oL) + dx, y);
        }
    }
}

// g's stems standing on L's foot stretched under them (ext past the last), the stems through its top edge; with a
// tail, a descender under the foot's end.
Img OnFoot(const Style& st, const Img& g, const Img& h, const Stems& hs, s32 ext, bool tail)
{
    const Ink lInk = InkOfImg(st.mL);
    const s32 footTop = st.mStemBottom + 1;
    const std::vector<Run> above = RunsOf(g, footTop - 1);
    if (above.empty())
    {
        return g;
    }
    const s32 sT = static_cast<s32>(st.mSide[kTop].size()), sR = static_cast<s32>(st.mSide[kRight].size());
    Build b(g.w + ext + 8, g.h);
    Paste(b, st, g, 0, footTop - 1, 0);
    const s32 right = above.back().r + ext;
    for (s32 y = footTop; y <= lInk.mBottom; y++)
    {
        const std::vector<Run> runs = RunsOf(st.mL, y);
        if (runs.empty())
        {
            continue;
        }
        const s32 dx = above[0].l - RunsOf(st.mL, footTop - 1)[0].l;
        b.Stretch(st, st.mL, y, {runs[0].l, runs.back().r}, runs[0].l + dx, right - (lInk.mRight - runs.back().r), st.mStemWidth, sR + 2, y);
    }
    const std::vector<Run> cores = Cores(st, g, footTop - 1);
    for (s32 y = footTop; y <= footTop + sT && y < g.h; y++)
    {
        for (size_t i = 1; i < cores.size(); i++)
        {
            b.Row(st, g, footTop - 1, cores[i].l, cores[i].r, 0, y);
        }
    }
    if (tail)
    {
        const s32 stemRight = hs.mLeft.r + sR;
        StemDown(b, st, h, hs, right - stemRight, st.mBase - static_cast<s32>(st.mSide[kBottom].size()), DescenderBottom(st, g.h));
    }
    return b.Finish(st);
}

// A letter drawn round its fill: the fill's pixels as they are, then the font's edges and shadow out from them (as far
// as each side's colours go) painted by their depth.
Img Dress(const Style& st, const Img& fill)
{
    Img out = NewImg(fill.w, fill.h);
    for (s32 y = 0; y < fill.h; y++)
    {
        for (s32 x = 0; x < fill.w; x++)
        {
            out.Set(x, y, fill.At(x, y) ? fill.At(x, y) : DressAt(st, fill, x, y));
        }
    }
    return out;
}

// A letter with a diagonal: down its middle half, its fill runs move from row to row on a third of the rows at least.
bool HasDiagonal(const Style& st, const Img& g)
{
    const s32 from = st.mCapTop + (st.mBase - st.mCapTop) / 4, to = st.mBase - (st.mBase - st.mCapTop) / 4;
    s32 moves = 0;
    for (s32 y = from; y < to; y++)
    {
        const std::vector<Run> a = Cores(st, g, y), b = Cores(st, g, y + 1);
        bool same = a.size() == b.size();
        for (size_t i = 0; same && i < a.size(); i++)
        {
            same = a[i].l == b[i].l && a[i].r == b[i].r;
        }
        moves += !same;
    }
    return moves * 3 >= to - from;
}

bool Upper(const Style& st, u16 letter, Img* pOut);

// Ç's cedilla under the letter, as far from its middle as under C.
bool AddCedilla(const Style& st, Img* pLetter, bool lower)
{
    if (!InkOfImg(*pLetter).mAny)
    {
        return true;
    }
    std::vector<Pixel> mark;
    Ink donorInk;
    if (!ExtractFrom(st.mGet, st.mpContext, kCedillaDonors[lower], st.mShift, true, &mark, &donorInk))
    {
        return false;
    }
    const Ink ink = InkOfImg(*pLetter);
    const s32 dx = (ink.mLeft + ink.mRight - donorInk.mLeft - donorInk.mRight) / 2, dy = ink.mBottom - donorInk.mBottom;
    for (const Pixel& p : mark)
    {
        if (p.mY + dy > ink.mBottom - 1 || !pLetter->At(p.mX + dx, p.mY + dy))
        {
            pLetter->Set(p.mX + dx, p.mY + dy, p.mColour);
        }
    }
    return true;
}

// A capital made small: its rows from the capitals' top to the base fitted under the lower case's x height.
Img SmallCap(const Style& st, const Img& g)
{
    Img out = FitRows(st, g, st.mCapTop, st.mBase, st.mXTop, st.mBase);
    for (s32 y = 0; y < st.mCapTop; y++)
    {
        for (s32 x = 0; x < g.w; x++)
        {
            if (g.At(x, y))
            {
                out.Set(x, y + st.mXTop - st.mCapTop, g.At(x, y));
            }
        }
    }
    for (s32 y = st.mBase + 1; y < g.h; y++)
    {
        for (s32 x = 0; x < g.w; x++)
        {
            out.Set(x, y, g.At(x, y));
        }
    }
    return out;
}

// И where N is drawn as an arch (n): H's stems spread apart and a diagonal from the right stem's top to the left
// stem's foot, at the capitals' height or (small) at the x height.
bool ArchI(const Style& st, bool small, Img* pOut)
{
    Img h;
    Stems hs;
    if (!Native(st, 'H', &h) || !StemsOf(st, h, st.mCapTop + static_cast<s32>(st.mSide[kTop].size()) + 1, &hs))
    {
        return false;
    }
    const Img stems = small ? SmallCap(st, NoCrossbar(st, h, hs)) : NoCrossbar(st, h, hs);
    const s32 coreW = hs.mLeft.r - hs.mLeft.l + 1;
    const Img wide = Widen(stems, (hs.mLeft.r + hs.mRight.l) / 2, 2 * coreW);
    Img fill = NewImg(wide.w + 8, wide.h);
    s32 top = -1, bottom = -1;
    for (s32 y = 0; y < wide.h; y++)
    {
        const std::vector<Run> cores = Cores(st, wide, y);
        for (const Run& c : cores)
        {
            for (s32 x = c.l; x <= c.r; x++)
            {
                fill.Set(x, y, wide.At(x, y));
            }
        }
        if (cores.size() >= 2)
        {
            top = top < 0 ? y : top;
            bottom = y;
        }
    }
    if (top < 0)
    {
        return false;
    }
    const s32 xTop = hs.mRight.l + coreW, xBottom = hs.mLeft.r + 1;
    for (s32 y = top; y <= bottom; y++)
    {
        const f32 t = bottom > top ? static_cast<f32>(y - top) / static_cast<f32>(bottom - top) : 0.0f;
        const s32 x0 = static_cast<s32>(floorf(xTop + (xBottom - xTop) * t + 0.5f));
        for (s32 k = 0; k < coreW; k++)
        {
            fill.Set(x0 + k, y, Fill(st, y));
        }
    }
    *pOut = Normalise(st, Dress(st, fill));
    return true;
}

// У from the font's Y: its arms down to where they join, then the stem's rows moved over to the left by the base,
// one stroke on from the right arm.
bool YShapedU(const Style& st, Img* pOut)
{
    Img y;
    if (!Native(st, 'Y', &y))
    {
        return false;
    }
    s32 arms = -1, joint = -1, from = 0;
    for (s32 r = 0; r < y.h && joint < 0; r++)
    {
        const std::vector<Run> c = Cores(st, y, r);
        arms = arms < 0 && c.size() >= 2 ? r : arms;
        joint = arms >= 0 && c.size() == 1 ? r : joint;
    }
    const Ink ink = InkOfImg(y);
    const s32 bottom = ink.mBottom;
    if (joint < 0 || joint >= bottom)
    {
        return false;
    }
    const s32 stemRow = (joint + bottom) / 2;
    for (from = 0; from < y.w && !y.At(from, stemRow); from++)
    {
    }
    s32 stemW = 0;
    while (from + stemW < y.w && y.At(from + stemW, stemRow))
    {
        stemW++;
    }
    // In a narrow Y the foot goes at least a stem's width over, or it still reads as Y.
    const s32 shift = ink.mLeft - from < -stemW ? ink.mLeft - from : -stemW;
    const s32 pad = y.w;
    Build b(y.w + 2 * pad, y.h);
    for (s32 r = 0; r < y.h; r++)
    {
        const f32 t = r <= joint ? 0.0f : static_cast<f32>(r - joint) / static_cast<f32>(bottom - joint);
        b.Row(st, y, r, 0, y.w - 1, pad + static_cast<s32>(floorf(shift * t + 0.5f)), r);
    }
    *pOut = Normalise(st, b.Finish(st));
    return true;
}

bool Make(const Style& st, u16 letter, Img* pOut)
{
    const bool lowerCyrillic = (letter >= 0x0430 && letter <= 0x045F) || letter == 0x0491;
    const bool lower = lowerCyrillic || letter == 0x0131 || letter == 0x011F || letter == 0x015F;
    if (lower && st.mXTop < 0)
    {
        // A font without lower case: blank as its own.
        return Native(st, 'a', pOut);
    }
    switch (letter)
    {
        // Latin and western lower case letters as they are.
        case 0x0430: return Native(st, 'a', pOut);
        case 0x0435: return Native(st, 'e', pOut);
        case 0x043E: return Native(st, 'o', pOut);
        case 0x0440: return Native(st, 'p', pOut);
        case 0x0441: return Native(st, 'c', pOut);
        case 0x0443: return Native(st, 'y', pOut);
        case 0x0445: return Native(st, 'x', pOut);
        case 0x0456: return Native(st, 'i', pOut);
        case 0x0451: return Native(st, 160, pOut) || (Native(st, 'e', pOut) && AddTopMark(st, pOut, kMarkDieresis, true));
        case 0x0457: return Native(st, 164, pOut) || (Native(st, 'i', pOut) && AddTopMark(st, pOut, kMarkDieresis, true));
        case 0x0431: return Native(st, '6', pOut); // б
        case 0x0438: // и
        case 0x0439: // й
        {
            Img n, g;
            if (!Native(st, 'N', &n))
            {
                return false;
            }
            if (HasDiagonal(st, n))
            {
                if (!Upper(st, 0x0418, &g))
                {
                    return false;
                }
                *pOut = SmallCap(st, g);
            }
            else if (!ArchI(st, true, pOut))
            {
                return false;
            }
            return letter == 0x0438 || AddTopMark(st, pOut, kMarkBreve, true);
        }
        // Turkish.
        case 0x0130: return Native(st, 'I', pOut) && AddTopMark(st, pOut, kMarkDot, false);
        case 0x0131:
        {
            if (!Native(st, 'i', pOut))
            {
                return false;
            }
            for (s32 y = 0; y < st.mXTop; y++)
            {
                for (s32 x = 0; x < pOut->w; x++)
                {
                    pOut->Set(x, y, 0);
                }
            }
            return true;
        }
        case 0x011E: return Native(st, 'G', pOut) && AddTopMark(st, pOut, kMarkBreve, false);
        case 0x011F: return Native(st, 'g', pOut) && AddTopMark(st, pOut, kMarkBreve, true);
        case 0x015E: return Native(st, 'S', pOut) && AddCedilla(st, pOut, false);
        case 0x015F: return Native(st, 's', pOut) && AddCedilla(st, pOut, true);
        default:
            break;
    }
    if (lowerCyrillic)
    {
        Img g;
        const u16 upper = letter == 0x0491 ? 0x0490 : (letter >= 0x0450 ? letter - 0x50 : letter - 0x20);
        if (!Upper(st, upper, &g))
        {
            return false;
        }
        *pOut = SmallCap(st, g);
        return true;
    }
    return Upper(st, letter, pOut);
}

bool Upper(const Style& st, u16 letter, Img* pOut)
{
    Img h, f, a, u;
    Stems hs, us;
    if (!Native(st, 'H', &h) || !Native(st, 'F', &f) || !Native(st, 'U', &u) ||
        !StemsOf(st, h, st.mCapTop + static_cast<s32>(st.mSide[kTop].size()) + 1, &hs) ||
        !StemsOf(st, u, st.mCapTop + static_cast<s32>(st.mSide[kTop].size()) + 1, &us))
    {
        return false;
    }
    const s32 H = h.h;
    const s32 w = h.w * 3 + 16;
    const s32 sT = static_cast<s32>(st.mSide[kTop].size()), sR = static_cast<s32>(st.mSide[kRight].size());
    const s32 sB = static_cast<s32>(st.mSide[kBottom].size());
    const s32 core = hs.mLeft.r - hs.mLeft.l + 1;
    const s32 fTop = TopBlockEnd(st, f);
    const s32 qF = StemCoreEnd(st, f, fTop + 1);
    const Img hc = NoCrossbar(st, h, hs);
    const auto done = [&](const Build& b)
    {
        *pOut = Normalise(st, b.Finish(st));
        return true;
    };
    switch (letter)
    {
        // Latin and western letters as they are.
        case 0x0410: return Native(st, 'A', pOut);
        case 0x0412: return Native(st, 'B', pOut);
        case 0x0415: return Native(st, 'E', pOut);
        case 0x041A: return Native(st, 'K', pOut);
        case 0x041C: // М: M; where M is drawn as m (read as a handwritten т), H's stems with a V between them
        {
            if (!Native(st, 'M', pOut))
            {
                return false;
            }
            if (HasDiagonal(st, *pOut))
            {
                return true;
            }
            const s32 coreW = hs.mLeft.r - hs.mLeft.l + 1;
            const Img wide = Widen(hc, (hs.mLeft.r + hs.mRight.l) / 2, 2 * coreW);
            Img fill = NewImg(wide.w + 8, H);
            for (s32 y = 0; y < H; y++)
            {
                for (const Run& c : Cores(st, wide, y))
                {
                    for (s32 x = c.l; x <= c.r; x++)
                    {
                        fill.Set(x, y, wide.At(x, y));
                    }
                }
            }
            s32 top = st.mCapTop;
            while (top < st.mBase && Cores(st, wide, top).size() < 2)
            {
                top++;
            }
            const s32 q1 = hs.mLeft.r, p2 = hs.mRight.l + 2 * coreW;
            for (s32 i = 0; q1 + 1 + i <= p2 - 1 - i + 1 && top + i <= st.mBase; i++)
            {
                for (s32 k = 0; k < coreW; k++)
                {
                    fill.Set(q1 + 1 + i - k, top + i, Fill(st, top + i));
                    fill.Set(p2 - 1 - i + k, top + i, Fill(st, top + i));
                }
            }
            *pOut = Normalise(st, Dress(st, fill));
            return true;
        }
        case 0x041D: return Native(st, 'H', pOut);
        case 0x041E: return Native(st, 'O', pOut);
        case 0x0420: return Native(st, 'P', pOut);
        case 0x0421: return Native(st, 'C', pOut);
        case 0x0422: return Native(st, 'T', pOut);
        case 0x0425: return Native(st, 'X', pOut);
        case 0x0406: return Native(st, 'I', pOut);
        case 0x0417: // З: the digit 3, or B without its stem beside its bowls
        {
            if (Native(st, '3', pOut) && InkOfImg(*pOut).mAny)
            {
                return true;
            }
            Img bb;
            if (!Native(st, 'B', &bb))
            {
                return false;
            }
            Build b(w, H);
            for (s32 y = 0; y < H; y++)
            {
                const std::vector<Run> c = Cores(st, bb, y);
                b.Row(st, bb, y, c.size() >= 2 ? c[0].r + 1 : 0, bb.w - 1, 0, y);
            }
            return done(b);
        }
        case 0x0401:
            return Native(st, 137, pOut) || (Native(st, 'E', pOut) && AddTopMark(st, pOut, kMarkDieresis, false));
        case 0x0407:
            return Native(st, 141, pOut) || (Native(st, 'I', pOut) && AddTopMark(st, pOut, kMarkDieresis, false));
        case 0x0418: // И: N mirrored
            return Native(st, 'N', &a) && (HasDiagonal(st, a) ? (*pOut = Normalise(st, Mirror(st, a)), true) : ArchI(st, false, pOut));
        case 0x042F: // Я: R mirrored
            return Native(st, 'R', &a) && (*pOut = Normalise(st, Mirror(st, a)), true);
        case 0x0419: // Й
            return Upper(st, 0x0418, pOut) && AddTopMark(st, pOut, kMarkBreve, false);
        case 0x0413: // Г: F without its middle arm
        case 0x0490: // Ґ: and an upturn, the top of H's right stem
        {
            Build b(w, H);
            Paste(b, st, f, 0, fTop, 0);
            StemAlone(b, st, f, qF, fTop + 1, fTop + 1, st.mStemBottom, 0);
            Paste(b, st, f, st.mStemBottom + 1, H - 1, 0);
            if (letter == 0x0490)
            {
                const std::vector<Run> groups = ArmGroups(st, f);
                const s32 ya = groups.empty() ? (st.mCapTop + fTop) / 2 : (groups[0].l + groups[0].r) / 2;
                const std::vector<Run> arm = Cores(st, f, ya);
                const s32 dx = (arm.empty() ? hs.mRight.r : arm.back().r) - hs.mRight.r;
                // As high as the arm is thick, in the room over the capitals; above them the stem keeps its colours.
                s32 up = (groups.empty() ? 2 : groups[0].r - groups[0].l + 1) + sT;
                up = up > st.mCapTop - 1 ? st.mCapTop - 1 : up;
                up = up < 1 ? 1 : up;
                b.mRecolour = false;
                for (s32 y = st.mCapTop - up; y <= ya; y++)
                {
                    b.Row(st, h, y + up, hs.mRight.l - static_cast<s32>(st.mSide[kLeft].size()) + Slant(st, y + up, hs.mRow), h.w - 1, dx, y);
                }
                b.mRecolour = true;
            }
            return done(b);
        }
        case 0x041F: // П: F's top arm out to H's right stem
        case 0x041B: // Л: and J's hook for the left leg
        case 0x0414: // Д: over a wide foot with descenders
        {
            Build p(w, H);
            // A column of the arm past the stem's edges: repeated out to H's right stem.
            const std::vector<Run> fg = ArmGroups(st, f);
            const std::vector<Run> fc = Cores(st, f, fg.empty() ? st.mCapTop : (fg[0].l + fg[0].r) / 2);
            const s32 fs = fc.empty() ? qF + 2 : (qF + fc.back().r) / 2;
            // The arm's rows down through its bottom edge, then H's counter.
            const s32 armEnd = fg.empty() || fg[0].r + sB > fTop ? fTop : fg[0].r + sB;
            for (s32 y = 0; y <= armEnd; y++)
            {
                const s32 o = Slant(st, y, hs.mRow);
                p.Row(st, f, y, 0, fs + o, 0, y);
                for (s32 x = fs + o + 1; x < hs.mRight.l + o; x++)
                {
                    p.Put(st, f, fs + o, y, x, y);
                }
                p.Row(st, h, y, hs.mRight.l + o, h.w - 1, 0, y);
            }
            Paste(p, st, hc, armEnd + 1, H - 1, 0);
            if (letter == 0x041F)
            {
                return done(p);
            }
            const Img pe = p.Finish(st);
            if (letter == 0x041B)
            {
                Img j;
                if (!Native(st, 'J', &j))
                {
                    return false;
                }
                const Ink jInk = InkOfImg(j), hInk = InkOfImg(h);
                const s32 jm = (jInk.mTop + jInk.mBottom) / 2;
                const std::vector<Run> jc = Cores(st, j, jm);
                if (jc.empty())
                {
                    return false;
                }
                const Run js = jc.back();
                const std::vector<Run> pc = Cores(st, pe, jm);
                if (pc.empty())
                {
                    return false;
                }
                const s32 sL = static_cast<s32>(st.mSide[kLeft].size());
                const s32 s = js.l - jInk.mLeft > hs.mLeft.l - hInk.mLeft ? js.l - jInk.mLeft - (hs.mLeft.l - hInk.mLeft) : 0;
                // Room on the left for the hook.
                const s32 pad = j.w;
                Build b(w + pad, H);
                Paste(b, st, pe, 0, H - 1, s + pad);
                for (s32 y = jm; y <= jInk.mBottom; y++)
                {
                    const std::vector<Run> jr = RunsOf(j, y);
                    if (jr.empty() || jr[0].l >= js.l - sL)
                    {
                        continue;
                    }
                    const s32 o = Slant(st, y, jm);
                    b.Clear(0, pc[0].r + o + s + pad, y);
                    b.Row(st, j, y, 0, js.r + o, pc[0].r + s + pad - js.r, y);
                }
                return done(b);
            }
            // Д
            const s32 m = core / 2 > 1 ? core / 2 : 1;
            const Ink lInk = InkOfImg(st.mL), pInk = InkOfImg(pe);
            const s32 footTop = st.mStemBottom + 1;
            Build b(w, H);
            Paste(b, st, pe, 0, footTop - 1, m);
            const s32 newR = pInk.mRight + 2 * m;
            for (s32 y = footTop; y <= lInk.mBottom; y++)
            {
                const std::vector<Run> runs = RunsOf(st.mL, y);
                if (!runs.empty())
                {
                    b.Stretch(st, st.mL, y, {runs[0].l, runs.back().r}, runs[0].l, newR - (lInk.mRight - runs.back().r), st.mStemWidth,
                              sR + 2, y);
                }
            }
            for (s32 y = footTop; y <= footTop + sT; y++)
            {
                const s32 o = Slant(st, y, hs.mRow);
                b.Row(st, pe, footTop - 1, hs.mLeft.l + o, hs.mLeft.r + o, m, y);
                b.Row(st, pe, footTop - 1, hs.mRight.l + o, hs.mRight.r + o, m, y);
            }
            const s32 from = st.mBase - static_cast<s32>(st.mSide[kBottom].size());
            const s32 stemRight = hs.mLeft.r + sR;
            StemDown(b, st, h, hs, 0, from, DescenderBottom(st, H));
            StemDown(b, st, h, hs, newR - stemRight, from, DescenderBottom(st, H));
            return done(b);
        }
        case 0x0426: // Ц: H's stems on L's foot, and a tail
            *pOut = Normalise(st, OnFoot(st, hc, h, hs, core / 2 > 2 ? core / 2 : 2, true));
            return true;
        case 0x0428: // Ш: a third stem, from H's two, on L's foot
        case 0x0429: // Щ: and a tail
        {
            const s32 cw = hs.mLeft.r - hs.mLeft.l + 1, m = (cw + 1) / 2;
            const s32 cut1 = hs.mRight.l + m - 1, from2 = hs.mLeft.r - (cw - m) + 1;
            Build b(w, H);
            for (s32 y = 0; y < H; y++)
            {
                const s32 o = Slant(st, y, hs.mRow);
                b.Row(st, hc, y, 0, cut1 + o, 0, y);
                b.Row(st, hc, y, from2 + o, hc.w - 1, cut1 + 1 - from2, y);
            }
            const bool tail = letter == 0x0429;
            *pOut = Normalise(st, OnFoot(st, b.Finish(st), h, hs, tail ? (core / 2 > 2 ? core / 2 : 2) : 0, tail));
            return true;
        }
        case 0x0416: // Ж: K mirrored up to its stem's middle, then K from there
        {
            Img k;
            if (!Native(st, 'K', &k))
            {
                return false;
            }
            const s32 yk = st.mCapTop + sT + 1;
            const std::vector<Run> kc = Cores(st, k, yk);
            if (kc.empty())
            {
                return false;
            }
            const s32 mid = (kc[0].l + kc[0].r) / 2;
            const Img km = Mirror(st, k);
            Build b(km.w + k.w, H);
            for (s32 y = 0; y < H; y++)
            {
                const s32 my = mid + Slant(st, y, yk);
                const s32 shear = static_cast<s32>(floorf(2.0f * st.mSlant * (st.mBase - y) + 0.5f));
                const s32 split = k.h + shear + k.w - 1 - my;
                b.Row(st, km, y, 0, split, 0, y);
                b.Row(st, k, y, my + 1, k.w - 1, split - my, y);
            }
            return done(b);
        }
        case 0x0423: // У: Y with one arm on to the base
            return YShapedU(st, pOut);
        case 0x0427: // Ч: U's stems and bottom raised, H's right stem under it
        {
            const s32 jb = st.mCapTop + (st.mBase - st.mCapTop) * 3 / 5;
            const Img uf = FitRows(st, u, st.mCapTop, st.mBase, st.mCapTop, jb);
            Build b(w, H);
            const s32 pad = 8;
            Paste(b, st, uf, 0, H - 1, pad);
            s32 jcore = jb;
            while (jcore > st.mCapTop && !IsFill(st, uf.At(us.mRight.l + Slant(st, jcore, us.mRow), jcore), jcore))
            {
                jcore--;
            }
            for (s32 y = jcore + 1; y < H; y++)
            {
                const s32 o = Slant(st, y, hs.mRow);
                b.Row(st, hc, y, (hs.mLeft.r + hs.mRight.l) / 2 + 1 + o, h.w - 1, pad + us.mRight.l - hs.mRight.l, y);
            }
            return done(b);
        }
        case 0x0424: // Ф: O widened and lowered round H's left stem
        {
            Img o;
            if (!Native(st, 'O', &o))
            {
                return false;
            }
            const Ink oInk = InkOfImg(o);
            const s32 oc = (oInk.mLeft + oInk.mRight) / 2;
            const s32 n = st.mStemWidth;
            const s32 e = (st.mBase - st.mCapTop) / 8 > 1 ? (st.mBase - st.mCapTop) / 8 : 1;
            const Img of = FitRows(st, Widen(o, oc, n), st.mCapTop, st.mBase, st.mCapTop + e, st.mBase - e);
            const s32 x = oc + n / 2;
            const s32 dx = x - (hs.mLeft.l + hs.mLeft.r) / 2;
            Build b(w, H);
            Paste(b, st, of, 0, H - 1, 0);
            for (s32 y = st.mCapTop; y <= st.mBase; y++)
            {
                const s32 sl = Slant(st, y, hs.mRow);
                const u8 c = of.At(x + sl, y);
                if (!c || !(c && IsFill(st, c, y)))
                {
                    const bool counter = c && !Cores(st, of, y).empty();
                    if (!c || counter)
                    {
                        b.Row(st, hc, y, 0, hs.mLeft.r + sR + sl, dx, y);
                    }
                    else
                    {
                        b.Row(st, hc, y, hs.mLeft.l + sl, hs.mLeft.r + sl, dx, y);
                    }
                }
            }
            return done(b);
        }
        case 0x042C: // Ь: B's stem, then B from its waist down
        case 0x042A: // Ъ: and T's left arm
        case 0x042B: // Ы: and a stem
        case 0x0411: // Б: F's top arm over it
        {
            Img bb;
            if (!Native(st, 'B', &bb))
            {
                return false;
            }
            s32 w0 = -1;
            const s32 third = (st.mBase - st.mCapTop) / 3;
            for (s32 y = st.mCapTop + third; y <= st.mBase - third && w0 < 0; y++)
            {
                const std::vector<Run> c = Cores(st, bb, y);
                if (c.size() == 1 && c[0].r - c[0].l + 1 > core + 2)
                {
                    w0 = y;
                }
            }
            if (w0 < 0)
            {
                return false;
            }
            Stems bs;
            if (!StemsOf(st, bb, st.mCapTop + sT + 1, &bs))
            {
                return false;
            }
            const s32 qB = bs.mLeft.r;
            Build b(w, H);
            const s32 edgeTop = w0 - sT;
            StemAlone(b, st, bb, qB, st.mCapTop + sT + 1, 0, edgeTop - 1, 0);
            // The top bowl's top edge, widened to lead into the bottom bowl's right side one column a row.
            const std::vector<Run> waist = RunsOf(bb, w0), last = RunsOf(bb, st.mCapTop + sT - 1);
            const s32 widen = waist.empty() || last.empty() ? 0 : waist.back().r - 1 - last.back().r;
            for (s32 y = edgeTop; y < w0; y++)
            {
                const s32 o = Slant(st, y, st.mCapTop + sT + 1);
                const s32 sy = st.mCapTop + (y - edgeTop);
                const s32 so = Slant(st, sy, st.mCapTop + sT + 1);
                const std::vector<Run> top = RunsOf(bb, sy);
                b.Row(st, bb, y, 0, qB + o, 0, y);
                if (!top.empty() && top.back().r > qB + 1 + so)
                {
                    const Run run = {qB + 1 + so, top.back().r};
                    b.Stretch(st, bb, sy, run, run.l + o - so, run.r + o - so + widen, 1, sR + 2, y);
                }
            }
            Paste(b, st, bb, w0, H - 1, 0);
            if (letter == 0x0411)
            {
                for (s32 y = 0; y <= fTop; y++)
                {
                    b.Clear(0, w - 1, y);
                }
                Paste(b, st, f, 0, fTop, 0);
            }
            Img soft = b.Finish(st);
            if (letter == 0x042B)
            {
                const Ink sInk = InkOfImg(soft);
                Build y2(w, H);
                Paste(y2, st, soft, 0, H - 1, 0);
                const s32 gap = st.mGap + 1 > 1 ? st.mGap + 1 : 1;
                for (s32 y = 0; y < H; y++)
                {
                    y2.Row(st, hc, y, 0, hs.mLeft.r + sR + Slant(st, y, hs.mRow), sInk.mRight + 1 + gap - InkOfImg(h).mLeft, y);
                }
                soft = y2.Finish(st);
            }
            if (letter == 0x042A)
            {
                Img t;
                if (!Native(st, 'T', &t))
                {
                    return false;
                }
                const s32 tTop = TopBlockEnd(st, t);
                const std::vector<Run> tc = Cores(st, t, tTop + 2);
                if (tc.empty())
                {
                    return false;
                }
                const Ink tInk = InkOfImg(t);
                const s32 sL = static_cast<s32>(st.mSide[kLeft].size());
                const s32 arm = tc[0].l - tInk.mLeft, want = arm * 3 / 5 > sL + 2 ? arm * 3 / 5 : sL + 2;
                const Img ts = Widen(t, tInk.mLeft + sL + 1, -(arm > want ? arm - want : 0));
                const s32 tq = tc[0].r - (arm > want ? arm - want : 0);
                const s32 q = StemCoreEnd(st, soft, st.mCapTop + sT + 1);
                Build y2(w, H);
                const s32 dx = tq - q;
                Paste(y2, st, soft, tTop + 1, H - 1, dx);
                for (s32 y = 0; y <= tTop; y++)
                {
                    const s32 o = Slant(st, y, tTop + 2);
                    y2.Row(st, ts, y, 0, tq + o, 0, y);
                    y2.Row(st, soft, y, q + 1 + o, soft.w - 1, dx, y);
                }
                soft = y2.Finish(st);
            }
            *pOut = Normalise(st, soft);
            return true;
        }
        case 0x042E: // Ю: H's left stem and half its crossbar, then O
        {
            Img o;
            if (!Native(st, 'O', &o))
            {
                return false;
            }
            const s32 k = (hs.mRight.l - hs.mLeft.r - 1) / 2 > 1 ? (hs.mRight.l - hs.mLeft.r - 1) / 2 : 1;
            const s32 cut = hs.mLeft.r + k;
            const s32 dxO = cut + 1 - InkOfImg(o).mLeft;
            Build b(w, H);
            for (s32 y = 0; y < H; y++)
            {
                const s32 sl = Slant(st, y, hs.mRow);
                b.Row(st, h, y, 0, cut + sl, 0, y);
                const u8 c = h.At(cut + sl, y);
                const std::vector<Run> oc = Cores(st, o, y);
                if (c && IsFill(st, c, y) && !oc.empty())
                {
                    for (s32 x = cut + sl + 1; x < oc[0].l + dxO; x++)
                    {
                        b.Put(st, h, cut + sl, y, x, y);
                    }
                    b.Row(st, o, y, oc[0].l, o.w - 1, dxO, y);
                }
                else
                {
                    b.Row(st, o, y, 0, o.w - 1, dxO, y);
                }
            }
            return done(b);
        }
        case 0x0404: // Є: C with E's middle arm
        case 0x042D: // Э: Є mirrored
        {
            Img c, e;
            if (!Native(st, 'C', &c) || !Native(st, 'E', &e))
            {
                return false;
            }
            const s32 eTop = TopBlockEnd(st, e);
            const s32 qE = StemCoreEnd(st, e, eTop + 1);
            const Ink cInk = InkOfImg(c);
            const s32 cm = (st.mCapTop + st.mBase) / 2;
            const std::vector<Run> cc = Cores(st, c, cm);
            if (cc.empty())
            {
                return false;
            }
            const s32 qC = cc[0].r;
            // The middle arm: E's second arm group, out to halfway to its neighbours.
            const std::vector<Run> groups = ArmGroups(st, e);
            if (groups.size() < 3)
            {
                return false;
            }
            const s32 a0 = (groups[0].r + groups[1].l) / 2 + 1, a1 = (groups[1].r + groups[2].l) / 2;
            s32 armEnd = 0;
            for (s32 y = a0; y <= a1; y++)
            {
                const std::vector<Run> r = RunsOf(e, y);
                armEnd = !r.empty() && r.back().r > armEnd ? r.back().r : armEnd;
            }
            const s32 want = qC + (cInk.mRight - cInk.mLeft) * 11 / 20;
            const s32 cutCols = armEnd - qE + qC > want ? armEnd - qE + qC - want : 0;
            const Img es = Widen(e, qE + 2, -cutCols);
            Build b(w, H);
            for (s32 y = 0; y < H; y++)
            {
                const s32 sl = Slant(st, y, cm);
                if (y >= a0 && y <= a1)
                {
                    b.Row(st, c, y, 0, qC + sl, 0, y);
                    b.Row(st, es, y, qE + 1 + Slant(st, y, eTop + 1), es.w - 1, qC + sl - qE - Slant(st, y, eTop + 1), y);
                }
                else
                {
                    b.Row(st, c, y, 0, c.w - 1, 0, y);
                }
            }
            const Img ye = b.Finish(st);
            *pOut = Normalise(st, letter == 0x0404 ? ye : Mirror(st, ye));
            return true;
        }
        default:
            return false;
    }
}

bool BuildLetter(GetGlyphFn getGlyph, void* pContext, u16 letter, Canvas* pOut)
{
    Style st;
    Img g;
    if (!InitStyle(getGlyph, pContext, &st) || !Make(st, letter, &g))
    {
        return false;
    }
    pOut->mWidth = g.w;
    pOut->mHeight = g.h;
    pOut->mPixels = g.px;
    return true;
}
} // namespace

const u16 kLetters[] = {0x0104, 0x0105, 0x0106, 0x0107, 0x0118, 0x0119, 0x0141, 0x0142, 0x0143, 0x0144,
                        0x015A, 0x015B, 0x0179, 0x017A, 0x017B, 0x017C, 0x00C3, 0x00E3, 0x00D5, 0x00F5,
                        // Cyrillic capitals А to Я, Ё, Ukrainian Є І Ї Ґ
                        0x0410, 0x0411, 0x0412, 0x0413, 0x0414, 0x0415, 0x0416, 0x0417, 0x0418, 0x0419, 0x041A,
                        0x041B, 0x041C, 0x041D, 0x041E, 0x041F, 0x0420, 0x0421, 0x0422, 0x0423, 0x0424, 0x0425,
                        0x0426, 0x0427, 0x0428, 0x0429, 0x042A, 0x042B, 0x042C, 0x042D, 0x042E, 0x042F, 0x0401,
                        0x0404, 0x0406, 0x0407, 0x0490,
                        // lower case а to я, ё, є і ї ґ
                        0x0430, 0x0431, 0x0432, 0x0433, 0x0434, 0x0435, 0x0436, 0x0437, 0x0438, 0x0439, 0x043A,
                        0x043B, 0x043C, 0x043D, 0x043E, 0x043F, 0x0440, 0x0441, 0x0442, 0x0443, 0x0444, 0x0445,
                        0x0446, 0x0447, 0x0448, 0x0449, 0x044A, 0x044B, 0x044C, 0x044D, 0x044E, 0x044F, 0x0451,
                        0x0454, 0x0456, 0x0457, 0x0491,
                        // Turkish İ ı Ğ ğ Ş ş
                        0x0130, 0x0131, 0x011E, 0x011F, 0x015E, 0x015F};
const s32 kLetterCount = sizeof(kLetters) / sizeof(kLetters[0]);

bool Compose(GetGlyphFn getGlyph, void* pContext, u16 letter, Canvas* pOut)
{
    if ((letter >= 0x0400 && letter < 0x0500) || letter == 0x0130 || letter == 0x0131 || letter == 0x011E || letter == 0x011F ||
        letter == 0x015E || letter == 0x015F)
    {
        return BuildLetter(getGlyph, pContext, letter, pOut);
    }
    const Letter* pLetter = NULL;
    for (const Letter& l : kTable)
    {
        pLetter = l.mCodePoint == letter ? &l : pLetter;
    }
    View base;
    if (!pLetter || !getGlyph(pContext, static_cast<u8>(pLetter->mBase), &base) || !base.mpPixels)
    {
        return false;
    }
    const Ink ink = InkOf(base);
    const s32 shift = WesternShift(getGlyph, pContext);
    const s32 lower = pLetter->mBase >= 'a';
    std::vector<Pixel> mark;
    if (ink.mAny)
    {
        Ink donorInk;
        const s32 centre2 = ink.mLeft + ink.mRight;
        // A top mark keeps its place over its donor's base: centred the same, as high over the top.
        const auto placeTop = [&](std::vector<Pixel>& m, const Ink& from, bool centre)
        {
            s32 l, r, t, b;
            Bounds(m, &l, &r, &t, &b);
            const s32 shiftX = centre ? (centre2 - (l + r)) / 2 : (centre2 - (from.mLeft + from.mRight)) / 2;
            for (Pixel& p : m)
            {
                p.mX += shiftX;
                p.mY += ink.mTop - from.mTop;
            }
        };
        switch (pLetter->mMark)
        {
            case kAcute:
                if (ExtractFrom(getGlyph, pContext, kAcuteDonors[lower], shift, false, &mark, &donorInk))
                {
                    placeTop(mark, donorInk, false);
                }
                break;
            case kTilde:
                if (ExtractFrom(getGlyph, pContext, kTildeDonors[lower], shift, false, &mark, &donorInk))
                {
                    placeTop(mark, donorInk, true);
                }
                else if (ExtractFrom(getGlyph, pContext, kAcuteDonors[lower], shift, false, &mark, &donorInk))
                {
                    for (Pixel& p : mark)
                    {
                        p.mY += ink.mTop - donorInk.mTop;
                    }
                    Edges edges;
                    if (FontEdges(getGlyph, pContext, &edges))
                    {
                        mark = DrawTilde(mark, ink.mTop, centre2, base.mHeight, edges);
                    }
                }
                break;
            case kDot:
                if (ExtractFrom(getGlyph, pContext, kDotDonors[lower], shift, false, &mark, &donorInk))
                {
                    mark = FirstPart(mark);
                    placeTop(mark, donorInk, true);
                }
                break;
            case kOgonek:
                if (ExtractFrom(getGlyph, pContext, kCedillaDonors[lower], shift, true, &mark, &donorInk))
                {
                    // The cedilla mirrored, its right edge under the letter's last pixel on the bottom row.
                    s32 l, r, t, b;
                    Bounds(mark, &l, &r, &t, &b);
                    s32 right = ink.mRight;
                    while (right > ink.mLeft && !At(base, right, ink.mBottom))
                    {
                        right--;
                    }
                    // Each row keeps its colours in their order from the left: the shading stays on its side.
                    std::vector<Pixel> mirrored = mark;
                    for (Pixel& p : mirrored)
                    {
                        p.mX = right - (p.mX - l);
                        p.mY += ink.mBottom - donorInk.mBottom;
                    }
                    const auto byX = [](const Pixel& a, const Pixel& b) { return a.mY != b.mY ? a.mY < b.mY : a.mX < b.mX; };
                    std::sort(mark.begin(), mark.end(), byX);
                    std::sort(mirrored.begin(), mirrored.end(), byX);
                    for (size_t i = 0; i < mark.size(); i++)
                    {
                        mirrored[i].mColour = mark[i].mColour;
                    }
                    mark = mirrored;
                }
                break;
            case kStroke:
            {
                Edges edges;
                if (FontEdges(getGlyph, pContext, &edges))
                {
                    mark = edges.mInner <= 2 ? DrawPixelStroke(base, ink, edges) : DrawStroke(base, ink, edges);
                }
                break;
            }
        }
    }

    // The glyph's box, grown for a mark past its sides; it keeps the base's gap after the letter.
    s32 left = 0, right = base.mWidth - 1;
    for (const Pixel& p : mark)
    {
        left = p.mX < left ? p.mX : left;
    }
    // A mark past the left side keeps a column clear before it, as the letters keep after them.
    left = left < 0 ? left - 1 : left;
    const s32 gap = ink.mAny ? base.mWidth - 1 - ink.mRight : 0;
    for (const Pixel& p : mark)
    {
        right = p.mX + gap > right ? p.mX + gap : right;
    }
    pOut->mWidth = right - left + 1;
    pOut->mHeight = base.mHeight;
    pOut->mPixels.assign(static_cast<size_t>(pOut->mWidth) * pOut->mHeight, 0);
    for (s32 y = 0; y < base.mHeight; y++)
    {
        for (s32 x = 0; x < base.mWidth; x++)
        {
            pOut->mPixels[y * pOut->mWidth + x - left] = At(base, x, y);
        }
    }
    for (const Pixel& p : mark)
    {
        if (p.mY >= 0 && p.mY < pOut->mHeight)
        {
            pOut->mPixels[p.mY * pOut->mWidth + p.mX - left] = p.mColour;
        }
    }
    return true;
}
} // namespace PortGlyphCompose
