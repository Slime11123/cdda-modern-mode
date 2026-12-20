#pragma once
#ifndef CATA_SRC_FP3D_DIALOGUE_PAGES_H
#define CATA_SRC_FP3D_DIALOGUE_PAGES_H

#include <algorithm>
#include <cstddef>
#include <string>
#include <vector>

#include "fp3d_ui_language.h"

namespace fp3d_multiplayer
{
// Preserve the exact generated replies (including trials and randomized text).
// Navigation changes only the slice and reply sequence, never the dialogue topic.
struct response_page {
    static constexpr size_t limit = 128;
    static constexpr size_t span = limit - 2;
    size_t offset = 0;

    std::vector<std::string> display( const std::vector<std::string> &lines ) const {
        if( lines.size() <= limit ) {
            return lines;
        }
        const size_t end = std::min( offset + span, lines.size() );
        std::vector<std::string> shown( lines.begin() + offset, lines.begin() + end );
        if( offset ) {
            shown.emplace_back( fp3d_ui::text( "Previous page", "上一页" ) );
        }
        if( end < lines.size() ) {
            shown.emplace_back( fp3d_ui::text( "Next page", "下一页" ) );
        }
        return shown;
    }

    static constexpr int invalid = -1;
    static constexpr int moved = -2;
    int select( size_t total, int row ) {
        if( row < 0 || offset >= total ) {
            return invalid;
        }
        size_t index = static_cast<size_t>( row );
        if( total <= limit ) {
            return index < total ? row : invalid;
        }
        const size_t count = std::min( span, total - offset );
        if( index < count ) {
            return static_cast<int>( offset + index );
        }
        if( offset && index == count ) {
            offset -= span;
            return moved;
        }
        if( offset + count < total && index == count + ( offset ? 1 : 0 ) ) {
            offset += span;
            return moved;
        }
        return invalid;
    }
};
}

#endif // CATA_SRC_FP3D_DIALOGUE_PAGES_H
