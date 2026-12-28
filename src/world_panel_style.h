#pragma once

#include <vector>

namespace catacurses
{
class window;
}

namespace world_panel_style
{
struct rgb {
    unsigned char r;
    unsigned char g;
    unsigned char b;
};

inline constexpr rgb surface{ 29, 31, 34 };
inline constexpr rgb inset{ 20, 22, 24 };
inline constexpr rgb divider{ 77, 74, 68 };
inline constexpr rgb selected{ 42, 44, 47 };
inline constexpr rgb selected_row{ 53, 55, 58 };
inline constexpr rgb accent{ 224, 177, 95 };
inline constexpr rgb primary{ 105, 76, 42 };
inline constexpr rgb primary_hover{ 134, 96, 50 };

struct button {
    int x;
    int y;
    int width;
    bool important = false;
    bool focused = false;
    bool row = false;
    // Roomy title settings leave a blank text line between controls.
    bool padded = false;
};
#if defined(TILES)
void refresh_native( const catacurses::window &w, const std::vector<button> &chrome = {} );
#endif
} // namespace world_panel_style
