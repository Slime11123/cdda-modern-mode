#include "craft_command.h"

#include "cata_scope_helpers.h"
#include "realtime_craft_choices.h"
#include "uilist.h"

#include "creature_tracker.h"

#include <algorithm>
#include <climits>
#include <cstdlib>
#include <functional>
#include <limits>
#include <list>
#include <map>
#include <sstream>
#include <string>
#include <utility>

#include "activity_actor_definitions.h"
#include "character.h"
#include "crafting.h"
#include "crafting_gui.h"
#include "debug.h"
#include "enum_conversions.h"
#include "enum_traits.h"
#include "flag.h"
#include "flexbuffer_json.h"
#include "game_constants.h"
#include "inventory.h"
#include "item.h"
#include "item_components.h"
#include "item_contents.h"
#include "item_location.h"
#include "item_pocket.h"
#include "itype.h"
#include "json.h"
#include "json_loader.h"
#include "line.h"
#include "map.h"
#include "map_iterator.h"
#include "messages.h"
#include "output.h"
#include "pocket_type.h"
#include "recipe.h"
#include "recipe_dictionary.h"
#include "requirements.h"
#include "scoped_crafter.h"
#include "scoped_rng.h"
#include "translations.h"
#include "type_id.h"
#include "uistate.h"
#include "vehicle.h"
#include "visitable.h"
#include "vpart_position.h"

static const itype_id itype_candle( "candle" );

static const trait_id trait_DEBUG_HS( "DEBUG_HS" );

template<typename CompType>
std::string comp_selection<CompType>::nname() const
{
    switch( use_from ) {
        case usage_from::map:
            return item::nname( comp.type, comp.count ) + _( " (nearby)" );
        case usage_from::both:
            return item::nname( comp.type, comp.count ) + _( " (person & nearby)" );
        case usage_from::player:
        // Is the same as the default return;
        case usage_from::none:
        case usage_from::cancel:
        case usage_from::num_usages_from:
            break;
    }

    return item::nname( comp.type, comp.count );
}

namespace io
{

template<>
std::string enum_to_string<usage_from>( usage_from data )
{
    switch( data ) {
        // *INDENT-OFF*
        case usage_from::map: return "map";
        case usage_from::player: return "player";
        case usage_from::both: return "both";
        case usage_from::none: return "none";
        case usage_from::cancel: return "cancel";
        // *INDENT-ON*
        case usage_from::num_usages_from:
            break;
    }
    cata_fatal( "Invalid usage" );
}

} // namespace io

template<typename CompType>
void comp_selection<CompType>::serialize( JsonOut &jsout ) const
{
    jsout.start_object();

    jsout.member( "use_from", io::enum_to_string( use_from ) );
    jsout.member( "type", comp.type );
    jsout.member( "count", comp.count );

    jsout.end_object();
}

template<typename CompType>
void comp_selection<CompType>::deserialize( const JsonObject &data )
{
    std::string use_from_str;
    data.read( "use_from", use_from_str );
    use_from = io::string_to_enum<usage_from>( use_from_str );
    data.read( "type", comp.type );
    data.read( "count", comp.count );
}

template void comp_selection<tool_comp>::serialize( JsonOut &jsout ) const;
template void comp_selection<item_comp>::serialize( JsonOut &jsout ) const;
template void comp_selection<tool_comp>::deserialize( const JsonObject &data );
template void comp_selection<item_comp>::deserialize( const JsonObject &data );

namespace realtime
{
thread_local craft_choices *craft_choices::active = nullptr;

craft_choices::craft_choices( const Character &actor, playback &history ) :
    actor( actor ), history( history.history ) {}

craft_choices *craft_choices::current( const Character &who )
{
    return active && &active->actor == &who ? active : nullptr;
}

craft_choices::result craft_choices::step( const Character &actor, playback &history,
        const std::function<bool()> &attempt, std::unique_ptr<uilist> &prompt )
{
    prompt.reset();
    if( !history.history.empty() && history.history.back().answer < 0 ) {
        return result::rejected;
    }
    craft_choices plan( actor, history );
    {
        restore_on_out_of_scope restore( active );
        active = &plan;
        if( attempt() ) {
            return plan.complete() ? result::started : result::rejected;
        }
    }
    prompt = std::move( plan.pending );
    return prompt ? result::prompt : result::rejected;
}

bool craft_choices::answer( playback &history, int row )
{
    if( history.history.empty() || history.history.back().answer >= 0 || row < 0 ||
        static_cast<size_t>( row ) >= history.history.back().rows.size() ) {
        return false;
    }
    history.history.back().answer = row;
    return true;
}

bool craft_choices::run( const Character &actor, const std::function<bool()> &attempt,
                         const std::function<int( uilist & )> &ask )
{
    playback history;
    std::unique_ptr<uilist> prompt;
    for( ;; ) {
        switch( step( actor, history, attempt, prompt ) ) {
            case result::started:
                return true;
            case result::rejected:
                return false;
            case result::prompt:
                if( !answer( history, ask( *prompt ) ) ) {
                    return false;
                }
                break;
        }
    }
}

int craft_choices::choose( uilist &menu, options rows )
{
    if( rows.size() < 2 || rows.size() != menu.entries.size() ) {
        return -1;
    }
    if( cursor < history.size() ) {
        const playback::decision &old = history[cursor++];
        return old.rows == rows ? old.answer : -1;
    }
    pending = std::make_unique<uilist>();
    pending->title = menu.title;
    pending->entries = std::move( menu.entries );
    pending->desc_enabled = menu.desc_enabled;
    pending->allow_cancel = true;
    history.push_back( { std::move( rows ), -1 } );
    return -1;
}

bool craft_choices::confirm( const key &selected )
{
    // Include automatic, single-option selections. A vanished manual choice
    // must not silently turn into permission to use the remaining ingredient.
    if( cursor == history.size() ) {
        history.push_back( { { selected }, 0 } );
    }
    const auto &rows = history[cursor++].rows;
    return rows.size() == 1 && rows.front() == selected;
}

bool craft_choices::complete() const
{
    return !pending && cursor == history.size();
}
} // namespace realtime

void craft_command::execute( const std::optional<tripoint_bub_ms> &new_loc )
{
    loc = new_loc;
    execute();
}

void craft_command::execute( bool only_cache_comps )
{
    if( empty() ) {
        return;
    }

    const bool realtime = get_creature_tracker().continuous_projection();
    if( realtime && !rec->supports_realtime_crafting() ) {
        return;
    }
    const scoped_crafter actor_scope( *crafter );
    std::optional<scoped_rng_restore> preview_rng;
    if( realtime ) {
        preview_rng.emplace();
    }
    bool need_selections = true;
    inventory map_inv;
    map_inv.form_from_map( crafter->pos_bub(), PICKUP_RANGE, crafter );

    if( has_cached_selections() ) {
        std::vector<comp_selection<item_comp>> missing_items = check_item_components_missing( map_inv );
        std::vector<comp_selection<tool_comp>> missing_tools = check_tool_components_missing( map_inv );

        if( missing_items.empty() && missing_tools.empty() ) {
            // All items we used previously are still there, so we don't need to do selection.
            need_selections = false;
        } else if( realtime ) {
            item_selections.clear();
            tool_selections.clear();
        } else if( !only_cache_comps && !query_continue( missing_items, missing_tools ) ) {
            return;
        }
    }

    if( need_selections ) {
        if( !crafter->can_make( rec, batch_size ) ) {
            if( realtime ) {
                crafter->add_msg_if_player( m_info, _( "You need enough materials and tool charges to finish this craft." ) );
                return;
            }
            if( crafter->can_start_craft( rec, recipe_filter_flags::none, batch_size ) ) {
                if( !query_yn( _( "You don't have enough charges to complete the %s.\n"
                                  "Start crafting anyway?" ), rec->result_name() ) ) {
                    return;
                }
            } else if( !rec->character_has_required_proficiencies( *crafter ) ) {
                popup( _( "You don't have the required proficiencies to craft this!" ) );
                return;
            } else {
                debugmsg( "Tried to start craft without sufficient charges" );
                return;
            }
        }

        flags = recipe_filter_flags::no_rotten;

        if( !realtime && !crafter->can_start_craft( rec, flags, batch_size ) ) {
            if( !query_yn( _( "This craft will use rotten components.\n"
                              "Start crafting anyway?" ) ) ) {
                return;
            }
            flags = recipe_filter_flags::none;
        }

        flags |= recipe_filter_flags::no_favorite;
        if( !realtime && !crafter->can_start_craft( rec, flags, batch_size ) ) {
            if( !query_yn( _( "This craft will use favorited components.\n"
                              "Start crafting anyway?" ) ) ) {
                return;
            }
            flags = flags & recipe_filter_flags::no_rotten ? recipe_filter_flags::no_rotten :
                    recipe_filter_flags::none;
        }

        item_selections.clear();
        const auto filter = component_filter();
        const craft_flags selection_flags = realtime ? craft_flags::none : craft_flags::start_only;
        if( realtime && ( rec->deduped_requirements().is_too_complex() ||
                          !rec->deduped_requirements().can_make_with_inventory(
                              crafter->crafting_inventory(), filter, batch_size, selection_flags ) ) ) {
            crafter->add_msg_if_player( m_info, _( "This craft needs available materials that can be used without a prompt." ) );
            return;
        }
        const requirement_data *needs = rec->deduped_requirements().select_alternative(
                                            *crafter, filter, batch_size, selection_flags );
        auto *plan = realtime::craft_choices::current( *crafter );
        if( !needs || ( plan && !plan->confirm( { needs, usage_from::none, {}, 0 } ) ) ) {
            return;
        }

        for( const auto &it : needs->get_components() ) {
            comp_selection<item_comp> is =
                crafter->select_item_component( it, batch_size, map_inv, true, filter, true, true, rec );
            if( is.use_from == usage_from::cancel ||
                ( realtime && item( is.comp.type ).is_software() ) ||
                ( plan && !plan->confirm( { nullptr, is.use_from, is.comp.type.str(), is.comp.count } ) ) ) {
                if( realtime ) {
                    item_selections.clear();
                    tool_selections.clear();
                }
                return;
            }
            item_selections.push_back( is );
        }

        tool_selections.clear();
        for( const auto &it : needs->get_tools() ) {
            comp_selection<tool_comp> ts = crafter->select_tool_component(
            it, batch_size, map_inv, true, true, true, [realtime]( int charges ) {
                return realtime ? charges : charges / 20 + charges % 20;
            } );
            if( ts.use_from == usage_from::cancel || ( realtime && ts.comp.type.is_null() ) ||
                ( plan && !plan->confirm( { nullptr, ts.use_from, ts.comp.type.str(), ts.comp.count } ) ) ) {
                if( realtime ) {
                    item_selections.clear();
                    tool_selections.clear();
                }
                return;
            }
            tool_selections.push_back( ts );
        }
    }

    if( only_cache_comps ) {
        return;
    }

    if( auto *plan = realtime::craft_choices::current( *crafter ); plan && !plan->complete() ) {
        item_selections.clear();
        tool_selections.clear();
        return;
    }
    preview_rng.reset();
    crafter->start_craft( *this, loc );
    crafter->last_batch = batch_size;
    crafter->lastrecipe = rec->ident();

    // Guest recipes belong to their avatar, not to the host UI history.
    // This also covers a remote activity restarting the next batch.
    if( realtime && crafter->is_avatar() && crafter != &get_player_character() ) {
        return;
    }

    const auto iter = std::find( uistate.recent_recipes.begin(), uistate.recent_recipes.end(),
                                 rec->ident() );
    if( iter != uistate.recent_recipes.end() ) {
        uistate.recent_recipes.erase( iter );
    }

    uistate.recent_recipes.push_back( rec->ident() );

    if( uistate.recent_recipes.size() > 20 ) {
        uistate.recent_recipes.erase( uistate.recent_recipes.begin() );
    }
}

/** Does a string join with ', ' of the components in the passed vector and inserts into 'str' */
template<typename T>
static std::string component_list_string( const std::vector<comp_selection<T>> &components )
{
    return enumerate_as_string( components.begin(), components.end(),
    []( const comp_selection<T> &comp ) {
        return comp.nname();
    } );
}

bool craft_command::query_continue( const std::vector<comp_selection<item_comp>> &missing_items,
                                    const std::vector<comp_selection<tool_comp>> &missing_tools )
{
    std::string ss = _( "Some components used previously are missing.  Continue?" );

    if( !missing_items.empty() ) {
        ss += "\n";
        ss += _( "Item(s): " );
        ss += component_list_string( missing_items );
    }

    if( !missing_tools.empty() ) {
        ss += "\n";
        ss += _( "Tool(s): " );
        ss += component_list_string( missing_tools );
    }

    return query_yn( ss );
}

bool craft_command::continue_prompt_liquids( const std::function<bool( const item & )> &filter,
        bool no_prompt )
{
    map &m = get_map();
    for( const auto &it : item_selections ) {
        const std::vector<pocket_data> it_pkt = it.comp.type->pockets;
        if( ( item::count_by_charges( it.comp.type ) && it.comp.count > 0 ) ||
        !std::any_of( it_pkt.begin(), it_pkt.end(), []( const pocket_data & p ) {
        return p.type == pocket_type::CONTAINER && p.watertight;
    } ) ) {
            continue;
        }

        // Everything below only occurs for item components that are liquid containers
        std::function<bool( const item & )> empty_filter = [&filter]( const item & it ) {
            return it.empty_container() && filter( it );
        };

        const char *liq_cont_msg = _( "%1$s is not empty.  Continue anyway?" );
        std::vector<std::pair<const tripoint_bub_ms, item>> map_items;
        std::vector<std::pair<const vpart_reference, item>> veh_items;
        std::vector<item> inv_items;

        auto reset_items = [&]() {
            for( auto &mit : map_items ) {
                m.add_item_or_charges( mit.first, mit.second );
            }
            for( item &iit : inv_items ) {
                crafter->i_add_or_drop( iit );
            }
            for( auto &vit : veh_items ) {
                vit.first.vehicle().add_item( m, vit.first.part(), vit.second );
            }
        };

        int real_count = ( it.comp.count > 0 ) ? it.comp.count * batch_size : std::abs( it.comp.count );
        for( int i = 0; i < 2 && real_count > 0; i++ ) {
            if( it.use_from & usage_from::map ) {
                const tripoint_bub_ms &loc = crafter->pos_bub();
                for( int radius = 0; radius <= PICKUP_RANGE && real_count > 0; radius++ ) {
                    for( const tripoint_bub_ms &p : m.points_in_radius( loc, radius ) ) {
                        if( rl_dist( loc, p ) >= radius ) {
                            // "Simulate" consuming items and put them back
                            // not very efficient but should be rare enough not to matter
                            std::list<item> tmp = m.use_amount_square( p, it.comp.type, real_count,
                                                  i == 0 ? empty_filter : filter );
                            bool cont_not_empty = false;
                            std::string iname;
                            for( item &tmp_i : tmp ) {
                                if( !tmp_i.empty_container() ) {
                                    cont_not_empty = true;
                                    iname = tmp_i.tname( 1U, true );
                                }
                                if( const std::optional<vpart_reference> vp = m.veh_at( p ).cargo() ) {
                                    veh_items.emplace_back( vp.value(), tmp_i );
                                } else {
                                    map_items.emplace_back( p, tmp_i );
                                }
                            }
                            if( cont_not_empty && ( no_prompt || !query_yn( liq_cont_msg, iname ) ) ) {
                                reset_items();
                                return false;
                            }
                        }
                    }
                }
            }
            if( it.use_from & usage_from::player && real_count > 0 ) {
                // "Simulate" consuming items and put them back
                // not very efficient but should be rare enough not to matter
                std::list<item> tmp = crafter->use_amount( it.comp.type, real_count,
                                      i == 0 ? empty_filter : filter );
                real_count -= tmp.size();
                bool cont_not_empty = false;
                std::string iname;
                for( item &tmp_i : tmp ) {
                    if( !tmp_i.empty_container() ) {
                        cont_not_empty = true;
                        iname = tmp_i.tname( 1U, true );
                    }
                    inv_items.emplace_back( tmp_i );
                }
                if( cont_not_empty && ( no_prompt || !query_yn( liq_cont_msg, iname ) ) ) {
                    reset_items();
                    return false;
                }
            }
        }
        reset_items();
    }
    return true;
}

static std::list<item> sane_consume_items( const comp_selection<item_comp> &it, Character *crafter,
        int batch, const std::function<bool( const item & )> &filter )
{
    map &m = get_map();
    const std::vector<pocket_data> it_pkt = it.comp.type->pockets;
    if( ( item::count_by_charges( it.comp.type ) && it.comp.count > 0 ) ||
    !std::any_of( it_pkt.begin(), it_pkt.end(), []( const pocket_data & p ) {
    return p.type == pocket_type::CONTAINER && p.watertight;
} ) ) {
        std::list<item> consumed = crafter->consume_items( it, batch, filter );
        return consumed;
    }

    // Everything below only occurs for item components that are liquid containers
    std::function<bool( const item & )> empty_filter = [&filter]( const item & it ) {
        return it.empty_container() && filter( it );
    };

    int real_count = ( it.comp.count > 0 ) ? it.comp.count * batch : std::abs( it.comp.count );
    std::list<item> ret;
    for( int i = 0; i < 2 && real_count > 0; i++ ) {
        if( it.use_from & usage_from::map ) {
            const tripoint_bub_ms &loc = crafter->pos_bub();
            for( int radius = 0; radius <= PICKUP_RANGE && real_count > 0; radius++ ) {
                for( const tripoint_bub_ms &p : m.points_in_radius( loc, radius ) ) {
                    if( rl_dist( loc, p ) >= radius ) {
                        std::list<item> tmp = m.use_amount_square( p, it.comp.type, real_count,
                                              i == 0 ? empty_filter : filter );
                        ret.insert( ret.end(), tmp.begin(), tmp.end() );
                    }
                }
            }
        }
        if( it.use_from & usage_from::player && real_count > 0 ) {
            std::list<item> tmp = crafter->use_amount( it.comp.type, real_count,
                                  i == 0 ? empty_filter : filter );
            real_count -= tmp.size();
            ret.insert( ret.end(), tmp.begin(), tmp.end() );
        }
    }
    return ret;
}

bool craft_command::safe_to_unload_comp( const item &it )
{
    // Candle wax from candles should be consumed with the candle
    if( it.is_container_empty() || it.typeId() == itype_candle ) {
        return false;
    }

    // Return true if item contains anything "real"
    const std::function<bool( const item &i )> filter = []( const item & i ) {
        return !i.has_flag( flag_ZERO_WEIGHT ) && !i.has_flag( flag_NO_DROP );
    };
    const bool valid = it.get_contents().has_any_with( filter, pocket_type::CONTAINER ) ||
                       it.get_contents().has_any_with( filter, pocket_type::MAGAZINE ) ||
                       it.get_contents().has_any_with( filter, pocket_type::MAGAZINE_WELL );
    if( valid ) {
        return true;
    }

    // Don't try to unload items that shouldn't be outside their container
    itype_id ammo = it.loaded_ammo().typeId();
    if( ammo.is_null() ) {
        return !it.empty_container();
    } else if( ammo->has_flag( flag_ZERO_WEIGHT ) ||
               ammo->has_flag( flag_NO_DROP ) ) {
        return false;
    }

    return true;
}

std::function<bool( const item & )> craft_command::component_filter() const
{
    const auto filter = rec->get_component_filter( flags );
    if( !get_creature_tracker().continuous_projection() ) {
        return filter;
    }
    return [filter, owner = crafter]( const item &candidate ) {
        return filter( candidate ) && candidate.is_owned_by( *owner, true ) &&
               !candidate.is_software() && !safe_to_unload_comp( candidate ) &&
               ( !candidate.is_watertight_container() || candidate.empty_container() );
    };
}

bool craft_command::repeat_realtime( Character &actor, const item &finished,
                                    const std::optional<tripoint_bub_ms> &location )
{
    static const std::string selection_var = "fp3d_repeat_supplies";
    const auto &rec = finished.get_making();
    const int batch = finished.get_making_batch_size();
    if( !rec.supports_realtime_crafting() || !finished.has_var( selection_var ) ||
        batch < 1 || batch > 50 || actor.activity ) {
        return false;
    }
    const scoped_crafter owner( actor );
    craft_command fresh( &rec, batch, true, &actor, location );
    fresh.flags = recipe_filter_flags::no_rotten | recipe_filter_flags::no_favorite;
    try {
        const auto obj = json_loader::from_string( finished.get_var( selection_var ) ).get_object();
        if( !obj.read( "items", fresh.item_selections ) || !obj.read( "tools", fresh.tool_selections ) ) {
            return false;
        }
    } catch( const std::exception & ) {
        return false;
    }
    {
        scoped_rng_restore restore;
        actor.invalidate_crafting_inventory();
        if( !actor.get_group_available_recipes().contains( &rec ) ||
            !confirm_crafting_recipe( actor, rec, batch, false ) ) {
            return false;
        }
        if( !actor.has_trait( trait_DEBUG_HS ) ) {
            const auto &inv = actor.crafting_inventory();
            const auto matches = []( const auto &requirements, const auto &picked ) {
                return requirements.size() == picked.size() &&
                       std::equal( requirements.begin(), requirements.end(), picked.begin(),
                []( const auto &row, const auto &selected ) {
                    return std::any_of( row.begin(), row.end(), [&]( const auto &choice ) {
                        return choice.type == selected.comp.type && choice.count == selected.comp.count;
                    } );
                } );
            };
            const auto allowed = rec.deduped_requirements().feasible_alternatives(
                                     inv, fresh.component_filter(), batch, craft_flags::none );
            if( std::none_of( allowed.begin(), allowed.end(), [&]( const auto *req ) {
                return matches( req->get_components(), fresh.item_selections ) &&
                       matches( req->get_tools(), fresh.tool_selections );
            } ) ) {
                return false;
            }
        }
    }
    // Revalidation of source/charges and placement happen in start_craft.
    // Never rerun the selector here: a vanished option must not switch the
    // player to an ingredient or power source they did not confirm.
    actor.start_craft( fresh, location );
    return static_cast<bool>( actor.activity );
}

bool craft_command::realtime_stock_valid( const inventory &nearby ) const
{
    if( crafter->has_trait( trait_DEBUG_HS ) ) {
        return true;
    }
    if( !check_item_components_missing( nearby ).empty() ) {
        return false;
    }
    // The native deduplicated recipe plans make each material type unique.
    // A tool (or its power supply) must remain usable after those materials are gone.
    const auto spent = [&]( const itype_id &type ) {
        return std::any_of( item_selections.begin(), item_selections.end(), [&]( const auto &sel ) {
            return sel.comp.type == type;
        } );
    };
    const auto available = [&]( const item &it ) {
        return !spent( it.typeId() ) && it.is_owned_by( *crafter, true );
    };
    using charges = std::int64_t;
    struct demand {
        charges held = 0, near = 0, either = 0;
    };
    std::map<itype_id, demand> uses;
    for( const auto &tool : tool_selections ) {
        const auto &id = tool.comp.type;
        if( id.is_null() || !id.is_valid() ) {
            return false;
        }
        if( tool.comp.count <= 0 ) {
            if( !crafter->has_amount( id, 1, false, available ) &&
                nearby.amount_of( id, true, 1, available ) == 0 ) {
                return false;
            }
            continue;
        }
        const charges count = static_cast<charges>( tool.comp.count ) * batch_size * id->charge_factor();
        if( count <= 0 || count > INT_MAX ) {
            return false;
        }
        auto &required = uses[id];
        switch( tool.use_from ) {
            case usage_from::player:
                required.held += count;
                break;
            case usage_from::map:
                required.near += count;
                break;
            case usage_from::both:
                required.either += count;
                break;
            default:
                return false;
        }
    }
    if( uses.empty() ) {
        return true;
    }
    const auto &all = crafter->crafting_inventory();
    const auto own_charges = [&]( const read_only_visitable &inv, const itype_id &id ) {
        charges total = 0;
        inv.visit_items( [&]( const item *it, item * ) {
            if( it->typeId() == id && available( *it ) && !it->is_broken() &&
                !it->has_flag( flag_PSEUDO ) ) {
                total += std::max( 0, it->count_by_charges() ? it->charges : it->ammo_remaining() );
            }
            return VisitResponse::NEXT;
        } );
        return total;
    };
    const auto capacity = [&]( const read_only_visitable &inv, const itype_id &id ) -> charges {
        return inv.charges_of( id, INT_MAX, available );
    };
    // A UPS, a bionic power reserve, or a vehicle battery can be reported
    // under many tool IDs. When no independent allocation is exposed by the
    // native inventory, treat external supply as one shared pool. This is
    // deliberately conservative for several distinct external supplies.
    charges shared_use = 0;
    charges shared_limit = INT_MAX;
    const auto reserve = [&]( charges needed, charges supported ) {
        if( needed > 0 ) {
            shared_use += needed;
            shared_limit = std::min( shared_limit, supported );
        }
    };
    for( const auto &[id, need] : uses ) {
        const charges held = capacity( *crafter, id );
        const charges near = capacity( nearby, id );
        const charges all_stock = capacity( all, id );
        if( need.held > held || need.near > near || need.held + need.near + need.either > all_stock ) {
            return false;
        }
        const charges private_held = std::min( held, own_charges( *crafter, id ) );
        const charges private_near = std::min( near, own_charges( nearby, id ) );
        const charges remaining_private = std::max<charges>( private_held - need.held, 0 ) +
                                          std::max<charges>( private_near - need.near, 0 );
        reserve( need.held - private_held, held - private_held );
        reserve( need.near - private_near, near - private_near );
        reserve( need.either - remaining_private,
                 std::max<charges>( all_stock - private_held - private_near, 0 ) );
    }
    if( shared_use && std::any_of( item_selections.begin(), item_selections.end(), []( const auto &sel ) {
        return sel.comp.type->has_flag( flag_IS_UPS );
    } ) ) {
        return false; // The same portable power source cannot also be consumed as a component.
    }
    return shared_use <= shared_limit;
}

item craft_command::create_in_progress_craft()
{
    // Use up the components and tools
    item_components used;
    std::vector<item_comp> comps_used;
    const bool realtime = get_creature_tracker().continuous_projection();
    const auto save_repeat = [&]( item &project ) {
        if( realtime && longcraft ) {
            std::ostringstream buffer;
            JsonOut out( buffer );
            out.start_object();
            out.member( "items", item_selections );
            out.member( "tools", tool_selections );
            out.end_object();
            project.set_var( "fp3d_repeat_supplies", buffer.str() );
        }
    };
    if( crafter->has_trait( trait_DEBUG_HS ) ) {
        item project( rec, batch_size, used, comps_used );
        save_repeat( project );
        return project;
    }

    if( empty() ) {
        debugmsg( "Warning: attempted to consume items from an empty craft_command" );
        return item();
    }

    inventory map_inv;
    map_inv.form_from_map( crafter->pos_bub(), PICKUP_RANGE, crafter );

    if( realtime ? !realtime_stock_valid( map_inv ) : !check_item_components_missing( map_inv ).empty() ) {
        if( realtime ) {
            crafter->add_msg_if_player( m_info, _( "The selected materials or tools are no longer available together." ) );
        } else {
            debugmsg( "Aborting crafting: couldn't find cached components" );
        }
        return item();
    }

    const auto filter = component_filter();

    if( crafter->is_avatar() && !get_creature_tracker().continuous_projection() &&
        !continue_prompt_liquids( filter ) ) {
        // player cancelled when prompted to unload liquid
        return item();
    }

    for( const auto &it : item_selections ) {
        std::list<item> tmp = sane_consume_items( it, crafter, batch_size, filter );
        for( item &tmp_it : tmp ) {
            if( safe_to_unload_comp( tmp_it ) ) {
                item_location tmp_loc( *crafter, &tmp_it );
                unload_activity_actor::unload( *crafter, tmp_loc );
            }
        }
        for( item &it : tmp ) {
            used.add( it );
        }
    }

    for( const comp_selection<item_comp> &selection : item_selections ) {
        item_comp comp_used = selection.comp;
        comp_used.count *= batch_size;

        //Handle duplicate component requirement
        auto found_it = std::find_if( comps_used.begin(),
        comps_used.end(), [&comp_used]( const item_comp & c ) {
            return c.type == comp_used.type;
        } );
        if( found_it != comps_used.end() ) {
            item_comp &found_comp = *found_it;
            found_comp.count += comp_used.count;
        } else {
            comps_used.emplace_back( comp_used );
        }
    }

    item new_craft( rec, batch_size, used, comps_used );

    save_repeat( new_craft );
    new_craft.set_cached_tool_selections( tool_selections );
    new_craft.set_tools_to_continue( true );
    // Pass true to indicate that we are starting the craft and the remainder should be consumed as well
    crafter->craft_consume_tools( new_craft, 1, true );
    new_craft.set_next_failure_point( *crafter );
    new_craft.set_owner( *crafter );

    return new_craft;
}

skill_id craft_command::get_skill_id()
{
    return rec->skill_used;
}

std::vector<comp_selection<item_comp>> craft_command::check_item_components_missing(
                                        const read_only_visitable &map_inv ) const
{
    std::vector<comp_selection<item_comp>> missing;

    const auto filter = component_filter();

    for( const auto &item_sel : item_selections ) {
        itype_id type = item_sel.comp.type;
        const item_comp component = item_sel.comp;
        const int count = component.count > 0 ? component.count * batch_size : std::abs( component.count );

        if( item::count_by_charges( type ) && count > 0 ) {
            switch( item_sel.use_from ) {
                case usage_from::player:
                    if( !crafter->has_charges( type, count, filter ) ) {
                        missing.push_back( item_sel );
                    }
                    break;
                case usage_from::map:
                    if( !map_inv.has_charges( type, count, filter ) ) {
                        missing.push_back( item_sel );
                    }
                    break;
                case usage_from::both:
                    if( !( crafter->charges_of( type, INT_MAX, filter ) +
                           map_inv.charges_of( type, INT_MAX, filter ) >= count ) ) {
                        missing.push_back( item_sel );
                    }
                    break;
                case usage_from::none:
                case usage_from::cancel:
                case usage_from::num_usages_from:
                    break;
            }
        } else {
            // Counting by units, not charges.
            switch( item_sel.use_from ) {
                case usage_from::player:
                    if( !crafter->has_amount( type, count, false, filter ) ) {
                        missing.push_back( item_sel );
                    }
                    break;
                case usage_from::map:
                    if( !map_inv.has_components( type, count, filter ) ) {
                        missing.push_back( item_sel );
                    }
                    break;
                case usage_from::both:
                    if( !( crafter->amount_of( type, false, std::numeric_limits<int>::max(), filter ) +
                           map_inv.amount_of( type, false, std::numeric_limits<int>::max(), filter ) >= count ) ) {
                        missing.push_back( item_sel );
                    }
                    break;
                case usage_from::none:
                case usage_from::cancel:
                case usage_from::num_usages_from:
                    break;
            }
        }
    }

    return missing;
}

std::vector<comp_selection<tool_comp>> craft_command::check_tool_components_missing(
                                        const read_only_visitable &map_inv ) const
{
    std::vector<comp_selection<tool_comp>> missing;

    for( const auto &tool_sel : tool_selections ) {
        itype_id type = tool_sel.comp.type;
        if( tool_sel.comp.count > 0 ) {
            const int count = tool_sel.comp.count * batch_size;
            switch( tool_sel.use_from ) {
                case usage_from::player:
                    if( !crafter->has_charges( type, count ) ) {
                        missing.push_back( tool_sel );
                    }
                    break;
                case usage_from::map:
                    if( !map_inv.has_charges( type, count ) ) {
                        missing.push_back( tool_sel );
                    }
                    break;
                case usage_from::both:
                case usage_from::none:
                case usage_from::cancel:
                case usage_from::num_usages_from:
                    break;
            }
        } else if( !crafter->has_amount( type, 1 ) && !map_inv.has_tools( type, 1 ) ) {
            missing.push_back( tool_sel );
        }
    }

    return missing;
}
