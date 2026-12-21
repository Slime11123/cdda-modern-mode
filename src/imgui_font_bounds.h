#pragma once
#ifndef CATA_SRC_IMGUI_FONT_BOUNDS_H
#define CATA_SRC_IMGUI_FONT_BOUNDS_H

#include <algorithm>
#include <imgui/imgui.h>

namespace cataimgui
{
// Merged fallback faces inherit the first face's ascent. With a bitmap Latin
// font that can place the top strokes of Han characters above the line box.
// Keep a common baseline (including punctuation), without moving Latin text,
// changing advances or expanding the clip rectangle of scrolling children.
inline void fit_cjk_to_line( ImFont &font )
{
    float top = font.FontSize;
    float bottom = 0;
    for( const ImFontGlyph &g : font.Glyphs ) {
        if( g.Visible && g.Codepoint >= 0x3400 && g.Codepoint <= 0x9fff ) {
            top = std::min( top, g.Y0 );
            bottom = std::max( bottom, g.Y1 );
        }
    }
    if( top >= 0 && bottom <= font.FontSize ) {
        return;
    }
    const float shift = top < 0 ? -top : font.FontSize - bottom;
    for( ImFontGlyph &g : font.Glyphs ) {
        const unsigned int c = g.Codepoint;
        if( !g.Visible || !( ( c >= 0x3000 && c <= 0x9fff ) ||
                             ( c >= 0xf900 && c <= 0xfaff ) || ( c >= 0xff01 && c <= 0xffef ) ) ) {
            continue;
        }
        const float height = g.Y1 - g.Y0;
        const float y = std::clamp( g.Y0 + shift, 0.f, std::max( 0.f, font.FontSize - height ) );
        g.Y0 = y;
        g.Y1 = std::min( y + height, font.FontSize );
    }
}
}

#endif
