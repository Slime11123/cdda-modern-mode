#pragma once
#ifndef CATA_SRC_FP3D_ULTICA_WALK_H
#define CATA_SRC_FP3D_ULTICA_WALK_H

#include "fp3d_creature_gaits.h"

#include <memory>

namespace fp3d_creature_walk
{
struct ultica_foot {
    unsigned char left, right, sole;
};

struct ultica_pose {
    gait_profile body;
    uint32_t silhouette;
    unsigned char arm, elbow, wrist, count;
    ultica_foot feet[5];
    // Narrow feet may need a shorter stride to keep the ankle connected.
    unsigned char reach_limit = 0;
    unsigned char ankle = 0;
};

// Equal silhouettes of the same species share a rig across all three packs.
// The cell index, palette, weights and layer order belong to the live tileset.
inline constexpr ultica_pose ultica_poses[] = {
#include "fp3d_ultica_poses.inc"
};
inline constexpr int first_ultica = first_gait + std::size( gaits );

inline bool is_ultica( std::string_view pack )
{
    return pack == "UltimateCataclysm" || pack == "Alternative Ultica" || pack == "Chibi_Ultica";
}

inline bool supports_falls( std::string_view pack )
{
    return pack == "UNDEAD_PEOPLE_BASE" || is_ultica( pack );
}

inline bool zombie_dog( std::string_view id )
{
    return id.substr( 0, 14 ) == "mon_dog_zombie" || id.substr( 0, 14 ) == "mon_zombie_dog";
}

inline bool uses_silhouette( std::string_view pack, std::string_view id )
{
    return is_ultica( pack ) || ( pack == "UNDEAD_PEOPLE_BASE" && zombie_dog( id ) );
}

inline int ultica_species( std::string_view id )
{
    const auto it = std::lower_bound( std::begin( ultica_poses ), std::end( ultica_poses ), id,
    []( const ultica_pose &p, std::string_view key ) {
        return p.body.id < key;
    } );
    return it != std::end( ultica_poses ) && it->body.id == id ?
           first_ultica + static_cast<int>( it - ultica_poses ) : 0;
}

// Match the actual weighted foreground once per atlas cell. The loader's
// CPU alpha mask uses alpha >= 32 and excludes the colour key.
template<typename Set>
int ultica_art( const std::shared_ptr<const Set> &set, int species, int index )
{
    if( species < first_ultica || index < 0 ) {
        return 0;
    }
    static thread_local std::weak_ptr<const Set> owner;
    static thread_local std::unordered_map<int, uint32_t> masks;
    if( owner.owner_before( set ) || set.owner_before( owner ) ) {
        masks.clear();
        owner = set;
    }
    const auto *art = set->get_tile( index );
    if( !art ) {
        return 0;
    }
    const auto [w, h] = art->dimension();
    auto [entry, inserted] = masks.try_emplace( index, 0 );
    if( inserted ) {
        uint32_t hash = uint32_t( w ) * 65536u + h;
        for( int y = 0; y < h; ++y ) {
            for( int x = 0; x < w; ++x ) {
                hash = ( hash ^ art->opaque( ( x + .5f ) / w, ( y + .5f ) / h ) ) * 16777619u;
            }
        }
        entry->second = hash;
    }
    const auto *first = ultica_poses + ( species - first_ultica );
    for( auto it = first; it != std::end( ultica_poses ) && it->body.id == first->body.id; ++it ) {
        if( it->silhouette == entry->second && it->body.width == w && it->body.height == h ) {
            return first_ultica + static_cast<int>( it - ultica_poses );
        }
    }
    return 0;
}

// An unmatched foreground still gets a full-canvas collapse, never another skin's limbs.
template<typename Set>
int fall_art( const std::shared_ptr<const Set> &set, int profile, int index )
{
    if( profile < first_ultica ) {
        return profile;
    }
    const int pose = ultica_art( set, profile, index );
    return pose ? pose : -1;
}

inline const gait_profile &movement_body( int variant )
{
    return variant >= first_ultica ? ultica_poses[variant - first_ultica].body :
           gaits[variant - first_gait];
}
} // namespace fp3d_creature_walk
#endif
