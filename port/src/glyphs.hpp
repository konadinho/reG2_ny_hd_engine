// The letters of the port's languages the styles' fonts lack (PortGlyphPaint, PortGlyphCompose), each built at its
// first use.
// In text they have glyph codes of their own: 0xE000 plus the letter's code point, in Unicode's private use area.
#pragma once

#include "types.hpp"

class gtx_0x106C;
struct sprite_index;
struct STexture;
struct TextureCache;

namespace PortGlyphs
{
// The glyph code of a letter built at run time, 0 for any other code point.
u16 FromUnicode(u32 code_point);
bool IsGlyph(u16 glyph_code);
// A built letter's upper case glyph code, or glyph_code itself.
u16 ToUpper(u16 glyph_code);

// The built letter's sprite in the style's font, NULL where the glyph code is not one or the font has no base letter.
sprite_index* Find(const gtx_0x106C* pStyle, u16 font_type, u16 glyph_code);
// The style is freed.
void Forget(const gtx_0x106C* pStyle);

// The texture for DrawString's palette, NULL if the letter has none.
STexture* GetTexture(TextureCache* pCache, u16 font_type, u16 glyph_code, s32 palette_type, s16 remap);
} // namespace PortGlyphs
