#include "fp3d_ui_language.h"
#include "fp3d_abilities.h"

#if defined(TILES) && defined(ENABLE_FP3D)
#include <algorithm>
#include <set>

#include "avatar.h"
#include "bionics.h"
#include "creature_tracker.h"
#include "fp3d_spell_mode.h"
#include "fp3d_spell_preview.h"
#include "gun_mode.h"
#include "realtime_pull.h"
#include "character_martial_arts.h"
#include "item.h"
#include "item_location.h"
#include "magic.h"
#include "map.h"
#include "ranged.h"
#include "martialarts.h"
#include "messages.h"
#include "mutation.h"
#include "string_formatter.h"
#include "translations.h"
#include "uilist.h"

namespace fp3d_abilities
{
bool targeted_mutation( const trait_id &id )
{
    // Only the plain ranged branch in Character::activate_cached_mutation.
    // Never allow a remote shot to invoke an interactive script or transform.
    return id.is_valid() && id->activated && !id->ranged_mutation.is_empty() &&
           id->ranged_mutation.is_valid() && !id->transform && id->spawn_item.is_empty() &&
           id->activated_eocs.empty() && id->deactivated_eocs.empty() && id->processed_eocs.empty();
}

bool select_targeted_mutation( const trait_id &id, const std::string &name )
{
    if( !targeted_mutation( id ) ) {
        return false;
    }
    const item weapon( id->ranged_mutation );
    if( !weapon.is_gun() || weapon.gun_range() <= 0 ) {
        return false;
    }
    fp3d_spell_mode::selected.reset();
    fp3d_spell_mode::buttons = {};
    fp3d_spell_mode::overlay.reset();
    aimed_mutation = mutation_aim{ id, name, weapon.gun_range() };
    return true;
}

std::string targeting_hint()
{
    return fp3d_ui::text( "LMB fire  [X] Cancel", "左键发射  [X] 取消" );
}

bool fire_targeted_mutation( avatar &who, map &area, const trait_id &id, const tripoint_abs_ms &target )
{
    if( !get_creature_tracker().continuous_projection() || !targeted_mutation( id ) ||
        !who.has_trait( id ) || who.has_active_mutation( id ) || who.activity || who.is_mounted() ||
        who.is_dead_state() || who.in_sleep_state() ) {
        return false;
    }
    const auto available = who.get_functioning_mutations( false, true );
    if( std::find( available.begin(), available.end(), id ) == available.end() || !mutation_ready( who, id ) ) {
        who.add_msg_if_player( m_info, _( "You don't have enough in you to activate your %s!" ),
                               who.mutation_name( id ) );
        return false;
    }
    item weapon( id->ranged_mutation );
    const auto origin = who.pos_abs();
    const auto dest = area.get_bub( target );
    if( !weapon.is_gun() || target == origin || target.z() != origin.z() || !area.inbounds( dest ) ||
        rl_dist( origin, target ) > weapon.gun_range( &who ) || !who.sees( area, dest ) ) {
        who.add_msg_if_player( m_info, "%s", fp3d_ui::text( "Choose a visible tile within range.",
                               "请选择射程内可见的目标。" ) );
        return false;
    }
    std::vector<std::string> messages;
    const auto mode = weapon.gun_current_mode();
    if( !mode || !gunmode_checks_common( who, area, messages, mode ) ||
        !gunmode_checks_weapon( who, area, messages, mode ) ) {
        for( const auto &message : messages ) {
            who.add_msg_if_player( m_info, "%s", message );
        }
        return false;
    }
    if( !who.try_break_relax_gas( _( "Your eyes steel, and you raise your weapon!" ),
                                  _( "You can't fire your weapon, it's too heavy…" ) ) ||
        who.fire_gun( area, dest, 1, weapon ) != 1 ) {
        return false;
    }
    // Charge exactly once, only on discharge. Never replace the wielded item.
    who.activate_mutation( id );
    return true;
}

std::vector<matype_id> available_styles( avatar &you ) {
    std::set<matype_id> from_bionics;
    for( int i = 0; i < you.num_bionics(); ++i ) {
        const bionic &bio = you.bionic_at_index( i );
        if( bio.powered ) {
            from_bionics.insert( bio.info().ma_styles.begin(), bio.info().ma_styles.end() );
        }
    }
    if( from_bionics.empty() ) {
        return you.martial_arts_data->get_known_styles( false );
    }
    return { from_bionics.begin(), from_bionics.end() };
}

static bool is_form( const trait_id &id )
{
    if( id.str().find( "DRUID_SHIFTER_" ) != 0 || !id->activated_is_setup ||
        id->transform || !id->ranged_mutation.is_empty() || !id->spawn_item.is_empty() ||
        !id->processed_eocs.empty() || id->activated_eocs.size() != 1 || id->deactivated_eocs.size() != 1 ) {
        return false;
    }
    const std::string base = "EOC_" + id.str();
    return id->activated_eocs.front().str() == base + "_activated" &&
           id->deactivated_eocs.front().str() == base + "_deactivated" && verified_form( id );
}

// Only actions that complete without a local selection dialog can run on the host.
bool direct_mutation( const avatar &viewer, const trait_id &id )
{
    if( realtime::pull_mutation( id ) && ( !get_creature_tracker().continuous_projection() ||
                                         viewer.in_vehicle || viewer.is_mounted() ) ) {
        return false;
    }
    if( !id.is_valid() || !id->activated ) {
        return false;
    }
    if( is_form( id ) ) {
        return true;
    }
    if( !id->deactivated_eocs.empty() ) {
        return false;
    }
    if( id->transform && ( !id->transform->target.is_valid() ||
        ( id->transform->active && !id->transform->target->processed_eocs.empty() ) ) ) {
        return false;
    }
    if( viewer.has_active_mutation( id ) ) {
        return true;
    }
    if( !id->activated_eocs.empty() || !id->processed_eocs.empty() ||
        !id->ranged_mutation.is_empty() || id.str() == "BURROW" || id.str() == "BURROWLARGE" ) {
        return false;
    }
    return true;
}

bool mutation_ready( const avatar &you, const trait_id &id ) {
    // Failed transformations normally queue a future deactivation. Avoid
    // transient powered states on the network and never block reverting.
    if( !you.has_active_mutation( id ) && is_form( id ) &&
        ( you.magic->available_mana() < 50 || you.has_trait( trait_id( "DRUID_SHIFTER_MANA_REDUCER" ) ) ) ) {
        return false;
    }
    return you.has_active_mutation( id ) ||
           ( you.can_power_mutation( id ) &&
             ( !id->hunger || you.get_kcal_percent() >= .8f ) &&
             ( !id->thirst || you.get_thirst() <= 400 ) &&
             ( !id->sleepiness || you.get_sleepiness() <= 400 ) &&
             ( !id->mana || you.magic->available_mana() >= id->cost ) );
}

static bool operate_bionic( avatar &you, const bionic_request &request, bool &close ) {
    const auto installed = you.find_bionic_by_uid( request.uid );
    if( !installed ) {
        return false;
    }
    bionic &bio = **installed;
    if( request.control == bionic_control::fuel ) {
        if( bio.info().fuel_opts.empty() && !bio.info().is_remote_fueled ) {
            return false;
        }
        if( request.fuel_percent == 0 ) {
            bio.toggle_safe_fuel_mod();
        } else if( std::find( fuel_limits.begin(), fuel_limits.end(), request.fuel_percent ) !=
                   fuel_limits.end() ) {
            bio.set_safe_fuel_thresh( request.fuel_percent < 0 ? -1.0f : request.fuel_percent / 100.0f );
        } else {
            return false;
        }
        return true;
    }
    if( request.control == bionic_control::weapon ) {
        if( bio.powered || !bio.can_install_weapon() ) {
            return false;
        }
        if( bio.has_weapon() ) {
            if( std::optional<item> weapon = bio.uninstall_weapon() ) {
                if( you.i_add_or_drop( *weapon ) ) {
                    you.invalidate_crafting_inventory();
                    return true;
                }
                // A full inventory and a blocked ground tile must not destroy
                // the detached weapon.
                bio.install_weapon( *weapon );
                return false;
            }
            return false;
        }
        const std::vector<item *> weapons = you.items_with( [&bio]( const item &candidate ) {
            return bio.can_install_weapon( candidate );
        } );
        if( weapons.empty() ) {
            return false;
        }
        uilist choices;
        choices.title = fp3d_ui::text( "Install Bionic Weapon", "安装仿生武器" );
        for( size_t i = 0; i < weapons.size(); ++i ) {
            choices.addentry( i, true, MENU_AUTOASSIGN, weapons[i]->tname() );
        }
        choices.query();
        if( choices.ret < 0 || static_cast<size_t>( choices.ret ) >= weapons.size() ) {
            return false;
        }
        item_location weapon( you, weapons[choices.ret] );
        if( weapon && bio.install_weapon( *weapon ) ) {
            weapon.remove_item();
            return true;
        }
        return false;
    }
    if( !bio.info().activated ) {
        return false;
    }
    if( bio.powered ) {
        const bool closes_on_deactivation = bio.info().deactivated_close_ui;
        const bool deactivated = you.deactivate_bionic( bio );
        close |= deactivated && closes_on_deactivation;
        return deactivated;
    }
    if( bio.can_install_weapon() && !bio.has_weapon() ) {
        return false;
    }
    const bool closes_on_activation = bio.info().activated_close_ui;
    const bool activated = you.activate_bionic( bio, false, &close );
    close |= activated && closes_on_activation;
    return activated;
}

bool execute( avatar &you, const ability_request &request, bool &close )
{
    bool success = false;
    if( const auto *id = std::get_if<trait_id>( &request ) ) {
        const auto available = you.get_functioning_mutations( false, true );
        if( std::find( available.begin(), available.end(), *id ) != available.end() &&
            ( *id )->activated && mutation_ready( you, *id ) ) {
            if( you.has_active_mutation( *id ) ) {
                add_msg( m_neutral, _( "You stop using your %s." ), you.mutation_name( *id ) );
                you.deactivate_mutation( *id );
            } else if( get_creature_tracker().continuous_projection() && targeted_mutation( *id ) ) {
                close = select_targeted_mutation( *id, you.mutation_name( *id ) );
                return close;
            } else {
                add_msg( m_neutral, string_format( ( *id )->activation_msg, you.mutation_name( *id ) ) );
                you.activate_mutation( *id );
            }
            if( is_form( *id ) && you.activity.id() == activity_id( "ACT_GENERIC_EOC" ) ) {
                you.activity.name = "realtime_shapeshift";
            }
            success = true;
        }
    } else if( const auto *bio = std::get_if<bionic_request>( &request ) ) {
        success = operate_bionic( you, *bio, close );
    } else if( const auto *style = std::get_if<matype_id>( &request ) ) {
        const auto available = available_styles( you );
        if( std::find( available.begin(), available.end(), *style ) != available.end() ) {
            auto &martial = *you.martial_arts_data;
            martial.clear_all_effects( you );
            martial.set_style( *style, true );
            martial.ma_static_effects( you );
            martial.martialart_use_message( you );
            success = true;
        }
    } else {
        you.martial_arts_data->keep_hands_free = std::get<bool>( request );
        success = true;
    }
    return success;
}
}
#endif
