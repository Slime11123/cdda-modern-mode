#include "fp3d_respawn.h"

#include <set>
#include <utility>

#include "avatar.h"
#include "bodypart.h"
#include "calendar.h"
#include "current_map.h"
#include "flag.h"
#include "item.h"
#include "item_contents.h"
#include "item_location.h"
#include "magic.h"
#include "map.h"
#include "monster.h"
#include "realtime_messages.h"
#include "weather.h"

namespace fp3d_multiplayer
{
namespace
{
constexpr const char *waiting_key = "fp3d_multiplayer_waiting";

bool drop_inventory( avatar &who, map &area )
{
    // Place a native human corpse first. A full or unavailable map must
    // never cause us to erase equipment with no destination for it.
    item body = item::make_corpse( mtype_id::NULL_ID(), calendar::turn, who.get_name() );
    body.set_item_temperature( units::from_celsius( 37 ) );
    body.put_in( item( itype_id( "human_sample" ) ), pocket_type::CORPSE );
    item &placed = area.add_item_or_charges( who.pos_bub( area ), std::move( body ) );
    if( placed.is_null() ) {
        return false;
    }

    // Match native corpse contents, excluding installed bionics. Integrated
    // pockets stay on the body but real items carried inside them must drop.
    const auto roots = who.inv_dump();
    std::set<const item *> carried( roots.begin(), roots.end() );
    for( const item *root : std::as_const( who ).inv_dump() ) {
        if( root->has_flag( flag_INTEGRATED ) ) {
            for( const item *child : root->get_contents().all_items_top( pocket_type::CONTAINER ) ) {
                carried.insert( child );
            }
        }
    }
    for( const item &gear : who.remove_items_with( [&]( const item &it ) {
        return carried.count( &it ) != 0;
    } ) ) {
        placed.force_insert_item( gear, pocket_type::CONTAINER );
    }
    placed.on_contents_changed();
    return true;
}
}

bool awaiting_respawn( const avatar &who )
{
    return who.maybe_get_value( waiting_key ) != nullptr;
}

bool settle_death( avatar &who, map &area, bool keep_inventory )
{
    if( !who.is_dead_state() ) {
        return false;
    }
    if( awaiting_respawn( who ) ) {
        return true;
    }
    if( !area.inbounds( who.pos_abs() ) ) {
        return false;
    }
    const swap_map local( area );
    const realtime::scoped_player_messages personal( &who );
    if( who.in_vehicle ) {
        area.unboard_passenger( who, who.pos_bub( area ) );
    }
    if( who.is_mounted() ) {
        const auto death_tile = who.pos_abs();
        who.forced_dismount();
        who.setpos( death_tile, false );
    }
    if( who.is_hauling() ) {
        who.stop_hauling();
    }
    who.grab( object_type::NONE );
    who.clear_destination();
    if( who.activity ) {
        who.cancel_activity();
    }
    who.backlog.clear();
    if( !keep_inventory && !drop_inventory( who, area ) ) {
        return false;
    }
    // Death events have consumed this non-owning pointer. The world can now
    // retire the killer even if the player stays on the respawn screen.
    who.clear_killer();
    who.set_value( waiting_key, "true" );
    return true;
}

bool recover_for_respawn( avatar &who )
{
    if( !awaiting_respawn( who ) || !who.is_dead_state() ) {
        return false;
    }
    const realtime::scoped_player_messages personal( &who );
    // Preserve the native body layout, skills, missions, traits and implants.
    who.clear_killer();
    who.set_time_died( calendar::before_time_starts );
    who.clear_effects();
    who.clear_vitamins();
    who.set_underwater( false );
    who.set_sleepiness( 0 );
    who.set_sleep_deprivation( 0 );
    who.set_focus( 100 );
    // An empty pre-death stomach would set hunger back to 100 or 300 on
    // the next digestion tick, even after restoring healthy calorie reserves.
    who.initialize_stomach_contents();
    who.activity_history.weary_clear();
    who.set_hunger( 0 );
    who.set_thirst( 0 );
    who.set_pain( 0 );
    who.set_painkiller( 0 );
    who.set_rad( 0 );
    who.set_stim( 0 );
    who.set_stored_kcal( who.get_healthy_kcal() );
    who.set_all_parts_temp_cur( BODYTEMP_NORM );
    who.set_all_parts_temp_conv( BODYTEMP_NORM );
    who.set_all_parts_wetness( 0 );
    // Exposure morale outlives its effects and influences rest and healing.
    // Preserve unrelated memories and permanent morale from traits and gear.
    who.rem_morale( morale_type( "morale_cold" ) );
    who.rem_morale( morale_type( "morale_hot" ) );
    who.rem_morale( morale_type( "morale_wet" ) );
    for( const auto &part : who.get_all_body_parts() ) {
        who.set_part_frostbite_timer( part, 0 );
    }
    who.reset_bonuses();
    who.recalc_hp();
    who.set_all_parts_hp_to_max();
    who.prevent_death();
    who.reset_stats();
    who.set_stamina( who.get_stamina_max() );
    who.oxygen = who.get_oxygen_max();
    who.set_power_level( who.get_max_power_level() );
    who.magic->set_mana( who.magic->max_mana( who ) );
    who.set_moves( 0 );
    who.remove_value( waiting_key );
    return !who.is_dead_state();
}
}
