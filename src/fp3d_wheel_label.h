#pragma once
#ifndef CATA_SRC_FP3D_WHEEL_LABEL_H
#define CATA_SRC_FP3D_WHEEL_LABEL_H

#include <string>
#include <string_view>
#include <vector>

#include "catacharset.h"

namespace fp3d_quick_menu
{
template<typename Fits>
std::string fit_wheel_label( std::string label, bool keep_quantity, Fits fits )
{
    if( fits( label ) ) {
        return label;
    }
    const auto split = keep_quantity ? label.rfind( " ×" ) : std::string::npos;
    const std::string suffix = split == std::string::npos ? "" : label.substr( split );
    const std::string name = label.substr( 0, split );
    // Reducing the display width by one can leave a wide final glyph intact.
    std::vector<std::string_view> glyphs;
    utf8_display_split_into( name, glyphs );
    for( auto it = glyphs.rbegin(); it != glyphs.rend(); ++it ) {
        label.assign( name, 0, it->data() - name.data() );
        label += "…";
        label += suffix;
        if( fits( label ) ) {
            break;
        }
    }
    return label;
}
} // namespace fp3d_quick_menu

#endif
