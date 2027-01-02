#pragma once
#ifndef CATA_SRC_FP3D_PEER_PIXELS_H
#define CATA_SRC_FP3D_PEER_PIXELS_H

#include "fp3d_peer_view.h"
#include "fp3d_pixel_effects.h"
#include "fp3d_vegetation.h"
#include "imgui/imgui.h"

namespace fp3d_multiplayer
{
bool draw_peer_outfit( ImDrawList &list, const peer_pose &pose, ImVec2 top, float size,
                       lit_level light, bool night_vision, ImVec2 cursor, const fp3d_sprite_walk::pose &step );

inline fp3d_vegetation::pose peer_foliage( const fp3d_vegetation::wind &wind, const peer_tile &cell,
        point_abs_ms world, bool furniture )
{
    if( !wind.active() || cell.remembered ||
        ( cell.pixel_light < 0 ? cell.covered : !( cell.pixel_light & 1 ) ) ) {
        return {};
    }
    if( furniture ) {
        const furn_str_id id( cell.second );
        return id.is_valid() ? wind.sample( id.obj(), cell.second, world ) : fp3d_vegetation::pose{};
    }
    const ter_str_id id( cell.first );
    return id.is_valid() ? wind.sample( id.obj(), cell.first, world ) : fp3d_vegetation::pose{};
}

// The guest has no local simulation map. Only cells drawn from the currently
// visible snapshot can receive effects, cast shadows or transmit light.
class peer_pixels
{
    public:
        peer_pixels( const peer_environment &env, int z, int size, fp3d_pixel_effects::storm_clock &clock ) :
            effects( size, size, false, z, clock, false,
                     { weather_type_id( env.weather ), env.wind_speed, env.wind_direction,
                       env.lightning, time_point::from_turn( env.turn ) } ), above_ground( z >= 0 ) {}

        void add( const peer_tile &cell, point_abs_ms pos, point screen ) {
            if( !effects.enabled() || cell.remembered ) {
                return;
            }
            int sample = cell.pixel_light;
            if( sample < 0 ) {
                const bool dim = cell.light == lit_level::DARK || cell.light == lit_level::LOW;
                sample = ( cell.covered ? 0 : 1 ) | 2 | ( dim ? 0 : 30 << 3 );
            }
            if( !above_ground ) {
                sample &= ~1;
            }
            origin.x = std::min( origin.x, pos.x() );
            origin.y = std::min( origin.y, pos.y() );
            cells.push_back( { pos, screen, sample } );
        }

        void draw( ImDrawList &list ) {
            if( cells.empty() ) {
                return;
            }
            std::vector<int> grid( MAPSIZE_X * MAPSIZE_Y, -1 );
            const auto at = [&]( int x, int y ) {
                return x >= 0 && y >= 0 && x < MAPSIZE_X && y < MAPSIZE_Y ?
                       grid[x * MAPSIZE_Y + y] : -1;
            };
            for( const auto &cell : cells ) {
                const point p = cell.world.raw() - origin;
                if( p.x < MAPSIZE_X && p.y < MAPSIZE_Y ) {
                    grid[p.x * MAPSIZE_Y + p.y] = cell.sample;
                }
            }
            if( effects.lighting_enabled() ) {
                for( const auto &cell : cells ) {
                    const int power = ( cell.sample >> 13 ) & 63;
                    if( power ) {
                        const point p = cell.world.raw() - origin;
                        if( at( p.x, p.y ) >= 0 ) {
                            effects.add_emitter( p, std::exp2( power / 8.f ) - 1.f,
                                                 effects.palette( cell.sample >> 19 ), [&]( int x, int y ) {
                                return ( at( x, y ) & 4 ) != 0;
                            } );
                        }
                    }
                }
            }
            for( const auto &cell : cells ) {
                const point p = cell.world.raw() - origin;
                if( at( p.x, p.y ) < 0 ) {
                    continue;
                }
                const int above = at( p.x, p.y - 1 );
                const int sample = cell.sample;
                effects.add_cell( p, cell.world, cell.screen, sample & 1, sample & 2,
                                  above >= 0 && ( above & 3 ) == 3, ( ( sample >> 3 ) & 31 ) / 6.f,
                                  ( sample >> 8 ) & 31, [&]( int x, int y ) {
                    const int neighbor = at( x, y );
                    return neighbor >= 0 && !( neighbor & 2 );
                }, [&]( int x, int y ) {
                    const int n = at( x, y );
                    if( n < 0 || !( n & 2 ) || ( n & 1 ) != ( sample & 1 ) ) {
                        return std::make_pair( -1.f, 0.f );
                    }
                    return std::make_pair( ( ( n >> 3 ) & 31 ) / 6.f, float( ( n >> 8 ) & 31 ) );
                } );
            }
            effects.visit_quads( [&]( const SDL_Vertex *v ) {
                const auto color = [&]( int i ) {
                    const auto &c = v[i].color;
                    return ImGui::ColorConvertFloat4ToU32( { c.r, c.g, c.b, c.a } );
                };
                const auto pos = [&]( int i ) { return ImVec2( v[i].position.x, v[i].position.y ); };
                list.AddRectFilledMultiColor( pos( 0 ), pos( 2 ), color( 0 ), color( 1 ), color( 2 ), color( 3 ) );
            } );
        }

    private:
        struct sample_cell {
            point_abs_ms world;
            point screen;
            int sample;
        };
        fp3d_pixel_effects::frame effects;
        bool above_ground;
        point origin = point::max;
        std::vector<sample_cell> cells;
};
} // namespace fp3d_multiplayer
#endif // CATA_SRC_FP3D_PEER_PIXELS_H
