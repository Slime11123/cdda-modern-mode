#pragma once
#include <algorithm>

namespace chargen_sidebar
{
struct layout {
    int width = 0;
    int first_row = 1;
    int row_height = 1;

    int row( int index ) const {
        return first_row + row_height * index;
    }
};

inline layout fit( int columns, int rows, int widest_label, int count )
{
    constexpr int minimum_content_width = 80;
    const int width = std::min( std::clamp( widest_label + 6, 12, 24 ),
                                columns - minimum_content_width );
    if( width < 10 || rows < count + 2 ) {
        return {};
    }
    return { width, 1, rows >= 2 + count * 3 ? 3 : 1 };
}
// Reserve 80 cells for existing character editors. Hide the inspector on
// short or narrow windows rather than shrinking controls past their minimums.
inline int inspector_width( int columns, int rows, int sidebar_width )
{
    const int available = columns - sidebar_width - 80;
    if( sidebar_width == 0 || rows < 28 || available < 28 ) {
        return 0;
    }
    return std::clamp( columns / 4, 28, std::min( 48, available ) );
}
} // namespace chargen_sidebar
