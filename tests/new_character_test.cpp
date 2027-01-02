#include <cstddef>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "avatar.h"
#include "cata_catch.h"
#include "cata_scope_helpers.h"
#include "chargen_background.h"
#include "inventory.h"
#include "item.h"
#include "mutation.h"
#include "pimpl.h"
#include "player_helpers.h"
#include "profession.h"
#include "scenario.h"
#include "string_formatter.h"
#include "type_id.h"
#include "visitable.h"

static const trait_id trait_ALBINO( "ALBINO" );
static const trait_id trait_ANTIFRUIT( "ANTIFRUIT" );
static const trait_id trait_ANTIJUNK( "ANTIJUNK" );
static const trait_id trait_ANTIWHEAT( "ANTIWHEAT" );
static const trait_id trait_ASTHMA( "ASTHMA" );
static const trait_id trait_LACTOSE( "LACTOSE" );
static const trait_id trait_MEATARIAN( "MEATARIAN" );
static const trait_id trait_TAIL_FLUFFY( "TAIL_FLUFFY" );
static const trait_id trait_VEGETARIAN( "VEGETARIAN" );
static const trait_id trait_WOOLALLERGY( "WOOLALLERGY" );

static std::ostream &operator<<( std::ostream &s, const std::vector<trait_id> &v )
{
    for( const auto &e : v ) {
        s << e.c_str() << " ";
    }
    return s;
}

static std::vector<trait_id> next_subset( const std::vector<trait_id> &set )
{
    // Doing it this way conveniently returns a vector containing solely set[foo] before
    // it returns any other vectors with set[foo] in it
    static unsigned bitset = 0;
    std::vector<trait_id> ret;

    ++bitset;
    // Check each bit position for a match
    for( size_t idx = 0; idx < set.size(); idx++ ) {
        if( bitset & ( 1 << idx ) ) {
            ret.push_back( set[idx] );
        }
    }
    return ret;
}

static bool try_set_traits( const std::vector<trait_id> &traits )
{
    avatar &player_character = get_avatar();
    player_character.clear_mutations();
    player_character.add_traits(); // mandatory prof/scen traits
    std::vector<trait_id> oked_traits;
    for( const trait_id &tr : traits ) {
        if( player_character.has_conflicting_trait( tr ) ||
            !get_scenario()->traitquery( tr ) ) {
            return false;
        } else if( !player_character.has_trait( tr ) ) {
            oked_traits.push_back( tr );
        }
    }
    player_character.set_mutations( oked_traits );
    return true;
}

static int get_item_count( const std::set<const item *> &items )
{
    int sum = 0;
    for( const item *it : items ) {
        sum += it->count();
    }
    return sum;
}

struct failure {
    string_id<profession> prof;
    std::vector<trait_id> mut;
    itype_id item_name;
    std::string reason;
};

namespace std
{
template<>
struct less<failure> {
    bool operator()( const failure &lhs, const failure &rhs ) const {
        return lhs.prof < rhs.prof;
    }
};
} // namespace std

TEST_CASE( "background_selection_can_always_be_undone", "[chargen_background]" )
{
    const scenario *previous = get_scenario();
    on_out_of_scope reset( [previous] { set_scenario( previous ); } );
    set_scenario( scenario::generic() );
    avatar draft;
    draft.prof = profession::generic();
    draft.set_body();
    chargen_backgrounds picker;
    const profession &swim = profession_id( "swimming_expert" ).obj();
    const profession &camp = profession_id( "camping" ).obj();
    const trait_id outdoors( "OUTDOORSMAN" );
    const trait_id cardio( "GOODCARDIO" );

    SECTION( "every background granting traits can be picked and removed twice" ) {
        for( const profession_id &id : profession::get_all_hobbies() ) {
            const auto grants = id->get_locked_traits();
            if( grants.empty() ) {
                continue;
            }
            CAPTURE( id.str() );
            for( int attempt = 0; attempt < 2; ++attempt ) {
                REQUIRE( picker.toggle( draft, id.obj() ).success() );
                REQUIRE( draft.hobbies.count( &id.obj() ) == 1 );
                for( const auto &grant : grants ) {
                    CAPTURE( grant.trait.str() );
                    CHECK( draft.has_trait( grant.trait ) );
                }
                REQUIRE( picker.toggle( draft, id.obj() ).success() );
                CHECK( draft.hobbies.empty() );
                CHECK( draft.get_mutations( true, true ).empty() );
            }
        }
    }
    SECTION( "a selected background can be removed even from a conflicting draft" ) {
        const profession &games = profession_id( "vid_games" ).obj();
        const profession &coffee = profession_id( "caffiend" ).obj();
        REQUIRE( picker.toggle( draft, games ).success() );
        CHECK_FALSE( picker.toggle( draft, coffee ).success() );
        CHECK( draft.hobbies.count( &coffee ) == 0 );
        // A template or randomized draft can already contain both backgrounds.
        draft.hobbies.insert( &coffee );
        draft.toggle_trait_deps( trait_id( "SLEEPY" ) );
        REQUIRE( picker.toggle( draft, games ).success() );
        CHECK( draft.hobbies.count( &games ) == 0 );
        CHECK_FALSE( draft.has_trait( trait_id( "WAKEFUL" ) ) );
        CHECK( draft.has_trait( trait_id( "SLEEPY" ) ) );
        REQUIRE( picker.toggle( draft, coffee ).success() );
        CHECK_FALSE( draft.has_trait( trait_id( "STIMBOOST" ) ) );
    }
    SECTION( "shared grants survive until the last background is removed" ) {
        REQUIRE( picker.toggle( draft, swim ).success() );
        REQUIRE( picker.toggle( draft, camp ).success() );
        REQUIRE( picker.toggle( draft, swim ).success() );
        CHECK( draft.has_trait( outdoors ) );
        CHECK_FALSE( draft.has_trait( cardio ) );
        REQUIRE( picker.toggle( draft, camp ).success() );
        CHECK_FALSE( draft.has_trait( outdoors ) );
    }
    SECTION( "a scenario keeps its required trait after dropping the background" ) {
        set_scenario( &string_id<scenario>( "medieval" ).obj() );
        draft.prof = &profession_id( "churl" ).obj();
        draft.add_traits();
        const auto &meditation = profession_id( "meditation" ).obj();
        const trait_id spiritual( "SPIRITUAL" );
        REQUIRE( get_scenario()->is_locked_trait( spiritual ) );
        REQUIRE( draft.has_trait( spiritual ) );
        REQUIRE( picker.toggle( draft, meditation ).success() );
        REQUIRE( picker.toggle( draft, meditation ).success() );
        CHECK( draft.has_trait( spiritual ) );
        CHECK_FALSE( draft.has_trait( trait_id( "OPTIMISTIC" ) ) );
    }
    SECTION( "removing a mutation-only grant cannot add a base trait" ) {
        draft.hobbies.insert( &camp );
        draft.set_mutation( outdoors );
        REQUIRE_FALSE( draft.has_base_trait( outdoors ) );
        REQUIRE( picker.toggle( draft, camp ).success() );
        CHECK_FALSE( draft.has_permanent_trait( outdoors ) );
        CHECK_FALSE( draft.has_base_trait( outdoors ) );
    }
    SECTION( "profession and manually selected traits survive removal" ) {
        draft.prof = &profession_id( "professional_swimmer" ).obj();
        draft.add_traits();
        draft.toggle_trait_deps( cardio );
        REQUIRE( draft.has_trait( outdoors ) );
        const auto &baseball = profession_id( "baseball_expert" ).obj();
        REQUIRE( picker.toggle( draft, swim ).success() );
        REQUIRE( picker.toggle( draft, baseball ).success() );
        REQUIRE( picker.toggle( draft, swim ).success() );
        REQUIRE( picker.toggle( draft, baseball ).success() );
        CHECK( draft.has_trait( outdoors ) );
        CHECK( draft.has_trait( cardio ) );
    }
}

// TODO: According to profiling (interrupt, backtrace, wait a few seconds, repeat) with a sample
// size of 20, 70% of the time is due to the call to Character::set_mutation in try_set_traits.
// When the mutation stuff isn't commented out, the test takes 110 minutes (not a typo)!

/**
 * Disabled temporarily because 3169 profession combinations do not work and need to be fixed in json
 */
TEST_CASE( "starting_items", "[slow]" )
{
    // Every starting trait that interferes with food/clothing
    const std::vector<trait_id> mutations = {
        trait_ALBINO,
        trait_ANTIFRUIT,
        trait_ANTIJUNK,
        trait_ANTIWHEAT,
        //trait_id( "ARM_TENTACLES" ),
        //trait_id( "BEAK" ),
        //trait_id( "CARNIVORE" ),
        //trait_id( "HERBIVORE" ),
        //trait_id( "HOOVES" ),
        trait_LACTOSE,
        //trait_id( "LEG_TENTACLES" ),
        trait_MEATARIAN,
        trait_ASTHMA,
        //trait_id( "RAP_TALONS" ),
        //trait_id( "TAIL_FLUFFY" ),
        //trait_id( "TAIL_LONG" ),
        trait_VEGETARIAN,
        trait_WOOLALLERGY
    };
    // Prof/scen combinations that need to be checked.
    std::unordered_map<const scenario *, std::vector<string_id<profession>>> scen_prof_combos;
    for( const auto &id : scenario::generic()->permitted_professions() ) {
        scen_prof_combos[scenario::generic()].push_back( id );
    }

    std::set<failure> failures;

    avatar &player_character = get_avatar();

    std::vector<trait_id> traits = next_subset( mutations );
    for( ; !traits.empty(); traits = next_subset( mutations ) ) {
        CAPTURE( traits );
        for( const auto &pair : scen_prof_combos ) {
            set_scenario( pair.first );
            INFO( "Scenario = " + pair.first->ident().str() );
            for( const string_id<profession> &prof : pair.second ) {
                CAPTURE( prof );
                player_character.prof = &prof.obj();
                if( !try_set_traits( traits ) ) {
                    continue; // Trait conflict: this prof/scen/trait combo is impossible to attain
                }
                for( int i = 0; i < 2; i++ ) {
                    player_character.clear_worn();
                    player_character.remove_weapon();
                    player_character.inv->clear();
                    player_character.calc_encumbrance();
                    player_character.male = i == 0;

                    player_character.add_profession_items();
                    std::set<const item *> items_visited;
                    const auto visitable_counter = [&items_visited]( const item * it, auto ) {
                        items_visited.emplace( it );
                        return VisitResponse::NEXT;
                    };
                    player_character.visit_items( visitable_counter );
                    player_character.inv->visit_items( visitable_counter );
                    const int num_items_pre_migration = get_item_count( items_visited );
                    items_visited.clear();

                    player_character.visit_items( visitable_counter );
                    const int num_items_post_migration = get_item_count( items_visited );
                    items_visited.clear();

                    if( num_items_pre_migration != num_items_post_migration ) {
                        failure cur_fail;
                        cur_fail.prof = player_character.prof->ident();
                        cur_fail.mut = player_character.get_mutations();
                        cur_fail.reason = string_format( "does not have enough space to store all items." );

                        failures.insert( cur_fail );
                    }
                    CAPTURE( player_character.prof->ident().c_str() );
                    CHECK( num_items_pre_migration == num_items_post_migration );
                } // all genders
            } // all profs
        } // all scens
    }
    std::stringstream failure_messages;
    for( const failure &f : failures ) {
        failure_messages << f.prof.c_str() << " " << f.mut <<
                         " " << f.item_name.str() << ": " << f.reason << "\n";
    }
    INFO( failure_messages.str() );
    REQUIRE( failures.empty() );
}

TEST_CASE( "Generated_character_with_category_mutations", "[mutation]" )
{
    REQUIRE( !trait_TAIL_FLUFFY.obj().category.empty() );
    avatar &u = get_avatar();
    clear_avatar();
    REQUIRE( u.get_mutations().empty() );
    REQUIRE( u.get_base_traits().empty() );
    REQUIRE( u.mutation_category_level.empty() );

    SECTION( "Mutations have category levels" ) {
        u.toggle_trait_deps( trait_TAIL_FLUFFY );
        CHECK( u.has_trait( trait_TAIL_FLUFFY ) );
        CHECK( !u.get_mutations().empty() );
        CHECK( u.get_base_traits().empty() );
        CHECK( !u.mutation_category_level.empty() );
        u.toggle_trait_deps( trait_TAIL_FLUFFY );
        CHECK( !u.has_trait( trait_TAIL_FLUFFY ) );
        CHECK( u.get_mutations().empty() );
        CHECK( u.get_base_traits().empty() );
        CHECK( u.mutation_category_level.empty() );
    }

    SECTION( "Category mutations can be removed" ) {
        u.toggle_trait_deps( trait_TAIL_FLUFFY );
        CHECK( u.has_trait( trait_TAIL_FLUFFY ) );
        u.remove_mutation( trait_TAIL_FLUFFY );
        CHECK( !u.has_trait( trait_TAIL_FLUFFY ) );
    }
}
