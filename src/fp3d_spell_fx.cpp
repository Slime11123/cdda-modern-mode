#if defined(TILES) && defined(ENABLE_FP3D)
#include "fp3d_spell_fx.h"
#include "fp3d_camera.h"
#include "fp3d_blast_pixels.h"
#include "fp3d_creature_attack.h"

#include <algorithm>
#include <cmath>
#include <string>

#include "character.h"
#include "current_map.h"
#include "damage.h"
#include "field_type.h"
#include "imgui/imgui.h"
#include "magic.h"
#include "magic_spell_effect_helpers.h"
#include "map.h"
#include "options.h"
#include "scoped_rng.h"

namespace fp3d_spell_fx
{

bool enabled()
{
    return get_option<bool>( "FP3D_SPELL_EFFECTS" );
}

bool enabled( form shape )
{
    if( shape == form::detonation || shape == form::departure ) {
        return get_option<bool>( "FP3D_CREATURE_ATTACK_ANIMATION" ) &&
               fp3d_creature_attack::supports( get_option<std::string>( "TILES" ) );
    }
    return enabled();
}

static element affinity( const spell &sp, const Character &caster )
{
    const auto damage = sp.id()->dmg_type.str();
    const auto id = sp.id().str();
    const auto school = sp.spell_class().str();
    const auto &field = sp.id()->field;
    const std::string ground = field ? field->id().str() : "";
    const auto has = [&]( const char *word ) {
        return id.find( word ) != std::string::npos;
    };
    // Random damage can be negative when previewing an unlearned spell.
    if( damage == "acid" || damage == "poison" ) {
        return element::acid;
    }
    // Prefer the effect over a school: Kelvinists cast both heat and cold.
    if( ( sp.effect() == "attack" && sp.damage( caster ) < 0 ) ||
        has( "healing" ) || has( "regenerat" ) || has( "health_recovery" ) ) {
        return element::healing;
    }
    if( damage == "heat" ) {
        return element::fire;
    }
    if( damage == "cold" ) {
        return element::ice;
    }
    if( damage == "electric" ) {
        return element::electric;
    }
    if( damage == "light" ) {
        return element::holy;
    }
    if( damage == "necrotic" ) {
        return element::shadow;
    }
    if( damage == "nether" || damage == "psionic" || damage == "gravity" ) {
        return element::arcane;
    }
    if( ground == "fd_electricity" || has( "lightning" ) || has( "electric" ) ) {
        return element::electric;
    }
    if( ground == "fd_fire" || has( "flame" ) || has( "fire" ) || has( "burning" ) ) {
        return element::fire;
    }
    if( ground == "fd_cold_air2" || has( "frost" ) || id.rfind( "ice_", 0 ) == 0 || has( "cold" ) ||
        school == "GLACIER_MAGE" || school == "ICE_ELEMENTAL" ) {
        return element::ice;
    }
    if( ground == "fd_acid" || ground == "fd_toxic_gas" || has( "acid" ) || has( "poison" ) ) {
        return element::acid;
    }
    if( ground == "fd_blood" || has( "blood" ) || school == "BLOOD_MAGE" ) {
        return element::blood;
    }
    if( has( "water" ) || has( "rain_" ) || ground == "fd_fog" ) {
        return element::water;
    }
    if( damage == "sonic" || has( "wind" ) || school == "STORMSHAPER" ) {
        return element::wind;
    }
    if( has( "light_" ) || has( "holy" ) || school == "CRUSADER" ) {
        return element::holy;
    }
    if( ground == "fd_darkness" || has( "shadow" ) || school == "ANIMIST" ) {
        return element::shadow;
    }
    if( damage == "biological" || school == "DRUID" || school == "BIOMANCER" ||
        school == "GAIAS_CHOSEN" ) {
        return element::nature;
    }
    if( school == "EARTHSHAPER" || school == "EARTH_ELEMENTAL" || has( "stone" ) ||
        has( "rock_" ) ) {
        return element::earth;
    }
    return element::arcane;
}

effect describe( const spell &sp, const Character &caster, const tripoint_abs_ms &target )
{
    const scoped_rng_restore preserve;
    const int radius = std::clamp( sp.aoe( caster ), 0, max_radius );
    const form shape = sp.effect() == "summon" || sp.effect() == "summon_vehicle" ? form::summon :
                       target == caster.pos_abs() ? form::aura :
                       sp.shape() == spell_shape::cone ? form::cone :
                       sp.shape() == spell_shape::line ? form::beam :
                       radius > 0 ? form::blast : form::bolt;
    auto impact = target;
    // The native contact point can be short of the cursor at a window.
    // A guaranteed hit such as Magic Missile deliberately skips this check.
    if( shape == form::bolt && sp.shape() == spell_shape::blast && sp.effect() == "attack" &&
        !sp.has_flag( spell_flag::NO_PROJECTILE ) && !sp.has_flag( spell_flag::RANDOM_AOE ) ) {
        const map &here = get_map();
        const auto area = calculate_spell_effect_area( sp, here.get_bub( target ), caster );
        if( area.size() == 1 ) {
            impact = here.get_abs( *area.begin() );
        }
    }
    return { caster.pos_abs(), impact, affinity( sp, caster ), shape, radius, 0, clock::now() };
}

std::optional<effect> witnessed( effect fx, const sight &visible )
{
    if( !visible( fx.to ) ) {
        return std::nullopt;
    }
    if( fx.from != fx.to ) {
        const auto full_path = [&]() {
            if( fx.from.z() != fx.to.z() || square_dist( fx.from, fx.to ) > max_span || !visible( fx.from ) ) {
                return false;
            }
            const auto path = line_to( fx.from, fx.to );
            return std::all_of( path.begin(), path.end(), visible );
        };
        if( !full_path() ) {
            fx.from = fx.to;
            fx.shape = form::burst;
        }
    }
    return fx;
}

void append( queue &events, const effect &fx )
{
    if( events.size() >= limit ) {
        events.pop_front();
    }
    events.push_back( fx );
}

namespace
{
// Outer hue and luminous edge. The center of a traveling spark is always white.
struct palette {
    unsigned hue;
    unsigned light;
};
constexpr palette colors[] = {
    { 0x9037ff, 0xf0aaff }, { 0xff420e, 0xffd342 }, { 0x1abaff, 0xb5ffff },
    { 0x457aff, 0xfff886 }, { 0x73ce0e, 0xebff58 }, { 0x13e981, 0xaaffd0 },
    { 0x299945, 0xd5fa63 }, { 0x522083, 0xe46aff }, { 0xffad24, 0xfff6ac },
    { 0xc51139, 0xff7887 }, { 0xb56331, 0xffcd83 }, { 0x72c9c7, 0xedffff },
    { 0x1e68ee, 0x70e5ff }
};
static_assert( std::size( colors ) == static_cast<size_t>( element::count ) );
constexpr unsigned white = 0xffffff;
constexpr float tau = 6.2831853f;
constexpr float lifetime = 1240.f;
using pt = SDL_FPoint;
pt operator+( pt a, pt b )
{
    return { a.x + b.x, a.y + b.y };
}
pt operator-( pt a, pt b )
{
    return { a.x - b.x, a.y - b.y };
}
pt operator*( pt p, float f )
{
    return { p.x * f, p.y * f };
}
pt polar( float angle )
{
    return { std::cos( angle ), std::sin( angle ) };
}
float length( pt p )
{
    return std::hypot( p.x, p.y );
}
float sat( float f )
{
    return std::clamp( f, 0.f, 1.f );
}
// Stateless variation keeps redraws deterministic, without drawing gameplay RNG.
float scatter( unsigned i )
{
    i = ( i ^ 0xb5297a4du ) * 0x68e31da4u;
    i ^= i >> 13;
    return ( i & 65535 ) / 65535.f;
}

struct brush {
    std::vector<SDL_Vertex> &mesh;
    palette c;
    void vertex( pt p, unsigned rgb, float a ) {
        mesh.push_back( { p, { ( rgb >> 16 ) / 255.f, ( rgb >> 8 & 255 ) / 255.f,
                              ( rgb & 255 ) / 255.f, sat( a ) }, {} } );
    }
    void glow( pt p, float r, unsigned rgb, float alpha, float aspect = 1.f ) {
        if( alpha < .01f ) {
            return;
        }
        // Small sparks need only a diamond. Spend the extra triangles on halos.
        const int sides = r < 6 ? 4 : r < 12 ? 6 : r < 22 ? 8 : r < 32 ? 10 : 16;
        pt last = p + pt{ r, 0 };
        for( int i = 1; i <= sides; ++i ) {
            pt edge = polar( tau * i / sides ) * r;
            edge.y *= aspect;
            vertex( p, rgb, alpha );
            vertex( last, rgb, 0 );
            vertex( p + edge, rgb, 0 );
            last = p + edge;
        }
    }
    void line( pt a, pt b, float width, unsigned rgb, float alpha, float taper = 1.f ) {
        const pt d = b - a;
        const pt n = pt{ -d.y, d.x } * ( width * .5f / std::max( .01f, length( d ) ) );
        vertex( a - n, rgb, alpha );
        vertex( a + n, rgb, alpha );
        vertex( b + n * taper, rgb, alpha );
        vertex( b + n * taper, rgb, alpha );
        vertex( b - n * taper, rgb, alpha );
        vertex( a - n, rgb, alpha );
    }
    void star( pt p, float r, float alpha, float spin = 0 ) {
        for( int i = 0; i < 4; ++i ) {
            line( p, p + polar( spin + i * tau / 4 ) * r * ( i % 2 ? 1.f : .72f ),
                  .29f * r, white, alpha, 0 );
        }
    }
    void ring( pt p, float r, float aspect, float width, float alpha, float phase, int gaps ) {
        const auto edge = [&]( int i ) {
            pt e = polar( tau * i / 48 + phase ) * r;
            e.y *= aspect;
            return p + e;
        };
        pt last = edge( 0 );
        for( int i = 1; i <= 48; ++i ) {
            const pt q = edge( i );
            if( !gaps || i % gaps > 1 ) {
                line( last, q, width * 3, c.hue, alpha * .55f );
                line( last, q, width, c.light, alpha );
            }
            last = q;
        }
    }
};
} // namespace

void paint( std::vector<SDL_Vertex> &mesh, const effect &fx, float ms, pt start, pt end, float unit )
{
    if( ms < 0 || ms >= lifetime ) {
        return;
    }
    const auto c = colors[static_cast<int>( fx.color )];
    brush b{ mesh, c };
    const float u = std::clamp( unit, 12.f, 96.f );
    if( fx.shape == form::detonation || fx.shape == form::departure ) {
        const auto pixel = [&]( int x, int y, unsigned rgb, float alpha ) {
            const float px = u / 32.f;
            const pt a = end + pt{ x * px, y * px };
            const pt r = a + pt{ px, px };
            b.vertex( a, rgb, alpha );
            b.vertex( { r.x, a.y }, rgb, alpha );
            b.vertex( r, rgb, alpha );
            b.vertex( a, rgb, alpha );
            b.vertex( r, rgb, alpha );
            b.vertex( { a.x, r.y }, rgb, alpha );
        };
        if( fx.shape == form::departure ) {
            departure_pixels( ms, fx.color == element::wind, fx.color == element::acid,
                              c.hue, c.light, pixel );
        } else {
            blast_pixels( ms, c.hue, c.light, pixel );
        }
        return;
    }
    const pt delta = end - start;
    const float dist = length( delta );
    const pt axis = delta * ( 1.f / std::max( dist, .01f ) );
    const pt side{ -axis.y, axis.x };
    const bool electric = fx.color == element::electric;
    const bool fire = fx.color == element::fire;
    const bool ice = fx.color == element::ice;
    const bool rune = fx.shape == form::summon || fx.shape == form::aura ||
                      fx.color == element::healing;
    const bool beam = fx.shape == form::beam || electric;
    const bool cone = fx.shape == form::cone;
    const bool acid = fx.color == element::acid;
    const bool travel = fx.from != fx.to && dist > 1 && fx.shape != form::summon;
    const float flight = !travel ? 0.f : beam ? 80.f : cone ? 320.f :
                         std::clamp( 135.f + square_dist( fx.from, fx.to ) * 26.f, 160.f, 410.f );
    if( travel && ms < flight + 210 ) {
        const float t = sat( ms / flight );
        const float a = sat( ( flight + 210 - ms ) / 210 );
        const pt head = start + delta * t;
        b.glow( start, u * .92f, c.hue, .76f * a * ( 1 - t ) );
        b.star( start, u * .45f, a * ( 1 - t ), ms * .003f );
        if( electric ) {
            const unsigned seed = 91 * static_cast<unsigned>( ms / 53 );
            pt last = start;
            for( int i = 1; i <= 19; ++i ) {
                const float progress = i / 19.f;
                const pt v = start + delta * ( t * progress ) + side * ( i == 19 ? 0.f :
                             ( scatter( seed + i ) - .5f ) * std::min( u, dist * t * .18f ) );
                b.line( last, v, u * .41f, c.hue, .28f * a );
                b.line( last, v, u * .16f, c.hue, .92f * a );
                b.line( last, v, std::max( 1.4f, u * .064f ), white, a );
                b.glow( v, u * .49f, c.hue, .48f * a );
                if( i % 4 == 2 ) {
                    const pt fork = v + ( axis * .55f + side * ( i % 8 == 2 ? -.74f : .74f ) ) * u;
                    b.line( v, fork, .065f * u, c.light, a, .32f );
                    b.line( fork, fork + axis * .53f * u, .042f * u, white, a, 0 );
                }
                last = v;
            }
        } else if( cone ) {
            for( int i = 0; i < 34; ++i ) {
                const float progress = t - scatter( i + 37 ) * .68f + std::max( 0.f, ms - flight ) / 300;
                if( progress < 0 || progress > 1 ) {
                    continue;
                }
                const pt ray = delta + side * ( ( scatter( i ) - .5f ) * dist * .52f );
                const pt p = start + ray * progress;
                const pt tail = p - ray * std::min( progress, .06f + scatter( i + 72 ) * .14f );
                b.glow( p, u * .71f, c.hue, .45f * a );
                if( acid ) {
                    const float r = u * ( .056f + .103f * scatter( i + 19 ) );
                    b.line( p, tail, r * 1.4f, c.hue, a * .69f, 0 );
                    b.glow( p, r * 1.6f, c.light, a );
                    b.glow( p - pt{ .3f, .4f } * r, r * .64f, white, a );
                } else {
                    b.line( p, tail, u * .19f, c.hue, .76f * a, 0 );
                    b.line( p, tail, u * .084f, c.light, a, 0 );
                }
                if( !acid && i % 3 == 1 ) {
                    b.star( p, u * .21f, a, progress );
                }
            }
        } else {
            const float trail = beam ? dist : std::min( dist, u * 4.f );
            const float fade = beam ? a : sat( ( flight + 105 - ms ) / 105 );
            for( int i = 0; i < 24 && fade > .01f; ++i ) {
                const float f = i / 24.f;
                const float d = std::min( t * dist, f * trail );
                const pt p = head - axis * d;
                if( d >= t * dist ) {
                    break;
                }
                const float k = fade * ( beam ? .9f : 1.f - f );
                b.glow( p, u * ( fire ? .74f : .52f ), c.hue, k * .46f );
                const pt tail = head - axis * std::min( t * dist, ( i + 1 ) * trail / 24 );
                b.line( p, tail, u * .31f * k, c.hue, k );
                b.line( p, tail, u * .10f * k, c.light, k );
                if( fire ) {
                    const float lift = scatter( i + static_cast<unsigned>( ms / 42 ) ) * f;
                    b.glow( p + pt{ 0, -lift * u }, u * .42f, c.light, k );
                } else {
                    const auto curl = [&]( float q ) {
                        return side * ( std::sin( q * 12 + ms * .018f ) * .25f * u * std::sin( q * 3.14f ) );
                    };
                    for( int j : { -1, 1 } ) {
                        b.line( p + curl( f ) * j, tail + curl( ( i + 1 ) / 24.f ) * j,
                                std::max( 1.2f, u * .053f ), j == 1 ? c.light : white, k );
                    }
                }
                const pt dust = p + side * ( ( scatter( i ) - .5f ) * u * f * 1.4f );
                b.glow( dust, u * .103f, c.light, k );
            }
        }
        if( !cone ) {
            b.glow( head, u * 1.08f, c.hue, a );
            b.glow( head, u * ( fire ? .6f : .38f ), c.light, a );
            b.glow( head, u * .23f, white, a );
            b.star( head, u * .45f, a, ms * .004f );
        }
    }
    const float t = ( ms - flight ) / ( rune ? 820.f : 520.f );
    if( t < 0 || t >= 1 ) {
        return;
    }
    const float fade = 1 - t;
    const float expand = 1 - fade * fade * fade;
    const float reach = u * ( fx.shape == form::blast ? 1.f + fx.radius * .39f : 1.06f );
    if( rune ) {
        const float a = sat( t * 9 ) * sat( fade * 3.3f );
        const float radius = u * ( .35f + .67f * expand );
        const pt base = end + pt{ 0, u * .36f };
        b.glow( base, radius * 1.6f, c.hue, a * .84f, .46f );
        b.ring( base, radius, .46f, u * .053f, a, t * 2, 0 );
        b.ring( base, radius * .8f, .46f, u * .071f, a, -t * 3, 6 );
        for( int i = 0; i < 12; ++i ) {
            const float h = std::fmod( t + scatter( i ), 1.f );
            const pt p = base + pt{ std::cos( i * 2.4f + t ) * radius * .85f, -h * 1.84f * u };
            const float opacity = a * std::sin( h * tau / 2 );
            b.glow( p, u * .54f, c.hue, opacity * .7f );
            if( fx.color == element::healing && i % 2 == 0 ) {
                b.line( p - pt{ 0, u * .13f }, p + pt{ 0, u * .13f }, u * .076f, c.light, opacity );
                b.line( p - pt{ u * .13f, 0 }, p + pt{ u * .13f, 0 }, u * .076f, c.light, opacity );
            } else {
                b.star( p, u * .19f, opacity, t );
            }
        }
        return;
    }
    b.glow( end, reach * ( .7f + expand ), c.hue, fade * ( fire ? .64f : 1.f ) );
    b.glow( end, reach * .61f, c.light, fade );
    if( !fire ) {
        b.star( end, reach * ( .16f + .81f * fade * fade ), fade, .26f + t * .5f );
    }
    b.ring( end, reach * expand, 1.f, u * .048f, fade * fade, t, fire ? 8 : 0 );
    for( int i = 0; i < ( fire ? 27 : 17 ); ++i ) {
        const pt ray = polar( i * 2.4f );
        const pt p = end + ray * ( reach * ( .34f + scatter( i ) ) * expand ) +
                     pt{ 0, u * t * ( fire ? -1.21f : t * .71f ) };
        const float size = ( .4f + .6f * scatter( i + 11 ) ) * u;
        if( fire ) {
            b.glow( p, size * .68f, c.hue, fade * .86f, 1.28f );
            b.glow( p, size * .34f, c.light, fade );
            const pt ember = p + ray * ( .24f * size );
            b.line( ember, ember + ray * size * .59f, .115f * size, c.light, fade, 0 );
            b.star( ember, size * .13f, fade, t );
        } else if( acid ) {
            b.glow( p, size * .34f, c.hue, fade );
            b.glow( p, size * .18f, c.light, fade );
            b.glow( p - pt{ .04f, .05f } * size, size * .08f, white, fade );
        } else {
            b.glow( p, size * .41f, c.hue, fade );
            b.line( p, p - ray * size * ( ice ? .7f : .39f ), size * ( ice ? .16f : .09f ), c.light, fade, 0 );
            if( i % 3 == 1 ) {
                b.star( p, size * .22f, fade, t );
            }
        }
    }
    if( fire ) {
        b.glow( end, reach * .44f, c.light, fade * fade );
        b.star( end, reach * ( .1f + .58f * fade * fade ), fade * fade, .32f + t * .3f );
    }
}

void draw( queue &events, SDL_Renderer *renderer, ImDrawList *list, const SDL_Rect &clip,
           int z, const projection &project, const sight &visible, float tile_size )
{
    const auto now = clock::now();
    std::vector<SDL_Vertex> mesh;
    for( auto it = events.begin(); it != events.end(); ) {
        const auto &fx = *it;
        const float ms = std::chrono::duration<float, std::milli>( now - fx.created ).count();
        if( !enabled( fx.shape ) || ms >= ( fx.shape >= form::detonation ? blast_ms : lifetime ) ||
            fx.to.z() != z || !visible( fx.to ) || !visible( fx.from ) ) {
            it = events.erase( it );
            continue;
        }
        ++it;
        const auto start = project( fx.from, .85f );
        const auto end = project( fx.to, .85f );
        if( !start || !end ) {
            continue;
        }
        float unit = tile_size;
        if( unit <= 0 ) {
            const auto foot = project( fx.to, 0.f );
            const auto east = project( fx.to + point::east, .85f );
            unit = std::max( foot ? length( *end - *foot ) : 0.f, east ? length( *end - *east ) : 0.f );
        }
        mesh.clear();
        paint( mesh, fx, ms, *start, *end, unit );
        if( mesh.empty() ) {
            continue;
        }
        if( list ) {
            const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
            list->PrimReserve( static_cast<int>( mesh.size() ), static_cast<int>( mesh.size() ) );
            for( const auto &v : mesh ) {
                const auto &c = v.color;
                list->PrimVtx( { v.position.x, v.position.y }, uv,
                               ImGui::ColorConvertFloat4ToU32( { c.r, c.g, c.b, c.a } ) );
            }
        } else if( renderer ) {
            SDL_Rect previous;
            const bool clipped = SDL_RenderClipEnabled( renderer );
            SDL_GetRenderClipRect( renderer, &previous );
            SDL_BlendMode blend;
            SDL_GetRenderDrawBlendMode( renderer, &blend );
            SDL_SetRenderClipRect( renderer, &clip );
            SDL_SetRenderDrawBlendMode( renderer, SDL_BLENDMODE_BLEND );
            SDL_RenderGeometry( renderer, nullptr, mesh.data(), static_cast<int>( mesh.size() ), nullptr, 0 );
            SDL_SetRenderDrawBlendMode( renderer, blend );
            SDL_SetRenderClipRect( renderer, clipped ? &previous : nullptr );
        }
    }
}

void draw_world( queue &events, SDL_Renderer *renderer, const SDL_Rect &clip,
                 const tripoint_abs_ms &origin, const fp3d_camera::pose &camera, float aspect,
                 const sight &visible )
{
    draw( events, renderer, nullptr, clip, origin.z(),
    [&]( const tripoint_abs_ms &p, float height ) -> std::optional<SDL_FPoint> {
        // The caster's chest is usually below or behind the first-person near plane.
        if( p == origin && std::hypot( camera.eye.x, camera.eye.y ) < .9f && camera.eye.height < 2.5f ) {
            return SDL_FPoint{ clip.x + clip.w * .5f, clip.y + clip.h * .84f };
        }
        const auto xy = fp3d_camera::project( camera, aspect, p.x() - origin.x(), height, p.y() - origin.y() );
        if( !xy ) {
            return std::nullopt;
        }
        return SDL_FPoint{ clip.x + ( 1.f + ( *xy )[0] ) * .5f * clip.w,
                           clip.y + ( 1.f - ( *xy )[1] ) * .5f * clip.h };
    }, visible );
}
} // namespace fp3d_spell_fx
#endif
