#include "fp3d_guest.h"

#include <algorithm>
#include <set>
#include <sstream>

#include "avatar.h"
#include "cata_scope_helpers.h"
#include "character_id.h"
#include "flexbuffer_json.h"
#include "game.h"
#include "game_constants.h"
#include "json.h"
#include "mutation.h"
#include "options.h"
#include "profession.h"
#include "scenario.h"
#include "skill.h"

namespace fp3d_multiplayer
{
std::string guest_choices( const avatar &who )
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
    out.member( "hobbies" );
    out.start_array();
    for( const profession *h : who.hobbies ) {
        out.write( h->ident() );
    }
    out.end_array();
    out.member( "traits" );
    out.start_array();
    const auto base = who.get_base_traits();
    for( const auto &entry : who.get_mutations_variants( true, true ) ) {
        if( std::find( base.begin(), base.end(), entry.trait ) != base.end() ) {
            out.start_object();
            out.member( "id", entry.trait );
            out.member( "variant", entry.variant );
            out.end_object();
        }
    }
    out.end_array();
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

std::unique_ptr<avatar> create_guest_avatar( const JsonObject &obj, const tripoint_abs_ms &pos )
{
    obj.allow_omitted_members();
    const string_id<scenario> sc( obj.get_string( "scenario" ) );
    const profession_id job( obj.get_string( "profession" ) );
    if( !sc.is_valid() || sc->scen_is_blacklisted() || !sc->can_pick().success() ||
        !job.is_valid() || job->is_hobby() || job->is_blacklisted() || !job->can_pick().success() ) {
        return nullptr;
    }
    const auto jobs = sc->permitted_professions();
    if( std::find( jobs.begin(), jobs.end(), job ) == jobs.end() ) {
        return nullptr;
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
    int good = 0;
    int bad = 0;
    for( const JsonObject entry : obj.get_array( "traits" ) ) {
        const trait_id t( entry.get_string( "id" ) );
        const auto variant = entry.get_string( "variant" );
        if( !t.is_valid() || !seen.insert( t ).second || ( !variant.empty() && !t->variant( variant ) ) ) {
            return nullptr;
        }
        if( who->has_trait( t ) ) {
            continue;
        }
        if( !sc->traitquery( t ) || mutation_branch::trait_is_blacklisted( t ) ||
            job->is_forbidden_trait( t ) || who->has_conflicting_trait( t ) ||
            std::any_of( who->hobbies.begin(), who->hobbies.end(), [&]( const profession *h ) {
                return h->is_forbidden_trait( t );
            } ) ) {
            return nullptr;
        }
        good += std::max( 0, t->points );
        bad -= std::min( 0, t->points );
        if( limited && std::max( good, bad ) > get_option<int>( "MAX_TRAIT_POINTS" ) ) {
            return nullptr;
        }
        who->toggle_trait_deps( t, variant );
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
    who->setID( g->assign_npc_id() );
    who->setpos( pos, false );
    if( !finish_guest( *who, outfit ) ) {
        return nullptr;
    }
    return who;
}
}
