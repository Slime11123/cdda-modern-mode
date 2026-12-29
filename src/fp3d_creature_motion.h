#pragma once

#include "fp3d_ultica_walk.h"
#include "fp3d_zombie_run.h"
#include "fp3d_zombie_fall.h"
#include "realtime_monster_life.h"
#include "fp3d_zombie_attack.h"
#include "fp3d_creature_attack.h"
#include "fp3d_cast_fx.h"
#include "fp3d_hulk_attack.h"

namespace fp3d_creature_walk
{
static_assert( realtime::monster_attack::maximum < realtime::life::collapse );

// Death takes the weight off the wrists after impact. A revived body starts
// prone and flexes twice before the native stand attempt, never falls again.
inline fp3d_zombie_fall::pose life_pose( int frame )
{
    using namespace fp3d_zombie_fall;
    if( realtime::life::falling( frame ) ) {
        const int t = frame - realtime::life::collapse;
        constexpr int keys[] = { 0, 1, 1, 2, 2, 3, 4, 5, 6, 7, 8, 9, 10, 10, 10, 10, 10 };
        fp3d_zombie_fall::pose p = poses[keys[t]];
        if( t == 1 || t == 2 ) {
            const float pull = t == 1 ? 2.f : 3.f;
            p.skull.x -= pull;
            p.chest.x -= pull * .6f;
            p.palm.x -= pull;
            p.palm.y += pull;
            p.elbow.y += pull * .6f;
            p.nod = -6;
            p.reach = -2;
        } else if( t >= 3 && t <= 7 ) {
            p.palm.y = std::min( 30.f, p.palm.y + 4.f );
            p.elbow.y += 2;
            p.nod += 7;
        } else if( t >= 12 ) {
            p.skull.y += t >= 14 ? 2 : 1;
            p.nod = t >= 14 ? 79 : 71;
            p.palm.x -= t >= 15 ? 2 : 1;
            p.elbow.y += 1;
            p.reach = t >= 14 ? 8 : 9;
        }
        return p;
    }
    if( realtime::life::rising( frame ) ) {
        const int t = frame - realtime::life::rise;
        constexpr int twitch[] = { 10, 10, 10, 10, 10, 11, 12, 11, 10, 11, 10 };
        fp3d_zombie_fall::pose p = poses[t <= 10 ? twitch[t] : t];
        if( t == 5 || t == 6 || t == 9 ) {
            p.palm.x -= 2;
            p.elbow.y -= 1;
            p.reach -= 2;
        }
        return p;
    }
    return poses[frame - first];
}

// Profile -1 uses the full canvas for glyphs and unclassified art.
template<typename Emit>
void fall_mesh( int variant, int frame, bool mirror, bool atlas, Emit emit, bool trim )
{
    using namespace fp3d_zombie_fall;
    const auto *body = variant >= first_gait ? &movement_body( variant ) : nullptr;
    const int w = body ? body->width : 32, h = body ? body->height : 32;
    const int l = body ? body->left : 0, r = body ? body->right : w;
    const int top = body ? body->top : 0, bottom = body ? body->bottom : h;
    const bool upright = body ? body->motion == gait::stride || body->motion == gait::march :
                         variant > 0 && anchors( variant ).stride > 0.f;
    const bool many = body && ( body->motion == gait::scuttle || body->motion == gait::skitter ||
                                body->motion == gait::hop );
    const bool air = body && ( body->motion == gait::hover || body->motion == gait::flap );
    const bool crop = atlas && trim && ( w > 32 || h > 32 );
    const bool small = variant >= first_ultica && atlas && trim && !crop;
    const float side = crop ? std::max( r - l, bottom - top ) : small ? 32 : std::max( w, h );
    const float sx = atlas ? side : w, sy = atlas ? side : h;
    const float cx = crop ? ( l + r ) * .5f : small ? 16.f : w * .5f;
    const float cy = crop ? ( top + bottom ) * .5f : small ? 16.f : h * .5f;
    // Keep a bounded cache of pixel runs. No textures or creature pointers
    // survive the draw, and mirrored views share the same source pose.
    struct entry {
        int profile = 0;
        int step = -1;
        std::vector<run> runs;
    };
    static thread_local std::array<entry, 256> cache;
    const int profile = variant > 0 && variant < first_profile ? 1 : variant;
    auto &slot = cache[( static_cast<unsigned>( profile ) * 37 + frame ) % cache.size()];
    if( slot.profile != profile || slot.step != frame ) {
        slot.profile = profile;
        slot.step = frame;
        const auto k = life_pose( frame );
        painter out{ w, h, air ? h : bottom, {} };
        if( frame == fp3d_zombie_fall::first || frame == fp3d_zombie_fall::last ||
            frame == realtime::life::collapse || frame == realtime::life::final_rise ) {
            for( int y = top; y < bottom; ++y ) {
                out.runs.push_back( { l, y, r, {l, y} } );
            }
        } else if( upright ) {
            const bool hulk = body && body->id.find( "mon_zombie_hulk" ) == 0;
            const auto *skin = variant >= first_ultica ? &ultica_poses[variant - first_ultica] : nullptr;
            // UltiCa's tall hulk holds both arms overhead. Only the hunched
            // hulk has the low, forward skull and the raised back.
            const bool hunched = hulk && ( !skin || skin->arm );
            const bool reaching = variant < first_profile || ( skin && skin->arm && skin->wrist );
            humanoid( out, k, l, top, r, bottom, hunched, reaching );
        } else {
            const int hip = body && body->hip > top && body->hip < bottom ? body->hip :
                            top + ( bottom - top ) * ( many ? 5 : 6 ) / 10;
            const int split = body && body->split > l && body->split < r ? body->split : ( l + r ) / 2;
            low_body( out, k, l, top, r, bottom, hip, split, many, air );
        }
        slot.runs = std::move( out.runs );
    }
    for( const auto &piece : slot.runs ) {
        const auto vertex = [&]( int x, int y ) {
            const float u = .5f + ( mirror ? cx - x : x - cx ) / sx;
            const float v = .5f + ( y - cy ) / sy;
            const float dx = ( piece.dst.x - piece.x ) / sx, dy = ( piece.dst.y - piece.y ) / sy;
            emit( u, v, u + ( mirror ? -dx : dx ), v + dy );
        };
        const int a = mirror ? piece.end : piece.x, z = mirror ? piece.x : piece.end;
        vertex( a, piece.y + 1 );
        vertex( z, piece.y + 1 );
        vertex( z, piece.y );
        vertex( a, piece.y );
    }
}

// Bull: 12 leg pieces, 5 seam covers, 3 torso pieces and 4 tail pieces.
inline constexpr int max_pose_pieces = 24;
// Walking pieces are translated by whole source pixels. Their four corners
// share the same offset, even when mirrored or letterboxed in the 3D atlas.
template<typename Emit>
void movement_mesh( int variant, int frame, bool mirror, bool atlas, Emit emit,
                    bool trim_monster = true )
{
    // Use the complete selected texture at the live endpoints. Some weighted
    // skins have pixels (hair, gear or shadows) outside the rig bounds.
    if( frame == realtime::life::collapse || frame == realtime::life::final_rise ) {
        emit( 0.f, 1.f, 0.f, 1.f );
        emit( 1.f, 1.f, 1.f, 1.f );
        emit( 1.f, 0.f, 1.f, 0.f );
        emit( 0.f, 0.f, 0.f, 0.f );
        return;
    }
    if( frame >= realtime::monster_attack::first && frame <= realtime::monster_attack::maximum &&
        ( variant <= fp3d_creature_attack::glyph || variant >= first_ultica ) ) {
        if( variant >= first_ultica && frame <= realtime::monster_attack::zombie_last &&
            movement_body( variant ).id == "mon_zombie_hulk" ) {
            fp3d_hulk_attack::mesh( variant, frame - realtime::monster_attack::first, mirror, atlas,
                                   trim_monster, emit );
            return;
        }
        fp3d_creature_attack::mesh( variant, frame, mirror, emit );
        return;
    }
    if( frame >= realtime::monster_attack::first && frame <= realtime::monster_attack::zombie_last &&
        variant >= 1 && variant <= 35 ) {
        fp3d_zombie_attack::mesh( variant, frame, mirror, emit );
        return;
    }
    if( frame >= fp3d_zombie_fall::first ) {
        if( frame <= fp3d_zombie_fall::last || realtime::life::special( frame ) ) {
            fall_mesh( variant, frame, mirror, atlas, emit, trim_monster );
            return;
        }
        frame = 0;
    }
    if( variant < first_gait ) {
        action_mesh( variant, frame, mirror, emit );
        return;
    }
    const auto &p = movement_body( variant );
    const bool ultica = variant >= first_ultica;
    const int W = p.width, H = p.height;
    const int w = p.right - p.left, h = p.bottom - p.top;
    // paint_sprite crops oversized monsters to their opaque bounds.
    // Small sprites keep the original 32px canvas and its top-left origin.
    const bool cropped = ultica && atlas && trim_monster && ( W > 32 || H > 32 );
    const bool canvas = ultica && atlas && trim_monster;
    const int side = canvas ? ( cropped ? std::max( w, h ) : 32 ) : std::max( W, H );
    const float sx = atlas ? side : W;
    const float sy = atlas ? side : H;
    const float cx = cropped ? ( p.left + p.right ) * .5f : canvas ? 16.f : W * .5f;
    const float cy = cropped ? ( p.top + p.bottom ) * .5f : canvas ? 16.f : H * .5f;
    const auto px = []( float value ) { return static_cast<int>( std::round( value ) ); };
    const auto piece = [&]( int left, int top, int right, int bottom, int dx, int dy ) {
        if( left >= right || top >= bottom ) {
            return;
        }
        if( mirror ) {
            std::swap( left, right );
            dx = -dx;
        }
        const auto point = [&]( int x, int y ) {
            const float u = std::clamp( .5f + ( mirror ? cx - x : x - cx ) / sx, 0.f, 1.f );
            const float v = std::clamp( .5f + ( y - cy ) / sy, 0.f, 1.f );
            emit( u, v, u + dx / sx, v + dy / sy );
        };
        point( left, bottom );
        point( right, bottom );
        point( right, top );
        point( left, top );
    };
    constexpr float wave[] = { 0, .383f, .707f, .924f, 1, .924f, .707f, .383f,
                               0, -.383f, -.707f, -.924f, -1, -.924f, -.707f, -.383f };
    const float s = wave[frame], c = wave[( frame + 4 ) % 16];
    const float twice = wave[( 2 * frame ) % 16];
    const float rise = std::max( 1.f, h * .065f );
    const int bob = px( rise * .65f * ( 1 - std::abs( s ) ) );
    if( !ultica && p.id == "mon_coyote_mutant_shark" ) {
        // The grinning coyote has two overlapping pairs of paws. Keep
        // the hanging jaw and the tail outside the leg masks.
        constexpr int reach[] = { 4, 3, 1, -1, -3, -4, -5, -5, -4, -3, -2, 0, 2, 3, 4, 5 };
        constexpr int lift[] = { 0, 0, 0, 0, 0, 1, 2, 3, 3, 3, 3, 3, 2, 2, 1, 1 };
        constexpr int back[] = { 0, 1, 1, 0, 0, -1, -1, 0 };
        const int y = back[frame % 8];
        const auto leg = [&]( bool hind, bool far, int phase ) {
            const int n = ( frame + phase ) % 16;
            const int root = hind ? ( far ? 11 : 7 ) : ( far ? 21 : 18 );
            const int toe = hind ? ( far ? 10 : 6 ) : ( far ? 22 : 18 );
            const int paw = ( hind ? 8 : 19 ) + reach[n] + ( far ? 1 : -1 );
            const int knee = ( root + paw ) / 2 + ( hind ? -1 : 1 );
            const int ground = H - lift[n];
            const int joint = ( 23 + y + ground ) / 2;
            const int shin = hind ? ( far ? 10 : 5 ) : ( far ? 21 : 17 );
            piece( root - 2, 22, root + 2, 26, ( knee - root ) / 2, y );
            piece( shin - 2, 25, shin + 2, 29, knee - shin, joint - 27 );
            piece( shin - 1, 26, shin + 2, 29, ( knee + paw ) / 2 - shin, ground - 31 );
            piece( toe - 2, 29, toe + 2, H, paw - toe, ground - H );
        };
        leg( true, true, 11 );
        leg( false, true, 3 );
        piece( 0, 0, W, 20, 0, y );
        piece( 3, 20, W, 23, 0, y );
        piece( 0, 20, 3, 23, px( .5f * ( s - 1 ) ), y );
        piece( 0, 23, 3, 27, px( s ) - 1, y );
        piece( 24, 23, W, 26, 0, y );
        leg( true, false, 8 );
        leg( false, false, 0 );
        return;
    }
    if( !ultica && p.id == "mon_wolf" ) {
        // Front strikes precede the hind drive by half a cycle. The far
        // paws land two frames earlier. All four paws clear the ground
        // during gathered and extended suspension (frames 5 and 13).
        constexpr int reach[] = { 5, 3, 1, -1, -3, -5, -6, -6, -5, -4, -2, 0, 2, 4, 6, 6 };
        constexpr int lift[] = { 0, 0, 0, 0, 0, 2, 3, 4, 4, 5, 5, 4, 4, 3, 2, 1 };
        constexpr int spine[] = { 1, 2, 2, 1, 0, -1, -1, 0 };
        const int y = spine[frame % 8];
        const auto leg = [&]( int phase, bool hind, bool far ) {
            const int n = ( frame + phase ) % 16;
            const int paw = ( hind ? 8 : 19 ) + reach[n];
            const int ground = 32 - lift[n];
            const int root = ( hind ? 8 : 18 ) + ( far ? 1 : -1 );
            const int knee = ( root + paw ) / 2 + ( hind ? -1 : 1 ) * ( 1 + lift[n] / 3 );
            const int joint = ( 21 + y + ground ) / 2;
            // The dark paw under the jaw belongs to the far front leg.
            // Sample it only here, never as part of the head.
            const int thigh = hind ? 7 : 18;
            const int shin = far ? ( hind ? 10 : 24 ) : hind ? 4 : 19;
            const int toe = far ? ( hind ? 10 : 25 ) : hind ? 4 : 21;
            const int sole = far ? ( hind ? 28 : 30 ) : hind ? 29 : 32;
            const int ankle = ( knee + paw ) / 2;
            piece( thigh - 3, 20, thigh + 3, 25, ( root + knee ) / 2 - thigh, y );
            piece( thigh - 2, 21, thigh + 2, 25, knee - thigh, joint - 23 );
            piece( shin - 1, sole - 4, shin + 2, sole, ankle - shin, ground - sole - 1 );
            piece( toe - ( far ? 1 : 2 ), sole - 2, toe + ( far ? 2 : 3 ), sole,
                   paw - toe, ground - sole );
        };
        leg( 10, true, true );
        leg( 2, false, true );
        const int tail = px( 2 * s );
        piece( 0, 0, 16, 8, tail, y );
        piece( 0, 8, 16, 13, tail / 2, y );
        piece( 0, 13, 22, 23, 0, y );
        leg( 8, true, false );
        leg( 0, false, false );
        piece( 22, 13, 32, 25, 0, y );
        piece( 24, 25, 32, 27, 0, y );
        return;
    }

    // Frame 0..8: plant in front, then move backwards relative to the
    // body. Frame 9..15: lift and recover forward. Never reverse phase
    // when facing left: the complete pose is mirrored by piece().
    constexpr float push[] = { 1, .75f, .5f, .25f, 0, -.25f, -.5f, -.75f,
                               -1, -.92f, -.7f, -.38f, 0, .38f, .7f, .92f };
    const auto raised = [&]( int n ) { return std::max( 0.f, -wave[n] ); };
    if( ultica && zombie_dog( p.id ) ) {
        // Forepaws catch the body, then hind paws drive it forward.
        // Extended and gathered suspension occur between contacts.
        constexpr int reach[] = { 5, 3, 1, -1, -3, -5, -6, -6, -5, -4, -2, 0, 2, 4, 5, 6 };
        constexpr int lift[] = { 0, 0, 0, 0, 0, 1, 2, 3, 4, 5, 5, 4, 3, 3, 2, 1 };
        constexpr int spine[] = { 0, 1, 1, 0, 0, -1, -1, 0 };
        const int bob_y = spine[frame % 8];
        const auto &rig = ultica_poses[variant - first_ultica];
        // The Chibi brute's near paw passes underneath the open jaw.
        const bool under_jaw = rig.silhouette == 0x81112c3fu;
        int edge = 0;
        for( int j = 0; j < rig.count; ++j ) {
            const auto &paw = rig.feet[j];
            // Keep hanging jaws, exposed viscera and tails with the torso.
            // The hulking dog's translucent ground shadow sits between its legs.
            const bool shadow = rig.silhouette == 0x37fd5e9eu && j == 1;
            // Omit the Chibi ground shading between paws from the limb mesh.
            if( j == 0 || ( !under_jaw && rig.silhouette != 0xddcd5537u ) ) {
                piece( edge, p.hip, paw.left, H, 0, shadow ? 0 : bob_y );
            }
            edge = paw.right;
            const bool hind = j < rig.count / 2;
            const bool far = rig.count == 4 && j % 2 == 1;
            const int n = ( frame + ( hind ? 8 : 0 ) + ( far ? 2 : 0 ) ) % 16;
            const int length = paw.sole - p.hip;
            const int limit = rig.reach_limit ? rig.reach_limit : 9;
            const int stride = std::clamp( px( length * .8f ), 3, limit );
            const int dx = px( stride * reach[n] / 6.f );
            const int up = std::max( -bob_y, px( length * lift[n] * .09f ) );
            // Follow the hip at the top and keep the foot intact at the bottom.
            const int bands = std::min( 5, length );
            for( int k = 0; k < bands; ++k ) {
                const float f = static_cast<float>( k ) / std::max( 1, bands - 1 );
                const int top = p.hip + length * k / bands;
                const int bottom = p.hip + length * ( k + 1 ) / bands + ( k + 1 < bands ? 1 : 0 );
                const int bend = px( ( hind ? -1.f : 1.f ) * up * f * ( 1 - f ) );
                const int right = under_jaw && !hind && top >= 26 ? 27 : paw.right;
                piece( paw.left, top, right, bottom, px( dx * f ) + bend,
                       px( std::min( 0, bob_y ) * ( 1 - f ) - up * f ) );
            }
        }
        if( under_jaw ) {
            piece( edge, p.hip, W, 26, 0, bob_y );
            piece( 27, 26, W, H, 0, bob_y );
        } else {
            piece( edge, p.hip, W, H, 0, bob_y );
        }
        piece( 0, 0, W, p.hip, 0, bob_y );
        return;
    }
    if( ultica && p.hip ) {
        const auto &rig = ultica_poses[variant - first_ultica];
        const bool four = p.motion == gait::trot || p.motion == gait::scuttle;
        const bool run = p.motion == gait::bound || p.id == "mon_wolf";
        const bool heavy = p.motion == gait::march;
        const int beat = frame % 8;
        constexpr int stomp[] = { 1, 3, 2, 1, 1, 0, 0, 0 };
        const int drop = heavy ? std::min( stomp[beat], h / 18 + 1 ) :
                         run ? ( beat < 3 ? 2 : beat > 4 ? 0 : 1 ) : ( beat < 3 ? 1 : 0 );
        const int lean = px( c * ( heavy ? 1.5f : .75f ) );
        // Support moves back, recovery moves forward. Diagonal pairs
        // alternate in a trot, with staggered contacts in the gallop.
        constexpr int gallop[] = { 4, 3, 1, -1, -3, -4, -5, -5, -4, -3, -2, 0, 2, 3, 4, 5 };
        constexpr int flight[] = { 0, 0, 0, 0, 0, 1, 2, 3, 4, 4, 4, 3, 3, 2, 1, 1 };
        const int legs = std::min<int>( 4, rig.count );
        // For crossed or very narrow legs, keep the thigh outlines
        // together and move only the feet below a verified ankle row.
        if( rig.ankle ) {
            for( int j = 0; j < rig.count; ++j ) {
                const auto &leg = rig.feet[j];
                const int phase = legs == 4 ? ( j == 0 || j == 3 ? 0 : 8 ) : ( j % 2 ) * 8;
                const int n = ( frame + phase ) % 16;
                const int stride = px( push[n] * rig.reach_limit );
                piece( leg.left, rig.ankle, leg.right, leg.sole, lean + stride, -px( raised( n ) ) );
            }
            piece( 0, 0, W, rig.ankle, lean, std::min( drop, 1 ) );
            return;
        }
        for( int j = 0; j < rig.count; ++j ) {
            const auto &leg = rig.feet[j];
            const int length = leg.sole - p.hip;
            if( j >= legs || length < 2 ) {
                // Tail or muzzle below the hip line.
                piece( leg.left, p.hip, leg.right, leg.sole, lean, drop );
                continue;
            }
            const int phase = legs == 4 ? ( run ? ( j < 2 ? 8 : 0 ) + j % 2 * 3 :
                                            ( j == 0 || j == 3 ? 0 : 8 ) ) : ( j % 2 ) * 8;
            const int n = ( frame + phase ) % 16;
            const int bands = std::min( 5, std::max( 2, length - 1 ) );
            const int reach = std::clamp( px( length * ( run ? .65f : four ? .40f : .32f ) ), 1, bands );
            const int stride = rig.reach_limit ? std::min<int>( reach, rig.reach_limit ) : reach;
            const int dx = px( stride * ( run ? gallop[n] * .2f : push[n] ) );
            const int up = std::min( std::min( stride, length / 2 ), px( length * ( run ? flight[n] * .09f :
                                     raised( n ) * ( heavy ? .25f : .30f ) ) ) );
            // Place the knee between the moving hip and the planted paw.
            // Rigid bands overlap vertically when the leg folds.
            for( int k = 0; k < bands; ++k ) {
                const float f = static_cast<float>( k ) / ( bands - 1 );
                const int top = p.hip + k * length / bands;
                const int bottom = p.hip + ( k + 1 ) * length / bands;
                const int bend = px( ( four && j < legs / 2 ? -1.f : 1.f ) * up * f * ( 1 - f ) );
                piece( leg.left, top, leg.right, bottom, px( lean + ( dx - lean ) * f ) + bend,
                       -px( up * f ) );
            }
        }
        if( rig.arm ) {
            const int swing = px( ( run ? 2.f : 1.f ) * c );
            piece( rig.arm, rig.elbow, W, rig.wrist, lean + swing, drop - px( std::abs( s ) ) );
            piece( rig.arm, rig.wrist, W, p.hip, lean, drop );
            piece( 0, 0, W, rig.elbow, lean, drop );
            piece( 0, rig.elbow, rig.arm, p.hip, lean, drop );
        } else {
            piece( 0, 0, W, p.hip, lean, drop );
        }
        return;
    }
    if( !ultica && p.id == "mon_zombull" ) {
        // The two diagonal black silhouettes belong to the long legs.
        // Keep each with its hoof, including the shadow behind the shin.
        constexpr int reach[] = { 4, 3, 2, 1, 0, -1, -2, -3, -4, -4, -3, -2, 0, 2, 3, 4 };
        constexpr int lift[] = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 2, 3, 3, 3, 2, 1 };
        const auto leg = [&]( int l, int r, int n ) {
            const int dx = reach[n], up = lift[n];
            piece( l, 58, r, 62, px( dx * .33f ), 0 );
            piece( l, 62, r, 65, px( dx * .75f ), -2 * up / 3 );
            piece( l, 65, r, H, dx, -up );
        };
        const int opposite = ( frame + 8 ) % 16;
        // The dark belly behind the moving thighs closes the hip seams.
        piece( 27, 59, 33, 64, -17, -1 );
        piece( 27, 59, 33, 64, -9, -1 );
        piece( 27, 59, 33, 64, 1, -1 );
        piece( 3, 57, 7, 64, 28 + reach[opposite], 3 - lift[opposite] );
        piece( 3, 57, 7, 64, 34 + reach[opposite], 5 - lift[opposite] );
        leg( 14, 21, opposite );
        leg( 32, W, opposite );
        leg( 0, 14, frame );
        leg( 21, 32, frame );
        // Settle one pixel onto each planted diagonal pair. The tail
        // lags the hips by two frames, with the tuft moving furthest.
        const int sway = px( .75f * s );
        const int drop = frame % 8 < 3 ? 1 : 0;
        const int flick = px( 2 * wave[( frame + 14 ) % 16] ) - 2;
        constexpr int tail[] = { 39, 42, 45, 47, 52 };
        for( int j = 0; j < 4; ++j ) {
            piece( 0, tail[j], 7, tail[j + 1],
                   sway + px( flick * ( j + 1 ) * .25f ), drop );
        }
        piece( 0, 0, W, 39, sway, drop );
        piece( 7, 39, W, 52, sway, drop );
        piece( 0, 52, W, 58, sway, drop );
        return;
    }
    if( !ultica && ( p.id == "mon_feral_sailor_lug_wrench" || p.id == "mon_feral_sailor_wrench" ) ) {
        // Both sailors share boots at x=5..11 and 14..21. The wrench
        // hangs below the waist, outside the leg contours.
        constexpr int lift[] = { 0, 1, 2, 2, 3, 3, 2, 1, 0, 1, 2, 3, 4, 3, 2, 1 };
        const int beat = frame % 8;
        const int sway = px( wave[( frame + 3 ) % 16] );
        const int drop = beat < 2 || frame == 2 ? 1 : 0;
        const int travel = 5 - ( 10 * beat + 4 ) / 8;
        const auto boot = [&]( int offset, int up, bool leading ) {
            if( leading ) {
                piece( 14, 24, 23, H, offset - 5, -up );
            } else {
                piece( 0, 24, 14, H, offset + 5, -up );
            }
        };
        boot( travel, 0, beat < 4 );
        boot( -travel, lift[frame], beat >= 4 );
        piece( 0, 0, W, 24, sway, drop );
        piece( 23, 24, W, H, sway, drop );
        return;
    }
    if( p.hip ) {
        const bool four = p.motion == gait::trot;
        const bool heavy = p.motion == gait::march;
        const int length = p.bottom - p.hip;
        const bool hulk = p.id == "mon_zombie_hulk" || p.id == "mon_zombie_hulk_dusted" ||
                          p.id == "mon_zombie_hulk_fungal" || p.id == "mon_zombie_hulk_fungalize";
        if( hulk ) {
            // The lowered fingers cross the rear thigh. Draw the trousers
            // behind them, then trace the hand independently of both knees.
            constexpr int shoulders[] = { 1, 4, 3, 2, 1, 0, 0, 0 };
            constexpr int lift[] = { 0, 1, 2, 3, 4, 4, 3, 2 };
            constexpr int stride[] = { 0, 2, 4, 7, 9, 7, 4, 2 };
            const int beat = frame % 8;
            const int sway = px( 2 * wave[( frame + 3 ) % 16] );
            const int drop = shoulders[beat];
            const int rear = stride[beat];
            const int front = -stride[beat];
            const int back_up = beat < 4 ? lift[beat] : 0;
            const int front_up = beat < 4 ? 0 : lift[beat];
            // Fill the part hidden by the palm with matching trouser pixels.
            piece( 20, 68, 27, 71, rear + 2, -6 - back_up );
            piece( 34, 64, 40, 67, front - 5, -2 - front_up );
            piece( 34, 64, 40, 67, -7, -4 );
            piece( 34, 64, 39, 68, std::min( rear, 4 ) - 9, -back_up );
            piece( 20, 68, 27, 71, rear + 1, -3 - back_up );
            piece( 13, 68, 29, H, rear, -back_up );
            piece( 30, 60, 46, 62, front, -front_up );
            piece( 33, 62, 46, 65, front, -front_up );
            piece( 30, 65, 46, H, front, -front_up );
            piece( 0, 0, W, 60, sway, drop );
            piece( 0, 60, 30, 62, sway, drop );
            piece( 0, 62, 33, 65, sway, drop );
            piece( 22, 65, 30, 67, sway, drop );
            piece( 22, 67, 29, 68, sway, drop );
            return;
        }
        const float amplitude = length * ( four ? .58f : heavy ? .56f : .68f );
        const int bounce = px( length * ( heavy ? .09f : .14f ) * ( 1 - std::abs( s ) ) );
        const int middle = ( p.top + p.hip ) / 2;
        const int sway = px( length * .12f * push[frame] );
        piece( 0, 0, W, middle, sway, bounce );
        piece( 0, middle, W, p.hip, 0, bounce );
        for( bool back : { false, true } ) {
            const int n = ( frame + ( back ? 8 : 0 ) ) % 16;
            const int rest = back ? p.back : p.front;
            const float centre = four ? rest : ( p.back + p.front ) * .5f;
            const int dx = px( centre + amplitude * push[n] ) - rest;
            const int dy = -px( length * ( heavy ? .24f : .34f ) * raised( n ) );
            const int bend = px( ( four && back ? -1.f : 1.f ) * length * .19f * raised( n ) );
            const int l = back ? 0 : p.split, r = back ? p.split : W;
            const int bands = std::min( 9, length );
            // Shift full rows through the knee. During lift neighbouring
            // rows can overlap, but never leave a gap or rescale the shoe.
            for( int j = 0; j < bands; ++j ) {
                const float f = static_cast<float>( j ) / ( bands - 1 );
                const int offset = px( dx * f + bend * 4 * f * ( 1 - f ) );
                const int y = p.hip + j * length / bands;
                const int end = j + 1 == bands ? H : p.hip + ( j + 1 ) * length / bands;
                piece( l, y, r, end, offset, px( dy * f ) );
            }
        }
        return;
    }

    // When the feet overlap in the source, keep the entire body intact.
    // Stagger the visible lower strips instead of pulling the silhouette.
    switch( p.motion ) {
        case gait::stride:
        case gait::bound:
        case gait::march:
        case gait::waddle:
        case gait::trot:
        case gait::scuttle: {
            const bool many = p.motion == gait::scuttle;
            const int legs = many ? 4 : 2;
            const int hip = p.bottom - std::max( 1, h / 5 );
            const int shift = px( .75f * c );
            piece( 0, 0, W, hip, shift, std::max( 1, bob ) );
            for( int j = 0; j < legs; ++j ) {
                const int n = ( frame + 8 * ( j % 2 ) ) % 16;
                const int l = j == 0 ? 0 : p.left + w * j / legs;
                const int r = j == legs - 1 ? W : p.left + w * ( j + 1 ) / legs;
                piece( l, hip, r, H, px( push[n] ), -px( raised( n ) ) );
            }
            break;
        }
        case gait::hop:
            piece( 0, 0, W, H, -px( rise * c ), -px( 3 * rise * std::max( 0.f, s ) ) );
            break;
        case gait::swim:
        case gait::slither:
        case gait::flap: {
            for( int j = 0; j < 8; ++j ) {
                const int l = j == 0 ? 0 : p.left + w * j / 8;
                const int r = j == 7 ? W : p.left + w * ( j + 1 ) / 8;
                const float phase = wave[( frame + j * 2 ) % 16];
                const float dy = p.motion == gait::flap ? rise * ( s - 1 + std::abs( j - 3.5f ) * c * .45f ) :
                                 p.motion == gait::slither ? rise * ( phase - 1 ) :
                                 std::max( rise, w * .065f ) * phase * ( 1.5f - j * .15f );
                piece( l, 0, r, H, 0, px( dy ) );
            }
            break;
        }
        case gait::hover:
            piece( 0, 0, W, H, px( rise * .6f * c ), px( rise * ( s - 1 ) ) );
            break;
        case gait::skitter:
            // Thin antennae and single-pixel legs cannot be separated safely.
            piece( 0, 0, W, H, px( 1.25f * twice ), -px( std::abs( c ) ) );
            break;
        case gait::roll:
            piece( 0, 0, W, H, 0, -px( std::max( 1.f, rise * .4f ) * std::abs( twice ) ) );
            break;
        case gait::ooze:
        case gait::pulse:
            for( int j = 0; j < 6; ++j ) {
                const int t = j == 0 ? 0 : p.top + h * j / 6;
                const int b = j == 5 ? H : p.top + h * ( j + 1 ) / 6;
                piece( 0, t, W, b, px( rise * wave[( frame + j * 2 ) % 16] ),
                       p.motion == gait::ooze ? 0 : px( rise * ( s - 1 ) ) );
            }
            break;
    }
}
} // namespace fp3d_creature_walk
