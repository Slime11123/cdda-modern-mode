#include "modern_throw.h"
#include "weapon_mode.h"
#include "fp3d_peer_inventory.h"
#include "realtime_achievements.h"
#include "fp3d_gun_slots.h"
#include "fp3d_job_page.h"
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
#include "diary.h"
#include "cata_path.h"
#include "cata_utility.h"
#include "filesystem.h"
#include "fp3d_guest_diary.h"
#include "path_info.h"
#include "item_contents.h"
#include "item_tname.h"
#include "avatar.h"
#include "avatar_action.h"
#include "realtime_messages.h"
#include "realtime_spell_cast.h"
#include "realtime_spell_choice.h"
#include "relic.h"
#include "cata_tiles.h"
#include "sdltiles.h"
#include "bionics.h"
#include "realtime_cooperation.h"
#include "realtime_door_activity.h"
#include "requirements.h"
#include "inventory.h"
#include "auto_pickup.h"
#include "clzones.h"
#include "catacharset.h"
#include "construction.h"
#include "construction_group.h"
#include "item_group.h"
#include "options.h"
#include "flag.h"
#include "fault.h"
#include "recipe.h"
#include "morale.h"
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
#include "realtime_maple.h"
#include "realtime_vat.h"
#include "realtime_workbench.h"
#include "realtime_vending.h"
#include "realtime_elevator.h"
#include "realtime_pull.h"
#include "mission.h"
#include "game.h"
#include "basecamp.h"
#include "faction.h"
#include "faction_reports.h"
#include "localized_comparator.h"
#include "iexamine.h"
#include "computer_session.h"
#include "monster.h"
#include "monexamine.h"
#include "mtype.h"
#include "npc.h"
#include "npctalk.h"
#include "text_snippets.h"
#include "skill.h"
#include "realtime_collision.h"
#include "fp3d_hud.h"
#include "fp3d_ui_language.h"
#include "item.h"
#include "kill_tracker.h"
#include "item_pocket.h"
#include "realtime_corpse_work.h"
#include "realtime_grooming.h"
#include "realtime_item_work.h"
#include "fp3d_drink.h"
#include "handle_liquid.h"
#include "mapdata.h"
#include "realtime_robot.h"
#include "realtime_device_work.h"
#include "realtime_regions.h"
#include "realtime_tent.h"
#include "realtime_deployment.h"
#include "realtime_toolmod.h"
#include "realtime_spell_study.h"
#include "magic.h"
#include "fp3d_modern_ui.h"
#include "iuse_actor.h"
#include "iuse_software.h"
#include "iuse.h"
#include "item_info_viewer.h"
#include "output.h"
#include "omdata.h"
#include "overmap.h"
#include "overmapbuffer.h"
#include "overmap_vertical_notes.h"
#include "overmap_sight.h"
#include "map_extras.h"
#include "color.h"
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
// Keep one immutable inspection per open panel. Dynamic item text may
// change while reading, so a second render cannot supply the next slice.
struct inspection_pages {
    static constexpr size_t bytes = 24576;
    item_location source;
    character_id viewer;
    std::string text;
    std::vector<size_t> starts = { 0 };
    int page = 0;

    inspection_pages( const item_location &loc, const avatar &who, std::string body ) :
        source( loc ), viewer( who.getID() ), text( std::move( body ) ) {
        while( text.size() - starts.back() > bytes ) {
            size_t end = starts.back() + bytes;
            // Prefer complete lines. A single inscription may exceed a page.
            size_t split = end;
            while( split > end - bytes / 2 && text[split - 1] != '\n' ) {
                --split;
            }
            if( text[split - 1] == '\n' ) {
                end = split;
            } else {
                while( end > starts.back() && ( static_cast<unsigned char>( text[end] ) & 0xc0 ) == 0x80 ) {
                    --end;
                }
                if( end == starts.back() ) {
                    // Malformed input must not stall the splitter.
                    end += bytes;
                }
            }
            starts.push_back( end );
        }
    }

    std::string read() const {
        const size_t start = starts[page];
        const size_t next = static_cast<size_t>( page ) + 1;
        return text.substr( start, ( next < starts.size() ? starts[next] : text.size() ) - start );
    }
};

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

struct deployment_offer {
    struct site {
        tripoint_abs_ms position;
        fp3d_inventory::pickup_site ground;
        int fall;
        std::string label;
    };
    character_id owner;
    std::uint64_t entity = 0;
    tripoint_abs_ms origin;
    tripoint_abs_ms source_position;
    itype_id source_type;
    item_location source;
    bool heading = false;
    std::vector<site> sites;
};

struct repair_offer {
    struct pair {
        item_location tool;
        item_location target;
        std::uint64_t tool_id;
        std::uint64_t target_id;
        std::string method;
        std::string name;
        int damage;
        bool repeat;
        bool materials;
    };
    item_location source;
    bool from_tool = false;
    int page = 0;
    bool more = false;
    std::vector<pair> rows;
};

struct extraction_picker {
    struct choice {
        item_location loc;
        std::uint64_t id;
        tripoint_abs_ms pos;
        int amount;
        std::string label;
        std::optional<realtime::liquid_pour> site;
        bool same_target( const choice &other ) const {
            return site ? other.site && *site == *other.site : !other.site && id == other.id;
        }
    };
    std::optional<choice> corpse;
    std::vector<choice> selected;
    std::vector<choice> rows;
    int page = 0;
    bool more = false;
};

struct implant_target_offer {
    struct site {
        tripoint_abs_ms position;
        ter_str_id terrain;
        furn_str_id furniture;
        std::uint64_t site_revision;
        std::uint64_t occupant;
        std::string label;
    };
    character_id owner;
    std::uint64_t entity = 0;
    std::uint64_t revision = 0;
    unsigned uid = 0;
    tripoint_abs_ms origin;
    std::chrono::steady_clock::time_point expires;
    std::optional<extraction_picker> water;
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

bool direct_power( const avatar &viewer, const bionic &bio )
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
    if( data.id.str() == "bio_teleport" ) {
        return !viewer.in_vehicle && !viewer.is_mounted() && !viewer.is_hauling() &&
               viewer.get_grab_type() == object_type::NONE;
    }
    // These branches require their own targeting or liquid selection UI.
    static const std::set<std::string> local = { "bio_lighter", "bio_emp",
        "bio_water_extractor", "bio_lockpick" };
    return !local.count( data.id.str() );
}

constexpr size_t extraction_page_size = 24;

static bool valid_extraction( avatar &who, map &here, bionic &bio, const implant_target_offer &offer )
{
    if( !realtime::water_extractor( bio ) || !offer.water || !who.enough_power_for( bio.id ) ||
        who.getID() != offer.owner || who.realtime_entity_id() != offer.entity ||
        offer.uid != bio.get_uid() || who.pos_abs() != offer.origin ||
        std::chrono::steady_clock::now() >= offer.expires || bio.powered ||
        bio.incapacitated_time > 0_turns || realtime::guest_at( who.pos_abs() ) != &who ||
        who.in_vehicle || who.is_mounted() || who.is_blind() || who.is_underwater() ||
        who.activity || who.in_sleep_state() || !guest_sees_tile( who, offer.origin ) ) {
        return false;
    }
    const auto &picker = *offer.water;
    if( !picker.corpse ) {
        return picker.selected.empty();
    }
    const auto &source = *picker.corpse;
    if( !source.loc || source.loc.where() != item_location::type::map ||
        source.loc.pos_abs() != offer.origin || source.loc->realtime_item_id != source.id ||
        !fp3d_inventory::accessible( source.loc, who, here ) || !realtime_transfer_reachable( source.loc, who ) ||
        realtime::extractable_water( *source.loc ) != source.amount ) {
        return false;
    }
    const auto sites = realtime::water_extraction_sites( who, here, *source.loc );
    return std::all_of( picker.selected.begin(), picker.selected.end(), [&]( const auto &dest ) {
        if( dest.site ) {
            return guest_sees_tile( who, dest.pos ) &&
                   std::find( sites.begin(), sites.end(), *dest.site ) != sites.end();
        }
        return dest.loc && dest.loc.pos_abs() == dest.pos && dest.loc->realtime_item_id == dest.id &&
               !source.loc.eventually_contains( dest.loc ) &&
               realtime::water_capacity( who, dest.loc, *source.loc ) == dest.amount;
    } );
}

static bool refresh_extraction( avatar &who, map &here, bionic &bio, implant_target_offer &offer )
{
    if( !valid_extraction( who, here, bio, offer ) ) {
        return false;
    }
    auto &picker = *offer.water;
    picker.rows.clear();
    picker.more = false;
    size_t skip = static_cast<size_t>( picker.page ) * extraction_page_size;
    auto view = fp3d_inventory::capture( who, here );
    for( auto &entry : view.entries ) {
        auto &loc = entry.location;
        if( !loc || !fp3d_inventory::accessible( loc, who, here ) ) {
            continue;
        }
        int amount = 0;
        if( picker.corpse ) {
            if( !loc->is_watertight_container() || picker.corpse->loc.eventually_contains( loc ) ) {
                continue;
            }
            amount = realtime::water_capacity( who, loc, *picker.corpse->loc );
        } else if( loc.where() == item_location::type::map && loc.pos_abs() == who.pos_abs() &&
                   loc->is_corpse() && realtime_transfer_reachable( loc, who ) ) {
            amount = realtime::extractable_water( *loc );
        }
        if( amount <= 0 || !admission_server::identify_item( *loc ) || !loc->realtime_item_id ) {
            continue;
        }
        if( skip ) {
            --skip;
            continue;
        }
        if( picker.rows.size() == extraction_page_size ) {
            picker.more = true;
            break;
        }
        const bool marked = std::any_of( picker.selected.begin(), picker.selected.end(),
        [&]( const auto &dest ) {
            return !dest.site && dest.id == loc->realtime_item_id;
        } );
        auto label = string_format( "%s%s · %d", picker.corpse ? ( marked ? "[x] " : "[ ] " ) : "",
                                    utf8_wrapper( entry.name ).substr( 0, 98 ).str(), amount );
        if( picker.corpse ) {
            const auto offset = loc.pos_abs() - who.pos_abs();
            label += loc.held_by( who ) ? fp3d_ui::text( " (carried)", "（随身）" ) :
                     string_format( " (%+d,%+d)", offset.x(), offset.y() );
        }
        picker.rows.push_back( { loc, loc->realtime_item_id, loc.pos_abs(), amount, std::move( label ), {} } );
    }
    if( picker.corpse && !picker.more ) {
        for( auto &plan : realtime::water_extraction_sites( who, here, *picker.corpse->loc ) ) {
            const auto pos = plan.map_target ? *plan.map_target : plan.destination.pos_abs();
            if( !guest_sees_tile( who, pos ) ) {
                continue;
            }
            if( skip ) {
                --skip;
                continue;
            }
            if( picker.rows.size() == extraction_page_size ) {
                picker.more = true;
                break;
            }
            const auto offset = pos - who.pos_abs();
            const char *type = plan.fixed_tank ? fp3d_ui::text( "Vehicle tank", "车载储液罐" ) :
                               plan.destination_type == "keg" ? fp3d_ui::text( "Keg", "固定酒桶" ) :
                               fp3d_ui::text( "Pour on ground", "倒在地上" );
            extraction_picker::choice row{ {}, 0, pos, plan.amount, {}, std::move( plan ) };
            const bool marked = std::any_of( picker.selected.begin(), picker.selected.end(),
            [&]( const auto &dest ) { return dest.same_target( row ); } );
            row.label = string_format( "%s %s · %d (%+d,%+d)", marked ? "[x]" : "[ ]", type,
                                       row.amount, offset.x(), offset.y() );
            picker.rows.push_back( std::move( row ) );
        }
    }
    return true;
}

static bool choose_extraction( avatar &who, map &here, bionic &bio, implant_target_offer &offer,
                               const std::string &verb, int option )
{
    if( !valid_extraction( who, here, bio, offer ) ) {
        return false;
    }
    auto &picker = *offer.water;
    if( verb == "bionic_fill" ) {
        if( !picker.corpse || picker.selected.empty() ) {
            return false;
        }
        std::vector<realtime::liquid_pour> containers;
        for( const auto &dest : picker.selected ) {
            if( dest.site ) {
                containers.push_back( *dest.site );
            } else {
                auto &plan = containers.emplace_back();
                plan.destination = dest.loc;
                plan.amount = dest.amount;
            }
        }
        return realtime::activate_water_extractor( who, here, bio, picker.corpse->loc, containers );
    }
    if( verb == "bionic_water_page" ) {
        if( ( option == 1 && picker.more ) || ( option == -1 && picker.page > 0 ) ) {
            picker.page += option;
        } else {
            return false;
        }
    } else if( option >= 0 && static_cast<size_t>( option ) < picker.rows.size() ) {
        const auto &picked = picker.rows[option];
        if( !picker.corpse ) {
            picker.corpse = picked;
            picker.page = 0;
        } else {
            auto it = std::find_if( picker.selected.begin(), picker.selected.end(), [&]( const auto &dest ) {
                return dest.same_target( picked );
            } );
            if( it == picker.selected.end() ) {
                picker.selected.push_back( picked );
            } else {
                picker.selected.erase( it );
            }
        }
    } else {
        return false;
    }
    ++offer.revision;
    offer.expires = std::chrono::steady_clock::now() + std::chrono::seconds( 60 );
    return refresh_extraction( who, here, bio, offer );
}

std::shared_ptr<implant_target_offer> offer_implant_sites( avatar &who, map &here, bionic &bio,
        std::uint64_t revision )
{
    if( ( !realtime::targeted_implant( bio ) && !realtime::water_extractor( bio ) ) ||
         !who.getID().is_valid() || !who.realtime_entity_id() ||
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
    if( realtime::water_extractor( bio ) ) {
        offer->water.emplace();
        offer->expires = std::chrono::steady_clock::now() + std::chrono::seconds( 60 );
        return refresh_extraction( who, here, bio, *offer ) ? offer : nullptr;
    }
    for( const auto &tile : here.points_in_radius( who.pos_bub( here ), 1 ) ) {
        const auto pos = here.get_abs( tile );
        if( !realtime::implant_targetable( who, here, bio, pos ) || !guest_sees_tile( who, pos ) ||
            realtime::guest_at( pos ) ) {
            continue;
        }
        const auto *occupant = get_creature_tracker().creature_at( pos );
        const auto name = occupant ? occupant->disp_name() : here.name( tile );
        auto label = string_format( "%s (%+d, %+d)", name, pos.x() - offer->origin.x(),
                                    pos.y() - offer->origin.y() );
        if( label.size() <= 512 ) {
            offer->sites.push_back( { pos, here.ter( tile ).id(), here.furn( tile ).id(),
                                      realtime::storage_revision( here, tile ), occupant ? occupant->realtime_entity_id() : 0,
                                      std::move( label ) } );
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
    const auto *occupant = get_creature_tracker().creature_at( site.position );
    return ( occupant ? occupant->realtime_entity_id() : 0 ) == site.occupant &&
           here.ter( tile ).id() == site.terrain && here.furn( tile ).id() == site.furniture &&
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

} // namespace

void inventory_session::join_survey( const std::set<tripoint_abs_omt> &surveyed )
{
    shared_map = true;
    // Migrate older personal maps on first admission. Never create a region
    // merely because a coordinate was present in a character's memory file.
    for( const auto &pos : surveyed ) {
        if( overmap_buffer.ter_existing( pos ) != oter_id() ) {
            overmap_buffer.set_seen( pos, om_vision_level::full );
        }
    }
}

void inventory_session::share_sight( avatar &viewer )
{
    if( !shared_map || viewer.is_dead_state() || viewer.in_sleep_state() || viewer.is_blind() ) {
        return;
    }
    const auto origin = viewer.pos_abs_omt();
    const int range = viewer.overmap_modified_sight_range( g->light_level( viewer.posz() ) );
    if( origin != last_sight || range != last_range ) {
        if( last_sight && last_sight->z() != origin.z() && viewer.maybe_get_value( "fp3d_auto_stairs" ) ) {
            mark_vertical_connections( origin, last_sight->z(), [&]( const tripoint_abs_omt &pos ) {
                return markers.count( pos ) || viewer.maybe_get_value( marker_key( pos ) );
            }, [&]( const tripoint_abs_omt &pos, const std::string &note ) {
                viewer.set_value( marker_key( pos ), note );
                markers[pos] = fp3d_map::marker_color( note );
            } );
        }
        reveal_overmap_sight( origin, range );
        last_sight = origin;
        last_range = range;
    }
}

static om_vision_level map_vision( bool shared, const std::set<tripoint_abs_omt> &surveyed,
                                   const tripoint_abs_omt &pos )
{
    if( surveyed.count( pos ) ) {
        return om_vision_level::full;
    }
    return shared ? overmap_buffer.seen( pos ) : om_vision_level::unseen;
}

static std::string extra_key( const tripoint_abs_omt &pos )
{
    return "fp3d_found_extra_" + pos.to_string_writable();
}

static int rule_color( const avatar &viewer, const map_extra_id &id )
{
    if( const auto *value = viewer.maybe_get_value( "fp3d_extra_rule_" + id.str() ) ) {
        return std::clamp( static_cast<int>( value->dbl() ), -1, fp3d_map::marker_palette_size - 1 );
    }
    return fp3d_map::marker_color_index( get_note_string_from_color( id->color ) + ";X:" );
}

static std::string rule_symbol( const avatar &viewer, const map_extra_id &id )
{
    const auto *saved = viewer.maybe_get_value( "fp3d_extra_symbol_" + id.str() );
    const std::string glyph = saved ? saved->str() : id->get_symbol();
    return fp3d_map::valid_marker_symbol( glyph ) ? glyph : "X";
}

static std::string personal_note( const inventory_session &session, const avatar &viewer,
                                  const tripoint_abs_omt &pos )
{
    if( const auto *note = viewer.maybe_get_value( marker_key( pos ) ) ) {
        return note->str();
    }
    const auto found = session.discoveries.find( pos );
    if( found == session.discoveries.end() || !viewer.maybe_get_value( "fp3d_auto_extras" ) ||
        viewer.maybe_get_value( "fp3d_hide_" + extra_key( pos ) ) ) {
        return {};
    }
    const auto &id = found->second;
    const int tint = rule_color( viewer, id );
    if( tint < 0 ) {
        return {};
    }
    std::string text = fp3d_map::format_marker( remove_color_tags( id->name() + " · " + id->description() ), tint );
    text.replace( text.find( "X:" ), 1, rule_symbol( viewer, id ) );
    if( text.size() > 512 ) {
        size_t end = 509;
        while( ( static_cast<unsigned char>( text[end] ) & 0xc0 ) == 0x80 ) {
            --end;
        }
        text.resize( end );
        text += "...";
    }
    return text;
}

static void refresh_marker( inventory_session &session, const avatar &viewer, const tripoint_abs_omt &pos )
{
    const auto note = personal_note( session, viewer, pos );
    if( note.empty() ) {
        session.markers.erase( pos );
    } else {
        session.markers[pos] = fp3d_map::marker_color( note );
    }
}

void inventory_session::discover_extra( avatar &viewer, const tripoint_abs_omt &pos )
{
    // This hook only receives live visible tiles, never map-book reveals or teammates' memories.
    if( shared_map && overmap_buffer.ter_existing( pos ) != oter_id() ) {
        overmap_buffer.set_seen( pos, om_vision_level::full );
    }
    const auto &id = overmap_buffer.extra( pos );
    if( id.is_valid() && !id.is_null() && id->autonote && !discoveries.count( pos ) ) {
        discoveries.emplace( pos, id );
        viewer.set_value( extra_key( pos ), id.str() );
        refresh_marker( *this, viewer, pos );
    }
}

void inventory_snapshot::set_note_rule( const std::string &id, int color,
                                        const std::optional<std::string> &symbol )
{
    if( !pending.empty() || ( !id.empty() && id != "@stairs" && !note_rules.count( id ) ) ) {
        return;
    }
    std::ostringstream buffer;
    JsonOut out( buffer );
    out.start_object();
    out.member( "verb", "note_rule" );
    if( symbol ) {
        out.member( "symbol", *symbol );
    }
    out.member( "revision", revision );
    out.member( "id", id );
    out.member( "color", color );
    out.end_object();
    pending = buffer.str();
}

static bool change_note_rule( inventory_session &session, avatar &viewer, const JsonObject &obj )
{
    const auto id = obj.get_string( "id" );
    const int tint = obj.get_int( "color" );
    if( !session.revision || obj.get_member( "revision" ).get_uint64() != session.revision ||
        session.panel_actor != viewer.getID().get_value() ) {
        return false;
    }
    if( id == "@stairs" ) {
        if( tint == 1 ) {
            viewer.set_value( "fp3d_auto_stairs", "1" );
        } else if( tint == 0 ) {
            viewer.remove_value( "fp3d_auto_stairs" );
        } else {
            return false;
        }
        return true;
    }
    if( id.empty() ) {
        if( tint == 1 ) {
            viewer.set_value( "fp3d_auto_extras", "1" );
        } else if( tint == 0 ) {
            viewer.remove_value( "fp3d_auto_extras" );
        } else {
            return false;
        }
    } else {
        if( tint < -1 || tint >= fp3d_map::marker_palette_size ||
            std::none_of( session.discoveries.begin(), session.discoveries.end(), [&]( const auto &entry ) {
                return entry.second.str() == id;
            } ) ) {
            return false;
        }
        if( obj.has_member( "symbol" ) ) {
            const auto glyph = obj.get_string( "symbol" );
            if( glyph.empty() ) {
                viewer.remove_value( "fp3d_extra_symbol_" + id );
            } else if( fp3d_map::valid_marker_symbol( glyph ) ) {
                viewer.set_value( "fp3d_extra_symbol_" + id, glyph );
            } else {
                return false;
            }
        }
        viewer.set_value( "fp3d_extra_rule_" + id, tint );
    }
    for( const auto &[pos, type] : session.discoveries ) {
        if( id.empty() || type.str() == id ) {
            refresh_marker( session, viewer, pos );
        }
    }
    return true;
}

namespace
{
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
static void write_atlas( JsonOut &out, const inventory_session &session, const avatar &viewer,
                         const std::set<tripoint_abs_omt> &surveyed,
                         const tripoint_abs_omt &center, int radius, int offset,
                         std::optional<tripoint_abs_omt> overlap = std::nullopt )
{
    const int width = 2 * radius + 1;
    int rows = 0;
    size_t bytes = 0;
    const std::set<tripoint_abs_omt> route( viewer.omt_path.begin(), viewer.omt_path.end() );
    if( session.shared_map ) {
        out.member( "survey", overmap_sight_revision() );
    }
    out.member( "atlas" );
    out.start_array();
    while( offset < atlas_count( radius ) && rows < 512 && bytes < 48000 ) {
        const auto p = center + tripoint_rel_omt( offset % width - radius, offset / width - radius, 0 );
        ++offset;
        if( overlap && square_dist( *overlap, p ) <= radius ) {
            continue;
        }
        const auto vision = map_vision( session.shared_map, surveyed, p );
        if( vision == om_vision_level::unseen ) {
            continue;
        }
        const auto terrain = overmap_buffer.ter_existing( p );
        if( terrain == oter_id() ) {
            continue;
        }
        const std::string note = personal_note( session, viewer, p );
        out.start_array();
        out.write( p );
        out.write( terrain.id().str() );
        out.write( note );
        const auto vehicles = fp3d_map::tracked_vehicles( p );
        if( !vehicles.empty() ) {
            out.write( route.count( p ) != 0 );
            out.write( static_cast<int>( vision ) );
            out.write( vehicles );
            bytes += vehicles.size() * 6;
        } else if( vision != om_vision_level::full ) {
            out.write( route.count( p ) != 0 );
            out.write( static_cast<int>( vision ) );
        } else if( route.count( p ) ) {
            out.write( true );
        }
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
    if( loc.where() == item_location::type::map ) {
        const vehicle *car = realtime::passenger_vehicle( here, viewer );
        const auto part = here.veh_at( loc.pos_bub( here ) );
        // Revalidate on each request. A moving car must not keep access to a
        // stationary pile through a stale inventory snapshot.
        return car && part && &part->vehicle() == car && realtime::vehicle_stationary_for_work( *car ) &&
               fp3d_inventory::accessible( loc, viewer, here );
    }
    return loc.held_by( viewer );
}

bool transfer( avatar &viewer, map &here, item_location loc, bool pickup, int quantity,
               bool allow_wield = true, const fp3d_inventory::placement_tile *destination = nullptr )
{
    // A held open can may be put at the player's feet. Inserting it into
    // another container still requires the normal no-spill check.
    const bool direct_drop = !pickup && ( !destination || !destination->cargo ) &&
                             loc && viewer.is_wielding( *loc );
    if( !loc || !fp3d_inventory::accessible( loc, viewer, here ) ||
        !reachable_aboard( viewer, here, loc ) ||
        !loc->is_owned_by( viewer, true ) ||
        ( realtime::would_spill_on_stow( *loc ) && !direct_drop ) ||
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
        if( held && !destination && viewer.is_worn( *loc ) ) {
            const auto feet = viewer.pos_bub( here );
            if( partial || !viewer.can_takeoff( *loc ).success() || !viewer.can_drop( *loc ).success() ||
                !here.can_put_items( feet ) || !here.can_put_items_ter_furn( feet ) ) {
                return false;
            }
            // Use the native takeoff hooks and keep the contents together.
            // A takeoff effect can consume the item before it reaches the list.
            std::list<item> removed;
            if( !viewer.takeoff( loc, &removed ) ) {
                return false;
            }
            for( auto &piece : removed ) {
                if( here.add_item_or_charges( feet, piece ).is_null() ) {
                    viewer.i_add_or_drop( piece );
                }
            }
            viewer.invalidate_weight_carried_cache();
            return true;
        }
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
    const bool barrel = here.furn( tile )->has_examine( iexamine::keg ) &&
                        here.furn( tile )->keg_capacity > 0_ml && here.accessible_items( tile );
    if( here.veh_at( tile ) || ( !barrel && ( here.i_at( tile ).size() != 1 ||
            !realtime::vat_allows_draw( here, tile, here.i_at( tile ).only_item() ) ) ) ) {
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

// A pump dispenses only the first real liquid paid into it. Bind the stack
// and its quantity to this menu so two visitors cannot reuse a quote.
static std::optional<inventory_session::keg_offer> focused_pump( avatar &viewer, map &here,
        const std::optional<tripoint_abs_ms> &focus )
{
    if( !focus || !here.inbounds( *focus ) || viewer.posz() != focus->z() ||
        square_dist( viewer.pos_abs(), *focus ) > 1 ) {
        return std::nullopt;
    }
    const auto tile = here.get_bub( *focus );
    if( !( here.has_furn( tile ) ? here.furn( tile )->has_examine( iexamine::gaspump ) :
           here.ter( tile )->has_examine( iexamine::gaspump ) ) ||
        here.veh_at( tile ) || !guest_sees_tile( viewer, *focus ) ||
        !realtime::can_reach_door( viewer, here, *focus ) ) {
        return std::nullopt;
    }
    const auto fixture = here.ter( tile ).id().str() + "/" + here.furn( tile ).id().str();
    for( item &liquid : here.i_at( tile ) ) {
        if( liquid.made_of( phase_id::LIQUID ) ) {
            if( liquid.charges > 0 && !liquid.has_infinite_charges() && liquid.is_owned_by( viewer, true ) ) {
                return inventory_session::keg_offer{ item_location( map_cursor( tile ), &liquid ),
                                                    liquid.charges, fixture };
            }
            break;
        }
    }
    return inventory_session::keg_offer{ {}, 0, fixture };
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
    if( here.veh_at( tile ) || ( !here.accessible_items( tile ) &&
                                 ( !keg || !keg->liquid || !realtime::vat_allows_draw( here, tile, *keg->liquid ) ) ) ) {
        return 0;
    }
    liquid_dest_opt target;
    target.dest_opt = LD_ITEM;
    target.item_loc = container;
    if( keg || here.furn( tile )->has_examine( iexamine::keg ) ) {
        return keg && keg->liquid ?
               realtime::prepare_map_transfer( draft, viewer, here, tile, *keg->liquid, target ) : 0;
    }
    // Finite sources (e.g. toilet tanks) contain a real stack. Bind that
    // stack in the measured job so a second visitor cannot draw it twice.
    if( here.furn( tile )->has_examine( iexamine::finite_water_source ) ||
        here.ter( tile )->has_examine( iexamine::finite_water_source ) ) {
        for( const auto &supply : here.i_at( tile ) ) {
            if( supply.made_of( phase_id::LIQUID ) && !supply.has_infinite_charges() ) {
                return realtime::prepare_map_transfer( draft, viewer, here, tile, supply, target );
            }
        }
        return 0;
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
static const iuse_transform *light_switch_target( const avatar &viewer, const item_location &loc )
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
    return back && back->target == loc->typeId() && back->active == loc->active ? next : nullptr;
}

static const iuse_transform *light_switch( const avatar &viewer, map &here, const item_location &loc )
{
    const auto *next = light_switch_target( viewer, loc );
    return next && loc->ammo_sufficient( &viewer, "transform" ) &&
           next->can_use( viewer, *loc, &here, loc.pos_bub( here ) ).success() ? next : nullptr;
}

// Wielded, reversible mechanical transformations (e.g. telescoping batons).
// Do not resize items inside pockets or invoke delayed or powered actors.
static const iuse_transform *timed_throwable( const avatar &viewer, const item_location &loc )
{
    if( !modern_throw::ready( loc ) || !loc.held_by( viewer ) || !loc->is_owned_by( viewer, true ) ||
        loc->active || loc->is_broken() || !loc->realtime_item_id ) {
        return nullptr;
    }
    const auto *method = loc->type->get_use( "transform" );
    const auto *act = method ? dynamic_cast<const iuse_transform *>( method->get_actor_ptr() ) : nullptr;
    return act && typeid( *act ) == typeid( iuse_transform ) && act->target.is_valid() &&
           ( ( act->target_timer > 0_seconds && loc->has_flag( flag_BOMB ) ) ||
             ( loc->typeId().str() == "molotov" && act->target.str() == "molotov_lit" ) ) ? act : nullptr;
}

static const iuse_transform *mechanical_switch( const avatar &viewer, map &here,
        const item_location &loc )
{
    const bool garment = loc && loc->is_armor() && ( viewer.is_worn( *loc ) || viewer.is_wielding( *loc ) );
    if( !loc || !loc->realtime_item_id || loc->active || loc->is_broken() ||
        ( !garment && !viewer.is_wielding( *loc ) ) || !loc->is_owned_by( viewer, true ) || !loc->empty() ) {
        return nullptr;
    }
    const auto plain = [garment]( const itype &type ) -> const iuse_transform * {
        const auto *method = type.get_use( "transform" );
        const auto *actor = method ? method->get_actor_ptr() : nullptr;
        if( !actor || typeid( *actor ) != typeid( iuse_transform ) || type.gun ||
            ( garment ? !type.armor : ( type.tool || type.armor ) ) || type.comestible || type.count_by_charges() ) {
            return nullptr;
        }
        const auto *act = static_cast<const iuse_transform *>( actor );
        return !act->active && act->target_group.is_empty() && act->container.is_empty() &&
               !act->need_fire && act->target_timer == 0_seconds && act->ammo_qty < 0 &&
               act->random_ammo_qty.empty() && act->target.is_valid() && act->target != type.id ? act : nullptr;
    };
    const auto *next = plain( *loc->type );
    if( !next || !next->can_use( viewer, *loc, &here, loc.pos_bub( here ) ).success() ) {
        return nullptr;
    }
    // Garments can cycle through multiple wearing positions (loose scarf,
    // head wrap, mouth). Check each link, without executing any intermediate use.
    std::set<itype_id> visited;
    auto candidate = next->target;
    while( candidate != loc->typeId() ) {
        if( !visited.insert( candidate ).second || ( !garment && visited.size() > 1 ) ) {
            return nullptr;
        }
        const auto *step = plain( *candidate );
        if( !step ) {
            return nullptr;
        }
        candidate = step->target;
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

// Native activation casts every effect at the item's location. Validate the
// entire sequence before spending any charges or running the first effect.
static std::string relic_problem( avatar &viewer, map &here, const item_location &loc )
{
    if( !loc || !loc->has_relic_activation() || !loc.held_by( viewer ) ||
        loc.pos_abs() != viewer.pos_abs() || &here != &get_map() ||
        realtime::guest_at( viewer.pos_abs() ) != &viewer ||
        get_creature_tracker().creature_at<Character>( viewer.pos_bub( here ) ) != &viewer ) {
        return fp3d_ui::text( "Carry the relic before activating it.", "请先随身携带这件遗物。" );
    }
    if( loc->is_broken() || ( loc->is_tool() && !loc->type->has_use() ) ||
        viewer.has_effect( efftype_id( "incorporeal" ) ) ||
        ( loc->is_comestible() && loc->is_frozen_liquid() ) ||
        ( loc->wetness && loc->has_flag( flag_WATER_BREAK_ACTIVE ) ) ||
        ( loc.has_parent() && loc.parent_pocket() && loc.parent_pocket()->will_spill() ) ) {
        return fp3d_ui::text( "The relic cannot be used in its current state.", "遗物当前状态无法使用。" );
    }
    const relic &artifact = *loc->relic_data;
    if( artifact.charges_per_use() > artifact.charges() ) {
        return fp3d_ui::text( "Not enough relic charges.", "遗物充能不足。" );
    }
    const scoped_rng_restore preserve;
    for( const fake_spell &entry : artifact.activation_effects() ) {
        if( !entry.id.is_valid() || !realtime::peer_self_spell( spell( entry.id ) ) ||
            entry.get_spell( viewer, entry.level ).aoe( viewer ) > 0 ) {
            return fp3d_ui::text( "This relic has an effect that needs separate targeting or scripting.",
                                  "这件遗物含有需要单独选取目标或执行特殊脚本的效果。" );
        }
    }
    return {};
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

static int corpse_actions( avatar &viewer, const item_location &loc,
                           std::vector<std::string> *preview = nullptr )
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
           ( realtime::butchery_options( viewer, *loc, preview ) * detail::butcher );
}

static std::shared_ptr<deployment_offer> offer_deployment( avatar &who, map &here,
        const item_location &source, const std::string &method )
{
    if( !get_creature_tracker().continuous_projection() || who.in_vehicle || who.is_mounted() ||
        realtime::guest_at( who.pos_abs() ) != &who || !source || !source->is_owned_by( who, true ) ||
        !realtime_transfer_reachable( source, who ) ) {
        return {};
    }
    fp3d_inventory::operation action;
    action.kind = fp3d_inventory::operation_kind::use;
    action.items.emplace_back( source, 1 );
    action.use_method = method;
    if( !fp3d_inventory::is_deployment( action ) ) {
        return {};
    }
    auto offer = std::make_shared<deployment_offer>();
    offer->owner = who.getID();
    offer->entity = who.realtime_entity_id();
    offer->origin = who.pos_abs();
    offer->source = source;
    offer->source_position = source.pos_abs();
    offer->source_type = source->typeId();
    offer->heading = method == "deploy_appliance" && realtime::deployment_needs_heading( source );
    for( const auto &tile : here.points_in_radius( who.pos_bub( here ), 1 ) ) {
        const auto pos = here.get_abs( tile );
        // Like the host, deploy nearby floor items in place. Carried items
        // and those underfoot use the adjacent-tile picker.
        if( !here.inbounds( tile ) || pos == who.pos_abs() || pos.z() != who.posz() ||
            ( source.pos_abs() != who.pos_abs() && source.pos_abs() != pos ) ||
            !guest_sees_tile( who, pos ) ) {
            continue;
        }
        const auto label = string_format( "%s (%+d, %+d)", direction_name( direction_from( ( pos - offer->origin ).xy().raw() ) ),
                                          pos.x() - offer->origin.x(), pos.y() - offer->origin.y() );
        offer->sites.push_back( { pos, fp3d_inventory::pickup_site( here, tile, false ),
                                  realtime::deployment_fall( here, tile ), label } );
    }
    return offer->sites.empty() ? nullptr : offer;
}

static bool deploy_item( avatar &who, map &here, const item_location &loc,
                         const deployment_offer &offer, const std::string &method, int slot,
                         int fall, int heading, std::string &feedback )
{
    if( !get_creature_tracker().continuous_projection() || slot < 0 ||
        static_cast<size_t>( slot ) >= offer.sites.size() || offer.owner != who.getID() ||
        offer.entity != who.realtime_entity_id() || offer.origin != who.pos_abs() ||
        realtime::guest_at( who.pos_abs() ) != &who || loc != offer.source ||
        loc.pos_abs() != offer.source_position || loc->typeId() != offer.source_type ||
        !realtime_transfer_reachable( loc, who ) ||
        ( offer.heading ? heading < 0 || heading >= 360 : heading != -1 ) ) {
        return false;
    }
    const auto &site = offer.sites[slot];
    if( fall != site.fall || !here.inbounds( site.position ) || !guest_sees_tile( who, site.position ) ||
        !site.ground.matches( here ) || realtime::guest_at( site.position ) ||
        here.veh_at( here.get_bub( site.position ) ) ) {
        return false;
    }
    return realtime::deploy_selected( who, here, loc, method, here.get_bub( site.position ), fall,
                                      offer.heading ? std::optional<int>( heading ) : std::nullopt, feedback );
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
        const item_location &target, bool materials, const std::string *action = nullptr )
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
        if( action && ( entry.first != *action || !entry.second.can_call( viewer, *kit, kit.pos_bub( get_map() ) ).success() ||
                       !kit->ammo_sufficient( &viewer, entry.first ) ) ) {
            continue;
        }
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

static bool begin_repair( avatar &viewer, const repair_item_actor &method, const item_location &kit,
                          const item_location &loc, bool repeat )
{
    realtime::start_single_repair( viewer, method, kit, loc );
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

constexpr size_t repair_page_length = 32;

static std::shared_ptr<repair_offer> offer_repairs( avatar &viewer, map &here,
        const fp3d_inventory::model &view, const item_location &source, bool from_tool, int page )
{
    const scoped_rng_restore preserve;
    auto result = std::make_shared<repair_offer>();
    result->source = source;
    result->from_tool = from_tool;
    result->page = page;
    size_t skip = static_cast<size_t>( page ) * repair_page_length;
    for( const auto &entry : view.entries ) {
        auto tool = from_tool ? source : entry.location;
        auto target = from_tool ? entry.location : source;
        if( !tool || !target || target->damage() <= 0 || !target.held_by( viewer ) ||
            tool->type->use_methods.empty() || !reachable_aboard( viewer, here, tool ) ||
            !fp3d_inventory::accessible( tool, viewer, here ) ) {
            continue;
        }
        for( const auto &[action, use] : tool->type->use_methods ) {
            const auto *method = dynamic_cast<const repair_item_actor *>( use.get_actor_ptr() );
            if( !method || !repair_method( viewer, tool, target, false, &action ) ||
                !admission_server::identify_item( *tool ) || !tool->realtime_item_id ||
                !admission_server::identify_item( *target ) || !target->realtime_item_id ) {
                continue;
            }
            if( skip ) {
                --skip;
                continue;
            }
            if( result->rows.size() == repair_page_length ) {
                result->more = true;
                return result;
            }
            auto name = entry.name + " · " + remove_color_tags( use.get_name() );
            if( !from_tool && entry.nearby ) {
                name += fp3d_ui::text( " (nearby)", "（附近）" );
            }
            if( name.size() > 512 ) {
                name = utf8_wrapper( name ).substr( 0, 127 ).str() + "…";
            }
            result->rows.push_back( { tool, target, tool->realtime_item_id, target->realtime_item_id,
                                       action, name, target->damage(), repeat_mending( viewer, target, *method ),
                                       method->can_repair_target( viewer, *target, false, true ) } );
        }
    }
    return result;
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
                            std::vector<std::string> &labels, size_t limit,
                            const std::optional<recipe_id> &only = std::nullopt )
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
        if( only && r->ident() != *only ) {
            continue;
        }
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
            if( options.size() >= limit ) {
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

// Only individual files with the same operation and endpoint can be combined.
// Scanning has a single endpoint (the reader) and one source per book.
static std::vector<int> document_groups( const std::vector<inventory_session::document_offer> &rows )
{
    std::vector<int> groups( rows.size() );
    for( size_t i = 0; i < rows.size(); ++i ) {
        const auto &row = rows[i];
        if( row.recipe || !row.batch.empty() || row.action == EF_READ || row.action == EF_BROWSE ||
            !row.other || ( row.action && !row.file ) ) {
            continue;
        }
        groups[i] = static_cast<int>( i + 1 );
        for( size_t j = 0; j < i; ++j ) {
            if( groups[j] && row.action == rows[j].action && ( !row.action || row.other == rows[j].other ) ) {
                groups[i] = groups[j];
                break;
            }
        }
    }
    return groups;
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
               realtime::start_reading( viewer, book, reader, offer.goal );
    }
    if( offer.recipe ) {
        viewer.invalidate_crafting_inventory();
        std::vector<inventory_session::document_offer> current;
        std::vector<std::string> labels;
        binder_options( viewer, reader, current, labels, std::numeric_limits<size_t>::max(), offer.recipe );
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
                                       const std::vector<item_location> &items, int page, bool &more )
{
    more = false;
    std::vector<heat_offer> result;
    size_t skip = static_cast<size_t>( page ) * inventory_snapshot::heater_page_size;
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
        if( more || !kinds ) {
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
            if( skip ) {
                --skip;
                return;
            }
            if( result.size() == inventory_snapshot::heater_page_size ) {
                more = true;
                return;
            }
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
        if( more ) {
            break;
        }
        if( !vessel || vessel->is_broken() ||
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

static void write_heaters( JsonOut &out, const std::vector<heat_offer> &offers, bool more )
{
    out.member( "more_heaters", more );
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
}

static bool read_heater_rows( const JsonObject &obj,
                              std::vector<inventory_snapshot::heating_option> &rows )
{
    for( const JsonArray row : obj.get_array( "heaters" ) ) {
        if( rows.size() >= inventory_snapshot::heater_page_size || row.size() != 6 ||
            row.get_string( 0 ).empty() || row.get_string( 0 ).size() > 512 ||
            row.get_string( 1 ).empty() || row.get_string( 1 ).size() > 1024 ||
            row.get_int( 2 ) < 1 || row.get_int( 2 ) > 3 || row.get_int( 3 ) < 0 ||
            row.get_int( 4 ) < 0 || row.get_int( 5 ) < row.get_int( 4 ) ) {
            return false;
        }
        rows.push_back( { row.get_string( 0 ), row.get_string( 1 ), row.get_int( 2 ),
                          row.get_int( 3 ), row.get_int( 4 ), row.get_int( 5 ) } );
    }
    return true;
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
                           const item_location &output, int page )
{
    if( page < 0 ) {
        return false;
    }
    bool more = false;
    const auto choices = kitchen( who, here, items, page, more );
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

static bool pickup_setting( avatar &viewer, inventory_session &session, const JsonObject &obj,
                            int slot, const item_location &loc = {} )
{
    using rules = auto_pickup::guest_rules;
    rules policy( viewer );
    constexpr size_t limit = inventory_snapshot::pickup_page_size;
    if( !get_creature_tracker().continuous_projection() || obj.get_int( "flags" ) != policy.flags ||
        obj.get_int( "page", 0 ) != static_cast<int>( session.pickup_page ) ) {
        return false;
    }
    const size_t first = session.pickup_page * limit;
    if( slot == 18 || slot == 19 ) {
        if( slot == 18 && first > 0 ) {
            --session.pickup_page;
        } else if( slot == 19 && first + limit < policy.patterns.size() ) {
            ++session.pickup_page;
        } else {
            return false;
        }
        return true;
    }
    if( slot == 0 ) {
        if( !loc || !loc->realtime_item_id ||
            obj.get_member( "item" ).get_uint64() != loc->realtime_item_id ||
            obj.get_bool( "included" ) != policy.includes( *loc ) ) {
            return false;
        }
        const bool add = !policy.includes( *loc );
        rules::set_item( viewer, *loc, add );
        if( add ) {
            policy.flags |= rules::enabled;
        }
    } else if( slot == rules::enabled || slot == rules::adjacent ||
               slot == rules::owned || slot == rules::safe ) {
        policy.flags ^= slot;
    } else if( slot == 16 || slot == 17 ) {
        if( !policy.append( ( slot == 16 ? "+" : "-" ) + obj.get_string( "pattern" ) ) ) {
            return false;
        }
        session.pickup_page = ( policy.patterns.size() - 1 ) / limit;
        if( slot == 16 ) {
            policy.flags |= rules::enabled;
        }
    } else if( slot == 20 ) {
        policy.weight = std::clamp( obj.get_int( "max_weight" ), 0, 100 );
        policy.volume = std::clamp( obj.get_int( "max_volume" ), 0, 100 );
    } else if( slot >= 32 && slot < 32 + inventory_snapshot::pickup_page_size ) {
        const size_t pos = first + ( slot - 32 );
        if( pos >= policy.patterns.size() || obj.get_string( "pattern" ) != policy.patterns[pos] ) {
            return false;
        }
        const int move = obj.get_int( "move", 0 );
        if( move == 0 ) {
            policy.patterns.erase( policy.patterns.begin() + pos );
        } else if( ( move == -1 && pos > 0 ) || ( move == 1 && pos + 1 < policy.patterns.size() ) ) {
            const size_t other = move < 0 ? pos - 1 : pos + 1;
            std::swap( policy.patterns[pos], policy.patterns[other] );
            session.pickup_page = other / limit;
        } else {
            return false;
        }
    } else {
        return false;
    }
    policy.save( viewer );
    return true;
}

static bool valid_bench( avatar &viewer, map &here, const inventory_session &session )
{
    return !session.workbench.empty() && session.focus && here.inbounds( *session.focus ) &&
           session.workbench == realtime::workbench_key( viewer, here, here.get_bub( *session.focus ) );
}

static computer *nearby_terminal( avatar &viewer, map &here, const std::optional<tripoint_abs_ms> &site )
{
    if( !site || !here.inbounds( *site ) || site->z() != viewer.posz() ||
        square_dist( *site, viewer.pos_abs() ) > 1 || viewer.is_blind() ||
        viewer.has_trait( trait_id( "ILLITERATE" ) ) || !guest_sees_tile( viewer, *site ) ||
        ( viewer.has_flag( json_character_flag( "HYPEROPIC" ) ) &&
          !viewer.worn_with_flag( flag_id( "FIX_FARSIGHT" ) ) &&
          !viewer.has_effect( efftype_id( "contacts" ) ) &&
          !viewer.has_effect( efftype_id( "transition_contacts" ) ) &&
          !viewer.has_flag( json_character_flag( "ENHANCED_VISION" ) ) ) ) {
        return nullptr;
    }
    const auto tile = here.get_bub( *site );
    return here.has_flag( ter_furn_flag::TFLAG_CONSOLE, tile ) ? here.computer_at( tile ) : nullptr;
}

bool apply( avatar &viewer, map &here, const JsonObject &obj, inventory_session &session,
            std::string &feedback, std::string &description, std::uint64_t &use_item,
            std::optional<fp3d_inventory::pickup_source_key> &placement_focus, int &turn )
{
    int index = obj.get_int( "index", -1 );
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
        viewer.in_sleep_state() || viewer.is_dead_state() ) {
        return false;
    }
    if( verb == "inspect_page" ) {
        const auto &book = session.inspection;
        if( !book || book->viewer != viewer.getID() || ( slot != -1 && slot != 1 ) ||
            book->page + slot < 0 || static_cast<size_t>( book->page + slot ) >= book->starts.size() ||
            !fp3d_inventory::inspectable( book->source, viewer, here ) ||
            !reachable_aboard( viewer, here, book->source ) ) {
            return false;
        }
        book->page += slot;
        description = book->read();
        return true;
    }
    // Only single-target verbs without secondary menu indices can follow a
    // refresh. Page changes and completed actions invalidate the whole offer.
    const bool direct = verb == "wear" || verb == "takeoff" || verb == "pulp" ||
                        verb == "butcher" || verb == "consume" || verb == "drop" ||
                        verb == "wield" || verb == "stow" || verb == "use_options";
    std::vector<std::uint64_t> pickup_ids;
    if( obj.has_member( "pickup_ids" ) && !obj.read( "pickup_ids", pickup_ids ) ) {
        return false;
    }
    if( item_revision != session.item_revision ) {
        const bool single = verb == "pickup" || direct;
        if( direct ) {
            if( !obj.has_member( "row_id" ) || !batch.empty() || !pickup_ids.empty() ||
                ( verb == "butcher" && obj.get_int( "consent", 0 ) != 0 ) ) {
                return false;
            }
            pickup_ids.push_back( obj.get_member( "row_id" ).get_uint64() );
        }
        if( item_revision > session.item_revision || ( !single && verb != "pickup_many" ) ||
            pickup_ids.empty() || pickup_ids.size() > 2048 ||
            pickup_ids.size() != ( single ? 1 : batch.size() ) ) {
            return false;
        }
        std::map<std::uint64_t, int> rows;
        for( size_t i = 0; i < session.items.size(); ++i ) {
            const auto &source = session.items[i];
            if( source && source->realtime_item_id &&
                !rows.emplace( source->realtime_item_id, static_cast<int>( i ) ).second ) {
                rows[source->realtime_item_id] = -1;
            }
        }
        for( size_t i = 0; i < pickup_ids.size(); ++i ) {
            const auto found = rows.find( pickup_ids[i] );
            if( found == rows.end() || found->second < 0 ) {
                feedback = fp3d_ui::text( "The selected item is no longer nearby.", "所选物品已不在附近。" );
                return false;
            }
            ( single ? index : batch[i] ) = found->second;
        }
    }
    if( verb == "pickup_setting" ) {
        return pickup_setting( viewer, session, obj, slot );
    }
    if( verb == "inventory_page" ) {
        if( session.panel_actor != viewer.getID().get_value() ||
            !( ( slot == 1 && session.next_offset ) || ( slot == -1 && !session.item_offsets.empty() ) ) ) {
            return false;
        }
        std::map<std::uint64_t, item_location> keep;
        for( int row : batch ) {
            if( row < 0 || static_cast<size_t>( row ) >= session.items.size() ) {
                return false;
            }
            const auto &source = session.items[row];
            if( !source || !source->realtime_item_id ||
                !keep.emplace( source->realtime_item_id, source ).second ) {
                return false;
            }
        }
        session.page_selection = std::move( keep );
        // Commit the turn only after recapturing the destination and its enclosing pockets.
        turn = slot;
        session.action_source = item_location();
        session.study_page = 0;
        session.pour_page = 0;
        session.document_reader = item_location();
        session.document_page = 0;
        return true;
    }
    if( verb != "inspect" && ( viewer.activity || viewer.is_mounted() || viewer.controlling_vehicle ) ) {
        return false;
    }
    if( verb == "terminal" ) {
        auto *terminal = nearby_terminal( viewer, here, session.focus );
        if( !terminal || viewer.pos_abs() != session.menu_origin || &here != &get_map() ||
            terminal->name != obj.get_string( "terminal" ) ) {
            feedback = fp3d_ui::text( "Terminal unavailable.", "终端已不可用，请重新靠近。" );
            return false;
        }
        feedback = computer_session( *terminal, viewer ).visitor_command( slot, obj.get_string( "option" ) );
        return true;
    }
    if( verb == "drink_keg" ) {
        const auto keg = focused_keg( viewer, here, session.focus );
        return viewer.pos_abs() == session.menu_origin && keg && keg == session.keg &&
               can_drink_from_keg( *keg ) &&
               realtime::start_map_drink( viewer, here, here.get_bub( *session.focus ), keg->liquid );
    }
    if( verb == "pack_bench" ) {
        if( !valid_bench( viewer, here, session ) || viewer.pos_abs() != session.menu_origin ) {
            return false;
        }
        const auto tile = here.get_bub( *session.focus );
        const auto id = here.furn( tile )->deployed_item;
        if( here.veh_at( tile ) || !item::type_is_defined( id ) ||
            here.add_item_or_charges( tile, item( id, calendar::turn ) ).is_null() ) {
            return false;
        }
        here.furn_set( tile, furn_str_id::NULL_ID() );
        session.workbench.clear();
        feedback = fp3d_ui::text( "Workbench taken down.", "已收起工作台。" );
        return true;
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
    if( verb == "action_page" || verb == "pour_page" ) {
        const bool liquid = verb == "pour_page";
        int &page = liquid ? session.pour_page : session.study_page;
        const bool more = liquid ? session.more_pours : session.more_study;
        if( session.panel_actor != viewer.getID().get_value() || slot < -1 || slot > 1 ||
            !loc->realtime_item_id || obj.get_member( "item" ).get_uint64() != loc->realtime_item_id ||
            ( slot == 0 ? liquid || !session.deferred_actions.count( index ) :
              loc != session.action_source || ( slot > 0 ? !more : page <= 0 ) ) ) {
            return false;
        }
        session.action_source = loc;
        if( slot == 0 ) {
            session.study_page = 0;
            session.pour_page = 0;
        } else {
            page += slot;
        }
        session.reopen_actions = true;
        return true;
    }
    if( verb == "bench_resume" ) {
        if( !valid_bench( viewer, here, session ) ||
            !realtime::workbench_project( viewer, here, here.get_bub( *session.focus ), loc ) ) {
            return false;
        }
        return loc->typeId() == itype_id( "disassembly" ) ?
               fp3d_inventory::start_disassembly( viewer, here, loc, 0, shown_count ) :
               viewer.has_recipe( &loc->get_making() ) && fp3d_crafting::resume( viewer, loc );
    }
    if( verb == "pickup_rule" ) {
        return pickup_setting( viewer, session, obj, slot, loc );
    }
    if( verb == "inspect" ) {
        // Only the explicit, validated inspection consumes the first-read effect.
        // Rendering the list, previews and follow-up pages remains side-effect free.
        SNIPPET.examine( viewer, loc->snip_id );
        const scoped_rng_restore preserve;
        description = remove_color_tags( preview_item_info( *loc, viewer ) );
        session.inspection.reset();
        if( description.size() > inspection_pages::bytes ) {
            session.inspection = std::make_shared<inspection_pages>( loc, viewer, std::move( description ) );
            description = session.inspection->read();
        }
        return true;
    }
    if( !loc->is_owned_by( viewer, true ) ) {
        return false;
    }
    if( verb == "repair_tools" || verb == "repair_page" || verb == "repair_once" || verb == "repair_repeat" ) {
        if( !get_creature_tracker().continuous_projection() || session.panel_actor != viewer.getID().get_value() ||
            !loc->realtime_item_id || obj.get_member( "item" ).get_uint64() != loc->realtime_item_id ||
            viewer.pos_abs() != session.menu_origin ) {
            return false;
        }
        if( verb == "repair_tools" ) {
            if( !loc.held_by( viewer ) || loc->damage() <= 0 || loc->is_craft() ) {
                return false;
            }
            session.repairs = offer_repairs( viewer, here, current, loc, false, 0 );
            use_item = loc->realtime_item_id;
            return true;
        }
        auto old = std::move( session.repairs );
        if( !old || old->source != loc || obj.get_int( "page" ) != old->page ) {
            return false;
        }
        if( verb == "repair_page" ) {
            if( !( ( slot == 1 && old->more ) || ( slot == -1 && old->page > 0 ) ) ) {
                return false;
            }
            session.repairs = offer_repairs( viewer, here, current, loc, old->from_tool, old->page + slot );
            use_item = loc->realtime_item_id;
            return true;
        }
        if( slot < 0 || static_cast<size_t>( slot ) >= old->rows.size() ) {
            return false;
        }
        const auto &row = old->rows[slot];
        const bool repeat = verb == "repair_repeat";
        if( !row.tool || !row.target || row.tool->realtime_item_id != row.tool_id ||
            row.target->realtime_item_id != row.target_id || row.target->damage() != row.damage ||
            row.tool_id != obj.get_member( "kit" ).get_uint64() ||
            row.target_id != obj.get_member( "garment" ).get_uint64() ||
            !row.materials || ( repeat && !row.repeat ) ||
            !fp3d_inventory::accessible( row.tool, viewer, here ) ||
            !fp3d_inventory::accessible( row.target, viewer, here ) ||
            !reachable_aboard( viewer, here, row.tool ) ) {
            return false;
        }
        const auto *method = repair_method( viewer, row.tool, row.target, true, &row.method );
        return method && ( !repeat || repeat_mending( viewer, row.target, *method ) ) &&
               begin_repair( viewer, *method, row.tool, row.target, repeat );
    }
    if( verb == "deploy_furn" || verb == "deploy_appliance" ) {
        const auto found = session.deployments.find( verb );
        return found != session.deployments.end() && session.panel_actor == viewer.getID().get_value() &&
               loc->realtime_item_id && obj.get_member( "item" ).get_uint64() == loc->realtime_item_id &&
               obj.get_string( "from" ) == loc->typeId().str() &&
               deploy_item( viewer, here, loc, *found->second, verb, slot, obj.get_int( "fall" ),
                            obj.get_int( "heading" ), feedback );
    }
    if( verb == "use_options" || verb == "mechanical_switch" || verb == "activate_relic" ||
        verb == "cast_item_spell" ) {
        if( !loc->realtime_item_id || obj.get_member( "item" ).get_uint64() != loc->realtime_item_id ||
            obj.get_string( "from" ) != loc->typeId().str() ) {
            return false;
        }
        if( verb == "use_options" ) {
            session.repairs.reset();
            use_item = loc->realtime_item_id;
            session.action_source = loc;
            session.study_page = 0;
            session.pour_page = 0;
            return true;
        }
        if( verb == "cast_item_spell" ) {
            if( session.action_source != loc || viewer.activity || viewer.in_vehicle || viewer.is_mounted() ||
                viewer.is_underwater() || viewer.is_hauling() || !fp3d_modern_ui::magiclysm_enabled() ||
                realtime::guest_at( viewer.pos_abs() ) != &viewer || !realtime::peer_magic_item( viewer, loc ) ) {
                return false;
            }
            const auto *actor = loc->type->get_use( "cast_spell" )->get_actor_ptr();
            const realtime::scoped_player_messages messages( &viewer );
            return actor->use( &viewer, *loc, viewer.pos_bub( here ) ).has_value() &&
                   realtime::valid_peer_cast( viewer, viewer.activity );
        }
        if( verb == "activate_relic" ) {
            if( session.offered_relic != loc || !relic_problem( viewer, here, loc ).empty() ) {
                return false;
            }
            session.offered_relic = item_location();
            const realtime::scoped_player_messages messages( &viewer );
            avatar_action::use_item( viewer, loc, {}, true );
            return true;
        }
        if( const auto *bomb = timed_throwable( viewer, loc ) ) {
            fp3d_inventory::operation op;
            op.kind = fp3d_inventory::operation_kind::wield;
            op.items.emplace_back( loc, 1 );
            feedback = fp3d_inventory::wield_realtime( op, viewer, here );
            loc = viewer.get_wielded_item();
            if( !feedback.empty() || !loc || !loc->type->get_use( "transform" ) ||
                !loc->ammo_sufficient( &viewer, "transform" ) ||
                !loc->type->get_use( "transform" )->can_call( viewer, *loc, viewer.pos_bub( here ) ).success() ) {
                return false;
            }
            const realtime::scoped_player_messages messages( &viewer );
            viewer.invoke_item( &*loc, "transform", viewer.pos_bub( here ) );
            return loc && loc->typeId() == bomb->target;
        }
        const auto *next = mechanical_switch( viewer, here, loc );
        if( !next || !loc->ammo_sufficient( &viewer, "transform" ) ) {
            return false;
        }
        viewer.invoke_item( &*loc, "transform", loc.pos_bub( here ) );
        return loc && loc->typeId() == next->target;
    }
    if( verb == "unseal" || verb == "unload_solids" ) {
        const auto found = session.containers.find( index );
        if( found == session.containers.end() || viewer.pos_abs() != session.menu_origin ||
            obj.get_member( "item" ).get_uint64() != loc->realtime_item_id ) {
            return false;
        }
        const auto &offer = found->second;
        if( verb == "unseal" ) {
            for( const auto &choice : offer.seals.options ) {
                if( choice.number == slot && choice.container == loc ) {
                    return realtime::open_container_seal( viewer, choice );
                }
            }
            return false;
        }
        if( !offer.unload || offer.unload->targets.front() != loc || slot < -1 ) {
            return false;
        }
        if( slot >= 0 ) {
            const auto stack = offer.unload->for_stack( slot, quantity );
            return stack && realtime::start_container_unload( viewer, *stack );
        }
        if( pocket > 0 ) {
            const auto part = offer.unload->for_pocket( pocket );
            return part && realtime::start_container_unload( viewer, *part );
        }
        return pocket == 0 && realtime::start_container_unload( viewer, *offer.unload );
    }
    if( verb == "purify" ) {
        const auto source = obj.get_member( "item" ).get_uint64();
        const auto destination = obj.get_member( "device" ).get_uint64();
        const int amount = obj.get_int( "water" );
        if( !source || !destination || source != loc->realtime_item_id || amount <= 0 ||
            slot < 0 || static_cast<size_t>( slot ) >= session.items.size() ) {
            return false;
        }
        const auto &vessel = session.items[slot];
        return vessel && vessel->realtime_item_id == destination &&
               reachable_aboard( viewer, here, vessel ) &&
               fp3d_inventory::untreated_water( vessel, viewer, here ) == amount &&
               fp3d_inventory::purify( viewer, here, loc, vessel, feedback );
    }
    if( verb == "eject_cell" ) {
        return obj.get_member( "item" ).get_uint64() == loc->realtime_item_id &&
               fp3d_inventory::remove_cell( loc, viewer, here );
    }
    if( verb == "load_into" ) {
        if( slot < 0 || static_cast<size_t>( slot ) >= session.items.size() ||
            obj.get_member( "item" ).get_uint64() != loc->realtime_item_id ) {
            return false;
        }
        const auto &dest = session.items[slot];
        if( !dest || !dest.held_by( viewer ) || !dest->is_owned_by( viewer, true ) ||
            obj.get_member( "device" ).get_uint64() != dest->realtime_item_id ) {
            return false;
        }
        fp3d_inventory::operation action;
        action.kind = fp3d_inventory::operation_kind::use;
        action.items.emplace_back( loc, 1 );
        action.destination = dest;
        action.use_method = fp3d_inventory::reload_from_inventory;
        return fp3d_inventory::start_realtime_inventory_reload( action, viewer, here );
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
    if( verb == "wash" || verb == "batch_heat" || verb == "place" || verb == "drop_many" ||
        ( verb == "insert" && !batch.empty() ) ) {
        if( viewer.pos_abs() != session.menu_origin || viewer.is_mounted() ||
            batch.empty() || batch.size() > session.items.size() ||
            std::find( batch.begin(), batch.end(), index ) == batch.end() ||
            ( ( verb == "wash" || verb == "batch_heat" ) &&
              ( viewer.is_underwater() || !get_creature_tracker().continuous_projection() ) ) ) {
            return false;
        }
        std::vector<int> amounts;
        if( verb == "drop_many" && ( !obj.read( "amounts", amounts ) || amounts.size() != batch.size() ) ) {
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
            const int amount = amounts.empty() ? target->count() : amounts[i];
            if( amount <= 0 || amount > target->count() ) {
                return false;
            }
            work_batch.emplace_back( target, amount );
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
        if( verb == "insert" || verb == "drop_many" ) {
            work_batch.remove_if( nested_in_selection );
        } else if( std::any_of( work_batch.begin(), work_batch.end(), nested_in_selection ) ) {
            return false;
        }
    }
    if( verb == "drop_many" ) {
        if( work_batch.empty() || std::any_of( work_batch.begin(), work_batch.end(),
        [&]( const drop_location &part ) {
            return !part.first.held_by( viewer ) || !viewer.can_drop( *part.first ).success();
        } ) ) {
            return false;
        }
        size_t moved = 0;
        for( const auto &part : work_batch ) {
            if( transfer( viewer, here, part.first, false, part.second ) ) {
                ++moved;
            }
        }
        if( moved != work_batch.size() ) {
            feedback = string_format( fp3d_ui::text( "Dropped %zu / %zu", "已放下 %zu / %zu" ),
                                      moved, work_batch.size() );
        }
        return moved != 0;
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
                   !part.first->is_owned_by( viewer, true ) ||
                   ( realtime::would_spill_on_stow( *part.first ) &&
                     ( target_tile->cargo || !viewer.is_wielding( *part.first ) ) ) ||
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
        const int page = obj.get_int( "heater_page", 0 );
        if( page != 0 && page != session.last_heater_page ) {
            return false;
        }
        return heat_selected( viewer, here, session.items, work_batch, obj.get_string( "heater" ),
                              obj.get_int( "energy" ), output, page );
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
        auto pump = focused_pump( viewer, here, session.focus );
        if( !( keg == session.keg ) || !( pump == session.pump ) ) {
            return false;
        }
        const int limit = draw_supply( viewer, here, session.focus, pump ? pump : keg, loc, draft );
        if( limit <= 0 || quantity < 0 || quantity > limit || limit != obj.get_int( "capacity" ) ||
            viewer.pos_abs() != session.menu_origin || obj.get_member( "container" ).get_uint64() != loc->realtime_item_id ||
            draft.get_str_value( 2 ) != obj.get_string( "liquid" ) ||
            draft.get_str_value( 3 ) != obj.get_string( "terrain" ) ||
            draft.get_str_value( 4 ) != obj.get_string( "furniture" ) ) {
            return false;
        }
        if( pump && realtime::spill_pump_fuel( viewer, here, here.get_bub( *session.focus ), *pump->liquid ) ) {
            return true;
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
    const bool install_gunmod = verb == "gunmod" || verb == "permanent_gunmod";
    if( install_gunmod ) {
        if( !get_creature_tracker().continuous_projection() || viewer.pos_abs() != session.menu_origin ||
            session.panel_actor != viewer.getID().get_value() || slot < 0 ||
            static_cast<size_t>( slot ) >= session.items.size() ) {
            return false;
        }
        const auto offered = session.gunmods.find( { index, slot } );
        const auto &base = session.items[slot];
        return offered != session.gunmods.end() &&
               offered->second.permanent == ( verb == "permanent_gunmod" ) &&
               base && base->realtime_item_id && loc->realtime_item_id &&
               obj.has_member( "item" ) && obj.has_member( "device" ) &&
               obj.get_member( "item" ).get_uint64() == loc->realtime_item_id &&
               obj.get_member( "device" ).get_uint64() == base->realtime_item_id &&
               fp3d_inventory::accessible( base, viewer, here ) &&
               std::any_of( current.entries.begin(), current.entries.end(), [&]( const auto &entry ) {
            return entry.location == base;
        } ) && realtime::start_gunmod( viewer, base, loc, pocket, offered->second );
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
        return begin_repair( viewer, *method, kit, loc, repeat );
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
    if( verb == "robot_page" ) {
        if( !available_controller( viewer, loc ) || slot < -1 || slot > 1 ||
            ( slot == 1 && !session.more_robots ) || ( slot < 0 && session.robot_page == 0 ) ) {
            return false;
        }
        session.robot_page = slot == 0 ? 0 : session.robot_page + slot;
        session.open_controller = loc;
        return true;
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
    if( verb == "document_page" ) {
        if( !carried_document( viewer, loc ) ||
            ( !loc->type->get_use( "BINDER_ADD_RECIPE" ) &&
              !( loc->is_estorage() && ( loc->type->get_use( "EBOOKSAVE" ) ||
                                          efile_activity_actor::edevice_has_use( loc.get_item() ) ) ) ) ) {
            return false;
        }
        const int page = session.document_reader == loc ? session.document_page : 0;
        if( slot < -1 || slot > 1 || ( slot < 0 && page == 0 ) ||
            ( slot > 0 && !session.more_documents.count( index ) ) ) {
            return false;
        }
        session.document_reader = loc;
        session.document_page = slot == 0 ? 0 : page + slot;
        session.open_documents = true;
        return true;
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
        const auto available = [&]( const item_location &other ) {
            return other && fp3d_inventory::accessible( other, viewer, here ) &&
                   std::any_of( current.entries.begin(), current.entries.end(), [&]( const auto &entry ) {
                return entry.location && entry.location == other;
            } );
        };
        if( !available( choice.other ) ) {
            return false;
        }
        if( batch.empty() ) {
            return start_document( viewer, loc, choice );
        }
        const auto groups = document_groups( offered->second );
        if( !groups[slot] || batch.size() > 64 || std::find( batch.begin(), batch.end(), slot ) == batch.end() ) {
            return false;
        }
        auto selected = choice;
        std::set<const item *> seen;
        std::set<itype_id> scans;
        for( int n : batch ) {
            if( n < 0 || static_cast<size_t>( n ) >= groups.size() || groups[n] != groups[slot] ) {
                return false;
            }
            const auto &row = offered->second[n];
            const auto &source = row.action ? row.file : row.other;
            if( !available( row.other ) || !source || !seen.insert( &*source ).second ||
                ( !row.action && !scans.insert( source->typeId() ).second ) ) {
                return false;
            }
            selected.batch.push_back( source );
        }
        return start_document( viewer, loc, selected );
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
    if( verb == "corpse_tile" || verb == "corpse_nearby" ) {
        const auto anchor = obj.get_member( "corpse" ).get_uint64();
        return session.focus && session.menu_origin == viewer.pos_abs() &&
               session.panel_actor == viewer.getID().get_value() && loc->is_corpse() &&
               loc.where() == item_location::type::map && loc.pos_abs() == *session.focus &&
               anchor == loc->realtime_item_id &&
               realtime::start_corpse_batch( viewer, session.corpses, *session.focus,
                                             verb == "corpse_nearby", slot );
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
        const bool cut = !loc->is_disassemblable();
        if( fp3d_inventory::start_disassembly( viewer, here, loc, quantity, shown_count ) ) {
            return true;
        }
        if( cut ) {
            feedback = fp3d_ui::text( "Carry scissors or a cutting tool, remove and empty the garment.",
                                      "请携带剪刀等可剪裁工具，脱下并清空衣物，且不要手持该衣物。" );
        }
        return false;
    }
    if( verb == "treat" ) {
        return slot >= 0 && static_cast<size_t>( slot ) < session.item_parts.size() &&
               firstaid_activity_actor::start_realtime( viewer, loc, session.item_parts[slot].id() );
    }
    if( verb == "consume" || verb == "read" || verb == "study" || verb == "study_limit" ) {
        using detail = inventory_snapshot::detail;
        if( !get_creature_tracker().continuous_projection() ) {
            return false;
        }
        const int actions = item_actions( viewer, *loc, &session.items );
        if( verb == "consume" ) {
            if( const auto drink = fp3d_inventory::contained_serving( loc, viewer ) ) {
                consume_activity_actor::start_realtime_consumption( viewer, drink );
                return consume_activity_actor::is_realtime_consumption( viewer.activity, viewer );
            }
            if( !( actions & ( detail::food | detail::drink | detail::dose ) ) ) {
                return false;
            }
            consume_activity_actor::start_realtime_consumption( viewer, loc );
            return consume_activity_actor::is_realtime_consumption( viewer.activity, viewer );
        }
        if( !( actions & ( detail::read | detail::skim ) ) ||
            ( verb != "read" && !( actions & detail::study ) ) ) {
            return false;
        }
        const auto goal = verb == "study_limit" ? realtime::reading_goal::book_limit :
                          verb == "study" ? realtime::reading_goal::next_level : realtime::reading_goal::once;
        return realtime::start_reading( viewer, loc, {}, goal );
    }
    if( verb == "collect_batch" ) {
        const auto key = obj.get_string( "tanks" );
        if( key.rfind( realtime::craft_tank_prefix, 0 ) != 0 ||
            obj.get_member( "item" ).get_uint64() != loc->realtime_item_id ||
            !loc->is_craft() || loc->item_counter != 10000000 || viewer.pos_abs() != session.menu_origin ) {
            return false;
        }
        return fp3d_crafting::resume( viewer, loc, key );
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
                viewer.is_worn( *source ) ||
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
            if( !fp3d_inventory::can_insert( op, viewer, here, feedback ) ) {
                continue;
            }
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
    if( verb == "layer_to" || verb == "layer_inner" || verb == "layer_outer" || verb == "layer_sort" ||
        verb == "layer_show" || verb == "layer_hide" || verb == "layer_side" ) {
        if( !get_creature_tracker().continuous_projection() || !viewer.is_worn( *loc ) ||
            loc->has_flag( flag_INTEGRATED ) || viewer.top_items_loc() != session.worn_layers ) {
            return false;
        }
        if( verb == "layer_to" ) {
            if( target < 0 || static_cast<size_t>( target ) >= session.items.size() ) {
                return false;
            }
            const auto &destination = session.items[target];
            return destination && viewer.worn.move_layer_to( viewer, *loc, *destination );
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
    if( verb == "stow" ) {
        if( !loc->realtime_item_id || !obj.has_member( "row_id" ) ||
            obj.get_member( "row_id" ).get_uint64() != loc->realtime_item_id ) {
            return false;
        }
        op.kind = kind::stow;
        return fp3d_inventory::execute( op, viewer, here, &feedback );
    }
    if( verb == "wield" ) {
        op.kind = kind::wield;
        feedback = fp3d_inventory::wield_realtime( op, viewer, here );
    } else if( verb == "wear" || verb == "takeoff" ) {
        op.kind = verb == "wear" ? kind::wear : kind::takeoff;
        feedback = fp3d_inventory::change_realtime_attire( op, viewer, here );
    } else if( verb == "pickup" || verb == "drop" ) {
        const bool moved = transfer( viewer, here, loc, verb == "pickup", quantity );
        if( !moved && verb == "pickup" ) {
            feedback = fp3d_ui::text( "Cannot pick up this item. Check weight, storage and ownership.",
                                      "无法拾取，请检查负重、收纳空间和物品归属。" );
        }
        return moved;
    } else {
        return false;
    }
    return feedback.empty();
}
}

inventory_snapshot::implant inventory_snapshot::implant::capture( avatar &viewer, int index )
{
    const bionic &bio = viewer.bionic_at_index( index );
    const int cost = realtime::targeted_implant( bio ) && bio.info().spell_on_activate ?
                     bio.info().spell_on_activate->get_spell( viewer ).energy_cost( viewer ) : 0;
    const bool enough = viewer.enough_power_for( bio.id ) &&
                        viewer.get_power_level() >= units::from_kilojoule( static_cast<std::int64_t>( cost ) );
    return { bio.id, bio.get_uid(), bio.powered, enough,
             bio.is_safe_fuel_on() ? static_cast<int>( std::round( bio.get_safe_fuel_thresh() * 100 ) ) : -1,
             direct_power( viewer, bio ), bio.can_install_weapon(), bio.has_weapon(), bionic_needs_free_hand( viewer, bio ),
             {}, realtime::targeted_implant( bio ) || realtime::water_extractor( bio ), cost };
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
    if( !sidebar_name.empty() ) {
        out.member( "sidebar_name", sidebar_name );
        out.member( "sidebar_rows", sidebar_rows );
        out.member( "sidebar_map", sidebar_map );
    }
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
    if( obj.has_member( "sidebar_name" ) ) {
        sidebar_name = obj.get_string( "sidebar_name" );
        sidebar_map = obj.get_bool( "sidebar_map" );
        if( sidebar_name.empty() || sidebar_name.size() > 4096 ||
            !obj.read( "sidebar_rows", sidebar_rows ) || sidebar_rows.size() > 4096 ) {
            return false;
        }
        size_t remaining = 256 * 1024;
        for( const auto &row : sidebar_rows ) {
            if( row.size() > remaining ) {
                return false;
            }
            remaining -= row.size();
        }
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

void inventory_session::restore_markers( avatar &viewer, const std::set<tripoint_abs_omt> &surveyed )
{
    markers.clear();
    discoveries.clear();
    for( const auto &pos : surveyed ) {
        if( const auto *extra = viewer.maybe_get_value( extra_key( pos ) ) ) {
            const map_extra_id id( extra->str() );
            if( id.is_valid() && !id.is_null() && id->autonote ) {
                discoveries.emplace( pos, id );
                refresh_marker( *this, viewer, pos );
            }
        }
    }
    // A private note may be on a tile first explored by another member.
    const std::string prefix = "fp3d_private_note_";
    for( const auto &[key, value] : viewer.get_values() ) {
        if( key.compare( 0, prefix.size(), prefix ) != 0 ) {
            continue;
        }
        std::istringstream input( key.substr( prefix.size() ) );
        int x, y, z;
        char a, b;
        if( input >> x >> a >> y >> b >> z && a == '_' && b == '_' && input.eof() ) {
            const tripoint_abs_omt pos( x, y, z );
            if( atlas_bounds( pos, 4 ) && map_vision( shared_map, surveyed, pos ) != om_vision_level::unseen ) {
                markers[pos] = fp3d_map::marker_color( value.str() );
            }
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
        out.member( "requirements" );
        out.start_array();
        for( const auto &row : fp3d_construction::details_with_icons( group, who ) ) {
            out.start_array();
            out.write( row.text );
            for( const auto &piece : row.alternatives ) {
                out.write( piece.text );
                out.write( piece.icon.str() );
            }
            out.end_array();
        }
        out.end_array();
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
            std::vector<fp3d_crafting::detail_row> lines;
            if( obj.has_array( "requirements" ) ) {
                for( const JsonArray row : obj.get_array( "requirements" ) ) {
                    if( row.size() % 2 != 1 ) {
                        return false;
                    }
                    fp3d_crafting::detail_row line{ row.get_string( 0 ), {} };
                    for( size_t i = 1; i < row.size(); i += 2 ) {
                        line.alternatives.push_back( { row.get_string( i ), itype_id( row.get_string( i + 1 ) ) } );
                    }
                    lines.push_back( std::move( line ) );
                }
            }
            build_details = obj.get_string( "details" );
            build_requirements = std::move( lines );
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
    bool recraft = false;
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
        craft_offer->recraft = obj.get_bool( "recraft", false );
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
    std::optional<tripoint_bub_ms> bench;
    if( !workbench.empty() ) {
        if( !valid_bench( viewer, here, *this ) ) {
            feedback = fp3d_ui::text( "Workbench changed. Select it again.", "工作台已变化，请重新选择。" );
            return {};
        }
        bench = here.get_bub( *focus );
    }
    if( offer.recraft && ( !bench || offer.repeat || offer.recipe != viewer.lastrecipe ||
                            offer.batch != viewer.last_batch ) ) {
        feedback = fp3d_ui::text( "Last recipe changed. Reopen the workbench.", "上次制作的配方已变化，请重新打开工作台。" );
        return {};
    }
    const auto status = realtime::craft_choices::step( viewer, offer.history, [&] {
        return fp3d_crafting::start( viewer, offer.recipe, offer.batch, feedback,
                                     bench, offer.repeat, offer.recraft );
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
        const auto catalogue = fp3d_crafting::capture( viewer );
        const auto ready = fp3d_crafting::craftable( viewer, catalogue, batch );
        for( const auto &entry : catalogue ) {
            out.start_array();
            out.write( entry.id.str() );
            out.write( entry.difficulty );
            const bool favorite = viewer.maybe_get_value( "fp3d_favorite_" + entry.id.str() ) != nullptr;
            if( favorite || ready.count( entry.id ) ) {
                out.write( favorite );
                if( ready.count( entry.id ) ) {
                    out.write( true );
                }
            }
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

void inventory_snapshot::recipe_request( const recipe_id &id, int count, bool start, bool repeat,
                                         std::optional<bool> favorite )
{
    const auto now = std::chrono::steady_clock::now();
    if( !pending.empty() || ( !favorite && ( start ? now < next_craft_request : now < next_preview ) ) ) {
        return;
    }
    next_preview = now + std::chrono::milliseconds( 300 );
    std::ostringstream buffer;
    JsonOut out( buffer );
    out.start_object();
    out.member( "revision", revision );
    out.member( "verb", start ? "craft" : "recipe" );
    if( favorite ) {
        out.member( "favorite", *favorite );
    }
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
            std::set<recipe_id> marked;
            std::set<recipe_id> ready;
            for( const JsonArray row : rows ) {
                const recipe_id key( row.get_string( 0 ) );
                if( !key.is_valid() || key->obsolete || key->is_nested() ) {
                    continue;
                }
                if( row.size() >= 4 && row[3].get_bool() ) {
                    ready.insert( key );
                }
                if( row.size() >= 3 && row[2].get_bool() ) {
                    marked.insert( key );
                }
                entries.push_back( fp3d_crafting::describe( key, row.get_int( 1 ) ) );
            }
            craftable_batch = count;
            craftable = std::move( ready );
            favorites = std::move( marked );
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
                                 inventory_session::study_offers &lessons, inventory_session &session,
                                 const std::vector<size_t> &order, size_t first )
{
    lessons.clear();
    session.more_study = false;
    if( viewer.is_underwater() || viewer.in_sleep_state() ) {
        return;
    }
    size_t count = 0;
    out.member( "spells" );
    out.start_array();
    for( const size_t i : order ) {
        size_t skip = i == first ? static_cast<size_t>( session.study_page ) * 64 : 0;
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
                if( !id.is_valid() ) {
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
                if( skip ) {
                    --skip;
                    continue;
                }
                if( count == 64 ) {
                    if( i == first ) {
                        session.more_study = true;
                    } else {
                        session.deferred_actions.insert( static_cast<int>( i ) );
                    }
                    break;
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
                if( i == first ? session.more_study : session.deferred_actions.count( static_cast<int>( i ) ) ) {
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
                             inventory_session::document_offers &offers, inventory_session &session )
{
    offers.clear();
    session.more_documents.clear();
    constexpr size_t page_size = 64;
    std::map<int, std::vector<int>> pages;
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
    // Prioritize a reader explicitly opened by the viewer. Other devices
    // beyond the preview budget remain selectable on demand.
    std::vector<size_t> order;
    const auto selected = std::find( items.begin(), items.end(), session.document_reader );
    if( selected != items.end() ) {
        order.push_back( selected - items.begin() );
    }
    for( size_t i = 0; i < items.size(); ++i ) {
        if( items[i] != session.document_reader ) {
            order.push_back( i );
        }
    }
    for( const size_t i : order ) {
        const auto &reader = items[i];
        const bool binder = reader->type->get_use( "BINDER_ADD_RECIPE" );
        if( ( !binder && ( !reader->is_estorage() ||
                           ( !reader->type->get_use( "EBOOKSAVE" ) &&
                             !efile_activity_actor::edevice_has_use( reader.get_item() ) ) ) ) ||
            !carried_document( viewer, reader ) ) {
            continue;
        }
        const int index = static_cast<int>( i );
        if( offers.size() >= 16 ) {
            pages[index] = { -1, 0 };
            continue;
        }
        const bool active = session.document_reader == reader;
        const int page = active ? session.document_page : 0;
        const size_t offset = static_cast<size_t>( page ) * page_size;
        bool more = false;
        size_t n = 0;
        std::vector<inventory_session::document_offer> options;
        std::vector<std::string> labels;
        const auto add = [&]( const inventory_session::document_offer &choice, const std::string &label ) {
            if( label.size() > 1024 || n++ < offset ) {
                return;
            }
            if( labels.size() == page_size ) {
                more = true;
                return;
            }
            options.push_back( choice );
            labels.push_back( remove_color_tags( label ) );
        };
        if( binder ) {
            std::vector<inventory_session::document_offer> recipes;
            std::vector<std::string> names;
            binder_options( viewer, reader, recipes, names, offset + page_size + 1 );
            for( size_t k = offset; k < recipes.size(); ++k ) {
                if( labels.size() == page_size ) {
                    more = true;
                    break;
                }
                options.push_back( std::move( recipes[k] ) );
                labels.push_back( std::move( names[k] ) );
            }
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
            if( binder || more ) {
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
                    if( more ) {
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
            size_t skipped = 0;
            const size_t limit = options.size() + page_size + 1;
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
                        if( name.size() <= 1024 && skipped++ >= offset ) {
                            options.push_back( { EF_WIPE, device, file } );
                            erase_labels[static_cast<int>( i )].push_back( name );
                        }
                    }
                }
            }
            if( options.size() == limit ) {
                more = true;
                options.pop_back();
                erase_labels[index].pop_back();
            }
        }
        // Append books after both legacy ranges so a full library cannot displace
        // transfer actions or change the erase slots on older clients.
        if( !binder && reader->is_browsed() && efile_activity_actor::edevice_has_use( reader.get_item() ) ) {
            size_t skipped = 0;
            const size_t limit = options.size() + page_size + 1;
            const auto add_book = [&]( const inventory_session::document_offer &choice,
                                      const std::string &label ) {
                if( options.size() < limit && label.size() <= 1024 && skipped++ >= offset ) {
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
                        for( const auto goal : realtime::study_goals ) {
                            offer.goal = goal;
                            add_book( offer, std::string( realtime::study_label( goal ) ) + " " + title );
                        }
                    }
                }
            }
            if( options.size() == limit ) {
                more = true;
                options.pop_back();
                ebook_labels[index].pop_back();
            }
        }
        if( more ) {
            session.more_documents.insert( index );
        }
        if( active || more ) {
            pages[index] = { page, more ? 1 : 0 };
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
    std::map<int, std::vector<int>> groups;
    for( const auto &[index, options] : offers ) {
        groups.emplace( index, document_groups( options ) );
    }
    write_labels( "document_groups", groups );
    write_labels( "document_pages", pages );
}

static void write_item_choices( JsonOut &out, avatar &viewer, map &here,
                                const std::vector<item_location> &items,
                                inventory_session::container_offers &containers )
{
    containers.clear();
    std::map<const item *, int> indices;
    for( size_t i = 0; i < items.size(); ++i ) {
        indices.emplace( items[i].get_item(), static_cast<int>( i ) );
    }
    out.member( "craft_tanks" );
    out.start_array();
    for( size_t i = 0; i < items.size(); ++i ) {
        const auto &loc = items[i];
        if( !loc->is_craft() || loc->item_counter != 10000000 ||
            !loc->has_var( "realtime_craft_output" ) || !fp3d_inventory::accessible( loc, viewer, here ) ) {
            continue;
        }
        for( const auto &choice : realtime::craft_tank_choices( viewer, *loc ) ) {
            out.start_array();
            out.write( i );
            out.write( choice.key );
            out.write( choice.label );
            out.write( choice.tank );
            out.write( choice.liquid );
            out.write( choice.available );
            out.write( choice.capacity );
            out.end_array();
        }
    }
    out.end_array();
    out.member( "item_choices" );
    out.start_array();
    // list_ammo scans the entire pile. Invert its results once per carried
    // device instead of repeating that scan for each stack (including sinew).
    std::vector<std::vector<int>> reloads( items.size() );
    if( std::any_of( items.begin(), items.end(), []( const item_location &it ) {
        return it->is_ammo() || it->is_magazine();
    } ) ) {
        for( const auto &dest : viewer.all_items_loc() ) {
            const auto row = indices.find( dest.get_item() );
            if( row == indices.end() || !( dest->is_magazine() || dest->is_gun() || dest->is_tool() ) ||
                !dest.held_by( viewer ) || !dest->is_owned_by( viewer, true ) ||
                !fp3d_inventory::accessible( dest, viewer, here ) ) {
                continue;
            }
            std::vector<item::reload_option> choices;
            viewer.list_ammo( dest, choices, true );
            for( const auto &choice : choices ) {
                if( !choice || !choice.ammo || choice.ammo == dest ) {
                    continue;
                }
                const auto source = indices.find( choice.ammo.get_item() );
                if( source == indices.end() || !( choice.ammo->is_ammo() || choice.ammo->is_magazine() ) ||
                    !choice.ammo->is_owned_by( viewer, true ) ||
                    !fp3d_inventory::accessible( choice.ammo, viewer, here ) ||
                    !fp3d_inventory::accessible( choice.target, viewer, here ) ) {
                    continue;
                }
                auto &targets = reloads[source->second];
                if( targets.empty() || targets.back() != row->second ) {
                    targets.push_back( row->second );
                }
            }
        }
    }
    size_t reload_budget = 2048;
    for( size_t i = 0; i < items.size(); ++i ) {
        const auto &loc = items[i];
        const bool worn = viewer.is_worn( *loc );
        const int permissions = ( viewer.can_wield( *loc ).success() ? 1 : 0 ) |
                                ( !worn && loc->is_armor() && viewer.can_wear( *loc ).success() ? 2 : 0 ) |
                                ( worn && viewer.can_takeoff( *loc ).success() ? 4 : 0 );
        out.start_array();
        out.write( permissions );
        auto segments = tname::default_tname;
        segments.reset( tname::segments::DURABILITY );
        out.start_array();
        out.write( remove_color_tags( loc->tname( 1, segments ) ) );
        out.write( loc->damage_indicator() + loc->degradation_symbol() );
        out.end_array();
        out.start_array();
        for( int target : reloads[i] ) {
            if( !reload_budget ) {
                break;
            }
            out.write( target );
            --reload_budget;
        }
        out.end_array();
        if( get_creature_tracker().continuous_projection() && loc->is_container() &&
            !loc->empty() && loc->is_owned_by( viewer, true ) && reachable_aboard( viewer, here, loc ) &&
            fp3d_inventory::accessible( loc, viewer, here ) ) {
            auto seals = realtime::plan_open_seals( viewer, loc );
            auto unload = realtime::plan_container_unload( viewer, loc );
            if( unload || seals.needs_upright || !seals.options.empty() ) {
                out.write( seals.pocket_count );
                out.write( seals.needs_upright );
                out.start_array();
                // Never disclose what is inside an opaque sealed pocket.
                for( const auto &seal : seals.options ) {
                    out.write( seal.number );
                }
                out.end_array();
                out.start_array();
                if( unload ) {
                    for( size_t row = 0; row < unload->counts.size(); ++row ) {
                        const auto &stack = unload->targets[row + 1];
                        out.start_array();
                        out.write( unload->pocket_numbers[row] );
                        out.write( unload->counts[row] );
                        out.write( stack->count_by_charges() && stack->empty() );
                        out.write( remove_color_tags( stack->tname() ) );
                        out.end_array();
                    }
                }
                out.end_array();
                containers.emplace( static_cast<int>( i ), inventory_session::container_offer{
                    std::move( seals ), std::move( unload ) } );
            }
        }
        out.end_array();
    }
    out.end_array();
}

static void write_rows( JsonOut &out, std::ostringstream &buffer, avatar &viewer, map &here,
                        inventory_session &session, inventory_session::container_offers &containers,
                        const fp3d_inventory::model &view, std::vector<item_location> &items,
                        const std::vector<bodypart_id> &parts, inventory_session::grooming_offers &styles,
                        inventory_session::mend_offers &fixes,
                        inventory_session::document_offers &documents,
                        inventory_session::outfit_offers &outfits,
                        inventory_session::pour_offers &pours, inventory_session::tank_offers &tanks,
                        inventory_session::toolmod_offers &toolmods,
                        inventory_session::gunmod_offers &gunmods,
                        inventory_session::study_offers &lessons,
                        inventory_session::robot_offers &robots, realtime::phone_batch &recovery,
                        inventory_session::operation_offers &operations,
                        inventory_session::cell_offers &cells, inventory_session::game_offers &invitations,
                        const std::optional<tripoint_abs_ms> &focus,
                        std::optional<inventory_session::keg_offer> &keg,
                        std::optional<inventory_session::keg_offer> &pump,
                        std::map<fp3d_inventory::pickup_source_key, fp3d_inventory::pickup_site> &sites,
                        realtime::corpse_batch &corpses, int turn = 0 )
{
    std::vector<fp3d_inventory::placement_tile> placements;
    out.member( "feet", viewer.pos_abs() );
    const auto ground = focus.value_or( viewer.pos_abs() );
    if( here.inbounds( ground ) && square_dist( ground, viewer.pos_abs() ) <= 1 &&
        guest_sees_tile( viewer, ground ) ) {
        out.member( "ground_sprite", here.ter( here.get_bub( ground ) ).id().str() );
    }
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
    std::vector<std::pair<int, std::vector<std::string>>> butcher_info;
    std::vector<int> busy_corpses;
    std::vector<int> activatable_rows;
    // Keep selected stacks on screen with their pocket chains. Use the current
    // observer's capture, never a copied row or an index from a previous page.
    auto &offsets = session.item_offsets;
    while( !offsets.empty() && offsets.back() >= view.entries.size() ) {
        offsets.pop_back();
    }
    std::set<const item *> required;
    const auto include_chain = [&]( item_location loc ) {
        std::vector<const item *> added;
        while( loc && required.insert( loc.get_item() ).second ) {
            added.push_back( loc.get_item() );
            if( required.size() > 2048 ) {
                for( const auto *it : added ) {
                    required.erase( it );
                }
                return false;
            }
            if( !loc.has_parent() ) {
                break;
            }
            loc = loc.parent_item();
        }
        return true;
    };
    bool selection_full = false;
    std::set<const item *> selected;
    if( !session.page_selection.empty() ) {
        for( const auto &entry : view.entries ) {
            const auto &loc = entry.location;
            if( !loc ) {
                continue;
            }
            const auto kept = session.page_selection.find( loc->realtime_item_id );
            if( kept != session.page_selection.end() && kept->second == loc &&
                ( !entry.nearby || fp3d_inventory::inspectable( loc, viewer, here ) ) ) {
                if( include_chain( loc ) ) {
                    selected.insert( loc.get_item() );
                } else {
                    selection_full = true;
                }
            }
        }
    }
    if( turn && !selection_full && ( turn > 0 || !offsets.empty() ) ) {
        const size_t target = turn > 0 ? session.next_offset :
                              offsets.size() > 1 ? offsets[offsets.size() - 2] : 0;
        if( target < view.entries.size() ) {
            if( required.size() >= 2048 || !include_chain( view.entries[target].location ) ) {
                selection_full = true;
            } else if( turn > 0 ) {
                offsets.push_back( target );
            } else {
                offsets.pop_back();
            }
        }
    }
    const size_t begin = offsets.empty() ? 0 : offsets.back();
    if( begin && !include_chain( view.entries[begin].location ) ) {
        selection_full = true;
    }
    std::vector<size_t> selected_rows;
    const auto row_start = buffer.tellp();
    session.next_offset = 0;
    for( size_t row = 0; row < view.entries.size(); ++row ) {
        const auto &entry = view.entries[row];
        auto loc = entry.location;
        const bool keep = loc && required.erase( loc.get_item() );
        if( !keep && ( row < begin || session.next_offset ) ) {
            continue;
        }
        if( !loc || ( entry.nearby && !fp3d_inventory::inspectable( loc, viewer, here ) ) ) {
            continue;
        }
        if( !keep && ( items.size() + required.size() >= 2048 || buffer.tellp() - row_start > 1000000 ) ) {
            session.next_offset = row;
            if( required.empty() ) {
                break;
            }
            continue;
        }
        if( !admission_server::identify_item( *loc ) ) {
            continue;
        }
        if( selected.count( loc.get_item() ) ) {
            selected_rows.push_back( items.size() );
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
        if( loc->type->has_use() || loc->has_relic_activation() ) {
            activatable_rows.push_back( static_cast<int>( items.size() - 1 ) );
        }
        out.start_array();
        out.write( entry.name );
        out.write( entry.group );
        out.write( entry.nearby );
        out.write( entry.equipped );
        out.write( entry.category );
        out.write( entry.volume_l );
        out.write( entry.weight_kg );
        out.write( loc->typeId().str() );
        out.write( loc->has_itype_variant( false ) ? loc->itype_variant().id : std::string() );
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
        const bool disassemble = !viewer.is_worn( *loc ) && fp3d_inventory::can_start_disassembly( *loc ) &&
                                 ( loc.where() == item_location::type::vehicle ?
                                   !realtime::disassembly_cargo_site( viewer, loc ).empty() :
                                   !viewer.in_vehicle && ( loc.where() == item_location::type::map ||
                                           ( loc.held_by( viewer ) && loc->typeId() != itype_id( "disassembly" ) ) ) );
        const auto serving = fp3d_inventory::contained_serving( loc, viewer );
        const int actions = loc->is_owned_by( viewer, true ) && reachable_aboard( viewer, here, loc ) &&
                            fp3d_inventory::accessible( loc, viewer, here ) ?
                            item_actions( viewer, serving ? *serving : *loc ) : 0;
        if( disassemble ) {
            const int step = realtime::disassembly_step( *loc );
            if( step > 1 ) {
                disassembly_steps.emplace_back( static_cast<int>( items.size() - 1 ), step );
            }
        }
        std::vector<std::string> preview;
        const int corpse = corpse_actions( viewer, loc, &preview );
        if( !preview.empty() ) {
            butcher_info.emplace_back( static_cast<int>( items.size() - 1 ), std::move( preview ) );
        }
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
    corpses = {};
    if( focus && std::any_of( items.begin(), items.end(), [&]( const item_location &loc ) {
        return loc && loc.where() == item_location::type::map && loc->is_corpse() &&
               loc.pos_abs() == *focus;
    } ) ) {
        corpses = realtime::nearby_corpses( viewer, *focus );
        out.member( "tile_corpses", corpses.tile );
        out.member( "nearby_corpses", corpses.nearby );
    }
    if( !butcher_info.empty() ) {
        out.member( "butcher_info", butcher_info );
    }
    out.member( "activatable_rows", activatable_rows );
    out.member( "stamina", fp3d_hud::stamina_text( viewer ) );
    if( !selected_rows.empty() ) {
        out.member( "page_selection", selected_rows );
    }
    if( selection_full ) {
        out.member( "selection_full", true );
    }
    out.member( "item_page", offsets.size() );
    out.member( "more_items", session.next_offset != 0 );
    write_item_choices( out, viewer, here, items, containers );
    if( focus && here.inbounds( *focus ) && focus->z() == viewer.posz() &&
        square_dist( *focus, viewer.pos_abs() ) <= 1 && guest_sees_tile( viewer, *focus ) ) {
        const auto tile = here.get_bub( *focus );
        if( here.has_flag( ter_furn_flag::TFLAG_CONSOLE, tile ) ) {
            if( auto *terminal = nearby_terminal( viewer, here, focus ) ) {
                out.member( "terminal", terminal->name );
                out.member( "terminal_options", computer_session( *terminal, viewer ).visitor_options() );
            } else {
                out.member( "terminal", fp3d_ui::text( "Unreadable terminal", "无法读取此终端" ) );
            }
        }
        if( !here.ter( tile )->liquid_source_item_id.is_null() ||
            here.furn( tile )->has_examine( iexamine::finite_water_source ) ||
            here.ter( tile )->has_examine( iexamine::finite_water_source ) ) {
            out.member( "water_source", true );
        }
    }
    pump = focused_pump( viewer, here, focus );
    if( pump ) {
        out.member( "pump_charges", pump->amount );
    }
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
            const int maximum = draw_supply( viewer, here, focus, pump ? pump : keg, items[i], draft );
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
    if( valid_bench( viewer, here, session ) ) {
        const auto tile = here.get_bub( *focus );
        out.member( "bench" );
        out.start_object();
        out.member( "name", here.name( tile ) );
        out.member( "portable", !here.veh_at( tile ) &&
                    item::type_is_defined( here.furn( tile )->deployed_item ) );
        if( !viewer.lastrecipe.str().empty() && viewer.lastrecipe.is_valid() &&
            viewer.last_batch > 0 && viewer.last_batch <= 50 ) {
            out.member( "last", viewer.lastrecipe.str() );
            out.member( "batch", viewer.last_batch );
        }
        out.member( "projects" );
        out.start_array();
        for( size_t i = 0; i < items.size(); ++i ) {
            if( realtime::workbench_project( viewer, here, tile, items[i] ) ) {
                out.write( i );
            }
        }
        out.end_array();
        out.end_object();
    }
    write_tank_supplies( out, viewer, here, focus, items, tanks );
    // Keep item indices stable, but spend each preview budget on the requested source first.
    session.deferred_actions.clear();
    session.more_pours = false;
    const auto active = std::find( items.begin(), items.end(), session.action_source );
    const size_t first = active - items.begin();
    std::vector<size_t> order;
    if( first < items.size() ) {
        order.push_back( first );
    }
    for( size_t i = 0; i < items.size(); ++i ) {
        if( first != i ) {
            order.push_back( i );
        }
    }
    if( std::any_of( items.begin(), items.end(), []( const item_location &loc ) {
        return loc && loc->typeId() == itype_id( "pur_tablets" );
    } ) ) {
        out.member( "water_targets" );
        out.start_array();
        for( size_t i = 0; i < items.size(); ++i ) {
            const int amount = fp3d_inventory::untreated_water( items[i], viewer, here );
            if( amount > 0 && reachable_aboard( viewer, here, items[i] ) ) {
                out.start_array();
                out.write( static_cast<int>( i ) );
                out.write( amount );
                out.end_array();
            }
        }
        out.end_array();
    }
    out.member( "item_maintenance" );
    out.start_array();
    for( size_t i = 0; i < items.size(); ++i ) {
        const auto &loc = items[i];
        if( loc && fp3d_inventory::removable_cell( loc, viewer, here ) ) {
            out.write( static_cast<int>( i ) );
        }
        if( loc && loc->has_flag( flag_FILTHY ) && !loc->has_flag( flag_id( "NO_CLEAN" ) ) ) {
            out.write( -1 - static_cast<int>( i ) );
        }
    }
    out.end_array();
    cells.clear();
    for( const size_t src : order ) {
        if( !loose_cell( viewer, items[src] ) ) {
            continue;
        }
        for( size_t dst = 0; dst < items.size(); ++dst ) {
            if( cells.size() >= 2048 ) {
                session.deferred_actions.insert( static_cast<int>( src ) );
                break;
            }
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
    for( size_t i = 0; i < items.size(); ++i ) {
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
    constexpr size_t rule_count = inventory_snapshot::pickup_page_size;
    session.pickup_page = std::min( session.pickup_page, policy.patterns.empty() ? size_t( 0 ) :
                                    ( policy.patterns.size() - 1 ) / rule_count );
    const size_t first_rule = session.pickup_page * rule_count;
    const size_t end_rule = std::min( first_rule + rule_count, policy.patterns.size() );
    out.member( "pickup_page", session.pickup_page );
    out.member( "pickup_more", end_rule < policy.patterns.size() );
    out.member( "pickup_weight", policy.weight );
    out.member( "pickup_volume", policy.volume );
    out.member( "pickup_patterns" );
    out.start_array();
    for( size_t i = first_rule; i < end_rule; ++i ) {
        out.write( policy.patterns[i] );
    }
    out.end_array();
    out.member( "pickup_rules" );
    out.start_array();
    for( size_t i = 0; i < items.size(); ++i ) {
        if( items[i] && policy.includes( *items[i] ) ) {
            out.write( static_cast<int>( i ) );
        }
    }
    out.end_array();
    robots = {};
    session.more_robots = false;
    if( !controllers.empty() && get_creature_tracker().continuous_projection() ) {
        out.member( "controllers", controllers );
        robots.groups[0] = friendly_robots( here, true );
        robots.groups[1] = friendly_robots( here, false );
        out.member( "passive_group", robots.groups[0].size() );
        out.member( "active_group", robots.groups[1].size() );
        out.member( "robot_page", session.robot_page );
        out.member( "robots" );
        out.start_array();
        size_t skip = static_cast<size_t>( session.robot_page ) * 64;
        for( const monster &bot : g->all_monsters() ) {
            if( !iuse::robotcontrol_can_target( &viewer, bot ) ) {
                continue;
            }
            // The native device lists unseen robots but never reveals their location.
            const std::string label = bot.name();
            if( label.empty() || label.size() > 512 ) {
                continue;
            }
            if( skip > 0 ) {
                --skip;
                continue;
            }
            if( robots.targets.size() == 64 ) {
                session.more_robots = true;
                break;
            }
            robots.targets.emplace_back( bot.realtime_entity_id(), bot.type->id );
            out.write( label );
        }
        out.end_array();
        out.member( "more_robots", session.more_robots );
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
    gunmods.clear();
    std::vector<int> mods;
    std::vector<int> tools;
    std::vector<int> weapon_mods;
    std::vector<int> weapons;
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
        if( it->realtime_item_id ) {
            if( it->is_gunmod() ) {
                weapon_mods.push_back( static_cast<int>( i ) );
            } else if( it->is_gun() ) {
                weapons.push_back( static_cast<int>( i ) );
            }
        }
        if( it->type->get_use( "HEATPACK" ) && pack < 0 ) {
            pack = static_cast<int>( i );
        }
    }
    if( !mods.empty() && !tools.empty() && !viewer.is_underwater() ) {
        out.member( "toolmods" );
        out.start_array();
        const auto requested = std::find( mods.begin(), mods.end(), static_cast<int>( first ) );
        if( requested != mods.end() ) {
            std::rotate( mods.begin(), requested, requested + 1 );
        }
        for( const int src : mods ) {
            for( const int dst : tools ) {
                if( toolmods.size() >= 2048 ) {
                    session.deferred_actions.insert( src );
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
    if( !weapons.empty() ) {
        out.member( "gun_stats" );
        out.start_array();
        for( const int index : weapons ) {
            const auto stats = fp3d_gun_stats::capture( *items[index], viewer );
            out.start_array();
            out.write( index );
            out.write( stats.condition );
            out.write( stats.damage );
            out.write( stats.range );
            out.write( stats.dispersion );
            out.write( stats.sights );
            out.write( stats.recoil );
            out.write( stats.noise );
            out.write( stats.grams );
            out.write( stats.rounds );
            out.write( stats.capacity );
            out.write( stats.ammo );
            out.end_array();
        }
        out.end_array();
        out.member( "gun_slots" );
        out.start_array();
        for( const int index : weapons ) {
            const auto slots = fp3d_gun_slots( *items[index] );
            if( slots.empty() || slots.size() > 128 ) {
                continue;
            }
            out.start_array();
            out.write( index );
            for( const auto &[mount, installed] : slots ) {
                out.write( mount );
                out.write( installed );
            }
            out.end_array();
        }
        out.end_array();
    }
    if( !weapon_mods.empty() && !weapons.empty() && !viewer.is_underwater() ) {
        const auto requested = std::find( weapon_mods.begin(), weapon_mods.end(), static_cast<int>( first ) );
        if( requested != weapon_mods.end() ) {
            std::rotate( weapon_mods.begin(), requested, requested + 1 );
        }
        out.member( "gunmods" );
        out.start_array();
        for( const int src : weapon_mods ) {
            for( const int dst : weapons ) {
                if( gunmods.size() >= 512 ) {
                    session.deferred_actions.insert( src );
                    break;
                }
                if( const auto offer = realtime::offer_gunmod( viewer, items[dst], items[src] ) ) {
                    gunmods.emplace( std::make_pair( src, dst ), *offer );
                    out.start_array();
                    out.write( src );
                    out.write( dst );
                    out.write( offer->permanent );
                    for( int i = 0; i < realtime::gunmod_offer::methods; ++i ) {
                        out.write( offer->chance[i] );
                        out.write( offer->risk[i] );
                    }
                    out.end_array();
                }
            }
        }
        out.end_array();
    }
    write_spell_options( out, viewer, items, lessons, session, order, first );
    if( first < items.size() && ( session.study_page || session.more_study ) ) {
        out.member( "study_source", static_cast<int>( first ) );
        out.member( "study_page", session.study_page );
        out.member( "more_study", session.more_study );
    }
    write_documents( out, viewer, items, documents, session );
    // A row may reference an earlier row in the same category. This keeps a
    // full pack of identical tools compact without skipping the later tools.
    using label_index = std::map<std::vector<std::string>, int>;
    const auto write_labels = [&]( label_index &known, int row, const std::vector<std::string> &labels ) {
        const auto [it, fresh] = known.emplace( labels, row );
        if( fresh ) {
            out.write( labels );
        } else {
            out.write( it->second );
        }
    };
    out.member( "tents" );
    out.start_array();
    label_index tent_labels;
    const std::vector<std::string> directions{
        fp3d_ui::text( "North", "北" ), fp3d_ui::text( "Northeast", "东北" ),
        fp3d_ui::text( "East", "东" ), fp3d_ui::text( "Southeast", "东南" ),
        fp3d_ui::text( "South", "南" ), fp3d_ui::text( "Southwest", "西南" ),
        fp3d_ui::text( "West", "西" ), fp3d_ui::text( "Northwest", "西北" )
    };
    fixes.clear();
    for( size_t i = 0; i < items.size(); ++i ) {
        const auto &loc = items[i];
        const int index = static_cast<int>( i );
        if( tent_kit( viewer, loc ) ) {
            out.start_array();
            out.write( index );
            write_labels( tent_labels, index, directions );
            out.end_array();
        }
        if( loc->faults.empty() || !loc.held_by( viewer ) || !loc->is_owned_by( viewer, true ) ) {
            continue;
        }
        for( const fault_id &fault : loc->faults ) {
            for( const fault_fix_id &fix : fault->get_fixes() ) {
                fixes[index].emplace_back( fault, fix );
            }
        }
    }
    out.end_array();
    if( !fixes.empty() ) {
        label_index known;
        out.member( "mending" );
        out.start_array();
        for( const auto &[index, options] : fixes ) {
            std::vector<std::string> labels;
            for( const auto &choice : options ) {
                labels.push_back( choice.second->name.translated() );
            }
            out.start_array();
            out.write( index );
            write_labels( known, index, labels );
            out.end_array();
        }
        out.end_array();
    }
    bool writing = false;
    std::array<label_index, 2> style_labels;
    for( size_t i = 0; i < items.size(); ++i ) {
        const auto &loc = items[i];
        if( !loc.held_by( viewer ) || !loc->type->get_use( "effect_on_conditions" ) ) {
            continue;
        }
        for( const bool beard : { false, true } ) {
            const auto options = realtime::grooming_options( viewer, loc, beard );
            if( options.empty() ) {
                continue;
            }
            if( !writing ) {
                out.member( "grooming" );
                out.start_array();
                writing = true;
            }
            const int index = static_cast<int>( i );
            auto &offer = styles[index];
            offer.beard = beard;
            std::vector<std::string> labels;
            for( const auto &choice : options ) {
                labels.push_back( choice.label );
                offer.keys.push_back( choice.key );
            }
            out.start_array();
            out.write( index );
            out.write( beard );
            write_labels( style_labels[beard], index, labels );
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
        constexpr size_t pour_page_size = 128;
        for( const size_t i : order ) {
            const auto source = realtime::pour_source( items[i] );
            if( !source || !ids.count( source.get_item() ) || !reachable_aboard( viewer, here, source ) ) {
                continue;
            }
            const bool requested = i == first;
            if( !requested && ( !left || static_cast<size_t>( buffer.tellp() ) + ground_bytes >= 1600000 ) ) {
                session.deferred_actions.insert( static_cast<int>( i ) );
                continue;
            }
            size_t skip = requested ? static_cast<size_t>( session.pour_page ) * pour_page_size : 0;
            size_t used = 0;
            auto choices = fp3d_inventory::pour_options( viewer, here, view, items[i],
                           requested ? SIZE_MAX : left + 1 );
            if( !requested && choices.size() > left ) {
                session.deferred_actions.insert( static_cast<int>( i ) );
            }
            std::vector<std::pair<std::string, realtime::liquid_pour>> ground;
            fp3d_inventory::append_map_pours( viewer, here, view, items[i], choices, ground );
            for( auto *list : { &choices, &ground } ) {
                for( auto &[label, plan] : *list ) {
                    if( label.size() > 1024 || ( plan.map_target ?
                        !guest_sees_tile( viewer, *plan.map_target ) :
                        !plan.fixed_tank && !ids.count( plan.destination.get_item() ) ) ) {
                        continue;
                    }
                    if( skip ) {
                        --skip;
                        continue;
                    }
                    if( requested && used >= pour_page_size ) {
                        session.more_pours = true;
                        break;
                    }
                    if( !requested && ( !left || static_cast<size_t>( buffer.tellp() ) + ground_bytes >= 1600000 ) ) {
                        session.deferred_actions.insert( static_cast<int>( i ) );
                        break;
                    }
                    ++used;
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
    if( first < items.size() && ( session.pour_page || session.more_pours ) ) {
        out.member( "pour_source", static_cast<int>( first ) );
        out.member( "pour_page", session.pour_page );
        out.member( "more_pours", session.more_pours );
    }
    if( std::any_of( items.begin(), items.end(), [&]( const auto &food ) {
        return food_kind( viewer, here, food ) != 0;
    } ) ) {
        bool more = false;
        const auto offers = kitchen( viewer, here, items, 0, more );
        if( !offers.empty() ) {
            write_heaters( out, offers, more );
            out.member( "foods" );
            out.start_array();
            std::vector<std::array<int, 3>> outputs;
            for( const size_t i : order ) {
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
                    for( size_t j = 0; j < items.size(); ++j ) {
                        if( outputs.size() >= ( first < items.size() ? 2048u : 512u ) ) {
                            session.deferred_actions.insert( static_cast<int>( i ) );
                            break;
                        }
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
    if( !session.deferred_actions.empty() ) {
        out.member( "deferred_actions", session.deferred_actions );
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
        // Give the tool whose Use menu is open priority over another copy.
        const auto requested = std::find( kits.begin(), kits.end(), static_cast<int>( first ) );
        if( requested != kits.end() ) {
            std::rotate( kits.begin(), requested, requested + 1 );
        }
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
        out.write( group.capacity_kg );
        out.write( group.used_kg );
        out.write( group.max_length_cm );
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
        int option = 0;
    };
    item_location tap;
    item_location vessel;
    std::optional<realtime::vending_session> shop;
    std::optional<realtime::elevator_session> lift;
    map *area = nullptr;
    avatar *customer = nullptr;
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
            if( op == "buy" ) {
                return qty == 1 && offer->shop && offer->area == &here &&
                       offer->customer == &viewer && offer->shop->buy( row.option );
            }
            if( op == "floor" ) {
                return qty == 1 && offer->lift && offer->area == &here &&
                       offer->customer == &viewer && offer->lift->travel( row.option );
            }
            if( op == "vat" || op == "vat_seal" ) {
                return qty <= row.option && realtime::start_vat_load( viewer, here, tile, loc, qty,
                        op == "vat_seal" );
            }
            if( op == "tap" || op == "hang" || op == "untap" || op == "take_vessel" ) {
                using action = realtime::maple_action;
                const auto mode = op == "tap" ? action::tap : op == "hang" ? action::hang :
                                  op == "untap" ? action::remove : action::take;
                const auto &tap = mode == action::tap ? loc : offer->tap;
                const auto &vessel = mode == action::hang ? loc : mode == action::tap ?
                                     row.tinder.loc : offer->vessel;
                return qty == 1 && realtime::start_maple_work( viewer, here, tile, mode, tap, vessel );
            }
            if( op == "load" || op == "fuel" ) {
                return qty <= row.material.count && realtime::transfer_processor( viewer, here, tile,
                       op == "load" ? processor_action::load : processor_action::fuel, { { loc, qty } } );
            }
            if( qty != 1 ) {
                return false;
            }
            if( op == "seal" ) {
                return realtime::seal_vat( viewer, here, tile );
            }
            if( op == "harvest" ) {
                return realtime::start_vat_finish( viewer, here, tile );
            }
            if( op == "gas" ) {
                return realtime::collect_digester_gas( viewer, here, tile );
            }
            if( op == "dry" ) {
                return realtime::prepare_stook( viewer, here, tile );
            }
            if( op == "grain" && here.furn( tile )->has_examine( iexamine::stook_full ) &&
                realtime::stook_remaining( here, tile ) <= 0_turns ) {
                iexamine::stook_full( viewer, tile );
                return true;
            }
            if( op == "mill" ) {
                return realtime::start_mill( here, tile );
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
        job_page window( obj );
        out.member( "rows" );
        out.start_array();
        const auto add = [&]( const std::string &op, const item_location &loc = {},
                              const item_location &tinder = {}, int minutes = 0 ) {
            if( !window.take() ) {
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
            if( here.i_at( tile ).size() > 1024 ) {
                return;
            }
            realtime::bind_processor( processor->batch, here, tile );
            if( !realtime::processor_unchanged( processor->batch, viewer, here ) ) {
                return;
            }
            const auto &fixture = here.furn( tile );
            const auto &surface = here.has_furn( tile ) ?
                                  static_cast<const map_data_common_t &>( fixture.obj() ) :
                                  static_cast<const map_data_common_t &>( here.ter( tile ).obj() );
            const auto extra = [&]( const std::string &op, const std::string &label,
                                    const item_location &material = {}, int option = 0,
                                    const item_location &second = {} ) {
                if( label.empty() || label.size() > 1024 || !window.take() ) {
                    return;
                }
                processor->rows.push_back( { op, source( material, viewer ), source( second, viewer ), option } );
                out.start_array();
                out.write( op == "info" ? "info" : "work" );
                out.write( label );
                out.write( op == "vat" || op == "vat_seal" ? option : 1 );
                out.end_array();
            };
            processor->area = &here;
            processor->customer = &viewer;
            if( surface.has_examine( iexamine::vending ) ) {
                auto shop = realtime::vending_session::open( viewer, here, site );
                if( shop ) {
                    processor->shop.emplace( std::move( *shop ) );
                    auto &sales = *processor->shop;
                    for( size_t i = 0; i < sales.size(); ++i ) {
                        const auto &it = sales.preview( i );
                        extra( sales.money() >= it.price( false ) ? "buy" : "info",
                               string_format( fp3d_ui::text( "Buy %s · %s (balance %s)", "购买 %s · %s（余额 %s）" ),
                                              remove_color_tags( it.tname() ), format_money( it.price( false ) ),
                                              format_money( sales.money() ) ), {}, static_cast<int>( i ) );
                    }
                }
                return;
            }
            if( surface.has_examine( iexamine::elevator ) ) {
                auto lift = realtime::elevator_session::open( viewer, here, site );
                if( lift ) {
                    processor->lift.emplace( std::move( *lift ) );
                    for( int z = -OVERMAP_DEPTH; z <= OVERMAP_HEIGHT; ++z ) {
                        if( z != viewer.posz() && processor->lift->serves( z ) ) {
                            extra( "floor", string_format( fp3d_ui::text( "Go to level %d", "前往楼层 %d" ), z ), {}, z );
                        }
                    }
                }
                return;
            }
            const bool vat_open = surface.has_examine( iexamine::compost_empty ) ||
                                  surface.has_examine( iexamine::fvat_empty );
            if( vat_open ) {
                if( !here.i_at( tile ).empty() ) {
                    extra( "seal", fp3d_ui::text( "Seal and start fermentation", "封存并开始发酵" ) );
                }
                for( const auto &it : viewer.all_items_loc() ) {
                    const int limit = realtime::vat_load_limit( viewer, here, tile, it );
                    if( limit > 0 ) {
                        const auto title = remove_color_tags( it->tname() ) + " ×" + std::to_string( limit );
                        extra( "vat", fp3d_ui::text( "Add ", "投料 " ) + title, it, limit );
                        extra( "vat_seal", fp3d_ui::text( "Add and seal ", "投料并封存 " ) + title, it, limit );
                    }
                }
                return;
            }
            if( surface.has_examine( iexamine::compost_full ) || surface.has_examine( iexamine::fvat_full ) ) {
                const int remaining = realtime::vat_minutes_remaining( viewer, here, tile );
                if( remaining == 0 ) {
                    extra( "harvest", fp3d_ui::text( "Finish fermentation", "收取发酵产物" ) );
                } else if( remaining > 0 ) {
                    extra( "info", string_format( fp3d_ui::text( "Fermentation · %d min left", "发酵剩余 %d 游戏分钟" ),
                                                 remaining ) );
                    if( surface.has_examine( iexamine::compost_full ) &&
                        realtime::digester_days_ready( *here.i_at( tile ).begin() ) > 0 ) {
                        extra( "gas", fp3d_ui::text( "Gather biogas", "收集沼气" ) );
                    }
                }
                return;
            }
            const bool tree = surface.has_examine( iexamine::tree_maple );
            const bool tapped = surface.has_examine( iexamine::tree_maple_tapped );
            const bool stook = surface.has_examine( iexamine::stook_empty );
            const bool mill = surface.has_examine( iexamine::quern_examine );
            if( surface.has_examine( iexamine::stook_full ) ) {
                const auto left = realtime::stook_remaining( here, tile );
                if( left > 0_turns ) {
                    extra( "info", fp3d_ui::text( "Drying · ", "晾晒中 · " ) + to_string_clipped( left ) );
                } else {
                    extra( "grain", fp3d_ui::text( "Collect grain", "收取谷物" ) );
                }
                return;
            }
            if( tree || tapped || stook || mill ) {
                std::vector<item_location> supplies = viewer.all_items_loc();
                for( const auto &p : here.points_in_radius( viewer.pos_bub( here ), 1 ) ) {
                    if( p != tile && guest_sees_tile( viewer, here.get_abs( p ) ) ) {
                        for( item &it : here.i_at( p ) ) {
                            supplies.emplace_back( map_cursor( p ), &it );
                        }
                    }
                }
                if( tree || tapped ) {
                    if( tapped ) {
                        auto *tap = realtime::maple_tap_at( here, tile );
                        if( !tap ) {
                            return;
                        }
                        processor->tap = item_location( map_cursor( tile ), tap );
                        for( item &it : here.i_at( tile ) ) {
                            if( it.will_spill() || it.is_watertight_container() ) {
                                processor->vessel = item_location( map_cursor( tile ), &it );
                                break;
                            }
                        }
                        extra( "untap", fp3d_ui::text( "Remove tap", "拆除采汁嘴" ) );
                        if( processor->vessel ) {
                            extra( "take_vessel", fp3d_ui::text( "Remove container", "取下收集容器" ) );
                            return;
                        }
                    }
                    const item sap( itype_id( "maple_sap" ), calendar::turn_zero );
                    std::vector<item_location> taps;
                    std::vector<item_location> pots;
                    for( const auto &it : supplies ) {
                        if( !it || viewer.is_worn( *it ) || !it->is_owned_by( viewer, true ) ||
                            !realtime_transfer_reachable( it, viewer, 1 ) ) {
                            continue;
                        }
                        if( tree && it->get_quality_nonrecursive( quality_id( "TREE_TAP" ) ) > 0 ) {
                            taps.push_back( it );
                        }
                        if( it->get_remaining_capacity_for_liquid( sap, true ) > 0 ) {
                            pots.push_back( it );
                        }
                    }
                    for( const auto &tap : taps ) {
                        const auto label = fp3d_ui::text( "Tap with ", "安装采汁嘴 " ) + remove_color_tags( tap->tname() );
                        extra( "tap", label, tap );
                        for( const auto &pot : pots ) {
                            extra( "tap", label + " + " + remove_color_tags( pot->tname() ), tap, 0, pot );
                        }
                    }
                    if( tapped ) {
                        for( const auto &pot : pots ) {
                            extra( "hang", fp3d_ui::text( "Hang ", "挂上容器 " ) + remove_color_tags( pot->tname() ), pot );
                        }
                    }
                    return;
                }
                if( mill && ( fixture.id().str() == "f_wind_mill_active" ||
                              fixture.id().str() == "f_water_mill_active" ) ) {
                    extra( "stop", fp3d_ui::text( "Stop mill", "停止磨坊" ) );
                    return;
                }
                if( !here.i_at( tile ).empty() ) {
                    extra( stook ? "dry" : "mill", stook ? fp3d_ui::text( "Dry grain", "晾晒谷物" ) :
                           fp3d_ui::text( "Start mill", "启动磨坊" ) );
                    add( "unload" );
                }
                for( const auto &it : supplies ) {
                    if( it && !viewer.is_worn( *it ) && realtime_transfer_reachable( it, viewer, 1 ) &&
                        ( stook ? realtime::stook_input( *it ) : realtime::mill_lot( *it ) > 0 && !it->rotten() ) ) {
                        add( "load", it );
                    }
                }
                return;
            }
            if( kind == heat_processor::none && !realtime::firing( fixture ) ) {
                return;
            }
            if( realtime::firing( fixture ) ) {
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
        window.write( out );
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
        job_page window( obj );
        out.member( "rows" );
        out.start_array();
        const auto add = [&]( const std::string &op, const std::string &name, int argument, bool enabled ) {
            if( name.size() > 512 || !window.take() ) {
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
        window.write( out );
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
        job_page window( obj );
        out.member( "rows" );
        out.start_array();
        const auto add = [&]( const std::string &op, const std::string &name, bool enabled,
                              item_location loc = item_location() ) {
            if( name.size() > 512 ||
                ( loc && !admission_server::identify_item( *loc ) ) || !window.take() ) {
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
        window.write( out, entity );
    }
    out.end_object();
    return response.str();
}

// A single open socket owns the current page. Rebuild it on health refreshes
// and bind each request to the exact displayed item, even if a row moves.
constexpr size_t weapons_per_page = 32;

static void write_weapon_page( JsonOut &out, avatar &viewer,
                               std::optional<inventory_session::weapon_page> &picker )
{
    out.member( "weapon_pages", true );
    if( !picker ) {
        return;
    }
    const auto installed = viewer.find_bionic_by_uid( picker->uid );
    if( !installed || ( *installed )->powered || ( *installed )->has_weapon() ||
        !( *installed )->can_install_weapon() || picker->entity != viewer.realtime_entity_id() ) {
        picker.reset();
        return;
    }
    auto &page = *picker;
    page.rows.clear();
    page.more = false;
    size_t skip = static_cast<size_t>( page.page ) * weapons_per_page;
    for( auto loc : viewer.all_items_loc() ) {
        if( !can_slot_weapon( viewer, **installed, loc ) ) {
            continue;
        }
        if( !admission_server::identify_item( *loc ) || !loc->realtime_item_id ) {
            continue;
        }
        if( skip > 0 ) {
            --skip;
            continue;
        }
        if( page.rows.size() == weapons_per_page ) {
            page.more = true;
            break;
        }
        page.rows.emplace_back( loc->realtime_item_id, loc );
    }
    out.member( "weapon_page" );
    out.start_object();
    out.member( "uid", page.uid );
    out.member( "page", page.page );
    out.member( "more", page.more );
    out.member( "rows" );
    out.start_array();
    for( const auto &entry : page.rows ) {
        const std::string name = entry.second->tname();
        out.start_array();
        out.write( entry.first );
        out.write( name.size() <= 512 ? name : utf8_wrapper( name ).substr( 0, 127 ).str() + "…" );
        out.end_array();
    }
    out.end_array();
    out.end_object();
}

static void write_abilities( JsonOut &out, avatar &viewer, const character_profile &profile,
                             std::optional<inventory_session::weapon_page> &picker )
{
    if( fp3d_modern_ui::magiclysm_enabled() ) {
        const auto book = fp3d_spell_mode::capture( viewer );
        out.member( "mana", book.mana );
        out.member( "max_mana", book.maximum );
        out.member( "spell_book" );
        out.start_array();
        for( const auto &row : book.spells ) {
            out.start_array();
            out.write( row.id );
            out.write( row.level );
            out.write( row.cost );
            out.write( row.moves );
            out.write( row.range );
            out.write( row.failure );
            out.write( row.favorite );
            out.write( row.automatic );
            if( !row.wand.empty() ) {
                out.write( row.wand );
            }
            out.end_array();
        }
        out.end_array();
    }
    write_weapon_page( out, viewer, picker );
    out.member( "functioning" );
    out.start_array();
    for( const auto &id : viewer.get_functioning_mutations( false, true ) ) {
        if( profile.mutations.count( id ) ) {
            out.start_array();
            out.write( id.str() );
            const bool direct = fp3d_abilities::direct_mutation( viewer, id );
            const bool digging = ( id.str() == "BURROW" || id.str() == "BURROWLARGE" ) &&
                                 !viewer.is_mounted() && !viewer.in_vehicle && !viewer.activity &&
                                 !viewer.in_sleep_state() && !viewer.is_underwater();
            const bool aimed = fp3d_abilities::targeted_mutation( id ) && !viewer.is_mounted() &&
                               !viewer.activity && !viewer.in_sleep_state();
            out.write( ( direct || digging || aimed ) && fp3d_abilities::mutation_ready( viewer, id ) );
            out.write( direct );
            out.end_array();
        }
    }
    out.end_array();
    out.member( "power", units::display( viewer.get_power_level() ) );
    out.member( "max_power", units::display( viewer.get_max_power_level() ) );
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
        out.end_array();
        out.write( row.targeted );
        if( row.spell_cost_kj > 0 ) {
            out.write( row.spell_cost_kj );
        }
        out.end_array();
    }
    out.end_array();
    out.member( "style", viewer.martial_arts_data->selected_style().str() );
    out.member( "hands", viewer.martial_arts_data->keep_hands_free );
    out.member( "styles", fp3d_abilities::available_styles( viewer ) );
}

// Expansion belongs to the viewer, including for containers shared on the ground.
// Keep a bounded, most-recently-edited list so discarded bags do not grow a save indefinitely.
static constexpr size_t max_tree_entries = 256;

static std::string tree_key( std::uint64_t id, int pocket )
{
    return std::to_string( id ) + "/" + std::to_string( pocket );
}

static tree_preferences saved_tree( const avatar &viewer )
{
    tree_preferences result;
    if( const auto *saved = viewer.maybe_get_value( "fp3d_guest_tree" ) ) {
        try {
            if( !json_loader::from_string( saved->str() ).read( result ) || result.size() > max_tree_entries ) {
                return {};
            }
        } catch( const JsonError & ) {
            return {};
        }
    }
    return result;
}

static void remember_tree( tree_preferences &entries, const std::string &key, bool open )
{
    entries.erase( std::remove_if( entries.begin(), entries.end(), [&]( const auto &entry ) {
        return entry.first == key;
    } ), entries.end() );
    if( entries.size() >= max_tree_entries ) {
        entries.erase( entries.begin() );
    }
    entries.emplace_back( key, open );
}

bool inventory_snapshot::expanded( std::uint64_t id, int pocket, bool fallback ) const
{
    const std::string key = tree_key( id, pocket );
    for( const auto &entry : tree ) {
        if( entry.first == key ) {
            return entry.second;
        }
    }
    return fallback;
}

void inventory_snapshot::expand( std::uint64_t id, int pocket, bool open )
{
    remember_tree( tree, tree_key( id, pocket ), open );
    std::ostringstream buffer;
    JsonOut out( buffer );
    out.start_object();
    out.member( "revision", revision );
    out.member( "id", id );
    out.member( "pocket", pocket );
    out.member( "open", open );
    out.end_object();
    tree_pending = "tree:" + buffer.str();
}

static void save_tree( const inventory_session &session, avatar &viewer, map &here, const JsonObject &obj )
{
    obj.allow_omitted_members();
    if( obj.get_member( "revision" ).get_uint64() != session.revision ) {
        return;
    }
    const auto id = obj.get_member( "id" ).get_uint64();
    const int pocket = obj.get_int( "pocket" );
    if( pocket < -1 || ( !id && pocket != -1 ) ) {
        return;
    }
    if( id ) {
        const auto found = std::find_if( session.items.begin(), session.items.end(), [&]( const auto &loc ) {
            return loc && loc->realtime_item_id == id;
        } );
        if( found == session.items.end() || !fp3d_inventory::inspectable( *found, viewer, here ) ||
            pocket >= static_cast<int>( ( *found )->get_all_contained_pockets().size() ) ) {
            return;
        }
    }
    auto prefs = saved_tree( viewer );
    remember_tree( prefs, tree_key( id, pocket ), obj.get_bool( "open" ) );
    std::ostringstream buffer;
    JsonOut out( buffer );
    out.write( prefs );
    viewer.set_value( "fp3d_guest_tree", buffer.str() );
}

void zone_editor::settings::write( JsonOut &out ) const
{
    out.member( "options" );
    out.start_object();
    out.member( "selection", selection );
    out.member( "ignore", ignore );
    out.member( "mods", mods );
    out.member( "molle", molle );
    out.member( "sparse", sparse );
    out.member( "threshold", threshold );
    out.member( "always", always );
    out.end_object();
}

bool zone_editor::settings::read( const JsonObject &obj )
{
    selection = obj.get_string( "selection" );
    ignore = obj.get_bool( "ignore" );
    mods = obj.get_bool( "mods" );
    molle = obj.get_bool( "molle" );
    sparse = obj.get_bool( "sparse" );
    threshold = obj.get_int( "threshold" );
    always = obj.get_bool( "always" );
    return threshold > 0 && selection.size() <= 1024 &&
           std::none_of( selection.begin(), selection.end(), []( unsigned char ch ) {
        return ch < 32 || ch == 127;
    } );
}

// Keep this on the authority. Names and bounds alone don't distinguish a
// reassigned farm plot, a different blueprint or changes to an unload rule.
static std::string zone_stamp( const zone_data &zone )
{
    std::ostringstream buffer;
    JsonOut out( buffer );
    out.start_object();
    out.member( "invert", zone.get_invert() );
    out.member( "temporary", zone.get_temporarily_disabled() );
    if( zone.has_options() ) {
        zone.get_options().serialize( out );
    }
    out.end_object();
    return buffer.str();
}

static std::map<std::string, std::string> zone_seeds( avatar &viewer, map &here )
{
    auto seeds = viewer.cache_get_items_with( "is_seed", &item::is_seed );
    const auto &world = zone_manager::get_manager();
    const auto view = world.guest_loot_view( viewer, viewer.pos_abs() );
    const auto &zones = view ? *view : world;
    const auto storage = zones.get_near( zone_type_id( "LOOT_SEEDS" ), viewer.pos_abs(),
                                         MAX_VIEW_DISTANCE, nullptr, viewer.get_faction()->id );
    for( const auto &pos : storage ) {
        if( !here.inbounds( pos ) || !guest_sees_tile( viewer, pos ) ) {
            continue;
        }
        const auto tile = here.get_bub( pos );
        if( !here.sees_some_items( tile, viewer ) || !here.accessible_items( tile ) ) {
            continue;
        }
        for( item &it : here.i_at( tile ) ) {
            if( it.is_seed() ) {
                seeds.push_back( &it );
            }
        }
    }
    std::map<std::string, std::string> result;
    for( const auto &[id, name, count] : iexamine::get_seed_entries( seeds ) ) {
        result.emplace( id.str(), remove_color_tags( name ) + " × " + std::to_string( count ) );
    }
    return result;
}

static zone_editor::settings read_zone_settings( const zone_options &options )
{
    zone_editor::settings result;
    if( const auto *plot = dynamic_cast<const plot_options *>( &options ) ) {
        result.selection = plot->get_seed().str();
    } else if( const auto *plan = dynamic_cast<const blueprint_options *>( &options ) ) {
        const auto id = plan->get_index();
        if( id.is_valid() ) {
            result.selection = id->group.str();
        }
    } else if( const auto *loot = dynamic_cast<const loot_options *>( &options ) ) {
        result.selection = loot->get_mark();
    } else if( const auto *unload = dynamic_cast<const unload_options *>( &options ) ) {
        result.mods = unload->unload_mods();
        result.molle = unload->unload_molle();
        result.sparse = unload->unload_sparse_only();
        result.threshold = std::max( 1, unload->unload_sparse_threshold() );
        result.always = unload->unload_always();
    } else if( const auto *sorting = dynamic_cast<const ignorable_options *>( &options ) ) {
        result.ignore = sorting->get_ignore_contents();
    }
    return result;
}

// Only validated settings are applied. The peer never supplies an inventory
// pointer, a construction index, a crop marker or a serialized zone_data.
static shared_ptr_fast<zone_options> configured_zone( const zone_type_id &type, const JsonObject &obj,
        const zone_editor &preview, const zone_data *existing, avatar &viewer, map &here )
{
    auto options = zone_options::create( type );
    if( !options->has_options() ) {
        return options;
    }
    zone_editor::settings choice;
    if( !obj.has_object( "options" ) || !choice.read( obj.get_object( "options" ) ) ) {
        return nullptr;
    }
    const auto &value = choice.selection;
    if( auto *plot = dynamic_cast<plot_options *>( options.get() ) ) {
        if( !value.empty() ) {
            const bool keeping = existing && existing->get_type() == type &&
                                 preview.options.selection == value;
            if( !keeping && ( !preview.seeds.count( value ) || !zone_seeds( viewer, here ).count( value ) ) ) {
                return nullptr;
            }
            if( !plot->set_seed( itype_id( value ) ) ) {
                return nullptr;
            }
        }
    } else if( auto *plan = dynamic_cast<blueprint_options *>( options.get() ) ) {
        const construction_group_str_id group( value );
        const auto &projects = get_constructions();
        if( !group.is_valid() || std::none_of( projects.begin(), projects.end(), [&]( const auto &entry ) {
            return entry.group == group && entry.on_display;
        } ) ) {
            return nullptr;
        }
        // As in construction_menu( true ), begin at the first stage of
        // the chosen group and follow its chain to the final construction.
        const auto first = std::find_if( projects.begin(), projects.end(), [&]( const auto &entry ) {
            return entry.group == group;
        } );
        std::set<construction_id> seen;
        const auto final = plan->get_final_construction( projects, first->id, seen );
        return make_shared_fast<blueprint_options>( final->post_terrain, group, final );
    } else if( auto *filter = dynamic_cast<loot_options *>( options.get() ) ) {
        if( utf8_wrapper( value ).length() > 256 ||
            ( type.str() == "LOOT_ITEM_GROUP" && !item_group::group_is_defined( item_group_id( value ) ) ) ) {
            return nullptr;
        }
        filter->set_mark( value );
    } else if( auto *unload = dynamic_cast<unload_options *>( options.get() ) ) {
        unload->configure( choice.mods, choice.molle, choice.sparse, choice.threshold, choice.always );
        if( existing && existing->get_type() == type ) {
            unload->set_mark( dynamic_cast<const unload_options &>( existing->get_options() ).get_mark() );
        }
    } else if( auto *sorting = dynamic_cast<ignorable_options *>( options.get() ) ) {
        sorting->set_ignore_contents( choice.ignore );
    } else {
        return nullptr;
    }
    return options;
}

static std::optional<zone_editor::cargo_id> zone_cargo( const avatar &viewer, map &here,
        const tripoint_abs_ms &pos, const zone_data *existing = nullptr )
{
    if( !viewer.get_faction() || pos.z() != viewer.posz() || !here.inbounds( pos ) ||
        square_dist( pos, viewer.pos_abs() ) > zone_editor::radius || !guest_sees_tile( viewer, pos ) ) {
        return std::nullopt;
    }
    const auto cargo = here.veh_at( here.get_bub( pos ) ).cargo();
    if( !cargo || cargo->part().is_broken() || cargo->part().is_cleaner_on() ) {
        return std::nullopt;
    }
    auto &car = cargo->vehicle();
    if( !car.realtime_entity_id || car.is_locked || car.is_moving() ||
        car.get_owner() != viewer.get_faction()->id ||
        !realtime::ensure_part_identity( car, cargo->part_index() ) ) {
        return std::nullopt;
    }
    if( existing ) {
        const auto range = car.loot_zones.equal_range( cargo->mount_pos() );
        if( std::none_of( range.first, range.second, [&]( const auto &entry ) {
            return &entry.second == existing;
        } ) ) {
            return std::nullopt;
        }
    }
    return zone_editor::cargo_id{ car.realtime_entity_id, cargo->part().realtime_part_id };
}

// Combine references to shared world zones with the requesting character's
// private copy. Never edit or publish another avatar's relative zones.
static std::vector<zone_manager::ref_zone_data> panel_zones( avatar &viewer,
        std::vector<zone_data> &personal )
{
    const auto team = viewer.get_faction()->id;
    auto zones = zone_manager::get_manager().get_zones( team );
    zones.erase( std::remove_if( zones.begin(), zones.end(), []( const zone_data &zone ) {
        return zone.get_is_personal();
    } ), zones.end() );
    for( auto &entry : personal ) {
        if( entry.get_faction() == team ) {
            zones.emplace_back( entry );
        }
    }
    return zones;
}

void inventory_session::capture_zones( avatar &viewer )
{
    decltype( shared_zones ) offered;
    std::vector<std::string> zones;
    std::vector<std::string> factions;
    faction_records learned;
    decltype( camp_sites ) sites;
    for( const snippet_id &id : viewer.get_snippets() ) {
        const auto title = SNIPPET.get_name_by_id( id );
        if( title && !title->empty() && SNIPPET.get_snippet_by_id( id ) ) {
            learned.lore.emplace_back( id.str() );
        }
    }
    for( const auto &id : viewer.get_known_monsters() ) {
        if( !id.is_null() && id.is_valid() ) {
            learned.sightings.emplace_back( id.str() );
        }
    }
    if( viewer.get_faction() ) {
        for( const auto &id : g->get_follower_list() ) {
            npc *person = g->find_npc( id );
            if( !person ) {
                continue;
            }
            std::string report;
            const int mode = follower_contact( viewer, *person, get_map(), &report );
            if( !report.empty() ) {
                learned.followers.emplace_back( id.get_value(), std::array<std::string, 2>{
                    person->get_name(), std::move( report )
                } );
                if( mode && !npc_orders::speaking( *person ) ) {
                    learned.contacts.insert( id.get_value() );
                }
            }
        }
        for( const auto &pos : viewer.camps ) {
            const auto found = overmap_buffer.find_camp( pos.xy() );
            if( !found || ( *found )->camp_omt_pos() != pos ||
                ( *found )->get_owner() != viewer.get_faction()->id ) {
                continue;
            }
            auto &camp = **found;
            std::string status;
            for( const auto &line : faction_reports::camp( camp, viewer ) ) {
                if( !status.empty() ) {
                    status += "\n";
                }
                status += remove_color_tags( line.second );
            }
            learned.camps.push_back( { pos.to_string(), camp.camp_name(), std::move( status ) } );
            sites.emplace_back( pos, camp.get_owner() );
        }
        auto personal = zone_manager::guest_personal_zones( viewer, viewer.pos_abs() );
        for( const zone_data &zone : panel_zones( viewer, personal ) ) {
            if( zone.get_type().is_valid() ) {
                const auto cargo = zone.get_is_vehicle() ?
                                   zone_cargo( viewer, get_map(), zone.get_start_point(), &zone ) : std::nullopt;
                if( !zone.get_is_vehicle() || cargo ) {
                    const int row = static_cast<int>( zones.size() );
                    offered.emplace( row, zone_offer{ zone.get_faction(), zone.get_type(), zone.get_name(),
                                     zone.get_start_point(), zone.get_end_point(), zone.get_enabled(), zone_stamp( zone ),
                                     cargo, zone.get_is_personal() } );
                }
                zones.push_back( ( zone.get_enabled() ? "[+] " : "[-] " ) + zone.get_name() +
                                 " · " + zone.get_type()->name() );
                if( zone.get_is_vehicle() ) {
                    zones.back() += fp3d_ui::text( " (vehicle)", "（车载）" );
                } else if( zone.get_is_personal() ) {
                    zones.back() += fp3d_ui::text( " (personal)", "（个人）" );
                }
                if( zone.has_options() ) {
                    for( const auto &[title, value] : zone.get_options().get_descriptions() ) {
                        zones.back() += "\n" + remove_color_tags( title + value );
                    }
                }
            }
        }
        for( const auto &entry : g->faction_manager_ptr->all() ) {
            if( entry.second.known_by_u || entry.first == viewer.get_faction()->id ) {
                const auto &fac = entry.second;
                std::string report = fac.name;
                if( entry.first != viewer.get_faction()->id ) {
                    report += "\n" + string_format( _( "Attitude to you:           %s" ),
                                                    fac_ranking_text( fac.likes_u ) );
                }
                if( const auto description = fac.describe(); !description.empty() ) {
                    report += "\n" + remove_color_tags( description );
                }
                factions.push_back( std::move( report ) );
            }
        }
    }
    if( shared_zones != offered || zone_names != zones || faction_names != factions ||
        !( records == learned ) || camp_sites != sites ) {
        records = std::move( learned );
        camp_sites = std::move( sites );
        shared_zones = std::move( offered );
        zone_names = std::move( zones );
        faction_names = std::move( factions );
        ++zone_revision;
    }
}

void inventory_session::write_zones( JsonOut &out ) const
{
    out.member( "zone_revision", zone_revision );
    out.member( "faction_zones", zone_names );
    out.member( "editable_zones" );
    out.start_array();
    for( const auto &entry : shared_zones ) {
        out.write( entry.first );
    }
    out.end_array();
    out.member( "faction_names", faction_names );
    out.member( "known_camps", records.camps );
    out.member( "lore", records.lore );
    out.member( "sightings", records.sightings );
    out.member( "faction_followers", records.followers );
    out.member( "faction_contacts", records.contacts );
}

bool faction_records::read( const JsonObject &obj )
{
    *this = {};
    if( ( obj.has_member( "known_camps" ) && !obj.read( "known_camps", camps ) ) ||
        ( obj.has_member( "lore" ) && !obj.read( "lore", lore ) ) ||
        ( obj.has_member( "sightings" ) && !obj.read( "sightings", sightings ) ) ||
        ( obj.has_member( "faction_followers" ) && !obj.read( "faction_followers", followers ) ) ||
        ( obj.has_member( "faction_contacts" ) && !obj.read( "faction_contacts", contacts ) ) ) {
        return false;
    }
    // Sort in the display language, even if the server uses a different locale.
    const auto by_title = []( auto &ids, const auto &title ) {
        std::map<std::string, std::string> titles;
        for( const auto &id : ids ) {
            titles.emplace( id, title( id ) );
        }
        std::stable_sort( ids.begin(), ids.end(), [&]( const auto &a, const auto &b ) {
            return localized_compare( titles.at( a ), titles.at( b ) );
        } );
    };
    by_title( lore, []( const std::string &key ) {
        const auto title = SNIPPET.get_name_by_id( snippet_id( key ) );
        return title ? title->translated() : key;
    } );
    by_title( sightings, []( const std::string &key ) {
        const mtype_id id( key );
        return id.is_valid() ? id->nname() : key;
    } );
    return true;
}

bool inventory_snapshot::read_zones( const std::string &payload )
{
    if( editing_zone || !pending.empty() ) {
        return false;
    }
    try {
        const auto obj = json_loader::from_string( payload.substr( 6 ) ).get_object();
        obj.allow_omitted_members();
        const auto update = obj.get_member( "zone_revision" ).get_uint64();
        decltype( zone_names ) zones;
        decltype( editable_zones ) editable;
        decltype( faction_names ) factions;
        faction_records learned;
        if( obj.get_member( "revision" ).get_uint64() != revision || update <= zone_revision ||
            !obj.read( "faction_zones", zones ) || !obj.read( "editable_zones", editable ) ||
            !obj.read( "faction_names", factions ) || !learned.read( obj ) ||
            ( !editable.empty() && ( *editable.begin() < 0 ||
              static_cast<size_t>( *editable.rbegin() ) >= zones.size() ) ) ) {
            return false;
        }
        zone_names = std::move( zones );
        editable_zones = std::move( editable );
        faction_names = std::move( factions );
        records = std::move( learned );
        zone_revision = update;
        return true;
    } catch( const std::exception & ) {
        return false;
    }
}

void inventory_snapshot::rename_camp( int index, const std::string &name )
{
    if( !pending.empty() || index < 0 || static_cast<size_t>( index ) >= records.camps.size() ||
        !faction_reports::valid_camp_name( name ) ) {
        return;
    }
    std::ostringstream buffer;
    JsonOut out( buffer );
    out.start_object();
    out.member( "revision", revision );
    out.member( "zone_revision", zone_revision );
    out.member( "verb", "rename_camp" );
    out.member( "index", index );
    out.member( "name", name );
    out.end_object();
    pending = buffer.str();
}

static bool rename_known_camp( const inventory_session &session, avatar &viewer, const JsonObject &obj )
{
    const int index = obj.get_int( "index" );
    const auto name = obj.get_string( "name" );
    if( !session.revision || session.panel_actor != viewer.getID().get_value() ||
        viewer.is_dead_state() || viewer.in_sleep_state() || !viewer.get_faction() ||
        session.revision != obj.get_member( "revision" ).get_uint64() ||
        session.zone_revision != obj.get_member( "zone_revision" ).get_uint64() ||
        index < 0 || static_cast<size_t>( index ) >= session.camp_sites.size() ||
        !faction_reports::valid_camp_name( name ) ) {
        return false;
    }
    const auto &[site, owner] = session.camp_sites[index];
    if( !viewer.camps.count( site ) || viewer.get_faction()->id != owner ) {
        return false;
    }
    const auto found = overmap_buffer.find_camp( site.xy() );
    if( !found || ( *found )->camp_omt_pos() != site || ( *found )->get_owner() != owner ||
        ( *found )->camp_name() != session.records.camps[index][1] ) {
        return false;
    }
    ( *found )->set_name( name );
    return true;
}

void inventory_snapshot::toggle_zone( int index )
{
    if( !pending.empty() || !editable_zones.count( index ) ) {
        return;
    }
    std::ostringstream buffer;
    JsonOut out( buffer );
    out.start_object();
    out.member( "revision", revision );
    out.member( "zone_revision", zone_revision );
    out.member( "verb", "toggle_zone" );
    out.member( "index", index );
    out.end_object();
    pending = buffer.str();
}

void inventory_snapshot::edit_zone( int index, bool personal )
{
    if( !pending.empty() || ( index != -1 && !editable_zones.count( index ) ) ) {
        return;
    }
    std::ostringstream buffer;
    JsonOut out( buffer );
    out.start_object();
    out.member( "revision", revision );
    out.member( "zone_revision", zone_revision );
    out.member( "verb", "zone_edit" );
    out.member( "personal", personal );
    out.member( "index", index );
    out.end_object();
    pending = buffer.str();
}

void inventory_snapshot::save_zone( bool remove )
{
    if( !pending.empty() || !editing_zone || ( remove && editing_zone->index < 0 ) ) {
        return;
    }
    std::ostringstream buffer;
    JsonOut out( buffer );
    out.start_object();
    out.member( "revision", revision );
    out.member( "zone_revision", zone_revision );
    out.member( "verb", remove ? "zone_remove" : "zone_save" );
    out.member( "index", editing_zone->index );
    out.member( "name", editing_zone->name );
    out.member( "type", editing_zone->type );
    out.member( "bounds", editing_zone->bounds );
    editing_zone->options.write( out );
    out.member( "vehicle_bound", editing_zone->vehicle_bound );
    out.end_object();
    pending = buffer.str();
}

static bool safe_zone( const zone_data &zone )
{
    return !zone.get_is_displayed() &&
           !zone.get_temporarily_disabled() && !zone.get_type()->hidden;
}

static bool zone_mask_allows( const std::string &mask, const std::array<int, 4> &rect,
                              bool vehicle_bound )
{
    constexpr int r = zone_editor::radius;
    constexpr int w = zone_editor::width;
    if( rect[0] < -r || rect[1] < -r || rect[2] > r || rect[3] > r ||
        rect[0] > rect[2] || rect[1] > rect[3] || mask.size() != w * w ) {
        return false;
    }
    if( vehicle_bound ) {
        return rect[0] == rect[2] && rect[1] == rect[3] &&
               mask[( rect[1] + r ) * w + rect[0] + r] == 'V';
    }
    for( int y = rect[1]; y <= rect[3]; ++y ) {
        for( int x = rect[0]; x <= rect[2]; ++x ) {
            if( mask[( y + r ) * w + x + r] != '.' ) {
                return false;
            }
        }
    }
    return true;
}

static void zone_cells( const avatar &viewer, map &here, zone_editor &preview )
{
    constexpr int r = zone_editor::radius;
    for( int y = -r; y <= r; ++y ) {
        for( int x = -r; x <= r; ++x ) {
            const auto pos = viewer.pos_abs() + point( x, y );
            if( !here.inbounds( pos ) || !guest_sees_tile( viewer, pos ) ) {
                preview.mask += '#';
            } else if( !here.veh_at( here.get_bub( pos ) ) ) {
                preview.mask += '.';
            } else if( const auto cargo = zone_cargo( viewer, here, pos ) ) {
                preview.cargo.emplace( static_cast<int>( preview.mask.size() ), *cargo );
                preview.mask += 'V';
            } else {
                preview.mask += '#';
            }
        }
    }
}

static bool edit_shared_zone( inventory_session &session, avatar &viewer, map &here,
                              const JsonObject &obj, const std::string &verb,
                              std::optional<zone_editor> &preview )
{
    const int index = obj.get_int( "index" );
    if( !session.revision || session.revision != obj.get_member( "revision" ).get_uint64() ||
        session.panel_actor != viewer.getID().get_value() || !viewer.get_faction() ||
        ( obj.has_member( "zone_revision" ) ? obj.get_member( "zone_revision" ).get_uint64() : 0 ) !=
        session.zone_revision || viewer.in_sleep_state() || index < -1 ) {
        return false;
    }
    auto &manager = zone_manager::get_manager();
    const auto faction = viewer.get_faction()->id;
    auto personal = zone_manager::guest_personal_zones( viewer, viewer.pos_abs() );
    const auto zones = panel_zones( viewer, personal );
    zone_data *match = nullptr;
    if( index >= 0 ) {
        const auto offered = session.shared_zones.find( index );
        if( offered == session.shared_zones.end() || offered->second.faction != faction ) {
            return false;
        }
        const auto &expected = offered->second;
        int row = 0;
        for( zone_data &zone : zones ) {
            if( !zone.get_type().is_valid() ) {
                continue;
            }
            if( zone.get_is_personal() == expected.personal &&
                zone.get_is_vehicle() == expected.cargo.has_value() && zone.get_type() == expected.type &&
                zone.get_name() == expected.name && zone.get_start_point() == expected.start &&
                zone.get_end_point() == expected.end && zone.get_enabled() == expected.enabled &&
                zone_stamp( zone ) == expected.options &&
                ( !expected.cargo || zone_cargo( viewer, here, expected.start, &zone ) == expected.cargo ) ) {
                if( row != index || match ) {
                    return false;
                }
                match = &zone;
            }
            ++row;
        }
        if( !match ) {
            return false;
        }
        if( verb == "toggle_zone" ) {
            match->set_enabled( !expected.enabled );
            if( expected.personal ) {
                return zone_manager::store_personal_zones( viewer, personal );
            }
            if( expected.cargo ) {
                manager.cache_vzones( &here );
            } else {
                manager.cache_data( false );
            }
            return true;
        }
        if( !safe_zone( *match ) ) {
            return false;
        }
    }
    const auto origin = viewer.pos_abs();
    if( session.menu_origin != origin || viewer.is_blind() || viewer.activity ) {
        return false;
    }
    zone_editor current;
    current.index = index;
    current.personal = match ? match->get_is_personal() : verb == "zone_edit" ?
                       obj.get_bool( "personal", false ) : session.editing_zone && session.editing_zone->personal;
    if( current.personal ) {
        // Offsets move with the player. No world information is needed for this grid.
        current.mask.assign( zone_editor::width * zone_editor::width, '.' );
    } else {
        zone_cells( viewer, here, current );
    }
    current.vehicle_bound = match && match->get_is_vehicle();
    if( match ) {
        const auto a = match->get_start_point() - origin;
        const auto b = match->get_end_point() - origin;
        current.bounds = { a.x(), a.y(), b.x(), b.y() };
        if( a.z() || b.z() || !zone_mask_allows( current.mask, current.bounds, current.vehicle_bound ) ) {
            return false;
        }
        current.name = match->get_name();
        current.type = match->get_type().str();
        current.options = read_zone_settings( match->get_options() );
    }
    if( verb == "zone_edit" ) {
        if( !current.personal ) {
            current.seeds = zone_seeds( viewer, here );
        }
        if( match && current.type == "FARM_PLOT" && !current.options.selection.empty() ) {
            const itype_id seed( current.options.selection );
            if( seed.is_valid() ) {
                current.seeds.emplace( seed.str(), item::nname( seed ) );
            }
        }
        preview = std::move( current );
        return true;
    }
    if( !session.editing_zone || session.editing_zone->index != index ||
        session.editing_zone->personal != current.personal ) {
        return false;
    }
    if( verb == "zone_remove" ) {
        if( current.personal && match ) {
            const auto found = std::find_if( personal.begin(), personal.end(), [&]( const zone_data &entry ) {
                return &entry == match;
            } );
            if( found == personal.end() ) {
                return false;
            }
            personal.erase( found );
            return zone_manager::store_personal_zones( viewer, personal );
        }
        if( !match || !manager.remove( *match ) ) {
            return false;
        }
        manager.cache_data( false );
        return true;
    }
    std::array<int, 4> bounds{};
    const auto name = obj.get_string( "name" );
    const zone_type_id type( obj.get_string( "type" ) );
    const bool vehicle_bound = obj.get_bool( "vehicle_bound", false );
    if( verb != "zone_save" || !obj.read( "bounds", bounds ) ||
        ( match && current.vehicle_bound != vehicle_bound ) ||
        !zone_mask_allows( session.editing_zone->mask, bounds, vehicle_bound ) ||
        !zone_mask_allows( current.mask, bounds, vehicle_bound ) ||
        name.size() > 96 || name.find_first_not_of( ' ' ) == std::string::npos ||
        std::any_of( name.begin(), name.end(), []( unsigned char c ) {
            return c < 32 || c == 127 || c == '<' || c == '>';
        } ) || !type.is_valid() || type->hidden || !manager.has_type( type ) ||
        ( current.personal && ( vehicle_bound || !type->can_be_personal ) ) ) {
        return false;
    }
    if( vehicle_bound ) {
        const int cell = ( bounds[1] + zone_editor::radius ) * zone_editor::width + bounds[0] + zone_editor::radius;
        const auto offered = session.editing_zone->cargo.find( cell );
        const auto live = current.cargo.find( cell );
        if( offered == session.editing_zone->cargo.end() || live == current.cargo.end() ||
            offered->second != live->second || ( match && bounds != current.bounds ) ||
            type.str() == "FARM_PLOT" || type.str() == "CONSTRUCTION_BLUEPRINT" ) {
            return false;
        }
    }
    const auto options = configured_zone( type, obj, *session.editing_zone, match, viewer, here );
    if( !options ) {
        return false;
    }
    const auto start = origin + point( bounds[0], bounds[1] );
    const auto end = origin + point( bounds[2], bounds[3] );
    for( const zone_data &zone : zones ) {
        if( &zone != match && current.personal == zone.get_is_personal() && zone.get_type() == type &&
            zone.get_start_point() == start && zone.get_end_point() == end ) {
            return false;
        }
    }
    if( current.personal ) {
        zone_data changed( name, type, faction, match && match->get_invert(),
                           !match || match->get_enabled(), start - origin, end - origin, options );
        changed.update_cached_shift( origin );
        if( match ) {
            *match = std::move( changed );
        } else {
            personal.push_back( std::move( changed ) );
        }
        return zone_manager::store_personal_zones( viewer, personal );
    }
    if( match ) {
        // Keep ordering, inversion and enabled state on an edit.
        manager.zone_edited( *match );
        *match = zone_data( name, type, faction, match->get_invert(), match->get_enabled(), start, end, options );
        if( vehicle_bound ) {
            match->set_is_vehicle( true );
            manager.cache_vzones( &here );
        } else {
            manager.cache_data( false );
        }
    } else {
        if( zones.size() >= 1024 ) {
            return false;
        }
        manager.add( name, type, faction, false, true, start, end, options, true, &here );
    }
    return true;
}

void guest_diary_export::start( const inventory_snapshot &panel, clock::time_point now )
{
    if( !panel.diary_entry || panel.diary_entry->count <= 0 || !panel.pending.empty() ) {
        return;
    }
    *this = {};
    version = panel.diary_entry->version;
    count = panel.diary_entry->count;
    next = now + std::chrono::milliseconds( 120 );
}

void guest_diary_export::update( inventory_snapshot &panel, clock::time_point now )
{
    if( !active() ) {
        return;
    }
    if( !sequence ) {
        if( now >= next && panel.pending.empty() ) {
            panel.request_diary( "read", page );
            sequence = panel.diary_request;
            next = now + std::chrono::seconds( 5 );
        }
        return;
    }
    if( panel.diary_received != sequence ) {
        if( now >= next ) {
            status = fp3d_ui::text( "Diary export timed out.", "日记导出超时。" );
            count = 0;
        }
        return;
    }
    const auto &entry = panel.diary_entry;
    if( !panel.diary_error.empty() || !entry || entry->version != version ||
        entry->count != count || entry->index != page ) {
        status = fp3d_ui::text( "Diary changed. Reload before exporting.", "日记已变化，请重新读取后导出。" );
        count = 0;
        return;
    }
    contents += remove_color_tags( entry->heading ) + "\n\n";
    for( const auto &line : entry->changes ) {
        contents += remove_color_tags( line ) + "\n";
    }
    contents += entry->text + "\n\n\n";
    if( contents.size() > 16 * 1024 * 1024 ) {
        status = fp3d_ui::text( "Diary export is too large.", "日记导出内容过大。" );
        count = 0;
    } else if( ++page == count ) {
        finish();
        count = 0;
        contents.clear();
    } else {
        sequence = 0;
        next = now + std::chrono::milliseconds( 120 );
    }
}

void guest_diary_export::finish()
{
    const auto dir = PATH_INFO::user_dir_path() / "diaries";
    const auto stamp = std::chrono::duration_cast<std::chrono::milliseconds>(
                           std::chrono::system_clock::now().time_since_epoch() ).count();
    const auto path = dir / ( "guest-diary-" + std::to_string( stamp ) + ".txt" );
    if( !assure_dir_exist( dir ) || file_exist( path ) ||
        !write_to_file( path, [&]( std::ostream &output ) {
            output << contents;
        }, nullptr ) ) {
        status = fp3d_ui::text( "Could not save diary.", "日记保存失败。" );
        return;
    }
    saved_path = path.generic_u8string();
    status = string_format( fp3d_ui::text( "Saved to %s", "已保存到 %s" ), saved_path );
}

// Guest diaries travel with the character. Never load or store the host's diary file.
static std::string diary_reply( avatar &viewer, const JsonObject &request, std::uint64_t revision )
{
    request.allow_omitted_members();
    if( request.get_member( "revision" ).get_uint64() != revision ) {
        return {};
    }
    const std::string op = request.get_string( "op" );
    const int index = request.get_int( "index" );
    const auto sequence = request.get_member( "sequence" ).get_uint64();
    const bool append = op == "new";
    const bool reading = op == "read";
    if( !sequence || ( !append && !reading && op != "edit" && op != "delete" ) ) {
        return {};
    }
    std::ostringstream buffer;
    JsonOut out( buffer );
    out.start_object();
    out.member( "revision", revision );
    out.member( "sequence", sequence );
    const auto fail = [&]( const std::string &message ) {
        out.member( "error", message );
        out.end_object();
        return "diary:" + buffer.str();
    };

    diary book;
    std::uint64_t version = 0;
    if( const auto *saved = viewer.maybe_get_value( "fp3d_guest_diary" ) ) {
        const auto data = json_loader::from_string( saved->str() );
        const auto object = data.get_object();
        object.allow_omitted_members();
        version = object.get_member( "version" ).get_uint64();
        const auto contents = object.get_member( "book" );
        book.deserialize( contents );
        const auto fields = contents.get_object();
        fields.allow_omitted_members();
        if( book.page_count() != fields.get_array( "pages" ).size() ) {
            return fail( fp3d_ui::text( "Diary could not be loaded.", "无法读取日记，原记录已保留。" ) );
        }
    }
    if( ( !reading && request.get_member( "version" ).get_uint64() != version ) ||
        index < -1 || ( index == -1 && !reading && !append ) || ( append && index != -1 ) ||
        index >= static_cast<int>( book.page_count() ) ) {
        return fail( fp3d_ui::text( "Diary changed. Reload before editing.", "日记已变化，请重新读取后编辑。" ) );
    }
    if( append ) {
        book.new_page( viewer );
    }
    book.set_opened_page( index );
    if( !reading ) {
        if( op == "delete" ) {
            book.delete_page();
        } else {
            const std::string text = request.get_string( "text" );
            if( text.size() > 8192 || text.find( '\0' ) != std::string::npos ) {
                return fail( fp3d_ui::text( "Entry exceeds the limit.", "日记内容超出限制。" ) );
            }
            book.set_page_text( text );
        }
        std::ostringstream storage;
        JsonOut save( storage );
        save.start_object();
        save.member( "version", ++version );
        save.member( "book" );
        save.start_object();
        book.serialize( save );
        save.end_object();
        save.end_object();
        if( storage.tellp() > 1024 * 1024 ) {
            return fail( fp3d_ui::text( "Diary full. Shorten or delete an entry.", "日记已满，请缩短内容或删除旧记录。" ) );
        }
        viewer.set_value( "fp3d_guest_diary", storage.str() );
    }
    out.member( "version", version );
    out.member( "index", book.get_opened_page_num() );
    out.member( "count", static_cast<int>( book.page_count() ) );
    out.member( "heading", book.get_head_text() );
    out.member( "text", book.get_page_text() );
    out.member( "changes", book.get_change_list() );
    out.end_object();
    return "diary:" + buffer.str();
}

void inventory_snapshot::request_diary( const std::string &op, int index, const std::string &text )
{
    if( !pending.empty() || ( !diary_entry && op != "read" ) ) {
        return;
    }
    std::ostringstream buffer;
    JsonOut out( buffer );
    out.start_object();
    out.member( "revision", revision );
    out.member( "sequence", ++diary_request );
    out.member( "op", op );
    out.member( "index", index );
    out.member( "version", diary_entry ? diary_entry->version : 0 );
    out.member( "text", text );
    out.end_object();
    if( text.size() > 8192 || buffer.tellp() > 12282 ) {
        diary_error = fp3d_ui::text( "Entry too long. Shorten it and retry.", "内容过长，请缩短后重试。" );
        return;
    }
    diary_error.clear();
    pending = "diary:" + buffer.str();
}

bool inventory_snapshot::read_diary( const std::string &payload )
{
    if( payload.compare( 0, 6, "diary:" ) != 0 || payload.size() > 1024 * 1024 ) {
        return false;
    }
    try {
        const auto obj = json_loader::from_string( payload.substr( 6 ) ).get_object();
        obj.allow_omitted_members();
        if( !diary_request || diary_received == diary_request ||
            obj.get_member( "revision" ).get_uint64() != revision ||
            obj.get_member( "sequence" ).get_uint64() != diary_request ) {
            return false;
        }
        diary_error = obj.get_string( "error", "" );
        if( diary_error.empty() ) {
            diary_view entry;
            entry.index = obj.get_int( "index" );
            entry.count = obj.get_int( "count" );
            entry.version = obj.get_member( "version" ).get_uint64();
            entry.heading = obj.get_string( "heading" );
            entry.text = obj.get_string( "text" );
            if( entry.count < 0 || entry.index < -1 || entry.index >= entry.count ||
                ( entry.index == -1 ) != ( entry.count == 0 ) || entry.text.size() > 8192 ||
                !obj.read( "changes", entry.changes ) ) {
                return false;
            }
            diary_entry = std::move( entry );
        }
        diary_received = diary_request;
        return true;
    } catch( const std::exception & ) {
        return false;
    }
}

static void write_missions( JsonOut &out, const fp3d_journal::model &journal )
{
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
}

static bool read_missions( const JsonObject &obj, fp3d_journal::model &journal )
{
    for( const JsonArray row : obj.get_array( "missions" ) ) {
        if( row.size() != 7 || journal.missions.size() >= 4096 || row.get_int( 1 ) < 0 ||
            row.get_int( 1 ) > 2 ) {
            return false;
        }
        journal.missions.push_back( { row.get_int( 0 ), row.get_int( 1 ), row[2].get_bool(),
                                      row.get_string( 3 ), row.get_string( 4 ),
                                      row.get_string( 5 ), row.get_string( 6 ) } );
    }
    return true;
}

bool inventory_snapshot::read_journal( const std::string &payload )
{
    try {
        const auto obj = json_loader::from_string( payload.substr( 8 ) ).get_object();
        // An obsolete packet is discarded before parsing its possibly large lists.
        obj.allow_omitted_members();
        const auto update = obj.get_member( "journal_revision" ).get_uint64();
        fp3d_journal::model fresh;
        decltype( kills ) counts;
        if( obj.get_member( "revision" ).get_uint64() != revision || update <= journal_revision ||
            !read_missions( obj, fresh ) || !obj.read( "guest_kills", counts ) ) {
            return false;
        }
        if( obj.has_member( "guest_achievements" ) ) {
            std::vector<std::string> awards;
            if( !obj.read( "guest_achievements", awards ) ) {
                return false;
            }
            earned_achievements = std::move( awards );
        }
        journal.missions = std::move( fresh.missions );
        kills = std::move( counts );
        journal_revision = update;
        return true;
    } catch( const std::exception & ) {
        return false;
    }
}

std::string inventory_session::handle( avatar &viewer, map &here, const std::string &payload,
        const std::set<tripoint_abs_omt> &surveyed, std::chrono::milliseconds action_time )
{
    const scoped_crafter crafter( viewer );
    const scoped_item_viewer names( viewer );
    const auto now = std::chrono::steady_clock::now();
    if( payload.compare( 0, 5, "mode:" ) == 0 ) {
        const auto split = payload.find( ':', 5 );
        if( !viewer.is_dead_state() && payload.size() <= 256 && split != std::string::npos ) {
            weapon_mode::select( viewer, payload.substr( 5, split - 5 ), payload.substr( split + 1 ) );
        }
        return {};
    }
    if( payload.compare( 0, 5, "talk:" ) == 0 ) {
        if( payload.size() > 8192 || now < next_request ) {
            return {};
        }
        next_request = now + std::chrono::milliseconds( 100 );
        return talk( viewer, here, payload, action_time );
    }
    // A route preview may browse the same read-only survey during a conversation.
    if( conversation && payload.compare( 0, 6, "atlas:" ) != 0 ) {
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
            // An inventory refresh can supersede a map request in flight. Consume all
            // four fields before rejecting it so the JSON reader sees no unread data.
            const auto requested_revision = request.get_member( "revision" ).get_uint64();
            if( !request.read( "center", center ) || requested_revision != revision ||
                !atlas_bounds( center, radius ) ||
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
            std::optional<tripoint_abs_omt> overlap;
            if( request.has_member( "overlap" ) ) {
                tripoint_abs_omt previous;
                if( !request.read( "overlap", previous ) || !atlas_bounds( previous, radius ) ||
                    previous.z() != center.z() ) {
                    return {};
                }
                overlap = previous;
                out.member( "overlap", previous );
            }
            write_atlas( out, *this, viewer, surveyed, center, radius, offset, overlap );
            out.end_object();
            return buffer.str();
        } catch( const std::exception & ) {
            return {};
        }
    }
    if( payload.compare( 0, 6, "zones:" ) == 0 ) {
        if( !revision || now < next_zones || payload.size() > 47 || viewer.is_dead_state() ||
            panel_actor != viewer.getID().get_value() ) {
            return {};
        }
        const auto prefix = "zones:" + std::to_string( revision ) + ":";
        if( payload.compare( 0, prefix.size(), prefix ) != 0 ) {
            return {};
        }
        next_zones = now + std::chrono::milliseconds( 400 );
        capture_zones( viewer );
        if( payload == prefix + std::to_string( zone_revision ) ) {
            return {};
        }
        std::ostringstream buffer;
        JsonOut out( buffer );
        out.start_object();
        out.member( "revision", revision );
        write_zones( out );
        out.end_object();
        return "zones:" + buffer.str();
    }
    if( payload.compare( 0, 8, "journal:" ) == 0 ) {
        if( !revision || now < next_journal || payload.size() > 28 || viewer.is_dead_state() ||
            panel_actor != viewer.getID().get_value() ) {
            return {};
        }
        next_journal = now + std::chrono::milliseconds( 400 );
        std::ostringstream buffer;
        JsonOut out( buffer );
        out.start_object();
        out.member( "revision", revision );
        write_missions( out, fp3d_journal::capture( viewer, here, false ) );
        out.member( "guest_kills", kill_tracker( viewer ).kills );
        out.member( "guest_achievements", realtime::earned_achievements( viewer ) );
        if( last_journal != buffer.str() ) {
            last_journal = buffer.str();
            ++journal_revision;
        } else if( payload == "journal:" + std::to_string( journal_revision ) ) {
            return {};
        }
        out.member( "journal_revision", journal_revision );
        out.end_object();
        return "journal:" + buffer.str();
    }
    if( payload.compare( 0, 7, "health:" ) == 0 ) {
        if( !revision || panel_actor != viewer.getID().get_value() || now < next_health ||
            payload.size() > 27 || viewer.is_dead_state() ) {
            return {};
        }
        next_health = now + std::chrono::milliseconds( 225 );
        character_profile profile;
        profile.capture( viewer );
        // Localized names and descriptions already belong to the opening revision.
        for( auto &skill : profile.skills ) {
            skill.description.clear();
        }
        std::ostringstream buffer;
        JsonOut out( buffer );
        out.start_object();
        out.member( "revision", revision );
        profile.write( out );
        write_abilities( out, viewer, profile, bionic_weapons );
        out.member( "slots", fp3d_inventory::slot_names( viewer ) );
        out.member( "portrait", tilecontext ? tilecontext->peer_layers( viewer ) :
                    std::vector<std::string>{ viewer.male ? "player_male" : "player_female" } );
        out.member( "morale_level", viewer.get_morale_level() );
        out.member( "morale_rows", viewer.morale->contributions() );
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
    if( payload.compare( 0, 8, "kitchen:" ) == 0 ) {
        if( !revision || panel_actor != viewer.getID().get_value() || viewer.is_dead_state() ||
            payload.size() > 256 || now < next_heaters ) {
            return {};
        }
        try {
            const auto obj = json_loader::from_string( payload.substr( 8 ) ).get_object();
            obj.allow_omitted_members();
            const int page = obj.get_int( "page" );
            if( obj.get_member( "revision" ).get_uint64() != revision || page < 0 ) {
                return {};
            }
            const bool current = obj.get_member( "items" ).get_uint64() == item_revision;
            // Only walk adjacent pages. A lost response may be requested again.
            if( current && page > 1 && std::abs( page - last_heater_page ) > 1 ) {
                return {};
            }
            next_heaters = now + std::chrono::milliseconds( 80 );
            std::ostringstream buffer;
            JsonOut out( buffer );
            out.start_object();
            out.member( "revision", revision );
            out.member( "items", item_revision );
            out.member( "sequence", obj.get_member( "sequence" ).get_uint64() );
            out.member( "page", page );
            if( current ) {
                bool more = false;
                const auto offers = kitchen( viewer, here, items, page, more );
                write_heaters( out, offers, more );
                if( !offers.empty() ) {
                    last_heater_page = page;
                }
            }
            out.end_object();
            return "kitchen:" + buffer.str();
        } catch( const JsonError & ) {
            return {};
        }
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
        std::optional<keg_offer> current_keg, current_pump;
        toolmod_offers current_toolmods;
        gunmod_offers current_gunmods;
        study_offers current_lessons;
        robot_offers current_robots;
        realtime::phone_batch current_recovery;
        operation_offers current_operations;
        cell_offers current_cells;
        game_offers current_invitations;
        realtime::corpse_batch current_corpses;
        decltype( placement_sites ) current_sites;
        inventory_session::container_offers current_containers;
        write_rows( out, buffer, viewer, here, *this, current_containers, view, current, item_parts, current_styles, current_fixes,
                    current_documents, current_outfits, current_pours, current_tanks, current_toolmods,
                    current_gunmods, current_lessons, current_robots,
                    current_recovery, current_operations, current_cells, current_invitations, focus, current_keg,
                    current_pump, current_sites, current_corpses );
        const auto rows = buffer.str().substr( start );
        const auto same_offer = []( const realtime::corpse_offer &a, const realtime::corpse_offer &b ) {
            return a.target && b.target && a.target == b.target && a.methods == b.methods;
        };
        if( rows != last_items || !std::equal( current_corpses.offers.begin(), current_corpses.offers.end(),
                                             corpses.offers.begin(), corpses.offers.end(), same_offer ) ||
            current_styles != styles || current_fixes != fixes ||
            current_operations != operations || current_cells != cells || current_invitations != invitations ||
            current_documents != documents || current_outfits != outfits || current_pours != pours ||
            !( current_keg == keg ) || !( current_pump == pump ) || current_tanks != tanks || current_toolmods != toolmods ||
            current_gunmods != gunmods || current_lessons != lessons || current_robots != robots ||
            current_recovery.phones != recovery.phones || current_recovery.laptops != recovery.laptops ||
            current_recovery.program != recovery.program ||
            menu_origin != viewer.pos_abs() ) {
            menu_origin = viewer.pos_abs();
            worn_layers = viewer.top_items_loc();
            outfits = std::move( current_outfits );
            pours = std::move( current_pours );
            tanks = std::move( current_tanks );
            keg = std::move( current_keg );
            pump = std::move( current_pump );
            toolmods = std::move( current_toolmods );
            gunmods = std::move( current_gunmods );
            lessons = std::move( current_lessons );
            robots = std::move( current_robots );
            recovery = std::move( current_recovery );
            operations = std::move( current_operations );
            containers = std::move( current_containers );
            cells = std::move( current_cells );
            invitations = std::move( current_invitations );
            documents = std::move( current_documents );
            fixes = std::move( current_fixes );
            styles = std::move( current_styles );
            corpses = std::move( current_corpses );
            placement_sites = std::move( current_sites );
            ++item_revision;
            last_heater_page = 0;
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
    const bool diary_action = payload.compare( 0, 6, "diary:" ) == 0;
    if( diary_action || payload.compare( 0, 5, "tree:" ) == 0 ) {
        if( !revision || panel_actor != viewer.getID().get_value() || viewer.is_dead_state() ||
            payload.size() > ( diary_action ? 12288u : 256u ) ) {
            return {};
        }
        try {
            if( diary_action ) {
                if( now < next_diary ) {
                    return {};
                }
                next_diary = now + std::chrono::milliseconds( 80 );
                return diary_reply( viewer, json_loader::from_string( payload.substr( 6 ) ).get_object(), revision );
            }
            save_tree( *this, viewer, here, json_loader::from_string( payload.substr( 5 ) ).get_object() );
        } catch( const std::exception & ) {
            return {};
        }
        return {};
    }
    // A full selection includes up to 2048 row numbers and matching
    // [persistent id, count] pairs. Keep the smaller limit on other verbs.
    if( payload.size() > 96 * 1024 || viewer.is_dead_state() ) {
        return {};
    }
    // Ordered delivery can bunch a valid response-bound click behind a
    // previous request. Allow one such burst, keeping the sustained limit.
    if( now < next_request && ( ( payload != "open" && ( payload.empty() || payload.front() != '{' ) ) ||
                                next_request - now > std::chrono::milliseconds( 120 ) ) ) {
        return {};
    }
    next_request = std::max( now, next_request ) + std::chrono::milliseconds( 120 );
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
    bool page_turn = false;
    int turn = 0;
    std::optional<zone_editor> preview_zone;
    std::string feedback;
    std::string description;
    std::uint64_t use_item = 0;
    std::optional<fp3d_inventory::pickup_source_key> placement_focus;
    std::optional<weapon_page> next_weapons;
    std::shared_ptr<implant_target_offer> new_implant_targets;
    int selected_person = -1;
    bool start_dialogue = false;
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
        item_offsets.clear();
        robot_page = 0;
        pickup_page = 0;
        action_source = item_location();
        study_page = 0;
        pour_page = 0;
        document_reader = item_location();
        document_page = 0;
        workbench.clear();
        focus.reset();
    } else {
        try {
            const auto obj = json_loader::from_string( payload ).get_object();
            // A stale offer or item revision rejects the request before
            // reading the remaining verb-specific fields.
            obj.allow_omitted_members();
            const auto verb = obj.get_string( "verb" );
            const bool bulk_pickup = verb == "pickup_many" && obj.has_array( "indices" ) &&
                                     obj.has_array( "pickup_ids" ) && obj.get_array( "indices" ).size() <= 2048 &&
                                     obj.get_array( "pickup_ids" ).size() == obj.get_array( "indices" ).size();
            if( payload.size() > 12288 && !bulk_pickup &&
                ( ( verb != "wash" && verb != "batch_heat" && verb != "place" && verb != "insert" ) ||
                  !obj.has_array( "indices" ) || !obj.has_array( "stacks" ) ||
                  obj.get_array( "indices" ).size() > 2048 || obj.get_array( "stacks" ).size() > 2048 ) ) {
                return {};
            }
            page_turn = verb == "inventory_page";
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
            if( verb == "spell_favorite" ) {
                if( revision && obj.get_member( "revision" ).get_uint64() == revision &&
                    panel_actor == viewer.getID().get_value() && fp3d_modern_ui::magiclysm_enabled() ) {
                    const spell_id id( obj.get_string( "id" ) );
                    const int value = obj.get_int( "value" );
                    if( ( value == 0 || value == 1 ) && viewer.magic->knows_spell( id ) &&
                        viewer.magic->is_favorite( id ) != ( value == 1 ) ) {
                        viewer.magic->toggle_favorite( id );
                    }
                }
            } else if( verb == "build_preview" || verb == "build_at" ) {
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
                    const recipe_id key( obj.get_string( "id" ) );
                    if( obj.has_member( "favorite" ) ) {
                        if( key.is_valid() && !key->obsolete && !key->is_nested() &&
                            viewer.get_group_available_recipes().contains( &*key ) ) {
                            const std::string flag = "fp3d_favorite_" + key.str();
                            if( obj.get_bool( "favorite" ) ) {
                                viewer.set_value( flag, "1" );
                            } else {
                                viewer.remove_value( flag );
                            }
                        }
                        return recipe_preview( viewer, recipe_id( "" ), batch, revision );
                    }
                    return recipe_preview( viewer, key, batch, revision );
                } else if( get_creature_tracker().continuous_projection() ) {
                    const auto response = step_craft( viewer, here, obj, verb == "craft_choice", feedback );
                    if( !response.empty() ) {
                        return response;
                    }
                } else {
                    feedback = fp3d_ui::text( "Realtime crafting unavailable.", "实时制作不可用。" );
                }
            } else if( verb == "bionic_weapons" ) {
                const auto key = obj.get_member( "uid" ).get_uint64();
                const int page = obj.get_int( "value" );
                bool ok = false;
                if( revision && panel_actor == viewer.getID().get_value() &&
                    obj.get_member( "revision" ).get_uint64() == revision && !viewer.activity &&
                    !viewer.in_sleep_state() && key <= std::numeric_limits<unsigned>::max() ) {
                    const unsigned uid = static_cast<unsigned>( key );
                    const auto installed = viewer.find_bionic_by_uid( uid );
                    const bool current = bionic_weapons && bionic_weapons->uid == uid &&
                                         bionic_weapons->entity == viewer.realtime_entity_id();
                    if( installed && ( *installed )->id.str() == obj.get_string( "id" ) &&
                        !( *installed )->powered && !( *installed )->has_weapon() &&
                        ( *installed )->can_install_weapon() ) {
                        ok = page == 0 || ( current && ( page == -1 ||
                             page == bionic_weapons->page - 1 ||
                             ( bionic_weapons->more && page == bionic_weapons->page + 1 ) ) );
                        if( ok && page >= 0 ) {
                            next_weapons = weapon_page{ uid, viewer.realtime_entity_id(), page, false, {} };
                        }
                    }
                }
                if( !ok ) {
                    feedback = fp3d_ui::text( "Weapon list unavailable.", "武器列表已失效。" );
                }
            } else if( verb == "bionic_targets" || verb == "bionic_target" ||
                       verb == "bionic_water_page" || verb == "bionic_fill" ) {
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
                            if( verb == "bionic_target" && option == -1 ) {
                                ok = true;
                            } else if( used->water ) {
                                ok = choose_extraction( viewer, here, **bio, *used, verb, option );
                                if( ok && verb != "bionic_fill" ) {
                                    new_implant_targets = std::move( used );
                                }
                            } else if( verb == "bionic_target" ) {
                                ok = commit_implant_site( viewer, here, **bio, *used, option );
                            }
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
                if( revision && panel_actor == viewer.getID().get_value() &&
                    obj.get_member( "revision" ).get_uint64() == revision && !viewer.activity &&
                    !viewer.in_sleep_state() ) {
                    if( verb == "mutation" ) {
                        const trait_id id( id_text );
                        ok = fp3d_abilities::direct_mutation( viewer, id ) && value == !viewer.has_active_mutation( id ) &&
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
                                    } else if( value >= 0 && bionic_weapons && bionic_weapons->uid == uid &&
                                               bionic_weapons->entity == viewer.realtime_entity_id() &&
                                               static_cast<size_t>( value ) < bionic_weapons->rows.size() &&
                                               obj.get_int( "page", -1 ) == bionic_weapons->page ) {
                                        auto &[id, loc] = bionic_weapons->rows[value];
                                        if( obj.has_member( "weapon" ) && obj.get_member( "weapon" ).get_uint64() == id &&
                                            can_slot_weapon( viewer, bio, loc ) && loc->realtime_item_id == id &&
                                            bio.install_weapon( *loc ) ) {
                                            loc.remove_item();
                                            viewer.invalidate_crafting_inventory();
                                            ok = true;
                                        }
                                    }
                                }
                            } else if( installed && ( *installed )->id.str() == id_text &&
                                ( fuel ? value != 0 : direct_power( viewer, **installed ) &&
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
            } else if( verb == "note_rule" ) {
                if( !change_note_rule( *this, viewer, obj ) ) {
                    feedback = fp3d_ui::text( "Note rule unavailable.", "无法修改此标记规则。" );
                }
            } else if( verb == "note" ) {
                const tripoint_abs_omt tile( obj.get_int( "x" ), obj.get_int( "y" ), obj.get_int( "z" ) );
                const auto text = obj.get_string( "text" );
                if( obj.get_member( "revision" ).get_uint64() != revision ||
                    !atlas_bounds( tile, 4 ) || map_vision( shared_map, surveyed, tile ) == om_vision_level::unseen ||
                    text.size() > 512 || text.find( '\0' ) != std::string::npos ) {
                    feedback = fp3d_ui::text( "Marker not saved.", "标记未保存。" );
                } else if( text.empty() ) {
                    viewer.remove_value( marker_key( tile ) );
                    if( discoveries.count( tile ) ) {
                        viewer.set_value( "fp3d_hide_" + extra_key( tile ), "1" );
                    }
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
                const bool use_bench = obj.get_bool( "workbench", false );
                const auto key = use_bench && here.inbounds( tile ) ?
                                 realtime::workbench_key( viewer, here, here.get_bub( tile ) ) : std::string();
                if( use_bench && key.empty() ) {
                    return {};
                }
                item_offsets.clear();
                workbench = key;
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
                start_dialogue = obj.get_bool( "talk_now", false );
                item_offsets.clear();
                workbench.clear();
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
            } else if( verb == "rename_camp" ) {
                if( !rename_known_camp( *this, viewer, obj ) ) {
                    feedback = fp3d_ui::text( "Camp or name unavailable. Check the updated list.",
                                              "营地或名称不可用，请查看更新后的营地列表。" );
                }
            } else if( verb == "toggle_zone" || verb == "zone_edit" ||
                       verb == "zone_save" || verb == "zone_remove" ) {
                if( !edit_shared_zone( *this, viewer, here, obj, verb, preview_zone ) ) {
                    feedback = fp3d_ui::text( "Zone unavailable. Check the nearby area and its settings again.",
                                              "区域已变化或选项不可用，请重新检查附近可见范围与区域设置。" );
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
            } else if( !apply( viewer, here, obj, *this, feedback, description, use_item, placement_focus, turn ) &&
                       feedback.empty() ) {
                feedback = fp3d_ui::text( "Item unavailable.", "物品当前不可用。" );
            }
        } catch( const std::exception & ) {
            return {};
        }
    }
    if( !page_turn || panel_actor != viewer.getID().get_value() ) {
        page_selection.clear();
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
    out.member( "guest_achievements", realtime::earned_achievements( viewer ) );
    out.member( "guest_kills", kill_tracker( viewer ).kills );
    panel_actor = viewer.getID().get_value();
    out.member( "tree", saved_tree( viewer ) );
    editing_zone = std::move( preview_zone );
    if( editing_zone ) {
        out.member( "zone_editor" );
        out.start_object();
        out.member( "index", editing_zone->index );
        out.member( "name", editing_zone->name );
        out.member( "type", editing_zone->type );
        out.member( "mask", editing_zone->mask );
        out.member( "bounds", editing_zone->bounds );
        out.member( "personal", editing_zone->personal );
        out.member( "seeds", editing_zone->seeds );
        out.member( "vehicle_bound", editing_zone->vehicle_bound );
        editing_zone->options.write( out );
        out.end_object();
    }
    capture_zones( viewer );
    zone_revision = 0;
    write_zones( out );
    std::map<std::string, int> rules;
    std::map<std::string, std::string> symbols;
    for( const auto &entry : discoveries ) {
        const auto &id = entry.second;
        if( !rules.count( id.str() ) ) {
            rules.emplace( id.str(), rule_color( viewer, id ) );
            symbols.emplace( id.str(), rule_symbol( viewer, id ) );
        }
    }
    out.member( "auto_notes", viewer.maybe_get_value( "fp3d_auto_extras" ) != nullptr );
    out.member( "stair_notes", viewer.maybe_get_value( "fp3d_auto_stairs" ) != nullptr );
    out.member( "note_symbols", symbols );
    out.member( "note_rules", rules );
    out.member( "morale_level", viewer.get_morale_level() );
    out.member( "morale_rows", viewer.morale->contributions() );
    out.member( "portrait", tilecontext ? tilecontext->peer_layers( viewer ) :
                std::vector<std::string>{ viewer.male ? "player_male" : "player_female" } );
    bionic_weapons = std::move( next_weapons );
    bionic_targets = std::move( new_implant_targets );
    if( bionic_targets ) {
        out.member( "bionic_sites" );
        out.start_object();
        out.member( "uid", bionic_targets->uid );
        if( bionic_targets->water ) {
            const auto &picker = *bionic_targets->water;
            out.member( "page", picker.page );
            out.member( "more", picker.more );
            out.member( "selected", picker.selected.size() );
            out.member( "available", picker.corpse ? picker.corpse->amount : 0 );
            if( picker.corpse ) {
                out.member( "source", picker.corpse->label );
            }
        }
        out.member( "rows" );
        out.start_array();
        if( bionic_targets->water ) {
            for( const auto &entry : bionic_targets->water->rows ) {
                out.write( entry.label );
            }
        }
        for( const auto &entry : bionic_targets->sites ) {
            out.write( entry.label );
        }
        out.end_array();
        out.end_object();
    }
    write_abilities( out, viewer, profile, bionic_weapons );
    const auto player = viewer.pos_abs_omt();
    out.member( "player", player );
    out.member( "autodrive_kmh", realtime::autodrive_kmh( viewer ) );
    const auto destination = viewer.omt_path.empty() ? viewer.get_active_mission_target() :
                             viewer.omt_path.front();
    if( !destination.is_invalid() ) {
        out.member( "objective", destination );
    }
    // Keep a small initial window; panning requests only the visible region.
    write_atlas( out, *this, viewer, surveyed, player, 4, 0 );
    const auto journal = fp3d_journal::capture( viewer, here );
    write_people( out, viewer, journal.people, *this );
    last_people.clear();
    if( selected_person > 0 ) {
        out.member( "selected_person", selected_person );
        if( start_dialogue && offered_talk.count( selected_person ) ) {
            out.member( "talk_now", true );
        }
    }
    write_missions( out, journal );
    journal_revision = 0;
    last_journal.clear();
    out.member( "slots", fp3d_inventory::slot_names( viewer ) );
    out.member( "weight", units::to_gram( viewer.weight_carried() ) / 1000.0 );
    out.member( "capacity", units::to_gram( viewer.weight_capacity() ) / 1000.0 );
    out.member( "feedback", feedback );
    if( idle_before && viewer.activity &&
        ( peer_activity_visible( viewer.activity.id().str() ) || valid_peer_link( viewer ) ) ) {
        out.member( "activity_started", true );
    }
    out.member( "description", description );
    if( description.empty() ) {
        inspection.reset();
    } else if( inspection ) {
        out.member( "description_page", inspection->page );
        out.member( "description_pages", inspection->starts.size() );
    }
    if( placement_focus && fp3d_inventory::pickup_source_group( view, *placement_focus ) ) {
        out.member( "placement_focus", *placement_focus );
    }
    out.member( "focused", focus.has_value() );
    health_revision = 0;
    last_health.clear();
    item_revision = 0;
    last_heater_page = 0;
    item_parts = profile.parts;
    const auto start = buffer.tellp();
    menu_origin = viewer.pos_abs();
    worn_layers = viewer.top_items_loc();
    placement_sites.clear();
    write_rows( out, buffer, viewer, here, *this, containers, view, items, item_parts, styles, fixes, documents,
                outfits, pours, tanks, toolmods, gunmods, lessons, robots, recovery, operations, cells,
                invitations, focus, keg, pump, placement_sites, corpses, turn );
    last_items = buffer.str().substr( start );
    if( open_controller ) {
        const auto controller = std::find( items.begin(), items.end(), open_controller );
        if( controller != items.end() && available_controller( viewer, *controller ) ) {
            out.member( "open_controller", static_cast<int>( controller - items.begin() ) );
        }
        open_controller = item_location();
    }
    if( std::exchange( reopen_actions, false ) && action_source &&
        std::find( items.begin(), items.end(), action_source ) != items.end() ) {
        out.member( "reopen_actions", action_source->realtime_item_id );
    }
    if( std::exchange( open_documents, false ) ) {
        const auto reader = std::find( items.begin(), items.end(), document_reader );
        if( reader != items.end() ) {
            out.member( "open_documents", static_cast<int>( reader - items.begin() ) );
        }
    }
    // Only evaluate the native action list when this viewer asks for it.
    offered_relic = item_location();
    deployments.clear();
    if( !use_item ) {
        repairs.reset();
    }
    if( use_item ) {
        const auto found = std::find_if( items.begin(), items.end(), [&]( const auto &loc ) {
            return loc && loc->realtime_item_id == use_item;
        } );
        if( found != items.end() ) {
            const auto &loc = *found;
            out.member( "use_item", use_item );
            out.member( "use_choices" );
            out.start_array();
            const bool choose_tool = repairs && repairs->source == loc && !repairs->from_tool;
            if( choose_tool ) {
                out.start_array();
                out.write( repairs->rows.empty() && !repairs->page ? "" : "repair" );
                out.write( fp3d_ui::text( "Choose repair tool", "选择修理工具" ) );
                out.write( repairs->rows.empty() ? fp3d_ui::text( "No compatible tools on this page.", "本页没有兼容的工具。" ) :
                           fp3d_ui::text( "Choose a tool and method.", "选择工具和修理方式。" ) );
                out.end_array();
            }
            const auto options = choose_tool ? std::vector<fp3d_inventory::use_option>() :
                                 fp3d_inventory::use_options( loc, viewer, here, true );
            bool listed_repair = false;
            for( const auto &option : options ) {
                std::string command;
                std::string hint = remove_color_tags( option.description );
                const bool deploy = option.method == "deploy_furn" || option.method == "deploy_appliance";
                const bool spell_book = !option.relic && ( option.method == "learn_spell" ||
                                        ( option.method.empty() && loc->type->can_use( "learn_spell" ) ) );
                const auto *use = option.method.empty() ? nullptr : loc->type->get_use( option.method );
                const bool repair = use && dynamic_cast<const repair_item_actor *>( use->get_actor_ptr() );
                const bool picker = option.method == "heal" || option.method == "deploy_tent" ||
                                    spell_book || option.method == fp3d_inventory::mend_from_inventory;
                if( repair ) {
                    if( listed_repair ) {
                        continue;
                    }
                    if( !repairs || repairs->source != loc ) {
                        repairs = offer_repairs( viewer, here, view, loc, true, 0 );
                    }
                    if( !repairs->rows.empty() || repairs->page ) {
                        command = "repair";
                        hint = fp3d_ui::text( "Choose an item and repair method.", "选择物品和修理方式。" );
                    } else if( option.enabled || hint.empty() ) {
                        hint = fp3d_ui::text( "No repairable item is available.", "没有可修理的物品。" );
                    }
                    listed_repair = true;
                } else if( picker ) {
                    const int row = static_cast<int>( found - items.begin() );
                    if( option.enabled && option.method == "heal" &&
                        !firstaid_activity_actor::realtime_parts( viewer, loc ).empty() ) {
                        command = "treat";
                    } else if( option.enabled && option.method == "deploy_tent" && tent_kit( viewer, loc ) ) {
                        command = "pitch";
                    } else if( option.enabled && spell_book && lessons.count( row ) ) {
                        command = "spell";
                    } else if( option.enabled && option.method == fp3d_inventory::mend_from_inventory &&
                               fixes.count( row ) ) {
                        command = "mend";
                    } else if( option.enabled || hint.empty() ) {
                        hint = fp3d_ui::text( "No valid choice is available right now.", "当前没有可用选项。" );
                    }
                } else if( deploy ) {
                    if( auto offer = option.enabled ? offer_deployment( viewer, here, loc, option.method ) : nullptr ) {
                        deployments[option.method] = std::move( offer );
                        command = option.method;
                    } else if( option.enabled || hint.empty() ) {
                        hint = fp3d_ui::text( "No visible deployment site is available from here.",
                                              "当前位置没有可见的部署地点。" );
                    }
                } else if( option.relic && option.enabled ) {
                    hint = relic_problem( viewer, here, loc );
                    if( hint.empty() ) {
                        command = "activate_relic";
                        offered_relic = loc;
                    }
                } else if( option.enabled ) {
                    if( option.method == "cast_spell" && fp3d_modern_ui::magiclysm_enabled() &&
                        realtime::peer_magic_item( viewer, loc ) ) {
                        command = "cast_item_spell";
                    } else if( option.method == fp3d_inventory::drink_contents ) {
                        command = "consume";
                    } else if( option.method == "transform" && light_switch( viewer, here, loc ) ) {
                        command = "switch_light";
                    } else if( option.method == "transform" && ( timed_throwable( viewer, loc ) ||
                               mechanical_switch( viewer, here, loc ) ) ) {
                        command = "mechanical_switch";
                    } else if( option.method == "HAND_CRANK" && crank_charger( viewer, loc ) ) {
                        command = "hand_crank";
                    } else if( option.method == "MEDITATE" && meditation_item( viewer, loc ) ) {
                        command = "meditate";
                    } else if( option.method == "ROBOTCONTROL" && available_controller( viewer, loc ) ) {
                        command = "robot_page";
                    } else if( ( option.method == "E_FILE_DEVICE" || option.method == "EBOOKSAVE" ||
                                 option.method == "BINDER_ADD_RECIPE" ) && carried_document( viewer, loc ) ) {
                        command = "document_page";
                    } else if( option.method == "CHANGE_OUTFIT" && outfits.count( found - items.begin() ) ) {
                        command = "outfit";
                    } else if( option.method.empty() || consume_activity_actor::supports_realtime_consumption(
                                   *loc, option.method ) ) {
                        using detail = inventory_snapshot::detail;
                        const int actions = item_actions( viewer, *loc, &items );
                        if( actions & ( detail::skim | detail::read ) ) {
                            command = "read";
                        } else if( actions & ( detail::food | detail::drink | detail::dose ) ) {
                            command = "consume";
                        }
                    }
                }
                const bool blocked_light = !option.enabled && option.method == "transform" &&
                                           light_switch_target( viewer, loc );
                if( command.empty() && !( !hint.empty() && ( option.relic || blocked_light || deploy || picker || repair ) ) ) {
                    // Keep specific reasons for supported actions. Never advertise
                    // classic-only actions without a realtime authority route.
                    continue;
                }
                out.start_array();
                out.write( command );
                out.write( repair ? fp3d_ui::text( "Repair item", "修理物品" ) : remove_color_tags( option.name ) );
                out.write( hint );
                if( const auto it = deployments.find( command ); it != deployments.end() ) {
                    out.write( it->second->heading );
                    out.start_array();
                    for( const auto &site : it->second->sites ) {
                        out.start_array();
                        out.write( site.label );
                        out.write( site.fall );
                        out.end_array();
                    }
                    out.end_array();
                }
                out.end_array();
            }
            out.end_array();
            if( repairs && repairs->source == loc ) {
                out.member( "repair_picker" );
                out.start_object();
                out.member( "page", repairs->page );
                out.member( "more", repairs->more );
                out.member( "from_tool", repairs->from_tool );
                out.member( "rows" );
                out.start_array();
                for( const auto &row : repairs->rows ) {
                    out.start_array();
                    out.write( row.tool_id );
                    out.write( row.target_id );
                    out.write( row.name );
                    out.write( row.repeat );
                    out.write( row.materials );
                    out.end_array();
                }
                out.end_array();
                out.end_object();
            } else {
                repairs.reset();
            }
        }
    }
    out.end_object();
    return pickup_reply + buffer.str();
}

bool inventory_snapshot::read_rows( const JsonObject &obj, const character_profile &body )
{
    if( obj.get_bool( "selection_full", false ) ) {
        feedback = fp3d_ui::text( "Selection fills the page. Deselect some items before turning.",
                                  "选中物品及其外层容器已占满整页，请先取消部分选择再翻页。" );
    }
    item_page = obj.get_int( "item_page", 0 );
    more_items = obj.get_bool( "more_items", false );
    if( item_page < 0 || item_page > 1000000 ) {
        return false;
    }
    feet.reset();
    if( obj.has_member( "feet" ) && !obj.read( "feet", feet.emplace() ) ) {
        return false;
    }
    ground_sprite = obj.get_string( "ground_sprite", "" );
    if( ground_sprite.size() > 256 ) {
        return false;
    }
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
        apply_item_variant_option( details.back().sprite, details.back().variant );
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
    if( obj.has_array( "activatable_rows" ) ) {
        for( int index : obj.get_array( "activatable_rows" ) ) {
            if( index < 0 || static_cast<size_t>( index ) >= details.size() ||
                details[index].activatable ) {
                return false;
            }
            details[index].activatable = true;
        }
    } else {
        // Older hosts send only the visible type. The host still checks every request.
        for( auto &row : details ) {
            const itype_id type( row.sprite );
            row.activatable = type.is_valid() && type->has_use();
        }
    }
    page_selection.clear();
    if( obj.has_member( "page_selection" ) ) {
        for( int row : obj.get_array( "page_selection" ) ) {
            if( row < 0 || static_cast<size_t>( row ) >= details.size() ||
                !details[row].id || !page_selection.insert( row ).second ) {
                return false;
            }
        }
    }
    if( obj.has_array( "craft_tanks" ) ) {
        for( const JsonArray row : obj.get_array( "craft_tanks" ) ) {
            if( row.size() != 7 || row.get_int( 0 ) < 0 ||
                static_cast<size_t>( row.get_int( 0 ) ) >= details.size() ||
                row.get_string( 1 ).size() > 4096 || row.get_string( 2 ).size() > 4096 ||
                row.get_string( 3 ).size() > 4096 || row.get_string( 4 ).size() > 4096 ||
                row.get_int( 5 ) < 0 || row.get_int( 6 ) < 0 ) {
                return false;
            }
            details[row.get_int( 0 )].craft_tanks.push_back( { row.get_string( 1 ), row.get_string( 2 ),
                    row.get_string( 3 ), row.get_string( 4 ), row.get_int( 5 ), row.get_int( 6 ), 0 } );
        }
    }
    if( obj.has_array( "item_choices" ) ) {
        const auto choices = obj.get_array( "item_choices" );
        if( choices.size() != details.size() ) {
            return false;
        }
        size_t index = 0;
        size_t reload_count = 0;
        for( const JsonArray row : choices ) {
            if( row.size() != 3 && row.size() != 7 ) {
                return false;
            }
            auto &entry = details[index++];
            entry.permissions = row.get_int( 0 );
            const auto label = row.get_array( 1 );
            if( label.size() != 2 || label.get_string( 0 ).size() > 4096 ) {
                return false;
            }
            entry.label = label.get_string( 0 );
            entry.condition = label.get_string( 1 );
            if( entry.permissions < 0 || entry.permissions > 7 || entry.condition.size() > 256 ) {
                return false;
            }
            for( const int id : row.get_array( 2 ) ) {
                if( ++reload_count > 2048 || id < 0 || static_cast<size_t>( id ) >= details.size() ) {
                    return false;
                }
                entry.reload_targets.push_back( id );
            }
            if( row.size() == 3 ) {
                continue;
            }
            entry.seal_pockets = row.get_int( 3 );
            entry.needs_upright = row[4].get_bool();
            if( entry.seal_pockets < 0 || entry.seal_pockets > 8192 ) {
                return false;
            }
            for( const int number : row.get_array( 5 ) ) {
                if( number <= 0 || number > entry.seal_pockets ||
                    ( !entry.seals.empty() && entry.seals.back() >= number ) ) {
                    return false;
                }
                entry.seals.push_back( number );
            }
            for( const JsonArray stack : row.get_array( 6 ) ) {
                if( stack.size() != 4 || stack.get_int( 0 ) <= 0 || stack.get_int( 1 ) <= 0 ||
                    stack.get_string( 3 ).size() > 4096 ) {
                    return false;
                }
                entry.solids.push_back( { stack.get_int( 0 ), stack.get_int( 1 ),
                                         stack[2].get_bool(), stack.get_string( 3 ) } );
            }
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
    const auto read_menus = [&]( const std::string &name, detail::menu_labels detail::*field ) {
        if( !obj.has_member( name ) ) {
            return true;
        }
        const bool grooming = field == &detail::styles;
        const auto list = obj.get_array( name );
        if( list.size() > details.size() ) {
            return false;
        }
        for( const JsonArray row : list ) {
            if( row.size() != ( grooming ? 3u : 2u ) ) {
                return false;
            }
            const int index = row.get_int( 0 );
            if( index < 0 || static_cast<size_t>( index ) >= details.size() ||
                view.entries[index].nearby || !( details[index].*field ).empty() ) {
                return false;
            }
            if( grooming ) {
                details[index].beard = row[1].get_bool();
            }
            auto &menu = details[index].*field;
            const auto value = row[grooming ? 2 : 1];
            if( value.test_int() ) {
                const int source = value.get_int();
                if( source < 0 || source >= index || ( details[source].*field ).empty() ||
                    ( grooming && details[index].beard != details[source].beard ) ) {
                    return false;
                }
                menu = details[source].*field;
            } else {
                const auto labels = value.get_array();
                if( labels.size() == 0 || ( field == &detail::tent_directions && labels.size() != 8 ) ) {
                    return false;
                }
                auto strings = std::make_shared<std::vector<std::string>>();
                for( const std::string label : labels ) {
                    if( label.empty() || label.size() > 1024 ) {
                        return false;
                    }
                    strings->push_back( label );
                }
                menu.labels = std::move( strings );
            }
        }
        return true;
    };
    if( !read_menus( "tents", &detail::tent_directions ) ||
        !read_menus( "grooming", &detail::styles ) ||
        !read_menus( "mending", &detail::fixes ) ||
        !read_options( "documents", &detail::documents, 16, 64 ) ||
        !read_options( "erase_files", &detail::erase_files, 16, 64 ) ||
        !read_options( "ebooks", &detail::ebooks, 16, 64 ) ) {
        return false;
    }
    bench.reset();
    if( obj.has_object( "bench" ) ) {
        const auto data = obj.get_object( "bench" );
        bench.emplace();
        bench->name = data.get_string( "name" );
        bench->portable = data.get_bool( "portable" );
        bench->batch = data.get_int( "batch", 0 );
        if( data.has_string( "last" ) ) {
            bench->last = recipe_id( data.get_string( "last" ) );
            if( !bench->last.is_valid() || bench->batch < 1 || bench->batch > 50 ) {
                return false;
            }
        } else if( bench->batch != 0 ) {
            return false;
        }
        if( bench->name.size() > 4096 || !data.read( "projects", bench->projects ) ||
            bench->projects.size() > details.size() ) {
            return false;
        }
        for( const size_t i : bench->projects ) {
            if( i >= details.size() || !details[i].craft ) {
                return false;
            }
        }
    }
    if( obj.has_array( "document_pages" ) ) {
        const auto list = obj.get_array( "document_pages" );
        if( list.size() > details.size() ) {
            return false;
        }
        for( const JsonArray row : list ) {
            const int idx = row.size() == 2 ? row.get_int( 0 ) : -1;
            if( idx < 0 || static_cast<size_t>( idx ) >= details.size() || view.entries[idx].nearby ) {
                return false;
            }
            const auto data = row.get_array( 1 );
            if( data.size() != 2 || data.get_int( 0 ) < -1 || data.get_int( 0 ) == std::numeric_limits<int>::max() ) {
                return false;
            }
            details[idx].document_page = data.get_int( 0 );
            details[idx].more_documents = data.get_int( 1 ) != 0;
        }
    }
    if( obj.has_member( "document_groups" ) ) {
        const auto list = obj.get_array( "document_groups" );
        if( list.size() > 16 ) {
            return false;
        }
        for( const JsonArray row : list ) {
            const int idx = row.size() == 2 ? row.get_int( 0 ) : -1;
            if( idx < 0 || static_cast<size_t>( idx ) >= details.size() ) {
                return false;
            }
            auto &d = details[idx];
            const auto groups = row[1].get_array();
            if( !d.document_groups.empty() || groups.size() != d.documents.size() + d.erase_files.size() +
                d.ebooks.size() ) {
                return false;
            }
            for( const JsonValue value : groups ) {
                const int group = value.get_int();
                if( group < 0 || static_cast<size_t>( group ) > groups.size() ) {
                    return false;
                }
                d.document_groups.push_back( group );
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
    pickup_page = obj.get_int( "pickup_page", 0 );
    more_pickup_rules = obj.get_bool( "pickup_more", false );
    pickup_weight = obj.get_int( "pickup_weight", 0 );
    pickup_volume = obj.get_int( "pickup_volume", 0 );
    pickup_patterns.clear();
    if( obj.has_member( "pickup_patterns" ) ) {
        for( const std::string rule : obj.get_array( "pickup_patterns" ) ) {
            if( pickup_patterns.size() >= pickup_page_size || rule.size() < 2 || rule.size() > 121 ||
                ( rule.front() != '+' && rule.front() != '-' ) ) {
                return false;
            }
            pickup_patterns.push_back( rule );
        }
    }
    if( pickup_flags < 0 || pickup_flags > 15 || pickup_page < 0 ||
        ( more_pickup_rules && pickup_patterns.size() != pickup_page_size ) ||
        pickup_weight < 0 || pickup_weight > 100 || pickup_volume < 0 || pickup_volume > 100 ) {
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
    robot_page = obj.get_int( "robot_page", 0 );
    more_robots = obj.get_bool( "more_robots", false );
    if( robot_page < 0 || robot_page > std::numeric_limits<int>::max() / 64 ) {
        return false;
    }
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
    tile_corpses = {};
    nearby_corpses = {};
    if( obj.has_member( "tile_corpses" ) || obj.has_member( "nearby_corpses" ) ) {
        if( !obj.read( "tile_corpses", tile_corpses ) ||
            !obj.read( "nearby_corpses", nearby_corpses ) ) {
            return false;
        }
        for( size_t i = 0; i < tile_corpses.size(); ++i ) {
            if( tile_corpses[i] < 0 || tile_corpses[i] > tile_corpses.back() ||
                tile_corpses[i] > nearby_corpses[i] || nearby_corpses[i] > nearby_corpses.back() ) {
                return false;
            }
        }
    }
    if( obj.has_member( "butcher_info" ) ) {
        for( JsonArray row : obj.get_array( "butcher_info" ) ) {
            if( row.size() != 2 ) {
                return false;
            }
            const int index = row.get_int( 0 );
            const JsonArray info = row.get_array( 1 );
            if( index < 0 || static_cast<size_t>( index ) >= details.size() ||
                !view.entries[index].nearby || details[index].sprite != "corpse" ||
                !details[index].butcher_info.empty() || info.size() != realtime::butchery_preview_size ) {
                return false;
            }
            for( const std::string str : info ) {
                if( str.size() > 8192 ) {
                    return false;
                }
                details[index].butcher_info.push_back( str );
            }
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
    pump_charges = obj.get_int( "pump_charges", -1 );
    water_source = obj.get_bool( "water_source", false );
    terminal_name = obj.get_string( "terminal", "" );
    terminal_options.clear();
    if( obj.has_member( "terminal_options" ) ) {
        obj.read( "terminal_options", terminal_options );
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
    if( obj.has_member( "water_targets" ) ) {
        for( const JsonArray row : obj.get_array( "water_targets" ) ) {
            const auto index = static_cast<size_t>( row.get_int( 0 ) );
            if( row.size() != 2 || index >= details.size() || row.get_int( 1 ) <= 0 ) {
                return false;
            }
            details[index].untreated_water = row.get_int( 1 );
        }
    }
    if( obj.has_member( "item_maintenance" ) ) {
        for( const JsonValue value : obj.get_array( "item_maintenance" ) ) {
            const int n = value.get_int();
            const size_t id = n < 0 ? -( n + 1 ) : n;
            if( id < details.size() ) {
                ( n < 0 ? details[id].dirty : details[id].removable_cell ) = true;
            }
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
        if( rows.size() > details.size() ) {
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
    if( obj.has_member( "study_source" ) ) {
        const int index = obj.get_int( "study_source" );
        const int page = obj.get_int( "study_page" );
        if( index < 0 || static_cast<size_t>( index ) >= details.size() || page < 0 ||
            page > std::numeric_limits<int>::max() / 64 ) {
            return false;
        }
        details[index].study_page = page;
        details[index].more_study = obj.get_bool( "more_study" );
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
    if( obj.has_member( "gun_stats" ) ) {
        const auto rows = obj.get_array( "gun_stats" );
        if( rows.size() > details.size() ) {
            return false;
        }
        for( const JsonArray row : rows ) {
            if( row.size() != 12 ) {
                return false;
            }
            const int index = row.get_int( 0 );
            if( index < 0 || static_cast<size_t>( index ) >= details.size() ||
                details[index].gun_stats.valid ) {
                return false;
            }
            auto &stats = details[index].gun_stats;
            stats = { true, row.get_int( 1 ), row.get_int( 2 ), row.get_int( 3 ), row.get_int( 4 ),
                      row.get_int( 5 ), row.get_int( 6 ), row.get_int( 7 ), row.get_int( 8 ),
                      row.get_int( 9 ), row.get_int( 10 ), row.get_string( 11 ) };
            if( stats.condition < 0 || stats.condition > 100 || stats.ammo.size() > 256 ||
                ( !stats.ammo.empty() && !itype_id( stats.ammo ).is_valid() ) ) {
                return false;
            }
        }
    }
    if( obj.has_member( "gun_slots" ) ) {
        const auto rows = obj.get_array( "gun_slots" );
        if( rows.size() > details.size() ) {
            return false;
        }
        for( const JsonArray row : rows ) {
            if( row.size() < 3 || row.size() > 257 || row.size() % 2 == 0 ) {
                return false;
            }
            const int index = row.get_int( 0 );
            if( index < 0 || static_cast<size_t>( index ) >= details.size() ||
                !details[index].gun_slots.empty() ) {
                return false;
            }
            for( size_t i = 1; i < row.size(); i += 2 ) {
                const auto mount = row.get_string( i );
                const auto installed = row.get_string( i + 1 );
                if( mount.empty() || mount.size() > 128 || installed.size() > 256 ||
                    ( !installed.empty() && !itype_id( installed ).is_valid() ) ) {
                    return false;
                }
                details[index].gun_slots.emplace_back( mount, installed );
            }
        }
    }
    if( obj.has_member( "gunmods" ) ) {
        const auto rows = obj.get_array( "gunmods" );
        if( rows.size() > 512 ) {
            return false;
        }
        for( const JsonArray row : rows ) {
            realtime::gunmod_offer offer;
            if( row.size() != 3 + 2 * realtime::gunmod_offer::methods ) {
                return false;
            }
            const int src = row.get_int( 0 );
            const int dst = row.get_int( 1 );
            offer.permanent = row[2].get_bool();
            if( src < 0 || dst < 0 || src == dst || static_cast<size_t>( src ) >= details.size() ||
                static_cast<size_t>( dst ) >= details.size() ) {
                return false;
            }
            auto &options = details[src].compatible_guns;
            if( !options.empty() && ( options.back().first >= dst ||
                                     options.back().second.permanent != offer.permanent ) ) {
                return false;
            }
            for( int i = 0; i < realtime::gunmod_offer::methods; ++i ) {
                offer.chance[i] = row.get_int( 3 + 2 * i );
                offer.risk[i] = row.get_int( 4 + 2 * i );
                if( offer.chance[i] < -1 || offer.chance[i] > 100 || offer.risk[i] < -1 ||
                    offer.risk[i] > 100 || ( offer.chance[i] == -1 ) != ( offer.risk[i] == -1 ) ) {
                    return false;
                }
            }
            if( offer.chance[0] < 0 ) {
                return false;
            }
            options.emplace_back( dst, offer );
        }
    }
    if( obj.has_member( "pour_source" ) ) {
        const int index = obj.get_int( "pour_source" );
        const int page = obj.get_int( "pour_page" );
        if( index < 0 || static_cast<size_t>( index ) >= details.size() || page < 0 ||
            page > std::numeric_limits<int>::max() / 128 ) {
            return false;
        }
        details[index].pour_page = page;
        details[index].more_pours = obj.get_bool( "more_pours" );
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
        if( !read_heater_rows( obj, heaters ) ) {
            return false;
        }
        more_heaters = obj.get_bool( "more_heaters", false );
        heater_page = 0;
        requested_heater_page = -1;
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
            if( outputs.size() > 2048 ) {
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
    if( obj.has_member( "deferred_actions" ) ) {
        const auto list = obj.get_array( "deferred_actions" );
        if( list.size() > details.size() ) {
            return false;
        }
        for( const int index : list ) {
            if( index < 0 || static_cast<size_t>( index ) >= details.size() ||
                details[index].deferred_actions || !details[index].id ) {
                return false;
            }
            details[index].deferred_actions = true;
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
        if( ( row.size() != 10 && row.size() != 13 ) || view.groups.size() >= 8192 ) {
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
        if( row.size() == 13 ) {
            group.capacity_kg = row.get_float( 10 );
            group.used_kg = row.get_float( 11 );
            group.max_length_cm = row.get_float( 12 );
            if( !std::isfinite( group.capacity_kg ) || !std::isfinite( group.used_kg ) ||
                !std::isfinite( group.max_length_cm ) ) {
                return false;
            }
        }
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

static bool read_abilities( const JsonObject &obj, const character_profile &profile,
                            inventory_snapshot &dest )
{
    dest.spell_book = {};
    if( obj.has_array( "spell_book" ) ) {
        auto &book = dest.spell_book;
        book.mana = obj.get_int( "mana" );
        book.maximum = obj.get_int( "max_mana" );
        for( const JsonArray row : obj.get_array( "spell_book" ) ) {
            if( ( row.size() != 8 && row.size() != 9 ) || !spell_id( row.get_string( 0 ) ).is_valid() ) {
                return false;
            }
            const auto wand = row.size() == 9 ? row.get_string( 8 ) : std::string();
            if( row.size() == 9 && ( wand.size() > 128 ||
                                    ( wand.compare( 0, 5, "wand_" ) != 0 && !realtime::aimed_consumable( wand ) &&
                                      !realtime::aimed_weapon( wand ) && !realtime::aimed_wearable( wand ) ) ||
                                    !itype_id( wand ).is_valid() ) ) {
                return false;
            }
            book.spells.push_back( { row.get_string( 0 ), row.get_int( 1 ), row.get_int( 2 ),
                                     row.get_int( 3 ), row.get_int( 4 ), row.get_int( 5 ),
                                     row[6].get_bool(), row[7].get_bool(), false, wand } );
        }
    }
    for( const JsonArray row : obj.get_array( "functioning" ) ) {
        const trait_id id( row.get_string( 0 ) );
        if( !profile.mutations.count( id ) || dest.functioning.size() >= profile.traits.size() ) {
            return false;
        }
        dest.functioning.push_back( id );
        if( row.size() > 2 && !row[2].get_bool() ) {
            dest.needs_local_target.insert( id );
        }
        if( row[1].get_bool() ) {
            dest.ready.insert( id );
        }
    }
    const bool paged_weapons = obj.get_bool( "weapon_pages", false );
    dest.power = obj.get_string( "power" );
    dest.max_power = obj.get_string( "max_power" );
    for( const JsonArray row : obj.get_array( "implants" ) ) {
        const bionic_id id( row.get_string( 0 ) );
        const auto uid = row[1].get_uint64();
        if( !id.is_valid() || uid > std::numeric_limits<unsigned>::max() || dest.implants.size() >= 1024 ) {
            return false;
        }
        dest.implants.push_back( { id, static_cast<unsigned>( uid ), row[2].get_bool(), row[3].get_bool(),
                              row.get_int( 4 ), row[5].get_bool() } );
        if( row.size() > 6 ) {
            auto &bio = dest.implants.back();
            if( ( row.size() < 10 || row.size() > 12 ) || row.get_array( 9 ).size() > 128 ||
                !row.read( 9, bio.candidates ) ) {
                return false;
            }
            bio.paged_weapons = paged_weapons;
            bio.socket = row[6].get_bool();
            bio.has_weapon = row[7].get_bool();
            bio.needs_free_hand = row[8].get_bool();
            bio.targeted = row.size() > 10 && row[10].get_bool();
            bio.spell_cost_kj = row.size() > 11 ? row.get_int( 11 ) : 0;
        }
    }
    if( obj.has_object( "weapon_page" ) ) {
        const auto page = obj.get_object( "weapon_page" );
        const auto uid = page.get_member( "uid" ).get_uint64();
        const auto found = std::find_if( dest.implants.begin(), dest.implants.end(), [&]( const auto &entry ) {
            return entry.uid == uid;
        } );
        if( found == dest.implants.end() || !found->paged_weapons || !found->socket ||
            found->powered || found->has_weapon || !found->candidates.empty() ) {
            return false;
        }
        found->weapon_page = page.get_int( "page" );
        found->more_weapons = page.get_bool( "more" );
        const JsonArray rows = page.get_array( "rows" );
        if( found->weapon_page < 0 || found->weapon_page == std::numeric_limits<int>::max() ||
            rows.size() > weapons_per_page || ( found->more_weapons && rows.size() != weapons_per_page ) ) {
            return false;
        }
        std::set<std::uint64_t> seen;
        for( const JsonArray row : rows ) {
            const auto id = row[0].get_uint64();
            const auto label = row.get_string( 1 );
            if( row.size() != 2 || !id || !seen.insert( id ).second || label.empty() || label.size() > 512 ) {
                return false;
            }
            found->weapon_ids.push_back( id );
            found->candidates.push_back( label );
        }
    }
    dest.style = matype_id( obj.get_string( "style" ) );
    dest.hands_free = obj.get_bool( "hands" );
    if( !dest.style.is_valid() || !obj.read( "styles", dest.styles ) || dest.styles.size() > 1024 ||
        std::any_of( dest.styles.begin(), dest.styles.end(), []( const auto &id ) {
            return !id.is_valid();
        } ) ) {
        return false;
    }
    return true;
}

static bool read_portrait( const JsonObject &obj, std::vector<std::string> &layers )
{
    return obj.read( "portrait", layers ) && !layers.empty() && layers.size() <= 64 &&
           std::none_of( layers.begin(), layers.end(), []( const auto &layer ) {
        return layer.empty() || layer.size() > 256;
    } );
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
        std::vector<std::string> slots;
        std::vector<std::string> portrait;
        if( ( obj.has_member( "slots" ) && ( !obj.read( "slots", slots ) || slots.size() != 8 ) ) ||
            ( obj.has_member( "portrait" ) && !read_portrait( obj, portrait ) ) ) {
            return false;
        }
        character_profile fresh;
        if( !fresh.read( obj.get_object( "profile" ) ) ) {
            return false;
        }
        if( fresh.skills.empty() ) {
            // Older hosts send only health changes.
            fresh.skills = std::move( profile.skills );
            fresh.traits = std::move( profile.traits );
            fresh.starting = std::move( profile.starting );
            fresh.mutations = std::move( profile.mutations );
            fresh.active = std::move( profile.active );
        } else {
            if( fresh.skills.size() != profile.skills.size() ) {
                return false;
            }
            for( size_t i = 0; i < fresh.skills.size(); ++i ) {
                if( fresh.skills[i].name != profile.skills[i].name ) {
                    return false;
                }
                fresh.skills[i].description = profile.skills[i].description;
            }
            if( obj.has_member( "morale_rows" ) && !obj.read( "morale_rows", morale_rows ) ) {
                return false;
            }
            morale_level = obj.get_int( "morale_level", morale_level );
            if( obj.has_array( "functioning" ) ) {
                inventory_snapshot live;
                if( !read_abilities( obj, fresh, live ) ) {
                    return false;
                }
                for( auto &bio : live.implants ) {
                    const auto old = std::find_if( implants.begin(), implants.end(), [&]( const auto &entry ) {
                        return bio.uid == entry.uid && bio.id == entry.id;
                    } );
                    if( !bio.paged_weapons && old != implants.end() && bio.socket &&
                        !bio.powered && !bio.has_weapon ) {
                        bio.candidates = std::move( old->candidates );
                    }
                }
                spell_book = std::move( live.spell_book );
                functioning = std::move( live.functioning );
                needs_local_target = std::move( live.needs_local_target );
                ready = std::move( live.ready );
                implants = std::move( live.implants );
                power = std::move( live.power );
                max_power = std::move( live.max_power );
                styles = std::move( live.styles );
                style = live.style;
                hands_free = live.hands_free;
            } else {
                functioning.erase( std::remove_if( functioning.begin(), functioning.end(), [&]( const trait_id &id ) {
                    return !fresh.mutations.count( id );
                } ), functioning.end() );
            }
        }
        if( !slots.empty() ) {
            sidebar.slots = std::move( slots );
        }
        if( !portrait.empty() ) {
            portrait_layers = std::move( portrait );
        }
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
        fresh->stamina = obj.get_string( "stamina", "" );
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
    feedback = std::move( refreshed->feedback );
    item_page = refreshed->item_page;
    more_items = refreshed->more_items;
    if( !refreshed->stamina.empty() ) {
        stamina = std::move( refreshed->stamina );
    }
    placements = std::move( refreshed->placements );
    feet = refreshed->feet;
    ground_sprite = std::move( refreshed->ground_sprite );
    tile_corpses = refreshed->tile_corpses;
    nearby_corpses = refreshed->nearby_corpses;
    details = std::move( refreshed->details );
    keg_contents = std::move( refreshed->keg_contents );
    keg_drinkable = refreshed->keg_drinkable;
    terminal_name = std::move( refreshed->terminal_name );
    terminal_options = std::move( refreshed->terminal_options );
    pump_charges = refreshed->pump_charges;
    water_source = refreshed->water_source;
    keg_empty = refreshed->keg_empty;
    robots = std::move( refreshed->robots );
    robot_groups = refreshed->robot_groups;
    bench = std::move( refreshed->bench );
    robot_page = refreshed->robot_page;
    more_robots = refreshed->more_robots;
    pickup_flags = refreshed->pickup_flags;
    pickup_page = refreshed->pickup_page;
    more_pickup_rules = refreshed->more_pickup_rules;
    pickup_weight = refreshed->pickup_weight;
    pickup_volume = refreshed->pickup_volume;
    pickup_patterns = std::move( refreshed->pickup_patterns );
    heaters = std::move( refreshed->heaters );
    heater_page = refreshed->heater_page;
    more_heaters = refreshed->more_heaters;
    requested_heater_page = -1;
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
    decltype( target.atlas_vision ) vision_levels;
    const auto survey = obj.has_member( "survey" ) ? obj.get_member( "survey" ).get_uint64() : 0;
    for( const JsonArray row : obj.get_array( "atlas" ) ) {
        fp3d_map::cell cell;
        if( ( row.size() < 3 || row.size() > 6 ) || atlas.size() >= 512 || !row.read( 0, cell.position ) ||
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
        const int level = row.size() >= 5 ? row.get_int( 4 ) : static_cast<int>( om_vision_level::full );
        if( level <= 0 || level >= static_cast<int>( om_vision_level::last ) ) {
            return false;
        }
        const auto vision = static_cast<om_vision_level>( level );
        vision_levels.emplace( cell.position, level );
        cell.known = cell.editable = true;
        cell.name = remove_color_tags( terrain->get_name( vision ) );
        cell.symbol = terrain->get_symbol( vision );
        cell.tileset_id = terrain->get_tileset_id( vision );
        cell.color = terrain->get_color( vision );
        cell.route = row.size() >= 4 && row[3].get_bool();
        if( row.size() == 6 ) {
            cell.vehicles = row.get_string( 5 );
            if( cell.vehicles.size() > 1024 ) {
                return false;
            }
        }
        cell.note_text = row.get_string( 2 );
        cell.note = fp3d_map::marker_label( cell.note_text );
        if( !atlas.emplace( cell.position, cell ).second ) {
            return false;
        }
    }
    tripoint_abs_omt previous;
    const bool reuse = obj.has_member( "overlap" );
    if( reuse && ( !obj.read( "overlap", previous ) || target.atlas_overlap != previous ) ) {
        return false;
    }
    // Validate the whole batch before dropping the previous window.
    if( begin == 0 ) {
        // A survey change in flight still needs a full refresh of the reused cells.
        if( !reuse ) {
            target.atlas_version = survey;
        }
        // Retain the intersection while pages arrive, with memory bounded to one window.
        for( auto it = target.atlas.begin(); it != target.atlas.end(); ) {
            if( it->first.z() != center.z() || square_dist( it->first, center ) > radius ) {
                target.terrain_ids.erase( it->first );
                target.atlas_vision.erase( it->first );
                it = target.atlas.erase( it );
            } else {
                ++it;
            }
        }
    }
    // Keep the rest of a large window visible while its new pages arrive.
    if( !target.atlas.empty() ) {
        for( int i = begin; i < end; ++i ) {
            const auto pos = center + tripoint_rel_omt( i % width - radius, i / width - radius, 0 );
            if( reuse && square_dist( previous, pos ) <= radius ) {
                continue;
            }
            target.atlas.erase( pos );
            target.terrain_ids.erase( pos );
            target.atlas_vision.erase( pos );
        }
    }
    target.atlas_vision.merge( vision_levels );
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
        atlas_overlap.reset();
        if( atlas_center && atlas_radius == map_radius && atlas_center->z() == map_center->z() &&
            atlas_offset == atlas_count( atlas_radius ) && latest_survey <= atlas_version &&
            square_dist( *atlas_center, *map_center ) <= 2 * atlas_radius ) {
            atlas_overlap = atlas_center;
        }
        atlas_center = map_center;
        atlas_radius = map_radius;
        atlas_offset = 0;
    }
    if( atlas_offset >= atlas_count( atlas_radius ) ) {
        if( latest_survey <= atlas_version ) {
            return {};
        }
        atlas_overlap.reset();
        atlas_offset = 0;
    }
    std::ostringstream buffer;
    buffer << "atlas:";
    JsonOut out( buffer );
    out.start_object();
    out.member( "revision", revision );
    if( atlas_overlap ) {
        out.member( "overlap", *atlas_overlap );
    }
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
        if( !read_portrait( obj, portrait_layers ) ) {
            return false;
        }
        if( !read_abilities( obj, profile, *this ) ) {
            return false;
        }
        target_implant.reset();
        target_sites.clear();
        extraction.reset();
        if( obj.has_object( "bionic_sites" ) ) {
            const auto offer = obj.get_object( "bionic_sites" );
            const auto uid = offer.get_member( "uid" ).get_uint64();
            if( offer.has_member( "page" ) ) {
                auto &picker = extraction.emplace();
                picker.page = offer.get_int( "page" );
                picker.more = offer.get_bool( "more" );
                picker.selected = offer.get_int( "selected" );
                picker.available = offer.get_int( "available" );
                picker.source = offer.get_string( "source", "" );
                if( picker.page < 0 || picker.page == std::numeric_limits<int>::max() ||
                    picker.selected < 0 || picker.available < 0 || picker.source.size() > 512 ||
                    ( picker.available == 0 ) != picker.source.empty() ||
                    ( !picker.available && picker.selected ) ) {
                    return false;
                }
            }
            if( uid > std::numeric_limits<unsigned>::max() ||
                std::none_of( implants.begin(), implants.end(), [&]( const auto &bio ) {
                    return bio.targeted && bio.uid == uid &&
                           ( bio.id.str() == "bio_water_extractor" ) == extraction.has_value();
                } ) || offer.get_array( "rows" ).size() > ( extraction ? extraction_page_size : 8 ) ||
                !offer.read( "rows", target_sites ) ||
                std::any_of( target_sites.begin(), target_sites.end(), []( const auto &label ) {
                    return label.empty() || label.size() > 512;
                } ) ) {
                return false;
            }
            target_implant = static_cast<unsigned>( uid );
        }
        const auto valid = []( const tripoint_abs_omt &p ) {
            return p.x() >= -10000000 && p.x() <= 10000000 && p.y() >= -10000000 &&
                   p.y() <= 10000000 && p.z() >= -OVERMAP_DEPTH && p.z() <= OVERMAP_HEIGHT;
        };
        autodrive_kmh = obj.get_int( "autodrive_kmh", realtime::autodrive_default_kmh );
        if( !realtime::valid_autodrive_kmh( autodrive_kmh ) ||
            !obj.read( "player", player ) || !valid( player ) ) {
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
        if( obj.get_bool( "talk_now", false ) && selected_person > 0 &&
            std::any_of( journal.people.begin(), journal.people.end(), [&]( const auto &entry ) {
                return entry.id == selected_person && entry.can_talk && !entry.speaking;
            } ) ) {
            pending = dialogue_request( revision, 0, "start", -1, selected_person );
        }
        if( selected_person != -1 && std::none_of( journal.people.begin(), journal.people.end(),
        [&]( const auto &entry ) { return entry.id == selected_person; } ) ) {
            return false;
        }
        if( !read_missions( obj, journal ) ) {
            return false;
        }
        weight = obj.get_float( "weight" );
        capacity = obj.get_float( "capacity" );
        stamina = obj.get_string( "stamina" );
        if( ( obj.has_member( "guest_achievements" ) && !obj.read( "guest_achievements", earned_achievements ) ) ||
            ( obj.has_member( "guest_kills" ) && !obj.read( "guest_kills", kills ) ) ||
            ( obj.has_member( "note_rules" ) && !obj.read( "note_rules", note_rules ) ) ||
            ( obj.has_member( "tree" ) && ( !obj.read( "tree", tree ) || tree.size() > max_tree_entries ) ) ||
            ( obj.has_member( "editable_zones" ) && !obj.read( "editable_zones", editable_zones ) ) ||
            ( obj.has_member( "faction_zones" ) && !obj.read( "faction_zones", zone_names ) ) ||
            ( obj.has_member( "faction_names" ) && !obj.read( "faction_names", faction_names ) ) ||
            !records.read( obj ) ) {
            return false;
        }
        zone_revision = obj.has_member( "zone_revision" ) ? obj.get_member( "zone_revision" ).get_uint64() : 0;
        editing_zone.reset();
        if( obj.has_object( "zone_editor" ) ) {
            const auto edit = obj.get_object( "zone_editor" );
            zone_editor entry;
            entry.index = edit.get_int( "index" );
            entry.name = edit.get_string( "name" );
            entry.type = edit.get_string( "type" );
            entry.mask = edit.get_string( "mask" );
            entry.vehicle_bound = edit.get_bool( "vehicle_bound", false );
            entry.personal = edit.get_bool( "personal", false );
            if( ( edit.has_member( "seeds" ) && !edit.read( "seeds", entry.seeds ) ) ||
                ( edit.has_member( "options" ) && !entry.options.read( edit.get_object( "options" ) ) ) ) {
                return false;
            }
            if( entry.index < -1 || ( entry.index >= 0 && !editable_zones.count( entry.index ) ) ||
                entry.mask.size() != zone_editor::width * zone_editor::width || !edit.read( "bounds", entry.bounds ) ||
                ( entry.index >= 0 && ( !zone_type_id( entry.type ).is_valid() ||
                                        !zone_mask_allows( entry.mask, entry.bounds, entry.vehicle_bound ) ) ) ) {
                return false;
            }
            editing_zone = std::move( entry );
        }
        auto_notes = obj.get_bool( "auto_notes", false );
        stair_notes = obj.get_bool( "stair_notes", false );
        note_symbols.clear();
        if( obj.has_member( "note_symbols" ) && !obj.read( "note_symbols", note_symbols ) ) {
            return false;
        }
        for( const auto &[id, glyph] : note_symbols ) {
            if( !note_rules.count( id ) || !fp3d_map::valid_marker_symbol( glyph ) ) {
                return false;
            }
        }
        symbol_edits = note_symbols;
        for( const auto &[id, tint] : note_rules ) {
            if( !map_extra_id( id ).is_valid() || tint < -1 || tint >= fp3d_map::marker_palette_size ) {
                return false;
            }
        }
        morale_level = obj.get_int( "morale_level", 0 );
        morale_rows.clear();
        if( obj.has_member( "morale_rows" ) && !obj.read( "morale_rows", morale_rows ) ) {
            return false;
        }
        feedback = obj.get_string( "feedback" );
        activity_started = obj.get_bool( "activity_started", false );
        description = obj.get_string( "description" );
        description_page = obj.get_int( "description_page", 0 );
        description_pages = obj.get_int( "description_pages", 1 );
        if( description.size() > 262144 || description_page < 0 || description_page >= description_pages ||
            ( description_pages > 1 && description.empty() ) ) {
            return false;
        }
        focused = obj.get_bool( "focused" );
        if( !revision || !std::isfinite( weight ) || !std::isfinite( capacity ) ) {
            return false;
        }
        if( !read_rows( obj, profile ) ) {
            return false;
        }
        open_controller.reset();
        if( obj.has_int( "open_controller" ) ) {
            const int index = obj.get_int( "open_controller" );
            if( index < 0 || static_cast<size_t>( index ) >= details.size() || !details[index].controller ) {
                return false;
            }
            open_controller = index;
        }
        if( obj.has_member( "reopen_actions" ) ) {
            reopen_actions = obj.get_member( "reopen_actions" ).get_uint64();
            if( !reopen_actions || std::none_of( details.begin(), details.end(), [&]( const auto &row ) {
                return row.id == reopen_actions;
            } ) ) {
                return false;
            }
        }
        open_documents.reset();
        if( obj.has_int( "open_documents" ) ) {
            const int reader = obj.get_int( "open_documents" );
            if( reader < 0 || static_cast<size_t>( reader ) >= details.size() || view.entries[reader].nearby ) {
                return false;
            }
            open_documents = reader;
        }
        use_index.reset();
        use_choices.clear();
        repair_picker.reset();
        deployments.clear();
        if( obj.has_member( "use_item" ) ) {
            const auto id = obj.get_member( "use_item" ).get_uint64();
            const auto found = std::find_if( details.begin(), details.end(), [&]( const auto &row ) {
                return row.id == id;
            } );
            const auto rows = obj.get_array( "use_choices" );
            if( !id || found == details.end() || rows.size() > 256 ) {
                return false;
            }
            use_index = found - details.begin();
            if( obj.has_object( "repair_picker" ) ) {
                auto &menu = repair_picker.emplace();
                const auto picker = obj.get_object( "repair_picker" );
                menu.page = picker.get_int( "page" );
                menu.more = picker.get_bool( "more" );
                menu.from_tool = picker.get_bool( "from_tool" );
                const auto choices = picker.get_array( "rows" );
                if( menu.page < 0 || menu.page == std::numeric_limits<int>::max() ||
                    choices.size() > repair_page_length || ( menu.more && choices.size() != repair_page_length ) ) {
                    return false;
                }
                for( const JsonArray choice : choices ) {
                    const auto kit = choice[0].get_uint64();
                    const auto target = choice[1].get_uint64();
                    const auto name = choice.get_string( 2 );
                    if( choice.size() != 5 || !kit || !target || kit == target ||
                        ( menu.from_tool ? kit : target ) != id || name.empty() || name.size() > 512 ) {
                        return false;
                    }
                    menu.rows.push_back( { kit, target, name, choice[3].get_bool(), choice[4].get_bool() } );
                }
            }
            for( const JsonArray row : rows ) {
                if( row.size() != 3 && row.size() != 5 ) {
                    return false;
                }
                const auto cmd = row.get_string( 0 );
                const bool deploy = cmd == "deploy_furn" || cmd == "deploy_appliance";
                if( deploy != ( row.size() == 5 ) ) {
                    return false;
                }
                if( deploy ) {
                    const auto sites = row.get_array( 4 );
                    if( sites.size() == 0 || sites.size() > 8 || deployments.count( cmd ) ) {
                        return false;
                    }
                    auto &menu = deployments[cmd];
                    menu.heading = row[3].get_bool();
                    if( menu.heading && cmd != "deploy_appliance" ) {
                        return false;
                    }
                    for( const JsonArray site : sites ) {
                        if( site.size() != 2 || site.get_string( 0 ).size() > 512 ||
                            site.get_int( 1 ) < 0 || site.get_int( 1 ) > OVERMAP_DEPTH + OVERMAP_HEIGHT ) {
                            return false;
                        }
                        menu.sites.emplace_back( site.get_string( 0 ), site.get_int( 1 ) );
                    }
                }
                if( !deploy && !cmd.empty() && cmd != "switch_light" && cmd != "mechanical_switch" &&
                    cmd != "hand_crank" && cmd != "meditate" && cmd != "outfit" && cmd != "read" &&
                    cmd != "consume" && cmd != "cast_item_spell" && cmd != "activate_relic" && cmd != "document_page" &&
                    cmd != "treat" && cmd != "pitch" && cmd != "spell" && cmd != "mend" &&
                    cmd != "repair" && cmd != "robot_page" ) {
                    return false;
                }
                if( ( cmd == "treat" && found->treatment.empty() ) ||
                    ( cmd == "mend" && found->fixes.empty() ) ||
                    ( cmd == "pitch" && found->tent_directions.empty() ) ||
                    ( cmd == "spell" && found->spells.empty() ) ||
                    ( cmd == "repair" && !repair_picker && std::none_of( details.begin(), details.end(), [&]( const detail &target ) {
                        return target.repair_tool == static_cast<int>( *use_index );
                    } ) ) ) {
                    return false;
                }
                use_choices.push_back( { cmd, row.get_string( 1 ), row.get_string( 2 ), !cmd.empty(), false } );
            }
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
    if( verb == "bionic_weapon" && value >= 0 ) {
        const auto found = std::find_if( implants.begin(), implants.end(), [&]( const auto &entry ) {
            return entry.uid == uid && entry.id.str() == id;
        } );
        if( found == implants.end() || static_cast<size_t>( value ) >= found->candidates.size() ) {
            return;
        }
        if( found->paged_weapons ) {
            if( static_cast<size_t>( value ) >= found->weapon_ids.size() ) {
                return;
            }
            out.member( "page", found->weapon_page );
            out.member( "weapon", found->weapon_ids[value] );
        }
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

void inventory_snapshot::pickup_selection( const fp3d_inventory::model &panel, size_t anchor,
        const std::set<size_t> &selected )
{
    if( !pending.empty() || panel.entries.size() != details.size() || anchor >= details.size() ||
        !panel.entries[anchor].nearby || panel.entries[anchor].corpse_busy ) {
        return;
    }
    if( !selected.count( anchor ) ) {
        request( anchor, "pickup" );
        return;
    }
    // Snapshot rows are in parent-first order. A selected container already
    // carries its descendants, including those under unselected inner bags.
    std::vector<bool> covered( details.size(), false );
    std::vector<size_t> rows;
    for( size_t i = 0; i < details.size(); ++i ) {
        const auto &entry = panel.entries[i];
        if( !entry.nearby || ( !covered[i] && ( entry.corpse_busy || !selected.count( i ) ) ) ) {
            continue;
        }
        if( !covered[i] ) {
            rows.push_back( i );
        }
        for( const size_t pocket : details[i].pockets ) {
            for( const size_t child : panel.groups[pocket].entries ) {
                covered[child] = true;
            }
        }
    }
    pickup_many( rows );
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
    if( !haul ) {
        std::vector<std::uint64_t> ids;
        for( size_t i : indices ) {
            if( i >= details.size() ) {
                return;
            }
            ids.push_back( details[i].id );
        }
        out.member( "pickup_ids", ids );
    }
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

void inventory_snapshot::turn_heaters( int direction )
{
    if( !pending.empty() || ( direction != 1 && direction != -1 ) ||
        ( direction == 1 ? !more_heaters : heater_page == 0 ) ) {
        return;
    }
    requested_heater_page = heater_page + direction;
    std::ostringstream buffer;
    JsonOut out( buffer );
    out.start_object();
    out.member( "revision", revision );
    out.member( "items", item_revision );
    out.member( "sequence", ++heater_request );
    out.member( "page", requested_heater_page );
    out.end_object();
    pending = "kitchen:" + buffer.str();
}

bool inventory_snapshot::read_heaters( const std::string &payload )
{
    if( requested_heater_page < 0 || payload.compare( 0, 8, "kitchen:" ) != 0 ) {
        return false;
    }
    try {
        const auto obj = json_loader::from_string( payload.substr( 8 ) ).get_object();
        obj.allow_omitted_members();
        if( obj.get_member( "revision" ).get_uint64() != revision ||
            obj.get_member( "sequence" ).get_uint64() != heater_request ||
            obj.get_int( "page" ) != requested_heater_page ) {
            return false;
        }
        std::vector<heating_option> rows;
        if( obj.get_member( "items" ).get_uint64() != item_revision ||
            !read_heater_rows( obj, rows ) || rows.empty() ) {
            next_items = {};
            feedback = fp3d_ui::text( "Heating options changed. Reopen the menu.",
                                      "加热选项已变化，请重新打开菜单。" );
        } else {
            more_heaters = obj.get_bool( "more_heaters" );
            heaters = std::move( rows );
            heater_page = requested_heater_page;
        }
        requested_heater_page = -1;
        send_after = std::chrono::steady_clock::now() + std::chrono::milliseconds( 85 );
        return true;
    } catch( const JsonError & ) {
        return false;
    }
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

void inventory_snapshot::terminal_request( int choice )
{
    if( !pending.empty() || choice < 0 || static_cast<size_t>( choice ) >= terminal_options.size() ||
        terminal_options[choice].empty() ) {
        return;
    }
    std::ostringstream buffer;
    JsonOut out( buffer );
    out.start_object();
    out.member( "revision", revision );
    out.member( "item_revision", item_revision );
    out.member( "verb", "terminal" );
    out.member( "slot", choice );
    out.member( "terminal", terminal_name );
    out.member( "option", terminal_options[choice] );
    out.end_object();
    pending = buffer.str();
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

void inventory_snapshot::collect_batch( size_t index,
                                        const std::vector<realtime::craft_tank_choice> &choices )
{
    if( !pending.empty() || index >= details.size() ) {
        return;
    }
    const auto key = realtime::craft_tank_request( choices );
    if( key.empty() ) {
        return;
    }
    std::ostringstream buffer;
    JsonOut out( buffer );
    out.start_object();
    out.member( "revision", revision );
    out.member( "item_revision", item_revision );
    out.member( "index", index );
    out.member( "item", details[index].id );
    out.member( "verb", "collect_batch" );
    out.member( "tanks", key );
    out.end_object();
    pending = buffer.str();
}

void inventory_snapshot::pickup_setting( int slot, int move )
{
    if( !pending.empty() || !slot || ( slot >= 32 &&
        static_cast<size_t>( slot - 32 ) >= pickup_patterns.size() ) ) {
        return;
    }
    std::ostringstream buffer;
    JsonOut out( buffer );
    out.start_object();
    out.member( "revision", revision );
    out.member( "item_revision", item_revision );
    out.member( "verb", "pickup_setting" );
    out.member( "flags", pickup_flags );
    out.member( "page", pickup_page );
    out.member( "slot", slot );
    if( slot == 16 || slot == 17 ) {
        out.member( "pattern", pickup_draft );
    } else if( slot == 20 ) {
        out.member( "max_weight", pickup_weight );
        out.member( "max_volume", pickup_volume );
    } else if( slot >= 32 ) {
        out.member( "pattern", pickup_patterns[slot - 32] );
        out.member( "move", move );
    }
    out.end_object();
    pending = buffer.str();
}

void inventory_snapshot::bench_request( bool pack )
{
    if( !bench || !pending.empty() || ( pack ? !bench->portable : !bench->batch ) ) {
        return;
    }
    std::ostringstream buffer;
    JsonOut out( buffer );
    out.start_object();
    out.member( "revision", revision );
    out.member( "item_revision", item_revision );
    out.member( "verb", pack ? "pack_bench" : "craft" );
    if( !pack ) {
        out.member( "recraft", true );
        out.member( "id", bench->last.str() );
        out.member( "batch", bench->batch );
    }
    out.end_object();
    pending = buffer.str();
}

void inventory_snapshot::turn_description( bool forward )
{
    if( !pending.empty() || !revision ||
        ( forward ? description_page + 1 >= description_pages : description_page <= 0 ) ) {
        return;
    }
    std::ostringstream buffer;
    JsonOut out( buffer );
    out.start_object();
    out.member( "revision", revision );
    out.member( "verb", "inspect_page" );
    out.member( "slot", forward ? 1 : -1 );
    out.end_object();
    pending = buffer.str();
}

void inventory_snapshot::turn_page( bool forward, const std::set<size_t> &selected )
{
    if( !pending.empty() || ( forward ? !more_items : item_page == 0 ) ) {
        return;
    }
    std::ostringstream buffer;
    JsonOut out( buffer );
    out.start_object();
    out.member( "revision", revision );
    out.member( "item_revision", item_revision );
    out.member( "verb", "inventory_page" );
    if( !selected.empty() ) {
        if( *selected.rbegin() >= details.size() ) {
            return;
        }
        out.member( "indices", selected );
    }
    out.member( "slot", forward ? 1 : -1 );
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
    if( details[index].id && ( verb == "wear" || verb == "takeoff" || verb == "pulp" ||
                              verb == "butcher" || verb == "consume" || verb == "drop" ||
                              verb == "wield" || verb == "stow" || verb == "use_options" ) ) {
        out.member( "row_id", details[index].id );
    }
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
    if( verb == "wash" || verb == "batch_heat" || verb == "place" || verb == "drop_many" ||
        ( verb == "insert" && ( insert_quantity || !selection.empty() ) ) ) {
        const auto batch = selection.empty() ? std::vector<size_t>{ index } : selection;
        if( batch.size() > 2048 ) {
            return;
        }
        out.member( "indices", batch );
        if( verb == "drop_many" ) {
            std::vector<int> amounts;
            for( size_t i : batch ) {
                if( i >= details.size() ) {
                    return;
                }
                auto amount = use_menu.quantities.find( i );
                amounts.push_back( amount == use_menu.quantities.end() ? details[i].count : amount->second );
            }
            out.member( "amounts", amounts );
        }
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
    if( verb == "pickup" ) {
        out.member( "pickup_ids", std::vector<std::uint64_t>{ details[index].id } );
    }
    requested_program = verb == "program" ? slot : 0;
    if( verb == "pickup_rule" ) {
        out.member( "slot", slot );
        out.member( "item", details[index].id );
        out.member( "included", details[index].automatic );
        out.member( "flags", pickup_flags );
        out.member( "page", pickup_page );
        if( slot == 16 || slot == 17 ) {
            out.member( "pattern", pickup_draft );
        } else if( slot >= 32 && slot - 32 < static_cast<int>( pickup_patterns.size() ) ) {
            out.member( "pattern", pickup_patterns[slot - 32] );
        }
    } else if( verb == "program" || verb == "robot" || verb == "robot_page" ||
               verb == "robot_mode" || verb == "recover" ) {
        out.member( "slot", slot );
    } else if( verb == "layer_to" ) {
        out.member( "target", slot );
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
    } else if( verb == "disassemble" || verb == "bench_resume" ) {
        out.member( "shown", details[index].count );
        out.member( "quantity", slot == -1 ? 0 : slot );
    } else if( verb == "repair_tools" || verb == "repair_page" || verb == "repair_once" || verb == "repair_repeat" ) {
        if( !details[index].id ) {
            return;
        }
        out.member( "item", details[index].id );
        if( verb != "repair_tools" ) {
            if( !repair_picker || use_index != index ) {
                return;
            }
            out.member( "slot", slot );
            out.member( "page", repair_picker->page );
            if( verb == "repair_page" ) {
                if( !( ( slot == 1 && repair_picker->more ) || ( slot == -1 && repair_picker->page > 0 ) ) ) {
                    return;
                }
            } else {
                if( slot < 0 || static_cast<size_t>( slot ) >= repair_picker->rows.size() ) {
                    return;
                }
                const auto &row = repair_picker->rows[slot];
                if( !row.materials || ( verb == "repair_repeat" && !row.repeat ) ) {
                    return;
                }
                out.member( "kit", row.kit );
                out.member( "garment", row.target );
            }
        }
    } else if( verb == "confirm_mending" ) {
        if( slot != details[index].repair_tool || !details[index].repeat_mending ||
            slot < 0 || static_cast<size_t>( slot ) >= details.size() ) {
            return;
        }
        out.member( "slot", slot );
        out.member( "garment", details[index].id );
        out.member( "kit", details[slot].id );
    } else if( verb == "deploy_furn" || verb == "deploy_appliance" ) {
        const auto found = deployments.find( verb );
        if( use_index != index || found == deployments.end() || slot < 0 ||
            static_cast<size_t>( slot ) >= found->second.sites.size() ||
            ( found->second.heading ? pocket < 0 || pocket >= 360 : pocket != -1 ) ) {
            return;
        }
        out.member( "item", details[index].id );
        out.member( "from", details[index].sprite );
        out.member( "slot", slot );
        out.member( "fall", found->second.sites[slot].second );
        out.member( "heading", pocket );
    } else if( verb == "use_options" || verb == "mechanical_switch" || verb == "activate_relic" ||
        verb == "cast_item_spell" ) {
        out.member( "item", details[index].id );
        out.member( "from", details[index].sprite );
    } else if( verb == "switch_light" ) {
        out.member( "item", details[index].id );
        out.member( "on", !details[index].active );
        out.member( "from", details[index].sprite );
    } else if( verb == "unseal" || verb == "unload_solids" || verb == "load_into" ) {
        out.member( "item", details[index].id );
        out.member( "slot", slot );
        if( verb == "unload_solids" ) {
            out.member( slot < 0 ? "pocket" : "quantity", pocket );
        } else if( verb == "load_into" ) {
            if( slot < 0 || static_cast<size_t>( slot ) >= details.size() ) {
                return;
            }
            out.member( "device", details[slot].id );
        }
    } else if( verb == "purify" ) {
        if( slot < 0 || static_cast<size_t>( slot ) >= details.size() ||
            !details[slot].untreated_water ) {
            return;
        }
        out.member( "item", details[index].id );
        out.member( "slot", slot );
        out.member( "device", details[slot].id );
        out.member( "water", details[slot].untreated_water );
    } else if( verb == "eject_cell" ) {
        out.member( "item", details[index].id );
    } else if( verb == "insert_cell" ) {
        if( slot < 0 || static_cast<size_t>( slot ) >= details.size() ) {
            return;
        }
        out.member( "slot", slot );
        out.member( "cell", details[index].id );
        out.member( "device", details[slot].id );
    } else if( verb == "action_page" || verb == "pour_page" ) {
        out.member( "item", details[index].id );
        out.member( "slot", slot );
    } else if( verb == "confirm_implant" ) {
        out.member( "module", details[index].id );
        out.member( "slot", details[index].implant_risk );
    } else if( verb == "corpse_tile" || verb == "corpse_nearby" ) {
        out.member( "slot", slot );
        out.member( "corpse", details[index].id );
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
        out.member( "heater_page", heater_page );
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
    } else if( verb == "gunmod" || verb == "permanent_gunmod" ) {
        const auto &offers = details[index].compatible_guns;
        const auto offer = std::find_if( offers.begin(), offers.end(), [&]( const auto &value ) {
            return value.first == slot;
        } );
        if( offer == offers.end() || pocket < 0 || pocket >= realtime::gunmod_offer::methods ||
            offer->second.chance[pocket] < 0 || offer->second.permanent != ( verb == "permanent_gunmod" ) ) {
            return;
        }
        if( static_cast<size_t>( slot ) >= details.size() || !details[index].id ||
            !details[slot].id ) {
            return;
        }
        out.member( "item", details[index].id );
        out.member( "device", details[slot].id );
        out.member( "slot", slot );
        out.member( "pocket", pocket );
    } else if( verb == "bind" || verb == "treat" || verb == "repair" || verb == "heat_pack" ||
               verb == "toolmod" || verb == "permanent_toolmod" ||
               verb == "groom" || verb == "mend" ||
               verb == "document" || verb == "erase_file" || verb == "document_page" || verb == "pitch" ) {
        out.member( "slot", verb == "document_page" && details[index].document_page == -1 ? 0 : slot );
        if( ( verb == "document" || verb == "erase_file" ) && !selection.empty() ) {
            out.member( "indices", selection );
        }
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
