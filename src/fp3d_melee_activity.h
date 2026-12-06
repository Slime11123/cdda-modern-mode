#pragma once
#ifndef CATA_SRC_FP3D_MELEE_ACTIVITY_H
#define CATA_SRC_FP3D_MELEE_ACTIVITY_H

#include <algorithm>
#include <array>

#include "fp3d_player_actions.h"
#include "item.h"
#include "itype.h"

namespace fp3d_player_model
{

// Classify the visual motion only. The native item still supplies the actual
// technique, hit roll, damage mix, reach, stamina use and time cost.
inline activity_action melee_activity( const item &weapon )
{
    using action = activity_action;
    if( weapon.is_null() || weapon.is_gun() ) {
        return action::unarmed_punch;
    }
    // Special families include different forms. Resolve known vanilla items
    // by their stable IDs instead of parsing a localized or user-edited name.
    const auto &id = weapon.typeId().str();
    if( id == "bio_claws_weapon" || id == "bio_blade_weapon" || id == "bagh_nakha" ) {
        return action::melee_stab;
    }
    if( id == "bullwhip" || id == "bullwhip_razor" || id == "dressage_whip" ) {
        return action::melee_blunt;
    }
    const auto &tags = weapon.typeId()->weapon_category;
    const auto has_any = [&]( const auto &group ) {
        for( const auto &tag : group ) {
            if( tags.count( tag ) ) {
                return true;
            }
        }
        return false;
    };
    static const std::array polearm = {
        weapon_category_id( "SPEARS" ), weapon_category_id( "POLEARMS" )
    };
    static const std::array blade = {
        weapon_category_id( "KNIVES" ), weapon_category_id( "SHIVS" ),
        weapon_category_id( "SHORT_SWORDS" ), weapon_category_id( "MEDIUM_SWORDS" ),
        weapon_category_id( "LONG_SWORDS" ), weapon_category_id( "GREAT_SWORDS" ),
        weapon_category_id( "FENCING_WEAPONRY" ), weapon_category_id( "LONG_THRUSTING_SWORDS" ),
        weapon_category_id( "CLAWS" ), weapon_category_id( "BIONIC_SWORDS" )
    };
    static const std::array blunt = {
        weapon_category_id( "BATONS" ), weapon_category_id( "MACES" ),
        weapon_category_id( "FLAILS" ), weapon_category_id( "QUARTERSTAVES" ),
        weapon_category_id( "GREAT_HAMMERS" ), weapon_category_id( "HAND_AXES" ),
        weapon_category_id( "GREAT_AXES" ), weapon_category_id( "WHIPS" )
    };
    if( has_any( polearm ) ) {
        return action::melee_thrust;
    }
    if( has_any( blunt ) ) {
        return action::melee_blunt;
    }
    // A hooking tag on a battle axe or war hammer is secondary to
    // that item's main family. Hook-only weapons use the pole motion.
    static const weapon_category_id hooks( "HOOKING_WEAPONRY" );
    if( tags.count( hooks ) ) {
        return action::melee_thrust;
    }
    if( has_any( blade ) ) {
        return action::melee_stab;
    }
    // Improvised tools and additional modded specials may have no family.
    static const flag_id reach( "REACH_ATTACK" );
    static const damage_type_id bash_type( "bash" );
    static const damage_type_id cut_type( "cut" );
    static const damage_type_id stab_type( "stab" );
    const int bash = weapon.damage_melee( bash_type );
    const int cut = weapon.damage_melee( cut_type );
    const int stab = weapon.damage_melee( stab_type );
    if( weapon.has_flag( reach ) && stab >= bash && stab >= cut && stab > 0 ) {
        return action::melee_thrust;
    }
    if( std::max( cut, stab ) > bash ) {
        return action::melee_stab;
    }
    return bash > 0 ? action::melee_blunt : action::melee;
}

} // namespace fp3d_player_model

#endif // CATA_SRC_FP3D_MELEE_ACTIVITY_H
