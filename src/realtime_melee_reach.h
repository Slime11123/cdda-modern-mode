#pragma once
#ifndef CATA_SRC_REALTIME_MELEE_REACH_H
#define CATA_SRC_REALTIME_MELEE_REACH_H

#include <string_view>

namespace realtime
{

struct melee_reach_profile {
    double max_distance;
    double half_angle_degrees;
};

inline constexpr double close_melee_distance = 1.30;

// Keep the ordinary close arc when a reach weapon is lowered.
inline constexpr melee_reach_profile polearm_attack( int range, bool braced )
{
    return braced ? melee_reach_profile{ range + 0.30, 12.0 } :
           melee_reach_profile{ close_melee_distance, 45.0 };
}

// Continuous, center-to-center tile distances. Only the realtime controller calls this.
inline constexpr melee_reach_profile melee_reach_for( std::string_view type, int native_reach )
{
    if( native_reach > 1 ) {
        return polearm_attack( native_reach, true );
    }
    struct row {
        std::string_view id;
        melee_reach_profile profile;
    };
    const row overrides[] = {
        { "q_staff", { 1.50, 45.0 } },
        { "bo", { 1.50, 45.0 } },
        { "i_staff", { 1.50, 45.0 } },
        { "lc_steel_staff", { 1.50, 45.0 } },
        { "mc_steel_staff", { 1.50, 45.0 } },
        { "hc_steel_staff", { 1.50, 45.0 } },
        { "ch_steel_staff", { 1.50, 45.0 } },
        { "qt_steel_staff", { 1.50, 45.0 } },
        { "staff_pipe", { 1.50, 45.0 } },
        { "shock_staff", { 1.50, 45.0 } },
        { "longsword", { 1.50, 45.0 } },
        { "lc_longsword", { 1.50, 45.0 } },
        { "mc_longsword", { 1.50, 45.0 } },
        { "hc_longsword", { 1.50, 45.0 } },
        { "ch_longsword", { 1.50, 45.0 } },
        { "qt_longsword", { 1.50, 45.0 } },
        { "longsword_inferior", { 1.50, 45.0 } },
        { "longsword_fake", { 1.50, 45.0 } },
        { "nodachi", { 1.50, 45.0 } },
        { "lc_nodachi", { 1.50, 45.0 } },
        { "mc_nodachi", { 1.50, 45.0 } },
        { "hc_nodachi", { 1.50, 45.0 } },
        { "ch_nodachi", { 1.50, 45.0 } },
        { "qt_nodachi", { 1.50, 45.0 } },
        { "nodachi_inferior", { 1.50, 45.0 } },
        { "nodachi_fake", { 1.50, 45.0 } },
        { "fishspear", { 1.50, 25.0 } },
        { "c_fishspear", { 1.50, 25.0 } },
        { "m_fishspear", { 1.50, 25.0 } },
        { "2h_club_kanabo_studded", { 1.45, 45.0 } },
        { "2h_club_kanabo_spiked", { 1.45, 45.0 } },
        { "hockey_stick", { 1.45, 45.0 } },
        { "heavy_crowbar", { 1.45, 45.0 } },
        { "scythe", { 1.45, 45.0 } },
    };
    for( const row &entry : overrides ) {
        if( entry.id == type ) {
            return entry.profile;
        }
    }
    return { close_melee_distance, 45.0 };
}

} // namespace realtime

#endif // CATA_SRC_REALTIME_MELEE_REACH_H
