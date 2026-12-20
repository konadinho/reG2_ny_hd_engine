// Contact sheet of the letters PortGlyphPaint and PortGlyphCompose build, for each font of a style, as a PPM:
//   clang++ -std=c++20 -Wno-c23-extensions -I Source port/tools/glyph_sheet.cpp port/src/glyph_compose.cpp \
//     port/src/glyph_paint.cpp -o glyph_sheet
//   ./glyph_sheet data/fstyle.sty sheet.ppm [scale] [pairs]
// Row by row: the font's base letters and accented donors, the built letters, two sample lines. With "pairs", for each
// font and built letter: its base letter, the letter, and an accented letter the font has with a like mark.
#include "../src/glyph_compose.hpp"
#include "../src/glyph_paint.hpp"
#include <stdio.h>
#include <string.h>
#include <string>
#include <vector>

using namespace PortGlyphCompose;

namespace
{
struct Style
{
    std::vector<u8> mSprx, mSprg, mPalx, mPpal, mFonb;
    u16 mSpriteBase[6], mPaletteBase[8];
};

bool Load(const char* pPath, Style* pStyle)
{
    FILE* pFile = fopen(pPath, "rb");
    if (!pFile)
    {
        return false;
    }
    std::vector<u8> data;
    u8 buf[65536];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), pFile)) > 0)
    {
        data.insert(data.end(), buf, buf + n);
    }
    fclose(pFile);
    std::vector<u8> sprb, palb;
    for (size_t off = 6; off + 8 <= data.size();)
    {
        const std::string type(reinterpret_cast<const char*>(&data[off]), 4);
        u32 size;
        memcpy(&size, &data[off + 4], 4);
        std::vector<u8> chunk(data.begin() + off + 8, data.begin() + off + 8 + size);
        if (type == "SPRX") pStyle->mSprx = chunk;
        if (type == "SPRG") pStyle->mSprg = chunk;
        if (type == "PALX") pStyle->mPalx = chunk;
        if (type == "PPAL") pStyle->mPpal = chunk;
        if (type == "FONB") pStyle->mFonb = chunk;
        if (type == "SPRB") sprb = chunk;
        if (type == "PALB") palb = chunk;
        off += 8 + size;
    }
    u16 sum = 0;
    for (s32 i = 0; i < 6; i++)
    {
        pStyle->mSpriteBase[i] = sum;
        sum += sprb[i * 2] | sprb[i * 2 + 1] << 8;
    }
    sum = 0;
    for (s32 i = 0; i < 8; i++)
    {
        pStyle->mPaletteBase[i] = sum;
        sum += palb[i * 2] | palb[i * 2 + 1] << 8;
    }
    return true;
}

u16 Word(const std::vector<u8>& v, size_t i)
{
    return v[i * 2] | v[i * 2 + 1] << 8;
}

struct Font
{
    const Style* mpStyle;
    s32 mFirst; // sprite index of glyph 33
    s32 mCount;
};

bool GetGlyph(void* pContext, u16 code, View* pOut)
{
    const Font& f = *static_cast<Font*>(pContext);
    const s32 off = code - 33;
    if (off < 0 || off >= f.mCount)
    {
        return false;
    }
    const u8* e = &f.mpStyle->mSprx[(f.mFirst + off) * 8];
    u32 ptr;
    memcpy(&ptr, e, 4);
    *pOut = {e[4], e[5], 256, &f.mpStyle->mSprg[ptr]};
    return true;
}

struct Image
{
    s32 mW, mH;
    std::vector<u32> mPx;
    void Put(s32 x, s32 y, u32 c)
    {
        if (x >= 0 && y >= 0 && x < mW && y < mH)
        {
            mPx[y * mW + x] = c;
        }
    }
};

u32 PalColour(const Style& s, s32 phys, u8 index)
{
    const size_t base = 4 * ((phys & 63) + ((phys & ~63) << 8)) + index * 256;
    return s.mPpal[base + 2] << 16 | s.mPpal[base + 1] << 8 | s.mPpal[base];
}

s32 Blit(Image* pImage, const Style& s, s32 phys, s32 x, s32 y, s32 w, s32 h, const u8* p, s32 stride, s32 scale, u32 back)
{
    for (s32 j = 0; j < h; j++)
    {
        for (s32 i = 0; i < w; i++)
        {
            const u8 c = p[j * stride + i];
            for (s32 a = 0; a < scale * scale; a++)
            {
                pImage->Put(x + i * scale + a % scale, y + j * scale + a / scale, c ? PalColour(s, phys, c) : back);
            }
        }
    }
    return w * scale;
}

// The letter as the game builds it.
bool Built(void* pFont, u16 letter, Canvas* pOut)
{
    return PortGlyphPaint::Paint(GetGlyph, pFont, letter, pOut) || Compose(GetGlyph, pFont, letter, pOut);
}
} // namespace

int main(int argc, char** argv)
{
    if (argc < 3)
    {
        fprintf(stderr, "usage: glyph_sheet <style.sty> <out.ppm> [scale]\n");
        return 1;
    }
    Style s;
    if (!Load(argv[1], &s))
    {
        return 1;
    }
    const s32 scale = argc > 3 ? atoi(argv[3]) : 2;
    const bool pairs = argc > 4 && strcmp(argv[4], "pairs") == 0;
    const u16 fontCount = Word(s.mFonb, 0);
    const u16 donors[] = {'A', 'C', 'E', 'L', 'N', 'O', 'S', 'Z', 143, 145, 133, 173, 'a', 'c', 'e', 'l', 'n', 'o', 's', 'z', 166, 168, 156, 174};
    // Sample lines, in code points (letters PortGlyphCompose builds) and western glyph codes (below 256).
    const u16 sample1[] = {'Z', 0x0104, 'B', 0x00D3, 'L', 0x0118, ' ', 0x0141, 0x00D3, 'D', 0x0179, ' ', 0x015A, 'W', 0x0143, 'C', 0x0106,
                           ' ', 'N', 0x00C3, 'O', ' ', 'P', 'E', 0x00D5, 'E', 'S', ' ', 0x017B, 0x00D3, 0x0141, 'W'};
    const u16 sample2[] = {'z', 'a', 0x017C, 0x00F3, 0x0142, 0x0107, ' ', 'g', 0x0119, 0x015B, 'l', 0x0105, ' ', 'j', 'a', 0x017A, 0x0144, ' ',
                           'n', 0x00E3, 'o', ' ', 'p', 0x00F5, 'e', ' ', 'm', 'a', 0x00E7, 0x00E3};
    if (pairs)
    {
        // Base, built letter and a native letter with a like mark (western glyph codes), per built letter.
        struct Triple
        {
            u16 mBase, mLetter, mNative;
        };
        const Triple kTriples[] = {{'A', 0x0104, 133}, {'a', 0x0105, 156}, {'C', 0x0106, 143}, {'c', 0x0107, 166},
                                   {'E', 0x0118, 133}, {'e', 0x0119, 156}, {'L', 0x0141, 'L'}, {'l', 0x0142, 'l'},
                                   {'N', 0x0143, 143}, {'n', 0x0144, 166}, {'S', 0x015A, 143}, {'s', 0x015B, 166},
                                   {'Z', 0x0179, 143}, {'z', 0x017A, 166}, {'Z', 0x017B, 145}, {'z', 0x017C, 168},
                                   {'A', 0x00C3, 173}, {'a', 0x00E3, 174}, {'O', 0x00D5, 173}, {'o', 0x00F5, 174}};
        std::vector<Font> fonts;
        std::vector<s32> heights;
        s32 first2 = s.mSpriteBase[5];
        for (s32 f = 0; f < fontCount; f++)
        {
            const s32 count = Word(s.mFonb, f + 1);
            Font font = {&s, first2, count};
            first2 += count;
            View v;
            if (count >= 100 && GetGlyph(&font, 'A', &v))
            {
                fonts.push_back(font);
                heights.push_back(v.mHeight);
            }
        }
        Image sheet = {2400, 0, {}};
        for (s32 h : heights)
        {
            sheet.mH += (h + 4) * scale * 6;
        }
        sheet.mPx.assign(static_cast<size_t>(sheet.mW) * sheet.mH, 0x101010);
        s32 y = 0;
        for (size_t f = 0; f < fonts.size(); f++)
        {
            Font& font = fonts[f];
            const s32 phys = Word(s.mPalx, s.mPaletteBase[1] + font.mFirst);
            s32 x = 0, line = 0;
            for (const Triple& t : kTriples)
            {
                View base, native;
                Canvas c;
                if (!GetGlyph(&font, t.mBase, &base) || !Built(&font, t.mLetter, &c))
                {
                    continue;
                }
                const bool hasNative = GetGlyph(&font, t.mNative, &native);
                const s32 need = (base.mWidth + c.mWidth + (hasNative ? native.mWidth : 0) + 4) * scale;
                if (x + need > sheet.mW)
                {
                    x = 0;
                    line++;
                }
                const s32 ly = y + line * (heights[f] + 4) * scale;
                x += Blit(&sheet, s, phys, x, ly, base.mWidth, base.mHeight, base.mpPixels, base.mStride, scale, 0x3C2850) + scale;
                x += Blit(&sheet, s, phys, x, ly, c.mWidth, c.mHeight, c.mPixels.data(), c.mWidth, scale, 0x285038) + scale;
                if (hasNative)
                {
                    x += Blit(&sheet, s, phys, x, ly, native.mWidth, native.mHeight, native.mpPixels, native.mStride, scale, 0x3C2850);
                }
                x += 4 * scale;
            }
            y += (line + 1) * (heights[f] + 4) * scale;
        }
        sheet.mH = y;
        FILE* pOut = fopen(argv[2], "wb");
        fprintf(pOut, "P6\n%d %d\n255\n", sheet.mW, sheet.mH);
        for (s32 i = 0; i < sheet.mW * sheet.mH; i++)
        {
            const u32 c = sheet.mPx[i];
            const u8 rgb[3] = {static_cast<u8>(c >> 16), static_cast<u8>(c >> 8), static_cast<u8>(c)};
            fwrite(rgb, 1, 3, pOut);
        }
        fclose(pOut);
        return 0;
    }
    Image image = {0, 0, {}};
    image.mW = 3800;
    image.mH = 0;
    struct Row
    {
        Font mFont;
        s32 mHeight;
    };
    std::vector<Row> rows;
    s32 first = s.mSpriteBase[5];
    for (s32 f = 0; f < fontCount; f++)
    {
        const s32 count = Word(s.mFonb, f + 1);
        Font font = {&s, first, count};
        first += count;
        if (count < 100)
        {
            continue;
        }
        View v;
        GetGlyph(&font, 'A', &v);
        rows.push_back({font, v.mHeight});
        image.mH += (v.mHeight * 3 + 12) * scale;
    }
    image.mPx.assign(static_cast<size_t>(image.mW) * image.mH, 0x101010);
    s32 y = 0;
    for (Row& row : rows)
    {
        Font& font = row.mFont;
        const s32 phys = Word(s.mPalx, s.mPaletteBase[1] + font.mFirst);
        const u32 back = 0x3C2850;
        s32 x = 0;
        for (u16 code : donors)
        {
            View v;
            if (GetGlyph(&font, code, &v))
            {
                x += Blit(&image, s, phys, x, y, v.mWidth, v.mHeight, v.mpPixels, v.mStride, scale, back) + scale;
            }
        }
        x += 6 * scale;
        for (s32 i = 0; i < kLetterCount; i++)
        {
            Canvas c;
            if (Built(&font, kLetters[i], &c))
            {
                x += Blit(&image, s, phys, x, y, c.mWidth, c.mHeight, c.mPixels.data(), c.mWidth, scale, 0x285038) + scale;
            }
        }
        for (s32 line = 0; line < 2; line++)
        {
            x = 0;
            const s32 ly = y + (line + 1) * (row.mHeight + 2) * scale;
            const u16* pText = line ? sample2 : sample1;
            const s32 len = line ? sizeof(sample2) / 2 : sizeof(sample1) / 2;
            for (s32 i = 0; i < len; i++)
            {
                const u16 ch = pText[i];
                Canvas c;
                View v;
                bool built = false;
                for (s32 k = 0; k < kLetterCount; k++)
                {
                    built |= kLetters[k] == ch;
                }
                if (ch == ' ')
                {
                    GetGlyph(&font, 'I', &v);
                    x += v.mWidth * scale;
                }
                else if (built && Built(&font, ch, &c))
                {
                    x += Blit(&image, s, phys, x, ly, c.mWidth, c.mHeight, c.mPixels.data(), c.mWidth, scale, 0);
                }
                else
                {
                    const u16 code = ch == 0x00D3 ? 143 : ch == 0x00F3 ? 166 : ch == 0x00E7 ? 156 : ch;
                    if (GetGlyph(&font, code, &v))
                    {
                        x += Blit(&image, s, phys, x, ly, v.mWidth, v.mHeight, v.mpPixels, v.mStride, scale, 0);
                    }
                }
            }
        }
        y += (row.mHeight * 3 + 12) * scale;
    }
    FILE* pOut = fopen(argv[2], "wb");
    fprintf(pOut, "P6\n%d %d\n255\n", image.mW, image.mH);
    for (u32 c : image.mPx)
    {
        const u8 rgb[3] = {static_cast<u8>(c >> 16), static_cast<u8>(c >> 8), static_cast<u8>(c)};
        fwrite(rgb, 1, 3, pOut);
    }
    fclose(pOut);
    return 0;
}
