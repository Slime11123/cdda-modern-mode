#pragma once
#ifndef CATA_SRC_FP3D_TEXT_INPUT_H
#define CATA_SRC_FP3D_TEXT_INPUT_H

#if defined(_WIN32) && defined(TILES) && defined(ENABLE_FP3D)
#include <SDL3/SDL.h>

namespace fp3d_compositor
{
bool native_editor_active();
}

namespace fp3d_text_input
{

enum class route { physical, shortcut, text };

inline route select_route( bool editor, bool capture, bool character_mode, bool chinese_layout )
{
    if( editor ) {
        return route::text;
    }
    if( capture || !character_mode ) {
        return route::physical;
    }
    return chinese_layout ? route::shortcut : route::text;
}

// SDL does not send TEXT_INPUT with the IME stopped. Preserve symbol bindings,
// including Shift/Caps Lock and the numeric keypad, without composing pinyin.
inline int shortcut_char( const SDL_KeyboardEvent &key )
{
    if( key.mod & ( SDL_KMOD_CTRL | SDL_KMOD_GUI ) ) {
        return 0;
    }
    if( key.key >= SDLK_KP_1 && key.key <= SDLK_KP_0 ) {
        return key.mod & SDL_KMOD_NUM ? '0' + ( key.key - SDLK_KP_1 + 1 ) % 10 : 0;
    }
    switch( key.key ) {
        case SDLK_KP_PERIOD:
            return key.mod & SDL_KMOD_NUM ? '.' : 0;
        case SDLK_KP_PLUS:
            return '+';
        case SDLK_KP_MINUS:
            return '-';
        case SDLK_KP_MULTIPLY:
            return '*';
        case SDLK_KP_DIVIDE:
            return '/';
        default:
            break;
    }
    const SDL_Keycode symbol = SDL_GetKeyFromScancode( key.scancode, key.mod, false );
    return symbol >= ' ' && symbol <= '~' ? static_cast<int>( symbol ) : 0;
}
} // namespace fp3d_text_input
#endif
#endif
