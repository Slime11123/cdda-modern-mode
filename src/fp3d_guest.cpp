#include "fp3d_guest.h"
#include "fp3d_spawn.h"

#include <algorithm>
#include <map>
#include <set>
#include <sstream>

#include "avatar.h"
#include "cata_scope_helpers.h"
#include "character_id.h"
#include "flexbuffer_json.h"
#include "game.h"
#include "game_constants.h"
#include "json.h"
#include "mission.h"
#include "mission_player.h"
#include "mutation.h"
#include "mutation_prereqs.h"
#include "omdata.h"
#include "options.h"
#include "overmapbuffer.h"
#include "profession.h"
#include "scenario.h"
#include "skill.h"

namespace fp3d_multiplayer
{
namespace
{
struct starting_travel_mission {
    mission_type_id mission_id;
    oter_type_str_id terrain;
    overmap_special_id special;
    int min_distance;
};

// These stock starts only point at an existing destination; their original
// MGOAL_GO_TO_TYPE can be completed without a vehicle, loot, or a new encounter.
// Do not run the JSON start callback, even for these allowlisted missions.
const starting_travel_mission *guest_travel_mission( const mission_type &type )
{
    static const starting_travel_mission travel_missions[] = {
        { mission_type_id( "MISSION_LAST_DELIVERY" ), oter_type_str_id( "mansion_c3" ),
          overmap_special_id( "Mansion_Road" ), 0 },
        { mission_type_id( "MISSION_HELICOPTER_REFUEL" ), oter_type_str_id( "s_air_hangars" ),
          overmap_special_id( "o_airport" ), 0 },
        { mission_type_id( "MISSION_HELICOPTER_CRASH" ), oter_type_str_id( "helipad_nw" ),
          overmap_special_id( "military helipad" ), 25 }
    };
    for( const starting_travel_mission &entry : travel_missions ) {
        if( entry.mission_id == type.id && type.goal == MGOAL_GO_TO_TYPE &&
            entry.terrain == type.target_id ) {
            return &entry;
        }
    }
    return nullptr;
}
} // namespace

bool publish_guest_starting_missions( avatar &who, const scenario &start,
                                      const std::function<bool( bool added )> &publish,
                                      guest_starting_mission_notices &notices )
{
    notices = {};
    std::set<mission_type_id> seen;
    for( const auto &missions : { who.get_active_missions(), who.get_completed_missions(),
                                  who.get_failed_missions() } ) {
        for( const mission *existing : missions ) {
            if( existing ) {
                seen.insert( existing->mission_id() );
            }
        }
    }
    struct starting_mission {
        mission_type_id id;
        std::optional<tripoint_abs_omt> target;
    };
    std::vector<starting_mission> eligible;
    const auto consider = [&]( const std::vector<mission_type_id> &types ) {
        for( const auto &id : types ) {
            if( !seen.insert( id ).second ) {
                continue;
            }
            const mission_type *type = !id.is_null() && id.is_valid() ? mission_type::get( id ) : nullptr;
            const starting_travel_mission *travel = type ? guest_travel_mission( *type ) : nullptr;
            if( travel ) {
                const tripoint_abs_omt origin( who.pos_abs_omt().xy(), 0 );
                const auto target = overmap_buffer.find_closest_loaded_special_tile( origin,
                                    travel->terrain, travel->special, travel->min_distance, OMAPX * 5 );
                if( target ) {
                    eligible.push_back( { id, target } );
                } else {
                    notices.missing_sites.push_back( type->tname() );
                }
                continue;
            }
            using start_handler = void ( * )( mission * );
            const auto *handler = type ? type->start.target<start_handler>() : nullptr;
            if( handler && *handler == &mission_start::standard ) {
                eligible.push_back( { id, std::nullopt } );
            } else {
                // World-generation scripts, spawns and other arbitrary start code are not guest-safe.
                notices.needs_world_start = true;
            }
        }
    };
    consider( start.missions() );
    consider( who.prof->missions() );
    for( const profession *hobby : who.hobbies ) {
        consider( hobby->missions() );
    }
    if( eligible.empty() ) {
        return publish( false );
    }

    std::vector<mission *> assigned;
    assigned.reserve( eligible.size() );
    mission *tracked = who.get_active_mission();
    bool published = false;
    const on_out_of_scope rollback( [&] {
        if( published ) {
            return;
        }
        for( auto i = assigned.rbegin(); i != assigned.rend(); ++i ) {
            const auto active = who.get_active_missions();
            if( std::find( active.begin(), active.end(), *i ) != active.end() ) {
                who.remove_active_mission( **i );
            } else {
                ( *i )->remove_active_world_mission( **i );
            }
        }
        if( tracked ) {
            who.set_active_mission( *tracked );
        }
    } );
    {
        const scoped_mission_player actor( who );
        const scenario *previous = get_scenario();
        const on_out_of_scope restore( [previous] { set_scenario( previous ); } );
        set_scenario( &start );
        for( const starting_mission &planned : eligible ) {
            mission *entry = mission::reserve_new( planned.id, character_id() );
            assigned.push_back( entry );
            entry->assign( who, planned.target );
        }
    }
    published = publish( true );
    return published;
}

std::string guest_choices( const avatar &who, const std::vector<matype_id> &styles )
{
    std::ostringstream buffer;
    JsonOut out( buffer );
    out.start_object();
    out.member( "scenario", get_scenario()->ident() );
    out.member( "profession", who.prof->ident() );
    out.member( "name", who.name );
    out.member( "male", who.male );
    out.member( "outfit", guest_outfit() );
    out.member( "age", who.base_age() );
    out.member( "height", who.base_height() );
    out.member( "str", who.str_max );
    out.member( "dex", who.dex_max );
    out.member( "int", who.int_max );
    out.member( "per", who.per_max );
    if( !styles.empty() ) {
        out.member( "starting_styles", styles );
    }
    out.member( "hobbies" );
    out.start_array();
    for( const profession *h : who.hobbies ) {
        out.write( h->ident() );
    }
    out.end_array();
    out.member( "traits" );
    out.start_array();
    std::vector<trait_id> prerequisites;
    for( const auto &entry : who.get_mutations_variants( true, true ) ) {
        if( who.has_base_trait( entry.trait ) ||
            ( !entry.trait->startingtrait && get_scenario()->traitquery( entry.trait ) ) ) {
            out.start_object();
            out.member( "id", entry.trait );
            out.member( "variant", entry.variant );
            out.end_object();
        } else {
            // Not selectable: only a hint for an existing prerequisite slot.
            prerequisites.push_back( entry.trait );
        }
    }
    out.end_array();
    if( !prerequisites.empty() ) {
        out.member( "prerequisites", prerequisites );
    }
    out.member( "skills" );
    out.start_array();
    for( const Skill &sk : Skill::skills ) {
        const int level = who.get_skill_level( sk.ident() );
        if( level > 0 ) {
            out.start_object();
            out.member( "id", sk.ident() );
            out.member( "level", level );
            out.end_object();
        }
    }
    out.end_array();
    out.end_object();
    return buffer.str();
}

std::unique_ptr<avatar> create_guest_avatar( const JsonObject &obj, const tripoint_abs_ms &pos,
        std::string *rejection )
{
    if( rejection ) {
        rejection->clear();
    }
    const auto reject = [&]( const char *reason ) -> std::unique_ptr<avatar> {
        if( rejection ) {
            *rejection = reason;
        }
        return nullptr;
    };
    obj.allow_omitted_members();
    const string_id<scenario> sc( obj.get_string( "scenario" ) );
    const profession_id job( obj.get_string( "profession" ) );
    if( !sc.is_valid() || sc->scen_is_blacklisted() || !sc->can_pick().success() ) {
        return reject( "scenario_unavailable" );
    }
    if( !job.is_valid() || job->is_hobby() || job->is_blacklisted() || !job->can_pick().success() ) {
        return reject( "profession_unavailable" );
    }
    const auto jobs = sc->permitted_professions();
    if( std::find( jobs.begin(), jobs.end(), job ) == jobs.end() ) {
        return reject( "profession_unavailable" );
    }
    const scenario *previous = get_scenario();
    const on_out_of_scope restore( [previous] { set_scenario( previous ); } );
    set_scenario( &sc.obj() );
    auto who = std::make_unique<avatar>();
    who->prof = &job.obj();
    who->name = obj.get_string( "name" );
    who->male = obj.get_bool( "male" );
    const bool outfit = obj.get_bool( "outfit" );
    const int age = obj.get_int( "age" );
    const int height = obj.get_int( "height" );
    if( who->name.empty() || who->name.size() > 256 || age < 16 || age > 55 ||
        height < Character::min_height() || height > Character::max_height() ||
        std::any_of( who->name.begin(), who->name.end(), []( unsigned char c ) { return c < 32; } ) ) {
        return nullptr;
    }
    who->set_base_age( age );
    who->set_base_height( height );
    who->str_max = obj.get_int( "str" );
    who->dex_max = obj.get_int( "dex" );
    who->int_max = obj.get_int( "int" );
    who->per_max = obj.get_int( "per" );
    const bool limited = get_option<std::string>( "CHARACTER_POINT_POOLS" ) == "multi_pool";
    for( int stat : { who->str_max, who->dex_max, who->int_max, who->per_max } ) {
        if( stat < 4 || stat > ( limited ? MAX_STAT : 20 ) ) {
            return nullptr;
        }
    }
    const auto hobbies = sc->permitted_hobbies();
    for( const std::string id : obj.get_array( "hobbies" ) ) {
        const profession_id h( id );
        if( !h.is_valid() || !h->is_hobby() || h->is_blacklisted() || !h->can_pick().success() ||
            !job->allows_hobby( h ) || std::find( hobbies.begin(), hobbies.end(), h ) == hobbies.end() ||
            !who->hobbies.insert( &h.obj() ).second ) {
            return nullptr;
        }
    }
    who->set_body();
    who->add_traits();
    for( const auto *h : who->hobbies ) {
        for( const auto &locked : h->get_locked_traits() ) {
            if( !who->has_trait( locked.trait ) ) {
                if( who->has_conflicting_trait( locked.trait ) || job->is_forbidden_trait( locked.trait ) ||
                    sc->is_forbidden_trait( locked.trait ) ) {
                    return nullptr;
                }
                who->toggle_trait_deps( locked.trait, locked.variant );
            }
        }
    }
    std::set<trait_id> seen;
    std::map<trait_id, std::string> requested;
    int good = 0;
    int bad = 0;
    for( const JsonObject entry : obj.get_array( "traits" ) ) {
        const trait_id t( entry.get_string( "id" ) );
        const auto variant = entry.get_string( "variant" );
        if( !t.is_valid() || !seen.insert( t ).second || ( !variant.empty() && !t->variant( variant ) ) ) {
            return reject( "trait_unavailable" );
        }
        if( who->has_trait( t ) ) {
            continue;
        }
        if( !sc->traitquery( t ) || mutation_branch::trait_is_blacklisted( t ) ||
            job->is_forbidden_trait( t ) ||
            std::any_of( who->hobbies.begin(), who->hobbies.end(), [&]( const profession *h ) {
                return h->is_forbidden_trait( t );
            } ) ) {
            return reject( "trait_unavailable" );
        }
        good += std::max( 0, t->points );
        bad -= std::min( 0, t->points );
        if( limited && std::max( good, bad ) > get_option<int>( "MAX_TRAIT_POINTS" ) ) {
            return reject( "trait_limit" );
        }
        requested.emplace( t, variant );
    }

    // A draft describes the final traits, not a sequence of menu clicks.
    // Start with the highest mutations so native generation supplies their
    // prerequisites. Replaying those as separate picks would trigger the
    // picker's lower-trait and same-type exclusions (e.g. CHITIN2 + CHITIN3).
    std::set<trait_id> visited;
    std::vector<trait_id> order;
    const auto visit = [&]( const auto &self, const trait_id &t ) -> void {
        if( !visited.insert( t ).second ) {
            return;
        }
        for( const auto *group : { &t->prereqs, &t->prereqs2 } ) {
            for( const trait_id &pre : *group ) {
                self( self, pre );
            }
        }
        if( requested.count( t ) ) {
            order.push_back( t );
        }
    };
    for( const auto &entry : requested ) {
        visit( visit, entry.first );
    }
    {
        std::set<trait_id> preferred = seen;
        if( obj.has_array( "prerequisites" ) ) {
            for( const std::string id : obj.get_array( "prerequisites" ) ) {
                const trait_id pre( id );
                if( visited.count( pre ) && !mutation_branch::trait_is_blacklisted( pre ) ) {
                    preferred.insert( pre );
                }
            }
        }
        const scoped_mutation_prereqs branch( *who, preferred );
        for( auto it = order.rbegin(); it != order.rend(); ++it ) {
            if( who->has_permanent_trait( *it ) ) {
                continue;
            }
            if( who->has_conflicting_trait( *it ) ) {
                return reject( "trait_conflict" );
            }
            who->toggle_trait_deps( *it, requested.at( *it ) );
        }
    }
    for( const trait_id &id : seen ) {
        if( !who->has_permanent_trait( id ) ) {
            return reject( "trait_conflict" );
        }
    }
    std::set<skill_id> skills;
    for( const JsonObject entry : obj.get_array( "skills" ) ) {
        const skill_id id( entry.get_string( "id" ) );
        const int level = entry.get_int( "level" );
        if( !id.is_valid() || id->is_contextual_skill() || !skills.insert( id ).second ||
            level < 2 || level > MAX_SKILL ) {
            return nullptr;
        }
        who->set_skill_level( id, level );
        who->set_knowledge_level( id, level );
    }
    std::optional<std::vector<matype_id>> styles;
    if( obj.has_member( "starting_styles" ) ) {
        if( !obj.has_array( "starting_styles" ) ) {
            return nullptr;
        }
        styles.emplace();
        for( const std::string id : obj.get_array( "starting_styles" ) ) {
            styles->emplace_back( id );
            if( !styles->back().is_valid() ) {
                return nullptr;
            }
        }
    }
    who->setID( g->assign_npc_id() );
    who->setpos( pos, false );
    if( !finish_guest( *who, outfit, styles ) ) {
        return nullptr;
    }
    record_birth( *who );
    return who;
}
}
