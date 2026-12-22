#pragma once
#ifndef CATA_SRC_NPC_SPEECH_H
#define CATA_SRC_NPC_SPEECH_H

#include <chrono>
#include <string>
#include <vector>

#include "character_id.h"
#include "coordinates.h"

class Character;
class npc;
namespace sounds
{
enum class sound_t : int;
} // namespace sounds

namespace npc_speech
{
struct line {
    character_id speaker;
    tripoint_abs_ms origin;
    std::string text;
    std::chrono::steady_clock::time_point expires;

    tripoint_abs_ms position() const;
};

void emit( const npc &speaker, int volume, sounds::sound_t category, const std::string &text,
           const std::string &description, const char *variant = nullptr, bool ambient = false );
void show_heard( line speech );
void show_heard( const Character &listener, line speech );
std::string heard_by( const Character &listener, const npc &speaker );
void clear_heard();
bool expire();
const std::vector<line> &active();
} // namespace npc_speech

#if defined(TILES)
struct SDL_Rect;
void draw_npc_speech_bubble( const std::string &text, const point &anchor, const SDL_Rect &clip );
#if defined(ENABLE_FP3D)
struct player_caption {
    point head;
    std::string name;
    std::string speech;
};
void draw_player_captions( std::vector<player_caption> &labels, const SDL_Rect &clip, bool projected );
#endif
#endif

#endif // CATA_SRC_NPC_SPEECH_H
