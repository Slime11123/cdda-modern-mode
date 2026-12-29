#pragma once
#ifndef CATA_SRC_FP3D_SPELL_FX_H
#define CATA_SRC_FP3D_SPELL_FX_H

#include <chrono>
#include <cstdint>
#include <deque>
#include <functional>
#include <optional>
#include <vector>
#include <SDL3/SDL.h>

#include "coordinates.h"

class Character;
class Creature;
class spell;
struct ImDrawList;
namespace fp3d_camera { struct pose; }
namespace fp3d_spell_fx
{
enum class element : int { arcane, fire, ice, electric, acid, healing, nature, shadow, holy, blood, earth, wind, water, count };
enum class form : int { bolt, blast, beam, cone, aura, summon, burst, detonation, departure, count };
using clock = std::chrono::steady_clock;
constexpr size_t limit = 12;
constexpr int max_span = 128;
constexpr int max_radius = 8;
struct effect {
    tripoint_abs_ms from;
    tripoint_abs_ms to;
    element color;
    form shape;
    int radius;
    std::uint64_t serial = 0;
    clock::time_point created = {};
};
using queue = std::deque<effect>;
using sight = std::function<bool( const tripoint_abs_ms & )>;
using projection = std::function<std::optional<SDL_FPoint>( const tripoint_abs_ms &, float )>;
inline queue local;
// Nested effects of a committed cast share its single nonblocking visual.
inline thread_local const Creature *presenting = nullptr;
bool enabled();
bool enabled( form shape );
void detonate( const tripoint_abs_ms &where, element color );
void departure( const tripoint_abs_ms &where, element color );
effect describe( const spell &sp, const Character &caster, const tripoint_abs_ms &target );
void cast( const spell &sp, const Character &caster, const tripoint_bub_ms &target );
void reset();
std::optional<effect> witnessed( effect fx, const sight &visible );
void append( queue &events, const effect &fx );
void paint( std::vector<SDL_Vertex> &mesh, const effect &fx, float age_ms, SDL_FPoint start,
            SDL_FPoint end, float unit );
void draw( queue &events, SDL_Renderer *renderer, ImDrawList *list, const SDL_Rect &clip,
           int z, const projection &project, const sight &visible, float tile_size = 0 );
void draw_world( queue &events, SDL_Renderer *renderer, const SDL_Rect &clip,
                 const tripoint_abs_ms &origin, const fp3d_camera::pose &camera, float aspect,
                 const sight &visible );
} // namespace fp3d_spell_fx
#endif
