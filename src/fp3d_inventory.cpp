#include "modern_throw.h"
#include "fp3d_ui_language.h"
#include "fp3d_hotbar.h"
#include "fp3d_placement.h"
#include "fp3d_crafting.h"
#if defined(TILES) && defined(ENABLE_FP3D)
#include <algorithm>
#include <functional>
#include <iterator>
#include <array>
#include "output.h"
#include <utility>
#include "activity_actor_definitions.h"
#include "creature_tracker.h"
#include "realtime_corpse_work.h"
#include "realtime_item_work.h"
#include "fp3d_drink.h"
#include "realtime_maple.h"
#include "realtime_sight.h"
#include "avatar.h"
#include "cata_scope_helpers.h"
#include "ret_val.h"
#include "recipe.h"
#include "recipe_dictionary.h"
#include "fault.h"
#include "fp3d_journal.h"
#include "fp3d_reload_wheel.h"
#include "flag.h"
#include "avatar_action.h"
#include "vehicle.h"
#include "realtime_vehicle.h"
#include "veh_type.h"
#include "vehicle_selector.h"
#include "vpart_position.h"
#include "item.h"
#include "water_tablet_dose.h"
#include "item_info_viewer.h"
#include "item_contents.h"
#include "item_pocket.h"
#include "json.h"
#include "line.h"
#include "map.h"
#include "submap.h"
#include "mapdata.h"
#include "messages.h"
#include "units.h"
#include "itype.h"
#include "realtime_mana.h"
#include "iuse.h"
#include "inventory.h"
#include "iuse_actor.h"
#include "scoped_rng.h"
namespace fp3d_reload_wheel
{
namespace
{
item_location active_target( avatar &you )
{
    const auto held = you.get_wielded_item();
    if( !held || you.activity || you.is_dead_state() || you.in_sleep_state() ) {
        return {};
    }
    if( !held->is_gun() ) {
        return realtime::mana_wand( *held->type ) || realtime::mana_crystal( *held->type ) ?
               held : item_location();
    }
    const gun_mode mode = held->gun_current_mode();
    return mode && !mode.melee() && mode.target != held.get_item() ?
           item_location( held, mode.target ) : held;
}

std::vector<item::reload_option> carried_options( avatar &you, const map &here,
        item_location target )
{
    std::vector<item::reload_option> options;
    if( !target || !target->is_owned_by( you, true ) ) {
        return options;
    }
    const auto append = [&]( const item_location &dest ) {
        // Radius -1 restricts the native search to carried, non-empty sources.
        for( const auto &source : you.find_ammo( *dest, false, -1 ) ) {
            if( source->ammo_current().is_null() || !source->is_owned_by( you, true ) ||
                !fp3d_inventory::accessible( source, you, here ) || !you.can_reload( *dest, &*source ) ) {
                continue;
            }
            options.emplace_back( &you, dest, source );
        }
    };
    append( target );
    if( item *mag = target->magazine_current() ) {
        append( item_location( target, mag ) );
    }
    return options;
}

bool begin( avatar &you, const map &here, const item_location &target,
            const itype_id *type, bool realtime )
{
    if( !target || target != active_target( you ) ) {
        return false;
    }
    auto options = carried_options( you, here, target );
    item::reload_option *best = nullptr;
    for( auto &entry : options ) {
        if( !entry || ( type && entry.ammo->ammo_current() != *type ) ) {
            continue;
        }
        if( !type && you.ammo_location && entry.ammo == you.ammo_location ) {
            best = &entry;
            break;
        }
        if( !best || entry.moves() < best->moves() ) {
            best = &entry;
        }
    }
    if( !best ) {
        if( type || realtime ) {
            add_msg( m_info, _( "No ammunition available to reload." ) );
        }
        return false;
    }
    if( !realtime && target->has_flag( flag_RELOAD_AND_SHOOT ) ) {
        you.ammo_location = best->ammo;
        add_msg( m_info, _( "Selected %s as default ammo for %s." ), best->ammo->tname(), target->tname() );
        return true;
    }
    const int extra = !realtime && target->get_var( "dirt", 0 ) > 7800 ? 2500 : 0;
    you.assign_activity( reload_activity_actor( std::move( *best ), extra ) );
    return static_cast<bool>( you.activity );
}
} // namespace

offer collect( avatar &you, const map &here )
{
    offer result;
    result.target = active_target( you );
    std::vector<int> totals;
    for( const auto &entry : carried_options( you, here, result.target ) ) {
        const auto &source = *entry.ammo;
        const auto type = source.ammo_current();
        const auto it = std::find( result.types.begin(), result.types.end(), type );
        const size_t index = it - result.types.begin();
        if( it == result.types.end() ) {
            result.types.push_back( type );
            totals.push_back( 0 );
        }
        totals[index] += source.is_ammo() ? source.count() : source.ammo_remaining();
    }
    for( size_t i = 0; i < totals.size(); ++i ) {
        result.labels.push_back( item::nname( result.types[i], 1 ) + " ×" + std::to_string( totals[i] ) );
    }
    if( result.target && result.types.empty() ) {
        add_msg( m_info, _( "No ammunition available to reload." ) );
    }
    return result;
}

bool offer::start( avatar &you, const map &here, size_t index, bool realtime ) const
{
    return index < types.size() && begin( you, here, target, &types[index], realtime );
}

bool quick_reload( avatar &you, const map &here, bool realtime )
{
    return begin( you, here, active_target( you ), nullptr, realtime );
}

const char *heading()
{
    return fp3d_ui::text( "Ammo", "选择弹药" );
}

std::vector<fp3d_quick_menu::entry> entries( const std::vector<std::string> &labels,
        const std::vector<itype_id> &types )
{
    std::vector<fp3d_quick_menu::entry> result;
    for( size_t i = 0; i < labels.size(); ++i ) {
        result.push_back( { labels[i].c_str(), labels[i].c_str(), ACTION_NULL, "FP3D_RELOAD_LONG",
                            true, true, i, 0, i < types.size() ? types[i].str() : "" } );
    }
    return result;
}

std::optional<size_t> choose( const offer &options )
{
    if( const auto choice = fp3d_quick_menu::show_context( entries( options.labels, options.types ),
                            heading() ) ) {
        return choice->switch_target;
    }
    return std::nullopt;
}
} // namespace fp3d_reload_wheel

namespace fp3d_inventory
{
namespace
{
std::optional<operation> queued;
std::array<item_location, 8> slots;
std::array<slot_identity, 8> slot_identities;
int chosen_slot = 0;

void remember_slot( int index, const item_location &location )
{
    if( index < 0 || index >= 8 ) {
        return;
    }
    slots[index] = location && !location->is_null() ? location : item_location();
    auto &identity = slot_identities[index];
    identity = {};
    if( !slots[index] ) {
        return;
    }
    identity.type = location->typeId();
    // Display preferences must never change which physical item occupies a slot.
    identity.variant = location->has_itype_variant( false ) ? location->itype_variant().id : std::string();
    identity.invlet = location->invlet;
    identity.valid = true;
}

void refresh_slots( avatar &you )
{
    for( int index = 0; index < 8; ++index ) {
        auto &slot = slots[index];
        const auto &identity = slot_identities[index];
        if( slot && you.has_item( *slot ) && slot->typeId() == identity.type &&
            ( slot->has_itype_variant( false ) ? slot->itype_variant().id : std::string() ) == identity.variant &&
            ( identity.invlet == 0 || slot->invlet == identity.invlet ) ) {
            continue;
        }
        slot = item_location();
        if( !identity.valid ) {
            continue;
        }
        item_location fallback;
        int matches = 0;
        for( const item_location &candidate : you.all_items_loc() ) {
            if( !candidate || candidate->typeId() != identity.type ||
                ( candidate->has_itype_variant( false ) ? candidate->itype_variant().id : std::string() ) != identity.variant ) {
                continue;
            }
            if( identity.invlet == 0 || candidate->invlet == identity.invlet ) {
                slot = candidate;
                break;
            }
            fallback = candidate;
            ++matches;
        }
        if( !slot && matches == 1 ) {
            slot = std::move( fallback );
        }
        if( !slot ) {
            slot_identities[index] = {};
        }
    }
}
}

void scoped_hotbar::exchange()
{
    slots.swap( state.items );
    slot_identities.swap( state.identities );
    std::swap( chosen_slot, state.active );
}

scoped_hotbar::scoped_hotbar( hotbar &bar ) : state( bar )
{
    exchange();
}

scoped_hotbar::~scoped_hotbar()
{
    exchange();
}

static bool has_mendable_fault( const item &object )
{
    return std::any_of( object.faults.begin(), object.faults.end(), []( const fault_id &id ) {
        return id.is_valid() && !id->get_fixes().empty();
    } );
}

bool is_single_repair( const operation &request )
{
    if( request.kind != operation_kind::use || request.activate_relic || request.items.size() != 1 ||
        !request.items.front().first || request.use_method.empty() ) {
        return false;
    }
    if( request.use_method == mend_from_inventory ) {
        return request.items.front().second == 1 && has_mendable_fault( *request.items.front().first );
    }
    const auto *method = request.items.front().first->type->get_use( request.use_method );
    return method && dynamic_cast<const repair_item_actor *>( method->get_actor_ptr() );
}

bool is_deployment( const operation &request )
{
    if( request.kind != operation_kind::use || request.activate_relic || request.items.size() != 1 ||
        !request.items.front().first || request.items.front().second != 1 ) {
        return false;
    }
    if( request.use_method != "deploy_furn" && request.use_method != "deploy_appliance" &&
        request.use_method != "deploy_tent" ) {
        return false;
    }
    // A container must not inherit a deployment action from an item inside it.
    const auto *method = request.items.front().first->type->get_use( request.use_method );
    if( !method ) {
        return false;
    }
    return ( request.use_method == "deploy_tent" &&
             dynamic_cast<const deploy_tent_actor *>( method->get_actor_ptr() ) ) ||
           ( request.use_method == "deploy_furn" &&
             dynamic_cast<const deploy_furn_actor *>( method->get_actor_ptr() ) ) ||
           ( request.use_method == "deploy_appliance" &&
             dynamic_cast<const deploy_appliance_actor *>( method->get_actor_ptr() ) );
}

bool is_realtime_native_use( const operation &request )
{
    if( request.kind != operation_kind::use || request.items.size() != 1 ||
        !request.items.front().first || request.use_method == reload_from_inventory ||
        request.use_method == eject_cell || request.use_method == wash_selected ||
        request.use_method == purify_selected ||
        request.use_method == "heal" || request.use_method == "E_FILE_DEVICE" ||
        request.use_method == "learn_spell" || request.use_method == "MEDITATE" ) {
        return false;
    }
    const item &object = *request.items.front().first;
    if( request.use_method == mend_from_inventory ) {
        return is_single_repair( request );
    }
    if( request.activate_relic ) {
        return object.has_relic_activation();
    }
    if( consume_activity_actor::supports_realtime_consumption( object, request.use_method ) ) {
        return false;
    }
    return !request.use_method.empty() ? object.type->can_use( request.use_method ) :
           object.has_flag( flag_id( "SPLINT" ) );
}

namespace
{
std::optional<item::reload_option> realtime_inventory_reload( const item_location &source,
        const item_location &destination, avatar &you, const map &here )
{
    if( !accessible( source, you, here ) || !accessible( destination, you, here ) ||
        !destination.held_by( you ) || !source->is_owned_by( you, true ) ||
        !destination->is_owned_by( you, true ) || source == destination ) {
        return std::nullopt;
    }
    if( !( source->is_ammo() || source->is_magazine() ) ||
        !( destination->is_magazine() || destination->is_gun() || destination->is_tool() ) ) {
        return std::nullopt;
    }
    std::vector<item::reload_option> choices;
    you.list_ammo( destination, choices, true );
    for( const auto &choice : choices ) {
        if( choice && choice.ammo == source && accessible( choice.target, you, here ) ) {
            return choice;
        }
    }
    return std::nullopt;
}
} // namespace

bool removable_cell( const item_location &device, avatar &who, const map &here )
{
    if( !device || !device->is_tool() || device->is_gun() || device->is_container() ||
        !device->is_owned_by( who, true ) || !accessible( device, who, here ) ||
        device->has_flag( flag_id( "NO_UNLOAD" ) ) ) {
        return false;
    }
    const item *cell = device->magazine_current();
    return cell && !cell->is_irremovable() &&
           ( cell->is_battery() || realtime::mana_crystal( *cell->type ) ||
             ( cell->is_magazine() && cell->ammo_types().count( ammotype( "weldgas" ) ) ) );
}

bool remove_cell( item_location device, avatar &who, const map &here )
{
    return removable_cell( device, who, here ) && who.unload( device );
}

bool wash_one( item_location target, avatar &who, const map &here )
{
    if( !target || !accessible( target, who, here ) || !target->is_owned_by( who, true ) ||
        who.activity || who.is_mounted() || who.fine_detail_vision_mod() > 4 ) {
        return false;
    }
    auto req = washing_requirements_for_volume( target->volume( false, true, target->count() ) );
    who.invalidate_crafting_inventory();
    const auto &inv = who.crafting_inventory();
    for( const auto &kit : who.all_items_loc() ) {
        if( !kit || !realtime::wash_tool_for( *kit, *target ) || !accessible( kit, who, here ) ||
            target.eventually_contains( kit ) || kit.eventually_contains( target ) ) {
            continue;
        }
        for( const char *water : { "water", "water_clean" } ) {
            if( !inv.has_charges( itype_id( water ), req.water, wash_activity_actor::usable_supply ) ) {
                continue;
            }
            for( const char *soap : { "soap", "detergent", "liquid_soap" } ) {
                if( inv.has_charges( itype_id( soap ), req.cleanser, wash_activity_actor::usable_supply ) ) {
                    req.time = std::max( 1, static_cast<int>( req.time *
                                         ( 1.f - who.get_num_crafting_helpers( 3 ) / 10.f ) ) );
                    player_activity wash( wash_activity_actor( { { target, target->count() } }, req ) );
                    wash.str_values = { water, soap };
                    who.assign_activity( wash );
                    if( who.activity.id() != wash.id() ) {
                        return false;
                    }
                    who.activity.values = { 1 };
                    who.activity.targets.push_back( kit );
                    for( const auto &loc : who.activity.targets ) {
                        who.activity.coords.push_back( loc.pos_abs() );
                    }
                    return true;
                }
            }
        }
    }
    return false;
}

std::vector<item_location> realtime_reload_targets( const item_location &source, avatar &you,
        const map &here )
{
    std::vector<item_location> result;
    if( !source || !( source->is_ammo() || source->is_magazine() ) ) {
        return result;
    }
    for( const auto &destination : you.all_items_loc() ) {
        if( realtime_inventory_reload( source, destination, you, here ) ) {
            result.push_back( destination );
        }
    }
    return result;
}

bool start_realtime_inventory_reload( const operation &request, avatar &you, const map &here )
{
    if( request.kind != operation_kind::use || request.use_method != reload_from_inventory ||
        request.items.size() != 1 || request.activate_relic || you.activity ) {
        return false;
    }
    auto choice = realtime_inventory_reload( request.items.front().first, request.destination,
                  you, here );
    if( !choice ) {
        return false;
    }
    you.assign_activity( reload_activity_actor( std::move( *choice ) ) );
    return static_cast<bool>( you.activity );
}

static bool sees_nearby_items( const avatar &you, const map &here, const tripoint_bub_ms &p )
{
    if( &you == &get_avatar() ) {
        return you.sees( here, p ) || realtime::can_inspect_dim_storage( you, here, p );
    }
    // The local avatar's FOV cache cannot represent a guest, even on the same map.
    const auto from = you.pos_bub( here );
    return p == from || here.sees( from, p, 1 );
}

std::vector<placement_tile> placement_tiles( const avatar &who, map &here, bool inventory_sources )
{
    std::vector<placement_tile> result;
    if( who.is_blind() || who.is_dead_state() || who.in_sleep_state() ) {
        return result;
    }
    const auto origin = who.pos_bub( here );
    for( const auto &tile : here.points_in_radius( origin, 1 ) ) {
        if( ( tile == origin && !inventory_sources ) || tile.z() != origin.z() || !here.inbounds( tile ) ||
            !sees_nearby_items( who, here, tile ) || !here.accessible_items( tile ) ||
            !here.could_see_items( tile, who ) ) {
            continue;
        }
        const auto cargo = here.veh_at( tile ).cargo();
        const bool cargo_available = cargo && !cargo->part().is_broken() && !cargo->part().is_cleaner_on();
        if( cargo_available &&
            ( !who.in_vehicle || &cargo->vehicle() == realtime::passenger_vehicle( here, who ) ) ) {
            result.push_back( { here.get_abs( tile ), cargo->info().name(),
                                static_cast<int>( cargo->items().size() ), true } );
        }
        const bool fixture = inventory_sources &&
                             ( storage_furniture( here, tile ) ||
                               ( !here.has_furn( tile ) && realtime::fixed_pickup_storage( here, tile ) ) );
        // The aggregate Ground tab also accepts drops at the viewer's feet.
        if( ( fixture || ( inventory_sources && tile == origin ) ||
              ( !cargo_available && tile != origin ) ) && !who.in_vehicle &&
            here.can_put_items_ter_furn( tile ) && here.has_floor( tile ) &&
            !here.has_flag( ter_furn_flag::TFLAG_DESTROY_ITEM, tile ) ) {
            result.push_back( { here.get_abs( tile ), remove_color_tags( here.name( tile ) ),
                                static_cast<int>( here.i_at( tile ).size() ), false } );
        }
    }
    return result;
}

static item_location visible_pour_source( const model &view, const item_location &selected )
{
    const auto source = realtime::pour_source( selected );
    if( source && source != selected && std::none_of( view.entries.begin(), view.entries.end(),
    [&]( const auto &row ) { return row.location == source; } ) ) {
        return {};
    }
    return source;
}

void append_map_pours( avatar &you, map &here, const model &view, const item_location &selected,
                       std::vector<std::pair<std::string, realtime::liquid_pour>> &containers,
                       std::vector<std::pair<std::string, realtime::liquid_pour>> &ground )
{
    const auto source = visible_pour_source( view, selected );
    if( !source || !source.has_parent() ) {
        return;
    }
    const auto origin = you.pos_bub( here );
    for( const auto &tile : here.points_in_radius( origin, 1, 0 ) ) {
        auto plan = realtime::plan_map_pour( you, here, source, here.get_abs( tile ) );
        if( !plan ) {
            continue;
        }
        const auto offset = tile - origin;
        const std::string direction = tile == origin ? fp3d_ui::text( "At your feet", "脚下" ) :
                                      direction_name( direction_from( origin, tile ) );
        auto label = string_format( "%s / %s (%d,%d)", direction, remove_color_tags( here.name( tile ) ),
                                    offset.x(), offset.y() );
        auto &rows = plan->destination_type == "keg" ? containers : ground;
        rows.emplace_back( std::move( label ), std::move( *plan ) );
    }
}

std::vector<std::pair<std::string, realtime::liquid_pour>> pour_options(
    avatar &you, map &here, const model &view, const item_location &selected, size_t limit )
{
    std::vector<std::pair<std::string, realtime::liquid_pour>> options;
    const auto source = visible_pour_source( view, selected );
    if( source ) {
        for( const auto &candidate : view.entries ) {
            if( options.size() >= limit ) {
                return options;
            }
            if( !candidate.location || !candidate.location->is_watertight_container() ) {
                continue;
            }
            const auto pockets = candidate.location->get_all_contained_pockets();
            for( size_t i = 0; i < pockets.size(); ++i ) {
                auto plan = realtime::plan_liquid_pour( you, source, candidate.location,
                            static_cast<int>( i ) );
                if( !plan || options.size() >= limit ) {
                    continue;
                }
                auto label = string_format( "%zu. %s (%s)", options.size() + 1,
                                            remove_color_tags( candidate.name ),
                                            remove_color_tags( candidate.group ) );
                if( pockets.size() > 1 ) {
                    label += string_format( fp3d_ui::text( " / Pocket %zu", " / 口袋 %zu" ), i + 1 );
                }
                options.emplace_back( std::move( label ), std::move( *plan ) );
            }
        }
        for( auto &plan : realtime::nearby_tank_pours( you, here, source ) ) {
            const auto *tank = plan.destination.veh_cursor();
            if( !tank || options.size() >= limit ) {
                continue;
            }
            const auto offset = plan.destination.pos_abs() - you.pos_abs();
            auto label = string_format( fp3d_ui::text(
                    "%zu. Vehicle tank / %s / %s (%d,%d)", "%zu. 车辆储罐 / %s / %s (%d,%d)" ),
                    options.size() + 1, remove_color_tags( tank->veh.name ),
                    remove_color_tags( tank->veh.part( tank->part ).name() ), offset.x(), offset.y() );
            options.emplace_back( std::move( label ), std::move( plan ) );
        }
    }
    return options;
}

bool accessible( const item_location &location, const avatar &you, const map &here )
{
    // Recheck at execution time, including requests made from a stale menu.
    // The worker must still be able to validate their own activity target.
    return inspectable( location, you, here ) &&
           !( location->is_corpse() && get_creature_tracker().continuous_projection() &&
              realtime::corpse_in_use( *location, &you ) );
}

bool inspectable( const item_location &location, const avatar &you, const map &here )
{
    if( !location || you.is_dead_state() ) {
        return false;
    }
    auto ancestor = location;
    if( get_creature_tracker().continuous_projection() ) {
        ancestor = realtime::open_storage_root( location );
        if( !ancestor ) {
            return false;
        }
    } else {
        while( ancestor.has_parent() ) {
            if( const auto *pocket = ancestor.parent_pocket(); pocket && pocket->sealed() ) {
                return false;
            }
            ancestor = ancestor.parent_item();
        }
    }
    if( location.where_recursive() == item_location::type::character ) {
        return location.held_by( you );
    }
    if( const auto *cursor = ancestor.veh_cursor(); cursor &&
        cursor->veh.part( cursor->part ).is_cleaner_on() ) {
        return false;
    }
    const auto p = location.pos_bub( here );
    if( ancestor.where() == item_location::type::map && realtime::installed_maple_tap( here, p, *ancestor ) ) {
        return false;
    }
    return !you.is_blind() && p.z() == you.posz() && here.inbounds( p ) &&
           square_dist( p, you.pos_bub( here ) ) <= 1 && sees_nearby_items( you, here, p ) &&
           here.accessible_items( p ) && here.could_see_items( p, you );
}

static item_location water_in( item_location vessel, const avatar &who, const map &here )
{
    if( !vessel || !vessel->is_container() || vessel->num_item_stacks() != 1 ||
        !accessible( vessel, who, here ) || !vessel->is_owned_by( who, true ) ) {
        return {};
    }
    item &water = vessel->only_item();
    if( water.typeId() != itype_id( "water" ) || !water.made_of( phase_id::LIQUID ) ||
        water.charges <= 0 || !water.is_owned_by( who, true ) ) {
        return {};
    }
    item_location source( vessel, &water );
    const item_pocket *pocket = source.parent_pocket();
    if( !pocket || !pocket->is_type( pocket_type::CONTAINER ) || pocket->is_forbidden() ||
        pocket->sealed() ) {
        return {};
    }
    return source;
}

int untreated_water( item_location vessel, const avatar &who, const map &here )
{
    const auto water = water_in( vessel, who, here );
    return water ? water->charges : 0;
}

bool purify( avatar &who, map &here, item_location tablets, item_location vessel,
             std::string &feedback )
{
    auto water = water_in( vessel, who, here );
    if( !water || !accessible( tablets, who, here ) || who.is_mounted() || who.activity ||
        !tablets->is_owned_by( who, true ) || tablets->typeId() != itype_id( "pur_tablets" ) ||
        !tablets->type->can_use( "WATER_TABLETS" ) ) {
        feedback = fp3d_ui::text( "Check the tablets and the open water container.",
                                   "请检查净水药片和装有生水的未密封容器。" );
        return false;
    }
    who.invalidate_crafting_inventory();
    const int amount = water->charges;
    const int required = water_tablet_dose::required( amount, water_tablet_dose::capacity( tablets.get_item() ) );
    const int available = who.crafting_inventory().count_item( tablets->typeId() );
    if( available < required ) {
        feedback = string_format( fp3d_ui::text( "%d water needs %d tablets. Available: %d.",
                                  "%d 份水需要 %d 片净水药片，当前可用 %d 片。" ),
                                  amount, required, available );
        return false;
    }
    // The native handler consumes the tablets itself and returns nullopt even on success.
    iuse::purify_water( &who, tablets.get_item(), water );
    who.invalidate_crafting_inventory();
    if( !water || water->typeId() != itype_id( "water_purifying" ) ) {
        feedback = fp3d_ui::text( "Could not start water purification.", "无法开始净化这份水。" );
        return false;
    }
    vessel.on_contents_changed();
    feedback = fp3d_ui::text( "Water is being purified. Wait before drinking.",
                               "已加入净水药片，请等待净化完成后再饮用。" );
    return true;
}

item_location contained_serving( item_location vessel, const avatar &who )
{
    if( !vessel || !vessel->is_container() || vessel->num_item_stacks() != 1 ||
        !vessel->is_owned_by( who, true ) ) {
        return {};
    }
    item &drink = vessel->only_item();
    if( !drink.is_food() || drink.count() <= 0 || !drink.is_owned_by( who, true ) ||
        !consume_activity_actor::supports_realtime_consumption( drink ) ) {
        return {};
    }
    item_location source( vessel, &drink );
    const item_pocket *pocket = source.parent_pocket();
    if( !pocket || !pocket->is_type( pocket_type::CONTAINER ) || pocket->is_forbidden() ) {
        return {};
    }
    if( drink.made_of( phase_id::SOLID ) && !drink.has_own_flag( flag_FROZEN ) &&
        ( pocket->sealed() || pocket->will_spill_if_unsealed() || pocket->watertight() ) ) {
        return source;
    }
    if( !pocket->watertight() || !drink.made_of( phase_id::LIQUID ) ||
        drink.get_comestible()->comesttype != "DRINK" ||
        ( pocket->will_spill_if_unsealed() && drink.count() > 1 &&
                                   vessel.where() != item_location::type::map && !who.is_wielding( *vessel ) ) ) {
        return {};
    }
    return source;
}

item_location contained_drink( item_location vessel, const avatar &who )
{
    const auto serving = contained_serving( vessel, who );
    return serving && serving->made_of( phase_id::LIQUID ) ? serving : item_location();
}

std::vector<use_option> use_options( const item_location &location, const avatar &you, const map &here,
                                     bool realtime )
{
    scoped_rng_restore restore_rng;
    std::vector<use_option> result;
    if( !accessible( location, you, here ) ) { return result; }
    const item &object = *location;
    if( const auto serving = contained_serving( location, you ) ) {
        const bool eat = serving->made_of( phase_id::SOLID ) || serving->has_flag( flag_USE_EAT_VERB );
        result.push_back( { drink_contents, string_format( eat ?
                            fp3d_ui::text( "Eat one serving of %s", "直接食用一份%s" ) :
                            fp3d_ui::text( "Drink one serving of %s", "直接饮用一份%s" ),
                            remove_color_tags( serving->tname() ) ), {}, true, false } );
    }
    if( realtime && has_mendable_fault( object ) ) {
        result.push_back( { mend_from_inventory, fp3d_ui::text( "Mend fault", "修复故障" ),
                            fp3d_ui::text( "Choose a fault to mend.", "选择要修复的故障。" ),
                            !you.is_mounted() && !you.in_vehicle && object.is_owned_by( you, true ) &&
                            you.fine_detail_vision_mod() <= 4, false } );
    }
    // Topical medication needs the same body-part selector as a bandage.
    const bool default_action = !( realtime && object.type->can_use( "heal" ) ) &&
                                !object.is_tool() && !object.type->can_use( "PETFOOD" ) &&
                                ( object.is_medication() || object.is_book() || object.has_flag( flag_id( "SPLINT" ) ) ||
                                  ( object.is_food() && !object.type->has_use() ) );
    if( default_action ) {
        result.push_back( { {}, object.is_book() ? fp3d_ui::text( "Read", "阅读" ) : object.is_medication() ? fp3d_ui::text( "Use Medication", "使用药品" ) : fp3d_ui::text( "Eat / Drink", "食用 / 饮用" ), {}, true, false } );
    } else {
        for( const auto &method : object.type->use_methods ) {
            // Modern realtime has a dedicated two-item, authority-checked
            // picker. The classic action opens nested native dialogs.
            if( realtime && method.first == "GUNMOD_ATTACH" ) {
                continue;
            }
            const auto status = method.second.can_call( you, object, location.pos_bub( here ) );
            const bool powered = object.ammo_sufficient( &you, method.first );
            result.push_back( { method.first, method.second.get_name(), status.success() ?
                                powered ? method.second.get_description() : fp3d_ui::text( "Not enough power or ammunition", "所需能量或弹药不足" ) : status.str(),
                                ( status.success() || ( method.first == "transform" && modern_throw::supported( object ) &&
                                  location.held_by( you ) && !you.is_wielding( object ) &&
                                  you.can_wield( object ).success() ) ) && powered && !object.is_broken(), false } );
        }
        if( object.has_relic_activation() ) {
            const bool invokable = !object.is_tool() || object.type->has_use();
            result.push_back( { {}, fp3d_ui::text( "Activate Relic", "激活遗物" ), invokable ? "" : fp3d_ui::text( "This tool has no usable active function.", "此工具没有可用的主动用途" ), invokable, true } );
        }
    }
    return result;
}

static std::uint64_t pickup_storage_revision( const map &here, const tripoint_bub_ms &p,
        bool track_classic )
{
    if( track_classic ) {
        const auto square = here.maptile_at( p );
        return square.wrapped_submap()->watch_storage( square.pos() );
    }
    return realtime::storage_revision( here, p );
}

pickup_site::pickup_site( map &here, const tripoint_bub_ms &p, std::optional<bool> cargo ) :
    position( here.get_abs( p ) ), terrain( here.ter( p ) ), furniture( here.furn( p ) ),
    bind_cargo( cargo.value_or( true ) )
{
    if( const auto bay = here.veh_at( p ).cargo();
        bind_cargo && bay && !bay->part().is_cleaner_on() ) {
        has_cargo = true;
        vehicle &car = bay->vehicle();
        if( realtime::ensure_part_identity( car, bay->part_index() ) ) {
            chassis = car.get_safe_reference();
            cargo_part = bay->part().realtime_part_id;
        }
        return;
    }
    revision = pickup_storage_revision( here, p, !bind_cargo );
    if( !here.has_furn( p ) && !realtime::fixed_pickup_storage( here, p ) &&
        here.maptile_at( p ).get_item_count() > 0 ) {
        // Bind the same top item that the 3D snapshot displays, even on a pile.
        auto objects = here.i_at( p );
        item &object = *std::prev( objects.end() );
        if( object.is_container() || object.is_corpse() ) {
            loose_container = object.get_safe_reference();
        }
    }
}

bool pickup_site::matches( const map &here ) const
{
    const auto p = here.get_bub( position );
    if( !here.inbounds( p ) || here.ter( p ) != terrain || here.furn( p ) != furniture ||
        !here.accessible_items( p ) ||
        ( !has_cargo && revision != pickup_storage_revision( here, p, !bind_cargo ) ) ) {
        return false;
    }
    if( loose_container ) {
        const auto tile = here.maptile_at( p );
        if( !*loose_container || tile.get_item_count() == 0 ||
            &tile.get_uppermost_item() != loose_container->get() ) {
            return false;
        }
    }
    if( !bind_cargo ) {
        return true;
    }
    const auto cargo = here.veh_at( p ).cargo();
    if( !cargo || cargo->part().is_cleaner_on() ) {
        return !has_cargo;
    }
    return has_cargo && chassis && chassis.get() == &cargo->vehicle() &&
           cargo_part == cargo->part().realtime_part_id;
}

std::optional<size_t> pickup_source_group( const model &view, const pickup_source_key &source )
{
    const auto found = std::find_if( view.groups.begin(), view.groups.end(), [&]( const group &entry ) {
        return entry.nearby && entry.pocket_index < 0 && !entry.source_sprite.empty() &&
               entry.tile == source.first && entry.vehicle == source.second;
    } );
    return found == view.groups.end() ? std::nullopt :
           std::optional<size_t>( found - view.groups.begin() );
}

std::optional<pickup_source_key> placement_receipt::focus( const map &here, const model &view ) const
{
    return completed && moved && site.matches( here ) && pickup_source_group( view, source ) ?
           std::optional<pickup_source_key>( source ) : std::nullopt;
}

namespace
{
thread_local placement_receipt *active_placement = nullptr;

class container_icon_move : public move_items_activity_actor
{
    public:
        container_icon_move( std::vector<item_location> items, std::vector<int> quantities,
                             bool cargo, tripoint_rel_ms offset,
                             const std::shared_ptr<placement_receipt> &receipt ) :
            move_items_activity_actor( std::move( items ), std::move( quantities ), cargo, offset ),
            receipt( receipt ), offset( offset ) {}

        void do_turn( player_activity &act, Character &who ) override {
            if( !receipt->site.matches( get_map() ) ||
                receipt->source.first != who.pos_abs() + offset ) {
                who.add_msg_if_player( m_info, _( "The destination container is no longer available." ) );
                act.set_to_null();
                return;
            }
            const auto previous = std::exchange( active_placement, receipt.get() );
            const on_out_of_scope restore( [previous] { active_placement = previous; } );
            move_items_activity_actor::do_turn( act, who );
        }

        std::unique_ptr<activity_actor> clone() const override {
            return std::make_unique<container_icon_move>( *this );
        }

    private:
        std::shared_ptr<placement_receipt> receipt;
        tripoint_rel_ms offset;
};
} // namespace

bool recording_placement()
{
    return active_placement != nullptr;
}

void record_placement( bool completed )
{
    if( active_placement ) {
        if( completed ) {
            active_placement->completed = true;
        } else {
            active_placement->moved = true;
        }
    }
}

bool follow_cabin_cargo( operation &action, const realtime::cabin_cargo &cargo,
                         const tripoint_abs_ms &displayed, const avatar &you, const map &here )
{
    if( action.kind != operation_kind::place || !action.to_vehicle ||
        action.destination_tile != displayed ) {
        return false;
    }
    const auto current = cargo.resolve( here, you );
    if( !current ) {
        return false;
    }
    action.destination_tile = current;
    action.strict_destination = true;
    return true;
}

bool storage_furniture( const map &here, const tripoint_bub_ms &p )
{
    const furn_id furniture = here.furn( p );
    return here.has_furn( p ) && ( furniture->has_flag( ter_furn_flag::TFLAG_CONTAINER ) ||
                                  ( furniture->has_flag( ter_furn_flag::TFLAG_PLACE_ITEM ) &&
                                    furniture->max_volume > 0_ml && here.can_put_items_ter_furn( p ) ) );
}

model capture( avatar &you, map &here, std::optional<tripoint_abs_ms> nearby_target, bool pickup_view,
               bool cargo_only )
{
    const scoped_item_viewer names( you );
    model result;
    const bool live = get_creature_tracker().continuous_projection();
    std::function<void( item_location, size_t, bool )> append;
    append = [&]( item_location loc, size_t group_index, bool equipped ) {
        if( !loc ) {
            return;
        }
        item &object = *loc;
        const bool near = result.groups[group_index].nearby;
        const int category = object.is_gun() || object.is_melee() ? 1 :
                             object.is_ammo() ? 2 : object.is_medication() ? 4 : object.is_food() ? 3 :
                             object.is_container() ? 6 : object.is_armor() ? 5 : object.is_tool() ? 7 : 8;
        result.groups[group_index].entries.push_back( result.entries.size() );
        result.entries.push_back( { loc, remove_color_tags( object.tname() ), result.groups[group_index].name, near, equipped, category,
                                    units::to_milliliter( object.volume() ) / 1000.0f,
                                    units::to_gram( object.weight() ) / 1000.0f,
                                    live && near && object.is_corpse() && realtime::corpse_in_use( object ) } );
        int number = 0;
        int pocket_index = -1;
        for( item_pocket *pocket : object.get_all_contained_pockets() ) {
            ++pocket_index;
            if( !pocket->is_type( pocket_type::CONTAINER ) ) {
                continue;
            }
            if( ( live && pocket->is_forbidden() && !realtime::is_corpse_loot_pocket( object, *pocket ) ) ||
                ( near && ( pocket->sealed() || ( !pickup_view && !nearby_target && !pocket->transparent() ) ) ) ) {
                // Keep the same number as the seal menu even when earlier pockets are hidden.
                if( live ) {
                    ++number;
                }
                continue;
            }
            const size_t child_group = result.groups.size();
            result.groups.push_back( { remove_color_tags( object.tname() ) + fp3d_ui::text( " / Pocket ", " / 口袋 " ) + std::to_string( ++number ), loc,
                                       units::to_milliliter( pocket->volume_capacity() ) / 1000.0f, 0, near, {} } );
            auto &record = result.groups[child_group];
            const auto pocket_name = pocket->get_name().translated();
            if( !pocket_name.empty() ) {
                record.name += " / " + pocket_name;
            }
            record.used_l = units::to_milliliter( pocket->contains_volume() ) / 1000.0f;
            record.capacity_kg = units::to_gram( pocket->weight_capacity() ) / 1000.0f;
            record.used_kg = units::to_gram( pocket->contains_weight() ) / 1000.0f;
            record.max_length_cm = units::to_millimeter( pocket->get_pocket_data()->max_item_length ) / 10.0f;
            record.sealed = pocket->sealed();
            record.pocket_index = pocket_index;
            for( item *child : pocket->all_items_top() ) {
                // Location points to original storage; rendering never copies an item.
                append( item_location( loc, child ), child_group, false );
            }
        }
    };
    result.groups.push_back( { fp3d_ui::text( "Wielded and Worn", "手持与穿戴" ), {}, 0, 0, false, {} } );
    if( auto weapon = you.get_wielded_item() ) {
        append( weapon, 0, true );
    }
    for( auto loc : you.top_items_loc() ) {
        append( loc, 0, true );
    }
    if( !you.is_blind() ) {
        for( const auto &p : here.points_in_radius( you.pos_bub( here ), 1 ) ) {
            if( ( nearby_target && here.get_abs( p ) != *nearby_target ) ||
                p.z() != you.posz() || !sees_nearby_items( you, here, p ) || !here.accessible_items( p ) ||
                !here.could_see_items( p, you ) ) {
                continue;
            }
            if( !cargo_only ) {
                auto objects = here.i_at( p );
                const auto offset = p - you.pos_bub( here );
                const size_t index = result.groups.size();
                const bool terrain_storage = live && !here.has_furn( p ) &&
                                             realtime::fixed_pickup_storage( here, p );
                const std::string source = here.has_furn( p ) ? here.furn( p ).obj().name() :
                                           terrain_storage ? here.ter( p ).obj().name() :
                                           fp3d_ui::text( "Ground", "地面" );
                result.groups.push_back( { source + " (" + std::to_string( offset.x() ) + "," + std::to_string( offset.y() ) + ") / z=" + std::to_string( p.z() ), {}, 0, 0, true, {}, here.get_abs( p ), false } );
                result.groups[index].capacity_l = units::to_milliliter( here.max_volume( p ) ) / 1000.0f;
                result.groups[index].used_l = units::to_milliliter( objects.stored_volume() ) / 1000.0f;
                if( terrain_storage ) {
                    result.groups[index].source_sprite = here.ter( p ).id().str();
                } else if( storage_furniture( here, p ) ) {
                    result.groups[index].source_sprite = here.furn( p ).id().str();
                }
                for( item &object : objects ) {
                    if( live && realtime::installed_maple_tap( here, p, object ) ) {
                        continue;
                    }
                    append( item_location( map_cursor( p ), &object ), index, false );
                }
            }
            if( const auto cargo = here.veh_at( p ).cargo(); cargo && !cargo->part().is_cleaner_on() ) {
                auto storage = cargo->items();
                const size_t cargo_group = result.groups.size();
                result.groups.push_back( { fp3d_ui::text( "Vehicle / ", "车辆 / " ) + cargo->vehicle().name + " / " + cargo->info().name(), {},
                                           units::to_milliliter( storage.max_volume() ) / 1000.0f,
                                           units::to_milliliter( storage.stored_volume() ) / 1000.0f, true, {}, here.get_abs( p ), true } );
                result.groups[cargo_group].source_sprite = "vp_" + cargo->info().id.str();
                for( item &object : storage ) {
                    append( item_location( vehicle_cursor( cargo->vehicle(), cargo->part_index() ), &object ),
                            cargo_group, false );
                }
            }
        }
    }
    return result;
}

void assign_slot( int index, item_location item )
{
    if( index >= 0 && index < 8 ) {
        remember_slot( index, item );
    }
}
int active_slot()
{
    return chosen_slot;
}
void clear_slots()
{
    slots = {};
    slot_identities = {};
    chosen_slot = 0;
}
void save_slots( const avatar &you, JsonOut &json )
{
    json.member( "fp3d_hotbar" );
    json.start_object();
    json.member( "active", chosen_slot );
    json.member( "slots" );
    json.start_array();
    for( size_t i = 0; i < slots.size(); ++i ) {
        json.start_object();
        const auto &slot = slots[i];
        const auto &identity = slot_identities[i];
        if( identity.valid ) {
            json.member( "type", identity.type );
            json.member( "variant", identity.variant );
            json.member( "invlet", static_cast<int>( identity.invlet ) );
            if( slot && you.has_item( *slot ) && &you == &get_avatar() ) {
                // Native item locations preserve the exact item, including nested pockets.
                json.member( "item", slot );
            } else if( slot && &you != &get_avatar() ) {
                // Guest avatars are outside the global character tracker. Resolve against
                // their own restored inventory, preserving duplicates without a global ID.
                int index = 0;
                you.visit_items( [&]( const item *it, item * ) {
                    if( it == &*slot ) {
                        json.member( "guest_index", index );
                        return VisitResponse::ABORT;
                    }
                    ++index;
                    return VisitResponse::NEXT;
                } );
            }
        }
        json.end_object();
    }
    json.end_array();
    json.end_object();
}
void load_slots( avatar &you, const JsonObject &data )
{
    clear_slots();
    if( !data.has_object( "fp3d_hotbar" ) ) {
        return;
    }
    const JsonObject hotbar = data.get_object( "fp3d_hotbar" );
    chosen_slot = std::clamp( hotbar.get_int( "active", 0 ), 0, 7 );
    int index = 0;
    for( const JsonObject saved : hotbar.get_array( "slots" ) ) {
        if( index >= 8 ) {
            break;
        }
        auto &identity = slot_identities[index];
        if( saved.read( "type", identity.type ) && identity.type.is_valid() ) {
            identity.variant = saved.get_string( "variant", "" );
            identity.invlet = static_cast<char>( saved.get_int( "invlet", 0 ) );
            identity.valid = true;
            if( &you == &get_avatar() ) {
                saved.read( "item", slots[index] );
            } else if( saved.has_member( "guest_index" ) ) {
                int offset = saved.get_int( "guest_index" );
                you.visit_items( [&]( item *it, item * ) {
                    if( offset-- == 0 ) {
                        for( const auto &loc : you.all_items_loc() ) {
                            if( loc && &*loc == it ) {
                                slots[index] = loc;
                                break;
                            }
                        }
                        return VisitResponse::ABORT;
                    }
                    return VisitResponse::NEXT;
                } );
            }
        }
        // Older saves omitted variants when the host hid brand names.
        const auto &restored = slots[index];
        if( identity.valid && identity.variant.empty() && restored &&
            restored->typeId() == identity.type && restored->has_itype_variant( false ) ) {
            identity.variant = restored->itype_variant().id;
        }
        ++index;
    }
    // Inventory and worn containers have already been loaded by Character::load.
    refresh_slots( you );
}
std::vector<std::string> slot_names( avatar &you )
{
    refresh_slots( you );
    std::vector<std::string> names;
    for( const auto &slot : slots ) {
        names.push_back( slot ? remove_color_tags( slot->tname() ) : fp3d_ui::text( "Empty", "空" ) );
    }
    return names;
}
std::vector<slot_icon> slot_icons( avatar &you, bool respect_display_options )
{
    refresh_slots( you );
    std::vector<slot_icon> icons;
    icons.reserve( slots.size() );
    for( auto &slot : slots ) {
        if( slot ) {
            icons.push_back( { slot->typeId().str(), slot->has_itype_variant( respect_display_options ) ?
                               slot->itype_variant().id : std::string() } );
        } else {
            icons.emplace_back();
        }
    }
    return icons;
}

static void clear_slots_for( const drop_locations &items )
{
    for( size_t index = 0; index < slots.size(); ++index ) {
        auto &slot = slots[index];
        if( slot && std::any_of( items.begin(), items.end(), [&]( const drop_location &part ) {
        return slot == part.first;
        } ) ) {
            slot = item_location();
            slot_identities[index] = {};
        }
    }
}
std::optional<operation> select_slot( int index, avatar &you, bool select_immediately )
{
    refresh_slots( you );
    index = ( index + 8 ) % 8;
    if( index < 0 ) {
        return std::nullopt;
    }
    if( select_immediately ) {
        chosen_slot = index;
    }
    if( !slots[index] ) {
        return std::nullopt;
    }
    operation action;
    action.kind = operation_kind::wield;
    action.items.emplace_back( slots[index], select_immediately ? 1 : 0 );
    action.hotbar_slot = index;
    return action;
}

std::string change_realtime_attire( const operation &action, avatar &you, const map &here )
{
    if( action.items.size() != 1 || !accessible( action.items.front().first, you, here ) ||
        !action.items.front().first->is_owned_by( you, true ) ) {
        return _( "The item is no longer available." );
    }
    const auto &[target, quantity] = action.items.front();
    if( action.kind == operation_kind::wear ) {
        if( quantity == target->count() && you.wear( target ) ) {
            return {};
        }
        return fp3d_ui::text( "You can't wear this item.", "无法穿戴该物品。" );
    }
    if( action.kind != operation_kind::takeoff || !target.held_by( you ) ) {
        return _( "The item is no longer available." );
    }
    const auto allowed = you.can_takeoff( *target );
    if( !allowed.success() ) {
        return allowed.str();
    }
    return you.takeoff( target ) ? std::string() : _( "You can't take that item off." );
}

std::string wield_realtime( const operation &action, avatar &you, const map &here )
{
    if( action.items.size() != 1 || !accessible( action.items.front().first, you, here ) ||
        !action.items.front().first->is_owned_by( you, true ) ) {
        return _( "The item is no longer available." );
    }
    item_location target = action.items.front().first;
    item_location previous = you.get_wielded_item();
    const auto select = [&] {
        if( action.hotbar_slot >= 0 && action.hotbar_slot < static_cast<int>( slots.size() ) ) {
            chosen_slot = action.hotbar_slot;
            remember_slot( chosen_slot, you.get_wielded_item() );
        }
    };
    if( previous == target ) {
        select();
        return {};
    }
    const auto allowed = you.can_wield( *target );
    if( !allowed.success() ) {
        return allowed.str();
    }
    const int old_moves = you.get_moves();
    on_out_of_scope restore_moves( [&] { you.set_moves( old_moves ); } );
    std::array<bool, 8> old_slots{};
    std::array<bool, 8> target_slots{};
    refresh_slots( you );
    for( size_t i = 0; i < slots.size(); ++i ) {
        old_slots[i] = previous && slots[i] == previous;
        target_slots[i] = slots[i] == target;
    }

    item old_copy;
    item_location stored;
    bool worn_on_back = false;
    if( previous ) {
        if( previous->has_item( *target ) ) {
            return fp3d_ui::text( "Stow the held container before wielding something inside it.",
                                  "请先收起手持容器，再拿里面的物品。" );
        }
        const auto can_put_away = you.can_unwield( *previous );
        if( !can_put_away.success() ) {
            return can_put_away.str();
        }
        if( realtime::would_spill_on_stow( *previous ) ) {
            return fp3d_ui::text( "The held item would spill. Wielding was unchanged.",
                                  "手持物品收起时会洒出，已取消换手。" );
        }
        old_copy = *previous;
        // The target itself cannot serve as storage: it is about to leave its pocket.
        auto pocket = you.best_pocket( *previous, target.get_item() );
        if( !pocket.second ) {
            pocket = you.best_pocket( *previous, target.get_item(), true );
        }
        if( pocket.second ) {
            item *inserted = nullptr;
            pocket.second->add( old_copy, &inserted );
            if( inserted ) {
                pocket.first.on_contents_changed();
                pocket.second->on_contents_changed();
                stored = item_location( pocket.first, inserted );
            }
        }
        if( !stored && old_copy.is_armor() && !old_copy.has_flag( flag_id( "RESTRICT_HANDS" ) ) ) {
            const auto covered = old_copy.get_covered_sub_body_parts();
            const bool back_slot = std::any_of( covered.begin(), covered.end(), []( const auto &part ) {
                return part.id().str() == "torso_hanging_back";
            } );
            if( back_slot ) {
                if( auto worn = you.wear_item( old_copy, false, true, true, true ) ) {
                    stored = item_location( you, &**worn );
                    worn_on_back = true;
                }
            }
        }
        if( !stored ) {
            return fp3d_ui::text( "No room to stow the held item. Wielding was unchanged.",
                                  "没有位置收纳手持物品，已取消换手。" );
        }
        you.set_wielded_item( item() );
    }

    const int quantity = action.items.front().second;
    const bool split = target->count_by_charges() && quantity > 0 && quantity < target->charges;
    bool wielded;
    if( split ) {
        item portion = *target;
        portion.realtime_item_id = 0;
        portion.charges = quantity;
        wielded = static_cast<Character &>( you ).wield( portion, 0 );
        if( wielded ) {
            target->charges -= quantity;
            target.on_contents_changed();
        }
    } else {
        wielded = static_cast<Character &>( you ).wield( target );
    }
    if( !wielded ) {
        if( stored ) {
            if( worn_on_back ) {
                stored->on_takeoff( you );
            }
            if( old_copy.count_by_charges() && stored->charges > old_copy.charges ) {
                stored->charges -= old_copy.charges;
                stored.on_contents_changed();
            } else {
                stored.remove_item();
            }
            you.set_wielded_item( old_copy );
        }
        return _( "You can't wield that item." );
    }
    for( size_t i = 0; i < slots.size(); ++i ) {
        if( old_slots[i] ) {
            remember_slot( static_cast<int>( i ), stored );
        }
        if( target_slots[i] && !split ) {
            remember_slot( static_cast<int>( i ), you.get_wielded_item() );
        }
    }
    select();
    return {};
}

bool can_insert( const operation &action, avatar &you, const map &here, std::string &error )
{
    if( action.kind != operation_kind::insert || action.items.empty() ) {
        return true;
    }
    if( !accessible( action.destination, you, here ) ) {
        error = fp3d_ui::text( "The destination container is out of reach.", "目标容器无法触及。" );
        return false;
    }
    const auto loc = action.items.front().first;
    if( action.destination == loc ) {
        error = fp3d_ui::text( "You can't put an item inside itself.", "不能把物品放入自身。" );
        return false;
    }
    for( const auto &part : action.items ) {
        if( !accessible( part.first, you, here ) || part.second <= 0 || part.second > part.first->count() ) {
            error = fp3d_ui::text( "This item changed or is out of reach. Reopen the panel.", "物品已变化或无法触及，请重新打开面板。" );
            return false;
        }
        if( part.first == you.get_wielded_item() ) {
            const auto release = you.can_unwield( *part.first );
            if( !release.success() ) {
                error = release.str();
                return false;
            }
        }
        auto ancestor = action.destination;
        while( ancestor ) {
            if( ancestor == part.first ) {
                error = fp3d_ui::text( "You can't put a container inside itself or into one of its contents.", "不能把容器放入自身或其内部。" );
                return false;
            }
            if( !ancestor.has_parent() ) {
                break;
            }
            ancestor = ancestor.parent_item();
        }
    }
    if( get_creature_tracker().continuous_projection() ) {
        for( const auto &part : action.items ) {
            const int index = realtime::insertion_pocket( you, action.destination, *part.first,
                              action.destination_pocket );
            if( index < 0 ) {
                error = fp3d_ui::text( "No open pocket can safely hold this item.",
                                      "没有可安全放入此物品的开放口袋。" );
                return false;
            }
            if( part.first.has_parent() && part.first.parent_item() == action.destination &&
                ( action.destination_pocket < 0 ||
                  action.destination->get_all_contained_pockets()[index]->has_item( *part.first ) ) ) {
                error = fp3d_ui::text( "This item is already in that pocket.", "物品已经在这个口袋中。" );
                return false;
            }
        }
        return true;
    }
    if( action.destination_pocket >= 0 ) {
        const auto pockets = action.destination->get_all_contained_pockets();
        if( static_cast<size_t>( action.destination_pocket ) >= pockets.size() ) {
            error = fp3d_ui::text( "The selected pocket doesn't exist.", "指定口袋不存在。" );
            return false;
        }
        const item_pocket *pocket = pockets[action.destination_pocket];
        if( !pocket->is_type( pocket_type::CONTAINER ) || pocket->sealed() ) {
            error = fp3d_ui::text( "The selected pocket is sealed or unavailable.", "指定口袋已封闭或不可用。" );
            return false;
        }
        for( const auto &part : action.items ) {
            if( part.first.has_parent() && part.first.parent_item() == action.destination &&
                pocket->has_item( *part.first ) ) {
                error = fp3d_ui::text( "This item is already in that pocket.", "物品已经在这个口袋中。" );
                return false;
            }
            item candidate( *part.first );
            if( candidate.count_by_charges() ) {
                candidate.charges = 1;
            }
            if( !pocket->can_contain( candidate ).success() ) {
                error = fp3d_ui::text( "The item doesn't fit in the selected pocket.", "指定口袋无法容纳这件物品。" );
                return false;
            }
        }
    } else {
        for( const auto &part : action.items ) {
            if( part.first.has_parent() && part.first.parent_item() == action.destination ) {
                error = fp3d_ui::text( "This item is already in that container.", "物品已经在此容器内。" );
                return false;
            }
            item candidate( *part.first );
            if( candidate.count_by_charges() ) {
                candidate.charges = action.best_effort ? 1 : part.second;
            }
            if( !action.destination->can_contain_directly( candidate ).success() ) {
                error = fp3d_ui::text( "The item doesn't fit in the destination container.", "目标容器无法容纳这件物品。" );
                return false;
            }
        }
    }
    return true;
}

// Tailoring recipes often have no reverse recipe. In that case use native
// material recovery on just this piece, never the whole stack underfoot.
static bool cut_clothing( avatar &who, item_location target )
{
    if( who.in_vehicle || who.is_mounted() || who.is_underwater() || who.activity ||
        who.is_worn( *target ) || who.is_wielding( *target ) ||
        !can_start_disassembly( *target ) || !realtime_transfer_reachable( target, who ) ) {
        return false;
    }
    for( item_location tool : who.all_items_loc() ) {
        if( !tool || tool == target || tool->is_broken() || !tool.held_by( who ) ||
            !realtime_transfer_reachable( tool, who ) ) {
            continue;
        }
        const auto *use = tool->get_use( "salvage" );
        const auto *method = use ? dynamic_cast<const salvage_actor *>( use->get_actor_ptr() ) : nullptr;
        if( !method || !method->valid_to_cut_up( nullptr, *target ) ) {
            continue;
        }
        if( !get_creature_tracker().continuous_projection() ) {
            return method->try_to_cut_up( who, *tool, target ).has_value();
        }
        player_activity job{ longsalvage_activity_actor( tool ) };
        job.targets = { tool, target };
        job.str_values = { "selected_clothing" };
        who.assign_activity( job );
        return who.activity.id() == job.id();
    }
    return false;
}

bool can_start_disassembly( const item &object )
{
    if( object.is_favorite || object.has_var( "activity_var" ) ||
        object.active || !object.get_var( "contained_name" ).empty() ) {
        return false;
    }
    if( !object.is_disassemblable() ) {
        return !object.ethereal && object.is_armor() && object.empty() &&
               !object.count_by_charges() && object.is_salvageable();
    }
    if( object.typeId() == itype_id( "disassembly" ) ) {
        return object.is_craft() && object.components.size() == 1 &&
               recipe_dictionary::get_uncraft( object.components.begin()->first );
    }
    if( object.count_by_charges() && object.charges <= 0 ) {
        return false;
    }
    if( object.empty() ) {
        return true;
    }
    // Internal charge and device files are not stored cargo.  Native
    // disassembly handles removable cells. Never spill arbitrary contents
    // or prompt the host to unload another player's container.
    if( !object.is_tool() ) {
        return false;
    }
    return object.get_contents().get_pockets( []( const item_pocket &pocket ) {
        if( pocket.empty() || pocket.is_type( pocket_type::MOD ) ||
            pocket.is_type( pocket_type::E_FILE_STORAGE ) ) {
            return false;
        }
        if( pocket.is_type( pocket_type::MAGAZINE ) || pocket.is_type( pocket_type::MAGAZINE_WELL ) ) {
            for( const item *cell : pocket.all_items_top() ) {
                if( cell->typeId() != itype_id( "battery" ) &&
                    !( cell->is_magazine() && cell->is_battery() && !cell->is_irremovable() &&
                       !cell->is_tool() ) ) {
                    return true;
                }
            }
            return false;
        }
        return true;
    } ).empty();
}

bool start_disassembly( avatar &viewer, map &here, const item_location &loc,
                        int requested, int shown )
{
    if( !loc || viewer.activity || !loc->is_owned_by( viewer, true ) ) {
        return false;
    }
    if( !loc->is_disassemblable() ) {
        return shown == 1 && loc->count() == 1 && ( requested == 0 || requested == 1 ) &&
               cut_clothing( viewer, loc );
    }
    const bool cargo = loc.where() == item_location::type::vehicle;
    const auto site = cargo ? realtime::disassembly_cargo_site( viewer, loc ) : std::string();
    if( !get_creature_tracker().continuous_projection() ||
        !can_start_disassembly( *loc ) || viewer.is_worn( *loc ) ||
        !realtime_transfer_reachable( loc, viewer ) ||
        ( cargo ? site.empty() : ( viewer.in_vehicle || !here.can_put_items( loc.pos_bub( here ) ) ) ) ) {
        return false;
    }
    const bool resume = loc->typeId() == itype_id( "disassembly" );
    if( !cargo && loc.where() != item_location::type::map && ( resume || !loc.held_by( viewer ) ) ) {
        return false;
    }
    if( shown != loc->count() || requested < 0 || requested > shown || ( resume && requested ) ) {
        return false;
    }
    const int qty = resume ? loc->get_making_batch_size() : requested ? requested : shown;
    viewer.invalidate_crafting_inventory();
    if( !resume && qty < shown ) {
        if( !loc->count_by_charges() || qty % realtime::disassembly_step( *loc ) != 0 ) {
            return false;
        }
        item portion( *loc );
        portion.charges = qty;
        if( !viewer.can_disassemble( portion, viewer.crafting_inventory() ).success() ) {
            return false;
        }
    } else if( !viewer.can_disassemble( *loc, viewer.crafting_inventory() ).success() ) {
        return false;
    }
    const recipe &r = resume ? loc->get_making() : recipe_dictionary::get_uncraft( loc->typeId() );
    const int64_t cost = r.time_to_craft_moves( viewer, recipe_time_flag::ignore_proficiencies );
    if( qty < 1 || cost < 0 || cost > std::numeric_limits<int>::max() / qty ) {
        return false;
    }
    // Reuse the native non-interactive placement and tool choices. Never
    // open a selection dialog on the host for another player's work.
    player_activity job( disassemble_activity_actor( static_cast<int>( cost * qty ) ) );
    job.targets.push_back( loc );
    job.placement = loc.pos_abs();
    job.position = qty;
    job.index = 0;
    job.str_values = { "realtime_single_disassembly", "realtime_peer_disassembly" };
    if( cargo ) {
        job.str_values.push_back( site );
    }
    viewer.assign_activity( job );
    return viewer.activity.id() == job.id();
}

bool execute( const operation &action, avatar &you, map &here, std::string *error )
{
    const auto fail = [&]( const std::string &message ) {
        if( error ) {
            *error = message;
        } else if( !message.empty() ) {
            add_msg( m_info, message );
        }
        return false;
    };
    if( action.kind == operation_kind::completed ) {
        return true;
    }
    if( action.kind == operation_kind::craft ) {
        std::string crafting_error;
        std::optional<tripoint_bub_ms> position;
        if( action.crafting_position ) {
            position = here.get_bub( *action.crafting_position );
            if( position->z() != you.pos_bub( here ).z() ||
                rl_dist( *position, you.pos_bub( here ) ) > 1 ) {
                return fail( fp3d_ui::text( "The crafting location is out of reach. Reopen the workbench.", "制作位置已无法触及，请重新打开工作台。" ) );
            }
        }
        if( !fp3d_crafting::start( you, action.crafting_recipe, action.crafting_batch, crafting_error,
                                 position, action.repeat_crafting ) ) {
            return fail( crafting_error );
        }
        return true;
    }
    if( action.kind == operation_kind::follower_order ) {
        if( !action.talking_npc_id || !action.destination_tile || !action.follower_command ||
            !fp3d_journal::issue_order( you, here, *action.talking_npc_id, *action.destination_tile,
                                        *action.follower_command ) ) {
            return fail( fp3d_ui::text( "This character is no longer available for that command. Refresh the Companions tab.", "此人物已变化、不可见或无法听从该命令，请刷新队友页。" ) );
        }
        return true;
    }
    if( action.kind == operation_kind::squad_order ) {
        if( !action.follower_command ) {
            return fail( fp3d_ui::text( "No squad command was selected.", "尚未选择小队命令。" ) );
        }
        const int count = fp3d_journal::issue_squad_order( you, here, *action.follower_command );
        if( count == 0 ) {
            return fail( fp3d_ui::text( "No visible companion can follow that command.",
                                        "没有可见队友能听从此命令。" ) );
        }
        if( error ) {
            *error = string_format( fp3d_ui::text( "The command reached %d squad members.", "已有 %d 名队友收到命令。" ),
                                    count );
        }
        return true;
    }
    if( action.kind == operation_kind::insert && action.best_effort && action.items.size() > 1 ) {
        operation batch = action;
        batch.items.clear();
        operation single = action;
        for( const auto &part : action.items ) {
            single.items = { part };
            std::string reason;
            if( can_insert( single, you, here, reason ) ) {
                batch.items.push_back( part );
            }
        }
        if( batch.items.empty() ) {
            return fail( fp3d_ui::text( "None of the selected items fit in the destination container.", "选中的物品都无法放入目标容器。" ) );
        }
        const drop_locations eligible = batch.items;
        batch.items.remove_if( [&]( const drop_location &part ) {
            auto owner = part.first;
            while( owner.has_parent() ) {
                owner = owner.parent_item();
                if( std::any_of( eligible.begin(), eligible.end(), [&]( const drop_location &other ) {
                return owner == other.first;
                } ) ) {
                    return true;
                }
            }
            return false;
        } );
        if( batch.items.size() < action.items.size() ) {
            const auto count = action.items.size() - batch.items.size();
            if( error ) {
                *error = string_format( fp3d_ui::text( "%zu items were not transferred individually.", "%zu 项未单独转移。" ), count );
            }
        }
        // Each item has already been checked. The activity rechecks fit against
        // the current capacity before removing anything from its source.
        for( const auto &part : batch.items ) {
            auto source = part.first;
            if( !avatar_action::check_stealing( you, *source ) ) {
                return fail( fp3d_ui::text( "You're not allowed to move this item.", "没有权限移动该物品。" ) );
            }
        }
        you.assign_activity( insert_item_activity_actor( batch.destination, batch.items ) );
        you.activity.values = { batch.destination_pocket };
        you.activity.str_values = { "fp3d_partial_insert", batch.destination->typeId().str() };
        return true;
    }
    std::string insert_error;
    if( action.kind == operation_kind::insert && !can_insert( action, you, here, insert_error ) ) {
        return fail( insert_error );
    }
    if( action.items.empty() ) {
        return fail( fp3d_ui::text( "No items selected.", "没有选择物品。" ) );
    }
    for( const auto &part : action.items ) {
        if( !accessible( part.first, you, here ) || part.second <= 0 ||
            part.second > part.first->count() ) {
            return fail( fp3d_ui::text( "This item changed or is out of reach. Reopen the panel.", "物品已变化或无法触及，请重新打开面板。" ) );
        }
    }
    // Reject overlapping selection before scheduling an activity: moving a bag
    // and its child in the same batch would otherwise invalidate a later target.
    for( auto it = action.items.begin(); it != action.items.end(); ++it ) {
        for( auto other = std::next( it ); other != action.items.end(); ++other ) {
            auto ancestor = it->first;
            while( ancestor ) {
                if( ancestor == other->first ) {
                    return fail( fp3d_ui::text( "You can't move a container and its contents as separate items at the same time.", "不能同时移动相互包含的物品。" ) );
                }
                if( !ancestor.has_parent() ) {
                    break;
                }
                ancestor = ancestor.parent_item();
            }
            ancestor = other->first;
            while( ancestor.has_parent() ) {
                ancestor = ancestor.parent_item();
                if( ancestor == it->first ) {
                    return fail( fp3d_ui::text( "You can't move a container and its contents as separate items at the same time.", "不能同时移动相互包含的物品。" ) );
                }
            }
        }
    }
    auto loc = action.items.front().first;
    switch( action.kind ) {
        case operation_kind::disassemble: {
            if( action.items.size() != 1 ) {
                return fail( fp3d_ui::text( "Select one disassemblable item.", "请选择一件可拆解的物品。" ) );
            }
            if( !loc->is_disassemblable() ) {
                return cut_clothing( you, loc ) ||
                       fail( fp3d_ui::text( "Carry scissors or a cutting tool, remove and empty the garment.",
                                           "请携带剪刀等可剪裁工具，脱下并清空衣物，且不要手持该衣物。" ) );
            }
            if( !get_creature_tracker().continuous_projection() ) {
                return you.disassemble( loc );
            }
            const int quantity = action.items.front().second;
            if( start_disassembly( you, here, loc, quantity == loc->count() ? 0 : quantity, loc->count() ) ) {
                return true;
            }
            const auto check = you.can_disassemble( *loc, you.crafting_inventory() );
            return fail( check.success() ? fp3d_ui::text( "Cannot disassemble here. Check the item and your current activity.",
                         "当前无法拆解，请检查物品状态、位置和正在进行的活动。" ) : check.str() );
        }
        case operation_kind::pickup:
            you.pick_up( action.items );
            return true;
        case operation_kind::drop:
            for( const auto &part : action.items ) {
                if( !part.first.held_by( you ) ) {
                    return fail( fp3d_ui::text( "You're no longer carrying this item.", "物品已不再由角色持有。" ) );
                }
            }
            you.drop( action.items, you.pos_bub( here ) );
            clear_slots_for( action.items );
            return true;
        case operation_kind::insert:
            for( const auto &part : action.items ) {
                auto ancestor = action.destination;
                while( ancestor ) {
                    if( ancestor == part.first ) {
                        return fail( fp3d_ui::text( "You can't put a container inside itself or into one of its contents.", "不能把容器放入自身或其内部。" ) );
                    }
                    if( !ancestor.has_parent() ) {
                        break;
                    }
                    ancestor = ancestor.parent_item();
                }
            }
            for( const auto &part : action.items ) {
                auto source = part.first;
                if( !avatar_action::check_stealing( you, *source ) ) {
                    return fail( fp3d_ui::text( "You're not allowed to move this item.", "没有权限移动该物品。" ) );
                }
            }
            you.assign_activity( insert_item_activity_actor( action.destination, action.items ) );
            if( action.destination_pocket >= 0 || get_creature_tracker().continuous_projection() ) {
                you.activity.values = { action.destination_pocket };
                you.activity.str_values = { action.destination_pocket < 0 ? "fp3d_auto_insert" :
                                            "fp3d_target_pocket", action.destination->typeId().str() };
            }
            return true;
        case operation_kind::place: {
            if( !action.destination_tile ) {
                return fail( fp3d_ui::text( "That destination is out of reach. Choose another one.", "目的地无法触及，请重新选择。" ) );
            }
            const auto target = here.get_bub( *action.destination_tile );
            if( action.pickup_focus &&
                ( action.pickup_focus->source != pickup_source_key{ *action.destination_tile, action.to_vehicle } ||
                  !action.pickup_focus->site.matches( here ) ) ) {
                return fail( _( "The destination container is no longer available." ) );
            }
            if( target.z() != you.posz() || !here.inbounds( target ) ||
                square_dist( target, you.pos_bub( here ) ) > 1 ||
                ( !you.sees( here, target ) && !realtime::can_inspect_dim_storage( you, here, target ) ) ||
                !here.accessible_items( target ) || !here.could_see_items( target, you ) ) {
                return fail( fp3d_ui::text( "That destination is out of reach. Choose another one.", "目的地无法触及，请重新选择。" ) );
            }
            const auto cargo = here.veh_at( target ).cargo();
            const bool can_place = action.strict_destination ?
                                   ( action.to_vehicle ? cargo && !cargo->part().is_cleaner_on() :
                                     here.can_put_items_ter_furn( target ) ) :
                                   ( ( !action.to_vehicle || cargo ) &&
                                     ( !cargo || !cargo->part().is_cleaner_on() ) && here.can_put_items( target ) );
            if( !can_place ) {
                return fail( fp3d_ui::text( "You can't put items here.", "此处不能放置物品。" ) );
            }
            const bool own = loc.held_by( you );
            for( const auto &part : action.items ) {
                if( part.first.held_by( you ) != own ) {
                    return fail( fp3d_ui::text( "Move carried and nearby items separately.", "请分别移动随身物品和附近物品。" ) );
                }
            }
            const bool directly_equipped = own && ( you.is_worn( *loc ) || loc == you.get_wielded_item() );
            if( own && !action.pickup_focus && !action.best_effort &&
                ( !action.strict_destination || directly_equipped ) ) {
                // Native drop handles worn layers, capacity, spill prompts and cost.
                you.drop( action.items, target );
                clear_slots_for( action.items );
            } else {
                std::vector<item_location> items;
                std::vector<int> quantities;
                for( const auto &part : action.items ) {
                    if( !part.first->made_of_from_type( phase_id::SOLID ) || !part.first->is_owned_by( you, true ) ) {
                        if( action.best_effort ) {
                            continue;
                        }
                        return fail( fp3d_ui::text( "This method only moves solid items you're allowed to use.", "此搬运方式只能移动有权使用的固体物品。" ) );
                    }
                    if( own && ( you.is_worn( *part.first ) || part.first == you.get_wielded_item() ) ) {
                        continue;
                    }
                    if( !part.first.has_parent() && part.first.pos_abs() == *action.destination_tile &&
                        ( part.first.where_recursive() == item_location::type::vehicle ) == action.to_vehicle ) {
                        continue;
                    }
                    items.push_back( part.first );
                    quantities.push_back( part.second );
                }
                if( items.empty() ) {
                    return fail( fp3d_ui::text( "No items to move.", "没有可移动的物品。" ) );
                }
                if( action.best_effort ) {
                    // The actor consumes from the back. Preserve the caller's
                    // order when deciding which items get the remaining space.
                    std::reverse( items.begin(), items.end() );
                    std::reverse( quantities.begin(), quantities.end() );
                }
                const bool strict = action.best_effort || action.strict_destination;
                const bool live = strict && get_creature_tracker().continuous_projection();
                if( live && action.to_vehicle &&
                    ( !cargo || !cargo->vehicle().realtime_entity_id || cargo->part().is_broken() ||
                      !realtime::ensure_part_identity( cargo->vehicle(), cargo->part_index() ) ) ) {
                    return fail( fp3d_ui::text( "The cargo bay is no longer available.", "货舱已不可用。" ) );
                }
                if( action.pickup_focus ) {
                    you.assign_activity( container_icon_move( std::move( items ), std::move( quantities ),
                                         action.to_vehicle, target - you.pos_bub( here ), action.pickup_focus ) );
                } else {
                    you.assign_activity( move_items_activity_actor( std::move( items ), std::move( quantities ),
                                         action.to_vehicle, target - you.pos_bub( here ) ) );
                }
                if( strict ) {
                    you.activity.str_values = { "fp3d_keep_unmoved_items" };
                    if( action.pickup_focus && !live ) {
                        // The classic activity cannot restore a transient storage object
                        // after a load, so it must not fall back to a relative tile.
                        you.activity.str_values.emplace_back( "fp3d_displayed_source" );
                    }
                }
                if( live ) {
                    // A delayed or restored activity must not redirect a drop to
                    // the same relative offset after the player or vehicle moves.
                    you.activity.placement = *action.destination_tile;
                    auto &binding = you.activity.str_values;
                    if( action.to_vehicle ) {
                        binding.push_back( std::to_string( cargo->vehicle().realtime_entity_id ) );
                        binding.push_back( std::to_string( cargo->part().realtime_part_id ) );
                        binding.push_back( cargo->vehicle().get_owner().str() );
                    } else {
                        binding.push_back( here.ter( target ).id().str() );
                        binding.push_back( realtime::storage_fixture_key( here, target ) );
                    }
                }
            }
            return true;
        }
        case operation_kind::stow: {
            if( action.items.size() != 1 || loc != you.get_wielded_item() ||
                !loc->is_owned_by( you, true ) ) {
                return fail( _( "The item is no longer available." ) );
            }
            const auto allowed = you.can_unwield( *loc );
            if( !allowed.success() ) {
                return fail( allowed.str() );
            }
            const char *no_room = fp3d_ui::text( "No suitable pocket in your inventory.",
                                                "背包无合适位置" );
            if( loc->made_of( phase_id::LIQUID ) || realtime::would_spill_on_stow( *loc ) ) {
                return fail( no_room );
            }
            // Exclude the entire held container. Commit the full stack to a
            // compatible pocket before clearing the hand, with no ground fallback.
            refresh_slots( you );
            const auto stored = you.try_add( *loc, loc.get_item(), loc.get_item(), false );
            if( !stored ) {
                return fail( no_room );
            }
            for( size_t i = 0; i < slots.size(); ++i ) {
                if( slots[i] == loc ) {
                    remember_slot( static_cast<int>( i ), stored );
                }
            }
            you.remove_weapon();
            return true;
        }
        case operation_kind::wield: {
            if( !avatar_action::check_stealing( you, *loc ) ) {
                return fail( fp3d_ui::text( "You're not allowed to wield this item.", "没有权限持握该物品。" ) );
            }
            if( loc == you.get_wielded_item() ) {
                return true;
            }
            const bool success = you.wield( loc );
            if( success && action.hotbar_slot >= 0 && action.hotbar_slot < 8 ) {
                remember_slot( action.hotbar_slot, you.get_wielded_item() );
            }
            if( success ) {
                refresh_slots( you );
            }
            return success;
        }
        case operation_kind::wear:
            if( !you.wear( loc, true ) ) {
                return fail( fp3d_ui::text( "You can't wear this item.", "无法穿戴该物品。" ) );
            }
            return true;
        case operation_kind::takeoff:
            return loc.held_by( you ) && you.takeoff( loc );
        case operation_kind::use: {
            if( action.use_method == drink_contents && !action.activate_relic && action.items.size() == 1 ) {
                const auto drink = contained_serving( loc, you );
                if( !drink ) {
                    return fail( fp3d_ui::text( "The serving is no longer available.", "这份食品或饮料已不可用。" ) );
                }
                if( get_creature_tracker().continuous_projection() ) {
                    consume_activity_actor::start_realtime_consumption( you, drink );
                    return consume_activity_actor::is_realtime_consumption( you.activity, you );
                }
                you.assign_activity( consume_activity_actor( drink ) );
                return true;
            }
            if( action.use_method == mend_from_inventory ) {
                if( !get_creature_tracker().continuous_projection() || !is_single_repair( action ) ||
                    you.activity || you.in_vehicle || you.is_mounted() || !realtime_transfer_reachable( loc, you ) ) {
                    return fail( _( "You can't do that right now." ) );
                }
                you.mend_item( item_location( loc ) );
                return true;
            }
            if( action.use_method == purify_selected ) {
                std::string message;
                const bool ok = purify( you, here, loc, action.destination, message );
                if( !ok ) {
                    return fail( message );
                }
                if( error ) {
                    *error = message;
                }
                return true;
            }
            if( action.use_method == eject_cell ) {
                return remove_cell( loc, you, here );
            }
            if( action.use_method == wash_selected ) {
                return wash_one( loc, you, here );
            }
            if( action.use_method == reload_from_inventory ) {
                return start_realtime_inventory_reload( action, you, here ) ||
                       fail( fp3d_ui::text( "The selected item can no longer be loaded.",
                                           "选中的物品现在无法装填。" ) );
            }
            if( action.use_method == "transform" && modern_throw::ready( loc ) &&
                loc.held_by( you ) && !you.is_wielding( *loc ) ) {
                if( !you.wield( loc ) ) {
                    return fail( _( "You can't wield that item." ) );
                }
                loc = you.get_wielded_item();
                if( !modern_throw::ready( loc ) ) {
                    return false;
                }
            }
            const auto options = use_options( loc, you, here );
            const auto choice = std::find_if( options.begin(), options.end(), [&]( const auto &option ) {
                return option.method == action.use_method && option.relic == action.activate_relic && option.enabled;
            } );
            if( choice == options.end() ) { return fail( fp3d_ui::text( "This action is currently unavailable.", "该用途目前无法使用。" ) ); }
            avatar_action::use_item( you, loc, action.use_method, action.activate_relic );
            return true;
        }
        case operation_kind::native:
        case operation_kind::craft:
        case operation_kind::follower_order:
        case operation_kind::squad_order:
            return false;
    }
    return false;
}
void stage( operation action )
{
    queued = std::move( action );
}
bool pending()
{
    return queued.has_value();
}
recipe_id take_craft_recipe()
{
    if( !queued || queued->kind != operation_kind::native || queued->native_action != ACTION_CRAFT ) {
        return {};
    }
    const auto id = queued->crafting_recipe;
    queued.reset();
    return id;
}
construction_group_str_id take_construction_group()
{
    if( !queued || queued->kind != operation_kind::native ||
        queued->native_action != ACTION_CONSTRUCT ||
        !queued->construction_group ) {
        return construction_group_str_id::NULL_ID();
    }
    const auto group = *queued->construction_group;
    queued.reset();
    return group;
}
std::optional<int> take_talking_npc_id()
{
    if( !queued || queued->kind != operation_kind::native || queued->native_action != ACTION_CHAT ) {
        return std::nullopt;
    }
    const auto id = queued->talking_npc_id;
    queued.reset();
    return id;
}
void clear_pending()
{
    queued.reset();
}
bool execute_pending( avatar &you, map &here, std::string *error )
{
    auto action = std::move( queued );
    queued.reset();
    if( action ) {
        return execute( *action, you, here, error );
    }
    return false;
}
}
#endif
