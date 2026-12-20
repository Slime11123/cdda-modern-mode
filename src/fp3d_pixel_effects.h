#pragma once
#ifndef CATA_SRC_FP3D_PIXEL_EFFECTS_H
#define CATA_SRC_FP3D_PIXEL_EFFECTS_H

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

#include "calendar.h"
#include "field.h"
#include "field_type.h"
#include "fp3d_weather.h"
#include "item.h"
#include "level_cache.h"
#include "lightmap.h"
#include "map.h"
#include "mapdata.h"
#include "options.h"
#include "sdl_wrappers.h"
#include "weather.h"
#include "weather_type.h"

namespace fp3d_pixel_effects
{
// Stable per world cell, independent of camera motion and the simulation RNG.
inline uint32_t mix( uint32_t n )
{
    n ^= n >> 16;
    n *= 0x7feb352dU;
    n ^= n >> 15;
    n *= 0x846ca68bU;
    return n ^ ( n >> 16 );
}

struct storm_clock {
    uint64_t next = 0;
    uint64_t start = 0;
    bool active = false;

    float update( uint64_t now, bool storm, bool strike ) {
        if( !storm ) {
            *this = {};
            return 0;
        }
        if( !next ) {
            next = now + 3500 + mix( now ) % 5000;
        }
        // Native strikes take priority. Also allow distant lightning in turn-based
        // play while the simulation clock is stationary. Never strobe.
        if( now >= next || ( strike && !active && ( !start || now - start >= 3500 ) ) ) {
            start = now;
            next = now + 7500 + mix( now ) % 11000;
        }
        active = strike;
        const uint64_t age = now - start;
        return !start || age >= 420 ? 0.f : age < 65 ? 1.f :
               ( 420 - age ) / 355.f * ( 420 - age ) / 355.f;
    }
};

// Draw before the sprite so the feet cover the center of the shadow.
inline void contact_shadow( SDL_Renderer *renderer, point pos, int w, int h )
{
    const float unit = std::max( 1, w / 32 );
    const float x = pos.x + w / 2;
    const float y = pos.y + h - 3 * unit;
    const SDL_FRect strips[] = {
        { x - 7 * unit, y - 2 * unit, 14 * unit, unit },
        { x - 10 * unit, y - unit, 20 * unit, 3 * unit },
        { x - 7 * unit, y + 2 * unit, 14 * unit, unit }
    };
    SDL_BlendMode mode = SDL_BLENDMODE_NONE;
    SDL_FColor old{};
    SDL_GetRenderDrawBlendMode( renderer, &mode );
    SDL_GetRenderDrawColorFloat( renderer, &old.r, &old.g, &old.b, &old.a );
    SDL_SetRenderDrawBlendMode( renderer, SDL_BLENDMODE_BLEND );
    SDL_SetRenderDrawColor( renderer, 5, 6, 19, 100 );
    SDL_RenderFillRects( renderer, strips, 3 );
    SDL_SetRenderDrawColorFloat( renderer, old.r, old.g, old.b, old.a );
    SDL_SetRenderDrawBlendMode( renderer, mode );
}

class frame
{
    public:
        frame( int w, int h, bool iso, int z, storm_clock &clock, bool title_demo ) :
            width( w ), height( h ), isometric( iso ), now( SDL_GetTicks() ) {
            lighting = title_demo || get_option<bool>( "FP3D_2D_LIGHTING" );
            const bool tint = z >= 0 && ( title_demo || get_option<bool>( "FP3D_2D_TIME_TINT" ) );
            const bool animate = z >= 0 && ( title_demo || get_option<bool>( "ANIMATIONS" ) );
            const bool weather_fx = animate && ( title_demo || get_option<bool>( "FP3D_2D_WEATHER" ) );
            const bool lightning = animate && ( title_demo || get_option<bool>( "FP3D_2D_LIGHTNING" ) );
            const auto &weather = get_weather();
            bool storm = false;
            if( ( weather_fx || lightning || lighting ) && z >= 0 && weather.weather_id.is_valid() ) {
                const weather_type &type = *weather.weather_id;
                sky = fp3d_weather::sample( type, weather.windspeed, weather.winddirection,
                                            weather.lightning_active, true );
                const std::string &id = type.id.str();
                storm = lightning && ( type.sound_category == weather_sound_category::thunder ||
                                        id == "afs_thunder" || id == "afs_lightning" );
                if( weather_fx && id != "null" ) {
                    select_weather( type );
                }
            }
            flash = clock.update( now, storm, sky.lightning );
            next_flash = clock.next;
            if( ( lighting || tint || sky_effect != weather_kind::none ) && z >= 0 ) {
                const auto [azimuth, altitude] = sun_azimuth_altitude( calendar::turn );
                const float degrees = units::to_degrees( altitude );
                const float east = -sin( azimuth );
                const float south = cos( azimuth );
                source_x = east > .4f ? 1 : east < -.4f ? -1 : 0;
                source_y = south > .4f ? 1 : south < -.4f ? -1 : 0;
                daylight = std::clamp( ( degrees + 5 ) / 14, 0.f, 1.f );
                shadow = ( .11f + .18f * daylight ) * ( 1.f - .55f * sky.clouds );
                reach = .18f + .35f * std::clamp( 1.f - degrees / 60, 0.f, 1.f );
                if( tint ) {
                    const float warm = std::clamp( 1.f - std::abs( degrees - 3 ) / 14, 0.f, 1.f );
                    amber = { 1.f, east > 0 ? .63f : .45f, east > 0 ? .42f : .21f, .145f * warm };
                    blue.a = .18f * std::clamp( ( 3 - degrees ) / 13, 0.f, 1.f );
                }
            }
        }

        bool enabled() const {
            return lighting || sky_effect != weather_kind::none || next_flash || amber.a > 0 || blue.a > 0;
        }

        bool lighting_enabled() const {
            return lighting;
        }

        // sm is CDDA's live emitter map. It includes carried and dropped items,
        // vehicles, creatures, terrain, furniture and fields. Only visible
        // emitters enter this pass. The second pass also clips receivers to LOS.
        void add_source( map &here, const level_cache &cache, const tripoint_bub_ms &p ) {
            const float lum = cache.sm[p.x()][p.y()];
            const float power = std::clamp( std::log2( 1.f + lum ) / 8.f, 0.f, 1.f );
            const float radius = .8f + 4.7f * power;
            const int limit = static_cast<int>( radius + .5f );
            const float strength = .16f + .24f * power;
            if( receivers.empty() ) {
                receivers.resize( MAPSIZE_X * MAPSIZE_Y );
            }
            const int index = sources.size();
            sources.push_back( { p.x(), p.y(), 1.f / ( radius * radius ), strength,
                                 source_color( here, p, lum ) } );
            const emitter &light = sources.back();
            for( int x = std::max( 0, p.x() - limit ); x <= std::min( MAPSIZE_X - 1, p.x() + limit ); ++x ) {
                for( int y = std::max( 0, p.y() - limit ); y <= std::min( MAPSIZE_Y - 1, p.y() + limit ); ++y ) {
                    receiver &cell = receivers[x * MAPSIZE_Y + y];
                    // Include partially lit edges and keep the strongest two
                    // lights. Overlapping sources share a single draw layer.
                    const float value = light.at( std::clamp( float( p.x() ), x - .5f, x + .5f ),
                                                  std::clamp( float( p.y() ), y - .5f, y + .5f ) );
                    if( value <= cell.second_weight || value < .01f ) {
                        continue;
                    }
                    if( !light_path( cache, p.x(), p.y(), x, y ) ) {
                        continue;
                    }
                    if( value > cell.weight ) {
                        cell = { index, value, cell.source, cell.weight };
                    } else {
                        cell.second = index;
                        cell.second_weight = value;
                    }
                }
            }
        }

        bool replaces_animation() const {
            return sky_effect == weather_kind::drops || sky_effect == weather_kind::portal ||
                   sky_effect == weather_kind::dust;
        }

        void add( const map &here, const level_cache &cache, const tripoint_bub_ms &p, point base ) {
            const int x = p.x();
            const int y = p.y();
            const bool outside = p.z() >= 0 && cache.outside_cache[x][y];
            const bool open = cache.transparent_cache_wo_fields[x][y];
            const int left = base.x;
            const int top = base.y + ( isometric ? height - width / 2 : 0 );
            const int h = isometric ? width / 2 : height;
            const auto wash = [&]( SDL_FColor color, float strength = 1.f ) {
                color.a *= strength;
                if( color.a < .003f ) {
                    return;
                }
                if( isometric ) {
                    quad( left + width / 2, top, left + width, top + h / 2,
                          left + width / 2, top + h, left, top + h / 2, color );
                } else {
                    rect( left, top, width, h, color );
                }
            };
            wash( amber, outside ? 1.f : .3f );
            wash( blue, outside ? 1.f : .3f );
            if( lighting ) {
                const float ambient = here.ambient_light_at( p );
                if( !outside || daylight < 1.f ) {
                    const float dim = std::clamp( 1.f - ambient / 5.f, 0.f, 1.f );
                    wash( { .035f, .045f, .14f, dim * .14f } );
                }
                if( outside && open ) {
                    wash( { 1.f, .87f, .57f, .045f * daylight * ( 1.f - sky.clouds ) } );
                } else if( !outside ) {
                    wash( { .05f, .06f, .15f, .09f * daylight } );
                }
                // Retain distant light and beams from the native light map.
                // This continuous base also runs underneath local pools.
                const float excess = ambient - std::max( LIGHT_AMBIENT_LOW, cache.natural_light_level_cache );
                wash( { 1.f, .88f, .63f, .04f * std::clamp( excess / 30.f, 0.f, 1.f ) } );
                const receiver cell = receivers.empty() ? receiver{} : receivers[x * MAPSIZE_Y + y];
                if( cell.source >= 0 ) {
                    const emitter &light = sources[cell.source];
                    const float scale = outside ? 1.f - .56f * daylight : 1.f;
                    if( isometric || width < 12 || sources.size() > 128 ) {
                        wash( light.color, light.at( x, y ) * scale );
                    } else {
                        pool( cell, left, top, x, y, scale );
                    }
                }
                // Only cast from visible opaque neighbors, never from map memory.
                const auto solid = [&]( int i, int j ) {
                    return i >= 0 && j >= 0 && i < MAPSIZE_X && j < MAPSIZE_Y &&
                           !cache.transparent_cache_wo_fields[i][j] &&
                           here.get_visibility( cache.visibility_cache[i][j],
                                                here.get_visibility_variables_cache() ) == visibility_type::CLEAR;
                };
                if( open && !isometric ) {
                    const int sx = outside ? source_x : -1;
                    const int sy = outside ? source_y : -1;
                    const float length = outside ? reach : .14f;
                    const SDL_FColor shade{ .035f, .045f, .12f, outside ? shadow : .15f };
                    const int dx = sx && solid( x + sx, y ) ? std::max( 1, int( width * length ) ) : 0;
                    const int dy = sy && solid( x, y + sy ) ? std::max( 1, int( h * length ) ) : 0;
                    if( dx ) {
                        rect( left + ( sx > 0 ? width - dx : 0 ), top, dx, h, shade );
                    }
                    if( dy ) {
                        rect( left + ( sx < 0 ? dx : 0 ), top + ( sy > 0 ? h - dy : 0 ), width - dx, dy, shade );
                    }
                    if( outside && sy >= 0 && solid( x, y - 1 ) ) {
                        rect( left, top, width, std::max( 1, h / 8 ), { .03f, .04f, .1f, .21f } );
                    }
                }
            }
            if( !outside ) {
                return;
            }
            exposed = true;
            if( sky_effect == weather_kind::none ) {
                wash( { .74f, .84f, 1.f, flash * .43f } );
                return;
            }
            const auto world = here.get_abs( p );
            const uint32_t seed = mix( uint32_t( world.x() ) * 73856093u ^
                                       uint32_t( world.y() ) * 19349663u );
            wash( air, band( world.x(), world.y() ) );
            wash( { .74f, .84f, 1.f, flash * .43f } );
            if( sky_effect == weather_kind::drops && open ) {
                // Extend the fall through the row overhead only if it is also
                // visible and exposed. Keep the impact anchored to this tile.
                const bool above = !isometric && y > 0 && cache.outside_cache[x][y - 1] &&
                                   cache.transparent_cache_wo_fields[x][y - 1] &&
                                   here.get_visibility( cache.visibility_cache[x][y - 1],
                                           here.get_visibility_variables_cache() ) == visibility_type::CLEAR;
                drop( left, top, h, seed, above );
            } else if( open && sky_effect != weather_kind::cloud ) {
                fleck( left, top, h, seed );
            }
        }

        uint64_t draw( SDL_Renderer *renderer ) const {
            if( !indices.empty() ) {
                SDL_BlendMode old = SDL_BLENDMODE_NONE;
                SDL_GetRenderDrawBlendMode( renderer, &old );
                SDL_SetRenderDrawBlendMode( renderer, SDL_BLENDMODE_BLEND );
                SDL_RenderGeometry( renderer, nullptr, vertices.data(), vertices.size(),
                                    indices.data(), indices.size() );
                SDL_SetRenderDrawBlendMode( renderer, old );
            }
            if( !exposed ) {
                return 0;
            }
            if( flash > 0 || replaces_animation() ) {
                return now + 40;
            }
            return sky_effect == weather_kind::none ? next_flash : now + 175;
        }

    private:
        struct emitter {
            int x, y;
            float inverse_radius_squared, strength;
            SDL_FColor color;

            float at( float tx, float ty ) const {
                const float dx = tx - x;
                const float dy = ty - y;
                const float falloff = std::max( 0.f, 1.f - ( dx * dx + dy * dy ) * inverse_radius_squared );
                return strength * falloff * falloff;
            }
        };
        struct receiver {
            int source = -1;
            float weight = 0.f;
            int second = -1;
            float second_weight = 0.f;
        };
        std::vector<emitter> sources;
        std::vector<receiver> receivers;

        // Use identity only to choose a palette, never to turn a light on.
        static SDL_FColor source_color( map &here, const tripoint_bub_ms &p, float lum ) {
            std::string id;
            for( const auto &entry : here.field_at( p ) ) {
                if( entry.second.get_intensity_level().light_emitted >= lum ) {
                    id = entry.first.id().str();
                    break;
                }
            }
            if( id.empty() && here.ter( p )->light_emitted >= lum ) {
                id = here.ter( p ).id().str();
            }
            if( id.empty() && here.furn( p )->light_emitted >= lum ) {
                id = here.furn( p ).id().str();
            }
            if( id.empty() && here.has_items( p ) ) {
                for( const item &it : here.i_at( p ) ) {
                    if( it.getlight_emit() >= lum ) {
                        id = it.typeId().str();
                        break;
                    }
                }
            }
            const auto has = [&]( const char *key ) {
                return id.find( key ) != std::string::npos;
            };
            if( has( "biolum" ) || has( "firefly" ) || has( "alien" ) || has( "glowingbulb" ) ) {
                return { .25f, 1.f, .73f, 1.f };
            }
            if( has( "fire" ) || has( "flame" ) || has( "incendiary" ) || has( "lava" ) ||
                has( "torch" ) || has( "candle" ) ) {
                return { 1.f, .42f, .085f, 1.f };
            }
            if( has( "electricity" ) || has( "plasma" ) || has( "glowstick" ) || has( "console" ) ) {
                return { .27f, .72f, 1.f, 1.f };
            }
            if( has( "tindalos" ) || has( "portal" ) ) {
                return { .73f, .43f, 1.f, 1.f };
            }
            return { 1.f, .83f, .52f, 1.f };
        }

        // A sunlit tile on the other side of a wall can be bright in lm.
        // Test the short segment to this particular source before coloring it.
        static bool light_path( const level_cache &cache, int x, int y, int tx, int ty ) {
            const int dx = std::abs( tx - x );
            const int dy = std::abs( ty - y );
            const int sx = tx > x ? 1 : -1;
            const int sy = ty > y ? 1 : -1;
            const auto blocked = [&]( int i, int j ) {
                return cache.transparency_cache[i][j] <= LIGHT_TRANSPARENCY_SOLID;
            };
            int error = dy - dx;
            while( x != tx || y != ty ) {
                if( error == 0 && blocked( x + sx, y ) && blocked( x, y + sy ) ) {
                    return false;
                }
                const bool step_x = error <= 0;
                const bool step_y = error >= 0;
                if( step_x ) {
                    x += sx;
                    error += 2 * dy;
                }
                if( step_y ) {
                    y += sy;
                    error -= 2 * dx;
                }
                if( ( x != tx || y != ty ) && blocked( x, y ) ) {
                    return false;
                }
            }
            return true;
        }

        // Quantized, integer-aligned bands. Merge equal runs within each row.
        void pool( const receiver &cell, int left, int top, int x, int y, float scale ) {
            constexpr int grid = 6;
            const emitter &light = sources[cell.source];
            const emitter *other = cell.second < 0 ? nullptr : &sources[cell.second];
            for( int j = 0; j < grid; ++j ) {
                const float ty = y - .5f + ( j + .5f ) / grid;
                const int y0 = top + j * height / grid;
                int begin = 0;
                int a = 0;
                int b = 0;
                for( int i = 0; i <= grid; ++i ) {
                    const float tx = x - .5f + ( i + .5f ) / grid;
                    const int next_a = i == grid ? 0 : std::lround( light.at( tx, ty ) * scale * 32 );
                    const int next_b = i == grid || !other ? 0 : std::lround( other->at( tx, ty ) * scale * 32 );
                    if( next_a != a || next_b != b ) {
                        if( a + b > 0 ) {
                            SDL_FColor color = light.color;
                            if( b > 0 ) {
                                const float mix = float( b ) / ( a + b );
                                color.r += mix * ( other->color.r - color.r );
                                color.g += mix * ( other->color.g - color.g );
                                color.b += mix * ( other->color.b - color.b );
                            }
                            color.a = std::min( 13, a + b ) / 32.f;
                            rect( left + begin, y0, i * width / grid - begin,
                                  top + ( j + 1 ) * height / grid - y0, color );
                        }
                        begin = i * width / grid;
                        a = next_a;
                        b = next_b;
                    }
                }
            }
        }

        enum class weather_kind { none, fair, cloud, mist, drops, portal, dust };
        weather_kind sky_effect = weather_kind::none;
        SDL_FColor air{};
        int width, height;
        bool isometric;
        uint64_t now, next_flash = 0;
        bool lighting = false, snow = false, exposed = false;
        int source_x = 0, source_y = 0;
        float daylight = 0, shadow = 0, reach = 0, flash = 0;
        SDL_FColor amber{}, blue{ .13f, .22f, .53f, 0 };
        fp3d_weather::state sky;
        std::vector<SDL_Vertex> vertices;
        std::vector<int> indices;

        void select_weather( const weather_type &type ) {
            const std::string &id = type.id.str();
            if( sky.particles == fp3d_weather::precipitation::anomaly ) {
                sky_effect = weather_kind::portal;
                sky.intensity = std::clamp( sky.clouds * 2, .3f, 1.f );
                air = { .41f, .085f, .55f, .26f * sky.intensity };
            } else if( id == "dust_storm" || id == "early_dust_storm" ) {
                sky_effect = weather_kind::dust;
                sky.intensity = id == "dust_storm" ? 1.f : .42f;
                air = { .83f, .54f, .24f, .3f * sky.intensity };
            } else if( type.precip != precip_class::none ) {
                sky_effect = weather_kind::drops;
                // Some mods mark frozen precipitation as rain for gameplay.
                snow = type.tiles_animation == "weather_snowflake" ||
                       sky.particles == fp3d_weather::precipitation::snow;
                air = snow ? SDL_FColor{ .71f, .82f, .94f, sky.intensity * .135f } :
                      SDL_FColor{ .055f, .13f, .25f, sky.intensity * .14f };
            } else if( type.sight_penalty > 1.f ) {
                sky_effect = weather_kind::mist;
                sky.intensity = std::clamp( type.sight_penalty - 1.f, .25f, 1.f );
                air = { .73f, .81f, .83f, .4f * sky.intensity };
            } else if( sky.clouds > .4f || type.sound_category == weather_sound_category::cloudy ) {
                sky_effect = weather_kind::cloud;
                air = { .07f, .12f, .21f, id == "blotted_sun" ? .44f : .17f };
            } else {
                sky_effect = weather_kind::fair;
                const bool moon = id == "moonlit_scenario_weather" || is_night( calendar::turn );
                air = moon ? SDL_FColor{ .51f, .65f, .93f, .065f } :
                      type.sound_category == weather_sound_category::sunny ?
                      SDL_FColor{ 1.f, .84f, .47f, .07f } : SDL_FColor{ .69f, .85f, 1.f, .033f };
            }
        }

        // Broad, stepped bands drift in world coordinates, independent of the camera.
        float band( int x, int y ) const {
            if( sky_effect == weather_kind::drops ) {
                return 1.f;
            }
            const float phase = ( now / 175 % 360 ) * .017453293f * ( sky.wind_x < 0 ? -1 : 1 );
            const float wave = std::sin( ( x % 4096 ) * .31f + phase * 3 +
                                         std::sin( ( y % 4096 ) * .56f + phase ) * 1.6f );
            return .9f + std::round( wave * 3 ) * .1f;
        }

        void fleck( int left, int top, int h, uint32_t seed ) {
            const bool dust = sky_effect == weather_kind::dust;
            const bool portal = sky_effect == weather_kind::portal;
            const int duration = dust ? 390 : portal ? 1100 : 3200;
            const uint64_t time = now + seed % duration;
            const uint32_t id = mix( seed + time / duration );
            const float density = sky_effect == weather_kind::fair ? .045f : sky.intensity * .36f;
            if( ( id & 255 ) >= density * 256 ) {
                return;
            }
            const int u = std::max( 1, width / 32 );
            const float t = float( time % duration ) / duration;
            const float fade = 1.f - std::abs( 2 * t - 1 );
            const float dx = ( sky.wind_x < 0 ? -1 : 1 ) * ( t - .5f );
            const int x = left + width / 2 + int( width * ( portal ? ( int( id >> 24 ) - 128 ) / 420.f :
                          dx * ( isometric ? .35f : .62f ) ) );
            const int y = top + h / 2 + int( h * ( portal ? ( .5f - t ) * .72f :
                          ( int( ( id >> 16 ) & 255 ) - 128 ) / ( isometric ? 950.f : 420.f ) ) );
            if( portal ) {
                rect( x - u, y - u, 3 * u, 3 * u, { .76f, .19f, .97f, fade * .62f } );
                rect( x, y, u, u, { .88f, 1.f, 1.f, fade } );
                rect( x + 2 * u, y + 3 * u, u, u, { .23f, .97f, .94f, fade } );
            } else if( dust ) {
                rect( x - 3 * u, y, 6 * u, u, { 1.f, .76f, .36f, fade * .7f } );
            } else if( sky_effect == weather_kind::mist ) {
                rect( x - 5 * u, y, 10 * u, u, { .88f, .94f, 1.f, fade * .24f } );
                rect( x - 2 * u, y - u, 5 * u, u, { .88f, .94f, 1.f, fade * .17f } );
            } else {
                rect( x, y, u, u, { 1.f, .97f, .81f, fade * .55f } );
            }
        }

        void quad( int ax, int ay, int bx, int by, int cx, int cy, int dx, int dy, SDL_FColor c ) {
            const int i = vertices.size();
            vertices.push_back( { { float( ax ), float( ay ) }, c, {} } );
            vertices.push_back( { { float( bx ), float( by ) }, c, {} } );
            vertices.push_back( { { float( cx ), float( cy ) }, c, {} } );
            vertices.push_back( { { float( dx ), float( dy ) }, c, {} } );
            indices.insert( indices.end(), { i, i + 1, i + 2, i, i + 2, i + 3 } );
        }

        void rect( int x, int y, int w, int h, SDL_FColor c ) {
            quad( x, y, x + w, y, x + w, y + h, x, y + h, c );
        }

        void drop( int left, int top, int h, uint32_t seed, bool above ) {
            const int pixel = std::max( 1, ( width + 16 ) / 32 );
            const int period = ( snow ? 1800 : 560 ) + seed % ( snow ? 700 : 360 );
            const uint64_t t = now + seed % period;
            const uint32_t id = mix( seed + t / period );
            if( ( id & 255 ) >= 225 * sky.intensity ) {
                return;
            }
            const int age = t % period;
            const int flight = snow ? 1350 : 220 + ( id >> 8 ) % 65;
            if( age >= flight + ( snow ? 0 : 165 ) ) {
                return;
            }
            const int x = left + width / 2 + ( int( ( id >> 16 ) & 255 ) - 128 ) * width /
                          ( isometric ? 640 : 380 );
            const int y = top + h * ( isometric ? 60 : 15 + ( id >> 24 ) % 80 ) / 100;
            const int origin = above ? std::max( top - h, y - h * 5 / 4 ) : top;
            const SDL_FColor bright{ .79f, .92f, 1.f, .76f };
            const SDL_FColor faint{ .53f, .76f, .94f, .43f };
            if( age < flight ) {
                const float remaining = 1.f - float( age ) / flight;
                const int py = y - int( ( y - origin ) * remaining );
                const int drift = std::clamp( int( sky.wind_x * 3 ), -3, 3 );
                const int px = x - int( drift * remaining ) * pixel;
                if( snow ) {
                    const int sway = int( 2 * std::sin( age * .005f + seed % 30 ) ) * pixel;
                    rect( px + sway, py, pixel, pixel, bright );
                    if( id & 256 ) {
                        rect( px + sway - pixel, py + pixel, pixel * 3, pixel, faint );
                    }
                } else {
                    const int len = std::min( py - ( above ? top - h : top ),
                                              std::max( pixel, h * ( 8 + int( id % 6 ) ) / 32 ) );
                    const int slant = drift < 0 ? pixel : drift > 0 ? -pixel : 0;
                    rect( px + slant, py - len, pixel, len / 2, faint );
                    rect( px, py - len + len / 2, pixel, len - len / 2 + pixel, bright );
                }
            } else {
                const int step = ( age - flight ) / 55;
                const int spread = ( 2 + step ) * pixel;
                const int rise = ( step == 1 ? 3 : step == 0 ? 1 : 0 ) * pixel;
                for( int sign : { -1, 1 } ) {
                    rect( x + sign * spread, y - rise, pixel, pixel, step == 2 ? faint : bright );
                    if( step == 1 ) {
                        rect( x + sign * ( spread - pixel ), y - pixel, pixel, pixel, faint );
                    }
                }
                if( step < 2 ) {
                    rect( x - pixel, y, 3 * pixel, pixel, faint );
                }
            }
        }
};

} // namespace fp3d_pixel_effects
#endif
