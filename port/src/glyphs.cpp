#include "glyphs.hpp"
#include "TextureCache.hpp"
#include "enums.hpp"
#include "gbh_graphics.hpp"
#include "glyph_compose.hpp"
#include "glyph_paint.hpp"
#include "gtx_0x106C.hpp"
#include "crt_stubs.hpp"
#include "memory.hpp"
#include <deque>
#include <map>
#include <memory>
#include <string.h>
#include <vector>

namespace PortGlyphs
{
namespace
{
const u16 kFirst = 0xE000;

struct Built
{
    sprite_index mSprite; // its pixels in one of Style::mPages, 256 bytes a row as the style's pages
    s16 mBasePalette; // the physical palette of the font's base letter
};

// A style's letters, each built at its first use.
struct Style
{
    std::vector<std::unique_ptr<u8[]>> mPages; // 256 x 256, letters on shelves
    s32 mX = 256, mY = 0, mShelf = 0;
    std::deque<Built> mBuilt; // stable: Find hands out pointers into it
    std::vector<s32> mIndex; // font * kLetterCount + letter: into mBuilt, -1 if it cannot be built, -2 if not tried
};

std::map<const gtx_0x106C*, std::unique_ptr<Style>> sStyles;

struct FontContext
{
    const gtx_0x106C* mpStyle;
    u16 mFont;
    s32 mCount;
};

s32 FontCount(const gtx_0x106C* pStyle, u16 font)
{
    const font_base* pBase = pStyle->mFontBase;
    const s32 end = font + 1 < pBase->mFontCount ? pBase->mBase[font + 1] : pStyle->mFontBaseTotal;
    return end - pBase->mBase[font];
}

bool GetGlyph(void* pContext, u16 code, PortGlyphCompose::View* pOut)
{
    const FontContext& c = *static_cast<FontContext*>(pContext);
    const s32 off = code - 33;
    if (off < 0 || off >= c.mCount)
    {
        return false;
    }
    const sprite_index* pSprite = &c.mpStyle->mSpriteIndex[c.mpStyle->mSpriteBase2->mFont + c.mpStyle->mFontBase->mBase[c.mFont] + off];
    *pOut = {pSprite->mWidth, pSprite->mHeight, 256, pSprite->mpData};
    return true;
}

s32 LetterIndex(u16 glyph_code)
{
    // By code point: the built letters are all below U+0500.
    static const std::vector<s16> sIndex = []()
    {
        std::vector<s16> index(0x500, -1);
        for (s32 i = 0; i < PortGlyphCompose::kLetterCount; i++)
        {
            index[PortGlyphCompose::kLetters[i]] = static_cast<s16>(i);
        }
        return index;
    }();
    const u32 c = static_cast<u32>(glyph_code) - kFirst;
    return glyph_code >= kFirst && c < sIndex.size() ? sIndex[c] : -1;
}

u8* Place(Style& style, s32 w, s32 h)
{
    if (style.mX + w > 256)
    {
        style.mX = 0;
        style.mY += style.mShelf;
        style.mShelf = 0;
    }
    if (style.mPages.empty() || style.mY + h > 256)
    {
        style.mPages.emplace_back(new u8[256 * 256]());
        style.mX = style.mY = 0;
    }
    u8* p = style.mPages.back().get() + style.mY * 256 + style.mX;
    style.mX += w;
    style.mShelf = h > style.mShelf ? h : style.mShelf;
    return p;
}

const Built* FindBuilt(const gtx_0x106C* pStyle, u16 font_type, u16 glyph_code, s32* pIndex)
{
    const s32 letter = LetterIndex(glyph_code);
    if (letter < 0 || !pStyle || !pStyle->mFontBase || font_type >= pStyle->mFontBase->mFontCount)
    {
        return NULL;
    }
    std::unique_ptr<Style>& pEntry = sStyles[pStyle];
    if (!pEntry)
    {
        pEntry.reset(new Style());
        pEntry->mIndex.assign(static_cast<size_t>(pStyle->mFontBase->mFontCount) * PortGlyphCompose::kLetterCount, -2);
    }
    Style& style = *pEntry;
    s32& index = style.mIndex[font_type * PortGlyphCompose::kLetterCount + letter];
    if (index == -2)
    {
        index = -1;
        FontContext context = {pStyle, font_type, FontCount(pStyle, font_type)};
        PortGlyphCompose::View base;
        PortGlyphCompose::Canvas c;
        const u16 code = PortGlyphCompose::kLetters[letter];
        if (GetGlyph(&context, 'A', &base) &&
            (PortGlyphPaint::Paint(GetGlyph, &context, code, &c) || PortGlyphCompose::Compose(GetGlyph, &context, code, &c)) &&
            c.mWidth <= 255 && c.mHeight <= 255)
        {
            u8* pPixels = Place(style, c.mWidth, c.mHeight);
            for (s32 row = 0; row < c.mHeight; row++)
            {
                memcpy(pPixels + row * 256, &c.mPixels[row * c.mWidth], c.mWidth);
            }
            const u16 sprite = pStyle->mSpriteBase2->mFont + pStyle->mFontBase->mBase[font_type] + 'A' - 33;
            const s16 palette = pStyle->get_phys_pal(pStyle->GetTruePalette(palette_types_enum::sprites_2, sprite));
            style.mBuilt.push_back({{pPixels, static_cast<u8>(c.mWidth), static_cast<u8>(c.mHeight), 0}, palette});
            index = static_cast<s32>(style.mBuilt.size()) - 1;
        }
    }
    *pIndex = index;
    return index < 0 ? NULL : &style.mBuilt[index];
}
} // namespace

u16 FromUnicode(u32 code_point)
{
    return code_point < 0x500 && LetterIndex(static_cast<u16>(kFirst + code_point)) >= 0 ? static_cast<u16>(kFirst + code_point) : 0;
}

bool IsGlyph(u16 glyph_code)
{
    return LetterIndex(glyph_code) >= 0;
}

u16 ToUpper(u16 glyph_code)
{
    if (!IsGlyph(glyph_code))
    {
        return glyph_code;
    }
    const u16 c = glyph_code - kFirst;
    if (c == 0x0131)
    {
        // Turkish dotless ı: I.
        return 'I';
    }
    // Latin-1's lower case letters are 0x20 above their capitals; Latin Extended-A's pairs are capital then lower case
    // (Ł/ł and Ź/ź to Ž/ž at an odd code point); Cyrillic а to я 0x20 above, ё to џ 0x50, ґ after Ґ.
    u16 upper;
    if (c >= 0x0430 && c <= 0x044F)
    {
        upper = c - 0x20;
    }
    else if (c >= 0x0450 && c <= 0x045F)
    {
        upper = c - 0x50;
    }
    else if (c >= 0x0400)
    {
        upper = c >= 0x0490 && (c & 1) ? c - 1 : c;
    }
    else
    {
        upper = c < 0x100 ? (c >= 0xE0 ? c - 0x20 : c) : ((c >= 0x139 && c <= 0x148) || c >= 0x179 ? (c & 1 ? c : c - 1) : (c & 1 ? c - 1 : c));
    }
    return IsGlyph(kFirst + upper) ? kFirst + upper : glyph_code;
}

sprite_index* Find(const gtx_0x106C* pStyle, u16 font_type, u16 glyph_code)
{
    s32 index;
    const Built* pBuilt = FindBuilt(pStyle, font_type, glyph_code, &index);
    return pBuilt ? const_cast<sprite_index*>(&pBuilt->mSprite) : NULL;
}

void Forget(const gtx_0x106C* pStyle)
{
    sStyles.erase(pStyle);
}

STexture* GetTexture(TextureCache* pCache, u16 font_type, u16 glyph_code, s32 palette_type, s16 remap)
{
    s32 index;
    const Built* pBuilt = FindBuilt(gGtx_0x106C, font_type, glyph_code, &index);
    if (!pBuilt)
    {
        return NULL;
    }
    // The cache's set holds the textures of the style's letters 0 to n - 1 in the base and font remap palettes; it
    // grows to the letter's.
    RemapTextureSet& set = pCache->mPortGlyphs;
    const s32 perLetter = 1 + gGtx_0x106C->GetPaletteBaseOfType(palette_types_enum::font_remaps_8);
    const s32 have = set.mpTextures ? set.mTextureCount / perLetter : 0;
    if (index >= have)
    {
        const Style& style = *sStyles[gGtx_0x106C];
        STexture** ppTextures = static_cast<STexture**>(Memory::Checked_malloc(sizeof(STexture*) * (index + 1) * perLetter));
        for (s32 i = 0; i < have * perLetter; i++)
        {
            ppTextures[i] = set.mpTextures[i];
        }
        for (s32 i = have; i <= index; i++)
        {
            const sprite_index& sprite = style.mBuilt[i].mSprite;
            ppTextures[i * perLetter] = pgbh_RegisterTexture(sprite.mWidth, sprite.mHeight, sprite.mpData, style.mBuilt[i].mBasePalette, 0);
            for (s32 r = 1; r < perLetter; r++)
            {
                const u16 palette = gGtx_0x106C->get_phys_pal(gGtx_0x106C->GetTruePalette(palette_types_enum::font_remaps_8, r - 1));
                ppTextures[i * perLetter + r] = pgbh_RegisterTexture(sprite.mWidth, sprite.mHeight, sprite.mpData, palette, 1);
            }
        }
        crt::free(set.mpTextures);
        set.mpTextures = ppTextures;
        set.mTextureCount = static_cast<u16>((index + 1) * perLetter);
        set.mRemapsPerSprite = static_cast<u16>(perLetter);
        set.mbDoFree = true;
    }
    const s32 slot = palette_type == palette_types_enum::font_remaps_8 && remap >= 0 && remap + 1 < perLetter ? remap + 1 : 0;
    return set.mpTextures[index * perLetter + slot];
}
} // namespace PortGlyphs
