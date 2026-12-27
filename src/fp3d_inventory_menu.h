#pragma once
#ifndef CATA_SRC_FP3D_INVENTORY_MENU_H
#define CATA_SRC_FP3D_INVENTORY_MENU_H

#include "fp3d_peer_inventory.h"
#include "itype.h"
#include "recipe.h"
#include "recipe_dictionary.h"

namespace fp3d_multiplayer
{
// Type data determines which commands belong in the popup. Only the current
// host offer can enable one. Never construct a dummy item or inspect hidden cargo.
struct inventory_menu {
    using detail = inventory_snapshot::detail;
    int visible;
    int enabled;
    bool loading = false;
    bool healing = false;

    explicit inventory_menu( const detail &row ) : visible( row.actions ), enabled( row.actions ) {
        const itype_id id( row.sprite );
        if( !id.is_valid() ) {
            return;
        }
        const itype &type = id.obj();
        if( recipe_dictionary::get_uncraft( id ) || id == itype_id( "disassembly" ) ) {
            visible |= detail::disassemble;
        }
        if( type.book && !type.can_use( "learn_spell" ) ) {
            visible |= detail::read;
            if( !type.book->skill.is_null() ) {
                visible |= detail::study;
            }
        }
        if( type.comestible ) {
            const auto &kind = type.comestible->comesttype;
            visible |= kind == "MED" ? detail::dose : kind == "DRINK" ? detail::drink : detail::food;
        }
        if( id == itype_id( "corpse" ) ) {
            visible |= detail::pulp | detail::butcher_mask;
        }
        loading = type.ammo || type.magazine;
        healing = type.get_use( "heal" );
        const auto use = [&]( const char *name, int flag ) {
            if( type.get_use( name ) ) {
                visible |= flag;
            }
        };
        use( "PLAY_GAME", detail::play );
        use( "PORTABLE_GAME", detail::play );
        use( "VIBE", detail::relax );
        use( "salvage", detail::salvage );
        use( "HAND_CRANK", detail::hand_crank );
        use( "MEDITATE", detail::meditate );
        use( "UNFOLD_GENERIC", detail::unfold );
        use( "JACKHAMMER", detail::mine_zone );
        const auto quality = [&]( const quality_id &q ) {
            return type.qualities.count( q ) || type.charged_qualities.count( q );
        };
        if( quality( quality_id( "AXE" ) ) ) {
            visible |= detail::trees_zone | detail::planks_zone;
        }
        if( quality( quality_id( "FISHING_ROD" ) ) ) {
            visible |= detail::fish_zone;
        }
        if( type.has_flag( flag_id( "FERTILIZER" ) ) ) {
            visible |= detail::fertilize_zone;
        }
        if( type.has_flag( flag_id( "MOP" ) ) ) {
            visible |= detail::mop_zone;
        }
        if( type.has_flag( flag_id( "DIG_TOOL" ) ) ) {
            visible |= detail::mine_zone;
        }
    }
};
} // namespace fp3d_multiplayer

#endif // CATA_SRC_FP3D_INVENTORY_MENU_H
