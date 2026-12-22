#pragma once
#ifndef CATA_SRC_WEAPON_MODE_WHEEL_LAYOUT_H
#define CATA_SRC_WEAPON_MODE_WHEEL_LAYOUT_H

#include <algorithm>
#include <cmath>
#include <SDL3/SDL_rect.h>

namespace weapon_mode
{

// Slot zero is always the normal attack. Network requests use the original
// technique ID, never a page number or a local slot.
struct wheel_pages {
    static constexpr int capacity = 3;
    static constexpr int center_button = -2;
    static constexpr float tau = 6.28318530718f;
    int total = 0;
    int page = 0;

    int count() const {
        return std::max( 1, ( total + capacity - 2 ) / capacity );
    }
    void open( int selected ) {
        page = selected > 0 && selected < total ? ( selected - 1 ) / capacity : 0;
    }
    void turn( int delta ) {
        page = ( page + delta + count() ) % count();
    }
    int slots() const {
        return std::clamp( total - page * capacity, 0, capacity + 1 );
    }
    int index( int slot ) const {
        if( slot < 0 || slot >= slots() ) {
            return -1;
        }
        return slot == 0 ? 0 : page * capacity + slot;
    }
    int hit( float x, float y, int radius ) const {
        if( radius <= 0 || slots() < 2 ) {
            return -1;
        }
        const float distance = std::hypot( x, y );
        if( distance < radius * .29f ) {
            return count() > 1 ? center_button : -1;
        }
        if( distance > radius * 1.12f ) {
            return -1;
        }
        const int n = slots();
        return index( ( static_cast<int>( std::round( std::atan2( x, -y ) * n / tau ) ) + n ) % n );
    }
    int preview( int selected ) const {
        return selected > page * capacity && selected < page * capacity + slots() ?
               selected : page == 0 && selected == 0 ? 0 : index( 1 );
    }
};

inline bool held_borders_hotbar( const SDL_Rect &held, const SDL_Rect &hotbar, int gap )
{
    return held.w > 0 && held.x < hotbar.x && held.x + held.w + gap >= hotbar.x &&
           held.y < hotbar.y + hotbar.h && held.y + held.h > hotbar.y;
}

inline int mode_strip_side_width( const SDL_Rect &view, const SDL_Rect &hotbar, int gap )
{
    return hotbar.h > 0 ? std::max( 0, hotbar.x - view.x - 2 * gap ) : 0;
}

inline SDL_Rect mode_strip_rect( const SDL_Rect &view, const SDL_Rect &hotbar,
                                 int width, int height, int min_side, int gap )
{
    if( view.w <= 2 * gap || view.h < height ) {
        return {};
    }
    width = std::min( width, view.w - 2 * gap );
    const int last_y = view.y + view.h - height;
    if( hotbar.h <= 0 ) {
        // Classic layout has no floating quickbar.
        return { view.x + gap, std::max( view.y, last_y - gap ), width, height };
    }
    const int side = mode_strip_side_width( view, hotbar, gap );
    if( side >= min_side ) {
        width = std::min( width, side );
        return { hotbar.x - gap - width,
                 std::clamp( hotbar.y + ( hotbar.h - height ) / 2, view.y, last_y ),
                 width, height };
    }
    // A narrow screen or a dragged-to-edge quickbar cannot fit a label on its left.
    // Keep it against the left edge of the quickbar, outside its slot hitboxes.
    const int above = hotbar.y - height - gap;
    const int below = hotbar.y + hotbar.h + gap;
    if( above < view.y && below > last_y ) {
        return {};
    }
    return { std::clamp( hotbar.x, view.x + gap, view.x + view.w - width - gap ),
             above >= view.y ? std::min( last_y, above ) : below, width, height };
}

} // namespace weapon_mode
#endif // CATA_SRC_WEAPON_MODE_WHEEL_LAYOUT_H
