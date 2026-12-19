#include "fp3d_peer_inventory.h"
#include "scoped_crafter.h"
#include "fp3d_peer_view.h"

#if defined(TILES) && defined(ENABLE_FP3D)
#include <atomic>
#include <cmath>
#include "realtime_craft_choices.h"
#include "uilist.h"
#include <algorithm>
#include <sstream>
#include <set>
#include "activity_actor_definitions.h"
#include "item_contents.h"
#include "item_tname.h"
#include "avatar.h"
#include "cata_tiles.h"
#include "sdltiles.h"
#include "bionics.h"
#include "realtime_cooperation.h"
#include "realtime_door_activity.h"
#include "requirements.h"
#include "inventory.h"
#include "auto_pickup.h"
#include "clzones.h"
#include "options.h"
#include "flag.h"
#include "fault.h"
#include "recipe.h"
#include "recipe_dictionary.h"
#include "creature_tracker.h"
#include "uistate.h"
#include <limits>
#include "character_martial_arts.h"
#include "martialarts.h"
#include "fp3d_abilities.h"
#include "fp3d_targeted_bionic.h"
#include "fp3d_admission.h"
#include "cata_scope_helpers.h"
#include "bodypart.h"
#include "mutation.h"
#include "realtime_processor.h"
#include "realtime_pull.h"
#include "mission.h"
#include "game.h"
#include "basecamp.h"
#include "faction.h"
#include "iexamine.h"
#include "monster.h"
#include "monexamine.h"
#include "mtype.h"
#include "npc.h"
#include "npctalk.h"
#include "skill.h"
#include "realtime_collision.h"
#include "fp3d_hud.h"
#include "fp3d_ui_language.h"
#include "item.h"
#include "item_pocket.h"
#include "realtime_corpse_work.h"
#include "realtime_grooming.h"
#include "realtime_item_work.h"
#include "handle_liquid.h"
#include "mapdata.h"
#include "realtime_robot.h"
#include "realtime_device_work.h"
#include "realtime_regions.h"
#include "realtime_tent.h"
#include "realtime_toolmod.h"
#include "realtime_spell_study.h"
#include "magic.h"
#include "iuse_actor.h"
#include "iuse_software.h"
#include "iuse.h"
#include "iteminfo_query.h"
#include "output.h"
#include "omdata.h"
#include "overmap.h"
#include "overmapbuffer.h"
#include "map_scale_constants.h"
#include "scoped_rng.h"
#include "rng.h"
#include "itype.h"
#include "json.h"
#include "json_loader.h"
#include "map.h"
#include "map_selector.h"
#include "vehicle_selector.h"
#include "vehicle.h"
#include "vpart_position.h"
#include "realtime_vehicle.h"
#include "units.h"

namespace fp3d_multiplayer
{
bool inventory_session::tank_offer::operator==( const tank_offer &rhs ) const
{
    // The first string holds a serialized sample. Temperature and rot may
    // change while browsing. Native transfer uses the current liquid.
    const auto &a = *draft;
    const auto &b = *rhs.draft;
    return a.index == b.index && a.targets == b.targets && a.coords == b.coords &&
           a.values == b.values && std::equal( a.str_values.begin() + 1, a.str_values.end(),
                                             b.str_values.begin() + 1, b.str_values.end() );
}

struct implant_target_offer {
    struct site {
        tripoint_abs_ms position;
        ter_str_id terrain;
        furn_str_id furniture;
        std::uint64_t site_revision;
        std::string label;
    };
    character_id owner;
    std::uint64_t entity = 0;
    std::uint64_t revision = 0;
    unsigned uid = 0;
    tripoint_abs_ms origin;
    std::chrono::steady_clock::time_point expires;
    std::vector<site> sites;
};

namespace
{
constexpr size_t max_tank_offers = 128;

struct zone_command {
    const char *verb;
    activity_id order;
    int mask;
};

const zone_command zone_commands[] = {
    { "fertilize_zone", activity_id( "ACT_FERTILIZE_PLOT" ), inventory_snapshot::detail::fertilize_zone },
    { "mop_zone", activity_id( "ACT_MULTIPLE_MOP" ), inventory_snapshot::detail::mop_zone },
    { "fish_zone", activity_id( "ACT_MULTIPLE_FISH" ), inventory_snapshot::detail::fish_zone },
    { "mine_zone", activity_id( "ACT_MULTIPLE_MINE" ), inventory_snapshot::detail::mine_zone },
    { "trees_zone", activity_id( "ACT_MULTIPLE_CHOP_TREES" ), inventory_snapshot::detail::trees_zone },
    { "planks_zone", activity_id( "ACT_MULTIPLE_CHOP_PLANKS" ), inventory_snapshot::detail::planks_zone },
};

int zone_actions( const avatar &viewer, const item_location &loc )
{
    int mask = 0;
    if( !viewer.in_vehicle && loc.held_by( viewer ) ) {
        for( const auto &cmd : zone_commands ) {
            if( realtime::zone_tool_supports( cmd.order, *loc, viewer ) ) {
                mask |= cmd.mask;
            }
        }
    }
    return mask;
}

// Only actions that complete without a local selection dialog can run on the host.
bool direct_mutation( const avatar &viewer, const trait_id &id )
{
    if( realtime::pull_mutation( id ) && ( !get_creature_tracker().continuous_projection() ||
                                         viewer.in_vehicle || viewer.is_mounted() ) ) {
        return false;
    }
    if( !id.is_valid() || !id->activated || !id->deactivated_eocs.empty() ) {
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

bool direct_power( const bionic &bio )
{
    const auto &data = bio.info();
    if( !data.activated || !fp3d_abilities::peer_self_scripts( data.deactivated_eocs ) || data.id.str() == "bio_remote" ) {
        return false;
    }
    if( bio.powered ) {
        return true;
    }
    if( data.spell_on_activate || !fp3d_abilities::peer_self_scripts( data.activated_eocs ) || !data.processed_eocs.empty() ||
        data.has_flag( json_character_flag( "BIONIC_GUN" ) ) ) {
        return false;
    }
    if( data.has_flag( json_character_flag( "BIONIC_WEAPON" ) ) ) {
        return bio.has_weapon();
    }
    // These native branches call a local targeting, analysis, vehicle or liquid
    // menu, teleport the primary reality bubble, or apply primary-avatar immunity.
    static const std::set<std::string> local = { "bio_lighter", "bio_emp",
        "bio_water_extractor", "bio_lockpick", "bio_flashbang", "bio_shockwave", "bio_teleport" };
    return !local.count( data.id.str() );
}

std::shared_ptr<implant_target_offer> offer_implant_sites( avatar &who, map &here, const bionic &bio,
        std::uint64_t revision )
{
    if( !realtime::targeted_implant( bio ) || !who.getID().is_valid() || !who.realtime_entity_id() ||
        realtime::guest_at( who.pos_abs() ) != &who || !who.enough_power_for( bio.id ) ||
        bio.incapacitated_time > 0_turns ) {
        return {};
    }
    auto offer = std::make_shared<implant_target_offer>();
    offer->owner = who.getID();
    offer->entity = who.realtime_entity_id();
    offer->revision = revision;
    offer->uid = bio.get_uid();
    offer->origin = who.pos_abs();
    offer->expires = std::chrono::steady_clock::now() + std::chrono::seconds( 15 );
    for( const auto &tile : here.points_in_radius( who.pos_bub( here ), 1 ) ) {
        const auto pos = here.get_abs( tile );
        if( !realtime::implant_targetable( who, here, bio, pos ) || !guest_sees_tile( who, pos ) ||
            realtime::guest_at( pos ) ) {
            continue;
        }
        auto label = string_format( "%s (%+d, %+d)", here.name( tile ), pos.x() - offer->origin.x(),
                                    pos.y() - offer->origin.y() );
        if( label.size() <= 512 ) {
            offer->sites.push_back( { pos, here.ter( tile ).id(), here.furn( tile ).id(),
                                      realtime::storage_revision( here, tile ), std::move( label ) } );
        }
    }
    return offer;
}

bool commit_implant_site( avatar &who, map &here, bionic &bio, const implant_target_offer &offer,
                          int index )
{
    if( index < 0 || static_cast<size_t>( index ) >= offer.sites.size() ||
        who.getID() != offer.owner || who.realtime_entity_id() != offer.entity ||
        offer.uid != bio.get_uid() || who.pos_abs() != offer.origin ||
        std::chrono::steady_clock::now() >= offer.expires ||
        realtime::guest_at( who.pos_abs() ) != &who ) {
        return false;
    }
    const auto &site = offer.sites[index];
    if( !realtime::implant_targetable( who, here, bio, site.position ) ||
        !guest_sees_tile( who, site.position ) || realtime::guest_at( site.position ) ) {
        return false;
    }
    const auto tile = here.get_bub( site.position );
    return here.ter( tile ).id() == site.terrain && here.furn( tile ).id() == site.furniture &&
           realtime::storage_revision( here, tile ) == site.site_revision &&
           realtime::activate_targeted_implant( who, here, bio, site.position );
}

bool bionic_needs_free_hand( const avatar &viewer, const bionic &bio )
{
    return !bio.powered && bio.info().has_flag( json_character_flag( "BIONIC_WEAPON" ) ) &&
           viewer.is_armed();
}

bool can_slot_weapon( const avatar &viewer, const bionic &bio, const item_location &loc )
{
    return loc && !bio.powered && !bio.has_weapon() && bio.can_install_weapon( *loc ) &&
           loc.held_by( viewer ) && loc->is_owned_by( viewer, true ) &&
           !viewer.is_worn( *loc ) && !loc->has_flag( flag_NO_UNWIELD ) &&
           realtime_transfer_reachable( loc, viewer );
}

std::string marker_key( const tripoint_abs_omt &p )
{
    return "fp3d_private_note_" + std::to_string( p.x() ) + "_" +
           std::to_string( p.y() ) + "_" + std::to_string( p.z() );
}

static bool atlas_bounds( const tripoint_abs_omt &center, int radius )
{
    return center.x() >= -10000000 && center.x() <= 10000000 &&
           center.y() >= -10000000 && center.y() <= 10000000 &&
           center.z() >= -OVERMAP_DEPTH && center.z() <= OVERMAP_HEIGHT &&
           radius >= 4 && radius <= 32;
}

static int atlas_count( int radius )
{
    return ( 2 * radius + 1 ) * ( 2 * radius + 1 );
}

// The cursor counts visited squares, including unknown ones. Empty regions
// require a single reply and never cause an overmap to be generated.
static void write_atlas( JsonOut &out, const avatar &viewer,
                         const std::set<tripoint_abs_omt> &surveyed,
                         const tripoint_abs_omt &center, int radius, int offset )
{
    const int width = 2 * radius + 1;
    int rows = 0;
    size_t bytes = 0;
    out.member( "atlas" );
    out.start_array();
    while( offset < atlas_count( radius ) && rows < 512 && bytes < 48000 ) {
        const auto p = center + tripoint_rel_omt( offset % width - radius, offset / width - radius, 0 );
        ++offset;
        if( !surveyed.count( p ) ) {
            continue;
        }
        const auto terrain = overmap_buffer.ter_existing( p );
        if( terrain == oter_id() ) {
            continue;
        }
        const auto *marker = viewer.maybe_get_value( marker_key( p ) );
        const std::string note = marker ? marker->str() : std::string();
        out.start_array();
        out.write( p );
        out.write( terrain.id().str() );
        out.write( note );
        out.end_array();
        bytes += 48 + terrain.id().str().size() + note.size() * 6;
        ++rows;
    }
    out.end_array();
    out.member( "atlas_next", offset );
}

// An open inventory may outlive a vehicle move. Never take an item
// from the ground or a passing vehicle using a stale nearby-item row.
bool reachable_aboard( const avatar &viewer, map &here, item_location loc )
{
    if( !viewer.in_vehicle ) {
        return true;
    }
    if( !loc ) {
        return false;
    }
    while( loc.has_parent() ) {
        loc = loc.parent_item();
    }
    if( const auto *cursor = loc.veh_cursor() ) {
        return &cursor->veh == realtime::passenger_vehicle( here, viewer );
    }
    return loc.held_by( viewer );
}

bool transfer( avatar &viewer, map &here, item_location loc, bool pickup, int quantity,
               bool allow_wield = true, const fp3d_inventory::placement_tile *destination = nullptr )
{
    if( !loc || !fp3d_inventory::accessible( loc, viewer, here ) ||
        !reachable_aboard( viewer, here, loc ) ||
        !loc->is_owned_by( viewer, true ) || loc->is_bucket_nonempty() ||
        loc->made_of( phase_id::LIQUID ) || quantity < 0 || quantity > loc->count() ) {
        return false;
    }
    const bool partial = quantity > 0 && quantity < loc->count();
    item moved( *loc );
    if( partial ) {
        moved.charges = quantity;
        moved.realtime_item_id = 0;
    }
    if( pickup ) {
        if( ( loc.where_recursive() != item_location::type::map &&
              loc.where_recursive() != item_location::type::vehicle ) ||
            !viewer.can_pickWeight( moved ) || !viewer.try_add( moved, nullptr, nullptr, allow_wield ) ) {
            return false;
        }
    } else {
        const bool held = loc.held_by( viewer );
        const auto source = loc.where_recursive();
        // The ordinary drop verb remains carried-only. The separately authorized
        // place verb can move an exposed item directly between nearby sources.
        if( ( !held && ( !destination || ( source != item_location::type::map &&
                                         source != item_location::type::vehicle ) ) ) ||
            viewer.is_worn( *loc ) || !viewer.can_drop( *loc ).success() ) {
            return false;
        }
        if( !held && !loc.has_parent() && loc.pos_abs() == destination->position &&
            ( source == item_location::type::vehicle ) == destination->cargo ) {
            return false;
        }
        const auto tile = destination ? here.get_bub( destination->position ) : viewer.pos_bub( here );
        if( destination && destination->cargo ) {
            const auto cargo = here.veh_at( tile ).cargo();
            if( !cargo || !cargo->vehicle().add_item( here, cargo->part(), moved ) ) {
                return false;
            }
        } else if( !( destination ? here.can_put_items_ter_furn( tile ) : here.can_put_items( tile ) ) ||
                   here.add_item_or_charges( tile, moved, !destination ).is_null() ) {
            return false;
        }
    }
    if( partial ) {
        loc->mod_charges( -quantity );
        loc.on_contents_changed();
    } else {
        loc.remove_item();
    }
    viewer.invalidate_weight_carried_cache();
    return true;
}

static int leisure_actions( const avatar &viewer, const item_location &loc )
{
    using detail = inventory_snapshot::detail;
    const bool board = loc->type->get_use( "PLAY_GAME" );
    const bool portable = loc->type->get_use( "PORTABLE_GAME" );
    const bool relax = loc->type->get_use( "VIBE" );
    if( !( board || portable || relax ) || loc->is_broken() || !loc.held_by( viewer ) ||
        !realtime_transfer_reachable( loc, viewer ) ) {
        return 0;
    }
    const bool powered = !viewer.is_mounted() && loc->ammo_sufficient( &viewer );
    const bool video = portable && powered && !viewer.is_underwater() &&
                       !viewer.has_trait( trait_id( "ILLITERATE" ) );
    return ( board || video ? detail::play : 0 ) | ( relax && powered ? detail::relax : 0 );
}

// Keep the exact devices and participants in the authority's inventory session.
// Only the names and the selected inventory row cross the wire.
static inventory_session::game_party game_friends( avatar &viewer, const item_location &loc )
{
    inventory_session::game_party party;
    if( !get_creature_tracker().continuous_projection() || viewer.activity ||
        !( leisure_actions( viewer, loc ) & inventory_snapshot::detail::play ) ) {
        return party;
    }
    const bool board = loc->type->get_use( "PLAY_GAME" );
    for( npc &person : g->all_npcs() ) {
        if( person.activity || person.is_hallucination() || person.has_companion_mission() ||
            !person.is_ally( viewer ) || !realtime::npc_available_for_dialogue( person ) ||
            npc_orders::speaking( person ) || !guest_sees_tile( viewer, person.pos_abs() ) ||
            !viewer.sees( get_map(), person ) ||
            !person.can_hear( viewer.pos_bub(), viewer.get_shout_volume() ) ) {
            continue;
        }
        item_location device;
        if( !board ) {
            const auto devices = person.cache_get_items_with( loc->typeId(), []( const item &it ) {
                return !it.is_broken() && it.ammo_sufficient( nullptr );
            } );
            if( devices.empty() ) {
                continue;
            }
            device = item_location( person, devices.front() );
        }
        party.emplace( person.getID().get_value(), device );
    }
    return party;
}

static bool haulable_at_feet( const avatar &viewer, const item_location &loc )
{
    return loc && loc.where() == item_location::type::map && loc.pos_abs() == viewer.pos_abs() &&
           !viewer.is_hauling() && !viewer.in_vehicle && !viewer.is_mounted() && !viewer.is_underwater() &&
           viewer.get_grab_type() == object_type::NONE && loc->is_owned_by( viewer, true ) &&
           loc->made_of_from_type( phase_id::SOLID );
}

static bool can_reel( const avatar &viewer, const item_location &loc )
{
    return loc->link_has_state( link_state::needs_reeling ) && loc.held_by( viewer ) &&
           !loc->is_broken() && loc->link().length > item::LINK_RESPOOL_THRESHOLD &&
           realtime_transfer_reachable( loc, viewer );
}

static bool can_salvage( const avatar &viewer, const item_location &loc )
{
    return loc->get_use( "salvage" ) && loc.held_by( viewer ) && !loc->is_broken() &&
           !viewer.in_vehicle && !viewer.is_mounted() && !viewer.is_underwater() &&
           realtime_transfer_reachable( loc, viewer );
}

// Sealed kegs expose a single liquid through their tap, never a general pickup row.
static std::optional<inventory_session::keg_offer> focused_keg( avatar &viewer, map &here,
        const std::optional<tripoint_abs_ms> &focus )
{
    if( !focus || viewer.activity || viewer.in_vehicle || viewer.is_mounted() || viewer.is_hauling() ||
        viewer.is_underwater() || !here.inbounds( *focus ) || focus->z() != viewer.posz() ||
        square_dist( viewer.pos_abs(), *focus ) > 1 || !guest_sees_tile( viewer, *focus ) ) {
        return std::nullopt;
    }
    const auto tile = here.get_bub( *focus );
    if( here.veh_at( tile ) || !here.furn( tile )->has_examine( iexamine::keg ) ||
        here.furn( tile )->keg_capacity <= 0_ml || !here.accessible_items( tile ) ) {
        return std::nullopt;
    }
    const auto fixture = here.ter( tile ).id().str() + "/" + realtime::storage_fixture_key( here, tile );
    auto stack = here.i_at( tile );
    if( stack.empty() ) {
        return inventory_session::keg_offer{ {}, 0, fixture };
    }
    if( stack.size() != 1 ) {
        return std::nullopt;
    }
    auto &liquid = *stack.begin();
    if( !liquid.made_of( phase_id::LIQUID ) || !liquid.made_of_from_type( phase_id::LIQUID ) ||
        liquid.charges <= 0 || liquid.has_infinite_charges() || !liquid.is_owned_by( viewer, true ) ) {
        return std::nullopt;
    }
    return inventory_session::keg_offer{ item_location( map_cursor( tile ), &liquid ), liquid.charges, fixture };
}

static bool can_drink_from_keg( const inventory_session::keg_offer &keg )
{
    return keg.liquid && keg.liquid->is_food() &&
           consume_activity_actor::supports_realtime_consumption( *keg.liquid );
}

// The tile comes from the active browse session. Never accept a client
// supplied source item or an arbitrary location in the fill command.
static int draw_supply( avatar &viewer, map &here, const std::optional<tripoint_abs_ms> &focus,
                        const std::optional<inventory_session::keg_offer> &keg,
                        const item_location &container, player_activity &draft )
{
    if( !focus || !container || !container->realtime_item_id || !container.held_by( viewer ) ||
        !container->is_watertight_container() || !realtime_transfer_reachable( container, viewer ) ||
        viewer.in_vehicle || viewer.is_mounted() || viewer.is_hauling() || viewer.is_underwater() ||
        viewer.is_blind() || viewer.activity || !here.inbounds( *focus ) ||
        focus->z() != viewer.posz() || square_dist( *focus, viewer.pos_abs() ) > 1 ||
        !guest_sees_tile( viewer, *focus ) ) {
        return 0;
    }
    const auto tile = here.get_bub( *focus );
    if( here.veh_at( tile ) || !here.accessible_items( tile ) ) {
        return 0;
    }
    liquid_dest_opt target;
    target.dest_opt = LD_ITEM;
    target.item_loc = container;
    if( here.furn( tile )->has_examine( iexamine::keg ) ) {
        return keg && keg->liquid ?
               realtime::prepare_map_transfer( draft, viewer, here, tile, *keg->liquid, target ) : 0;
    }
    const auto source = here.liquid_from( tile );
    if( source.is_null() || !source.has_infinite_charges() ||
        !source.made_of( phase_id::LIQUID ) ) {
        return 0;
    }
    return realtime::prepare_map_transfer( draft, viewer, here, tile, source, target );
}

// Discover each vehicle once. Bind the exact source and access tool in a
// native draft kept by the host, including when several tanks look alike.
static void write_tank_supplies( JsonOut &out, avatar &viewer, map &here,
                                 const std::optional<tripoint_abs_ms> &focus,
                                 const std::vector<item_location> &items,
                                 inventory_session::tank_offers &offers )
{
    offers.clear();
    if( !get_creature_tracker().continuous_projection() || viewer.activity ||
        viewer.is_blind() || viewer.is_underwater() || viewer.controlling_vehicle ||
        viewer.is_mounted() || viewer.is_hauling() || viewer.in_sleep_state() ) {
        return;
    }
    std::vector<std::pair<vehicle *, int>> sources;
    for( const auto &tile : here.points_in_radius( viewer.pos_bub( here ), 1, 0 ) ) {
        if( focus && *focus != here.get_abs( tile ) ) {
            continue;
        }
        const auto vp = here.veh_at( tile );
        if( !vp || !guest_sees_tile( viewer, here.get_abs( tile ) ) ) {
            continue;
        }
        auto &car = vp->vehicle();
        if( !car.realtime_entity_id || car.is_locked || !car.is_owned_by( viewer, true ) ||
            !realtime::vehicle_stationary_for_work( car ) ) {
            continue;
        }
        const auto tap = vp->part_with_tool( here, itype_id( "water_faucet" ) );
        const auto found = std::find_if( sources.begin(), sources.end(), [&]( const auto &entry ) {
            return entry.first == &car;
        } );
        if( found == sources.end() ) {
            sources.emplace_back( &car, tap ? static_cast<int>( tap->part_index() ) : -1 );
        } else if( tap ) {
            found->second = static_cast<int>( tap->part_index() );
        }
    }
    if( sources.empty() ) {
        return;
    }
    std::vector<int> containers;
    item_location hose;
    for( size_t i = 0; i < items.size(); ++i ) {
        const auto &loc = items[i];
        if( !loc.held_by( viewer ) ) {
            continue;
        }
        if( loc->realtime_item_id && loc->is_watertight_container() && !loc->any_pockets_sealed() ) {
            containers.push_back( static_cast<int>( i ) );
        }
        if( !hose && loc->realtime_item_id && !loc->is_broken() &&
            loc->has_quality_nonrecursive( quality_id( "HOSE" ) ) &&
            loc->is_owned_by( viewer, true ) && realtime_transfer_reachable( loc, viewer ) ) {
            hose = loc;
        }
    }
    if( containers.empty() ) {
        return;
    }
    size_t budget = max_tank_offers;
    int source_number = 0;
    for( const auto &[car, tap] : sources ) {
        if( tap < 0 && !hose ) {
            continue;
        }
        for( int tank = 0; budget && tank < car->part_count(); ++tank ) {
            const auto &part = car->part( tank );
            if( !liquid_handler::realtime_source_tank( part, nullptr ) || !part.is_available() ||
                !realtime::ensure_part_identity( *car, tank ) ) {
                continue;
            }
            const bool faucet = tap >= 0 && part.ammo_current() == itype_id( "water_clean" );
            if( !faucet && !hose ) {
                continue;
            }
            ++source_number;
            for( const int index : containers ) {
                if( !budget ) {
                    break;
                }
                --budget;
                liquid_dest_opt dest;
                dest.dest_opt = LD_ITEM;
                dest.item_loc = items[index];
                auto draft = std::make_shared<player_activity>();
                const int amount = realtime::prepare_tank_transfer( *draft, viewer, here, *car,
                                   tank, dest, -1, faucet ? tap : -1 );
                if( amount <= 0 ) {
                    continue;
                }
                draft->str_values.back() = faucet ? "peer_faucet" : "peer_hose";
                if( !faucet ) {
                    draft->targets.push_back( hose );
                }
                if( !liquid_handler::validate_realtime_transfer( *draft, viewer, here ) ) {
                    continue;
                }
                if( offers.empty() ) {
                    out.member( "tank_supply" );
                    out.start_array();
                }
                out.start_array();
                out.write( index );
                out.write( amount );
                out.write( draft->get_str_value( 2 ) );
                out.write( faucet );
                out.write( source_number );
                const auto offset = car->abs_part_pos( tank ) - viewer.pos_abs();
                out.write( offset.x() );
                out.write( offset.y() );
                out.end_array();
                offers[index].push_back( { std::move( draft ) } );
            }
        }
    }
    if( !offers.empty() ) {
        out.end_array();
    }
}

static bool loose_cell( const avatar &viewer, const item_location &loc )
{
    if( !loc || !loc->realtime_item_id || !loc->is_battery() || !loc.held_by( viewer ) ||
        loc->is_broken() ||
        !loc->is_owned_by( viewer, true ) || !realtime_transfer_reachable( loc, viewer ) ) {
        return false;
    }
    const auto *pocket = loc.has_parent() ? loc.parent_pocket() : nullptr;
    return !pocket || pocket->is_type( pocket_type::CONTAINER );
}

static bool accepts_cell( const avatar &viewer, const item_location &target, const item &cell )
{
    return target && target->realtime_item_id && target->is_tool() && !target->is_gun() &&
           !target->is_broken() &&
           target.held_by( viewer ) && target->is_owned_by( viewer, true ) &&
           !target->magazine_current() && !target->active && target->can_reload_with( cell, true ) &&
           realtime_transfer_reachable( target, viewer );
}

// Only expose a reversible battery light. Neither the use method nor the
// destination type comes from the peer.
static const iuse_transform *light_switch( const avatar &viewer, map &here, const item_location &loc )
{
    static const ammotype battery( "battery" );
    if( !loc || !loc->realtime_item_id || !loc->is_tool() || loc->is_gun() || loc->is_broken() ||
        !loc.held_by( viewer ) || !loc->is_owned_by( viewer, true ) ||
        !realtime_transfer_reachable( loc, viewer ) ) {
        return nullptr;
    }
    const auto simple_switch = []( const itype &type ) -> const iuse_transform * {
        const auto *method = type.get_use( "transform" );
        const auto *act = method ? dynamic_cast<const iuse_transform *>( method->get_actor_ptr() ) : nullptr;
        return act && act->target_group.is_empty() && act->container.is_empty() &&
               !act->need_fire && act->target_timer == 0_seconds && act->ammo_qty < 0 &&
               act->random_ammo_qty.empty() && act->target.is_valid() && act->target->tool &&
               !act->target->gun && ( act->target->light_emission > 0 ) == act->active ? act : nullptr;
    };
    const auto *next = simple_switch( *loc->type );
    // A detachable cell sits in a magazine well. The well restricts item
    // flags, while the tool definition declares the actual power source.
    if( !next || next->active == loc->active || !loc->type->tool->ammo_id.count( battery ) ||
        !next->target->tool->ammo_id.count( battery ) ) {
        return nullptr;
    }
    const auto *back = simple_switch( *next->target );
    if( !back || back->target != loc->typeId() || back->active != loc->active ||
        !loc->ammo_sufficient( &viewer, "transform" ) ||
        !next->can_use( viewer, *loc, &here, loc.pos_bub( here ) ).success() ) {
        return nullptr;
    }
    return next;
}

static bool crank_charger( const avatar &viewer, const item_location &loc )
{
    static const ammotype battery( "battery" );
    if( !loc->type->get_use( "HAND_CRANK" ) || !loc.held_by( viewer ) ||
        loc->is_broken() || viewer.is_underwater() || !realtime_transfer_reachable( loc, viewer ) ) {
        return false;
    }
    const item *cell = loc->magazine_current();
    return cell && cell->has_flag( flag_RECHARGE ) &&
           loc->ammo_remaining() < loc->ammo_capacity( battery );
}

static bool meditation_item( const avatar &viewer, const item_location &loc )
{
    return loc->type->get_use( "MEDITATE" ) && loc.held_by( viewer ) && !loc->is_broken() &&
           viewer.has_trait( trait_id( "SPIRITUAL" ) ) && realtime_transfer_reachable( loc, viewer ) &&
           loc->ammo_sufficient( &viewer, "MEDITATE" );
}

// Capture a concrete self-service operation. Native item selectors may prompt
// the local player, so reserve the exact resources shown to the remote patient.
static std::optional<inventory_session::operation_offer> operation_for(
    avatar &viewer, map &here, const item_location &module, const std::vector<item_location> &items )
{
    if( !module || !module->type->bionic || !module->realtime_item_id || !module.held_by( viewer ) ||
        viewer.activity || viewer.in_vehicle || viewer.is_mounted() || viewer.is_underwater() ||
        viewer.is_hauling() || viewer.in_sleep_state() || viewer.is_dead_state() ||
        viewer.get_grab_type() != object_type::NONE || viewer.has_effect( efftype_id( "narcosis" ) ) ||
        viewer.has_trait( trait_id( "DEBUG_BIONICS" ) ) ||
        viewer.has_flag( json_character_flag( "MANUAL_CBM_INSTALLATION" ) ) ||
        !get_creature_tracker().continuous_projection() || &viewer == &get_avatar() ||
        !here.has_flag_furn( ter_furn_flag::TFLAG_AUTODOC_COUCH, viewer.pos_bub( here ) ) ||
        !module->is_owned_by( viewer, true ) || module->is_broken() ||
        !realtime_transfer_reachable( module, viewer ) || !viewer.is_installable( module.get_item(), true ).success() ) {
        return std::nullopt;
    }
    const auto &bio = *module->type->bionic;
    if( bio.difficulty <= 0 || bio.difficulty > 100 || !bio.id.is_valid() ||
        !viewer.bionic_installation_issues( bio.id ).empty() ) {
        return std::nullopt;
    }
    inventory_session::operation_offer plan;
    plan.implant = bio.id;
    plan.couch = viewer.pos_abs();
    plan.machine = plan.couch;
    for( const auto &tile : here.points_in_radius( viewer.pos_bub( here ), 1 ) ) {
        if( here.has_flag_furn( ter_furn_flag::TFLAG_AUTODOC, tile ) &&
            realtime::can_reach_door( viewer, here, here.get_abs( tile ) ) ) {
            plan.machine = here.get_abs( tile );
            break;
        }
    }
    if( plan.machine == plan.couch ) {
        return std::nullopt;
    }
    for( const auto &trait : bio.id->canceled_mutations ) {
        if( viewer.has_trait( trait ) ) {
            plan.losses.push_back( viewer.mutation_name( trait ) );
        }
    }
    const bool needs_kit = !viewer.has_flag( json_character_flag( "PAIN_IMMUNE" ) ) &&
                           !viewer.has_bionic( bionic_id( "bio_painkiller" ) );
    itype_id kit_type;
    if( needs_kit ) {
        const int weight = units::to_kilogram( viewer.bodyweight() ) / 10;
        const auto requirements = *requirement_id( "anesthetic" ) * bio.difficulty * 2 * weight;
        const auto &tools = requirements.get_tools();
        if( tools.size() != 1 || tools.front().size() != 1 || !requirements.get_components().empty() ) {
            return std::nullopt;
        }
        const auto &resource = tools.front().front();
        kit_type = resource.type;
        plan.cost = resource.count * kit_type->charge_factor();
        if( plan.cost <= 0 ) {
            return std::nullopt;
        }
    }
    int remaining = plan.cost;
    std::set<const item *> used;
    for( const auto &loc : items ) {
        if( !loc || loc == module || loc->is_broken() ||
            ( loc->typeId() != bio.installation_data && ( !remaining || loc->typeId() != kit_type ) ) ||
            !loc->is_owned_by( viewer, true ) || !realtime_transfer_reachable( loc, viewer ) ||
            !fp3d_inventory::accessible( loc, viewer, here ) || module.eventually_contains( loc ) ||
            loc.eventually_contains( module ) || !used.insert( loc.get_item() ).second ) {
            continue;
        }
        if( remaining && loc->typeId() == kit_type ) {
            // Count only a kit's own supply. Shared power and nearby items
            // cannot be counted once per kit.
            if( loc->has_link_data() || loc->has_flag( flag_id( "USES_NEARBY_AMMO" ) ) ) {
                continue;
            }
            const int take = std::min( remaining, loc->ammo_remaining() );
            if( take > 0 ) {
                plan.kits.emplace_back( loc, take );
                remaining -= take;
            }
        } else if( !plan.program && loc->typeId() == bio.installation_data && !loc->count_by_charges() ) {
            plan.program = loc;
        }
    }
    if( remaining || ( plan.program && std::any_of( plan.kits.begin(), plan.kits.end(),
    [&]( const auto &part ) {
        return part.first.eventually_contains( plan.program ) || plan.program.eventually_contains( part.first );
    } ) ) ) {
        return std::nullopt;
    }
    plan.risk = 100 - bionic_success_chance( true, plan.program ? 10 : -1, bio.difficulty, viewer );
    return plan;
}

static int corpse_actions( avatar &viewer, const item_location &loc )
{
    using detail = inventory_snapshot::detail;
    if( !loc->is_corpse() || loc.where() != item_location::type::map || viewer.in_vehicle ||
        viewer.is_mounted() || viewer.is_underwater() || viewer.is_hauling() ||
        viewer.get_grab_type() != object_type::NONE || !get_creature_tracker().continuous_projection() ||
        loc->has_var( "activity_var" ) || !realtime_transfer_reachable( loc, viewer ) ) {
        return 0;
    }
    if( realtime::corpse_in_use( *loc ) ) {
        return 0;
    }
    static_assert( static_cast<int>( butcher_type::NUM_TYPES ) == 8 );
    return ( loc->can_revive() ? detail::pulp : 0 ) |
           ( realtime::butchery_options( viewer, *loc ) * detail::butcher );
}

static bool tent_kit( const avatar &viewer, const item_location &loc )
{
    return loc && loc->type->can_use( "deploy_tent" ) && !loc->is_broken() &&
           !viewer.in_vehicle && !viewer.is_underwater() && !viewer.is_mounted() &&
           loc.held_by( viewer ) && realtime_transfer_reachable( loc, viewer );
}

static bool can_unfold( const avatar &viewer, const item_location &loc )
{
    return !viewer.in_vehicle && !viewer.is_underwater() && !viewer.is_hauling() &&
           viewer.get_grab_type() == object_type::NONE && loc->type->get_use( "UNFOLD_GENERIC" ) &&
           !loc->get_var( "folded_parts" ).empty() && loc->is_owned_by( viewer, true ) &&
           ( loc.held_by( viewer ) || loc.where() == item_location::type::map );
}

static bool can_start_disassembly( const item &object )
{
    if( object.is_favorite || object.has_var( "activity_var" ) || !object.is_disassemblable() ||
        object.active || !object.get_var( "contained_name" ).empty() ) {
        return false;
    }
    if( object.typeId() == itype_id( "disassembly" ) ) {
        return object.is_craft() && object.components.size() == 1 &&
               recipe_dictionary::get_uncraft( object.components.begin()->first );
    }
    return object.empty() && ( !object.count_by_charges() || object.charges > 0 );
}

static bool start_disassembly( avatar &viewer, map &here, const item_location &loc,
                               int requested, int shown )
{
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

static bool needs_thaw( const item &food )
{
    return food.is_food() && food.has_own_flag( flag_FROZEN ) &&
           !food.has_flag( flag_EDIBLE_FROZEN ) && !food.has_flag( flag_MELTS );
}

static int item_actions( avatar &viewer, const item &object,
                         const std::vector<item_location> *offered = nullptr )
{
    using detail = inventory_snapshot::detail;
    if( !needs_thaw( object ) && consume_activity_actor::supports_realtime_consumption( object ) ) {
        if( object.is_medication() ) {
            const auto tools = realtime::dose_tools( viewer, object );
            if( !tools ) {
                return 0;
            }
            if( offered ) {
                for( const auto &tool : *tools ) {
                    // Magazine wells are not separate inventory rows.
                    if( tool.has_parent() && tool.parent_item()->magazine_current() == tool.get_item() ) {
                        continue;
                    }
                    if( std::find( offered->begin(), offered->end(), tool ) == offered->end() ) {
                        return 0;
                    }
                }
            }
            return detail::dose;
        }
        // Match game_menus::inv::consume_drink, including spoonable drinks.
        return object.get_comestible()->comesttype == "DRINK" && !object.has_flag( flag_USE_EAT_VERB ) ?
               detail::drink : detail::food;
    }
    // The spell picker belongs to the reader's client, never to the host.
    if( object.is_book() && !object.type->can_use( "learn_spell" ) ) {
        return ( viewer.has_identified( object.typeId() ) ? detail::read : detail::skim ) |
               ( viewer.can_study_until_level( object ) ? detail::study : 0 );
    }
    return 0;
}

static const std::array<itype_id, 2> wash_water = { itype_id( "water" ), itype_id( "water_clean" ) };
static const std::array<itype_id, 3> wash_soap = { itype_id( "soap" ), itype_id( "detergent" ),
                                                 itype_id( "liquid_soap" ) };

static int wash_choices( avatar &who, const washing_requirements &req )
{
    if( who.fine_detail_vision_mod() > 4 || who.volume_capacity() < who.volume_carried() ||
        req.water <= 0 || req.cleanser <= 0 ) {
        return 0;
    }
    const auto &inv = who.crafting_inventory();
    int mask = 0;
    for( int i = 0; i < 2; ++i ) {
        if( inv.has_charges( wash_water[i], req.water, wash_activity_actor::usable_supply ) ) {
            for( int j = 0; j < 3; ++j ) {
                if( inv.has_charges( wash_soap[j], req.cleanser, wash_activity_actor::usable_supply ) ) {
                    mask |= 1 << ( i * 3 + j );
                }
            }
        }
    }
    return mask;
}

// The client chooses two rows, never an action id, cost or skill.
static const repair_item_actor *repair_method( avatar &viewer, const item_location &kit,
        const item_location &target, bool materials )
{
    if( !kit || !target || &*kit == &*target || !target.held_by( viewer ) ||
        ( !kit.held_by( viewer ) && ( !target->is_armor() || viewer.in_vehicle ||
                                     kit.where() != item_location::type::map ) ) ||
        !realtime_transfer_reachable( kit, viewer ) || !realtime_transfer_reachable( target, viewer ) ||
        !kit->is_owned_by( viewer, true ) || !target->is_owned_by( viewer, true ) ||
        kit->is_broken() || target->damage() <= 0 || target->is_craft() ) {
        return nullptr;
    }
    for( const auto &entry : kit->type->use_methods ) {
        const auto *method = dynamic_cast<const repair_item_actor *>( entry.second.get_actor_ptr() );
        if( method && method->can_use_tool( viewer, *kit, false ) &&
            method->can_repair_target( viewer, *target, false, materials ) ) {
            return method;
        }
    }
    return nullptr;
}

static bool repeat_mending( const avatar &viewer, const item_location &target,
                            const repair_item_actor &method )
{
    return target && target->is_armor() && target->damage() > target->degradation() &&
           method.repair_chance( viewer, *target, repair_item_actor::RT_REPAIR ).first > 0;
}

static const flag_id hidden_layer( "HIDDEN" );

static int layer_options( const std::vector<item_location> &layers, const item_location &loc )
{
    using info = inventory_snapshot::detail;
    auto it = std::find( layers.begin(), layers.end(), loc );
    if( it == layers.end() || loc->has_flag( flag_INTEGRATED ) ) {
        return 0;
    }
    int mask = info::sortable;
    if( it != layers.begin() && !( *std::prev( it ) )->has_flag( flag_INTEGRATED ) ) {
        mask |= info::inner;
    }
    if( std::next( it ) != layers.end() && !( *std::next( it ) )->has_flag( flag_INTEGRATED ) ) {
        mask |= info::outer;
    }
    if( loc->is_sided() ) {
        mask |= info::sided;
    }
    return loc->has_flag( hidden_layer ) ? mask | info::hidden : mask;
}

static std::optional<std::vector<item_location>> outfit_layers( avatar &viewer, item_location loc )
{
    if( !loc || !loc->type->can_use( "CHANGE_OUTFIT" ) || !loc.held_by( viewer ) ||
        !loc->is_owned_by( viewer, true ) || loc->is_broken() || viewer.is_worn( *loc ) ) {
        return std::nullopt;
    }
    const auto worn = viewer.get_visible_worn_items();
    std::vector<item_location> layers( worn.begin(), worn.end() );
    for( item *piece : loc->all_items_top() ) {
        if( !piece->is_owned_by( viewer, true ) ) {
            return std::nullopt;
        }
        layers.emplace_back( loc, piece );
    }
    if( layers.empty() ) {
        return std::nullopt;
    }
    return layers;
}

static bool carried_document( const avatar &viewer, const item_location &loc )
{
    return loc && loc.held_by( viewer ) && loc->is_owned_by( viewer, true ) && !loc->is_broken();
}

static bool scan_source( const avatar &viewer, const item_location &loc )
{
    return loc && !loc->is_broken() && !loc->is_estorage() && loc->is_estorable() &&
           ( loc.held_by( viewer ) || ( !viewer.in_vehicle && loc.where() == item_location::type::map ) ) &&
           realtime_transfer_reachable( loc, viewer );
}

static bool can_scan( const avatar &viewer, const item_location &reader, const item_location &book )
{
    if( reader == book || !reader->type->get_use( "EBOOKSAVE" ) || !reader->is_estorage() ||
        !reader->ammo_sufficient( &viewer ) || reader->is_broken_on_active() ||
        viewer.is_underwater() || viewer.fine_detail_vision_mod() > 4 ||
        !book->is_estorable() || !book->is_ecopiable() ||
        ( book.has_parent() && book.parent_item()->is_estorage() ) ||
        reader->remaining_ememory() < book->ememory_size() ) {
        return false;
    }
    for( const item *file : reader->efiles() ) {
        if( file->typeId() == book->typeId() ) {
            return false;
        }
    }
    return true;
}

static void binder_options( avatar &who, const item_location &binder,
                            std::vector<inventory_session::document_offer> &options,
                            std::vector<std::string> &labels )
{
    using copy = bookbinder_copy_activity_actor;
    if( !binder->type->get_use( "BINDER_ADD_RECIPE" ) || who.is_underwater() || who.is_mounted() ||
        who.fine_detail_vision_mod() > 4 || !who.has_charges( itype_id( "paper" ), 1 ) ) {
        return;
    }
    const inventory &inv = who.crafting_inventory();
    const auto tools = inv.items_with( [&]( const item &it ) {
        return it.has_flag( flag_WRITE_MESSAGE ) && it.ammo_sufficient( &who ) && it.is_owned_by( who, true );
    } );
    if( tools.empty() ) {
        return;
    }
    const auto saved = binder->get_saved_recipes();
    const auto recipes = who.get_recipes_from_books( inv );
    for( const recipe *r : recipes ) {
        const int pages = copy::pages_for_recipe( *r );
        if( saved.count( r->ident() ) || binder->remaining_ammo_capacity() < pages ||
            !who.has_charges( itype_id( "paper" ), pages ) ) {
            continue;
        }
        const auto capacity = copy::writing_capacity( tools, pages );
        // Allow a partly used pen to contribute alongside another tool.
        for( const auto &first : capacity ) {
            auto remaining = pages;
            std::map<itype_id, int> plan;
            const auto use = [&]( const auto &tool ) {
                if( remaining > 0 && !plan.count( tool.first ) ) {
                    const int count = std::min( remaining, tool.second );
                    plan.emplace( tool.first, count );
                    remaining -= count;
                }
            };
            use( first );
            for( const auto &tool : capacity ) {
                use( tool );
            }
            if( remaining > 0 ) {
                break;
            }
            const inventory_session::document_offer choice{ std::nullopt, binder, {}, r->ident(), plan };
            if( std::find( options.begin(), options.end(), choice ) != options.end() ) {
                continue;
            }
            std::string label = fp3d_ui::text( "Transcribe ", "抄写 " ) + r->result_name();
            for( const auto &[id, count] : plan ) {
                label += " · " + item::nname( id ) + " ×" + std::to_string( count );
            }
            if( label.size() <= 1024 ) {
                labels.push_back( remove_color_tags( label ) );
                options.push_back( choice );
            }
            if( options.size() >= 64 ) {
                return;
            }
        }
    }
}

static bool readable_ebook( const avatar &viewer, const item_location &reader,
                            const item_location &storage, const item_location &book )
{
    return reader && storage && book && reader->is_estorage() && storage->is_estorage() &&
           reader->is_browsed() && storage->is_browsed() && book->is_book() &&
           !book->type->can_use( "learn_spell" ) && book.parent_item() == storage &&
           efile_activity_actor::edevice_has_use( reader.get_item() ) &&
           read_activity_actor::valid_realtime_source( viewer, book, reader );
}

static bool start_document( avatar &viewer, const item_location &reader,
                            const inventory_session::document_offer &offer )
{
    if( !get_creature_tracker().continuous_projection() || !carried_document( viewer, reader ) ||
        ( ( offer.action || offer.recipe ) && !carried_document( viewer, offer.other ) ) ) {
        return false;
    }
    if( offer.action == EF_READ ) {
        auto book = offer.file;
        return readable_ebook( viewer, reader, offer.other, book ) &&
               viewer.read( book, reader, offer.until_level );
    }
    if( offer.recipe ) {
        viewer.invalidate_crafting_inventory();
        std::vector<inventory_session::document_offer> current;
        std::vector<std::string> labels;
        binder_options( viewer, reader, current, labels );
        if( std::find( current.begin(), current.end(), offer ) == current.end() ) {
            return false;
        }
        viewer.assign_activity( bookbinder_copy_activity_actor( reader, *offer.recipe, offer.writing ) );
        return viewer.activity.id() == activity_id( "ACT_BINDER_COPY_RECIPE" );
    }
    if( !offer.action ) {
        auto books = offer.batch;
        if( books.empty() ) {
            books.push_back( offer.other );
        }
        auto space = reader->remaining_ememory();
        for( const auto &book : books ) {
            if( !scan_source( viewer, book ) || !can_scan( viewer, reader, book ) ||
                space < book->ememory_size() ) {
                return false;
            }
            space -= book->ememory_size();
        }
        // The native activity consumes from the back. Start with the first menu entry.
        std::reverse( books.begin(), books.end() );
        viewer.assign_activity( ebooksave_activity_actor( books, reader ) );
        return viewer.activity.id() == activity_id( "ACT_EBOOKSAVE" );
    }
    realtime::device_job job{ reader, { offer.other }, *offer.action, {} };
    if( *offer.action != EF_BROWSE ) {
        job.files = offer.batch;
        if( job.files.empty() ) {
            job.files.push_back( offer.file );
        }
        for( const auto &file : job.files ) {
            if( !file || !file->is_owned_by( viewer, true ) ) {
                return false;
            }
        }
    }
    return realtime::start_device_job( viewer, job );
}

bool available_controller( const avatar &viewer, const item_location &loc )
{
    return loc && loc->type->get_use( "ROBOTCONTROL" ) && loc.held_by( viewer ) &&
           !loc->is_broken() && loc->is_owned_by( viewer, true ) && loc->ammo_sufficient( &viewer ) &&
           realtime::can_read_robot_controller( viewer, *loc );
}

static inventory_session::robot_offers::roster friendly_robots( map &here, bool passive )
{
    inventory_session::robot_offers::roster result;
    for( const monster &bot : g->all_monsters() ) {
        if( realtime::robot_mode_target( bot, here, passive ) ) {
            result.emplace_back( bot.realtime_entity_id(), bot.type->id );
        }
    }
    return result;
}

struct heat_offer {
    inventory_snapshot::heating_option option;
    heater source;
    item_location vessel;
};

static int heating_kinds( const item &it )
{
    if( it.type->get_use( "HEAT_ALL_ITEMS" ) ) {
        return 3;
    }
    return ( it.type->get_use( "HEAT_SOLID_ITEMS" ) ? 1 : 0 ) |
           ( it.type->get_use( "HEAT_LIQUID_ITEMS" ) ? 2 : 0 );
}

static int food_kind( avatar &who, map &here, const item_location &food )
{
    if( !food || !food->is_food() || !food->has_temperature() || food->count() <= 0 ||
        food->has_own_flag( flag_HOT ) || !realtime_transfer_reachable( food, who ) ||
        !reachable_aboard( who, here, food ) ) {
        return 0;
    }
    if( !food->made_of_from_type( phase_id::LIQUID ) ) {
        return 1;
    }
    return food.has_parent() && food.parent_item()->is_watertight_container() ? 2 : 0;
}

// Offer the same heat actions as the local item menu. Bind tools by their
// persistent identities so losing power cannot silently switch fuel sources.
static std::vector<heat_offer> kitchen( avatar &who, map &here,
                                       const std::vector<item_location> &items )
{
    std::vector<heat_offer> result;
    if( who.is_underwater() || who.is_mounted() || who.activity ||
        !get_creature_tracker().continuous_projection() ) {
        return result;
    }
    const quality_id hotplate( "HOTPLATE" );
    const scoped_rng_restore preserve;
    std::vector<heater> sources;
    if( here.has_nearby_fire( who.pos_bub( here ) ) ) {
        sources.push_back( { {}, false, 1, 0, {}, false } );
    }
    for( auto tool : items ) {
        if( !tool || tool->is_broken() || !tool->has_quality( hotplate ) ||
            !realtime_transfer_reachable( tool, who ) || !reachable_aboard( who, here, tool ) ) {
            continue;
        }
        const int cost = tool->ammo_required();
        if( cost <= 0 ) {
            continue;
        }
        const int available = heat_activity_actor::get_available_heater( who, tool );
        if( available >= cost ) {
            sources.push_back( { tool, true, available, cost, {}, false } );
        }
    }
    for( const auto &tile : here.points_in_radius( who.pos_bub( here ), 1 ) ) {
        const auto vp = here.veh_at( tile );
        if( !vp || vp->vehicle().is_locked || !vp->vehicle().is_owned_by( who, true ) ||
            !realtime::vehicle_stationary_for_work( vp->vehicle() ) ||
            !guest_sees_tile( who, here.get_abs( tile ) ) ||
            ( who.in_vehicle && &vp->vehicle() != realtime::passenger_vehicle( here, who ) ) ) {
            continue;
        }
        for( const auto &entry : vp->get_tools( here ) ) {
            const auto &tool = entry.first;
            if( !tool.has_quality( hotplate, 2 ) || tool.type->charges_to_use() <= 0 ) {
                continue;
            }
            heater source{ {}, true, vp->vehicle().connected_battery_power_level( here ).first,
                           tool.type->charges_to_use(), here.get_abs( tile ), true, tool.typeId().str() };
            if( source.available_heater >= source.heating_effect &&
                heat_activity_actor::bind_realtime_heater( source ) ) {
                sources.push_back( std::move( source ) );
            }
        }
    }
    const auto add = [&]( const item_location &vessel, int kinds, heater source ) {
        if( result.size() >= 128 || !kinds ) {
            return;
        }
        std::string key = vessel ? std::to_string( vessel->realtime_item_id ) : "direct";
        std::string label = vessel ? vessel->tname() + " + " : "";
        if( source.pseudo_flag ) {
            key += ":" + source.vehicle_id + ":" + source.part_id + ":" + source.appliance_type;
            label += item::nname( itype_id( source.appliance_type ) ) +
                     string_format( " (%+d,%+d)", source.vpt.x() - who.pos_abs().x(),
                                    source.vpt.y() - who.pos_abs().y() );
        } else if( source.consume_flag ) {
            key += ":" + std::to_string( source.loc->realtime_item_id );
            label = source.loc == vessel ? vessel->tname() : label + source.loc->tname();
        } else {
            source.loc = vessel;
            key += ":fire";
            label += fp3d_ui::text( "Nearby fire", "附近火源" );
        }
        const int capacity = vessel && vessel->has_pocket_type( pocket_type::CONTAINER ) ?
                             units::to_milliliter( vessel->max_containable_volume() ) : 0;
        if( label.size() <= 1024 && key.size() <= 512 ) {
            result.push_back( { { key, label, kinds, capacity, source.heating_effect, source.available_heater },
                                std::move( source ), vessel } );
        }
    };
    for( const auto &source : sources ) {
        if( source.pseudo_flag ) {
            add( {}, heating_kinds( item( itype_id( source.appliance_type ) ) ), source );
        }
    }
    for( const auto &vessel : items ) {
        if( !vessel || result.size() >= 128 || vessel->is_broken() ||
            !heating_kinds( *vessel ) || !vessel->container_type_pockets_empty() ||
            !realtime_transfer_reachable( vessel, who ) || !reachable_aboard( who, here, vessel ) ) {
            continue;
        }
        const bool powered = vessel->has_quality( hotplate );
        for( const auto &source : sources ) {
            if( powered ? source.loc != vessel :
                ( source.loc && !source.loc->has_quality( hotplate, 2 ) ) ) {
                continue;
            }
            add( vessel, heating_kinds( *vessel ), source );
        }
    }
    return result;
}

static int hot_capacity( avatar &who, map &here, const item_location &food,
                         const item_location &container )
{
    if( !food || !container || !container->is_watertight_container() ||
        !container->container_type_pockets_empty() || container == food ||
        container.eventually_contains( food ) || !container->realtime_item_id ||
        !realtime_transfer_reachable( container, who ) || !reachable_aboard( who, here, container ) ) {
        return 0;
    }
    item sample( *food );
    sample.heat_up();
    const int limit = std::min( food->count(), container->get_remaining_capacity_for_liquid( sample, who ) );
    if( limit <= 0 ) {
        return 0;
    }
    item trial( *container );
    return trial.fill_with( sample, limit, false, false, true, false, false ) == limit ? limit : 0;
}

static bool heat_selected( avatar &who, map &here, const std::vector<item_location> &items,
                           const drop_locations &foods, const std::string &key, int cost,
                           const item_location &output )
{
    const auto choices = kitchen( who, here, items );
    const auto offer = std::find_if( choices.begin(), choices.end(), [&]( const auto &row ) {
        return row.option.key == key;
    } );
    if( offer == choices.end() || cost < 0 || ( !offer->option.capacity_ml &&
            ( foods.size() != 1 || foods.front().second != 1 ) ) ) {
        return false;
    }
    units::mass frozen = 0_gram;
    units::mass normal = 0_gram;
    units::volume total = 0_ml;
    for( const auto &[food, count] : foods ) {
        if( count <= 0 || !food || count > food->count() ||
            ( count != food->count() && !food->count_by_charges() ) ||
            !( food_kind( who, here, food ) & offer->option.kinds ) ||
            food == offer->vessel || food == offer->source.loc ) {
            return false;
        }
        const auto volume = food->volume( false, true, count );
        const auto mass = food->weight( false, false ) / food->count() * count;
        if( volume <= 0_ml || volume > units::from_milliliter( std::numeric_limits<int>::max() ) - total ||
            mass <= 0_gram || mass > 1000_kilogram - frozen - normal ) {
            return false;
        }
        total += volume;
        ( food->has_own_flag( flag_FROZEN ) && !food->has_own_flag( flag_EATEN_COLD ) ?
          frozen : normal ) += mass;
    }
    auto req = heating_requirements_for_weight( frozen, normal, total );
    if( req.ammo <= 0 || static_cast<int64_t>( req.ammo ) * offer->option.cost_per_use != cost ||
        cost > offer->option.remaining ) {
        return false;
    }
    req.time *= 1.0f - who.get_num_crafting_helpers( 3 ) / 10.0f;
    std::vector<item_location> outputs( foods.size() );
    if( output ) {
        if( foods.size() != 1 || food_kind( who, here, foods.front().first ) != 2 ||
            ( offer->source.consume_flag && output == offer->source.loc ) ||
            hot_capacity( who, here, foods.front().first, output ) < foods.front().second ) {
            return false;
        }
        outputs.front() = output;
    }
    return heat_activity_actor::start_realtime_batch( who, foods, req, offer->source, offer->vessel, outputs );
}

bool apply( avatar &viewer, map &here, const JsonObject &obj, inventory_session &session,
            std::string &feedback, std::string &description,
            std::optional<fp3d_inventory::pickup_source_key> &placement_focus )
{
    const int index = obj.get_int( "index", -1 );
    const int quantity = obj.get_int( "quantity", 0 );
    const int shown_count = obj.get_int( "shown", -1 );
    const int minutes = obj.get_int( "minutes", -1 );
    std::vector<int> batch;
    if( obj.has_member( "indices" ) && !obj.read( "indices", batch ) ) {
        return false;
    }
    const auto verb = obj.get_string( "verb" );
    const int slot = obj.get_int( "slot", -1 );
    const int target = obj.get_int( "target", -1 );
    const int pocket = obj.get_int( "pocket", -1 );
    const auto item_revision = obj.has_member( "item_revision" ) ?
                               obj.get_member( "item_revision" ).get_uint64() : 0;
    if( obj.get_member( "revision" ).get_uint64() != session.revision ||
        item_revision != session.item_revision ||
        viewer.activity ||
        viewer.in_sleep_state() || viewer.is_dead_state() || viewer.is_mounted() || viewer.controlling_vehicle ) {
        return false;
    }
    if( verb == "drink_keg" ) {
        const auto keg = focused_keg( viewer, here, session.focus );
        return viewer.pos_abs() == session.menu_origin && keg && keg == session.keg &&
               can_drink_from_keg( *keg ) &&
               realtime::start_map_drink( viewer, here, here.get_bub( *session.focus ), keg->liquid );
    }
    if( verb == "pickup_many" || verb == "haul_many" ) {
        if( batch.empty() || batch.size() > 2048 ) {
            return false;
        }
        std::set<const item *> unique;
        std::vector<item_location> selected;
        const auto nearby = fp3d_inventory::capture( viewer, here, session.focus, true );
        std::map<const item *, item_location> sources;
        for( const auto &entry : nearby.entries ) {
            if( entry.nearby && entry.location ) {
                sources.emplace( &*entry.location, entry.location );
            }
        }
        for( int id : batch ) {
            if( id < 0 || static_cast<size_t>( id ) >= session.items.size() ) {
                return false;
            }
            const auto &source = session.items[id];
            if( !source || !sources.count( &*source ) ||
                !unique.insert( &*source ).second ) {
                return false;
            }
            selected.push_back( sources.at( &*source ) );
        }
        if( verb == "haul_many" ) {
            if( !get_creature_tracker().continuous_projection() || viewer.pos_abs() != session.menu_origin ||
                !here.sees_some_items( viewer.pos_bub( here ), viewer ) ||
                std::any_of( selected.begin(), selected.end(), [&]( const item_location &source ) {
                return !haulable_at_feet( viewer, source ) || !fp3d_inventory::accessible( source, viewer, here );
            } ) ) {
                return false;
            }
            viewer.start_hauling( selected );
            return viewer.is_hauling();
        }
        // Never move a bag and its contents as two independent pickups.
        for( auto parent : selected ) {
            while( parent.has_parent() ) {
                parent = parent.parent_item();
                if( !parent || unique.count( &*parent ) ) {
                    return false;
                }
            }
        }
        size_t moved = 0;
        for( const auto &source : selected ) {
            if( transfer( viewer, here, source, true, 0 ) ) {
                ++moved;
            }
        }
        if( moved < batch.size() ) {
            feedback = std::string( fp3d_ui::text( "Picked up ", "已拿取 " ) ) +
                       std::to_string( moved ) + " / " + std::to_string( batch.size() );
        }
        return moved > 0;
    }
    if( index < 0 || static_cast<size_t>( index ) >= session.items.size() ) {
        return false;
    }
    auto loc = session.items[index];
    // A map stack can move or change owner while the panel is open.
    const auto current = fp3d_inventory::capture( viewer, here, session.focus, true );
    const auto match = std::find_if( current.entries.begin(), current.entries.end(), [&]( const auto &entry ) {
        return loc && entry.location && &*entry.location == &*loc;
    } );
    if( match == current.entries.end() ) {
        return false;
    }
    loc = match->location;
    const bool allowed = verb == "inspect" ? fp3d_inventory::inspectable( loc, viewer, here ) :
                         fp3d_inventory::accessible( loc, viewer, here );
    if( !allowed || !reachable_aboard( viewer, here, loc ) ) {
        return false;
    }
    if( verb == "pickup_rule" ) {
        using rules = auto_pickup::guest_rules;
        rules policy( viewer );
        if( !get_creature_tracker().continuous_projection() || !loc->realtime_item_id ||
            obj.get_member( "item" ).get_uint64() != loc->realtime_item_id ||
            obj.get_int( "flags" ) != policy.flags ||
            obj.get_bool( "included" ) != policy.includes( *loc ) ) {
            return false;
        }
        if( slot == 0 ) {
            const bool add = !policy.includes( *loc );
            rules::set_item( viewer, *loc, add );
            if( add ) {
                policy.flags |= rules::enabled;
            }
        } else if( slot == rules::enabled || slot == rules::adjacent ||
                   slot == rules::owned || slot == rules::safe ) {
            policy.flags ^= slot;
        } else if( slot == 16 || slot == 17 ) {
            const std::string rule = obj.get_string( "pattern" );
            if( !policy.append( ( slot == 16 ? "+" : "-" ) + rule ) ) {
                return false;
            }
            if( slot == 16 ) {
                policy.flags |= rules::enabled;
            }
        } else if( slot >= 32 && slot - 32 < static_cast<int>( policy.patterns.size() ) ) {
            if( obj.get_string( "pattern" ) != policy.patterns[slot - 32] ) {
                return false;
            }
            policy.patterns.erase( policy.patterns.begin() + ( slot - 32 ) );
        } else {
            return false;
        }
        policy.weight = std::clamp( obj.get_int( "max_weight", 0 ), 0, 100 );
        policy.volume = std::clamp( obj.get_int( "max_volume", 0 ), 0, 100 );
        policy.save( viewer );
        return true;
    }
    if( verb == "inspect" ) {
        // The default DESCRIPTION query can execute a snippet on the local avatar.
        // Limit remote inspection to native read-only fields and the type description.
        using part = iteminfo_parts;
        static const iteminfo_query fields( std::vector<part>{
            part::BASE_CATEGORY, part::BASE_MOD_SRC, part::BASE_VOLUME, part::BASE_WEIGHT,
            part::BASE_LENGTH, part::BASE_EMEMORY, part::BASE_MATERIAL, part::BASE_AMOUNT,
            part::ARMOR_LAYER, part::ARMOR_WARMTH, part::ARMOR_COVERAGE, part::ARMOR_MATERIALS,
            part::CONTAINER_DETAILS, part::TOOL_CHARGES, part::TOOL_CAPACITY,
            part::QUALITIES, part::DESCRIPTION_FLAGS, part::DESCRIPTION_CONDUCTIVITY
        } );
        const scoped_rng_restore preserve;
        std::vector<iteminfo> info;
        description = remove_color_tags( loc->tname() + "\n" + loc->type->description.translated() +
                                         "\n" + loc->info( info, &fields, 1 ) );
        return true;
    }
    if( !loc->is_owned_by( viewer, true ) ) {
        return false;
    }
    if( verb == "switch_light" ) {
        const auto *next = light_switch( viewer, here, loc );
        if( !next || obj.get_member( "item" ).get_uint64() != loc->realtime_item_id ||
            obj.get_bool( "on" ) != next->active || obj.get_string( "from" ) != loc->typeId().str() ) {
            return false;
        }
        // invoke_item's return value indicates removal, not a successful switch.
        viewer.invoke_item( &*loc, "transform", loc.pos_bub( here ) );
        return loc && loc->active == next->active && loc->typeId() == next->target;
    }
    if( verb == "insert_cell" ) {
        if( slot < 0 || static_cast<size_t>( slot ) >= session.items.size() ||
            !session.cells.count( { index, slot } ) || !loose_cell( viewer, loc ) ) {
            return false;
        }
        const auto &device = session.items[slot];
        if( !accepts_cell( viewer, device, *loc ) ||
            obj.get_member( "cell" ).get_uint64() != loc->realtime_item_id ||
            obj.get_member( "device" ).get_uint64() != device->realtime_item_id ) {
            return false;
        }
        fp3d_inventory::operation action;
        action.kind = fp3d_inventory::operation_kind::use;
        action.items.emplace_back( loc, 1 );
        action.destination = device;
        action.use_method = fp3d_inventory::reload_from_inventory;
        return fp3d_inventory::start_realtime_inventory_reload( action, viewer, here );
    }
    if( verb == "confirm_implant" ) {
        const auto offered = session.operations.find( index );
        if( offered == session.operations.end() || slot != offered->second.risk ||
            obj.get_member( "module" ).get_uint64() != loc->realtime_item_id ) {
            return false;
        }
        auto plan = operation_for( viewer, here, loc, session.items );
        if( !plan || !( *plan == offered->second ) ) {
            return false;
        }
        const itype &type = *loc->type;
        const auto duration = type.bionic->difficulty * 20_minutes;
        const int skill = plan->program ? 10 : -1;
        // Preflight every deduction on private contents before touching the
        // first kit. No player input or world tick runs between these passes.
        for( const auto &[kit, count] : plan->kits ) {
            item copy( *kit );
            if( copy.ammo_consume( count, here, kit.pos_bub( here ), nullptr ) != count ) {
                return false;
            }
        }
        for( auto &[kit, count] : plan->kits ) {
            kit->ammo_consume( count, here, kit.pos_bub( here ), &viewer );
        }
        // There is no menu or simulation yield between payment and assignment.
        viewer.introduce_into_anesthesia( duration, viewer, plan->cost > 0 );
        loc.remove_item();
        if( plan->program ) {
            plan->program.remove_item();
        }
        viewer.invalidate_crafting_inventory();
        viewer.mod_moves( -to_moves<int>( 1_minutes ) );
        viewer.install_bionics( type, viewer, true, skill );
        viewer.activity.coords = { plan->couch, plan->machine };
        return viewer.activity.id().str() == "ACT_OPERATION";
    }
    drop_locations work_batch;
    if( verb == "wash" || verb == "batch_heat" || verb == "place" ||
        ( verb == "insert" && !batch.empty() ) ) {
        if( viewer.pos_abs() != session.menu_origin || viewer.is_mounted() ||
            batch.empty() || batch.size() > session.items.size() ||
            std::find( batch.begin(), batch.end(), index ) == batch.end() ||
            ( ( verb == "wash" || verb == "batch_heat" ) &&
              ( viewer.is_underwater() || !get_creature_tracker().continuous_projection() ) ) ) {
            return false;
        }
        const auto stacks = obj.get_array( "stacks" );
        if( stacks.size() != batch.size() ) {
            return false;
        }
        std::set<const item *> unique;
        for( size_t i = 0; i < batch.size(); ++i ) {
            const int row = batch[i];
            if( row < 0 || static_cast<size_t>( row ) >= session.items.size() ) {
                return false;
            }
            const auto &target = session.items[row];
            const auto expected = stacks.get_array( i );
            if( !target || expected.size() != 2 || !target->realtime_item_id ||
                expected[0].get_uint64() != target->realtime_item_id || expected.get_int( 1 ) != target->count() ||
                target->count() <= 0 || !unique.insert( target.get_item() ).second ||
                !realtime_transfer_reachable( target, viewer ) || !reachable_aboard( viewer, here, target ) ||
                std::none_of( current.entries.begin(), current.entries.end(), [&]( const auto &entry ) {
                    return entry.location && entry.location == target;
                } ) ) {
                return false;
            }
            work_batch.emplace_back( target, target->count() );
        }
        // Like local multi-insert, move a selected container and its contents
        // once, not as separate stacks. Other verbs reject overlapping input.
        const auto nested_in_selection = [&]( const drop_location &entry ) {
            auto parent = entry.first;
            while( parent.has_parent() ) {
                parent = parent.parent_item();
                if( !parent || unique.count( parent.get_item() ) ) {
                    return true;
                }
            }
            return false;
        };
        if( verb == "insert" ) {
            work_batch.remove_if( nested_in_selection );
        } else if( std::any_of( work_batch.begin(), work_batch.end(), nested_in_selection ) ) {
            return false;
        }
    }
    if( verb == "place" ) {
        tripoint_abs_ms position;
        if( !obj.read( "position", position ) || quantity < 0 ||
            ( quantity && ( work_batch.size() != 1 || quantity > work_batch.front().second ) ) ) {
            return false;
        }
        const fp3d_inventory::pickup_source_key target{ position, obj.get_bool( "cargo" ) };
        const auto site = session.placement_sites.find( target );
        if( site == session.placement_sites.end() || !site->second.matches( here ) ||
            !guest_sees_tile( viewer, position ) ) {
            return false;
        }
        const auto tiles = fp3d_inventory::placement_tiles( viewer, here, true );
        const auto target_tile = std::find_if( tiles.begin(), tiles.end(), [&]( const auto &tile ) {
            return tile.position == target.first && tile.cargo == target.second;
        } );
        const bool held = work_batch.front().first.held_by( viewer );
        const bool focus = obj.get_bool( "focus_source", false );
        if( focus && ( !held || !fp3d_inventory::pickup_source_group( current, target ) ) ) {
            return false;
        }
        if( target_tile == tiles.end() || std::any_of( work_batch.begin(), work_batch.end(),
        [&]( const auto &part ) {
            return part.first.held_by( viewer ) != held || viewer.is_worn( *part.first ) ||
                   !part.first->is_owned_by( viewer, true ) || realtime::would_spill_on_stow( *part.first ) ||
                   part.first->made_of( phase_id::LIQUID ) || !viewer.can_drop( *part.first ).success();
        } ) ) {
            return false;
        }
        size_t moved = 0;
        for( const auto &part : work_batch ) {
            moved += transfer( viewer, here, part.first, false, quantity, false, &*target_tile );
        }
        if( moved && focus ) {
            placement_focus = target;
        }
        if( moved && moved < work_batch.size() ) {
            feedback = string_format( fp3d_ui::text( "Placed %zu of %zu items.", "已放置 %zu / %zu 项。" ),
                                      moved, work_batch.size() );
        }
        return moved != 0;
    }
    if( verb == "batch_heat" ) {
        const int dest = obj.get_int( "output", -1 );
        if( quantity < 0 || dest < -1 || ( ( quantity || dest >= 0 ) && work_batch.size() != 1 ) ) {
            return false;
        }
        if( quantity ) {
            work_batch.front().second = quantity;
        }
        item_location output;
        if( dest >= 0 ) {
            if( static_cast<size_t>( dest ) >= session.items.size() || !( output = session.items[dest] ) ||
                obj.get_member( "output_id" ).get_uint64() != output->realtime_item_id ||
                std::none_of( current.entries.begin(), current.entries.end(), [&]( const auto &entry ) {
                    return entry.location && entry.location == output;
                } ) ) {
                return false;
            }
        }
        return heat_selected( viewer, here, session.items, work_batch, obj.get_string( "heater" ),
                              obj.get_int( "energy" ), output );
    }
    if( verb == "draw_tank" ) {
        const auto found = session.tanks.find( index );
        if( found == session.tanks.end() || slot < 0 || static_cast<size_t>( slot ) >= found->second.size() ||
            quantity < 0 || viewer.pos_abs() != session.menu_origin ) {
            return false;
        }
        const auto &draft = *found->second[slot].draft;
        return draft.targets.front() == loc &&
               realtime::start_tank_transfer( viewer, here, draft, quantity ? quantity : draft.index );
    }
    if( verb == "draw_supply" ) {
        player_activity draft;
        const auto keg = focused_keg( viewer, here, session.focus );
        if( !( keg == session.keg ) ) {
            return false;
        }
        const int limit = draw_supply( viewer, here, session.focus, keg, loc, draft );
        if( limit <= 0 || quantity < 0 || quantity > limit || limit != obj.get_int( "capacity" ) ||
            viewer.pos_abs() != session.menu_origin || obj.get_member( "container" ).get_uint64() != loc->realtime_item_id ||
            draft.get_str_value( 2 ) != obj.get_string( "liquid" ) ||
            draft.get_str_value( 3 ) != obj.get_string( "terrain" ) ||
            draft.get_str_value( 4 ) != obj.get_string( "furniture" ) ) {
            return false;
        }
        return realtime::start_map_transfer( viewer, here, std::move( draft ), quantity ? quantity : limit );
    }
    if( verb == "pour" || verb == "pour_ground" ) {
        const auto choices = session.pours.find( index );
        if( choices == session.pours.end() || slot < 0 || static_cast<size_t>( slot ) >= choices->second.size() ||
            viewer.is_underwater() || !get_creature_tracker().continuous_projection() ) {
            return false;
        }
        auto plan = choices->second[slot];
        if( !plan.source || ( !plan.destination && !plan.map_target ) ||
            ( verb == "pour_ground" ) != ( plan.map_target && plan.destination_type == "ground" ) ||
            realtime::pour_source( loc ) != plan.source ||
            quantity < 0 || quantity > plan.available || quantity > plan.amount ) {
            return false;
        }
        if( plan.map_target ) {
            if( viewer.pos_abs() != session.menu_origin || !guest_sees_tile( viewer, *plan.map_target ) ) {
                return false;
            }
            plan.requested = quantity;
            return realtime::start_liquid_pour( viewer, plan );
        }
        // Preserve shared native ground-stack collection for unrestricted fills.
        if( !quantity && !viewer.in_vehicle && plan.source.where() == item_location::type::map &&
            plan.destination.held_by( viewer ) && plan.destination->get_all_contained_pockets().size() == 1 &&
            !plan.existing ) {
            const auto current_plan = realtime::plan_liquid_pour( viewer, plan.source, plan.destination, plan.pocket );
            return current_plan && *current_plan == plan &&
                   realtime::fill_carried_container( viewer, plan.source, plan.destination );
        }
        plan.requested = quantity;
        return realtime::start_liquid_pour( viewer, plan );
    }
    const bool install = verb == "toolmod" || verb == "permanent_toolmod";
    const bool repeat = verb == "confirm_mending";
    if( verb == "repair" || repeat || verb == "heat_pack" || verb == "wash" || install ) {
        if( !get_creature_tracker().continuous_projection() || slot < 0 ||
            static_cast<size_t>( slot ) >= session.items.size() ) {
            return false;
        }
        const auto &kit = session.items[slot];
        if( !kit || !fp3d_inventory::accessible( kit, viewer, here ) ||
            std::none_of( current.entries.begin(), current.entries.end(), [&]( const auto &entry ) {
                return entry.location && &*entry.location == &*kit;
            } ) ) {
            return false;
        }
        if( install ) {
            const auto offered = session.toolmods.find( { index, slot } );
            return offered != session.toolmods.end() && offered->second == ( verb == "permanent_toolmod" ) &&
                   viewer.pos_abs() == session.menu_origin && !viewer.is_underwater() &&
                   kit.held_by( viewer ) && kit->is_owned_by( viewer, true ) && loc->is_owned_by( viewer, true ) &&
                   realtime::start_toolmod( viewer, kit, loc, offered->second );
        }
        if( verb == "heat_pack" ) {
            return realtime::heat_with_pack( viewer, loc, kit );
        }
        viewer.invalidate_crafting_inventory();
        if( verb == "wash" ) {
            const int choice = obj.get_int( "supply", -1 );
            if( choice < 0 || choice >= 6 || !realtime_transfer_reachable( kit, viewer ) ||
                !reachable_aboard( viewer, here, kit ) ) {
                return false;
            }
            units::volume total = 0_ml;
            for( const auto &[part, count] : work_batch ) {
                if( !realtime::wash_tool_for( *kit, *part ) || part.eventually_contains( kit ) ||
                    kit.eventually_contains( part ) || part->made_of( phase_id::LIQUID ) ) {
                    return false;
                }
                const auto volume = part->volume( false, true, count );
                // Native wash time is 1000 moves per 250 ml.
                constexpr auto max_volume = units::from_milliliter( std::numeric_limits<int>::max() / 1000 * 250 );
                if( volume <= 0_ml || volume > max_volume - total ) {
                    return false;
                }
                total += volume;
            }
            auto req = washing_requirements_for_volume( total );
            if( !( wash_choices( viewer, req ) & ( 1 << choice ) ) ) {
                return false;
            }
            req.time *= 1.0f - viewer.get_num_crafting_helpers( 3 ) / 10.0f;
            req.time = std::max( 1, req.time );
            player_activity wash( wash_activity_actor( work_batch, req ) );
            wash.str_values = { wash_water[choice / 3].str(), wash_soap[choice % 3].str() };
            viewer.assign_activity( wash );
            if( viewer.activity.id() != wash.id() || viewer.activity.targets.size() != work_batch.size() ) {
                viewer.cancel_activity();
                return false;
            }
            viewer.activity.targets.push_back( kit );
            viewer.activity.values = { 1 };
            for( const auto &target : viewer.activity.targets ) {
                viewer.activity.coords.push_back( target.pos_abs() );
            }
            return true;
        }
        const auto *method = repair_method( viewer, kit, loc, true );
        if( !method || ( repeat && ( !repeat_mending( viewer, loc, *method ) ||
                                     !loc->realtime_item_id || !kit->realtime_item_id ||
                                     loc->realtime_item_id != obj.get_member( "garment" ).get_uint64() ||
                                     kit->realtime_item_id != obj.get_member( "kit" ).get_uint64() ) ) ) {
            return false;
        }
        realtime::start_single_repair( viewer, *method, kit, loc );
        if( viewer.activity.id() == activity_id( "ACT_REPAIR_ITEM" ) ) {
            if( repeat ) {
                viewer.activity.str_values.resize( 2 );
                viewer.activity.str_values.emplace_back( "repeat_mending" );
            }
            if( kit.where() == item_location::type::map ) {
                viewer.activity.coords = { kit.pos_abs() };
            }
        }
        return viewer.activity.id() == activity_id( "ACT_REPAIR_ITEM" );
    }
    for( const auto &cmd : zone_commands ) {
        if( verb != cmd.verb ) {
            continue;
        }
        if( !get_creature_tracker().continuous_projection() || viewer.in_vehicle ||
            viewer.is_underwater() || viewer.is_hauling() || viewer.has_destination() ||
            viewer.get_grab_type() != object_type::NONE || !loc.held_by( viewer ) ||
            !realtime::zone_tool_supports( cmd.order, *loc, viewer ) ) {
            return false;
        }
        player_activity zone( cmd.order );
        if( verb == "fertilize_zone" ) {
            // Native fertilizer orders choose a type and consume one unit per plant.
            zone.str_values = { loc->typeId().str() };
        } else {
            zone.targets = { loc };
        }
        viewer.assign_activity( zone );
        return viewer.activity.id() == zone.id();
    }
    if( verb == "infuse" ) {
        return realtime::start_infusion( viewer, loc );
    }
    if( verb == "recover" ) {
        const auto &batch = session.recovery;
        return ( slot == 0 || slot == 1 ) &&
               std::find( batch.phones.begin(), batch.phones.end(), loc ) != batch.phones.end() &&
               realtime::start_recovery( viewer, batch, slot == 1 );
    }
    if( verb == "robot_mode" ) {
        if( !get_creature_tracker().continuous_projection() || ( slot != 0 && slot != 1 ) ||
            !available_controller( viewer, loc ) || viewer.pos_abs() != session.menu_origin ) {
            return false;
        }
        const bool passive = slot == 0;
        const auto &offered = session.robots.groups[slot];
        if( offered.empty() || friendly_robots( here, passive ) != offered ) {
            return false;
        }
        for( monster &bot : g->all_monsters() ) {
            if( realtime::robot_mode_target( bot, here, passive ) ) {
                realtime::set_robot_mode( viewer, bot, passive );
            }
        }
        viewer.mod_moves( -to_moves<int>( 1_seconds ) );
        loc->activation_consume( 1, viewer.pos_bub( here ), &viewer );
        return true;
    }
    if( verb == "robot" ) {
        if( slot < 0 || static_cast<size_t>( slot ) >= session.robots.targets.size() ||
            !available_controller( viewer, loc ) || viewer.pos_abs() != session.menu_origin ) {
            return false;
        }
        const auto [entity, type] = session.robots.targets[slot];
        for( monster &candidate : g->all_monsters() ) {
            if( candidate.realtime_entity_id() == entity && candidate.type->id == type &&
                realtime::start_robot_control( viewer, candidate, here, get_creature_tracker() ) ) {
                viewer.activity.targets = { loc };
                loc->activation_consume( 1, viewer.pos_bub( here ), &viewer );
                return true;
            }
        }
        return false;
    }
    if( verb == "program" ) {
        const char *program = portable_program( slot );
        if( !program || !get_creature_tracker().continuous_projection() ||
            !loc->type->get_use( "PORTABLE_GAME" ) ||
            !( leisure_actions( viewer, loc ) & inventory_snapshot::detail::play ) ) {
            return false;
        }
        player_activity play( activity_id( "ACT_GAME" ), to_moves<int>( 15_minutes ), -1, 0, "gaming" );
        play.targets = { loc };
        play.placement = viewer.pos_abs();
        play.str_values = { program };
        play.values = { slot };
        viewer.assign_activity( play );
        return viewer.activity.id() == play.id();
    }
    if( verb == "play_together" ) {
        const auto offer = session.invitations.find( index );
        if( viewer.pos_abs() != session.menu_origin || offer == session.invitations.end() ||
            offer->second.empty() || game_friends( viewer, loc ) != offer->second ) {
            return false;
        }
        const bool board = loc->type->get_use( "PLAY_GAME" );
        player_activity game( activity_id( "ACT_GENERIC_GAME" ), to_moves<int>( 1_hours ),
                              static_cast<int>( offer->second.size() ), 0, "gaming with friends" );
        game.str_values = { board ? "realtime_board_game" : "", "realtime_party" };
        game.values = { 0, viewer.getID().get_value() };
        std::vector<npc *> friends;
        for( const auto &[id, device] : offer->second ) {
            npc *person = g->find_npc( character_id( id ) );
            if( !person || ( !board && ( !device || !device.held_by( *person ) ) ) ) {
                return false;
            }
            friends.push_back( person );
            game.values.push_back( id );
        }
        if( !board ) {
            game.values[0] = game.values[rng( 1, game.index + 1 )];
        }
        game.placement = viewer.pos_abs();
        game.targets = { loc };
        viewer.assign_activity( game );
        if( viewer.activity.id() != game.id() ) {
            return false;
        }
        // The board belongs to the organizer. Handhelds charge each participant separately.
        for( npc *person : friends ) {
            game.placement = person->pos_abs();
            game.targets.clear();
            if( !board ) {
                game.targets.push_back( offer->second.at( person->getID().get_value() ) );
            }
            person->assign_activity( game );
        }
        return true;
    }
    if( verb == "play" || verb == "relax" ) {
        const auto action = verb == "play" ? inventory_snapshot::detail::play :
                            inventory_snapshot::detail::relax;
        if( !get_creature_tracker().continuous_projection() || !( leisure_actions( viewer, loc ) & action ) ) {
            return false;
        }
        if( verb == "relax" ) {
            const auto used = iuse::vibe( &viewer, loc.get_item(), viewer.pos_bub( here ) );
            if( !used || viewer.activity.id() != activity_id( "ACT_VIBE" ) ) {
                return false;
            }
            loc->activation_consume( *used, viewer.pos_bub( here ), &viewer );
            return true;
        }
        // The peer chose ordinary solo play. Never open a modal on the host or
        // accept a score, winner or list of participants from the client.
        player_activity play( activity_id( "ACT_GENERIC_GAME" ), to_moves<int>( 1_hours ), 0,
                              viewer.get_item_position( &*loc ), "gaming" );
        play.targets.push_back( loc );
        if( loc->type->get_use( "PLAY_GAME" ) ) {
            play.str_values.emplace_back( "realtime_board_game" );
        }
        viewer.assign_activity( play );
        return viewer.activity.id() == play.id();
    }
    if( verb == "link" || verb == "unlink" ) {
        const auto expected = verb == "link" ? cable_action::connect : cable_action::disconnect;
        const auto action = peer_cable_action( viewer, loc );
        if( ( action != expected && action != cable_action::loose_end ) ||
            viewer.pos_abs() != session.menu_origin ) {
            return false;
        }
        if( expected == cable_action::disconnect ) {
            if( auto *car = loc->link().t_veh.get() ) {
                const int draw = loc->charge_linked_batteries( *car, 0 );
                car->linked_item_epower_this_turn += units::from_milliwatt( draw );
            }
            if( loc->reset_link( true, &viewer ) ) {
                loc.remove_item();
                return true;
            }
            if( !can_reel( viewer, loc ) ) {
                return true;
            }
        }
        const bool reel = can_reel( viewer, loc );
        if( !reel && !loc->has_no_links() && action != cable_action::loose_end ) {
            return false;
        }
        viewer.assign_activity( invoke_item_activity_actor( loc, "link_up" ) );
        viewer.activity.placement = viewer.pos_abs();
        viewer.activity.str_values = { loc->typeId().str() };
        if( !reel && action == cable_action::loose_end ) {
            viewer.activity.str_values.push_back( std::to_string( loc->link().realtime_chassis ) );
            viewer.activity.str_values.push_back( std::to_string( loc->link().realtime_socket ) );
            viewer.activity.str_values.push_back( std::to_string( loc->link().realtime_supply ) );
            viewer.activity.str_values.push_back( std::to_string( static_cast<int>( loc->link().source ) ) );
            viewer.activity.str_values.push_back( std::to_string( static_cast<int>( loc->link().target ) ) );
        }
        if( reel ) {
            viewer.activity.auto_resume = true;
            viewer.assign_activity( reel_cable_activity_actor( realtime::cable_reel_moves(
                                        loc->link().length ), loc ) );
            return viewer.activity.id() == activity_id( "ACT_REEL_CABLE" );
        }
        return viewer.activity.id() == activity_id( "ACT_INVOKE_ITEM" );
    }
    if( verb == "reel" ) {
        if( !can_reel( viewer, loc ) ) {
            return false;
        }
        viewer.assign_activity( reel_cable_activity_actor( realtime::cable_reel_moves(
                                    loc->link().length ), loc ) );
        return viewer.activity.id() == activity_id( "ACT_REEL_CABLE" );
    }
    if( verb == "salvage" ) {
        if( !get_creature_tracker().continuous_projection() || !can_salvage( viewer, loc ) ) {
            return false;
        }
        viewer.assign_activity( longsalvage_activity_actor( loc ) );
        // The native actor snapshots the pile. Never add items dropped since the menu opened.
        auto &job = viewer.activity;
        if( job.id() != activity_id( "ACT_LONGSALVAGE" ) || job.targets.size() < 2 ) {
            return false;
        }
        for( size_t i = 1; i < job.targets.size(); ++i ) {
            const auto &target = job.targets[i];
            if( !target || !target->is_owned_by( viewer, true ) || target->is_favorite ||
                target->has_var( "activity_var" ) ||
                std::find( session.items.begin(), session.items.end(), target ) == session.items.end() ) {
                viewer.cancel_activity();
                return false;
            }
        }
        return true;
    }
    if( verb == "hand_crank" ) {
        return get_creature_tracker().continuous_projection() && crank_charger( viewer, loc ) &&
               iuse::hand_crank( &viewer, loc.get_item(), viewer.pos_bub( here ) ).has_value() &&
               viewer.activity.id() == activity_id( "ACT_HAND_CRANK" );
    }
    if( verb == "meditate" ) {
        if( !meditation_item( viewer, loc ) ) {
            return false;
        }
        const auto used = iuse::meditate( &viewer, loc.get_item(), viewer.pos_bub( here ) );
        if( !used || viewer.activity.id() != activity_id( "ACT_MEDITATE" ) ) {
            return false;
        }
        viewer.activity.targets = { loc };
        viewer.activity.placement = viewer.pos_abs();
        loc->activation_consume( *used, viewer.pos_bub( here ), &viewer );
        return true;
    }
    if( verb == "spell" || verb == "accept_spell_class" ) {
        const auto offered = session.lessons.find( index );
        if( offered == session.lessons.end() || slot < 0 || static_cast<size_t>( slot ) >= offered->second.size() ||
            !get_creature_tracker().continuous_projection() || session.menu_origin != viewer.pos_abs() ||
            !carried_document( viewer, loc ) || viewer.is_underwater() ) {
            return false;
        }
        const auto &pick = offered->second[slot];
        const spell_id id( pick.spell );
        const item_location device = loc == pick.source ? item_location() : loc;
        if( !pick.source || !id.is_valid() || pick.known != viewer.magic->knows_spell( id ) ||
            !realtime::spell_source_available( viewer, pick.source, device ) ||
            !pick.source->is_owned_by( viewer, true ) ||
            ( !pick.required_class.empty() ) != ( verb == "accept_spell_class" ) ||
            ( !pick.required_class.empty() && id->spell_class.str() != pick.required_class ) ) {
            return false;
        }
        std::vector<std::string> reasons;
        if( pick.source->is_book() && !viewer.get_book_reader( *pick.source, reasons ) ) {
            return false;
        }
        player_activity job( activity_id( "ACT_STUDY_SPELL" ) );
        job.name = pick.spell;
        job.str_values = { "", pick.known ? "study" : "learn" };
        job.values = { 0, 0, 0 };
        if( pick.known ) {
            if( minutes == 0 ) {
                job.str_values[0] = "gain_level";
                job.values[1] = viewer.magic->get_spell( id ).get_level() + 1;
                job.moves_total = 10100;
            } else if( minutes == 30 || minutes == 60 || minutes == 120 || minutes == 240 || minutes == 480 ) {
                job.moves_total = to_moves<int>( 1_minutes ) * minutes;
            } else {
                return false;
            }
        } else if( minutes != 0 ) {
            return false;
        }
        return realtime::start_spell_study( viewer, job, pick.source, device, pick.required_class );
    }
    if( verb == "document" || verb == "erase_file" ) {
        const auto offered = session.documents.find( index );
        if( offered == session.documents.end() || slot < 0 ||
            static_cast<size_t>( slot ) >= offered->second.size() ) {
            return false;
        }
        const auto &choice = offered->second[slot];
        if( ( choice.action == EF_WIPE ) != ( verb == "erase_file" ) ) {
            return false;
        }
        return choice.other && fp3d_inventory::accessible( choice.other, viewer, here ) &&
               std::any_of( current.entries.begin(), current.entries.end(), [&]( const auto &entry ) {
            return entry.location && entry.location == choice.other;
        } ) && start_document( viewer, loc, choice );
    }
    if( verb == "mend" ) {
        const auto offer = session.fixes.find( index );
        if( offer == session.fixes.end() || slot < 0 || static_cast<size_t>( slot ) >= offer->second.size() ||
            !loc.held_by( viewer ) ) {
            return false;
        }
        const auto &[fault, fix] = offer->second[slot];
        return realtime::start_mending( viewer, loc, fault, fix );
    }
    if( verb == "groom" ) {
        const auto offer = session.styles.find( index );
        return offer != session.styles.end() && slot >= 0 &&
               static_cast<size_t>( slot ) < offer->second.keys.size() &&
               realtime::start_grooming( viewer, loc, offer->second.beard, offer->second.keys[slot] );
    }
    if( verb == "butcher" || verb == "pulp" ) {
        using detail = inventory_snapshot::detail;
        viewer.invalidate_crafting_inventory();
        const int options = corpse_actions( viewer, loc );
        const bool pulp = verb == "pulp";
        if( pulp ? !( options & detail::pulp ) :
            ( slot < 0 || slot >= static_cast<int>( butcher_type::NUM_TYPES ) ||
              !( options & ( detail::butcher << slot ) ) ) ) {
            return false;
        }
        if( !admission_server::identify_item( *loc ) ) {
            return false;
        }
        player_activity job;
        if( pulp ) {
            job = player_activity( pulp_activity_actor( loc ) );
        } else {
            // Prepare the same actor that will be cloned into the job. This publishes
            // the actual remaining time even in the first snapshot after resuming.
            butchery_activity_actor actor( butchery_data( loc, static_cast<butcher_type>( slot ) ) );
            player_activity budget( actor );
            // Consent is specific to this item, method, warning and panel revision.
            const int accepted = obj.get_int( "consent", 0 );
            const int warning = ( realtime::butchery_warnings( viewer, *loc ) >> ( 2 * slot ) ) & 3;
            if( accepted != warning || ( accepted && ( !loc->realtime_item_id ||
                    obj.get_member( "corpse" ).get_uint64() != loc->realtime_item_id ) ) ||
                !actor.prepare_realtime( budget, viewer, accepted ) ) {
                return false;
            }
            job = player_activity( actor );
            job.moves_total = budget.moves_total;
            job.moves_left = budget.moves_left;
        }
        job.str_values = { "realtime_peer_corpse", std::to_string( loc->realtime_item_id ) };
        job.placement = loc.pos_abs();
        job.targets = { loc };
        viewer.assign_activity( job );
        return viewer.activity.id() == job.id();
    }
    if( verb == "pitch" ) {
        static const std::array<point, 8> directions = {
            point::north, point::north_east, point::east, point::south_east,
            point::south, point::south_west, point::west, point::north_west
        };
        if( session.menu_origin != viewer.pos_abs() || slot < 0 ||
            static_cast<size_t>( slot ) >= directions.size() || !tent_kit( viewer, loc ) ) {
            return false;
        }
        const point dir = directions[slot];
        return realtime::pitch_tent( viewer, here, loc, tripoint_rel_ms( dir.x, dir.y, 0 ) );
    }
    if( verb == "unfold" ) {
        viewer.invalidate_crafting_inventory();
        return can_unfold( viewer, loc ) &&
               vehicle_unfolding_activity_actor::start_realtime( viewer, loc );
    }
    if( verb == "disassemble" ) {
        return start_disassembly( viewer, here, loc, quantity, shown_count );
    }
    if( verb == "treat" ) {
        return slot >= 0 && static_cast<size_t>( slot ) < session.item_parts.size() &&
               firstaid_activity_actor::start_realtime( viewer, loc, session.item_parts[slot].id() );
    }
    if( verb == "consume" || verb == "read" || verb == "study" ) {
        using detail = inventory_snapshot::detail;
        if( !get_creature_tracker().continuous_projection() ) {
            return false;
        }
        const int actions = item_actions( viewer, *loc, &session.items );
        if( verb == "consume" ) {
            if( !( actions & ( detail::food | detail::drink | detail::dose ) ) ) {
                return false;
            }
            consume_activity_actor::start_realtime_consumption( viewer, loc );
            return consume_activity_actor::is_realtime_consumption( viewer.activity, viewer );
        }
        if( !( actions & ( detail::read | detail::skim ) ) ||
            ( verb == "study" && !( actions & detail::study ) ) ) {
            return false;
        }
        return viewer.read( loc, {}, verb == "study" );
    }
    if( verb == "resume" ) {
        return fp3d_crafting::resume( viewer, loc );
    }
    if( loc->made_of( phase_id::LIQUID ) ) {
        return false;
    }
    if( verb == "bind" ) {
        if( slot < 0 || slot >= 8 || !loc.held_by( viewer ) ) {
            return false;
        }
        fp3d_inventory::assign_slot( slot, loc );
        return true;
    }
    fp3d_inventory::operation op;
    op.items.emplace_back( loc, loc->count() );
    using kind = fp3d_inventory::operation_kind;
    if( verb == "insert" ) {
        if( target < 0 || target == index || static_cast<size_t>( target ) >= session.items.size() ||
            pocket < -1 || quantity < 0 || ( batch.size() > 1 && quantity ) ) {
            return false;
        }
        const auto &dest = session.items[target];
        if( !dest || !dest->is_owned_by( viewer, true ) ||
            !fp3d_inventory::accessible( dest, viewer, here ) || !reachable_aboard( viewer, here, dest ) ||
            std::none_of( current.groups.begin(), current.groups.end(), [&]( const auto &group ) {
                return group.pocket_index >= 0 && !group.sealed && group.container == dest &&
                       ( pocket < 0 || pocket == group.pocket_index );
            } ) ) {
            return false;
        }
        if( batch.empty() ) {
            work_batch.emplace_back( loc, loc->count() );
        }
        if( work_batch.empty() || ( quantity && quantity > work_batch.front().second ) ||
            std::any_of( work_batch.begin(), work_batch.end(), []( const auto &part ) {
                return part.first->made_of( phase_id::LIQUID );
            } ) ) {
            return false;
        }
        const auto size = work_batch.size();
        size_t moved = 0;
        op.kind = kind::insert;
        op.destination = dest;
        op.destination_pocket = pocket;
        for( const auto &[source, count] : work_batch ) {
            // An earlier insertion may have exhausted space or invalidated a location.
            if( !source || !fp3d_inventory::accessible( source, viewer, here ) ||
                !realtime_transfer_reachable( source, viewer ) || !reachable_aboard( viewer, here, source ) ||
                viewer.is_worn( *source ) || source->is_bucket_nonempty() ||
                realtime::would_spill_on_stow( *source ) || source->count() != count ) {
                continue;
            }
            const int amount = quantity ? quantity : count;
            if( !source.held_by( viewer ) && dest.held_by( viewer ) ) {
                item portion( *source );
                if( portion.count_by_charges() ) {
                    portion.charges = amount;
                }
                if( !viewer.can_pickWeight( portion ) ) {
                    feedback = fp3d_ui::text( "This item is too heavy to carry.",
                                              "此物品太重，无法携带。" );
                    continue;
                }
            }
            op.items = { { source, amount } };
            feedback.clear();
            if( !fp3d_inventory::execute( op, viewer, here, &feedback ) ) {
                continue;
            }
            // Same one-item finish path as native_player_simulation::complete_instant_activity.
            const int moves = viewer.get_moves();
            const on_out_of_scope restore( [&] { viewer.set_moves( moves ); } );
            viewer.set_moves( 0 );
            viewer.activity.moves_left = 0;
            viewer.activity.do_turn( viewer, false );
            const int transferred = count - ( source ? source->count() : 0 );
            if( transferred > 0 ) {
                ++moved;
                if( size == 1 && transferred < amount ) {
                    feedback = string_format( fp3d_ui::text( "Moved %d of %d; the rest did not fit.",
                                              "已移入 %d / %d，剩余物品放不下。" ), transferred, amount );
                }
            }
        }
        if( moved && moved < size ) {
            feedback = string_format( fp3d_ui::text( "Moved %zu of %zu selected stacks.",
                                      "已移入 %zu / %zu 堆已选物品。" ), moved, size );
        }
        return moved != 0;
    }
    if( verb == "layer_inner" || verb == "layer_outer" || verb == "layer_sort" ||
        verb == "layer_show" || verb == "layer_hide" || verb == "layer_side" ) {
        if( !get_creature_tracker().continuous_projection() || !viewer.is_worn( *loc ) ||
            loc->has_flag( flag_INTEGRATED ) || viewer.top_items_loc() != session.worn_layers ) {
            return false;
        }
        if( verb == "layer_side" ) {
            return viewer.change_side( *loc, false );
        }
        if( verb == "layer_sort" ) {
            viewer.worn.sort_by_layer( viewer );
            return true;
        }
        if( verb == "layer_hide" || verb == "layer_show" ) {
            if( verb == "layer_hide" ) {
                loc->set_flag( hidden_layer );
            } else {
                loc->unset_flag( hidden_layer );
            }
            return true;
        }
        return viewer.worn.shift_layer( viewer, *loc, verb == "layer_outer" );
    }
    if( verb == "outfit" ) {
        const auto shown = session.outfits.find( index );
        const auto layers = outfit_layers( viewer, loc );
        if( !get_creature_tracker().continuous_projection() || shown == session.outfits.end() ||
            !layers || *layers != shown->second ) {
            return false;
        }
        // Avoid a host-side unwield picker. Use the same hand swap as the
        // inventory, then start the native actor with the newly held bundle.
        const auto id = loc->realtime_item_id;
        const auto type = loc->typeId();
        op.kind = kind::wield;
        feedback = fp3d_inventory::wield_realtime( op, viewer, here );
        auto held = viewer.get_wielded_item();
        if( !feedback.empty() || !held || held->typeId() != type ||
            held->realtime_item_id != id || viewer.activity ) {
            return false;
        }
        iuse::change_outfit( &viewer, held.get_item(), viewer.pos_bub( here ) );
        return viewer.activity.id() == activity_id( "ACT_OUTFIT_SWAP" );
    }
    if( verb == "wield" ) {
        op.kind = kind::wield;
        feedback = fp3d_inventory::wield_realtime( op, viewer, here );
    } else if( verb == "wear" || verb == "takeoff" ) {
        op.kind = verb == "wear" ? kind::wear : kind::takeoff;
        feedback = fp3d_inventory::change_realtime_attire( op, viewer, here );
    } else if( verb == "pickup" || verb == "drop" ) {
        return transfer( viewer, here, loc, verb == "pickup", quantity );
    } else {
        return false;
    }
    return feedback.empty();
}
}

inventory_snapshot::implant inventory_snapshot::implant::capture( avatar &viewer, int index )
{
    const bionic &bio = viewer.bionic_at_index( index );
    return { bio.id, bio.get_uid(), bio.powered, viewer.enough_power_for( bio.id ),
             bio.is_safe_fuel_on() ? static_cast<int>( std::round( bio.get_safe_fuel_thresh() * 100 ) ) : -1,
             direct_power( bio ), bio.can_install_weapon(), bio.has_weapon(), bionic_needs_free_hand( viewer, bio ) };
}

void character_profile::write( JsonOut &out ) const
{
    out.member( "profile" );
    out.start_object();
    out.member( "name", name );
    out.member( "job", job );
    out.member( "current", current );
    out.member( "base", base );
    out.member( "stamina", stamina );
    out.member( "maximum", maximum );
    out.member( "oxygen", oxygen );
    out.member( "oxygen_max", oxygen_max );
    out.member( "pain", pain );
    out.member( "needs", needs );
    out.member( "effects", effects );
    out.member( "effect_parts", effect_parts );
    out.member( "widgets", widgets );
    out.member( "parts" );
    out.start_array();
    for( const auto &part : parts ) {
        const auto &row = body.at( part );
        out.start_array();
        out.write( part.id().str() );
        out.write( row.current );
        out.write( row.maximum );
        out.write( row.encumbrance );
        out.write( row.bleeding );
        out.end_array();
    }
    out.end_array();
    out.member( "skills" );
    out.start_array();
    for( const auto &row : skills ) {
        out.start_array();
        out.write( row.name );
        out.write( row.description );
        out.write( row.practical );
        out.write( row.theory );
        out.write( row.exercise );
        out.end_array();
    }
    out.end_array();
    out.member( "traits" );
    out.start_array();
    for( const auto &id : traits ) {
        out.start_array();
        out.write( id.str() );
        out.write( std::find( starting.begin(), starting.end(), id ) != starting.end() );
        out.write( active.at( id ) );
        out.write( mutations.at( id ).first );
        out.write( mutations.at( id ).second );
        out.end_array();
    }
    out.end_array();
    out.end_object();
}

bool character_profile::read( const JsonObject &obj )
{
    name = obj.get_string( "name" );
    job = obj.get_string( "job" );
    stamina = obj.get_int( "stamina" );
    maximum = obj.get_int( "maximum" );
    oxygen = obj.get_int( "oxygen", 0 );
    oxygen_max = obj.get_int( "oxygen_max", 0 );
    pain = obj.get_int( "pain", 0 );
    if( !obj.read( "current", current ) || !obj.read( "base", base ) ||
        !obj.read( "needs", needs ) || !obj.read( "effects", effects ) ||
        !obj.read( "effect_parts", effect_parts ) || !obj.read( "widgets", widgets ) ||
        effects.size() != effect_parts.size() || effects.size() > 512 || needs.size() > 32 ||
        widgets.size() > 64 || name.size() > 512 || job.size() > 512 ) {
        return false;
    }
    for( const JsonArray row : obj.get_array( "parts" ) ) {
        const bodypart_str_id id( row.get_string( 0 ) );
        if( !id.is_valid() || body.count( id.id() ) || parts.size() >= 128 ) {
            return false;
        }
        parts.push_back( id.id() );
        if( row.size() != 4 && row.size() != 5 ) {
            return false;
        }
        body[id.id()] = { row.get_int( 1 ), row.get_int( 2 ), row.get_int( 3 ),
                          row.size() == 5 ? row.get_int( 4 ) : 0 };
    }
    for( const JsonArray row : obj.get_array( "skills" ) ) {
        if( skills.size() >= 512 ) {
            return false;
        }
        skills.push_back( { row.get_string( 0 ), row.get_string( 1 ), row.get_int( 2 ),
                            row.get_int( 3 ), row.get_int( 4 ) } );
    }
    for( const JsonArray row : obj.get_array( "traits" ) ) {
        const trait_id id( row.get_string( 0 ) );
        if( !id.is_valid() || mutations.count( id ) || traits.size() >= 1024 ) {
            return false;
        }
        traits.push_back( id );
        if( row[1].get_bool() ) {
            starting.push_back( id );
        }
        active[id] = row[2].get_bool();
        mutations[id] = { row.get_string( 3 ), row.get_string( 4 ) };
    }
    return true;
}

void inventory_session::restore_markers( const avatar &viewer, const std::set<tripoint_abs_omt> &surveyed )
{
    markers.clear();
    for( const auto &pos : surveyed ) {
        if( const auto *note = viewer.maybe_get_value( marker_key( pos ) ) ) {
            markers[pos] = fp3d_map::marker_color( note->str() );
        }
    }
}

void inventory_session::append_markers( const avatar &viewer, fp3d_hud::data &hud ) const
{
    const auto origin = viewer.pos_abs_omt();
    const auto start = hud.map_markers.size();
    for( const auto &[pos, tint] : markers ) {
        if( pos.z() != origin.z() || pos == origin ) {
            continue;
        }
        const auto delta = pos - origin;
        const float bearing = std::atan2( static_cast<float>( delta.x() ),
                                         static_cast<float>( -delta.y() ) ) * 180.f / 3.14159265f;
        hud.map_markers.push_back( { bearing, square_dist( pos.xy(), origin.xy() ),
                                     tint.red, tint.green, tint.blue } );
    }
    const auto limit = std::min( hud.map_markers.size(), start + 6 );
    std::partial_sort( hud.map_markers.begin() + start, hud.map_markers.begin() + limit,
                       hud.map_markers.end(), []( const auto &lhs, const auto &rhs ) {
        return lhs.distance < rhs.distance;
    } );
    hud.map_markers.resize( limit );
}

std::string inventory_session::preview_build( avatar &who, map &here, int project )
{
    std::ostringstream buffer;
    JsonOut out( buffer );
    out.start_object();
    out.member( "revision", revision );
    out.member( "project", project );
    out.member( "offer", ++build_offer );
    build_sites.clear();
    build_project = project;
    if( project == -1 ) {
        build_catalogue = fp3d_construction::catalogue();
        build_revision = revision;
        build_actor = who.realtime_entity_id();
        out.member( "catalogue" );
        out.start_array();
        for( const auto &entry : build_catalogue ) {
            out.start_array();
            out.write( entry.id.str() );
            out.write( entry.name );
            out.write( entry.category );
            out.write( entry.tile );
            out.end_array();
        }
        out.end_array();
    } else if( project >= 0 && static_cast<size_t>( project ) < build_catalogue.size() &&
               build_revision == revision && build_actor == who.realtime_entity_id() ) {
        const auto &group = build_catalogue[project].id;
        build_sites = fp3d_construction::nearby_sites( who, here, group );
        out.member( "details", fp3d_construction::details( group, &who ) );
        out.member( "sites" );
        out.start_array();
        for( const auto &row : build_sites ) {
            out.start_object();
            out.member( "label", row.label );
            out.member( "progress", row.progress );
            out.member( "warning", row.warning );
            out.member( "vehicle", row.name_vehicle );
            out.member( "facing", row.facing );
            out.member( "rotate", row.rotate );
            out.member( "wiring", row.wiring );
            out.member( "options", row.labels );
            out.end_object();
        }
        out.end_array();
    }
    out.end_object();
    return "build:" + buffer.str();
}

bool inventory_session::commit_build( avatar &who, map &here, const JsonObject &obj )
{
    const int slot = obj.get_int( "site" );
    if( build_revision != revision || build_actor != who.realtime_entity_id() ||
        obj.get_member( "offer" ).get_uint64() != build_offer || obj.get_int( "project" ) != build_project ||
        slot < 0 || static_cast<size_t>( slot ) >= build_sites.size() ) {
        return false;
    }
    auto offered = std::move( build_sites );
    ++build_offer;
    fp3d_construction::peer_decision choice;
    obj.read( "choices", choice.choices );
    choice.degrees = obj.get_int( "degrees" );
    choice.quarter_turns = obj.get_int( "turns" );
    choice.vehicle_name = obj.get_string( "name" );
    choice.include_wiring = obj.get_bool( "wiring" );
    choice.confirmed = obj.get_bool( "confirmed" );
    return fp3d_construction::build_at_offer( who, here, offered[slot], choice );
}

void inventory_snapshot::build_request( int project, int site, const fp3d_construction::peer_decision &choice )
{
    const auto now = std::chrono::steady_clock::now();
    if( !pending.empty() || ( site < 0 && now < next_preview ) ) {
        return;
    }
    // Match the transport timeout: a queued duplicate would replace an offer the player is choosing from.
    next_preview = now + std::chrono::seconds( 2 );
    std::ostringstream buffer;
    JsonOut out( buffer );
    out.start_object();
    out.member( "verb", site < 0 ? "build_preview" : "build_at" );
    out.member( "revision", revision );
    out.member( "project", project );
    if( site >= 0 ) {
        out.member( "site", site );
        out.member( "offer", build_offer );
        out.member( "choices", choice.choices );
        out.member( "degrees", choice.degrees );
        out.member( "turns", choice.quarter_turns );
        out.member( "name", choice.vehicle_name );
        out.member( "wiring", choice.include_wiring );
        out.member( "confirmed", choice.confirmed );
    }
    out.end_object();
    pending = buffer.str();
}

bool inventory_snapshot::read_build( const std::string &payload )
{
    if( payload.compare( 0, 6, "build:" ) != 0 ) {
        return false;
    }
    try {
        const auto obj = json_loader::from_string( payload.substr( 6 ) ).get_object();
        const auto offer = obj.get_member( "offer" ).get_uint64();
        const int index = obj.get_int( "project" );
        if( obj.get_member( "revision" ).get_uint64() != revision || offer <= build_offer ) {
            return false;
        }
        if( index == -1 ) {
            std::vector<fp3d_construction::project> projects;
            for( const JsonArray row : obj.get_array( "catalogue" ) ) {
                if( row.size() != 4 ) {
                    return false;
                }
                projects.push_back( { construction_group_str_id( row.get_string( 0 ) ), row.get_string( 1 ),
                                      row.get_string( 2 ), row.get_string( 3 ) } );
            }
            build_catalogue = std::move( projects );
            build_catalogue_ready = true;
            build_sites.clear();
        } else {
            if( index < 0 || static_cast<size_t>( index ) >= build_catalogue.size() ) {
                return false;
            }
            const auto sites = obj.get_array( "sites" );
            if( sites.size() > 8 ) {
                return false;
            }
            std::vector<fp3d_construction::peer_site> fresh;
            for( const JsonObject entry : sites ) {
                auto &site = fresh.emplace_back();
                site.label = entry.get_string( "label" );
                site.progress = entry.get_int( "progress" );
                site.warning = entry.get_string( "warning" );
                site.name_vehicle = entry.get_bool( "vehicle" );
                site.facing = entry.get_bool( "facing" );
                site.rotate = entry.get_bool( "rotate" );
                site.wiring = entry.get_bool( "wiring" );
                entry.read( "options", site.labels );
                if( std::any_of( site.labels.begin(), site.labels.end(), []( const auto &rows ) { return rows.empty(); } ) ) {
                    return false;
                }
            }
            build_details = obj.get_string( "details" );
            build_sites = std::move( fresh );
        }
        build_project = index;
        build_offer = offer;
        next_preview = {};
        return true;
    } catch( const std::exception & ) {
        return false;
    }
}

struct craft_selection_offer {
    const avatar *actor = nullptr;
    const map *world = nullptr;
    tripoint_abs_ms origin;
    std::uint64_t identity = 0;
    std::uint64_t revision = 0;
    std::uint64_t serial = 0;
    recipe_id recipe;
    int batch = 1;
    bool repeat = false;
    std::chrono::steady_clock::time_point expires;
    realtime::craft_choices::playback history;
};

std::string inventory_session::step_craft( avatar &viewer, map &here, const JsonObject &obj,
        bool answer, std::string &feedback )
{
    const auto now = std::chrono::steady_clock::now();
    if( !answer ) {
        craft_offer = std::make_shared<craft_selection_offer>();
        craft_offer->actor = &viewer;
        craft_offer->world = &here;
        craft_offer->origin = viewer.pos_abs();
        craft_offer->identity = viewer.realtime_entity_id();
        craft_offer->revision = revision;
        craft_offer->recipe = recipe_id( obj.get_string( "id" ) );
        craft_offer->batch = obj.get_int( "batch" );
        craft_offer->repeat = obj.get_bool( "repeat", false );
    } else if( !craft_offer || obj.get_member( "offer" ).get_uint64() != craft_offer->serial ) {
        feedback = fp3d_ui::text( "That crafting choice is no longer available.", "该制作选项已失效。" );
        return {};
    }
    auto &offer = *craft_offer;
    if( offer.actor != &viewer || offer.world != &here || offer.origin != viewer.pos_abs() ||
        offer.identity != viewer.realtime_entity_id() || offer.revision != revision ||
        ( answer && now >= offer.expires ) ) {
        feedback = fp3d_ui::text( "Crafting conditions changed. Choose the recipe again.", "制作条件已变化，请重新选择配方。" );
        return {};
    }
    if( answer ) {
        const int row = obj.get_int( "row" );
        if( row == -1 ) {
            feedback = fp3d_ui::text( "Crafting canceled.", "已取消制作。" );
            return {};
        }
        if( !realtime::craft_choices::answer( offer.history, row ) ) {
            feedback = fp3d_ui::text( "Invalid crafting selection.", "制作选择无效。" );
            return {};
        }
        // An answer is never usable twice, even when the new draft fails.
        offer.serial = 0;
    }
    restore_on_out_of_scope read( uistate.read_recipes );
    restore_on_out_of_scope recent( uistate.recent_recipes );
    std::unique_ptr<uilist> prompt;
    const auto status = realtime::craft_choices::step( viewer, offer.history, [&] {
        return fp3d_crafting::start( viewer, offer.recipe, offer.batch, feedback,
                                     std::nullopt, offer.repeat );
    }, prompt );
    using result = realtime::craft_choices::result;
    if( status == result::started ) {
        feedback = fp3d_ui::text( "Crafting started.", "已开始制作。" );
    } else if( status == result::prompt && prompt->entries.size() <= 128 ) {
        static std::atomic<std::uint64_t> serial{ 0 };
        offer.serial = serial.fetch_add( 1, std::memory_order_relaxed ) + 1;
        offer.expires = now + std::chrono::seconds( 45 );
        std::ostringstream buffer;
        JsonOut out( buffer );
        out.start_object();
        out.member( "revision", revision );
        out.member( "offer", offer.serial );
        out.member( "title", prompt->title );
        out.member( "rows" );
        out.start_array();
        for( const auto &entry : prompt->entries ) {
            out.start_array();
            out.write( entry.txt );
            out.write( entry.desc );
            out.end_array();
        }
        out.end_array();
        out.end_object();
        return "craft-choice:" + buffer.str();
    }
    return {};
}

void inventory_snapshot::answer_craft( int row )
{
    if( !craft_prompt_id || !pending.empty() || std::chrono::steady_clock::now() < next_craft_request ) {
        return;
    }
    std::ostringstream buffer;
    JsonOut out( buffer );
    out.start_object();
    out.member( "verb", "craft_choice" );
    out.member( "revision", revision );
    out.member( "offer", craft_prompt_id );
    out.member( "row", row );
    out.end_object();
    pending = buffer.str();
    next_craft_request = std::chrono::steady_clock::now() + std::chrono::seconds( 2 );
}

bool inventory_snapshot::read_craft_offer( const std::string &payload )
{
    if( payload.compare( 0, 13, "craft-choice:" ) != 0 ) {
        return false;
    }
    try {
        const auto obj = json_loader::from_string( payload.substr( 13 ) ).get_object();
        const auto serial = obj.get_member( "offer" ).get_uint64();
        const auto rows = obj.get_array( "rows" );
        if( obj.get_member( "revision" ).get_uint64() != revision || serial <= craft_prompt_id ||
            rows.size() < 2 || rows.size() > 128 ) {
            return false;
        }
        std::vector<std::pair<std::string, std::string>> parsed;
        for( const JsonArray row : rows ) {
            if( row.size() != 2 ) {
                return false;
            }
            parsed.emplace_back( row.get_string( 0 ), row.get_string( 1 ) );
        }
        craft_prompt_title = obj.get_string( "title" );
        craft_prompt_rows = std::move( parsed );
        craft_prompt_id = serial;
        next_craft_request = {};
        return true;
    } catch( const std::exception & ) {
        return false;
    }
}

static std::string recipe_preview( avatar &viewer, const recipe_id &id, int batch,
                                   std::uint64_t revision )
{
    scoped_rng_restore restore;
    viewer.invalidate_crafting_inventory();
    std::ostringstream buffer;
    JsonOut out( buffer );
    out.start_object();
    out.member( "revision", revision );
    out.member( "id", id.str() );
    out.member( "batch", batch );
    out.member( "rows" );
    out.start_array();
    if( id.str().empty() ) {
        for( const auto &entry : fp3d_crafting::capture( viewer ) ) {
            out.start_array();
            out.write( entry.id.str() );
            out.write( entry.difficulty );
            out.end_array();
        }
    } else if( id.is_valid() && !id->obsolete && !id->is_nested() &&
               viewer.get_group_available_recipes().contains( &*id ) ) {
        for( const auto &row : fp3d_crafting::details_with_icons( id, viewer, batch ) ) {
            out.start_array();
            out.write( row.text );
            for( const auto &piece : row.alternatives ) {
                out.write( piece.text );
                out.write( piece.icon.str() );
            }
            out.end_array();
        }
    }
    out.end_array();
    out.end_object();
    return "recipe:" + buffer.str();
}

void inventory_snapshot::recipe_request( const recipe_id &id, int count, bool start, bool repeat )
{
    const auto now = std::chrono::steady_clock::now();
    if( !pending.empty() || ( start ? now < next_craft_request : now < next_preview ) ) {
        return;
    }
    next_preview = now + std::chrono::milliseconds( 300 );
    std::ostringstream buffer;
    JsonOut out( buffer );
    out.start_object();
    out.member( "revision", revision );
    out.member( "verb", start ? "craft" : "recipe" );
    if( start ) {
        out.member( "repeat", repeat );
        next_craft_request = now + std::chrono::seconds( 2 );
    }
    out.member( "id", id.str() );
    out.member( "batch", count );
    out.end_object();
    pending = buffer.str();
}

bool inventory_snapshot::read_recipe( const std::string &payload )
{
    if( payload.compare( 0, 7, "recipe:" ) != 0 ) {
        return false;
    }
    try {
        const auto obj = json_loader::from_string( payload.substr( 7 ) ).get_object();
        const recipe_id id( obj.get_string( "id" ) );
        const int count = obj.get_int( "batch" );
        const auto rows = obj.get_array( "rows" );
        if( obj.get_member( "revision" ).get_uint64() != revision || count < 1 || count > 50 ) {
            return false;
        }
        if( id.str().empty() ) {
            std::vector<fp3d_crafting::entry> entries;
            for( const JsonArray row : rows ) {
                const recipe_id key( row.get_string( 0 ) );
                if( !key.is_valid() || key->obsolete || key->is_nested() ) {
                    continue;
                }
                entries.push_back( fp3d_crafting::describe( key, row.get_int( 1 ) ) );
            }
            recipes = std::move( entries );
            catalogue_loaded = true;
        } else {
            std::vector<fp3d_crafting::detail_row> details;
            for( const JsonArray row : rows ) {
                if( row.size() % 2 != 1 ) {
                    return false;
                }
                fp3d_crafting::detail_row detail{ row.get_string( 0 ), {} };
                for( size_t i = 1; i < row.size(); i += 2 ) {
                    detail.alternatives.push_back( { row.get_string( i ), itype_id( row.get_string( i + 1 ) ) } );
                }
                details.push_back( std::move( detail ) );
            }
            preview = id;
            batch = count;
            requirements = std::move( details );
        }
        next_preview = {};
        return true;
    } catch( const std::exception & ) {
        return false;
    }
}

static std::map<std::string, bool> lessons_with( const avatar &viewer, const npc &person )
{
    std::map<std::string, bool> result;
    if( !get_creature_tracker().continuous_projection() || viewer.activity || viewer.in_vehicle ||
        viewer.is_mounted() || viewer.in_sleep_state() || viewer.is_dead_state() ||
        viewer.get_grab_type() != object_type::NONE || !person.is_player_ally() ||
        person.is_hallucination() || person.activity || person.in_vehicle || person.assigned_camp ||
        person.has_companion_mission() || !realtime::npc_available_for_dialogue( person ) ||
        !realtime::within_interaction_reach( viewer, person, get_map() ) ) {
        return result;
    }
    const auto add = [&]( const Character &teacher, const Character &student, bool teach ) {
        for( const auto &skill : teacher.skills_offered_to( &student ) ) {
            if( teacher.get_knowledge_level( skill ) > student.get_knowledge_level( skill ) &&
                calc_skill_training_cost_char( teacher, student, skill ) == 0 ) {
                result.emplace( skill.str(), teach );
            }
        }
        for( const auto &prof : teacher.proficiencies_offered_to( &student ) ) {
            if( !skill_id( prof.str() ).is_valid() && student.has_prof_prereqs( prof ) &&
                calc_proficiency_training_cost( teacher, student, prof ) == 0 &&
                calc_proficiency_training_time( teacher, student, prof ) > 0_turns ) {
                result.emplace( prof.str(), teach );
            }
        }
    };
    add( viewer, person, true );
    add( person, viewer, false );
    return result;
}

static bool start_lesson( avatar &viewer, map &here, const JsonObject &obj, inventory_session &session )
{
    const int id = obj.get_int( "person" );
    const auto code = obj.get_string( "skill" );
    const bool teach = obj.get_bool( "teach" );
    const auto offered = session.offered_lessons.find( id );
    if( obj.get_member( "revision" ).get_uint64() != session.revision ||
        obj.get_member( "order_revision" ).get_uint64() != session.order_revision ||
        offered == session.offered_lessons.end() || !offered->second.count( code ) ||
        offered->second.at( code ) != teach || !session.offered_talk.count( id ) ) {
        return false;
    }
    npc *person = g->find_npc( character_id( id ) );
    if( !person || npc_orders::speaking( *person ) || !guest_sees_tile( viewer, person->pos_abs() ) ||
        fp3d_journal::realtime_dialogue_target( viewer, here, id ) != person ) {
        return false;
    }
    const auto current = lessons_with( viewer, *person );
    if( !current.count( code ) || current.at( code ) != teach ) {
        return false;
    }
    talk_function::teach_domain subject;
    if( skill_id( code ).is_valid() ) {
        subject.skill = skill_id( code );
    } else {
        subject.prof = proficiency_id( code );
    }
    Character &teacher = teach ? static_cast<Character &>( viewer ) : *person;
    std::vector<Character *> students{ teach ? static_cast<Character *>( person ) : &viewer };
    if( obj.has_member( "classmates" ) ) {
        std::vector<int> classmates;
        if( !teach || !obj.read( "classmates", classmates ) || classmates.empty() ||
            classmates.size() >= session.offered_lessons.size() ) {
            return false;
        }
        std::set<int> unique{ id };
        for( const int other : classmates ) {
            const auto menu = session.offered_lessons.find( other );
            if( !unique.insert( other ).second || menu == session.offered_lessons.end() ||
                !session.offered_talk.count( other ) || !menu->second.count( code ) ||
                !menu->second.at( code ) ) {
                return false;
            }
            npc *student = fp3d_journal::realtime_dialogue_target( viewer, here, other );
            if( !student || !guest_sees_tile( viewer, student->pos_abs() ) ||
                npc_orders::speaking( *student ) ) {
                return false;
            }
            const auto live = lessons_with( viewer, *student );
            if( !live.count( code ) || !live.at( code ) ) {
                return false;
            }
            students.push_back( student );
        }
    }
    talk_function::start_training_gen( teacher, students, subject, students.size() > 1 );
    return viewer.activity.realtime_lesson() && person->activity.realtime_lesson();
}

static void write_people( JsonOut &out, const avatar &viewer,
                          const std::vector<fp3d_journal::person_entry> &people,
                          inventory_session &session )
{
    out.member( "people" );
    out.start_array();
    session.offered_talk.clear();
    lesson_offers lessons;
    std::map<int, npc_orders::kind> offered_orders;
    for( const auto &entry : people ) {
        if( !guest_sees_tile( viewer, entry.position ) ) {
            continue;
        }
        const npc *person = g->find_npc( character_id( entry.id ) );
        if( !person || person->is_hallucination() ) {
            continue;
        }
        const avatar *leader = entry.following ? npc_orders::leader( *person ) : nullptr;
        const bool eligible = entry.ally && !entry.at_camp && !entry.on_assignment;
        if( eligible && ( entry.can_guard || entry.can_follow ) ) {
            offered_orders.emplace( entry.id, entry.can_guard ? npc_orders::kind::guard :
                                    npc_orders::kind::follow );
        }
        out.start_array();
        out.write( entry.id );
        out.write( entry.name );
        out.write( entry.attitude );
        out.write( entry.position );
        out.write( entry.distance );
        out.write( entry.ally );
        out.write( entry.following );
        out.write( eligible && entry.can_follow );
        out.write( eligible && entry.can_guard );
        out.write( leader && ( leader == &viewer || guest_sees( viewer, *leader ) ) ?
                   entry.following_name : std::string() );
        out.write( entry.speaking );
        out.write( entry.work );
        out.write( entry.at_camp );
        out.write( entry.on_assignment );
        out.write( entry.passenger );
        out.write( entry.driving );
        if( entry.opinion ) {
            // Debt and trade totals stay on the server.
            out.write( entry.opinion->trust );
            out.write( entry.opinion->fear );
            out.write( entry.opinion->value );
            out.write( entry.opinion->anger );
            const bool reachable = !entry.speaking &&
                                   fp3d_journal::realtime_dialogue_target( viewer, get_map(), entry.id ) == person;
            out.write( reachable );
            if( reachable ) {
                session.offered_talk.insert( entry.id );
                if( eligible ) {
                    auto subjects = lessons_with( viewer, *person );
                    if( !subjects.empty() ) {
                        lessons.emplace( entry.id, std::move( subjects ) );
                    }
                }
            }
        }
        out.end_array();
    }
    out.end_array();
    if( !lessons.empty() ) {
        out.member( "lessons" );
        out.start_array();
        for( const auto &[id, subjects] : lessons ) {
            for( const auto &[skill, teach] : subjects ) {
                out.start_array();
                out.write( id );
                out.write( skill );
                out.write( teach );
                out.end_array();
            }
        }
        out.end_array();
    }
    if( lessons != session.offered_lessons || offered_orders != session.offered_orders ) {
        session.offered_lessons = std::move( lessons );
        session.offered_orders = std::move( offered_orders );
        ++session.order_revision;
    }
    out.member( "order_revision", session.order_revision );
}

static bool read_people_rows( const JsonObject &obj, int level,
                              std::vector<fp3d_journal::person_entry> &people,
                              lesson_offers &lessons )
{
    std::set<int> ids;
    for( const JsonArray row : obj.get_array( "people" ) ) {
        fp3d_journal::person_entry entry;
        if( ( row.size() != 7 && row.size() != 10 && row.size() != 16 &&
              row.size() != 20 && row.size() != 21 ) ||
            people.size() >= 1024 ||
            !row.read( 3, entry.position ) || entry.position.z() != level ||
            row.get_int( 4 ) < 0 || row.get_int( 4 ) > MAX_VIEW_DISTANCE ) {
            return false;
        }
        entry.id = row.get_int( 0 );
        if( entry.id <= 0 || !ids.insert( entry.id ).second ) {
            return false;
        }
        entry.name = row.get_string( 1 );
        entry.attitude = row.get_string( 2 );
        entry.distance = row.get_int( 4 );
        entry.ally = row[5].get_bool();
        entry.following = row[6].get_bool();
        if( row.size() >= 10 ) {
            entry.can_follow = row[7].get_bool();
            entry.can_guard = row[8].get_bool();
            entry.following_name = row.get_string( 9 );
        }
        if( row.size() >= 16 ) {
            entry.speaking = row[10].get_bool();
            entry.work = row.get_string( 11 );
            entry.at_camp = row[12].get_bool();
            entry.on_assignment = row[13].get_bool();
            entry.passenger = row[14].get_bool();
            entry.driving = row[15].get_bool();
        }
        if( row.size() >= 20 ) {
            auto &opinion = entry.opinion.emplace();
            opinion.trust = row.get_int( 16 );
            opinion.fear = row.get_int( 17 );
            opinion.value = row.get_int( 18 );
            opinion.anger = row.get_int( 19 );
            entry.can_talk = row.size() == 21 && row[20].get_bool();
        }
        people.push_back( std::move( entry ) );
    }
    lesson_offers offers;
    if( obj.has_member( "lessons" ) ) {
        const auto list = obj.get_array( "lessons" );
        if( list.size() > 8192 ) {
            return false;
        }
        for( const JsonArray row : list ) {
            if( row.size() != 3 ) {
                return false;
            }
            const int id = row.get_int( 0 );
            const auto code = row.get_string( 1 );
            if( code.size() > 256 ||
                ( !skill_id( code ).is_valid() && !proficiency_id( code ).is_valid() ) ||
                std::none_of( people.begin(), people.end(), [&]( const auto &entry ) {
                    return entry.id == id && entry.ally && entry.can_talk;
                } ) || !offers[id].emplace( code, row[2].get_bool() ).second ) {
                return false;
            }
        }
    }
    lessons = std::move( offers );
    return true;
}

bool inventory_snapshot::read_people( const std::string &payload )
{
    try {
        const auto obj = json_loader::from_string( payload.substr( 7 ) ).get_object();
        const auto updated = obj.get_member( "order_revision" ).get_uint64();
        std::vector<fp3d_journal::person_entry> rows;
        const auto base = obj.get_member( "revision" ).get_uint64();
        if( base != revision || updated < order_revision ) {
            // A delayed delta may refer to a different inventory or an older roster.
            // Discard the entire payload without touching the current lesson offers.
            obj.allow_omitted_members();
            return false;
        }
        if( !read_people_rows( obj, player.z(), rows, lessons ) ) {
            return false;
        }
        order_revision = updated;
        journal.people = std::move( rows );
        return true;
    } catch( const std::exception & ) {
        return false;
    }
}

static void write_spell_options( JsonOut &out, avatar &viewer, const std::vector<item_location> &items,
                                 inventory_session::study_offers &lessons )
{
    lessons.clear();
    if( viewer.is_underwater() || viewer.in_sleep_state() ) {
        return;
    }
    size_t count = 0;
    out.member( "spells" );
    out.start_array();
    for( size_t i = 0; i < items.size() && count < 64; ++i ) {
        auto loc = items[i];
        if( !carried_document( viewer, loc ) ) {
            continue;
        }
        const auto add = [&]( const item_location &book, const item_location &device ) {
            const auto *method = book->type->get_use( "learn_spell" );
            const auto *teacher = method ? dynamic_cast<const learn_spell_actor *>( method->get_actor_ptr() ) :
                                  nullptr;
            if( !teacher || !book->is_owned_by( viewer, true ) ||
                !realtime::spell_source_available( viewer, book, device ) ) {
                return;
            }
            for( const auto &name : teacher->spells ) {
                const spell_id id( name );
                if( count >= 64 || !id.is_valid() ) {
                    continue;
                }
                const bool known = viewer.magic->knows_spell( id );
                if( known ) {
                    const auto &studying = viewer.magic->get_spell( id );
                    const auto level = studying.max_book_level();
                    if( studying.is_max_level( viewer ) || ( level && studying.get_level() >= *level ) ) {
                        continue;
                    }
                } else if( !viewer.magic->can_learn_spell( viewer, id ) ) {
                    continue;
                }
                std::string required;
                std::string consent;
                if( !known && id->spell_class.str() != "NONE" && !viewer.has_trait( id->spell_class ) ) {
                    required = id->spell_class.str();
                    consent = remove_color_tags( realtime::spell_class_prompt( id.obj(), viewer ) );
                }
                auto title = remove_color_tags( id->name.translated() );
                if( device ) {
                    title = remove_color_tags( book->tname() ) + " / " + title;
                }
                if( title.empty() || title.size() > 1024 || consent.size() > 4096 ) {
                    continue;
                }
                lessons[static_cast<int>( i )].push_back( { book, name, required, known } );
                out.start_array();
                out.write( static_cast<int>( i ) );
                out.write( title );
                out.write( consent );
                out.write( known );
                out.end_array();
                ++count;
            }
        };
        if( loc->type->get_use( "learn_spell" ) ) {
            add( loc, {} );
        }
        if( loc->is_estorage() ) {
            for( item *file : loc->efiles() ) {
                if( count >= 64 ) {
                    break;
                }
                if( file->type->get_use( "learn_spell" ) ) {
                    add( item_location( loc, file ), loc );
                }
            }
        }
    }
    out.end_array();
}

static void write_documents( JsonOut &out, avatar &viewer, const std::vector<item_location> &items,
                             inventory_session::document_offers &offers )
{
    offers.clear();
    std::vector<item_location> sources;
    // A device's usual inventory name includes its contents. File rows already
    // show the selected title, and can refer to several cards of the same model.
    auto segments = tname::default_tname;
    segments.reset( tname::segments::CONTENTS );
    segments.reset( tname::segments::EMEMORY );
    std::map<const item *, std::string> device_names;
    std::map<std::string, int> counts;
    for( const auto &loc : items ) {
        if( loc->is_estorage() ) {
            if( !carried_document( viewer, loc ) ) {
                continue;
            }
            auto name = remove_color_tags( loc->tname( 1, segments ) );
            const int number = ++counts[name];
            if( number > 1 ) {
                name += " #" + std::to_string( number );
            }
            device_names.emplace( loc.get_item(), std::move( name ) );
        } else if( !scan_source( viewer, loc ) ) {
            continue;
        }
        sources.push_back( loc );
    }
    const auto device_name = [&]( const item_location &loc ) -> const std::string & {
        return device_names.at( loc.get_item() );
    };
    std::map<int, std::vector<std::string>> erase_labels;
    std::map<int, std::vector<std::string>> ebook_labels;
    out.member( "documents" );
    out.start_array();
    for( size_t i = 0; i < items.size() && offers.size() < 16; ++i ) {
        const auto &reader = items[i];
        const bool binder = reader->type->get_use( "BINDER_ADD_RECIPE" );
        if( ( !binder && ( !reader->is_estorage() ||
                           ( !reader->type->get_use( "EBOOKSAVE" ) &&
                             !efile_activity_actor::edevice_has_use( reader.get_item() ) ) ) ) ||
            !carried_document( viewer, reader ) ) {
            continue;
        }
        std::vector<inventory_session::document_offer> options;
        std::vector<std::string> labels;
        const auto add = [&]( const inventory_session::document_offer &choice, const std::string &label ) {
            if( label.size() <= 1024 && options.size() < 64 ) {
                options.push_back( choice );
                labels.push_back( remove_color_tags( label ) );
            }
        };
        if( binder ) {
            binder_options( viewer, reader, options, labels );
        }
        if( !binder && reader->type->get_use( "EBOOKSAVE" ) ) {
            std::set<itype_id> types;
            std::vector<item_location> books;
            auto space = reader->remaining_ememory();
            for( const auto &other : sources ) {
                if( !other->is_estorage() && can_scan( viewer, reader, other ) &&
                    space >= other->ememory_size() && types.insert( other->typeId() ).second ) {
                    books.push_back( other );
                    space -= other->ememory_size();
                    if( books.size() == 64 ) {
                        break;
                    }
                }
            }
            if( books.size() > 1 ) {
                add( { std::nullopt, books.front(), {}, {}, {}, books },
                     fp3d_ui::text( "Scan available books: ", "批量扫描可用书籍：" ) +
                     std::to_string( books.size() ) );
            }
        }
        for( const auto &other : sources ) {
            if( binder || options.size() >= 64 ) {
                break;
            }
            if( !other->is_estorage() ) {
                if( can_scan( viewer, reader, other ) ) {
                    const auto label = other.held_by( viewer ) ? fp3d_ui::text( "Scan: ", "扫描：" ) :
                                       fp3d_ui::text( "Scan from ground: ", "扫描地面书籍：" );
                    add( { std::nullopt, other, {} }, label + other->tname() );
                }
                continue;
            }
            if( realtime::device_job_available( viewer, { reader, { other }, EF_BROWSE, {} } ) ) {
                add( { EF_BROWSE, other, {} }, fp3d_ui::text( "Browse: ", "浏览：" ) + other->tname() );
            }
            if( reader == other || !reader->is_browsed() || !other->is_browsed() ) {
                continue;
            }
            for( const bool from : { false, true } ) {
                auto source = from ? reader : other;
                const auto files = source->efiles();
                if( files.size() > 1 && files.size() <= 64 ) {
                    std::vector<item_location> batch;
                    for( item *entry : files ) {
                        if( entry->is_owned_by( viewer, true ) ) {
                            batch.emplace_back( source, entry );
                        }
                    }
                    for( const bool move : { false, true } ) {
                        const auto op = from ? ( move ? EF_MOVE_FROM_THIS : EF_COPY_FROM_THIS ) :
                                        ( move ? EF_MOVE_ONTO_THIS : EF_COPY_ONTO_THIS );
                        if( batch.size() == files.size() &&
                            realtime::device_job_available( viewer, { reader, { other }, op, batch } ) ) {
                            const auto verb = move ? fp3d_ui::text( "Move all ", "全部移动 " ) :
                                              fp3d_ui::text( "Copy all ", "全部复制 " );
                            const auto &destination = from ? other : reader;
                            add( { op, other, {}, {}, {}, batch }, verb + std::to_string( batch.size() ) +
                                 " · " + device_name( source ) + " → " + device_name( destination ) );
                        }
                    }
                }
                for( item *entry : files ) {
                    if( options.size() >= 64 ) {
                        break;
                    }
                    if( !entry->is_owned_by( viewer, true ) ) {
                        continue;
                    }
                    const item_location file( source, entry );
                    for( const bool move : { false, true } ) {
                        const auto op = from ? ( move ? EF_MOVE_FROM_THIS : EF_COPY_FROM_THIS ) :
                                        ( move ? EF_MOVE_ONTO_THIS : EF_COPY_ONTO_THIS );
                        if( realtime::device_job_available( viewer, { reader, { other }, op, { file } } ) ) {
                            const char *verb = move ? fp3d_ui::text( "Move ", "移动 " ) :
                                               fp3d_ui::text( "Copy ", "复制 " );
                            const auto label = from ? entry->tname() + " → " + device_name( other ) :
                                               device_name( other ) + " → " + entry->tname();
                            add( { op, other, file }, verb + label );
                        }
                    }
                }
            }
        }
        if( !options.empty() ) {
            out.start_array();
            out.write( static_cast<int>( i ) );
            out.write( labels );
            out.end_array();
        }
        // Keep destructive choices out of the ordinary document list on older clients.
        if( !binder ) {
            const size_t limit = options.size() + 64;
            for( auto device : sources ) {
                if( !device->is_estorage() || !device->is_browsed() || options.size() >= limit ) {
                    continue;
                }
                for( item *entry : device->efiles() ) {
                    if( options.size() >= limit ) {
                        break;
                    }
                    const item_location file( device, entry );
                    if( entry->is_owned_by( viewer, true ) &&
                        realtime::device_job_available( viewer, { reader, { device }, EF_WIPE, { file } } ) ) {
                        const auto name = device_name( device ) + " / " + remove_color_tags( entry->tname() );
                        if( name.size() <= 1024 ) {
                            options.push_back( { EF_WIPE, device, file } );
                            erase_labels[static_cast<int>( i )].push_back( name );
                        }
                    }
                }
            }
        }
        // Append books after both legacy ranges so a full library cannot displace
        // transfer actions or change the erase slots on older clients.
        if( !binder && reader->is_browsed() && efile_activity_actor::edevice_has_use( reader.get_item() ) ) {
            const size_t limit = options.size() + 64;
            const auto add_book = [&]( const inventory_session::document_offer &choice,
                                      const std::string &label ) {
                if( options.size() < limit && label.size() <= 1024 ) {
                    options.push_back( choice );
                    ebook_labels[static_cast<int>( i )].push_back( remove_color_tags( label ) );
                }
            };
            for( const auto &other : sources ) {
                if( options.size() >= limit ) {
                    break;
                }
                if( !other->is_estorage() || !other->is_browsed() ||
                    ( reader != other && !realtime::can_read_external_storage( viewer, reader, other ) ) ) {
                    continue;
                }
                auto storage = other;
                for( item *entry : storage->get_contents().ebooks() ) {
                    if( options.size() >= limit ) {
                        break;
                    }
                    const item_location book( storage, entry );
                    if( !readable_ebook( viewer, reader, storage, book ) ) {
                        continue;
                    }
                    const auto title = device_name( storage ) + " / " + entry->tname();
                    inventory_session::document_offer offer{ EF_READ, storage, book };
                    const char *verb = viewer.has_identified( entry->typeId() ) ?
                                       fp3d_ui::text( "Read once", "阅读一次" ) :
                                       fp3d_ui::text( "Skim book", "浏览书籍" );
                    add_book( offer, std::string( verb ) + " " + title );
                    if( viewer.can_study_until_level( *entry ) ) {
                        offer.until_level = true;
                        const char *study = fp3d_ui::text( "Read until you gain a level", "阅读至技能升级" );
                        add_book( offer, std::string( study ) + " " + title );
                    }
                }
            }
        }
        if( !options.empty() ) {
            offers.emplace( static_cast<int>( i ), std::move( options ) );
        }
    }
    out.end_array();
    const auto write_labels = [&]( const char *key, const auto &rows ) {
        out.member( key );
        out.start_array();
        for( const auto &[index, labels] : rows ) {
            out.start_array();
            out.write( index );
            out.write( labels );
            out.end_array();
        }
        out.end_array();
    };
    write_labels( "erase_files", erase_labels );
    write_labels( "ebooks", ebook_labels );
}

static void write_rows( JsonOut &out, std::ostringstream &buffer, avatar &viewer, map &here,
                        const fp3d_inventory::model &view, std::vector<item_location> &items,
                        const std::vector<bodypart_id> &parts, inventory_session::grooming_offers &styles,
                        inventory_session::mend_offers &fixes,
                        inventory_session::document_offers &documents,
                        inventory_session::outfit_offers &outfits,
                        inventory_session::pour_offers &pours, inventory_session::tank_offers &tanks,
                        inventory_session::toolmod_offers &toolmods,
                        inventory_session::study_offers &lessons,
                        inventory_session::robot_offers &robots, realtime::phone_batch &recovery,
                        inventory_session::operation_offers &operations,
                        inventory_session::cell_offers &cells, inventory_session::game_offers &invitations,
                        const std::optional<tripoint_abs_ms> &focus,
                        std::optional<inventory_session::keg_offer> &keg,
                        std::map<fp3d_inventory::pickup_source_key, fp3d_inventory::pickup_site> &sites )
{
    std::vector<fp3d_inventory::placement_tile> placements;
    out.member( "placements" );
    out.start_array();
    for( const auto &tile : fp3d_inventory::placement_tiles( viewer, here, true ) ) {
        if( !guest_sees_tile( viewer, tile.position ) ) {
            continue;
        }
        sites.try_emplace( fp3d_inventory::pickup_source_key{ tile.position, tile.cargo },
                           here, here.get_bub( tile.position ), tile.cargo );
        placements.push_back( tile );
        out.start_array();
        out.write( tile.position );
        out.write( tile.name );
        out.write( tile.stacks );
        out.write( tile.cargo );
        out.end_array();
    }
    out.end_array();
    const auto layers = viewer.top_items_loc();
    outfits.clear();
    styles.clear();
    out.member( "items" );
    out.start_array();
    std::map<const item *, int> ids;
    std::vector<int> lights;
    std::vector<std::pair<int, int>> disassembly_steps;
    std::vector<int> busy_corpses;
    for( const auto &entry : view.entries ) {
        auto loc = entry.location;
        if( !loc || ( entry.nearby && !fp3d_inventory::inspectable( loc, viewer, here ) ) ) {
            continue;
        }
        if( items.size() >= 2048 || buffer.tellp() > 1500000 ) {
            break;
        }
        if( !admission_server::identify_item( *loc ) ) {
            continue;
        }
        if( entry.corpse_busy ) {
            busy_corpses.push_back( static_cast<int>( items.size() ) );
        }
        ids.emplace( &*loc, static_cast<int>( items.size() ) );
        if( !entry.nearby && light_switch( viewer, here, loc ) ) {
            lights.push_back( static_cast<int>( items.size() ) );
        }
        if( auto layers = outfit_layers( viewer, loc ) ) {
            outfits.emplace( static_cast<int>( items.size() ), std::move( *layers ) );
        }
        items.push_back( loc );
        out.start_array();
        out.write( entry.name );
        out.write( entry.group );
        out.write( entry.nearby );
        out.write( entry.equipped );
        out.write( entry.category );
        out.write( entry.volume_l );
        out.write( entry.weight_kg );
        out.write( loc->typeId().str() );
        out.write( loc->has_itype_variant() ? loc->itype_variant().id : std::string() );
        out.write( loc->count() );
        out.write( viewer.is_worn( *loc ) );
        out.write( loc->is_armor() );
        out.write( loc->damage_level() );
        out.start_array();
        if( entry.equipped && viewer.is_worn( *loc ) ) {
            for( const auto &part : parts ) {
                if( loc->covers( part ) ) {
                    out.start_array();
                    out.write( part.id().str() );
                    out.write( loc->get_encumber( viewer, part ) );
                    out.end_array();
                }
            }
        }
        out.end_array();
        out.write( loc->is_craft() );
        // Explicit, viewer-visible state only. Never send arbitrary item vars,
        // script data or the contents of hidden pockets.
        out.write( loc->realtime_item_id );
        out.write( loc->damage() );
        out.write( loc->charges );
        out.write( loc->ammo_remaining() );
        out.write( loc->is_craft() ? loc->item_counter : 0 );
        out.write( units::to_kelvin( loc->temperature ) );
        out.write( loc->get_relative_rot() );
        out.write( loc->get_owner().str() );
        out.write( loc->active );
        const bool disassemble = !viewer.is_worn( *loc ) && can_start_disassembly( *loc ) &&
                                 ( loc.where() == item_location::type::vehicle ?
                                   !realtime::disassembly_cargo_site( viewer, loc ).empty() :
                                   !viewer.in_vehicle && ( loc.where() == item_location::type::map ||
                                           ( loc.held_by( viewer ) && loc->typeId() != itype_id( "disassembly" ) ) ) );
        const int actions = loc->is_owned_by( viewer, true ) && reachable_aboard( viewer, here, loc ) &&
                            fp3d_inventory::accessible( loc, viewer, here ) ? item_actions( viewer, *loc ) : 0;
        if( disassemble ) {
            const int step = realtime::disassembly_step( *loc );
            if( step > 1 ) {
                disassembly_steps.emplace_back( static_cast<int>( items.size() - 1 ), step );
            }
        }
        const int corpse = corpse_actions( viewer, loc );
        out.write( actions | corpse |
                   zone_actions( viewer, loc ) |
                   ( outfits.count( static_cast<int>( items.size() - 1 ) ) ? inventory_snapshot::detail::outfit : 0 ) |
                   ( can_salvage( viewer, loc ) ? inventory_snapshot::detail::salvage : 0 ) |
                   ( can_reel( viewer, loc ) ? inventory_snapshot::detail::reel : 0 ) |
                   leisure_actions( viewer, loc ) |
                   ( crank_charger( viewer, loc ) ? inventory_snapshot::detail::hand_crank : 0 ) |
                   ( meditation_item( viewer, loc ) ? inventory_snapshot::detail::meditate : 0 ) |
                   ( disassemble ? inventory_snapshot::detail::disassemble : 0 ) |
                   ( can_unfold( viewer, loc ) ? inventory_snapshot::detail::unfold : 0 ) |
                   ( loc->made_of( phase_id::LIQUID ) ? inventory_snapshot::detail::liquid : 0 ) );
        out.start_array();
        if( loc->type->get_use( "heal" ) ) {
            for( const auto &part : firstaid_activity_actor::realtime_parts( viewer, loc ) ) {
                if( std::find( parts.begin(), parts.end(), part ) != parts.end() ) {
                    out.write( part.id().str() );
                }
            }
        }
        out.end_array();
        if( viewer.is_worn( *loc ) ) {
            out.write( layer_options( layers, loc ) );
        } else if( corpse & inventory_snapshot::detail::butcher_mask ) {
            const int warnings = realtime::butchery_warnings( viewer, *loc );
            if( warnings ) {
                out.write( 0 );
                out.write( warnings );
            }
        }
        out.end_array();
    }
    out.end_array();
    keg = focused_keg( viewer, here, focus );
    if( keg && !keg->liquid ) {
        out.member( "keg_empty", true );
    } else if( keg ) {
        out.member( "keg" );
        out.start_array();
        out.write( keg->liquid->typeId().str() );
        out.write( keg->amount );
        out.write( can_drink_from_keg( *keg ) );
        out.end_array();
    }
    if( focus ) {
        out.member( "supply" );
        out.start_array();
        for( size_t i = 0; i < items.size(); ++i ) {
            if( !items[i]->is_watertight_container() ) {
                continue;
            }
            player_activity draft;
            const int maximum = draw_supply( viewer, here, focus, keg, items[i], draft );
            if( maximum > 0 ) {
                out.start_array();
                out.write( static_cast<int>( i ) );
                out.write( maximum );
                out.write( draft.get_str_value( 2 ) );
                out.write( draft.get_str_value( 3 ) );
                out.write( draft.get_str_value( 4 ) );
                out.end_array();
            }
        }
        out.end_array();
    }
    if( !lights.empty() ) {
        out.member( "lights", lights );
    }
    if( !disassembly_steps.empty() ) {
        out.member( "disassembly_steps", disassembly_steps );
    }
    write_tank_supplies( out, viewer, here, focus, items, tanks );
    cells.clear();
    for( size_t src = 0; src < items.size() && cells.size() < 2048; ++src ) {
        if( !loose_cell( viewer, items[src] ) ) {
            continue;
        }
        for( size_t dst = 0; dst < items.size() && cells.size() < 2048; ++dst ) {
            if( accepts_cell( viewer, items[dst], *items[src] ) ) {
                cells.emplace( static_cast<int>( src ), static_cast<int>( dst ) );
            }
        }
    }
    if( !cells.empty() ) {
        out.member( "cells" );
        out.start_array();
        for( const auto &pair : cells ) {
            out.start_array();
            out.write( pair.first );
            out.write( pair.second );
            out.end_array();
        }
        out.end_array();
    }
    operations.clear();
    out.member( "operations" );
    out.start_array();
    for( size_t i = 0; i < items.size() && operations.size() < 64; ++i ) {
        if( const auto plan = operation_for( viewer, here, items[i], items ) ) {
            operations.emplace( static_cast<int>( i ), *plan );
            out.start_array();
            out.write( static_cast<int>( i ) );
            out.write( plan->risk );
            out.write( plan->cost );
            out.write( static_cast<bool>( plan->program ) );
            out.write( plan->losses );
            out.end_array();
        }
    }
    out.end_array();
    std::vector<int> kits;
    std::vector<int> cleaners;
    std::vector<int> frozen;
    std::vector<int> infusions;
    std::vector<int> controllers;
    invitations.clear();
    std::vector<std::pair<int, std::string>> play_with;
    std::vector<int> portable;
    std::vector<int> haulable;
    std::vector<int> connect;
    std::vector<int> disconnect;
    for( size_t i = 0; i < items.size(); ++i ) {
        if( items[i]->typeId().str().rfind( "saline_bag_", 0 ) == 0 &&
            realtime::can_start_infusion( viewer, items[i] ) ) {
            infusions.push_back( static_cast<int>( i ) );
        }
        if( available_controller( viewer, items[i] ) ) {
            controllers.push_back( static_cast<int>( i ) );
        }
        if( auto party = game_friends( viewer, items[i] ); !party.empty() ) {
            std::string names;
            for( const auto &entry : party ) {
                const auto person = g->find_npc( character_id( entry.first ) );
                if( person ) {
                    names += ( names.empty() ? "" : ", " ) + person->disp_name();
                }
            }
            if( !names.empty() && names.size() <= 2048 ) {
                play_with.emplace_back( static_cast<int>( i ), names );
                invitations.emplace( static_cast<int>( i ), std::move( party ) );
            }
        }
        if( items[i]->type->get_use( "PORTABLE_GAME" ) &&
            ( leisure_actions( viewer, items[i] ) & inventory_snapshot::detail::play ) ) {
            portable.push_back( static_cast<int>( i ) );
        }
        const auto cable = peer_cable_action( viewer, items[i] );
        if( cable == cable_action::connect || cable == cable_action::loose_end ) {
            connect.push_back( static_cast<int>( i ) );
        }
        if( cable == cable_action::disconnect || cable == cable_action::loose_end ) {
            disconnect.push_back( static_cast<int>( i ) );
        }
        if( haulable_at_feet( viewer, items[i] ) &&
            !std::binary_search( busy_corpses.begin(), busy_corpses.end(), static_cast<int>( i ) ) ) {
            haulable.push_back( static_cast<int>( i ) );
        }
        if( needs_thaw( *items[i] ) ) {
            frozen.push_back( static_cast<int>( i ) );
        }
    }
    if( !frozen.empty() ) {
        out.member( "thaw", frozen );
    }
    if( !connect.empty() ) {
        out.member( "connect", connect );
    }
    if( !disconnect.empty() ) {
        out.member( "disconnect", disconnect );
    }
    if( !infusions.empty() ) {
        out.member( "infusions", infusions );
    }
    recovery = {};
    if( get_creature_tracker().continuous_projection() && std::any_of( items.begin(), items.end(),
    []( const item_location &loc ) { return loc->typeId().str() == "smart_phone_locked"; } ) ) {
        recovery = realtime::recovery_options( viewer, true );
        std::vector<int> phones;
        for( const auto &loc : recovery.phones ) {
            const auto found = ids.find( &*loc );
            if( found == ids.end() ) {
                recovery = {};
                phones.clear();
                break;
            }
            phones.push_back( found->second );
        }
        if( !phones.empty() ) {
            out.member( "phones", phones );
            out.member( "advanced_recovery", !recovery.laptops.empty() );
        }
    }
    const auto_pickup::guest_rules policy( viewer );
    out.member( "pickup_flags", policy.flags );
    out.member( "pickup_patterns", policy.patterns );
    out.member( "pickup_rules" );
    out.start_array();
    for( size_t i = 0; i < items.size(); ++i ) {
        if( items[i] && policy.includes( *items[i] ) ) {
            out.write( static_cast<int>( i ) );
        }
    }
    out.end_array();
    robots = {};
    if( !controllers.empty() && get_creature_tracker().continuous_projection() ) {
        out.member( "controllers", controllers );
        robots.groups[0] = friendly_robots( here, true );
        robots.groups[1] = friendly_robots( here, false );
        out.member( "passive_group", robots.groups[0].size() );
        out.member( "active_group", robots.groups[1].size() );
        out.member( "robots" );
        out.start_array();
        for( const monster &bot : g->all_monsters() ) {
            if( !iuse::robotcontrol_can_target( &viewer, bot ) ) {
                continue;
            }
            // The native device lists unseen robots but never reveals their location.
            const std::string label = bot.name();
            if( label.empty() || label.size() > 512 ) {
                continue;
            }
            robots.targets.emplace_back( bot.realtime_entity_id(), bot.type->id );
            out.write( label );
            if( robots.targets.size() == 64 ) {
                break;
            }
        }
        out.end_array();
    }
    if( !play_with.empty() ) {
        out.member( "play_with", play_with );
    }
    if( !portable.empty() ) {
        out.member( "portable", portable );
    }
    if( !busy_corpses.empty() ) {
        out.member( "busy_corpses", busy_corpses );
    }
    if( !haulable.empty() ) {
        out.member( "haulable", haulable );
    }
    pours.clear();
    toolmods.clear();
    std::vector<int> mods;
    std::vector<int> tools;
    int pack = -1;
    for( size_t i = 0; i < items.size(); ++i ) {
        const auto &it = items[i];
        if( !it->is_owned_by( viewer, true ) || it->is_broken() ) {
            continue;
        }
        if( std::any_of( it->type->use_methods.begin(),
        it->type->use_methods.end(), []( const auto &entry ) {
            return dynamic_cast<const repair_item_actor *>( entry.second.get_actor_ptr() ) != nullptr;
        } ) ) {
            kits.push_back( static_cast<int>( i ) );
        }
        if( it->type->get_use( "WASH_ALL_ITEMS" ) || it->type->get_use( "WASH_HARD_ITEMS" ) ||
            it->type->get_use( "WASH_SOFT_ITEMS" ) ) {
            cleaners.push_back( static_cast<int>( i ) );
        }
        if( !it.held_by( viewer ) ) {
            continue;
        }
        if( it->is_toolmod() ) {
            mods.push_back( static_cast<int>( i ) );
        }
        if( it->is_tool() && !it->is_gun() ) {
            tools.push_back( static_cast<int>( i ) );
        }
        if( it->type->get_use( "HEATPACK" ) && pack < 0 ) {
            pack = static_cast<int>( i );
        }
    }
    if( !mods.empty() && !tools.empty() && !viewer.is_underwater() ) {
        out.member( "toolmods" );
        out.start_array();
        for( const int src : mods ) {
            for( const int dst : tools ) {
                if( toolmods.size() >= 2048 ) {
                    break;
                }
                if( realtime::toolmod_available( viewer, items[dst], items[src] ) ) {
                    const bool permanent = items[src]->is_irremovable();
                    toolmods.emplace( std::make_pair( src, dst ), permanent );
                    out.start_array();
                    out.write( src );
                    out.write( dst );
                    out.write( permanent );
                    out.end_array();
                }
            }
        }
        out.end_array();
    }
    write_spell_options( out, viewer, items, lessons );
    write_documents( out, viewer, items, documents );
    out.member( "tents" );
    out.start_array();
    size_t tents = 0;
    for( size_t i = 0; i < items.size() && tents < 64; ++i ) {
        if( tent_kit( viewer, items[i] ) ) {
            out.start_array();
            out.write( static_cast<int>( i ) );
            out.write( std::vector<std::string>{
                fp3d_ui::text( "North", "北" ), fp3d_ui::text( "Northeast", "东北" ),
                fp3d_ui::text( "East", "东" ), fp3d_ui::text( "Southeast", "东南" ),
                fp3d_ui::text( "South", "南" ), fp3d_ui::text( "Southwest", "西南" ),
                fp3d_ui::text( "West", "西" ), fp3d_ui::text( "Northwest", "西北" )
            } );
            out.end_array();
            ++tents;
        }
    }
    out.end_array();
    fixes.clear();
    for( size_t i = 0; i < items.size() && fixes.size() < 64; ++i ) {
        const auto &loc = items[i];
        if( loc->faults.empty() || !loc.held_by( viewer ) || !loc->is_owned_by( viewer, true ) ) {
            continue;
        }
        for( const fault_id &fault : loc->faults ) {
            for( const fault_fix_id &fix : fault->get_fixes() ) {
                auto &options = fixes[static_cast<int>( i )];
                if( options.size() < 32 ) {
                    options.emplace_back( fault, fix );
                }
            }
        }
    }
    if( !fixes.empty() ) {
        out.member( "mending" );
        out.start_array();
        for( const auto &[index, options] : fixes ) {
            out.start_array();
            out.write( index );
            out.start_array();
            for( const auto &choice : options ) {
                out.write( choice.second->name.translated() );
            }
            out.end_array();
            out.end_array();
        }
        out.end_array();
    }
    bool writing = false;
    for( size_t i = 0; i < items.size() && styles.size() < 16; ++i ) {
        const auto &loc = items[i];
        if( !loc.held_by( viewer ) || !loc->type->get_use( "effect_on_conditions" ) ) {
            continue;
        }
        for( const bool beard : { false, true } ) {
            const auto options = realtime::grooming_options( viewer, loc, beard );
            if( options.empty() || options.size() > 128 ) {
                continue;
            }
            if( !writing ) {
                out.member( "grooming" );
                out.start_array();
                writing = true;
            }
            auto &offer = styles[static_cast<int>( i )];
            offer.beard = beard;
            out.start_array();
            out.write( static_cast<int>( i ) );
            out.write( beard );
            out.start_array();
            for( const auto &choice : options ) {
                out.write( choice.label );
                offer.keys.push_back( choice.key );
            }
            out.end_array();
            out.end_array();
            break;
        }
    }
    if( writing ) {
        out.end_array();
    }
    if( !viewer.is_underwater() && !viewer.controlling_vehicle &&
        get_creature_tracker().continuous_projection() ) {
        // Keep the original container row numbers. Additional ground choices
        // follow each source's containers and use a distinct menu and verb.
        struct ground_row {
            int index;
            std::string label;
            int available;
            int limit;
        };
        std::vector<ground_row> ground_rows;
        std::vector<std::array<int, 4>> pour_drops;
        size_t ground_bytes = 0;
        out.member( "pours" );
        out.start_array();
        size_t left = 2048;
        for( size_t i = 0; i < items.size() && left && buffer.tellp() < 1600000; ++i ) {
            const auto source = realtime::pour_source( items[i] );
            if( !source || !ids.count( source.get_item() ) || !reachable_aboard( viewer, here, source ) ) {
                continue;
            }
            auto choices = fp3d_inventory::pour_options( viewer, here, view, items[i], left );
            std::vector<std::pair<std::string, realtime::liquid_pour>> ground;
            fp3d_inventory::append_map_pours( viewer, here, view, items[i], choices, ground );
            for( auto *list : { &choices, &ground } ) {
                for( auto &[label, plan] : *list ) {
                    if( !left || static_cast<size_t>( buffer.tellp() ) + ground_bytes >= 1600000 ) {
                        break;
                    }
                    if( label.size() > 1024 || ( plan.map_target ?
                        !guest_sees_tile( viewer, *plan.map_target ) :
                        !plan.fixed_tank && !ids.count( plan.destination.get_item() ) ) ) {
                        continue;
                    }
                    const int limit = std::min( plan.amount, plan.available );
                    if( list == &ground ) {
                        ground_bytes += label.size() + 64;
                        ground_rows.push_back( { static_cast<int>( i ), std::move( label ), plan.available, limit } );
                    } else {
                        out.start_array();
                        out.write( static_cast<int>( i ) );
                        out.write( label );
                        out.write( plan.available );
                        out.write( limit );
                        out.end_array();
                        if( !plan.fixed_tank && !plan.map_target && plan.pocket >= 0 && plan.destination &&
                            plan.destination->get_all_contained_pockets()[plan.pocket]->is_type( pocket_type::CONTAINER ) ) {
                            pour_drops.push_back( { static_cast<int>( i ),
                                                    static_cast<int>( pours[static_cast<int>( i )].size() ),
                                                    ids.at( plan.destination.get_item() ), plan.pocket } );
                        }
                    }
                    pours[static_cast<int>( i )].push_back( std::move( plan ) );
                    --left;
                }
            }
        }
        out.end_array();
        if( !ground_rows.empty() ) {
            out.member( "ground_pours" );
            out.start_array();
            for( const auto &row : ground_rows ) {
                out.start_array();
                out.write( row.index );
                out.write( row.label );
                out.write( row.available );
                out.write( row.limit );
                out.end_array();
            }
            out.end_array();
        }
        if( !pour_drops.empty() ) {
            out.member( "pour_drops", pour_drops );
        }
    }
    if( buffer.tellp() < 1500000 && std::any_of( items.begin(), items.end(), [&]( const auto &food ) {
    return food_kind( viewer, here, food ) != 0;
    } ) ) {
        const auto offers = kitchen( viewer, here, items );
        if( !offers.empty() ) {
            out.member( "heaters" );
            out.start_array();
            for( const auto &offer : offers ) {
                const auto &row = offer.option;
                out.start_array();
                out.write( row.key );
                out.write( row.label );
                out.write( row.kinds );
                out.write( row.capacity_ml );
                out.write( row.cost_per_use );
                out.write( row.remaining );
                out.end_array();
            }
            out.end_array();
            out.member( "foods" );
            out.start_array();
            std::vector<std::array<int, 3>> outputs;
            for( size_t i = 0; i < items.size(); ++i ) {
                const auto &food = items[i];
                const int kind = food_kind( viewer, here, food );
                if( !kind ) {
                    continue;
                }
                const auto mass = food->weight( false, false ) / food->count() * food->count();
                const int ml = units::to_milliliter( food->volume( false, true, food->count() ) );
                if( mass <= 0_gram || mass > 1000_kilogram || ml <= 0 ) {
                    continue;
                }
                out.start_array();
                out.write( static_cast<int>( i ) );
                out.write( kind );
                out.write( ml );
                out.write( static_cast<int>( units::to_milligram( mass ) ) );
                out.write( food->has_own_flag( flag_FROZEN ) && !food->has_own_flag( flag_EATEN_COLD ) );
                out.end_array();
                if( kind == 2 ) {
                    for( size_t j = 0; j < items.size() && outputs.size() < 512; ++j ) {
                        const int capacity = hot_capacity( viewer, here, food, items[j] );
                        if( capacity > 0 ) {
                            outputs.push_back( { static_cast<int>( i ), static_cast<int>( j ), capacity } );
                        }
                    }
                }
            }
            out.end_array();
            if( !outputs.empty() ) {
                out.member( "heat_outputs", outputs );
            }
        }
    }
    if( !cleaners.empty() || pack >= 0 ) {
        out.member( "care" );
        out.start_array();
        for( size_t i = 0; i < items.size(); ++i ) {
            const auto &it = items[i];
            if( !realtime_transfer_reachable( it, viewer ) || !reachable_aboard( viewer, here, it ) ) {
                continue;
            }
            const bool heat = pack >= 0 && it.held_by( viewer ) && it->is_food() && it->has_temperature() &&
                              !it->has_own_flag( flag_HOT ) &&
                              ( !it->made_of_from_type( phase_id::LIQUID ) ||
                                it.where() == item_location::type::container );
            int cleaner = -1;
            int choices = 0;
            if( it->has_flag( flag_FILTHY ) && !it->made_of( phase_id::LIQUID ) ) {
                for( const int kit : cleaners ) {
                    if( realtime::wash_tool_for( *items[kit], *it ) &&
                        realtime_transfer_reachable( items[kit], viewer ) && reachable_aboard( viewer, here, items[kit] ) ) {
                        cleaner = kit;
                        choices = wash_choices( viewer, washing_requirements_for_volume(
                                                    it->volume( false, true, it->count() ) ) );
                        break;
                    }
                }
            }
            if( heat || choices ) {
                out.start_array();
                out.write( static_cast<int>( i ) );
                out.write( heat ? pack : -1 );
                out.write( choices ? cleaner : -1 );
                out.write( choices );
                out.end_array();
            }
        }
        out.end_array();
    }
    if( !kits.empty() ) {
        out.member( "repairs" );
        out.start_array();
        for( size_t i = 0; i < items.size(); ++i ) {
            if( items[i]->damage() <= 0 || !items[i].held_by( viewer ) ) {
                continue;
            }
            for( const int kit : kits ) {
                if( const auto *method = repair_method( viewer, items[kit], items[i], false ) ) {
                    out.start_array();
                    out.write( static_cast<int>( i ) );
                    out.write( kit );
                    if( items[i]->realtime_item_id && items[kit]->realtime_item_id &&
                        repeat_mending( viewer, items[i], *method ) ) {
                        out.write( true );
                    }
                    out.end_array();
                    break;
                }
            }
        }
        out.end_array();
    }
    // References use the filtered snapshot, never raw addresses or client locations.
    out.member( "groups" );
    out.start_array();
    std::vector<std::pair<int, int>> placement_groups;
    int group_index = 0;
    for( const auto &group : view.groups ) {
        int parent = -1;
        if( group.container ) {
            const auto owner = ids.find( &*group.container );
            if( owner == ids.end() ) {
                continue;
            }
            parent = owner->second;
        }
        std::vector<int> children;
        for( const auto index : group.entries ) {
            const auto &loc = view.entries[index].location;
            if( loc && ids.count( &*loc ) ) {
                children.push_back( ids.at( &*loc ) );
            }
        }
        const auto placement = group.nearby && parent < 0 && group.tile ?
                               std::find_if( placements.begin(), placements.end(), [&]( const auto &tile ) {
            return tile.position == *group.tile && tile.cargo == group.vehicle;
        } ) : placements.end();
        // An empty locker or cargo bay can still receive items. Omit the empty
        // ground piles in the aggregate Ground tab, as before.
        if( group.nearby && parent < 0 && children.empty() &&
            ( placement == placements.end() || group.source_sprite.empty() ) ) {
            continue;
        }
        if( placement != placements.end() ) {
            placement_groups.emplace_back( group_index, placement - placements.begin() );
        }
        ++group_index;
        out.start_array();
        out.write( parent );
        out.write( group.pocket_index );
        out.write( group.name );
        out.write( group.nearby );
        out.write( group.capacity_l );
        out.write( group.used_l );
        out.write( group.sealed );
        out.write( children );
        out.write( group.source_sprite );
        out.write( group.vehicle );
        out.end_array();
    }
    out.end_array();
    if( !placement_groups.empty() ) {
        out.member( "placement_groups", placement_groups );
    }
}

int guest_autopickup( avatar &viewer, map &here )
{
    using rules = auto_pickup::guest_rules;
    const rules policy( viewer );
    if( !( policy.flags & rules::enabled ) || !get_creature_tracker().continuous_projection() ||
        viewer.is_dead_state() || viewer.activity || viewer.in_vehicle || viewer.is_mounted() ||
        viewer.is_hauling() || viewer.in_sleep_state() || viewer.is_underwater() ||
        !viewer.get_faction() || &viewer == &get_avatar() || !here.inbounds( viewer.pos_abs() ) ) {
        return 0;
    }
    const tripoint_bub_ms origin = viewer.pos_bub( here );
    const int radius = policy.flags & rules::adjacent ? 1 : 0;
    static const zone_type_id disabled( "NO_AUTO_PICKUP" );
    int moved = 0;
    bool checked_safety = false;
    for( const auto &tile : here.points_in_radius( origin, radius ) ) {
        if( !here.inbounds( tile ) || !here.has_items( tile ) || !here.accessible_items( tile ) ||
            !here.could_see_items( tile, viewer ) || here.has_flag( ter_furn_flag::TFLAG_SEALED, tile ) ||
            ( tile != origin && !guest_sees_tile( viewer, here.get_abs( tile ) ) ) ||
            zone_manager::get_manager().has( disabled, here.get_abs( tile ), viewer.get_faction()->id ) ) {
            continue;
        }
        if( !checked_safety && ( policy.flags & rules::safe ) ) {
            for( const Creature *critter : viewer.get_visible_creatures( MAX_VIEW_DISTANCE ) ) {
                if( viewer.attitude_to( *critter ) == Creature::Attitude::HOSTILE ) {
                    return 0;
                }
            }
            checked_safety = true;
        }
        const auto pile = here.i_at( tile );
        std::vector<item_stack::iterator> candidates;
        for( auto it = pile.begin(); it != pile.end(); ++it ) {
            if( it->is_owned_by( viewer, true ) && !it->has_var( "activity_var" ) ) {
                candidates.push_back( it );
            }
        }
        for( const auto &choice : auto_pickup::select_items( candidates, tile, &policy ) ) {
            if( !choice.first || choice.first->has_var( "activity_var" ) ) {
                continue;
            }
            const auto contents = choice.first->all_items_ptr();
            if( std::any_of( contents.begin(), contents.end(), [&]( const item *inside ) {
                return !inside->is_owned_by( viewer, true ) || inside->has_var( "activity_var" ) ||
                       ( !( policy.flags & rules::owned ) && inside->is_owned_by( viewer ) ) ||
                       policy.match( *inside ) == rule_state::BLACKLISTED;
            } ) ) {
                continue;
            }
            const auto name = choice.first->tname();
            if( transfer( viewer, here, choice.first, true, 0, false ) ) {
                ++moved;
                viewer.add_msg_if_player( m_info, _( "You pick up the %s." ), name );
            }
        }
    }
    return moved;
}

struct station_offer {
    std::vector<realtime::station_quote> pumps;
    item_location tool;
};

std::string inventory_session::station_work( avatar &viewer, map &here, const JsonObject &obj,
        bool commit )
{
    std::ostringstream response;
    response << "fuelui:";
    JsonOut out( response );
    out.start_object();
    out.member( "request", obj.get_member( "request" ).get_uint64() );
    const auto access = [&]( const tripoint_abs_ms &pos ) {
        return get_creature_tracker().continuous_projection() && !viewer.is_hauling() &&
               here.inbounds( pos ) && pos.z() == viewer.posz() && square_dist( pos, viewer.pos_abs() ) == 1 &&
               guest_sees_tile( viewer, pos ) && realtime::can_reach_door( viewer, here, pos );
    };
    if( commit ) {
        const auto revision = obj.get_member( "offer" ).get_uint64();
        const int index = obj.get_int( "row" );
        const int liters = obj.get_int( "liters" ); // 0 refunds, -1 runs the panel tool.
        const auto perform = [&]() {
            if( !station || revision != station_revision ) {
                return false;
            }
            auto offer = std::move( station );
            if( index < 0 || static_cast<size_t>( index ) >= offer->pumps.size() ) {
                return false;
            }
            const auto &quote = offer->pumps[index];
            if( !access( quote.terminal ) ) {
                return false;
            }
            if( liters != -1 ) {
                return realtime::pay_for_fuel( viewer, here, quote, liters );
            }
            const auto live = realtime::quote_fuel( viewer, here, quote.terminal, quote.number );
            return live && *live == quote && offer->tool && offer->tool.held_by( viewer ) &&
                   offer->tool->is_owned_by( viewer, true ) &&
                   realtime::start_device_work( viewer, here, here.get_bub( quote.terminal ),
                                                offer->tool, quote.number );
        };
        out.member( "started", perform() );
    } else {
        const tripoint_abs_ms site( obj.get_int( "x" ), obj.get_int( "y" ), obj.get_int( "z" ) );
        station = std::make_shared<station_offer>();
        out.member( "offer", ++station_revision );
        out.member( "rows" );
        out.start_array();
        if( access( site ) ) {
            for( item *it : viewer.items_with( [&]( const item &candidate ) {
                return !candidate.is_broken() && candidate.is_owned_by( viewer, true ) &&
                       candidate.get_quality( quality_id( "HACK" ) ) > 0 && candidate.ammo_sufficient( &viewer );
            } ) ) {
                const item_location tool( viewer, it );
                if( realtime_transfer_reachable( tool, viewer ) ) {
                    station->tool = tool;
                    break;
                }
            }
            for( int i = 0; i < 96 && iexamine::getGasPumpByNumber( here.get_bub( site ), i ); ++i ) {
                const auto quote = realtime::quote_fuel( viewer, here, site, i );
                if( !quote ) {
                    continue;
                }
                station->pumps.push_back( *quote );
                out.start_array();
                out.write( i + 1 );
                out.write( quote->diesel );
                out.write( quote->price );
                out.write( quote->maximum );
                out.write( quote->refund );
                out.write( station->tool && quote->stock ? station->tool->typeId().str() : std::string() );
                out.end_array();
            }
        }
        out.end_array();
    }
    out.end_object();
    return response.str();
}

struct processor_work_offer {
    struct source {
        item_location loc;
        itype_id type;
        int count = 0;
        bool held = false;
        tripoint_abs_ms pos;

        explicit source( const item_location &it, const avatar &viewer ) : loc( it ) {
            if( it ) {
                type = it->typeId();
                count = it->count();
                held = it.held_by( viewer );
                pos = it.pos_abs();
            }
        }

        bool current( const avatar &viewer ) const {
            return count == 0 || ( loc && type == loc->typeId() && count == loc->count() &&
                                   held == loc.held_by( viewer ) && ( held || pos == loc.pos_abs() ) &&
                                   realtime_transfer_reachable( loc, viewer, 1 ) );
        }
    };
    struct choice {
        std::string op;
        source material;
        source tinder;
    };
    std::uint64_t owner = 0;
    player_activity batch;
    std::vector<choice> rows;
};

std::string inventory_session::processor_work( avatar &viewer, map &here, const JsonObject &obj,
        bool commit )
{
    using realtime::heat_processor;
    using realtime::processor_action;
    using source = processor_work_offer::source;
    std::ostringstream response;
    response << "heatui:";
    JsonOut out( response );
    out.start_object();
    out.member( "request", obj.get_member( "request" ).get_uint64() );
    const auto access = [&]( const tripoint_abs_ms &pos ) {
        return get_creature_tracker().continuous_projection() && !viewer.activity && !viewer.in_vehicle &&
               !viewer.is_hauling() && here.inbounds( pos ) && pos.z() == viewer.posz() &&
               square_dist( pos, viewer.pos_abs() ) == 1 && guest_sees_tile( viewer, pos ) &&
               !get_creature_tracker().creature_at<Creature>( pos ) &&
               realtime::can_reach_door( viewer, here, pos );
    };
    if( commit ) {
        const auto revision = obj.get_member( "offer" ).get_uint64();
        const int index = obj.get_int( "row" );
        const int qty = obj.get_int( "quantity" );
        const auto perform = [&]() {
            if( !processor || processor_revision != revision ) {
                return false;
            }
            auto offer = std::move( processor );
            if( offer->owner != viewer.realtime_entity_id() || index < 0 ||
                static_cast<size_t>( index ) >= offer->rows.size() ||
                !access( offer->batch.placement ) || !realtime::processor_unchanged( offer->batch, viewer, here ) ) {
                return false;
            }
            auto &row = offer->rows[index];
            if( !row.material.current( viewer ) || !row.tinder.current( viewer ) || qty < 1 ) {
                return false;
            }
            const auto tile = here.get_bub( offer->batch.placement );
            const auto &op = row.op;
            auto &loc = row.material.loc;
            if( op == "load" || op == "fuel" ) {
                return qty <= row.material.count && realtime::transfer_processor( viewer, here, tile,
                       op == "load" ? processor_action::load : processor_action::fuel, { { loc, qty } } );
            }
            if( qty != 1 ) {
                return false;
            }
            if( op == "unload" || op == "rake" ) {
                return realtime::transfer_processor( viewer, here, tile,
                       op == "unload" ? processor_action::unload : processor_action::rake );
            }
            if( op == "stop" ) {
                return realtime::stop_processor( here, tile );
            }
            if( op == "open" ) {
                return realtime::finish_firing( here, tile );
            }
            if( op != "light" || !loc || loc->is_broken() || !loc->ammo_sufficient( &viewer ) ) {
                return false;
            }
            const auto *use = loc->type->get_use( "firestarter" );
            const auto *starter = use ? dynamic_cast<const firestarter_actor *>( use->get_actor_ptr() ) : nullptr;
            return starter && starter->use_with_tinder( &viewer, *loc, &here, tile, row.tinder.loc ).value_or( -1 ) == 0 &&
                   viewer.activity.id().str() == "ACT_START_FIRE";
        };
        out.member( "started", perform() );
    } else {
        const tripoint_abs_ms site( obj.get_int( "x" ), obj.get_int( "y" ), obj.get_int( "z" ) );
        processor = std::make_shared<processor_work_offer>();
        processor->owner = viewer.realtime_entity_id();
        out.member( "offer", ++processor_revision );
        out.member( "rows" );
        out.start_array();
        const auto add = [&]( const std::string &op, const item_location &loc = {},
                              const item_location &tinder = {}, int minutes = 0 ) {
            if( processor->rows.size() >= 96 ) {
                return;
            }
            processor->rows.push_back( { op, source( loc, viewer ), source( tinder, viewer ) } );
            out.start_array();
            out.write( op );
            out.write( loc ? loc->typeId().str() : std::string() );
            out.write( tinder ? tinder->typeId().str() : std::string() );
            out.write( op == "load" || op == "fuel" ? loc->count() : minutes );
            out.write( loc && !loc.held_by( viewer ) );
            out.end_array();
        };
        const auto list = [&]() {
            if( !access( site ) ) {
                return;
            }
            const auto tile = here.get_bub( site );
            const auto kind = realtime::heat_processor_at( here.furn( tile ) );
            if( kind == heat_processor::none || here.i_at( tile ).size() > 1024 ) {
                return;
            }
            realtime::bind_processor( processor->batch, here, tile );
            if( !realtime::processor_unchanged( processor->batch, viewer, here ) ) {
                return;
            }
            if( kind == heat_processor::firing ) {
                const int seconds = to_seconds<int>( realtime::firing_remaining( here, tile ) );
                add( seconds > 0 ? "wait" : "open", {}, {}, ( seconds + 59 ) / 60 );
                return;
            }
            const bool kiln = kind == heat_processor::kiln;
            bool loaded = false;
            bool fueled = false;
            for( const auto &it : here.i_at( tile ) ) {
                if( !kiln && it.typeId().str() == "charcoal" ) {
                    fueled = true;
                } else {
                    loaded = true;
                }
            }
            if( fueled ) {
                add( "rake" );
            }
            if( kind == heat_processor::smoking ) {
                add( "stop" );
                return;
            }
            const auto carried = viewer.all_items_loc();
            if( loaded ) {
                add( "unload" );
                std::set<itype_id> tools;
                for( const auto &tool : carried ) {
                    if( !tool || !tool->type->get_use( "firestarter" ) || tool->is_broken() ||
                        !tool->ammo_sufficient( &viewer ) || !realtime_transfer_reachable( tool, viewer ) ||
                        !tools.insert( tool->typeId() ).second ) {
                        continue;
                    }
                    if( kiln && tool->has_flag( flag_REQUIRES_TINDER ) && !here.tinder_at( tile ) ) {
                        std::set<itype_id> seen;
                        for( const auto &it : carried ) {
                            if( it && it != tool && it->has_flag( flag_TINDER ) && !it->active && it->empty() &&
                                it->count() > 0 && realtime_transfer_reachable( it, viewer ) &&
                                seen.insert( it->typeId() ).second ) {
                                add( "light", tool, it );
                            }
                        }
                    } else {
                        add( "light", tool );
                    }
                }
            }
            const auto supply = [&]( const item_location &it ) {
                if( !it || it->count() < 1 || it->is_irremovable() || viewer.is_worn( *it ) ||
                    !realtime_transfer_reachable( it, viewer, 1 ) ) {
                    return;
                }
                if( !kiln && it->typeId().str() == "charcoal" ) {
                    add( "fuel", it );
                } else if( kiln ? realtime::kiln_input( *it ) : it->has_flag( flag_SMOKABLE ) && !it->rotten() ) {
                    add( "load", it );
                }
            };
            for( const auto &loc : carried ) {
                supply( loc );
            }
            for( const auto &p : here.points_in_radius( viewer.pos_bub( here ), 1 ) ) {
                if( p != tile && guest_sees_tile( viewer, here.get_abs( p ) ) ) {
                    for( item &it : here.i_at( p ) ) {
                        supply( item_location( map_cursor( p ), &it ) );
                    }
                }
            }
        };
        list();
        out.end_array();
    }
    out.end_object();
    return response.str();
}

struct camp_work_offer {
    struct choice {
        std::string op;
        int argument;
        bool enabled;
    };
    tripoint_abs_ms site;
    std::string name;
    faction_id owner;
    int food = 0;
    std::vector<choice> rows;
    std::vector<basecamp::board_project> projects;
    basecamp::stock_batch provisions;
    basecamp::stock_batch including_vitamins;
};

static basecamp *accessible_board( avatar &viewer, map &here, const tripoint_abs_ms &site )
{
    if( !get_creature_tracker().continuous_projection() || viewer.activity || viewer.is_dead_state() ||
        viewer.in_sleep_state() || viewer.is_underwater() || viewer.in_vehicle || viewer.is_mounted() ||
        viewer.is_hauling() || viewer.is_blind() || viewer.posz() != site.z() ||
        !here.inbounds( site ) || square_dist( viewer.pos_abs(), site ) > 1 ||
        !guest_sees_tile( viewer, site ) || !here.furn( here.get_bub( site ) )->has_examine( iexamine::bulletin_board ) ) {
        return nullptr;
    }
    const auto found = overmap_buffer.find_camp( project_to<coords::omt>( site ).xy() );
    if( !found || !( *found )->is_valid() || !( *found )->get_owner().is_valid() ||
        !viewer.get_faction() || ( *found )->camp_omt_pos().z() != site.z() ||
        !( *found )->allowed_access_by( viewer ) ) {
        return nullptr;
    }
    ( *found )->validate_bb_pos( site );
    return ( *found )->get_bb_pos() == site ? *found : nullptr;
}

static bool can_change_post( avatar &viewer, basecamp &camp, npc &person, bool assign )
{
    if( !person.is_player_ally() || person.is_hallucination() || person.is_dead_state() ||
        person.in_sleep_state() || person.in_vehicle || person.activity || person.has_companion_mission() ||
        npc_orders::speaking( person ) || !realtime::npc_available_for_dialogue( person ) ||
        !guest_sees_tile( viewer, person.pos_abs() ) || !viewer.sees( get_map(), person ) ||
        !person.can_hear( viewer.pos_bub(), viewer.get_shout_volume() ) ||
        ( person.pos_abs_omt() != camp.camp_omt_pos() &&
          !camp.point_within_camp( person.pos_abs_omt() ) ) ||
        overmap_buffer.find_npc( person.getID() ).get() != &person ) {
        return false;
    }
    return assign ? !person.assigned_camp && npc_orders::can_issue( viewer, person, npc_orders::kind::guard ) :
           person.assigned_camp == camp.camp_omt_pos() && person.companion_mission_role_id != "FACTION_CAMP";
}

static comp_list nearby_builders( avatar &viewer, basecamp &camp )
{
    comp_list result;
    for( const auto &worker : camp.get_npcs_assigned() ) {
        if( worker && g->find_npc( worker->getID() ) == worker.get() &&
            can_change_post( viewer, camp, *worker, false ) ) {
            result.push_back( worker );
        }
    }
    return result;
}

std::string inventory_session::camp_work( avatar &viewer, map &here, const JsonObject &obj,
        bool commit )
{
    std::ostringstream response;
    response << "campui:";
    JsonOut out( response );
    out.start_object();
    out.member( "request", obj.get_member( "request" ).get_uint64() );
    if( commit ) {
        const auto revision = obj.get_member( "offer" ).get_uint64();
        const int index = obj.get_int( "row" );
        const auto perform = [&]() {
            if( !bulletin || revision != board_revision ) {
                return false;
            }
            auto offer = std::move( bulletin );
            basecamp *camp = accessible_board( viewer, here, offer->site );
            if( !camp || camp->get_owner() != offer->owner || camp->camp_name() != offer->name ||
                index < 0 || static_cast<size_t>( index ) >= offer->rows.size() ) {
                return false;
            }
            const auto &choice = offer->rows[index];
            if( !choice.enabled ) {
                return false;
            }
            if( choice.op == "meal" ) {
                return camp->available_calories() == offer->food &&
                       camp->serve_realtime_meal( viewer, choice.argument, true ) > 0;
            }
            if( viewer.get_faction()->id != offer->owner ) {
                return false;
            }
            if( choice.op == "food" || choice.op == "all_food" ) {
                const bool all = choice.op == "all_food";
                return camp->distribute_batch( viewer, all, all ? offer->including_vitamins : offer->provisions );
            }
            if( choice.op == "build" || choice.op == "finish" ) {
                return choice.argument >= 0 && static_cast<size_t>( choice.argument ) < offer->projects.size() &&
                       camp->apply_project( viewer, nearby_builders( viewer, *camp ), offer->projects[choice.argument] );
            }
            const bool assign = choice.op == "assign";
            auto *person = g->find_npc( character_id( choice.argument ) );
            if( !person || !can_change_post( viewer, *camp, *person, assign ) ) {
                return false;
            }
            if( assign ) {
                if( !npc_orders::issue( viewer, *person, npc_orders::kind::guard ) ) {
                    return false;
                }
                camp->add_assignee( person->getID() );
            } else {
                camp->remove_assignee( person->getID() );
                talk_function::assign_guard( *person );
            }
            return true;
        };
        out.member( "started", perform() );
    } else {
        const tripoint_abs_ms site( obj.get_int( "x" ), obj.get_int( "y" ), obj.get_int( "z" ) );
        bulletin = std::make_shared<camp_work_offer>();
        auto &offer = *bulletin;
        out.member( "offer", ++board_revision );
        out.member( "rows" );
        out.start_array();
        const auto add = [&]( const std::string &op, const std::string &name, int argument, bool enabled ) {
            if( offer.rows.size() >= 96 || name.size() > 512 ) {
                return;
            }
            offer.rows.push_back( { op, argument, enabled } );
            out.start_array();
            out.write( op );
            out.write( name );
            out.write( enabled );
            out.end_array();
        };
        if( auto *camp = accessible_board( viewer, here, site ) ) {
            offer.site = site;
            offer.owner = camp->get_owner();
            offer.name = camp->camp_name();
            offer.food = camp->available_calories();
            add( "board", offer.name + "  " + std::to_string( offer.food ) + " kcal", 0, false );
            for( int size : { 500, 1250, 2000 } ) {
                const int amount = std::min( offer.food, size );
                add( "meal", std::to_string( amount ) + " kcal", amount, amount > 0 );
                if( amount < size || amount == offer.food ) {
                    break;
                }
            }
            if( viewer.get_faction()->id == offer.owner ) {
                offer.provisions = camp->food_for_distribution( viewer, false );
                offer.including_vitamins = camp->food_for_distribution( viewer, true );
                add( "food", std::to_string( offer.provisions.size() ), 0, !offer.provisions.empty() );
                if( offer.including_vitamins != offer.provisions ) {
                    add( "all_food", std::to_string( offer.including_vitamins.size() ), 0, true );
                }
                for( npc &person : g->all_npcs() ) {
                    if( can_change_post( viewer, *camp, person, true ) ) {
                        add( "assign", person.disp_name(), person.getID().get_value(), true );
                    }
                }
                for( const auto &worker : camp->get_npcs_assigned() ) {
                    if( worker && !worker->is_dead_state() ) {
                        const bool nearby = g->find_npc( worker->getID() ) == worker.get();
                        add( "relieve", worker->get_name(), worker->getID().get_value(),
                             nearby && can_change_post( viewer, *camp, *worker, false ) );
                    }
                }
                offer.projects = camp->board_projects( viewer, nearby_builders( viewer, *camp ) );
                for( size_t i = 0; i < offer.projects.size(); ++i ) {
                    const auto &job = offer.projects[i];
                    add( job.returning ? "finish" : "build", job.label, static_cast<int>( i ), job.ready );
                }
            }
        }
        out.end_array();
    }
    out.end_object();
    return response.str();
}

struct animal_work_offer {
    struct choice {
        std::string op;
        item_location loc;
        std::uint64_t item_id;
        int count;
    };
    std::uint64_t entity = 0;
    mtype_id type;
    tripoint_abs_ms site;
    std::vector<choice> rows;
};

std::string inventory_session::animal_work( avatar &viewer, map &here, const JsonObject &obj,
        bool start )
{
    const auto request = obj.get_member( "request" ).get_uint64();
    std::ostringstream response;
    response << "animal:";
    JsonOut out( response );
    out.start_object();
    out.member( "request", request );
    const auto entity = start ? ( animal ? animal->entity : 0 ) : obj.get_member( "entity" ).get_uint64();
    auto &tracker = get_creature_tracker();
    monster *pet = nullptr;
    if( entity && !viewer.activity && !viewer.in_sleep_state() && !viewer.is_underwater() &&
        !viewer.is_mounted() && !viewer.in_vehicle && tracker.continuous_projection() ) {
        for( monster &candidate : g->all_monsters() ) {
            if( candidate.realtime_entity_id() == entity && !candidate.is_dead_state() &&
                !candidate.is_hallucination() &&
                ( candidate.has_effect( efftype_id( "pet" ) ) || realtime::can_service_robot( viewer, candidate ) ) &&
                realtime::within_interaction_reach( viewer, candidate, here ) &&
                guest_sees_tile( viewer, candidate.pos_abs() ) && viewer.sees( here, candidate ) ) {
                pet = &candidate;
                break;
            }
        }
    }
    const auto usable = [&]( const item_location &loc ) {
        return loc && loc.held_by( viewer ) && loc->is_owned_by( viewer, true ) &&
               fp3d_inventory::accessible( loc, viewer, here );
    };
    const auto storable = [&]( const item_location &loc ) {
        // Loose liquid and gas cannot be stashed separately from their container.
        return pet->storage_item && !viewer.is_worn( *loc ) && loc->made_of( phase_id::SOLID ) &&
               viewer.can_drop( *loc ).success();
    };
    const auto shear = [&]() {
        return pet->shearable() && !pet->has_effect( efftype_id( "sheared" ) ) &&
               season_of_year( calendar::turn ) != WINTER && viewer.has_quality( quality_id( "SHEAR" ) );
    };
    if( start ) {
        const auto offer = obj.get_member( "offer" ).get_uint64();
        const int row = obj.get_int( "row" );
        bool accepted = false;
        if( animal && offer == animal_revision && row >= 0 &&
            static_cast<size_t>( row ) < animal->rows.size() ) {
            const auto selected = std::move( animal );
            const auto &choice = selected->rows[row];
            const auto &loc = choice.loc;
            if( pet && pet->type->id == selected->type ) {
                if( choice.op == "disable" || choice.op == "follow" || choice.op == "resume" ) {
                    const bool mode = choice.op != "disable";
                    if( selected->site == pet->pos_abs() &&
                        ( !mode || pet->has_effect( efftype_id( "docile" ) ) == ( choice.op == "resume" ) ) ) {
                        accepted = realtime::start_robot_work( viewer, *pet, mode, here, tracker );
                    }
                } else if( !pet->has_effect( efftype_id( "pet" ) ) ) {
                    accepted = false;
                } else if( choice.op == "play" && pet->has_flag( mon_flag_CANPLAY ) ) {
                    monexamine::play_with( viewer, *pet );
                    accepted = viewer.activity.id().str() == "ACT_PLAY_WITH_PET";
                } else if( choice.op == "shear" && shear() ) {
                    monexamine::shear_animal( viewer, *pet );
                    accepted = viewer.activity.id().str() == "ACT_SHEARING";
                } else if( choice.item_id && usable( loc ) && choice.item_id == loc->realtime_item_id &&
                           choice.count == loc->count() ) {
                    if( choice.op == "milk" && !loc->is_broken() ) {
                        liquid_dest_opt dest;
                        dest.dest_opt = LD_ITEM;
                        dest.item_loc = loc;
                        accepted = milk_activity_actor::start_realtime( viewer, *pet, dest, here, tracker );
                    } else if( choice.op == "stash" && storable( loc ) ) {
                        accepted = stash_activity_actor::start_realtime( viewer, *pet,
                                   { { loc, choice.count } }, here, tracker );
                    }
                }
            }
        }
        out.member( "started", accepted );
    } else {
        animal = std::make_shared<animal_work_offer>();
        out.member( "offer", ++animal_revision );
        out.member( "rows" );
        out.start_array();
        const auto add = [&]( const std::string &op, const std::string &name, bool enabled,
                              item_location loc = item_location() ) {
            if( animal->rows.size() >= 96 || name.size() > 512 ||
                ( loc && !admission_server::identify_item( *loc ) ) ) {
                return;
            }
            animal->rows.push_back( { op, loc, loc ? loc->realtime_item_id : 0, loc ? loc->count() : 0 } );
            out.start_array();
            out.write( op );
            out.write( name );
            out.write( enabled );
            out.end_array();
        };
        if( pet ) {
            animal->entity = entity;
            animal->type = pet->type->id;
            animal->site = pet->pos_abs();
            if( realtime::can_service_robot( viewer, *pet ) ) {
                add( "disable", "", true );
                if( pet->type->id.str() == "mon_manhack" ) {
                    add( pet->has_effect( efftype_id( "docile" ) ) ? "resume" : "follow", "", true );
                }
            }
        }
        if( pet && pet->has_effect( efftype_id( "pet" ) ) ) {
            if( pet->has_flag( mon_flag_CANPLAY ) ) {
                add( "play", "", true );
            }
            if( pet->shearable() ) {
                add( "shear", "", shear() );
            }
            std::optional<item> milk;
            if( pet->has_flag( mon_flag_MILKABLE ) && !pet->type->starting_ammo.empty() ) {
                const auto it = pet->ammo.find( pet->type->starting_ammo.begin()->first );
                if( it != pet->ammo.end() && it->second > 0 ) {
                    milk.emplace( it->first, calendar::turn, it->second );
                }
            }
            if( pet->storage_item || milk ) {
                const auto inv = fp3d_inventory::capture( viewer, here );
                for( const auto &entry : inv.entries ) {
                    const auto &loc = entry.location;
                    if( entry.nearby || !usable( loc ) ) {
                        continue;
                    }
                    if( milk && loc->is_container() && !loc->is_broken() &&
                        loc->get_remaining_capacity_for_liquid( *milk, viewer ) > 0 ) {
                        add( "milk", entry.name, true, loc );
                    }
                    if( storable( loc ) ) {
                        add( "stash", entry.name, true, loc );
                    }
                }
            }
        }
        out.end_array();
    }
    out.end_object();
    return response.str();
}

std::string inventory_session::handle( avatar &viewer, map &here, const std::string &payload,
        const std::set<tripoint_abs_omt> &surveyed, std::chrono::milliseconds action_time )
{
    const scoped_crafter crafter( viewer );
    const auto now = std::chrono::steady_clock::now();
    if( payload.compare( 0, 5, "talk:" ) == 0 ) {
        if( payload.size() > 1024 || now < next_request ) {
            return {};
        }
        next_request = now + std::chrono::milliseconds( 100 );
        return talk( viewer, here, payload, action_time );
    }
    if( conversation ) {
        if( payload != "open" ) {
            return {};
        }
        end_talk();
    }
    // Closing the crafting panel (including Escape) abandons its uncommitted quote.
    if( payload.compare( 0, 13, "craft-cancel:" ) == 0 ) {
        if( craft_offer && craft_offer->actor == &viewer && craft_offer->world == &here &&
            payload == "craft-cancel:" + std::to_string( craft_offer->revision ) ) {
            craft_offer.reset();
        }
        return {};
    }
    // The ability list can close before the normal inventory throttle expires.
    // Only clear the offer which that menu actually received.
    if( payload.compare( 0, 14, "bionic-cancel:" ) == 0 ) {
        if( bionic_targets && bionic_targets->owner == viewer.getID() &&
            bionic_targets->entity == viewer.realtime_entity_id() &&
            payload == "bionic-cancel:" + std::to_string( bionic_targets->revision ) ) {
            bionic_targets.reset();
        }
        return {};
    }
    // A confirmation can follow the list immediately, before the normal
    // inventory throttle expires. Consume each offer at most once.
    if( payload.compare( 0, 5, "ammo:" ) == 0 ) {
        if( !reload_request.empty() && payload.size() <= 64 ) {
            for( size_t i = 0; i < reload_offer.types.size(); ++i ) {
                if( payload == reload_request + ":" + std::to_string( i ) ) {
                    reload_offer.start( viewer, here, i, true );
                    reload_request.clear();
                    reload_offer = {};
                    break;
                }
            }
        }
        return {};
    }
    // Read-only refreshes do not compete with regular inventory requests or
    // invalidate item locations, the selection, or an open search field.
    if( payload.compare( 0, 6, "atlas:" ) == 0 ) {
        if( !revision || now < next_atlas || payload.size() > 256 || viewer.is_dead_state() ) {
            return {};
        }
        next_atlas = now + std::chrono::milliseconds( 70 );
        try {
            const auto request = json_loader::from_string( payload.substr( 6 ) ).get_object();
            tripoint_abs_omt center;
            const int radius = request.get_int( "radius" );
            const int offset = request.get_int( "offset" );
            if( request.get_member( "revision" ).get_uint64() != revision ||
                !request.read( "center", center ) || !atlas_bounds( center, radius ) ||
                offset < 0 || offset >= atlas_count( radius ) ) {
                return {};
            }
            std::ostringstream buffer;
            buffer << "atlas:";
            JsonOut out( buffer );
            out.start_object();
            out.member( "revision", revision );
            out.member( "center", center );
            out.member( "radius", radius );
            out.member( "offset", offset );
            write_atlas( out, viewer, surveyed, center, radius, offset );
            out.end_object();
            return buffer.str();
        } catch( const std::exception & ) {
            return {};
        }
    }
    if( payload.compare( 0, 7, "health:" ) == 0 ) {
        if( !revision || now < next_health || payload.size() > 27 || viewer.is_dead_state() ) {
            return {};
        }
        next_health = now + std::chrono::milliseconds( 225 );
        character_profile profile;
        profile.capture( viewer, true );
        std::ostringstream buffer;
        JsonOut out( buffer );
        out.start_object();
        out.member( "revision", revision );
        profile.write( out );
        if( last_health != buffer.str() ) {
            last_health = buffer.str();
            ++health_revision;
        } else if( payload == "health:" + std::to_string( health_revision ) ) {
            return {};
        }
        out.member( "health_revision", health_revision );
        out.end_object();
        return "health:" + buffer.str();
    }
    if( payload.compare( 0, 6, "items:" ) == 0 ) {
        if( !revision || now < next_items || payload.size() > 26 || viewer.is_dead_state() ) {
            return {};
        }
        next_items = now + std::chrono::milliseconds( 175 );
        const auto view = fp3d_inventory::capture( viewer, here, focus, true );
        std::vector<item_location> current;
        std::ostringstream buffer;
        JsonOut out( buffer );
        out.start_object();
        out.member( "revision", revision );
        const auto start = buffer.tellp();
        grooming_offers current_styles;
        mend_offers current_fixes;
        document_offers current_documents;
        outfit_offers current_outfits;
        pour_offers current_pours;
        tank_offers current_tanks;
        std::optional<keg_offer> current_keg;
        toolmod_offers current_toolmods;
        study_offers current_lessons;
        robot_offers current_robots;
        realtime::phone_batch current_recovery;
        operation_offers current_operations;
        cell_offers current_cells;
        game_offers current_invitations;
        decltype( placement_sites ) current_sites;
        write_rows( out, buffer, viewer, here, view, current, item_parts, current_styles, current_fixes,
                    current_documents, current_outfits, current_pours, current_tanks, current_toolmods,
                    current_lessons, current_robots,
                    current_recovery, current_operations, current_cells, current_invitations, focus, current_keg, current_sites );
        const auto rows = buffer.str().substr( start );
        if( rows != last_items || current_styles != styles || current_fixes != fixes ||
            current_operations != operations || current_cells != cells || current_invitations != invitations ||
            current_documents != documents || current_outfits != outfits || current_pours != pours ||
            !( current_keg == keg ) || current_tanks != tanks || current_toolmods != toolmods ||
            current_lessons != lessons || current_robots != robots ||
            current_recovery.phones != recovery.phones || current_recovery.laptops != recovery.laptops ||
            current_recovery.program != recovery.program ||
            menu_origin != viewer.pos_abs() ) {
            menu_origin = viewer.pos_abs();
            worn_layers = viewer.top_items_loc();
            outfits = std::move( current_outfits );
            pours = std::move( current_pours );
            tanks = std::move( current_tanks );
            keg = std::move( current_keg );
            toolmods = std::move( current_toolmods );
            lessons = std::move( current_lessons );
            robots = std::move( current_robots );
            recovery = std::move( current_recovery );
            operations = std::move( current_operations );
            cells = std::move( current_cells );
            invitations = std::move( current_invitations );
            documents = std::move( current_documents );
            fixes = std::move( current_fixes );
            styles = std::move( current_styles );
            placement_sites = std::move( current_sites );
            ++item_revision;
            last_items = rows;
            items = std::move( current );
        } else if( payload == "items:" + std::to_string( item_revision ) ) {
            return {};
        }
        out.member( "item_revision", item_revision );
        out.member( "weight", units::to_gram( viewer.weight_carried() ) / 1000.0 );
        out.member( "capacity", units::to_gram( viewer.weight_capacity() ) / 1000.0 );
        out.end_object();
        return "items:" + buffer.str();
    }
    if( payload == "people" ) {
        if( !revision || now < next_people || viewer.is_dead_state() ) {
            return {};
        }
        next_people = now + std::chrono::milliseconds( 350 );
        std::ostringstream buffer;
        JsonOut out( buffer );
        out.start_object();
        out.member( "revision", revision );
        write_people( out, viewer, fp3d_journal::capture_people( viewer, here ), *this );
        out.end_object();
        if( buffer.str() == last_people ) {
            return {};
        }
        last_people = buffer.str();
        return "people:" + last_people;
    }
    if( now < next_request || payload.size() > 12288 || viewer.is_dead_state() ) {
        return {};
    }
    next_request = now + std::chrono::milliseconds( 120 );
    reload_request.clear();
    reload_offer = {};
    if( payload == "reload" ) {
        fp3d_reload_wheel::quick_reload( viewer, here, true );
        return {};
    }
    if( payload.compare( 0, 7, "reload:" ) == 0 && payload.size() <= 27 &&
        payload.size() > 7 && payload.find_first_not_of( "0123456789", 7 ) == std::string::npos ) {
        reload_offer = fp3d_reload_wheel::collect( viewer, here );
        reload_request = "ammo:" + payload.substr( 7 );
        std::ostringstream result;
        result << reload_request << ":";
        JsonOut out( result );
        out.start_array();
        for( size_t i = 0; i < reload_offer.labels.size(); ++i ) {
            out.start_array();
            out.write( reload_offer.labels[i] );
            out.write( reload_offer.types[i].str() );
            out.end_array();
        }
        out.end_array();
        return result.str();
    }
    const bool idle_before = !viewer.activity;
    std::string feedback;
    std::string description;
    std::optional<fp3d_inventory::pickup_source_key> placement_focus;
    std::shared_ptr<implant_target_offer> new_implant_targets;
    int selected_person = -1;
    const bool quick_pickup = payload.compare( 0, 13, "quick_pickup:" ) == 0;
    const bool nearby_pickup = payload.compare( 0, 14, "nearby_pickup:" ) == 0;
    std::string pickup_reply;
    if( quick_pickup || nearby_pickup ) {
        const size_t start = quick_pickup ? 13 : 14;
        if( payload.size() <= start || payload.size() - start > 20 ||
            payload.find_first_not_of( "0123456789", start ) != std::string::npos ) {
            return {};
        }
        pickup_reply = "nearby:" + payload.substr( start ) + ":";
    }
    if( quick_pickup ) {
        if( viewer.activity || viewer.in_sleep_state() ) {
            return pickup_reply + _( "You can't pick up anything right now." );
        }
        const auto nearby = fp3d_inventory::capture( viewer, here, std::nullopt, true );
        item_location single;
        bool multiple = false;
        for( const auto &group : nearby.groups ) {
            // Contents in a carried or nearby bag are not additional top-level items.
            if( !group.nearby || !group.tile || group.container ) {
                continue;
            }
            for( const size_t index : group.entries ) {
                const auto &loc = nearby.entries[index].location;
                if( !fp3d_inventory::accessible( loc, viewer, here ) ||
                    !reachable_aboard( viewer, here, loc ) ) {
                    continue;
                }
                if( single ) {
                    multiple = true;
                    break;
                }
                single = loc;
            }
            if( multiple ) {
                break;
            }
        }
        if( !single ) {
            return pickup_reply + _( "There is nothing to pick up." );
        }
        if( !multiple ) {
            return transfer( viewer, here, single, true, 0 ) ? pickup_reply :
                   pickup_reply + _( "The item could not be picked up." );
        }
    }
    if( payload == "open" || !pickup_reply.empty() ) {
        focus.reset();
    } else {
        try {
            const auto obj = json_loader::from_string( payload ).get_object();
            // A stale offer or item revision rejects the request before
            // reading the remaining verb-specific fields.
            obj.allow_omitted_members();
            const auto verb = obj.get_string( "verb" );
            if( verb == "animal_jobs" || verb == "animal_job" ) {
                return animal_work( viewer, here, obj, verb == "animal_job" );
            }
            if( verb == "processor_jobs" || verb == "processor_job" ) {
                return processor_work( viewer, here, obj, verb == "processor_job" );
            }
            if( verb == "fuel_jobs" || verb == "fuel_job" ) {
                return station_work( viewer, here, obj, verb == "fuel_job" );
            }
            if( verb == "camp_jobs" || verb == "camp_job" ) {
                return camp_work( viewer, here, obj, verb == "camp_job" );
            }
            if( verb == "vehicle_jobs" || verb == "vehicle_job" ) {
                return vehicle_work( viewer, here, obj, verb == "vehicle_job" );
            }
            if( verb == "build_preview" || verb == "build_at" ) {
                if( revision && obj.get_member( "revision" ).get_uint64() == revision &&
                    !viewer.in_sleep_state() && get_creature_tracker().continuous_projection() ) {
                    if( verb == "build_preview" ) {
                        return preview_build( viewer, here, obj.get_int( "project" ) );
                    }
                    if( commit_build( viewer, here, obj ) ) {
                        feedback = fp3d_ui::text( "Construction started.", "建造已开始。" );
                    }
                }
                if( feedback.empty() ) {
                    feedback = fp3d_ui::text( "Construction did not start. Refresh the site and requirements.",
                                              "建造未开始，请刷新位置和需求。" );
                }
            } else if( verb == "recipe" || verb == "craft" || verb == "craft_choice" ) {
                const int batch = verb == "craft_choice" ? 1 : obj.get_int( "batch" );
                if( obj.get_member( "revision" ).get_uint64() != revision || !revision ||
                    batch < 1 || batch > 50 || viewer.in_sleep_state() ) {
                    feedback = fp3d_ui::text( "Refresh Crafting.", "请刷新制作页。" );
                } else if( verb == "recipe" ) {
                    craft_offer.reset();
                    return recipe_preview( viewer, recipe_id( obj.get_string( "id" ) ), batch, revision );
                } else if( get_creature_tracker().continuous_projection() ) {
                    const auto response = step_craft( viewer, here, obj, verb == "craft_choice", feedback );
                    if( !response.empty() ) {
                        return response;
                    }
                } else {
                    feedback = fp3d_ui::text( "Realtime crafting unavailable.", "实时制作不可用。" );
                }
            } else if( verb == "bionic_targets" || verb == "bionic_target" ) {
                const auto key = obj.get_member( "uid" ).get_uint64();
                const int option = obj.get_int( "value" );
                bool ok = false;
                if( revision && obj.get_member( "revision" ).get_uint64() == revision &&
                    key <= std::numeric_limits<unsigned>::max() ) {
                    const auto bio = viewer.find_bionic_by_uid( static_cast<unsigned>( key ) );
                    if( bio && ( *bio )->id.str() == obj.get_string( "id" ) ) {
                        if( verb == "bionic_targets" ) {
                            new_implant_targets = offer_implant_sites( viewer, here, **bio, revision + 1 );
                            ok = static_cast<bool>( new_implant_targets );
                        } else if( bionic_targets && bionic_targets->revision == revision &&
                                   bionic_targets->uid == key ) {
                            auto used = std::move( bionic_targets );
                            ok = option == -1 || commit_implant_site( viewer, here, **bio, *used, option );
                        }
                    }
                }
                if( !ok ) {
                    feedback = fp3d_ui::text( "Target unavailable. Choose again.", "目标已不可用，请重新选择。" );
                }
            } else if( verb == "mutation" || verb == "power" || verb == "fuel" || verb == "bionic_weapon" ) {
                const auto id_text = obj.get_string( "id" );
                const auto key = verb == "mutation" ? 0 : obj.get_member( "uid" ).get_uint64();
                const int value = obj.get_int( "value" );
                bool ok = false;
                bool close = false;
                if( revision && obj.get_member( "revision" ).get_uint64() == revision && !viewer.activity &&
                    !viewer.in_sleep_state() ) {
                    if( verb == "mutation" ) {
                        const trait_id id( id_text );
                        ok = direct_mutation( viewer, id ) && value == !viewer.has_active_mutation( id ) &&
                             fp3d_abilities::execute( viewer, id, close );
                    } else {
                        if( key <= std::numeric_limits<unsigned>::max() ) {
                            const unsigned uid = static_cast<unsigned>( key );
                            const auto installed = viewer.find_bionic_by_uid( uid );
                            const bool fuel = verb == "fuel";
                            using namespace fp3d_abilities;
                            if( installed && ( *installed )->id.str() == id_text && verb == "bionic_weapon" ) {
                                bionic &bio = **installed;
                                if( !bio.powered && bio.can_install_weapon() ) {
                                    if( value == -1 && bio.has_weapon() ) {
                                        ok = execute( viewer, bionic_request{ uid, bionic_control::weapon }, close );
                                    } else {
                                        const auto offer = bionic_weapons.find( uid );
                                        if( value >= 0 && offer != bionic_weapons.end() &&
                                            static_cast<size_t>( value ) < offer->second.size() ) {
                                            item_location loc = offer->second[value];
                                            if( can_slot_weapon( viewer, bio, loc ) && bio.install_weapon( *loc ) ) {
                                                loc.remove_item();
                                                viewer.invalidate_crafting_inventory();
                                                ok = true;
                                            }
                                        }
                                    }
                                }
                            } else if( installed && ( *installed )->id.str() == id_text &&
                                ( fuel ? value != 0 : direct_power( **installed ) &&
                                  !bionic_needs_free_hand( viewer, **installed ) && value == !( *installed )->powered ) ) {
                                ok = execute( viewer, bionic_request{ uid, fuel ? bionic_control::fuel :
                                              bionic_control::power, value }, close );
                            }
                        }
                    }
                }
                if( !ok ) {
                    feedback = fp3d_ui::text( "Ability unavailable.", "当前无法使用该能力。" );
                }
            } else if( verb == "style" || verb == "hands" ) {
                const fp3d_abilities::ability_request request = verb == "style" ?
                        fp3d_abilities::ability_request( matype_id( obj.get_string( "style" ) ) ) :
                        fp3d_abilities::ability_request( obj.get_bool( "hands" ) );
                bool close = false;
                if( obj.get_member( "revision" ).get_uint64() != revision || viewer.activity ||
                    viewer.in_sleep_state() || !fp3d_abilities::execute( viewer, request, close ) ) {
                    feedback = fp3d_ui::text( "Ability unavailable.", "当前无法使用该能力。" );
                }
            } else if( verb == "note" ) {
                const tripoint_abs_omt tile( obj.get_int( "x" ), obj.get_int( "y" ), obj.get_int( "z" ) );
                const auto text = obj.get_string( "text" );
                if( obj.get_member( "revision" ).get_uint64() != revision ||
                    !surveyed.count( tile ) || text.size() > 512 || text.find( '\0' ) != std::string::npos ) {
                    feedback = fp3d_ui::text( "Marker not saved.", "标记未保存。" );
                } else if( text.empty() ) {
                    viewer.remove_value( marker_key( tile ) );
                    markers.erase( tile );
                } else {
                    viewer.set_value( marker_key( tile ), text );
                    markers[tile] = fp3d_map::marker_color( text );
                }
            } else if( obj.get_string( "verb" ) == "browse" ) {
                const tripoint_abs_ms tile( obj.get_int( "x" ), obj.get_int( "y" ), obj.get_int( "z" ) );
                const auto pos = viewer.pos_abs();
                if( tile.z() != pos.z() || std::abs( static_cast<long long>( tile.x() ) - pos.x() ) > 1 ||
                    std::abs( static_cast<long long>( tile.y() ) - pos.y() ) > 1 ) {
                    return {};
                }
                focus = tile;
            } else if( verb == "companion" ) {
                const auto entity = obj.get_member( "entity" ).get_uint64();
                const auto visible = g->get_npcs_if( [&]( const npc &person ) {
                    return entity && person.realtime_entity_id() == entity && !person.is_hallucination() &&
                           !person.is_dead_state() && guest_sees_tile( viewer, person.pos_abs() ) &&
                           viewer.sees( here, person );
                } );
                if( visible.size() != 1 ) {
                    return {};
                }
                selected_person = visible.front()->getID().get_value();
                focus.reset();
            } else if( verb == "lesson" ) {
                if( !start_lesson( viewer, here, obj, *this ) ) {
                    feedback = fp3d_ui::text( "Lesson no longer available.", "当前无法开始这节课。" );
                }
            } else if( verb == "order" ) {
                const int id = obj.get_int( "person" ); // zero selects the displayed squad
                const auto order = obj.get_bool( "guard" ) ? npc_orders::kind::guard :
                                   npc_orders::kind::follow;
                std::vector<npc *> targets;
                const auto expected = obj.get_member( "order_revision" ).get_uint64();
                if( obj.get_member( "revision" ).get_uint64() == revision && expected == order_revision &&
                    !viewer.activity && !viewer.in_sleep_state() && !viewer.is_blind() &&
                    action_time >= order_ready ) {
                    for( const auto &entry : offered_orders ) {
                        if( ( id != 0 && id != entry.first ) || order != entry.second ) {
                            continue;
                        }
                        npc *person = g->find_npc( character_id( entry.first ) );
                        if( person && person->is_player_ally() && !person->is_hallucination() &&
                            !person->assigned_camp && !person->has_companion_mission() &&
                            guest_sees_tile( viewer, person->pos_abs() ) && viewer.sees( here, *person ) ) {
                            targets.push_back( person );
                        }
                    }
                }
                const int before = viewer.get_moves();
                const int speed = std::max( 1, viewer.get_speed() );
                const bool issued = id == 0 ? npc_orders::issue_squad( viewer, targets, order ) > 0 :
                                    !targets.empty() && npc_orders::issue( viewer, *targets.front(), order );
                if( issued ) {
                    const auto spent = static_cast<std::int64_t>( before ) - viewer.get_moves();
                    // A shouted squad order consumes one native turn even when
                    // unrelated short activities are configured to finish instantly.
                    order_ready = action_time + std::chrono::milliseconds( ( spent * 1000 + speed - 1 ) / speed );
                } else if( action_time < order_ready ) {
                    feedback = fp3d_ui::text( "Still giving the last order.", "上一条指令还没喊完。" );
                } else {
                    feedback = fp3d_ui::text( "Order unavailable. Check the updated companion list.",
                                              "指令已不可用，请查看更新后的队友列表。" );
                }
            } else if( obj.get_string( "verb" ) == "track" ) {
                const int id = obj.get_int( "mission" );
                const auto &active = viewer.get_active_missions();
                if( obj.get_member( "revision" ).get_uint64() != revision ||
                    std::none_of( active.begin(), active.end(), [id]( const mission *m ) {
                        return m && m->get_id() == id;
                    } ) || !fp3d_journal::track( viewer, id ) ) {
                    feedback = fp3d_ui::text( "Mission no longer available.", "任务已不可用。" );
                }
            } else if( !apply( viewer, here, obj, *this, feedback, description, placement_focus ) &&
                       feedback.empty() ) {
                feedback = fp3d_ui::text( "Item unavailable.", "物品当前不可用。" );
            }
        } catch( const std::exception & ) {
            return {};
        }
    }
    // A nested item removal can invalidate the local avatar's cache only.
    viewer.invalidate_weight_carried_cache();
    const auto view = fp3d_inventory::capture( viewer, here, focus, true );
    items.clear();
    std::ostringstream buffer;
    JsonOut out( buffer );
    out.start_object();
    craft_offer.reset();
    out.member( "revision", ++revision );
    character_profile profile;
    profile.capture( viewer );
    profile.write( out );
    out.member( "portrait", tilecontext ? tilecontext->peer_layers( viewer ) :
                std::vector<std::string>{ viewer.male ? "player_male" : "player_female" } );
    out.member( "functioning" );
    out.start_array();
    for( const auto &id : viewer.get_functioning_mutations( false, true ) ) {
        if( profile.mutations.count( id ) ) {
            out.start_array();
            out.write( id.str() );
            const bool direct = direct_mutation( viewer, id );
            out.write( direct && fp3d_abilities::mutation_ready( viewer, id ) );
            out.write( direct );
            out.end_array();
        }
    }
    out.end_array();
    out.member( "power", units::display( viewer.get_power_level() ) );
    out.member( "max_power", units::display( viewer.get_max_power_level() ) );
    bionic_weapons.clear();
    bionic_targets = std::move( new_implant_targets );
    if( bionic_targets ) {
        out.member( "bionic_sites" );
        out.start_object();
        out.member( "uid", bionic_targets->uid );
        out.member( "rows" );
        out.start_array();
        for( const auto &entry : bionic_targets->sites ) {
            out.write( entry.label );
        }
        out.end_array();
        out.end_object();
    }
    out.member( "implants" );
    out.start_array();
    for( int i = 0; i < viewer.num_bionics(); ++i ) {
        const auto row = inventory_snapshot::implant::capture( viewer, i );
        out.start_array();
        out.write( row.id.str() );
        out.write( row.uid );
        out.write( row.powered );
        out.write( row.enough );
        out.write( row.fuel );
        out.write( row.direct );
        out.write( row.socket );
        out.write( row.has_weapon );
        out.write( row.needs_free_hand );
        out.start_array();
        if( row.socket && !row.powered && !row.has_weapon ) {
            const bionic &bio = viewer.bionic_at_index( i );
            auto &offers = bionic_weapons[row.uid];
            for( const auto &loc : viewer.all_items_loc() ) {
                if( can_slot_weapon( viewer, bio, loc ) && offers.size() < 128 ) {
                    const std::string label = loc->tname();
                    if( label.size() <= 512 ) {
                        offers.push_back( loc );
                        out.write( label );
                    }
                }
            }
        }
        out.end_array();
        out.write( realtime::targeted_implant( viewer.bionic_at_index( i ) ) );
        out.end_array();
    }
    out.end_array();
    out.member( "style", viewer.martial_arts_data->selected_style().str() );
    out.member( "hands", viewer.martial_arts_data->keep_hands_free );
    out.member( "styles", fp3d_abilities::available_styles( viewer ) );
    const auto player = viewer.pos_abs_omt();
    out.member( "player", player );
    const auto destination = viewer.get_active_mission_target();
    if( !destination.is_invalid() ) {
        out.member( "objective", destination );
    }
    // Keep a small initial window; panning requests only the visible region.
    write_atlas( out, viewer, surveyed, player, 4, 0 );
    const auto journal = fp3d_journal::capture( viewer, here );
    write_people( out, viewer, journal.people, *this );
    last_people.clear();
    if( selected_person > 0 ) {
        out.member( "selected_person", selected_person );
    }
    out.member( "missions" );
    out.start_array();
    for( const auto &entry : journal.missions ) {
        out.start_array();
        out.write( entry.id );
        out.write( entry.state );
        out.write( entry.tracked );
        out.write( entry.name );
        out.write( entry.description );
        out.write( entry.destination );
        out.write( entry.deadline );
        out.end_array();
    }
    out.end_array();
    out.member( "slots", fp3d_inventory::slot_names( viewer ) );
    out.member( "weight", units::to_gram( viewer.weight_carried() ) / 1000.0 );
    out.member( "capacity", units::to_gram( viewer.weight_capacity() ) / 1000.0 );
    out.member( "stamina", fp3d_hud::stamina_text( viewer ) );
    out.member( "feedback", feedback );
    if( idle_before && viewer.activity &&
        ( peer_activity_visible( viewer.activity.id().str() ) || valid_peer_link( viewer ) ) ) {
        out.member( "activity_started", true );
    }
    out.member( "description", description );
    if( placement_focus && fp3d_inventory::pickup_source_group( view, *placement_focus ) ) {
        out.member( "placement_focus", *placement_focus );
    }
    out.member( "focused", focus.has_value() );
    health_revision = 0;
    last_health.clear();
    item_revision = 0;
    item_parts = profile.parts;
    const auto start = buffer.tellp();
    menu_origin = viewer.pos_abs();
    worn_layers = viewer.top_items_loc();
    placement_sites.clear();
    write_rows( out, buffer, viewer, here, view, items, item_parts, styles, fixes, documents,
                outfits, pours, tanks, toolmods, lessons, robots, recovery, operations, cells, invitations, focus, keg, placement_sites );
    last_items = buffer.str().substr( start );
    out.end_object();
    return pickup_reply + buffer.str();
}

bool inventory_snapshot::read_rows( const JsonObject &obj, const character_profile &body )
{
    placements.clear();
    if( obj.has_array( "placements" ) ) {
        for( const JsonArray row : obj.get_array( "placements" ) ) {
            tripoint_abs_ms position;
            if( placements.size() >= 18 || row.size() != 4 || !row.read( 0, position ) ||
                row.get_string( 1 ).size() > 4096 || row.get_int( 2 ) < 0 ) {
                return false;
            }
            placements.push_back( { position, row.get_string( 1 ), row.get_int( 2 ), row[3].get_bool() } );
        }
    }
    std::set<std::uint64_t> seen;
    for( const JsonArray row : obj.get_array( "items" ) ) {
        if( ( row.size() != 15 && ( row.size() < 24 || row.size() > 28 ) ) || details.size() >= 2048 || row.get_string( 0 ).size() > 4096 ||
            row.get_string( 1 ).size() > 4096 || row.get_string( 7 ).size() > 256 ||
            row.get_string( 8 ).size() > 256 || !std::isfinite( row.get_float( 5 ) ) ||
            !std::isfinite( row.get_float( 6 ) ) ) {
            return false;
        }
        const bool near = row[2].get_bool();
        const auto name = row.get_string( 1 );
        view.entries.push_back( { {}, row.get_string( 0 ), name, near, row[3].get_bool(),
                                  row.get_int( 4 ), static_cast<float>( row.get_float( 5 ) ),
                                  static_cast<float>( row.get_float( 6 ) ) } );
        details.push_back( { row.get_string( 7 ), row.get_string( 8 ), row.get_int( 9 ),
                             row[10].get_bool(), row[11].get_bool(), row.get_int( 12 ), row[14].get_bool(), {}, {} } );
        if( row.size() >= 24 ) {
            auto &data = details.back();
            data.id = row[15].get_uint64();
            data.durability_damage = row.get_int( 16 );
            data.charges = row.get_int( 17 );
            data.ammo = row.get_int( 18 );
            data.progress = row.get_int( 19 );
            data.kelvin = row.get_float( 20 );
            data.rot = row.get_float( 21 );
            data.owner = row.get_string( 22 );
            data.active = row[23].get_bool();
            data.actions = row.size() >= 25 ? row.get_int( 24 ) : 0;
            if( row.size() >= 26 ) {
                for( const std::string code : row[25].get_array() ) {
                    const bodypart_str_id part( code );
                    if( !part.is_valid() || !body.body.count( part.id() ) ||
                        data.treatment.size() >= body.parts.size() ||
                        std::find( data.treatment.begin(), data.treatment.end(), part.id() ) != data.treatment.end() ) {
                        return false;
                    }
                    data.treatment.push_back( part.id() );
                }
            }
            if( row.size() == 28 ) {
                data.butcher_warnings = row.get_int( 27 );
                if( data.worn || !near || row.get_int( 26 ) || !( data.actions & detail::butcher_mask ) ||
                    data.butcher_warnings <= 0 || data.butcher_warnings > 65535 ) {
                    return false;
                }
            } else if( row.size() == 27 ) {
                data.layer_options = row.get_int( 26 );
                if( !data.worn || data.layer_options < 0 || data.layer_options > 31 ) {
                    return false;
                }
            }
            if( data.actions < 0 ) {
                return false;
            }
            if( !std::isfinite( data.kelvin ) || !std::isfinite( data.rot ) ||
                data.owner.size() > 256 || ( data.id && !seen.insert( data.id ).second ) ) {
                return false;
            }
        }
        for( const JsonArray coverage : row[13].get_array() ) {
            const bodypart_str_id id( coverage.get_string( 0 ) );
            if( !id.is_valid() || !body.body.count( id.id() ) ) {
                return false;
            }
            details.back().coverage[id.str()] = coverage.get_int( 1 );
        }
    }
    const auto read_options = [&]( const std::string &name, auto field, size_t limit, size_t count ) {
        if( !obj.has_member( name ) ) {
            return true;
        }
        const auto list = obj.get_array( name );
        if( list.size() > limit ) {
            return false;
        }
        for( const JsonArray row : list ) {
            if( row.size() != 2 ) {
                return false;
            }
            const int idx = row.get_int( 0 );
            const auto labels = row[1].get_array();
            if( idx < 0 || static_cast<size_t>( idx ) >= details.size() || view.entries[idx].nearby ||
                !( details[idx].*field ).empty() || labels.size() == 0 || labels.size() > count ) {
                return false;
            }
            for( const std::string label : labels ) {
                if( label.empty() || label.size() > 1024 ) {
                    return false;
                }
                ( details[idx].*field ).push_back( label );
            }
        }
        return true;
    };
    if( !read_options( "mending", &detail::fixes, 64, 32 ) ||
        !read_options( "documents", &detail::documents, 16, 64 ) ||
        !read_options( "erase_files", &detail::erase_files, 16, 64 ) ||
        !read_options( "ebooks", &detail::ebooks, 16, 64 ) ||
        !read_options( "tents", &detail::tent_directions, 64, 8 ) ) {
        return false;
    }
    if( obj.has_member( "grooming" ) ) {
        const auto list = obj.get_array( "grooming" );
        if( list.size() > 16 ) {
            return false;
        }
        for( const JsonArray row : list ) {
            if( row.size() != 3 ) {
                return false;
            }
            const int idx = row.get_int( 0 );
            const auto labels = row[2].get_array();
            if( idx < 0 || static_cast<size_t>( idx ) >= details.size() || view.entries[idx].nearby ||
                !details[idx].styles.empty() || labels.size() == 0 || labels.size() > 128 ) {
                return false;
            }
            details[idx].beard = row[1].get_bool();
            for( const std::string label : labels ) {
                if( label.empty() || label.size() > 1024 ) {
                    return false;
                }
                details[idx].styles.push_back( label );
            }
        }
    }
    if( obj.has_member( "thaw" ) ) {
        const auto frozen = obj.get_array( "thaw" );
        if( frozen.size() > details.size() ) {
            return false;
        }
        for( size_t i = 0; i < frozen.size(); ++i ) {
            const int row = frozen.get_int( i );
            if( row < 0 || static_cast<size_t>( row ) >= details.size() || details[row].needs_thaw ||
                ( details[row].actions & ( detail::food | detail::drink | detail::dose ) ) ) {
                return false;
            }
            details[row].needs_thaw = true;
        }
    }
    for( const bool connect : { true, false } ) {
        const char *key = connect ? "connect" : "disconnect";
        if( !obj.has_member( key ) ) {
            continue;
        }
        const auto rows = obj.get_array( key );
        if( rows.size() > details.size() ) {
            return false;
        }
        for( const int index : rows ) {
            if( index < 0 || static_cast<size_t>( index ) >= details.size() ||
                ( connect ? details[index].connect : details[index].disconnect ) || view.entries[index].nearby ) {
                return false;
            }
            ( connect ? details[index].connect : details[index].disconnect ) = true;
        }
    }
    pickup_flags = obj.get_int( "pickup_flags", 0 );
    pickup_patterns.clear();
    if( obj.has_member( "pickup_patterns" ) ) {
        for( const std::string rule : obj.get_array( "pickup_patterns" ) ) {
            if( pickup_patterns.size() >= 32 || rule.size() < 2 || rule.size() > 121 ||
                ( rule.front() != '+' && rule.front() != '-' ) ) {
                return false;
            }
            pickup_patterns.push_back( rule );
        }
    }
    if( pickup_flags < 0 || pickup_flags > 15 ) {
        return false;
    }
    if( obj.has_member( "pickup_rules" ) ) {
        for( const int index : obj.get_array( "pickup_rules" ) ) {
            if( index < 0 || static_cast<size_t>( index ) >= details.size() || details[index].automatic ) {
                return false;
            }
            details[index].automatic = true;
        }
    }
    robots.clear();
    robot_groups = {};
    if( obj.has_member( "controllers" ) || obj.has_member( "robots" ) ) {
        robot_groups = { obj.get_int( "passive_group", 0 ), obj.get_int( "active_group", 0 ) };
        if( robot_groups[0] < 0 || robot_groups[1] < 0 ) {
            return false;
        }
        const auto rows = obj.get_array( "controllers" );
        const auto names = obj.get_array( "robots" );
        if( rows.empty() || rows.size() > details.size() || names.size() > 64 ) {
            return false;
        }
        for( const int index : rows ) {
            if( index < 0 || static_cast<size_t>( index ) >= details.size() || details[index].controller ||
                view.entries[index].nearby ) {
                return false;
            }
            details[index].controller = true;
        }
        for( const std::string label : names ) {
            if( label.empty() || label.size() > 512 ) {
                return false;
            }
            robots.push_back( label );
        }
    }
    if( obj.has_member( "infusions" ) ) {
        const auto rows = obj.get_array( "infusions" );
        if( rows.empty() || rows.size() > details.size() ) {
            return false;
        }
        for( const int index : rows ) {
            if( index < 0 || static_cast<size_t>( index ) >= details.size() || details[index].infusion ||
                view.entries[index].nearby ) {
                return false;
            }
            details[index].infusion = true;
        }
    }
    if( obj.has_member( "phones" ) ) {
        const auto rows = obj.get_array( "phones" );
        if( rows.empty() || rows.size() > details.size() ) {
            return false;
        }
        for( const int index : rows ) {
            if( index < 0 || static_cast<size_t>( index ) >= details.size() || details[index].phone_count ||
                view.entries[index].nearby ) {
                return false;
            }
            details[index].phone_count = static_cast<int>( rows.size() );
            details[index].advanced_recovery = obj.get_bool( "advanced_recovery" );
        }
    }
    if( obj.has_member( "play_with" ) ) {
        const auto rows = obj.get_array( "play_with" );
        if( rows.size() > details.size() ) {
            return false;
        }
        for( const JsonArray row : rows ) {
            const int index = row.get_int( 0 );
            const std::string names = row.get_string( 1 );
            if( row.size() != 2 || index < 0 || static_cast<size_t>( index ) >= details.size() ||
                names.empty() || names.size() > 2048 || !details[index].play_with.empty() ||
                !( details[index].actions & detail::play ) || view.entries[index].nearby ) {
                return false;
            }
            details[index].play_with = names;
        }
    }
    if( obj.has_member( "portable" ) ) {
        const auto rows = obj.get_array( "portable" );
        if( rows.size() > details.size() ) {
            return false;
        }
        for( const int index : rows ) {
            if( index < 0 || static_cast<size_t>( index ) >= details.size() || details[index].portable ||
                !( details[index].actions & detail::play ) || view.entries[index].nearby ) {
                return false;
            }
            details[index].portable = true;
        }
    }
    if( obj.has_member( "haulable" ) ) {
        const auto rows = obj.get_array( "haulable" );
        if( rows.size() > details.size() ) {
            return false;
        }
        for( const int index : rows ) {
            if( index < 0 || static_cast<size_t>( index ) >= details.size() || details[index].haulable ||
                !view.entries[index].nearby ) {
                return false;
            }
            details[index].haulable = true;
        }
    }
    if( obj.has_member( "busy_corpses" ) ) {
        const auto rows = obj.get_array( "busy_corpses" );
        if( rows.size() > details.size() ) {
            return false;
        }
        for( const int index : rows ) {
            if( index < 0 || static_cast<size_t>( index ) >= details.size() ||
                !view.entries[index].nearby || view.entries[index].corpse_busy ||
                details[index].sprite != "corpse" || details[index].haulable ||
                ( details[index].actions & ( detail::butcher_mask | detail::pulp ) ) ) {
                return false;
            }
            view.entries[index].corpse_busy = true;
        }
    }
    keg_empty = obj.get_bool( "keg_empty", false );
    if( obj.has_member( "keg" ) ) {
        if( keg_empty ) {
            return false;
        }
        const auto row = obj.get_array( "keg" );
        if( row.size() != 3 || row.get_string( 0 ).size() > 256 || row.get_int( 1 ) <= 0 ) {
            return false;
        }
        const itype_id type( row.get_string( 0 ) );
        if( !type.is_valid() || type.is_null() ) {
            return false;
        }
        keg_contents = string_format( "%s × %d", item::nname( type ), row.get_int( 1 ) );
        keg_drinkable = row[2].get_bool();
    }
    if( obj.has_member( "supply" ) ) {
        const auto rows = obj.get_array( "supply" );
        if( rows.size() > details.size() ) {
            return false;
        }
        for( const JsonArray row : rows ) {
            if( row.size() != 5 ) {
                return false;
            }
            const int index = row.get_int( 0 );
            const int amount = row.get_int( 1 );
            const auto id = row.get_string( 2 );
            if( index < 0 || static_cast<size_t>( index ) >= details.size() ||
                !details[index].id || view.entries[index].nearby || !details[index].supplies.empty() ||
                amount <= 0 || id.size() > 256 || !itype_id( id ).is_valid() ||
                row.get_string( 3 ).size() > 256 || row.get_string( 4 ).size() > 256 ) {
                return false;
            }
            auto &entry = details[index];
            entry.source_liquid = id;
            entry.source_terrain = row.get_string( 3 );
            entry.source_furniture = row.get_string( 4 );
            entry.supplies.push_back( { item::nname( itype_id( id ) ), { amount, amount } } );
        }
    }
    if( obj.has_member( "tank_supply" ) ) {
        const auto rows = obj.get_array( "tank_supply" );
        if( rows.size() > max_tank_offers ) {
            return false;
        }
        for( const JsonArray row : rows ) {
            if( row.size() != 7 ) {
                return false;
            }
            const int index = row.get_int( 0 );
            const int amount = row.get_int( 1 );
            const auto id = row.get_string( 2 );
            const int number = row.get_int( 4 );
            if( index < 0 || static_cast<size_t>( index ) >= details.size() ||
                !details[index].id || view.entries[index].nearby || !details[index].source_liquid.empty() ||
                amount <= 0 || amount > item::INFINITE_CHARGES || id.size() > 256 || !itype_id( id ).is_valid() ||
                number <= 0 || number > static_cast<int>( max_tank_offers ) ) {
                return false;
            }
            auto &entry = details[index];
            entry.tank_supply = true;
            const auto label = string_format( row[3].get_bool() ?
                                              fp3d_ui::text( "%s / Faucet #%d (%d,%d)", "%s / 水龙头 #%d (%d,%d)" ) :
                                              fp3d_ui::text( "%s / Hose #%d (%d,%d)", "%s / 软管 #%d (%d,%d)" ),
                                              item::nname( itype_id( id ) ), number, row.get_int( 5 ), row.get_int( 6 ) );
            entry.supplies.push_back( { label, { amount, amount } } );
        }
    }
    if( obj.has_member( "disassembly_steps" ) ) {
        const auto steps = obj.get_array( "disassembly_steps" );
        if( steps.size() > details.size() ) {
            return false;
        }
        for( const JsonArray row : steps ) {
            if( row.size() != 2 ) {
                return false;
            }
            const int index = row.get_int( 0 );
            const int step = row.get_int( 1 );
            if( index < 0 || static_cast<size_t>( index ) >= details.size() || step <= 1 ||
                !( details[index].actions & detail::disassemble ) || details[index].disassembly_step != 1 ||
                details[index].count < step || details[index].count % step != 0 ) {
                return false;
            }
            details[index].disassembly_step = step;
        }
    }
    if( obj.has_member( "lights" ) ) {
        const auto lights = obj.get_array( "lights" );
        if( lights.size() > details.size() ) {
            return false;
        }
        for( const int index : lights ) {
            if( index < 0 || static_cast<size_t>( index ) >= details.size() ||
                view.entries[index].nearby || !details[index].id || details[index].switch_light ) {
                return false;
            }
            details[index].switch_light = true;
        }
    }
    if( obj.has_member( "cells" ) ) {
        const auto rows = obj.get_array( "cells" );
        if( rows.size() > 2048 ) {
            return false;
        }
        for( const JsonArray row : rows ) {
            if( row.size() != 2 ) {
                return false;
            }
            const int src = row.get_int( 0 );
            const int dst = row.get_int( 1 );
            if( src < 0 || dst < 0 || src == dst || static_cast<size_t>( src ) >= details.size() ||
                static_cast<size_t>( dst ) >= details.size() || view.entries[src].nearby ||
                view.entries[dst].nearby || !details[src].id || !details[dst].id ) {
                return false;
            }
            auto &targets = details[src].cell_targets;
            if( !targets.empty() && targets.back() >= dst ) {
                return false;
            }
            targets.push_back( dst );
        }
    }
    if( obj.has_member( "operations" ) ) {
        const auto rows = obj.get_array( "operations" );
        if( rows.size() > 64 ) {
            return false;
        }
        for( const JsonArray row : rows ) {
            if( row.size() != 5 ) {
                return false;
            }
            const int index = row.get_int( 0 );
            if( index < 0 || static_cast<size_t>( index ) >= details.size() || !details[index].id ||
                details[index].implant_risk >= 0 ) {
                return false;
            }
            auto &entry = details[index];
            entry.implant_risk = row.get_int( 1 );
            entry.implant_cost = row.get_int( 2 );
            entry.implant_program = row[3].get_bool();
            if( entry.implant_risk < 0 || entry.implant_risk > 100 || entry.implant_cost < 0 ) {
                return false;
            }
            for( const std::string trait : row[4].get_array() ) {
                if( trait.empty() || trait.size() > 512 || entry.implant_losses.size() >= 256 ) {
                    return false;
                }
                entry.implant_losses.push_back( trait );
            }
        }
    }
    if( obj.has_member( "spells" ) ) {
        const auto rows = obj.get_array( "spells" );
        if( rows.size() > 64 ) {
            return false;
        }
        for( const JsonArray row : rows ) {
            if( row.size() != 4 ) {
                return false;
            }
            const int index = row.get_int( 0 );
            const auto title = row.get_string( 1 );
            const auto prompt = row.get_string( 2 );
            const bool known = row[3].get_bool();
            if( index < 0 || static_cast<size_t>( index ) >= details.size() || title.empty() ||
                title.size() > 1024 || prompt.size() > 4096 || ( known && !prompt.empty() ) ) {
                return false;
            }
            details[index].spells.push_back( { title, prompt, known } );
        }
    }
    if( obj.has_member( "toolmods" ) ) {
        const auto rows = obj.get_array( "toolmods" );
        if( rows.size() > 2048 ) {
            return false;
        }
        for( const JsonArray row : rows ) {
            if( row.size() != 3 ) {
                return false;
            }
            const int src = row.get_int( 0 );
            const int dst = row.get_int( 1 );
            const bool permanent = row[2].get_bool();
            if( src < 0 || dst < 0 || src == dst || static_cast<size_t>( src ) >= details.size() ||
                static_cast<size_t>( dst ) >= details.size() ) {
                return false;
            }
            auto &options = details[src].compatible_tools;
            if( !options.empty() && ( options.back().first >= dst || options.back().second != permanent ) ) {
                return false;
            }
            options.emplace_back( dst, permanent );
        }
    }
    size_t pour_budget = 2048;
    for( const bool ground : { false, true } ) {
        const char *key = ground ? "ground_pours" : "pours";
        if( !obj.has_member( key ) ) {
            continue;
        }
        const auto rows = obj.get_array( key );
        if( rows.size() > pour_budget ) {
            return false;
        }
        pour_budget -= rows.size();
        for( const JsonArray row : rows ) {
            if( row.size() != 4 ) {
                return false;
            }
            const int src = row.get_int( 0 );
            const auto label = row.get_string( 1 );
            const int available = row.get_int( 2 );
            const int limit = row.get_int( 3 );
            if( src < 0 || static_cast<size_t>( src ) >= details.size() || limit <= 0 || limit > available ||
                label.empty() || label.size() > 1024 ) {
                return false;
            }
            auto &options = ground ? details[src].ground_targets : details[src].fill_targets;
            if( !options.empty() && options.front().second.available != available ) {
                return false;
            }
            options.push_back( { label, { available, limit } } );
        }
    }
    if( obj.has_member( "pour_drops" ) ) {
        const auto links = obj.get_array( "pour_drops" );
        if( links.size() > 2048 ) {
            return false;
        }
        for( const JsonArray row : links ) {
            if( row.size() != 4 ) {
                return false;
            }
            const int src = row.get_int( 0 );
            const int offer = row.get_int( 1 );
            const int dst = row.get_int( 2 );
            const int pocket = row.get_int( 3 );
            if( src < 0 || static_cast<size_t>( src ) >= details.size() || offer < 0 ||
                static_cast<size_t>( offer ) >= details[src].fill_targets.size() || dst < 0 ||
                static_cast<size_t>( dst ) >= details.size() || dst == src || pocket < 0 ) {
                return false;
            }
            auto &limit = details[src].fill_targets[offer].second;
            if( limit.target >= 0 ) {
                return false;
            }
            limit.target = dst;
            limit.pocket = pocket;
        }
    }
    if( obj.has_member( "heaters" ) ) {
        for( const JsonArray row : obj.get_array( "heaters" ) ) {
            if( heaters.size() >= 128 || row.size() != 6 || row.get_string( 0 ).empty() ||
                row.get_string( 0 ).size() > 512 || row.get_string( 1 ).size() > 1024 ||
                row.get_int( 2 ) < 1 || row.get_int( 2 ) > 3 || row.get_int( 3 ) < 0 ||
                row.get_int( 4 ) < 0 || row.get_int( 5 ) < row.get_int( 4 ) ) {
                return false;
            }
            heaters.push_back( { row.get_string( 0 ), row.get_string( 1 ), row.get_int( 2 ),
                                 row.get_int( 3 ), row.get_int( 4 ), row.get_int( 5 ) } );
        }
        for( const JsonArray row : obj.get_array( "foods" ) ) {
            if( row.size() != 5 ) {
                return false;
            }
            const int i = row.get_int( 0 );
            if( i < 0 || static_cast<size_t>( i ) >= details.size() || details[i].heat_kind ||
                row.get_int( 1 ) < 1 || row.get_int( 1 ) > 2 ||
                row.get_int( 2 ) <= 0 || row.get_int( 3 ) <= 0 ) {
                return false;
            }
            details[i].heat_kind = row.get_int( 1 );
            details[i].heat_ml = row.get_int( 2 );
            details[i].heat_mg = row.get_int( 3 );
            details[i].heat_frozen = row[4].get_bool();
        }
        if( obj.has_member( "heat_outputs" ) ) {
            const auto outputs = obj.get_array( "heat_outputs" );
            if( outputs.size() > 512 ) {
                return false;
            }
            for( const JsonArray row : outputs ) {
                if( row.size() != 3 ) {
                    return false;
                }
                const int i = row.get_int( 0 );
                const int dest = row.get_int( 1 );
                const int amount = row.get_int( 2 );
                if( i < 0 || static_cast<size_t>( i ) >= details.size() || details[i].heat_kind != 2 ||
                    dest < 0 || static_cast<size_t>( dest ) >= details.size() || dest == i ||
                    amount < 1 || amount > details[i].count ) {
                    return false;
                }
                details[i].heat_outputs.emplace_back( dest, amount );
            }
        }
    }
    if( obj.has_member( "care" ) ) {
        for( const JsonArray row : obj.get_array( "care" ) ) {
            if( row.size() != 4 ) {
                return false;
            }
            const int target = row.get_int( 0 );
            const int pack = row.get_int( 1 );
            const int cleaner = row.get_int( 2 );
            const int mask = row.get_int( 3 );
            const auto valid = [&]( int index ) {
                return index >= 0 && static_cast<size_t>( index ) < details.size();
            };
            if( !valid( target ) || ( pack != -1 && ( !valid( pack ) ||
                    view.entries[pack].nearby || view.entries[target].nearby ) ) || pack == target ||
                ( cleaner != -1 && !valid( cleaner ) ) || cleaner == target ||
                ( mask != 0 ) != ( cleaner >= 0 ) || mask < 0 || mask > 63 || ( !mask && pack < 0 ) ||
                details[target].heat_pack != -1 || details[target].wash_tool != -1 ) {
                return false;
            }
            details[target].heat_pack = pack;
            details[target].wash_tool = cleaner;
            details[target].wash_options = mask;
        }
    }
    if( obj.has_member( "repairs" ) ) {
        for( const JsonArray pair : obj.get_array( "repairs" ) ) {
            if( pair.size() != 2 && pair.size() != 3 ) {
                return false;
            }
            const int target = pair.get_int( 0 );
            const int kit = pair.get_int( 1 );
            if( target < 0 || kit < 0 || target == kit || static_cast<size_t>( target ) >= details.size() ||
                static_cast<size_t>( kit ) >= details.size() || details[target].repair_tool != -1 ||
                view.entries[target].nearby ) {
                return false;
            }
            details[target].repair_tool = kit;
            details[target].repeat_mending = pair.size() == 3 && pair[2].get_bool();
        }
    }
    // Native capture visits a parent before its children. Enforce that order
    // and one owner per item before the recursive ImGui tree is drawn.
    std::vector<int> depth( details.size(), -1 );
    for( const JsonArray row : obj.get_array( "groups" ) ) {
        if( row.size() != 10 || view.groups.size() >= 8192 ) {
            return false;
        }
        const int owner = row.get_int( 0 );
        fp3d_inventory::group group;
        group.pocket_index = row.get_int( 1 );
        group.name = row.get_string( 2 );
        group.nearby = row[3].get_bool();
        group.capacity_l = row.get_float( 4 );
        group.used_l = row.get_float( 5 );
        group.sealed = row[6].get_bool();
        group.source_sprite = row.get_string( 8 );
        group.vehicle = row[9].get_bool();
        if( group.source_sprite.size() > 256 ) {
            return false;
        }
        if( owner < -1 || owner >= static_cast<int>( details.size() ) ||
            group.pocket_index < -1 || ( owner < 0 ) != ( group.pocket_index < 0 ) ||
            group.name.size() > 4096 || !std::isfinite( group.capacity_l ) ||
            !std::isfinite( group.used_l ) ) {
            return false;
        }
        if( owner >= 0 ) {
            if( depth[owner] < 0 || depth[owner] >= 32 ||
                view.entries[owner].nearby != group.nearby ) {
                return false;
            }
            details[owner].pockets.push_back( view.groups.size() );
        }
        for( const int index : row[7].get_array() ) {
            if( index <= owner || index >= static_cast<int>( details.size() ) ||
                depth[index] >= 0 || view.entries[index].nearby != group.nearby ) {
                return false;
            }
            depth[index] = owner < 0 ? 0 : depth[owner] + 1;
            group.entries.push_back( index );
        }
        view.groups.push_back( std::move( group ) );
    }
    if( obj.has_member( "placement_groups" ) ) {
        const auto links = obj.get_array( "placement_groups" );
        if( links.size() > placements.size() ) {
            return false;
        }
        std::set<int> linked;
        for( const JsonArray link : links ) {
            if( link.size() != 2 ) {
                return false;
            }
            const int group_index = link.get_int( 0 );
            const int placement = link.get_int( 1 );
            if( group_index < 0 || static_cast<size_t>( group_index ) >= view.groups.size() ||
                placement < 0 || static_cast<size_t>( placement ) >= placements.size() ||
                !linked.insert( placement ).second ) {
                return false;
            }
            auto &group = view.groups[group_index];
            if( !group.nearby || group.pocket_index >= 0 || group.tile ||
                group.vehicle != placements[placement].cargo ) {
                return false;
            }
            group.tile = placements[placement].position;
        }
    }
    if( std::find( depth.begin(), depth.end(), -1 ) != depth.end() ) {
        return false;
    }
    for( const auto &source : details ) {
        for( const auto &offer : source.fill_targets ) {
            const auto &limit = offer.second;
            if( limit.target >= 0 && std::none_of( details[limit.target].pockets.begin(),
            details[limit.target].pockets.end(), [&]( size_t group ) {
                return view.groups[group].pocket_index == limit.pocket && !view.groups[group].sealed;
            } ) ) {
                return false;
            }
        }
    }
    return true;
}

std::optional<size_t> inventory_snapshot::pour_offer( size_t index, int target, int pocket ) const
{
    if( index >= details.size() || target < 0 || pocket < -1 ) {
        return std::nullopt;
    }
    const auto &offers = details[index].fill_targets;
    std::optional<size_t> chosen;
    for( size_t i = 0; i < offers.size(); ++i ) {
        if( offers[i].second.target == target &&
            ( pocket < 0 || offers[i].second.pocket == pocket ) ) {
            if( chosen ) {
                // Like native pouring, a container with several valid
                // pockets needs an explicitly selected pocket.
                return std::nullopt;
            }
            chosen = i;
        }
    }
    return chosen;
}

bool inventory_snapshot::read_health( const std::string &payload )
{
    try {
        const auto obj = json_loader::from_string( payload.substr( 7 ) ).get_object();
        const auto update = obj.get_member( "health_revision" ).get_uint64();
        if( obj.get_member( "revision" ).get_uint64() != revision || update <= health_revision ) {
            obj.allow_omitted_members();
            return false;
        }
        character_profile fresh;
        if( !fresh.read( obj.get_object( "profile" ) ) ) {
            return false;
        }
        // Preserve the static parts of the inspected character sheet.
        fresh.skills = std::move( profile.skills );
        fresh.traits = std::move( profile.traits );
        fresh.starting = std::move( profile.starting );
        fresh.mutations = std::move( profile.mutations );
        fresh.active = std::move( profile.active );
        profile = std::move( fresh );
        health_revision = update;
        return true;
    } catch( const std::exception & ) {
        return false;
    }
}

bool inventory_snapshot::read_items( const std::string &payload )
{
    try {
        const auto obj = json_loader::from_string( payload.substr( 6 ) ).get_object();
        const auto update = obj.get_member( "item_revision" ).get_uint64();
        if( !pending.empty() || obj.get_member( "revision" ).get_uint64() != revision ||
            update <= item_revision || ( refreshed && update <= refreshed->item_revision ) ) {
            obj.allow_omitted_members();
            return false;
        }
        auto fresh = std::make_shared<inventory_snapshot>();
        fresh->item_revision = update;
        fresh->weight = obj.get_float( "weight" );
        fresh->capacity = obj.get_float( "capacity" );
        if( !std::isfinite( fresh->weight ) || !std::isfinite( fresh->capacity ) ||
            !fresh->read_rows( obj, profile ) ) {
            return false;
        }
        refreshed = std::move( fresh );
        return true;
    } catch( const std::exception & ) {
        return false;
    }
}

bool inventory_snapshot::apply_items( fp3d_inventory::model &shown, std::set<size_t> &selected )
{
    if( !refreshed || !pending.empty() ) {
        return false;
    }
    std::set<std::uint64_t> saved;
    for( const auto index : selected ) {
        if( index < details.size() && details[index].id ) {
            saved.insert( details[index].id );
        }
    }
    selected.clear();
    placements = std::move( refreshed->placements );
    details = std::move( refreshed->details );
    keg_contents = std::move( refreshed->keg_contents );
    keg_drinkable = refreshed->keg_drinkable;
    keg_empty = refreshed->keg_empty;
    robots = std::move( refreshed->robots );
    robot_groups = refreshed->robot_groups;
    pickup_flags = refreshed->pickup_flags;
    pickup_patterns = std::move( refreshed->pickup_patterns );
    heaters = std::move( refreshed->heaters );
    shown = std::move( refreshed->view );
    weight = refreshed->weight;
    capacity = refreshed->capacity;
    item_revision = refreshed->item_revision;
    refreshed.reset();
    for( size_t i = 0; i < details.size(); ++i ) {
        if( saved.count( details[i].id ) ) {
            selected.insert( i );
        }
    }
    return true;
}

static bool read_atlas_rows( const JsonObject &obj, inventory_snapshot &target,
                             const tripoint_abs_omt &center, int radius, int begin, int end )
{
    if( !atlas_bounds( center, radius ) || begin < 0 || end <= begin || end > atlas_count( radius ) ||
        !obj.has_array( "atlas" ) ) {
        return false;
    }
    const int width = radius * 2 + 1;
    decltype( target.atlas ) atlas;
    decltype( target.terrain_ids ) terrain_ids;
    for( const JsonArray row : obj.get_array( "atlas" ) ) {
        fp3d_map::cell cell;
        if( row.size() != 3 || atlas.size() >= 512 || !row.read( 0, cell.position ) ||
            !atlas_bounds( cell.position, radius ) || cell.position.z() != center.z() || row.get_string( 2 ).size() > 512 ) {
            return false;
        }
        const int x = cell.position.x() - center.x() + radius;
        const int y = cell.position.y() - center.y() + radius;
        const int index = y * width + x;
        if( x < 0 || y < 0 || x >= width || y >= width || index < begin || index >= end ) {
            return false;
        }
        const oter_str_id terrain( row.get_string( 1 ) );
        if( !terrain.is_valid() ) {
            return false;
        }
        terrain_ids.emplace( cell.position, terrain.id() );
        cell.known = cell.editable = true;
        cell.name = remove_color_tags( terrain->get_name( om_vision_level::full ) );
        cell.symbol = terrain->get_symbol( om_vision_level::full );
        cell.tileset_id = terrain->get_tileset_id( om_vision_level::full );
        cell.color = terrain->get_color( om_vision_level::full );
        cell.note_text = row.get_string( 2 );
        cell.note = fp3d_map::marker_label( cell.note_text );
        if( !atlas.emplace( cell.position, cell ).second ) {
            return false;
        }
    }
    // Validate the whole batch before dropping the previous window.
    if( begin == 0 ) {
        target.atlas.clear();
        target.terrain_ids.clear();
    }
    target.atlas.merge( atlas );
    target.terrain_ids.merge( terrain_ids );
    return true;
}

std::string inventory_snapshot::atlas_request()
{
    if( !revision || !map_center || !atlas_bounds( *map_center, map_radius ) ) {
        return {};
    }
    if( atlas_center != map_center || atlas_radius != map_radius ) {
        atlas_center = map_center;
        atlas_radius = map_radius;
        atlas_offset = 0;
    }
    if( atlas_offset >= atlas_count( atlas_radius ) ) {
        return {};
    }
    std::ostringstream buffer;
    buffer << "atlas:";
    JsonOut out( buffer );
    out.start_object();
    out.member( "revision", revision );
    out.member( "center", *atlas_center );
    out.member( "radius", atlas_radius );
    out.member( "offset", atlas_offset );
    out.end_object();
    return buffer.str();
}

bool inventory_snapshot::read_atlas( const std::string &payload )
{
    try {
        const auto obj = json_loader::from_string( payload.substr( 6 ) ).get_object();
        tripoint_abs_omt center;
        const int end = obj.get_int( "atlas_next" );
        if( !revision || obj.get_member( "revision" ).get_uint64() != revision ||
            !obj.read( "center", center ) || !atlas_center || *atlas_center != center ||
            atlas_center != map_center || atlas_radius != map_radius ||
            obj.get_int( "radius" ) != atlas_radius || obj.get_int( "offset" ) != atlas_offset ||
            !read_atlas_rows( obj, *this, center, atlas_radius, atlas_offset, end ) ) {
            obj.allow_omitted_members();
            return false;
        }
        atlas_offset = end;
        atlas_dirty = true;
        return true;
    } catch( const std::exception & ) {
        return false;
    }
}

bool inventory_snapshot::read( const std::string &payload )
{
    try {
        const auto obj = json_loader::from_string( payload ).get_object();
        revision = obj.get_member( "revision" ).get_uint64();
        if( !obj.read( "slots", sidebar.slots ) || sidebar.slots.size() != 8 ||
            !profile.read( obj.get_object( "profile" ) ) ) {
            return false;
        }
        if( !obj.read( "portrait", portrait_layers ) || portrait_layers.empty() ||
            portrait_layers.size() > 64 || std::any_of( portrait_layers.begin(), portrait_layers.end(),
        []( const auto &layer ) {
            return layer.empty() || layer.size() > 256;
        } ) ) {
            return false;
        }
        for( const JsonArray row : obj.get_array( "functioning" ) ) {
            const trait_id id( row.get_string( 0 ) );
            if( !profile.mutations.count( id ) || functioning.size() >= profile.traits.size() ) {
                return false;
            }
            functioning.push_back( id );
            if( row.size() > 2 && !row[2].get_bool() ) {
                needs_local_target.insert( id );
            }
            if( row[1].get_bool() ) {
                ready.insert( id );
            }
        }
        power = obj.get_string( "power" );
        max_power = obj.get_string( "max_power" );
        for( const JsonArray row : obj.get_array( "implants" ) ) {
            const bionic_id id( row.get_string( 0 ) );
            const auto uid = row[1].get_uint64();
            if( !id.is_valid() || uid > std::numeric_limits<unsigned>::max() || implants.size() >= 1024 ) {
                return false;
            }
            implants.push_back( { id, static_cast<unsigned>( uid ), row[2].get_bool(), row[3].get_bool(),
                                  row.get_int( 4 ), row[5].get_bool() } );
            if( row.size() > 6 ) {
                auto &bio = implants.back();
                if( ( row.size() != 10 && row.size() != 11 ) || row.get_array( 9 ).size() > 128 ||
                    !row.read( 9, bio.candidates ) ) {
                    return false;
                }
                bio.socket = row[6].get_bool();
                bio.has_weapon = row[7].get_bool();
                bio.needs_free_hand = row[8].get_bool();
                bio.targeted = row.size() > 10 && row[10].get_bool();
            }
        }
        target_implant.reset();
        target_sites.clear();
        if( obj.has_object( "bionic_sites" ) ) {
            const auto offer = obj.get_object( "bionic_sites" );
            const auto uid = offer.get_member( "uid" ).get_uint64();
            if( uid > std::numeric_limits<unsigned>::max() ||
                std::none_of( implants.begin(), implants.end(), [&]( const auto &bio ) {
                    return bio.targeted && bio.uid == uid;
                } ) || offer.get_array( "rows" ).size() > 8 ||
                !offer.read( "rows", target_sites ) ||
                std::any_of( target_sites.begin(), target_sites.end(), []( const auto &label ) {
                    return label.empty() || label.size() > 512;
                } ) ) {
                return false;
            }
            target_implant = static_cast<unsigned>( uid );
        }
        style = matype_id( obj.get_string( "style" ) );
        hands_free = obj.get_bool( "hands" );
        if( !style.is_valid() || !obj.read( "styles", styles ) || styles.size() > 1024 ||
            std::any_of( styles.begin(), styles.end(), []( const auto &id ) {
                return !id.is_valid();
            } ) ) {
            return false;
        }
        const auto valid = []( const tripoint_abs_omt &p ) {
            return p.x() >= -10000000 && p.x() <= 10000000 && p.y() >= -10000000 &&
                   p.y() <= 10000000 && p.z() >= -OVERMAP_DEPTH && p.z() <= OVERMAP_HEIGHT;
        };
        if( !obj.read( "player", player ) || !valid( player ) ) {
            return false;
        }
        if( obj.has_member( "objective" ) ) {
            tripoint_abs_omt dest;
            if( !obj.read( "objective", dest ) || !valid( dest ) ) {
                return false;
            }
            objective = dest;
        }
        atlas_center = player;
        atlas_radius = 4;
        atlas_offset = obj.get_int( "atlas_next" );
        if( !read_atlas_rows( obj, *this, player, atlas_radius, 0, atlas_offset ) ) {
            return false;
        }
        if( !read_people_rows( obj, player.z(), journal.people, lessons ) ) {
            return false;
        }
        order_revision = obj.has_member( "order_revision" ) ?
                         obj.get_member( "order_revision" ).get_uint64() : 0;
        selected_person = obj.get_int( "selected_person", -1 );
        if( selected_person != -1 && std::none_of( journal.people.begin(), journal.people.end(),
        [&]( const auto &entry ) { return entry.id == selected_person; } ) ) {
            return false;
        }
        for( const JsonArray row : obj.get_array( "missions" ) ) {
            if( row.size() != 7 || journal.missions.size() >= 4096 || row.get_int( 1 ) < 0 ||
                row.get_int( 1 ) > 2 ) {
                return false;
            }
            journal.missions.push_back( { row.get_int( 0 ), row.get_int( 1 ), row[2].get_bool(),
                                          row.get_string( 3 ), row.get_string( 4 ),
                                          row.get_string( 5 ), row.get_string( 6 ) } );
        }
        weight = obj.get_float( "weight" );
        capacity = obj.get_float( "capacity" );
        stamina = obj.get_string( "stamina" );
        feedback = obj.get_string( "feedback" );
        activity_started = obj.get_bool( "activity_started", false );
        description = obj.get_string( "description" );
        if( description.size() > 262144 ) {
            return false;
        }
        focused = obj.get_bool( "focused" );
        if( !revision || !std::isfinite( weight ) || !std::isfinite( capacity ) ) {
            return false;
        }
        if( !read_rows( obj, profile ) ) {
            return false;
        }
        if( obj.has_member( "placement_focus" ) ) {
            fp3d_inventory::pickup_source_key target;
            if( !obj.read( "placement_focus", target ) ||
                !fp3d_inventory::pickup_source_group( view, target ) ) {
                return false;
            }
            completed_source = target;
        }
        return true;
    } catch( const std::exception & ) {
        return false;
    }
}

bool inventory_snapshot::inherit_pickup_view( const inventory_snapshot &previous )
{
    mine_search = previous.mine_search;
    near_search = previous.near_search;
    mine_category = previous.mine_category;
    near_category = previous.near_category;
    const bool switched = completed_source && completed_source == previous.requested_source &&
                          revision == previous.revision + 1 && previous.page == 0;
    selected_source = switched ? completed_source : previous.selected_source;
    if( selected_source && !fp3d_inventory::pickup_source_group( view, *selected_source ) ) {
        selected_source.reset();
    }
    if( !switched || !selected_source ) {
        completed_source.reset();
    }
    return completed_source.has_value();
}

fp3d_map::model inventory_snapshot::map_window( const tripoint_abs_omt &center, int radius ) const
{
    fp3d_map::model result;
    result.player = player;
    result.objective = objective;
    result.center = tripoint_abs_omt( center.x(), center.y(),
                                      std::clamp( center.z(), -OVERMAP_DEPTH, OVERMAP_HEIGHT ) );
    result.radius = std::clamp( radius, 4, 32 );
    for( int y = -result.radius; y <= result.radius; ++y ) {
        for( int x = -result.radius; x <= result.radius; ++x ) {
            const auto p = result.center + tripoint_rel_omt( x, y, 0 );
            const auto found = atlas.find( p );
            auto &cell = result.cells.emplace_back();
            if( found != atlas.end() ) {
                cell = found->second;
            }
            cell.position = p;
            cell.objective = objective && p == *objective;
        }
    }
    return result;
}

void inventory_snapshot::note( const tripoint_abs_omt &position, const std::string &text )
{
    if( !pending.empty() || !atlas.count( position ) ) {
        return;
    }
    std::ostringstream buffer;
    JsonOut out( buffer );
    out.start_object();
    out.member( "revision", revision );
    out.member( "verb", "note" );
    out.member( "x", position.x() );
    out.member( "y", position.y() );
    out.member( "z", position.z() );
    out.member( "text", text );
    out.end_object();
    pending = buffer.str();
}

void inventory_snapshot::ability( const std::string &verb, const std::string &id, unsigned uid, int value )
{
    if( !pending.empty() ) {
        return;
    }
    std::ostringstream buffer;
    JsonOut out( buffer );
    out.start_object();
    out.member( "revision", revision );
    out.member( "verb", verb );
    out.member( "id", id );
    if( verb != "mutation" ) {
        out.member( "uid", uid );
    }
    out.member( "value", value );
    out.end_object();
    pending = buffer.str();
}

void inventory_snapshot::choose_style( const matype_id &id )
{
    if( !pending.empty() ) {
        return;
    }
    std::ostringstream buffer;
    JsonOut out( buffer );
    out.start_object();
    out.member( "revision", revision );
    out.member( "verb", "style" );
    out.member( "style", id.str() );
    out.end_object();
    pending = buffer.str();
}

void inventory_snapshot::set_hands_free( bool enabled )
{
    if( !pending.empty() ) {
        return;
    }
    std::ostringstream buffer;
    JsonOut out( buffer );
    out.start_object();
    out.member( "revision", revision );
    out.member( "verb", "hands" );
    out.member( "hands", enabled );
    out.end_object();
    pending = buffer.str();
}

void inventory_snapshot::pickup_many( const std::vector<size_t> &indices, bool haul )
{
    if( !pending.empty() || indices.empty() || indices.size() > 2048 ) {
        return;
    }
    std::ostringstream buffer;
    JsonOut out( buffer );
    out.start_object();
    out.member( "revision", revision );
    out.member( "item_revision", item_revision );
    out.member( "verb", haul ? "haul_many" : "pickup_many" );
    out.member( "indices", indices );
    out.end_object();
    pending = buffer.str();
}

void inventory_snapshot::lesson( int id, const std::string &skill, bool teach,
                                 const std::vector<int> &classmates )
{
    if( !pending.empty() ) {
        return;
    }
    std::ostringstream buffer;
    JsonOut out( buffer );
    out.start_object();
    out.member( "revision", revision );
    out.member( "verb", "lesson" );
    out.member( "order_revision", order_revision );
    out.member( "person", id );
    out.member( "skill", skill );
    out.member( "teach", teach );
    if( !classmates.empty() ) {
        out.member( "classmates", classmates );
    }
    out.end_object();
    pending = buffer.str();
}

void inventory_snapshot::order( int id, npc_orders::kind command )
{
    if( !pending.empty() || id < 0 ) {
        return;
    }
    std::ostringstream buffer;
    JsonOut out( buffer );
    out.start_object();
    out.member( "revision", revision );
    out.member( "verb", "order" );
    out.member( "order_revision", order_revision );
    out.member( "person", id );
    out.member( "guard", command == npc_orders::kind::guard );
    out.end_object();
    pending = buffer.str();
}

void inventory_snapshot::track( int id )
{
    if( !pending.empty() ) {
        return;
    }
    std::ostringstream buffer;
    JsonOut out( buffer );
    out.start_object();
    out.member( "revision", revision );
    out.member( "verb", "track" );
    out.member( "mission", id );
    out.end_object();
    pending = buffer.str();
}

int inventory_snapshot::heat_cost( size_t source, const std::vector<size_t> &selection,
                                   int quantity ) const
{
    if( source >= heaters.size() || selection.empty() || selection.size() > details.size() ) {
        return -1;
    }
    const auto &option = heaters[source];
    int64_t frozen = 0;
    int64_t normal = 0;
    int64_t volume = 0;
    for( const auto i : selection ) {
        if( i >= details.size() || !( details[i].heat_kind & option.kinds ) ||
            ( quantity && selection.size() != 1 ) ) {
            return -1;
        }
        const auto &food = details[i];
        const int amount = quantity ? quantity : food.count;
        if( amount <= 0 || amount > food.count ||
            ( !option.capacity_ml && ( selection.size() != 1 || amount != 1 ) ) ) {
            return -1;
        }
        volume += ( static_cast<int64_t>( food.heat_ml ) * amount + food.count - 1 ) / food.count;
        ( food.heat_frozen ? frozen : normal ) += static_cast<int64_t>( food.heat_mg ) * amount / food.count;
    }
    if( ( option.capacity_ml && volume > option.capacity_ml ) || frozen + normal > 1000000000 ) {
        return -1;
    }
    const auto req = heating_requirements_for_weight( units::from_milligram( frozen ),
                     units::from_milligram( normal ), units::from_milliliter( static_cast<int>( volume ) ) );
    const auto cost = static_cast<int64_t>( req.ammo ) * option.cost_per_use;
    return cost <= option.remaining ? static_cast<int>( cost ) : -1;
}

std::string inventory_snapshot::wash_label( int choice )
{
    if( choice < 0 || choice >= 6 ) {
        return {};
    }
    return item::nname( wash_water[choice / 3] ) + " + " + item::nname( wash_soap[choice % 3] );
}

void inventory_snapshot::drink_from_keg()
{
    if( !pending.empty() || !keg_drinkable ) {
        return;
    }
    std::ostringstream buffer;
    JsonOut out( buffer );
    out.start_object();
    out.member( "revision", revision );
    out.member( "item_revision", item_revision );
    out.member( "verb", "drink_keg" );
    out.end_object();
    pending = buffer.str();
}

void inventory_snapshot::request( size_t index, const std::string &verb, int slot, int pocket,
                                  const std::vector<size_t> &selection, int heat_output, int insert_quantity,
                                  bool focus_source )
{
    if( !pending.empty() || index >= details.size() ) {
        return;
    }
    std::ostringstream buffer;
    JsonOut out( buffer );
    out.start_object();
    out.member( "revision", revision );
    out.member( "item_revision", item_revision );
    out.member( "index", static_cast<int>( index ) );
    out.member( "verb", verb );
    if( verb == "place" ) {
        if( slot < 0 || static_cast<size_t>( slot ) >= placements.size() ) {
            return;
        }
        out.member( "position", placements[slot].position );
        out.member( "cargo", placements[slot].cargo );
        out.member( "quantity", pocket );
        if( focus_source ) {
            out.member( "focus_source", true );
        }
    }
    if( verb == "wash" || verb == "batch_heat" || verb == "place" ||
        ( verb == "insert" && ( insert_quantity || !selection.empty() ) ) ) {
        const auto batch = selection.empty() ? std::vector<size_t>{ index } : selection;
        if( batch.size() > 2048 ) {
            return;
        }
        out.member( "indices", batch );
        out.member( "stacks" );
        out.start_array();
        for( size_t i : batch ) {
            if( i >= details.size() ) {
                return;
            }
            out.start_array();
            out.write( details[i].id );
            out.write( details[i].count );
            out.end_array();
        }
        out.end_array();
    }
    requested_program = verb == "program" ? slot : 0;
    if( verb == "pickup_rule" ) {
        out.member( "slot", slot );
        out.member( "item", details[index].id );
        out.member( "included", details[index].automatic );
        out.member( "flags", pickup_flags );
        if( slot == 16 || slot == 17 ) {
            out.member( "pattern", pickup_draft );
        } else if( slot >= 32 && slot - 32 < static_cast<int>( pickup_patterns.size() ) ) {
            out.member( "pattern", pickup_patterns[slot - 32] );
        }
        out.member( "max_weight", get_option<int>( "AUTO_PICKUP_WEIGHT_LIMIT" ) );
        out.member( "max_volume", get_option<int>( "AUTO_PICKUP_VOLUME_LIMIT" ) );
    } else if( verb == "program" || verb == "robot" || verb == "robot_mode" || verb == "recover" ) {
        out.member( "slot", slot );
    } else if( verb == "insert" ) {
        if( slot < 0 || static_cast<size_t>( slot ) >= details.size() || slot == static_cast<int>( index ) ||
            pocket < -1 || insert_quantity < 0 || insert_quantity > details[index].count ||
            ( insert_quantity && selection.size() > 1 ) ) {
            return;
        }
        out.member( "target", slot );
        out.member( "pocket", pocket );
        if( insert_quantity ) {
            out.member( "quantity", insert_quantity );
        }
    } else if( ( verb == "pickup" || verb == "drop" ) && slot > 0 ) {
        out.member( "quantity", slot );
    } else if( verb == "disassemble" ) {
        out.member( "shown", details[index].count );
        out.member( "quantity", slot == -1 ? 0 : slot );
    } else if( verb == "confirm_mending" ) {
        if( slot != details[index].repair_tool || !details[index].repeat_mending ||
            slot < 0 || static_cast<size_t>( slot ) >= details.size() ) {
            return;
        }
        out.member( "slot", slot );
        out.member( "garment", details[index].id );
        out.member( "kit", details[slot].id );
    } else if( verb == "switch_light" ) {
        out.member( "item", details[index].id );
        out.member( "on", !details[index].active );
        out.member( "from", details[index].sprite );
    } else if( verb == "insert_cell" ) {
        if( slot < 0 || static_cast<size_t>( slot ) >= details.size() ) {
            return;
        }
        out.member( "slot", slot );
        out.member( "cell", details[index].id );
        out.member( "device", details[slot].id );
    } else if( verb == "confirm_implant" ) {
        out.member( "module", details[index].id );
        out.member( "slot", details[index].implant_risk );
    } else if( verb == "butcher" ) {
        out.member( "slot", slot );
        if( pocket > 0 ) {
            out.member( "corpse", details[index].id );
            out.member( "consent", pocket );
        }
    } else if( verb == "spell" || verb == "accept_spell_class" ) {
        out.member( "slot", slot );
        out.member( "minutes", pocket );
    } else if( verb == "batch_heat" ) {
        const int amount = std::max( 0, pocket );
        const int cost = heat_cost( slot, selection.empty() ? std::vector<size_t>{ index } : selection, amount );
        if( heat_output >= 0 ) {
            const auto &outputs = details[index].heat_outputs;
            if( std::none_of( outputs.begin(), outputs.end(), [&]( const auto &choice ) {
                return choice.first == heat_output && choice.second >= ( amount ? amount : details[index].count );
            } ) ) {
                return;
            }
            out.member( "output", heat_output );
            out.member( "output_id", details[heat_output].id );
        } else if( amount && amount < details[index].count && details[index].heat_kind == 2 ) {
            return;
        }
        out.member( "quantity", amount );
        if( cost < 0 ) {
            return;
        }
        out.member( "heater", heaters[slot].key );
        out.member( "energy", cost );
    } else if( verb == "draw_supply" ) {
        const auto &entry = details[index];
        if( entry.supplies.empty() ) {
            return;
        }
        out.member( "quantity", pocket );
        out.member( "capacity", entry.supplies.front().second.amount );
        out.member( "container", entry.id );
        out.member( "liquid", entry.source_liquid );
        out.member( "terrain", entry.source_terrain );
        out.member( "furniture", entry.source_furniture );
    } else if( verb == "pour" || verb == "pour_ground" || verb == "draw_tank" ) {
        if( verb == "pour" && ( slot < 0 || static_cast<size_t>( slot ) >= details[index].fill_targets.size() ||
                                pocket < 0 || pocket > details[index].fill_targets[slot].second.amount ) ) {
            return;
        }
        if( verb == "pour_ground" ) {
            if( slot < 0 || static_cast<size_t>( slot ) >= details[index].ground_targets.size() ) {
                return;
            }
            slot += static_cast<int>( details[index].fill_targets.size() );
        }
        out.member( "slot", slot );
        out.member( "quantity", pocket );
    } else if( verb == "wash" ) {
        out.member( "slot", slot );
        out.member( "supply", pocket );
    } else if( verb == "bind" || verb == "treat" || verb == "repair" || verb == "heat_pack" ||
               verb == "toolmod" || verb == "permanent_toolmod" ||
               verb == "groom" || verb == "mend" ||
               verb == "document" || verb == "erase_file" || verb == "pitch" ) {
        out.member( "slot", slot );
    }
    out.end_object();
    pending = buffer.str();
    requested_source.reset();
    if( verb == "place" && focus_source ) {
        requested_source = fp3d_inventory::pickup_source_key{ placements[slot].position, placements[slot].cargo };
    }
}
}
#endif
