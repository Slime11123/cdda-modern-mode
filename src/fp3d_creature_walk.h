#pragma once
#ifndef CATA_SRC_FP3D_CREATURE_WALK_H
#define CATA_SRC_FP3D_CREATURE_WALK_H

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <unordered_map>
#include <string_view>
#include <iterator>

namespace fp3d_creature_walk
{
// Coordinates in the original 32px tile. Y grows down. Sole X is relative
// to the pelvis. Frames 0-7 swing the near leg, 8-15 drag the far leg.
struct pose {
    int bob, lean, left_hand_y, right_hand_y;
    float near_x;
    int near_lift;
    float far_x;
    int far_lift;
};
inline constexpr pose cycle[] = {
    {  0, -1,  2, -1, -6,    0,  6,    0 },
    {  1,  0,  1, -1, -5.5f, 1,  4.5f, 0 },
    {  1,  0,  1,  0, -4.2f, 2,  3,    0 },
    {  1,  1,  0,  1, -2.3f, 3,  1.5f, 0 },
    {  0,  1, -1,  1,  0,    3,  0,    0 },
    { -1,  1, -1,  2,  2.3f, 3, -1.5f, 0 },
    { -1,  1, -2,  2,  4.2f, 2, -3,    0 },
    { -1,  1, -2,  2,  5.5f, 1, -4.5f, 0 },
    { -1,  1, -2,  1,  6,    0, -6,    0 },
    {  0,  0, -1,  1,  4.5f, 0, -5.5f, 0 },
    {  0,  0, -1,  0,  3,    0, -4.2f, 1 },
    {  1, -1,  0, -1,  1.5f, 0, -2.3f, 1 },
    {  0, -1,  1, -1,  0,    0,  0,    1 },
    {  0, -1,  1, -2, -1.5f, 0,  2.3f, 1 },
    {  0, -1,  2, -2, -3,    0,  4.2f, 1 },
    {  0, -1,  2, -2, -4.5f, 0,  5.5f, 0 }
};

struct rig {
    int split = 16;
    int hem = 22;
    int near_sole = 10;
    int far_sole = 22;
    float stride = 1.f;
};

// Sorted allowlist of upright and crawling UndeadPeople zombies. A zero
// stride denotes an arm pull. Indices 1..35 retain the original zombie art.
struct zombie_profile {
    std::string_view id;
    rig body;
};
inline constexpr zombie_profile profiles[] = {
    { "mon_zombie_acidic", { 16, 22, 10, 22, .86f } },
    { "mon_zombie_acidic_dusted", { 16, 22, 10, 22, .86f } },
    { "mon_zombie_acidic_fungalize", { 16, 22, 10, 22, .86f } },
    { "mon_zombie_anklebiter", { 15, 26, 10, 21, .64f } },
    { "mon_zombie_biter", { 11, 22, 5, 16, .86f } },
    { "mon_zombie_brainless", { 16, 22, 10, 22, .86f } },
    { "mon_zombie_bruiser", { 16, 24, 11, 22, .7f } },
    { "mon_zombie_brute", { 10, 24, 5, 15, .7f } },
    { "mon_zombie_brute_dusted", { 10, 24, 5, 15, .7f } },
    { "mon_zombie_brute_fungal", { 10, 24, 5, 15, .7f } },
    { "mon_zombie_brute_fungalize", { 10, 24, 5, 15, .7f } },
    { "mon_zombie_brute_grappler", { 10, 24, 5, 15, .7f } },
    { "mon_zombie_brute_ninja", { 10, 24, 5, 15, .7f } },
    { "mon_zombie_child", { 16, 26, 11, 22, .64f } },
    { "mon_zombie_child_dusted", { 16, 26, 11, 22, .64f } },
    { "mon_zombie_child_fungalize", { 16, 26, 11, 22, .64f } },
    { "mon_zombie_child_fungus", { 17, 26, 11, 23, .64f } },
    { "mon_zombie_child_scorched", { 16, 26, 10, 22, .64f } },
    { "mon_zombie_cop", { 14, 22, 9, 18, .86f } },
    { "mon_zombie_crawler", { 16, 22, 10, 22, 0.f } },
    { "mon_zombie_crawler_dusted", { 16, 22, 10, 22, 0.f } },
    { "mon_zombie_crawler_fungal", { 16, 22, 10, 22, 0.f } },
    { "mon_zombie_crawler_fungalize", { 16, 22, 10, 22, 0.f } },
    { "mon_zombie_dusted", { 16, 22, 10, 22, .86f } },
    { "mon_zombie_ears", { 16, 22, 10, 22, .86f } },
    { "mon_zombie_fat", { 15, 24, 9, 21, .7f } },
    { "mon_zombie_fat_dusted", { 15, 24, 9, 21, .7f } },
    { "mon_zombie_fat_fungalize", { 15, 24, 9, 21, .7f } },
    { "mon_zombie_fat_fungus", { 16, 24, 10, 22, .7f } },
    { "mon_zombie_fiend", { 16, 22, 10, 22, .86f } },
    { "mon_zombie_fiend_rust", { 16, 22, 10, 22, .86f } },
    { "mon_zombie_fireman", { 18, 22, 13, 22, .86f } },
    { "mon_zombie_fireproof_brute", { 12, 24, 7, 17, .7f } },
    { "mon_zombie_fireproof_grappler", { 15, 22, 7, 22, .86f } },
    { "mon_zombie_fungalize", { 16, 22, 10, 22, .86f } },
    { "mon_zombie_fungus", { 14, 22, 8, 20, .86f } },
    { "mon_zombie_fungus_acidic", { 14, 22, 8, 20, .86f } },
    { "mon_zombie_gasbag", { 16, 24, 11, 22, .7f } },
    { "mon_zombie_gasbag_fungus", { 16, 24, 11, 22, .7f } },
    { "mon_zombie_grabber", { 14, 22, 9, 19, .86f } },
    { "mon_zombie_grappler", { 14, 22, 6, 21, .86f } },
    { "mon_zombie_hammer_hands", { 11, 24, 6, 16, .7f } },
    { "mon_zombie_hazmat", { 14, 22, 8, 19, .86f } },
    { "mon_zombie_kevlar_0", { 10, 24, 5, 15, .7f } },
    { "mon_zombie_kevlar_1", { 11, 24, 6, 16, .7f } },
    { "mon_zombie_labsecurity", { 11, 22, 6, 17, .86f } },
    { "mon_zombie_lashing", { 15, 22, 9, 21, .86f } },
    { "mon_zombie_marine", { 14, 22, 9, 19, .86f } },
    { "mon_zombie_marine_upgrade", { 12, 22, 5, 17, .86f } },
    { "mon_zombie_master", { 13, 22, 8, 19, .86f } },
    { "mon_zombie_medical", { 15, 24, 10, 19, .86f } },
    { "mon_zombie_medical_acidic", { 15, 24, 10, 19, .86f } },
    { "mon_zombie_medical_brute", { 10, 24, 5, 15, .7f } },
    { "mon_zombie_medical_regenerating", { 15, 24, 10, 19, .86f } },
    { "mon_zombie_milbase_personnel", { 15, 22, 10, 20, .86f } },
    { "mon_zombie_military_pilot", { 15, 22, 10, 20, .86f } },
    { "mon_zombie_miner", { 16, 22, 10, 22, .86f } },
    { "mon_zombie_necro", { 15, 24, 9, 21, .86f } },
    { "mon_zombie_necro_boomer", { 16, 22, 11, 22, .86f } },
    { "mon_zombie_ocular", { 16, 22, 10, 22, .86f } },
    { "mon_zombie_prisoner", { 16, 22, 10, 22, .86f } },
    { "mon_zombie_prisoner_brute", { 10, 24, 5, 15, .7f } },
    { "mon_zombie_prisoner_fat", { 15, 24, 9, 21, .7f } },
    { "mon_zombie_prisoner_tough", { 16, 24, 10, 22, .7f } },
    { "mon_zombie_reenactor", { 16, 22, 10, 22, .86f } },
    { "mon_zombie_regenerating", { 16, 22, 10, 22, .86f } },
    { "mon_zombie_relax_gasbag", { 16, 24, 11, 22, .7f } },
    { "mon_zombie_resort_bouncer", { 11, 22, 6, 17, .86f } },
    { "mon_zombie_resort_dancer", { 15, 22, 10, 21, .86f } },
    { "mon_zombie_resort_staff", { 15, 22, 9, 22, .86f } },
    { "mon_zombie_rot", { 21, 22, 16, 25, .86f } },
    { "mon_zombie_rot_dusted", { 21, 22, 16, 25, .86f } },
    { "mon_zombie_rot_fungal", { 21, 22, 16, 25, .86f } },
    { "mon_zombie_rot_fungalize", { 21, 22, 16, 25, .86f } },
    { "mon_zombie_runner", { 9, 22, 3, 17, 1.05f } },
    { "mon_zombie_runner_dusted", { 9, 22, 3, 17, 1.05f } },
    { "mon_zombie_runner_fungalize", { 9, 22, 3, 17, 1.05f } },
    { "mon_zombie_rust", { 16, 22, 10, 22, .86f } },
    { "mon_zombie_sailor", { 14, 22, 9, 19, .86f } },
    { "mon_zombie_scientist", { 15, 24, 9, 21, .86f } },
    { "mon_zombie_scorched", { 16, 22, 10, 22, .86f } },
    { "mon_zombie_scorched_brute", { 10, 24, 5, 15, .7f } },
    { "mon_zombie_scorched_lasher", { 14, 22, 6, 21, .86f } },
    { "mon_zombie_scorched_rust", { 16, 22, 10, 22, .86f } },
    { "mon_zombie_screecher", { 19, 22, 14, 25, .86f } },
    { "mon_zombie_shady", { 15, 22, 9, 22, .86f } },
    { "mon_zombie_shell", { 16, 22, 10, 22, .86f } },
    { "mon_zombie_shrieker", { 19, 22, 13, 25, .86f } },
    { "mon_zombie_shriekling", { 16, 26, 11, 22, .64f } },
    { "mon_zombie_skull", { 16, 22, 10, 22, .86f } },
    { "mon_zombie_smoker", { 16, 22, 10, 21, .86f } },
    { "mon_zombie_smoker_dusted", { 16, 22, 10, 21, .86f } },
    { "mon_zombie_smoker_fungalize", { 16, 22, 10, 21, .86f } },
    { "mon_zombie_smoker_fungus", { 16, 22, 10, 21, .86f } },
    { "mon_zombie_snotgobbler", { 16, 22, 12, 20, .86f } },
    { "mon_zombie_soldier", { 15, 22, 10, 20, .86f } },
    { "mon_zombie_soldier_acid_1", { 14, 22, 9, 19, .86f } },
    { "mon_zombie_soldier_acid_2", { 15, 22, 10, 20, .86f } },
    { "mon_zombie_spitter", { 11, 22, 6, 15, .86f } },
    { "mon_zombie_survivor", { 18, 22, 14, 21, .86f } },
    { "mon_zombie_survivor_elite", { 15, 22, 10, 21, .86f } },
    { "mon_zombie_swat", { 13, 22, 8, 18, .86f } },
    { "mon_zombie_swimmer", { 15, 22, 10, 21, .86f } },
    { "mon_zombie_swimmer_base", { 15, 22, 10, 21, .86f } },
    { "mon_zombie_tear_gasbag", { 16, 24, 11, 22, .7f } },
    { "mon_zombie_technician", { 16, 22, 10, 22, .86f } },
    { "mon_zombie_thorny", { 14, 22, 11, 21, .86f } },
    { "mon_zombie_tough", { 16, 24, 11, 22, .7f } },
    { "mon_zombie_tough_dusted", { 16, 24, 11, 22, .7f } },
    { "mon_zombie_tough_fungal", { 16, 24, 10, 22, .7f } },
    { "mon_zombie_tough_fungalize", { 16, 24, 11, 22, .7f } },
    { "mon_zombie_waif", { 14, 26, 10, 19, .64f } },
    { "mon_zombie_wretched", { 16, 22, 10, 22, .86f } },
};
inline constexpr int first_profile = 36;
inline int profile_for( std::string_view id )
{
    if( id == "mon_zombie" ) {
        return 1;
    }
    const auto it = std::lower_bound( std::begin( profiles ), std::end( profiles ), id,
    []( const zombie_profile &p, std::string_view name ) {
        return p.id < name;
    } );
    return it != std::end( profiles ) && it->id == id ?
           first_profile + static_cast<int>( it - profiles ) : 0;
}

inline rig anchors( int variant )
{
    if( variant >= first_profile ) {
        return profiles[variant - first_profile].body;
    }
    switch( variant ) {
        case 6:
        case 9:
        case 25:
            return { 16, 29 };
        case 22:
            return { 16, 28 };
        case 12:
        case 28:
        case 31:
        case 35:
            return { 16, 27 };
        case 15:
            return { 14, 25, 10, 17, .68f };
        default:
            return {};
    }
}

// Emit the same UV/position at both sides of each shoulder seam. The
// skirt stays in one piece. Both legs meet the same edge at the hem.
template<typename Emit>
void mesh( int variant, int frame, bool mirror, Emit emit )
{
    const rig a = anchors( variant );
    const pose &p = cycle[frame];
    const auto point = [&]( float x, float y, float dx, float dy ) {
        emit( ( mirror ? 32 - x : x ) / 32.f, y / 32.f,
              ( mirror ? 32 - x - dx : x + dx ) / 32.f, ( y + dy ) / 32.f );
    };
    const auto patch = [&]( float l, float r, float t, float b, auto vertex ) {
        if( mirror ) {
            std::swap( l, r );
        }
        vertex( l, b );
        vertex( r, b );
        vertex( r, t );
        vertex( l, t );
    };
    if( a.stride == 0.f ) {
        // The pelvis trails the shoulders. Keep the belly on the ground.
        for( int col = 0; col < 4; ++col ) {
            for( int row = 0; row < 3; ++row ) {
                patch( col * 8, col * 8 + 8, row * 10, row == 2 ? 32 : row * 10 + 10,
                [&]( float x, float y ) {
                    const float pull = cycle[( frame + 12 + static_cast<int>( x / 8 ) ) % 16].near_x;
                    point( x, y, pull * ( x >= 24 && y == 32 ? -.38f : .24f ),
                           y == 32 ? 0.f : p.bob * x / 24.f );
                } );
            }
        }
        return;
    }
    constexpr int shoulder_l = 12, shoulder_r = 19;
    const int columns[] = { 0, shoulder_l, shoulder_r, 32 };
    const int rows[] = { 0, 10, 14, 18, 22 };
    for( int i = 0; i < 3; ++i ) {
        for( int j = 0; j < 4; ++j ) {
            patch( columns[i], columns[i + 1], rows[j], rows[j + 1], [&]( float x, float y ) {
                const float arm = x == 0 ? p.left_hand_y : x == 32 ? p.right_hand_y : 0;
                point( x, y, p.lean * std::min( 1.f, ( 22 - y ) / 10 ),
                       p.bob + ( y == 14 || y == 18 ? arm : 0 ) );
            } );
        }
    }
    const float hem_y = std::min( 28.f, static_cast<float>( a.hem + p.bob ) );
    if( a.hem > 22 ) {
        patch( 0, 32, 22, a.hem, [&]( float x, float y ) {
            point( x, y, 0, y == 22 ? p.bob : hem_y - y );
        } );
    }
    for( bool front : { true, false } ) {
        const float dx = a.split + a.stride * ( front ? p.near_x : p.far_x ) -
                         ( front ? a.near_sole : a.far_sole );
        const int lift = front ? p.near_lift : p.far_lift;
        const float sole_y = 32 - std::min<float>( lift, ( 32 - hem_y ) * .5f );
        for( int j = 0; j < 4; ++j ) {
            const float step = ( 32 - a.hem ) / 4.f;
            patch( front ? 0 : a.split, front ? a.split : 32,
                   a.hem + j * step, a.hem + ( j + 1 ) * step, [&]( float x, float y ) {
                const float f = ( y - a.hem ) / ( 32 - a.hem );
                const float knee = ( lift + .5f ) * 4 * f * ( 1 - f );
                point( x, y, dx * f + knee, hem_y + f * ( sole_y - hem_y ) - y );
            } );
        }
    }
}

class tracker
{
    struct state {
        double x, y;
        int z;
        std::uint64_t seen, moved;
        double phase;
        int landing;
    };
    std::unordered_map<std::uint64_t, state> actors;
    std::uint64_t swept = 0;
    public:
        void reset() {
            actors.clear();
            swept = 0;
        }
        int update( std::uint64_t id, double x, double y, int z, std::uint64_t now, float rate = 1.f ) {
            if( now - swept >= 1000 ) {
                for( auto it = actors.begin(); it != actors.end(); ) {
                    if( now - it->second.seen > 1500 ) {
                        it = actors.erase( it );
                    } else {
                        ++it;
                    }
                }
                swept = now;
            }
            auto &s = actors[id];
            const double distance = std::max( std::abs( x - s.x ), std::abs( y - s.y ) );
            if( !s.seen || now - s.seen > 1000 || s.z != z || distance > 1.5 ) {
                s = { x, y, z, now, 0, 0., 0 };
                return -1;
            }
            // Integrate per-actor time so speed effects never jump to a
            // different point in the stride. One normal frame lasts 100 ms.
            const auto elapsed = now - s.seen;
            s.seen = now;
            if( s.moved ) {
                s.phase += elapsed * std::max( 0.f, rate ) / 100.0;
            }
            if( distance > .001 && rate > 0 ) {
                if( !s.moved || now - s.moved > 800 ) {
                    s.phase = 0.;
                }
                s.x = x;
                s.y = y;
                s.moved = now;
                s.landing = ( static_cast<int>( s.phase / 8 ) + 1 ) * 8;
            }
            if( !s.moved || rate <= 0 || now - s.moved > 800 ||
                ( now - s.moved > 120 && s.phase >= s.landing ) ) {
                s.moved = 0;
                return -1;
            }
            return static_cast<int>( s.phase ) % 16;
        }
};
} // namespace fp3d_creature_walk
#endif
