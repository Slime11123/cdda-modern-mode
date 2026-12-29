#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <optional>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "fp3d_attack_joints.h"
#include "fp3d_ultica_walk.h"
#include "realtime_monster_attack.h"

namespace fp3d_creature_attack
{
inline bool supports( std::string_view pack )
{
    return pack == "UNDEAD_PEOPLE_BASE" || fp3d_creature_walk::is_ultica( pack );
}

inline int species_for( std::string_view pack, std::string_view id )
{
    // UDP's ordinary zombies have their own 35 skins. Never select the
    // Chibi sleeve cut for them, even on a shared silhouette.
    if( !supports( pack ) || ( pack == "UNDEAD_PEOPLE_BASE" && id == "mon_zombie" ) ) {
        return 0;
    }
    return fp3d_creature_walk::ultica_species( id );
}

inline bool udp_zombie( std::string_view pack, std::string_view id, int frame,
                        bool animated, size_t variants )
{
    return pack == "UNDEAD_PEOPLE_BASE" && id == "mon_zombie" && !animated && variants == 35 &&
           frame >= realtime::monster_attack::first && frame <= realtime::monster_attack::zombie_last;
}

// SDL software geometry truncates UVs to integer texels. Mirroring twice
// can put the edge of a one-pixel strip just below the intended boundary.
inline float texel_edge( float uv, int origin, int extent, int atlas )
{
    const float pixel = origin + std::round( uv * extent );
    const float edge = pixel / atlas;
    return edge * atlas < pixel ? std::nextafter( edge, 1.f ) : edge;
}

inline float pixel_offset( float t, int size, float extent )
{
    return std::round( t * size ) * extent / size;
}

struct run {
    int u, v, x, y, length;
};

struct silhouette {
    int w = 0, h = 0, l = 0, t = 0, r = 0, b = 0;
    int rig = 0;
    const landmarks *joints = nullptr;
    std::vector<unsigned char> mask;
    bool visible() const {
        return r > l && b > t;
    }
};

template<class Opaque>
silhouette trace( int w, int h, int rig, Opaque opaque )
{
    silhouette s;
    s.w = s.l = w;
    s.h = s.t = h;
    s.rig = rig;
    uint32_t fingerprint = uint32_t( w ) * 65536u + h;
    s.mask.resize( size_t( w ) * h );
    for( int y = 0; y < h; ++y ) {
        for( int x = 0; x < w; ++x ) {
            const bool on = opaque( x, y );
            fingerprint = ( fingerprint ^ on ) * 16777619u;
            if( on ) {
                s.mask[y * w + x] = 1;
                s.l = std::min( s.l, x );
                s.t = std::min( s.t, y );
                s.r = std::max( s.r, x + 1 );
                s.b = std::max( s.b, y + 1 );
            }
        }
    }
    s.joints = find_joints( fingerprint );
    return s;
}

// Negative keys are local to the render thread. Even keys refer to native
// sprite cells and odd keys to the actual painted GPU slot (including trim,
// offsets, native animations and weighted variants). No keys go on the wire.
struct image_cache {
    std::weak_ptr<const void> owner;
    std::unordered_map<int, silhouette> cells;
    unsigned generation = 0;
};
// Keep one cache per thread without exporting competing MinGW TLS
// initializers from every translation unit that renders the atlas.
inline image_cache &thread_images()
{
    static thread_local image_cache instance;
    return instance;
}

inline int atlas_key( int slot )
{
    return -3 - 2 * slot;
}

inline void forget_slot( int slot )
{
    auto &images = thread_images();
    if( images.cells.erase( atlas_key( slot ) ) ) {
        ++images.generation;
    }
}

inline void reset()
{
    auto &images = thread_images();
    images.cells.clear();
    ++images.generation;
}

template<class Set>
int art( const std::shared_ptr<Set> &set, int index, int species = 0, int frame = realtime::monster_attack::first )
{
    auto &images = thread_images();
    if( images.owner.owner_before( set ) || set.owner_before( images.owner ) ) {
        reset();
        images.owner = set;
    }
    if( !set || index < 0 ) {
        return 0;
    }
    const int key = -2 - 2 * index;
    auto it = images.cells.find( key );
    if( it == images.cells.end() ) {
        const auto *tile = set->get_tile( index );
        if( !tile ) {
            return 0;
        }
        const auto size = tile->dimension();
        const int w = size.first, h = size.second;
        // UDP's dusted hulk and regular hulk share a foreground. Resolve
        // the exact hulk silhouette before caching, whichever ID drew first.
        int rig = 0;
        if( w == 64 && ( h == 80 || h == 96 ) ) {
            const int hulk = fp3d_creature_walk::ultica_species( "mon_zombie_hulk" );
            rig = fp3d_creature_walk::ultica_art( set, hulk, index );
        }
        if( !rig ) {
            rig = fp3d_creature_walk::ultica_art( set, species, index );
        }
        it = images.cells.emplace( key, trace( w, h, rig, [&]( int x, int y ) {
            return tile->opaque( ( x + .5f ) / w, ( y + .5f ) / h );
        } ) ).first;
    }
    const int rig = it->second.rig;
    if( rig && frame <= realtime::monster_attack::zombie_last &&
        fp3d_creature_walk::movement_body( rig ).id == "mon_zombie_hulk" ) {
        return rig;
    }
    return it->second.visible() ? key : 0;
}

struct position {
    int x, y;
};

// Integer translations copy original pixels, including the outline. A
// protruding hand pivots at the shoulder, while a muzzle moves as one piece.
inline std::vector<run> draw( const silhouette &s, int frame )
{
    namespace attack = realtime::monster_attack;
    const int style = ( frame - attack::first ) / attack::span;
    const int tick = ( frame - attack::first ) % attack::span;
    const auto ease = []( float n ) {
        n = std::clamp( n, 0.f, 1.f );
        return n * n * ( 3 - 2 * n );
    };
    const float load = ease( tick / 13.f ) * ( 1 - ease( ( tick - 16 ) / 4.f ) );
    const float hit = ease( ( tick - 16 ) / 4.f ) * ( 1 - ease( ( tick - 23 ) / 25.f ) );
    const float snap = ease( ( tick - 17 ) / 3.f ) * ( 1 - ease( ( tick - 22 ) / 12.f ) );
    const float reach = hit - .55f * load;
    const int w = s.r - s.l, h = s.b - s.t;
    // The receiver slides on a fixed mount. No anticipation, vertical
    // movement or interpolation through the tripod and its support rod.
    if( style == attack::shoot ) {
        const auto *gun = find_port( s.joints, style );
        if( gun && gun->mount ) {
            const int stop = s.t + ( gun->mount * h + 127 ) / 255;
            const bool left = faces_left( gun, s.joints );
            const int housing = ( gun->barrel * w + 127 ) / 255;
            const int slide = left ? s.r - housing : s.l + housing;
            const int impact = attack::impact - attack::first;
            const float recoil = tick < impact ? 0.f : 1.f - ease( ( tick - impact - 1 ) / 11.f );
            const int distance = std::lround( std::max( 1.f, w * .075f ) * recoil );
            const int dx = left ? distance : -distance;
            std::vector<run> result;
            for( int y = s.t; y < s.b; ++y ) {
                for( int x = s.l; x < s.r; ) {
                    if( !s.mask[y * s.w + x] ) {
                        ++x;
                        continue;
                    }
                    const int start = x;
                    const int end = x < slide ? slide : s.r;
                    while( x < end && s.mask[y * s.w + x] ) {
                        ++x;
                    }
                    if( y >= stop || ( left ? start >= slide : start < slide ) ) {
                        result.push_back( { start, y, start, y, x - start } );
                    } else {
                        // A protruding barrel retracts behind its fixed shield.
                        const int u = housing && !left ? std::max( start, slide - dx ) : start;
                        const int r = housing && left ? std::min( x, slide - dx ) : x;
                        if( u < r ) {
                            result.push_back( { u, y, u + dx, y, r - u } );
                        }
                    }
                }
            }
            return result;
        }
    }
    const auto *rig = s.rig ? &fp3d_creature_walk::ultica_poses[
                          s.rig - fp3d_creature_walk::first_ultica] : nullptr;
    const bool upright = rig ? rig->body.motion == fp3d_creature_walk::gait::stride ||
                         rig->body.motion == fp3d_creature_walk::gait::march :
                         h >= w || style == attack::smash || style == attack::grab;
    const float arm = rig && rig->arm ? std::clamp( float( rig->arm - rig->body.left ) /
                      ( rig->body.right - rig->body.left ), .4f, .8f ) : .57f;
    const float wrist = rig && rig->wrist ? std::clamp( float( rig->wrist - rig->body.top ) /
                        ( rig->body.bottom - rig->body.top ), .25f, .51f ) : .39f;
    const float angle = ( style == attack::rake ? .48f : .67f ) * ( snap - load );
    const float sine = std::sin( angle ), cosine = std::cos( angle );
    const float advance = std::max( 1.5f, .115f * w );
    const float lift = std::max( 1.f, .075f * h );
    // Chibi's zombie has a foreshortened near arm over the shirt and a
    // separate extended arm. Both wrists sit below the torso pivot. Work
    // in native sprite coordinates, even when the atlas doubles the pixels.
    const bool chibi = rig && rig->body.id == "mon_zombie" && rig->body.width == 32 &&
                       rig->body.height == 32 && style <= attack::grab;
    std::optional<strike> action;
    // Also animate add-on foregrounds with no landmark entry in these four packs.
    static constexpr landmarks generic{ 0, anatomy::core, false, 222, 102, 45, 110, 128, 113, 201, 72, 166 };
    landmarks fitted = s.joints ? *s.joints : generic;
    if( const auto *port = find_port( s.joints, style ) ) {
        fitted.left = faces_left( port, s.joints );
        fitted.x = fitted.face_x = fitted.left ? 255 - port->x : port->x;
        fitted.y = fitted.face_y = port->y;
    }
    if( !chibi && ( s.joints || style >= attack::acid_spray ) ) {
        action.emplace( fitted, w, h, style, load, hit, snap );
    }
    const float scale = chibi ? float( h ) / ( rig->body.bottom - rig->body.top ) : 1.f;
    const auto native_x = [&]( int x ) {
        return rig->body.left + ( x - s.l + .5f ) / scale;
    };
    const auto native_y = [&]( int y ) {
        return rig->body.top + ( y - s.t + .5f ) / scale;
    };
    const bool pull = style == attack::grab, claw = style == attack::rake, bite = style == attack::bite;
    const float swing = .65f * snap + .35f * hit;
    const float far_x = ( pull ? 5 : bite ? 1 : 2 ) * swing - 2 * load;
    const float far_y = ( pull ? -3 : claw ? 2 : bite ? 2 : 4 ) * swing -
                        ( pull ? 1 : bite ? 2 : 8 ) * load;
    const auto place = [&]( int x, int y ) -> position {
        const float u = ( x - s.l + .5f ) / w;
        const float v = ( y - s.t + .5f ) / h;
        if( action ) {
            const strike::shift shift = action->at( u, v );
            return { x + int( std::lround( shift.x ) ), y + int( std::lround( shift.y ) ) };
        }
        const float upper = h < 3 ? 1.f : 1 - ease( ( v - .32f ) / .29f );
        const float head = ease( ( u - .46f ) / .28f );
        const float front = ease( ( u - .52f ) / .32f );
        float dx = advance * reach * upper, dy = 0;
        if( chibi ) {
            const float col = native_x( x ), row = native_y( y );
            const float torso = 1 - ease( ( row - 14 ) / 9 );
            const float bend = col >= 17 && row >= 10 && row < 23 ?
                               std::clamp( ( col - 17 ) / 8, 0.f, 1.f ) : 0.f;
            const float lean = ( bite && row < 12 ? 4 : 2 ) * hit - load;
            dx = scale * ( lean * torso * ( 1 - bend ) + far_x * bend );
            dy = scale * ( ( 2 * hit - load ) * torso * ( 1 - bend ) + far_y * bend );
            return { x + int( std::lround( dx ) ), y + int( std::lround( dy ) ) };
        }
        switch( style ) {
            case attack::smash:
            case attack::grab:
            case attack::rake: {
                if( style == attack::rake && !upright ) {
                    const float paw = front * ease( ( v - .35f ) / .36f );
                    dx += paw * advance * ( 1.5f * snap - .65f * load );
                    dy = -paw * lift * ( 2 * load + .65f * snap );
                    break;
                }
                dy = lift * upper * ( .85f * hit - .56f * load );
                const float hand = ease( ( u - arm + .12f ) / .21f ) *
                                   ( 1 - ease( ( std::abs( v - wrist ) - .1f ) / .17f ) ) * upper;
                if( style == attack::grab ) {
                    dx += hand * advance * ( 1.65f * snap - .85f * load - .4f * hit );
                    dy -= hand * lift * snap;
                } else {
                    const float forearm = std::max( 0.f, ( u - arm ) * w );
                    const float rise = ( v - wrist ) * h;
                    dx += hand * ( ( cosine - 1 ) * forearm - sine * rise + .55f * advance * snap );
                    dy += hand * ( sine * forearm + ( cosine - 1 ) * rise +
                                   lift * ( style == attack::rake ? hit - load : .6f * ( snap - load ) ) );
                }
                break;
            }
            case attack::bite:
                dx += advance * ( upright ? 1 - ease( ( v - .2f ) * 6 ) : head * upper ) *
                      ( .96f * snap - .46f * load );
                dy = lift * upper * ( .9f * snap - .7f * load );
                break;
            case attack::ram:
                dx *= 1.6f;
                dy = lift * upper * ( 1.5f * head * load + .65f * hit );
                break;
            case attack::kick: {
                const float hoof = front * ease( ( v - .46f ) / .3f );
                dx = advance * ( 1.9f * hoof * snap - .7f * upper * reach );
                dy = -lift * 2 * hoof * ( load + snap );
                break;
            }
            case attack::peck:
                dy = lift * upper * ( 2.2f * snap - 1.35f * load );
                dx += advance * head * upper * snap;
                break;
            case attack::clamp:
                dx += advance * front * reach;
                dy = ( v < .48f ? -1 : 1 ) * front * lift * ( load - .8f * snap ) * upper;
                break;
            case attack::pounce:
                dx = 1.8f * advance * reach;
                dy = lift * ( 1.4f * upper * load - 2 * snap + .6f * front * hit );
                break;
            case attack::dive:
                dx = 2 * advance * reach;
                dy = lift * ( 1.6f * snap - 2 * load + ( u - .5f ) * reach );
                break;
            case attack::sting:
                dx = advance * ( reach + 1.25f * v * snap );
                dy = lift * ( ( 1 - u ) * ( 1.5f * load - snap ) + .6f * snap );
                break;
            case attack::lash:
                dx = 1.65f * advance * front * reach;
                dy = lift * u * ( 2 * snap - 1.6f * load + ( hit - snap ) * std::sin( 6.28f * u ) );
                break;
            case attack::surge:
                dx = advance * ( u - .3f ) * ( 2.6f * hit - 1.2f * load );
                dy = lift * upper * ( 2 * load - 1.8f * snap );
                break;
            case attack::thrust:
                dx += 1.65f * advance * front * snap * upper;
                dy = -lift * upper * snap;
                break;
            case attack::mechanical:
                dx = advance * ( .75f * reach + front * snap ) * upper;
                break;
            default:
                dx *= 1.45f;
                dy = lift * upper * ( load - snap );
                break;
        }
        return { x + int( std::lround( dx ) ), y + int( std::lround( dy ) ) };
    };

    // Join only neighbours that were connected in this particular frame.
    // Keep all original texels, then fill newly exposed seams from the
    // adjacent skin. The space between two separate hands stays empty.
    const int pad = std::max( w, h ) / 2 + 6;
    const int stride = w + 2 * pad;
    const int rows = h + 2 * pad;
    std::vector<int> pixels( stride * rows, -1 );
    std::vector<position> previous( w );
    const auto put = [&]( position p, int source, bool seam ) {
        const int x = p.x - s.l + pad, y = p.y - s.t + pad;
        if( x >= 0 && x < stride && y >= 0 && y < rows ) {
            int &cell = pixels[y * stride + x];
            if( !seam || cell == -1 ) {
                cell = source;
            }
        }
    };
    const auto join = [&]( position a, position b, int source ) {
        while( a.x != b.x || a.y != b.y ) {
            if( std::abs( b.x - a.x ) >= std::abs( b.y - a.y ) ) {
                a.x += b.x > a.x ? 1 : -1;
            } else {
                a.y += b.y > a.y ? 1 : -1;
            }
            if( a.x != b.x || a.y != b.y ) {
                put( a, source, true );
            }
        }
    };
    for( int y = s.t; y < s.b; ++y ) {
        for( int x = s.l; x < s.r; ++x ) {
            const int i = y * s.w + x;
            if( !s.mask[i] ) {
                continue;
            }
            const position dst = place( x, y );
            put( dst, i, false );
            if( x > s.l && s.mask[i - 1] ) {
                join( previous[x - s.l - 1], dst, i - 1 );
            }
            if( y > s.t && s.mask[i - s.w] ) {
                join( previous[x - s.l], dst, i - s.w );
            } else if( y > s.t ) {
                // A thin leg or antenna may only touch at a corner. Preserve
                // that contact without thickening the original diagonal.
                for( const int dx : { -1, 1 } ) {
                    if( x + dx < s.l || x + dx >= s.r || s.mask[i + dx] || !s.mask[i - s.w + dx] ) {
                        continue;
                    }
                    position a = place( x + dx, y - 1 );
                    while( std::abs( dst.x - a.x ) > 1 || std::abs( dst.y - a.y ) > 1 ) {
                        a.x += std::clamp( dst.x - a.x, -1, 1 );
                        a.y += std::clamp( dst.y - a.y, -1, 1 );
                        put( a, i - s.w + dx, true );
                    }
                }
            }
            previous[x - s.l] = dst;
        }
    }
    if( chibi ) {
        // The hooded and long-haired skins have a different sleeve cut.
        const bool narrow = rig->silhouette == 0x53121b06u;
        const int left = narrow ? 9 : 5;
        const int top = rig->silhouette == 0x431e1b5fu ? 15 : 14;
        const int width = narrow ? 5 : 7;
        const int mx = std::lround( scale * ( ( pull ? 9 : bite ? 3 : 7 ) * swing + 2 * load ) );
        const int my = std::lround( scale * ( ( pull ? -1 : claw ? 1 : bite ? 2 : 4 ) * swing -
                                             ( pull || bite ? 1 : 3 ) * load ) );
        // Reveal the shirt behind the moving fist. Borrow the hem and
        // fabric from this particular skin, then draw the knuckles last.
        const auto stamp = [&]( int phase, int ox, int oy ) {
            for( int y = s.t; y < s.b; ++y ) {
                const int row = int( native_y( y ) ) - top;
                if( row < 0 || row > ( narrow ? 3 : 4 ) || ( phase == 1 && row > 1 ) ) {
                    continue;
                }
                for( int x = s.l; x < s.r; ++x ) {
                    const int col = int( native_x( x ) ) - left;
                    const int i = y * s.w + x;
                    if( col < 0 || col >= width || !s.mask[i] ||
                        ( !narrow && ( ( row == 3 && col < 2 ) ||
                                       ( row == 4 && ( col < 3 || col > 5 ) ) ) ) ) {
                        continue;
                    }
                    if( phase == 0 ) {
                        const int shirt = std::min( s.r - 1, s.l + int( ( left + width - rig->body.left ) * scale ) );
                        const int hem = std::min( s.b - 1, s.t + int( ( 19 - rig->body.top ) * scale ) );
                        const int src = col == 3 && !narrow ? hem * s.w + x : y * s.w + shirt;
                        put( place( x, y ), ( !narrow && col < 3 ) || !s.mask[src] ? -1 : src, false );
                    } else {
                        put( { x + ox, y + oy }, i, false );
                    }
                }
            }
        };
        stamp( 0, 0, 0 );
        const int shoulder = s.t + int( ( 14 - rig->body.top ) * scale );
        const position joint = place( s.l, shoulder );
        const int ax = joint.x - s.l, ay = joint.y - shoulder;
        const int steps = std::max( std::abs( mx - ax ), std::abs( my - ay ) );
        for( int i = 0; i < steps; ++i ) {
            stamp( 1, ax + ( mx - ax ) * i / steps, ay + ( my - ay ) * i / steps );
        }
        stamp( 2, mx, my );
    }
    if( action ) {
        // When a compression maps two source pixels to one destination,
        // the leading knuckle or nose takes precedence over the torso.
        const auto contact = [&]( int x, int y ) {
            const int col = s.l + ( action->j.left ? 255 - x : x ) * w / 255;
            const int row = s.t + y * h / 255;
            const int i = row * s.w + col;
            if( col < s.r && row < s.b && s.mask[i] ) {
                put( place( col, row ), i, false );
            }
        };
        if( action->both ) {
            contact( action->j.second_x, action->j.second_y );
        }
        if( action->mouth ) {
            contact( action->j.face_x, action->j.face_y );
        } else {
            contact( action->j.x, action->j.y );
        }
    }
    if( action && action->opening >= .55f && ( action->j.form == anatomy::jaw ||
            action->j.form == anatomy::beak || action->j.form == anatomy::fang ||
            style == attack::acid_spray || style == attack::scream ) ) {
        // Open a notch from the outside only. A complete three-pixel-high
        // bridge must remain at the hinge so neither lip can come loose.
        const int sign = action->j.left ? -1 : 1;
        const float u = sign < 0 ? 1.f - action->tx : action->tx;
        const auto shift = action->at( u, action->ty );
        const int lip = pad + int( u * w ) + int( std::lround( shift.x ) );
        const int row = pad + int( action->ty * h ) + int( std::lround( shift.y ) );
        const int depth = std::min( 1 + w / 13, 1 + int( action->opening ) );
        for( int d : { 1, 2, -1 } ) {
            const int y = row + d;
            if( y < 1 || y + 1 >= rows ) {
                continue;
            }
            int x = sign < 0 ? 0 : stride - 1;
            while( x >= 0 && x < stride && pixels[y * stride + x] < 0 ) {
                x -= sign;
            }
            if( std::abs( x - lip ) > std::max( 2, w / 9 ) ) {
                continue;
            }
            int cut = 0;
            for( ; cut <= depth; ++cut ) {
                const int col = x - cut * sign;
                const int n = y * stride + col;
                if( col < 0 || col >= stride || pixels[n] < 0 ||
                    pixels[n] == ( s.t + int( action->ty * h ) ) * s.w + s.l + int( u * w ) ||
                    pixels[n - stride] < 0 || pixels[n + stride] < 0 ) {
                    break;
                }
            }
            if( cut > 1 ) {
                for( int i = 0; i < cut - 1; ++i ) {
                    pixels[y * stride + x - i * sign] = -1;
                }
                break;
            }
        }
    }
    std::vector<run> result;
    for( int y = 0; y < rows; ++y ) {
        for( int x = 0; x < stride; ) {
            const int i = y * stride + x;
            const int src = pixels[i];
            if( src < 0 ) {
                ++x;
                continue;
            }
            int n = 1;
            while( x + n < stride && src % s.w + n < s.w && pixels[i + n] == src + n ) {
                ++n;
            }
            result.push_back( { src % s.w, src / s.w, x + s.l - pad, y + s.t - pad, n } );
            x += n;
        }
    }
    return result;
}

inline const std::vector<run> &strips( const silhouette &s, int key, int frame )
{
    struct cached {
        unsigned generation = 0;
        int key = 0, frame = -1;
        std::vector<run> strips;
    };
    static thread_local std::array<cached, 256> cache;
    auto &entry = cache[( static_cast<unsigned>( key ) * 31 + frame ) % cache.size()];
    if( entry.key != key || entry.frame != frame || entry.generation != thread_images().generation ) {
        entry.strips = draw( s, frame );
        entry.key = key;
        entry.frame = frame;
        entry.generation = thread_images().generation;
    }
    return entry.strips;
}

// Mouth edges and a dark source texel, relative to the visible skin.
// The GPU slot can be trimmed or resized, but keeps the native signature.
struct voice_mouth {
    uint32_t signature;
    uint8_t left, top, right, bottom, shade_x, shade_y;
};

inline const voice_mouth *mouth_for( const landmarks *joints )
{
    if( !joints ) {
        return nullptr;
    }
    static constexpr voice_mouth mouths[] = {
#include "fp3d_voice_mouths.inc"
    };
    const auto it = std::lower_bound( std::begin( mouths ), std::end( mouths ), joints->signature,
    []( const voice_mouth &a, uint32_t signature ) {
        return a.signature < signature;
    } );
    return it != std::end( mouths ) && it->signature == joints->signature ? it : nullptr;
}

template<class Rect>
void voice_mesh( const silhouette &s, int tick, const Rect &rect )
{
    const auto *mouth = mouth_for( s.joints );
    // Keep masked faces, missing artwork and the resting pose intact.
    if( !mouth || tick <= 5 || tick >= 42 ) {
        rect( 0, 0, 1, 1, 0, 0, 1, 1 );
        return;
    }
    const int w = s.r - s.l, h = s.b - s.t;
    const int left = s.l + ( mouth->left * w + 127 ) / 255;
    const int right = s.l + ( mouth->right * w + 127 ) / 255;
    const int top = s.t + ( mouth->top * h + 127 ) / 255;
    const int bottom = s.t + ( mouth->bottom * h + 127 ) / 255;
    const int sx = s.l + mouth->shade_x * w / 255;
    const int sy = s.t + mouth->shade_y * h / 255;
    const float open = std::min( { 1.f, ( tick - 5 ) / 14.f, ( 42 - tick ) / 17.f } );
    const int width = std::lround( ( right - left ) * open );
    if( width <= 0 || top >= bottom || sx >= s.r || sy >= s.b || !s.mask[sy * s.w + sx] ) {
        rect( 0, 0, 1, 1, 0, 0, 1, 1 );
        return;
    }

    // Leave the rest of the quad at its original UVs. Part the lips from
    // the centre, using the skin's own shading and lowering its original
    // lip pixels. Never expose the background or paint outside the mask.
    const auto fixed = [&]( int x, int y, int r, int b ) {
        if( x < r && y < b ) {
            const float u = float( x ) / s.w, v = float( y ) / s.h;
            const float end = float( r ) / s.w, base = float( b ) / s.h;
            rect( u, v, end, base, u, v, end, base );
        }
    };
    const int drop = std::max( 1, int( std::lround( ( bottom - top ) * open ) ) );
    const int l = left + ( right - left - width ) / 2;
    const int r = l + width, b = std::min( s.b, top + drop + 1 );
    fixed( 0, 0, s.w, top );
    fixed( 0, top, l, b );
    fixed( r, top, s.w, b );
    fixed( 0, b, s.w, s.h );
    for( int y = top; y < b; ++y ) {
        for( int x = l; x < r; ++x ) {
            if( !s.mask[y * s.w + x] || !s.mask[top * s.w + x] ) {
                fixed( x, y, x + 1, y + 1 );
                continue;
            }
            const int u = y < top + drop ? sx : x;
            const int v = y < top + drop ? sy : top;
            rect( float( u ) / s.w, float( v ) / s.h, float( u + 1 ) / s.w, float( v + 1 ) / s.h,
                  float( x ) / s.w, float( y ) / s.h, float( x + 1 ) / s.w, float( y + 1 ) / s.h );
        }
    }
}

template<class Emit>
void mesh( int key, int frame, bool mirror, Emit emit )
{
    const int tick = ( frame - realtime::monster_attack::first ) % realtime::monster_attack::span;
    const auto rect = [&]( float u, float v, float r, float b, float x, float y, float end, float bottom ) {
        if( mirror ) {
            std::swap( u, r );
            std::swap( x, end );
        }
        const auto vertex = [&]( float a, float t, float px, float py ) {
            emit( mirror ? 1 - a : a, t, mirror ? 1 - px : px, py );
        };
        vertex( u, b, x, bottom );
        vertex( r, b, end, bottom );
        vertex( r, v, end, y );
        vertex( u, v, x, y );
    };
    const auto &images = thread_images();
    const auto found = images.cells.find( key );
    if( tick == 0 || tick >= 48 || found == images.cells.end() || !found->second.visible() ) {
        rect( 0, 0, 1, 1, 0, 0, 1, 1 );
        return;
    }
    const auto &s = found->second;
    if( ( frame - realtime::monster_attack::first ) / realtime::monster_attack::span ==
        realtime::monster_attack::zombie_voice ) {
        voice_mesh( s, tick, rect );
        return;
    }
    // Compute shared edges from the same integer every time. Do not
    // accumulate fractional UV or position steps between scanlines.
    const float w = s.w, h = s.h;
    for( const run &p : strips( s, key, frame ) ) {
        rect( p.u / w, p.v / h, ( p.u + p.length ) / w, ( p.v + 1 ) / h,
              p.x / w, p.y / h, ( p.x + p.length ) / w, ( p.y + 1 ) / h );
    }
}
} // namespace fp3d_creature_attack
