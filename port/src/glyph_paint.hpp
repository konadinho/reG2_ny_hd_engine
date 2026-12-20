// Capitals the big message font lacks, painted from shape masks (resources/glyphs/big_font.txt) in the colours of the
// font's own H, E and T. No game headers: tools use it too.
#pragma once

#include "glyph_compose.hpp"

namespace PortGlyphPaint
{
// The letter painted in the font; false for another font or a letter without a mask.
bool Paint(PortGlyphCompose::GetGlyphFn getGlyph, void* pContext, u16 letter, PortGlyphCompose::Canvas* pOut);
} // namespace PortGlyphPaint
