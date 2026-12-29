#include "effect_on_condition.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <list>
#include <memory>
#include <unordered_map>
#include <ostream>
#include <queue>
#include <set>

#include "avatar.h"
#include "magic.h"
#include "calendar.h"
#include "cata_utility.h"
#include "cata_variant.h"
#include "character.h"
#include "character_id.h"
#include "condition.h"
#include "creature.h"
#include "creature_tracker.h"
#include "debug.h"
#include "event.h"
#include "flexbuffer_json.h"
#include "game.h"
#include "generic_factory.h"
#include "math_parser_diag_value.h"
#include "mod_tracker.h"
#include "npc.h"
#include "output.h"
#include "profession.h"
#include "realtime_spell_cast.h"
#include "scenario.h"
#include "string_formatter.h"
#include "talker.h"
#include "translations.h"
#include "type_id.h"

namespace io
{
    // *INDENT-OFF*
    template<>
    std::string enum_to_string<eoc_type>( eoc_type data )
    {
        switch ( data ) {
        case eoc_type::ACTIVATION: return "ACTIVATION";
        case eoc_type::RECURRING: return "RECURRING";
        case eoc_type::AVATAR_DEATH: return "AVATAR_DEATH";
        case eoc_type::NPC_DEATH: return "NPC_DEATH";
        case eoc_type::PREVENT_DEATH: return "PREVENT_DEATH";
        case eoc_type::EVENT: return "EVENT";
        case eoc_type::NUM_EOC_TYPES: break;
        }
        cata_fatal( "Invalid eoc_type" );
    }    
    // *INDENT-ON*
} // namespace io

namespace
{
generic_factory<effect_on_condition>
effect_on_condition_factory( "effect_on_condition" );
} // namespace

template<>
const effect_on_condition &effect_on_condition_id::obj() const
{
    return effect_on_condition_factory.obj( *this );
}

/** @relates string_id */
template<>
bool string_id<effect_on_condition>::is_valid() const
{
    return effect_on_condition_factory.is_valid( *this );
}

void effect_on_conditions::check_consistency()
{
}

namespace
{
// Inspect the loaded definition, not the ID: mods can replace vanilla EOCs.
// Math can ask for keyboard input. Accept only local progress counters and
// simple thresholds, leaving execution to the normal dialogue interpreter.
// This translation unit is shared by all tile builds. ENABLE_FP3D is
// attached only to the FP3D sources, not to the common EOC loader.
#if defined(TILES)
std::set<effect_on_condition_id> verified_health_scripts;
std::set<effect_on_condition_id> verified_form_scripts;

// These Magiclysm forms run nested EOCs. Check each loaded callback too,
// since another mod can replace an inline EOC independently of its parent.
void register_form_script( const JsonObject &jo, const effect_on_condition_id &id )
{
    static const std::map<std::string, std::uint64_t> forms = {
        { "EOC_DRUID_SHIFTER_BEAR_FORM_activated", 0xca44db678af16ce6ULL },
        { "EOC_DRUID_SHIFTER_BEAR_FORM_activated_2", 0x46b945136572f34eULL },
        { "EOC_DRUID_SHIFTER_BEAR_FORM_activated_3", 0xec44c2e1bfffbd5eULL },
        { "EOC_DRUID_SHIFTER_BEAR_FORM_deactivate_future", 0xb2d6959bfd67bd96ULL },
        { "EOC_DRUID_SHIFTER_BEAR_FORM_deactivated", 0xc5ca6a1aa9573172ULL },
        { "EOC_DRUID_SHIFTER_COUGAR_FORM_activated", 0x1c556d45ab6f4ea6ULL },
        { "EOC_DRUID_SHIFTER_COUGAR_FORM_activated_2", 0xe5adfc3f37127318ULL },
        { "EOC_DRUID_SHIFTER_COUGAR_FORM_activated_3", 0x4e335797d9be2a8fULL },
        { "EOC_DRUID_SHIFTER_COUGAR_FORM_deactivate_future", 0xde0e5dd18738d108ULL },
        { "EOC_DRUID_SHIFTER_COUGAR_FORM_deactivated", 0xe33c0eba1640d221ULL },
        { "EOC_DRUID_SHIFTER_DEER_FORM_activated", 0x1ed68140b70ecfa1ULL },
        { "EOC_DRUID_SHIFTER_DEER_FORM_activated_2", 0xaece3bf06775c0b5ULL },
        { "EOC_DRUID_SHIFTER_DEER_FORM_activated_3", 0x8e9e83a732fd677ULL },
        { "EOC_DRUID_SHIFTER_DEER_FORM_deactivate_future", 0x352a5ebf2d715ac2ULL },
        { "EOC_DRUID_SHIFTER_DEER_FORM_deactivated", 0xc645bb80e124f50eULL },
        { "EOC_DRUID_SHIFTER_RAVEN_FORM_activated", 0x4d8b68199e8d8cddULL },
        { "EOC_DRUID_SHIFTER_RAVEN_FORM_activated_2", 0x972493dd2bec0f9dULL },
        { "EOC_DRUID_SHIFTER_RAVEN_FORM_activated_3", 0x54db69af00f80056ULL },
        { "EOC_DRUID_SHIFTER_RAVEN_FORM_deactivate_future", 0xf2314a5fa2171136ULL },
        { "EOC_DRUID_SHIFTER_RAVEN_FORM_deactivated", 0x1020be1bc7410527ULL },
    };
    const auto expected = forms.find( id.str() );
    if( expected != forms.end() ) {
        std::uint64_t value = 14695981039346656037ULL;
        for( const unsigned char byte : jo.str() ) {
            value = ( value ^ byte ) * 1099511628211ULL;
        }
        if( value == expected->second ) {
            verified_form_scripts.insert( id );
        }
    }
}

bool health_condition( const JsonObject &cond, unsigned depth = 0 )
{
    cond.allow_omitted_members();
    if( cond.size() != 1 || depth > 3 ) {
        return false;
    }
    if( cond.has_string( "u_has_effect" ) || cond.has_string( "u_has_bionics" ) ) {
        return true;
    }
    if( cond.has_object( "not" ) ) {
        return health_condition( cond.get_object( "not" ), depth + 1 );
    }
    if( !cond.has_array( "and" ) ) {
        return false;
    }
    for( const JsonValue child : cond.get_array( "and" ) ) {
        if( !child.test_object() || !health_condition( child.get_object(), depth + 1 ) ) {
            return false;
        }
    }
    return true;
}

bool health_steps( const JsonArray &steps, unsigned depth = 0 )
{
    if( depth > 2 || steps.size() > 32 ) {
        return false;
    }
    for( const JsonValue value : steps ) {
        if( !value.test_object() ) {
            return false;
        }
        const auto step = value.get_object();
        step.allow_omitted_members();
        if( step.size() == 2 && step.has_string( "u_add_effect" ) && step.has_string( "duration" ) ) {
            const auto id = step.get_string( "u_add_effect" );
            if( ( id == "subaquatic_sonar" && step.get_string( "duration" ) == "PERMANENT" ) ||
                ( id == "adrenaline" && step.get_string( "duration" ) == "150 s" ) ||
                ( id == "meth" && step.get_string( "duration" ) == "200 s" ) ) {
                continue;
            }
        }
        if( step.size() == 1 && step.has_string( "u_lose_effect" ) ) {
            continue;
        }
        if( step.size() == 1 && step.has_array( "u_lose_effect" ) ) {
            const auto effects = step.get_array( "u_lose_effect" );
            bool literal = effects.size() <= 64;
            for( const JsonValue id : effects ) {
                literal &= id.test_string();
            }
            if( literal ) {
                continue;
            }
        }
        if( step.size() == 1 && step.has_int( "turn_cost" ) && step.get_int( "turn_cost" ) == 1 ) {
            continue;
        }
        if( step.size() == 1 && step.has_array( "math" ) ) {
            const auto expr = step.get_array( "math" );
            if( expr.size() == 1 && expr.has_string( 0 ) &&
                ( expr.get_string( 0 ) == "u_val('pkill') = 0" || expr.get_string( 0 ) == "u_val('stim') = 0" ) ) {
                continue;
            }
        }
        if( step.size() == 2 && step.has_object( "if" ) && step.has_array( "then" ) &&
            health_condition( step.get_object( "if" ) ) && health_steps( step.get_array( "then" ), depth + 1 ) ) {
            continue;
        }
        return false;
    }
    return true;
}
#endif

// A script ID is not a permission. Verify the loaded failure definition,
// including its condition, before a remote cast may enter the interpreter.
std::set<effect_on_condition_id> verified_spell_failures;
std::set<effect_on_condition_id> verified_proficiency_gains;
std::set<effect_on_condition_id> verified_spell_bonuses;
std::map<effect_on_condition_id, std::string> verified_spell_scripts;

// Match the loaded math and both branches, including their order. An override
// with a prompt, a world mutation or another actor must never run for a guest.
struct spell_school {
    std::string gain;
    std::string flag;
    std::string prof;
    std::string first;
    std::string second;
};
const spell_school schools[] = {
    { "EVOCATION", "EVOCATION", "evocation", "damage", "" },
    { "CHANNELING", "CHANNELING", "channel", "casting_time", "cost" },
    { "SUMMONING", "CONJURATION", "summon", "duration", "cost" },
    { "ENHANCEMENT", "ENHANCEMENT", "enhancement", "duration", "casting_time" },
    { "ENERVATION", "ENERVATION", "enervation", "duration", "aoe" },
    { "CONVEYANCE", "CONVEYANCE", "conveyance", "cost", "range" },
    { "RESTORATION", "RESTORATION", "restoration", "damage", "casting_time" },
    { "TRANSFORMATION", "TRANSFORMATION", "transformation", "casting_time", "duration" }
};

bool matches_spell_math( const JsonObject &step, const std::vector<std::string> &expected )
{
    step.allow_omitted_members();
    if( step.size() != 1 || !step.has_array( "math" ) ) {
        return false;
    }
    const auto args = step.get_array( "math" );
    if( args.size() != expected.size() ) {
        return false;
    }
    for( size_t i = 0; i < expected.size(); ++i ) {
        if( !args.has_string( i ) || args.get_string( i ) != expected[i] ) {
            return false;
        }
    }
    return true;
}

std::string proficiency_percent( const spell_school &school, int tier )
{
    static const std::string ranks[] = { "beginner", "apprentice", "master" };
    return "u_proficiency('prof_magic_" + school.prof + "_" + ranks[tier] + "', 'format': 'percent')";
}

static bool timed_spell_buff( const JsonObject &step, const std::string &effect,
                              const std::string &duration )
{
    step.allow_omitted_members();
    return step.size() == 2 && step.has_string( "u_add_effect" ) &&
           step.get_string( "u_add_effect" ) == effect && step.has_object( "duration" ) &&
           matches_spell_math( step.get_object( "duration" ), { duration } );
}

static bool wilds_condition( const JsonObject &condition )
{
    condition.allow_omitted_members();
    if( condition.size() != 1 || !condition.has_array( "and" ) ) {
        return false;
    }
    const auto parts = condition.get_array( "and" );
    if( parts.size() != 3 || !parts.has_string( 0 ) || parts.get_string( 0 ) != "u_is_outside" ||
        !parts.has_object( 1 ) || !parts.has_object( 2 ) ) {
        return false;
    }
    const auto terrain = parts.get_object( 1 );
    const auto away = parts.get_object( 2 );
    terrain.allow_omitted_members();
    away.allow_omitted_members();
    if( terrain.size() != 1 || !terrain.has_array( "or" ) ||
        away.size() != 1 || !away.has_object( "not" ) ) {
        return false;
    }
    const auto flags = terrain.get_array( "or" );
    const auto road = away.get_object( "not" );
    road.allow_omitted_members();
    if( flags.size() != 3 || road.size() != 2 || !road.has_string( "u_near_om_location" ) ||
        road.get_string( "u_near_om_location" ) != "road" || !road.has_int( "range" ) ||
        road.get_int( "range" ) != 1 ) {
        return false;
    }
    static const std::string expected[] = { "SHRUB", "DIGGABLE", "YOUNG" };
    for( size_t i = 0; i < 3; ++i ) {
        if( !flags.has_object( i ) ) {
            return false;
        }
        const auto flag = flags.get_object( i );
        flag.allow_omitted_members();
        if( flag.size() != 1 || !flag.has_string( "u_is_on_terrain_with_flag" ) ||
            flag.get_string( "u_is_on_terrain_with_flag" ) != expected[i] ) {
            return false;
        }
    }
    return true;
}

static std::string conditional_buff( const JsonObject &jo, const std::string &id )
{
    if( !jo.has_object( "condition" ) || !jo.has_array( "effect" ) || !jo.has_array( "false_effect" ) ) {
        return {};
    }
    const auto yes = jo.get_array( "effect" );
    const auto no = jo.get_array( "false_effect" );
    if( yes.size() != ( id == "EOC_NATURE_COMMUNE" ? 3u : 1u ) ||
        no.size() != 1 || !yes.has_object( 0 ) || !no.has_object( 0 ) ) {
        return {};
    }
    const auto msg = no.get_object( 0 );
    msg.allow_omitted_members();
    if( msg.size() != 2 || !msg.has_string( "type" ) || msg.get_string( "type" ) != "bad" ||
        !msg.has_string( "u_message" ) || msg.get_string( "u_message" ).find( '<' ) != std::string::npos ) {
        return {};
    }
    if( id == "EOC_EARTHSHAPER_DANGERSENSE" &&
        matches_spell_math( jo.get_object( "condition" ), { "u_val('pos_z') <= 0" } ) &&
        timed_spell_buff( yes.get_object( 0 ), "effect_tremorsense",
                          "(u_spell_level('earthshaper_danger_sense') * 300) * channeling_proficiency_modifier()" ) ) {
        return "earthshaper_danger_sense";
    }
    if( ( id == "EOC_DRUID_RESTORATION" || id == "EOC_DRUID_TRAVERSE_THE_WILDS" ||
          id == "EOC_NATURE_COMMUNE" ) && wilds_condition( jo.get_object( "condition" ) ) ) {
        if( id == "EOC_NATURE_COMMUNE" && yes.has_object( 1 ) && yes.has_object( 2 ) &&
            timed_spell_buff( yes.get_object( 0 ), "natures_commune",
                              "( 300 + (u_spell_level('druid_natures_commune') * 165)) * ( channeling_proficiency_modifier() )" ) ) {
            const auto remove = yes.get_object( 1 );
            const auto gain = yes.get_object( 2 );
            remove.allow_omitted_members();
            gain.allow_omitted_members();
            if( remove.size() == 1 && remove.has_string( "u_lose_morale" ) &&
                remove.get_string( "u_lose_morale" ) == "morale_forest_unity" &&
                gain.size() == 5 && gain.has_string( "u_add_morale" ) &&
                gain.get_string( "u_add_morale" ) == "morale_forest_unity" &&
                gain.has_int( "max_bonus" ) && gain.get_int( "max_bonus" ) == 50 &&
                gain.has_object( "bonus" ) && matches_spell_math( gain.get_object( "bonus" ),
                    { "5 + (u_spell_level('druid_natures_commune') * 3)  * ( channeling_proficiency_modifier() )" } ) &&
                gain.has_object( "duration" ) && matches_spell_math( gain.get_object( "duration" ),
                    { "( 300 + (u_spell_level('druid_natures_commune') * 165) )  * ( channeling_proficiency_modifier() )" } ) &&
                gain.has_object( "decay_start" ) && matches_spell_math( gain.get_object( "decay_start" ),
                    { "(( 300 + (u_spell_level('druid_natures_commune') * 165) ) / 2)  * ( channeling_proficiency_modifier() )" } ) ) {
                return "druid_natures_commune";
            }
        }
        if( id == "EOC_DRUID_RESTORATION" && timed_spell_buff( yes.get_object( 0 ), "flask_regeneration",
                "( 150 + (u_spell_level('druid_healing') * 30)) * ( restoration_proficiency_modifier() )" ) ) {
            return "druid_healing";
        }
        if( id == "EOC_DRUID_TRAVERSE_THE_WILDS" && timed_spell_buff( yes.get_object( 0 ),
                "effect_druid_traverse_the_wilds",
                "( 900 + (u_spell_level('druid_traverse_the_wilds') * 900)) * enhancement_proficiency_modifier()" ) ) {
            return "druid_traverse_the_wilds";
        }
    }
    return {};
}

// Rituals run the mod's own environmental tests and skill roll. Admit only
// read-only location/time predicates, a single personal mutation and plain
// failure messages. Revalidate the separately registered inline EOC as well.
static bool ritual_condition( const JsonValue &value, int depth = 0 )
{
    if( depth > 5 ) {
        return false;
    }
    if( value.test_string() ) {
        return value.get_string() == "is_day" || value.get_string() == "u_is_outside";
    }
    if( !value.test_object() ) {
        return false;
    }
    const auto obj = value.get_object();
    obj.allow_omitted_members();
    if( obj.size() == 2 && obj.has_string( "u_near_om_location" ) && obj.has_int( "range" ) ) {
        const int range = obj.get_int( "range" );
        return range == 4 || range == 15;
    }
    if( obj.size() != 1 ) {
        return false;
    }
    if( obj.has_member( "not" ) ) {
        return ritual_condition( obj.get_member( "not" ), depth + 1 );
    }
    if( obj.has_array( "and" ) || obj.has_array( "or" ) ) {
        const auto parts = obj.get_array( obj.has_array( "and" ) ? "and" : "or" );
        if( parts.empty() || parts.size() > 8 ) {
            return false;
        }
        for( const JsonValue part : parts ) {
            if( !ritual_condition( part, depth + 1 ) ) {
                return false;
            }
        }
        return true;
    }
    return obj.has_string( "u_is_on_terrain" ) || obj.has_string( "u_is_on_terrain_with_flag" ) ||
           obj.has_string( "u_at_om_location" ) ||
           matches_spell_math( obj, { "u_val('pos_z') >= 1" } ) ||
           matches_spell_math( obj, { "u_val('pos_z') >= 4" } ) ||
           matches_spell_math( obj, { "time_since('midnight', 'unit': 'hours') >= 11" } ) ||
           matches_spell_math( obj, { "time_since('midnight', 'unit': 'hours') <= 13" } );
}

static std::string mana_ritual( const JsonObject &jo, const std::string &id )
{
    static const std::map<std::string, std::string> rituals = {
        { "MANA_ADD1", "mana_upgrade_efficiency_01" }, { "MANA_ADD2", "mana_upgrade_efficiency_02" },
        { "MANA_REGEN1", "mana_upgrade_regeneration_01" }, { "MANA_REGEN2", "mana_upgrade_regeneration_02" },
        { "MANA_MULT1", "mana_upgrade_sensitivity_01" }, { "MANA_MULT2", "mana_upgrade_sensitivity_02" }
    };
    const std::string prefix = "EOC_SPELL_GRANT_";
    if( id.compare( 0, prefix.size(), prefix ) || !jo.has_object( "condition" ) ||
        !jo.has_array( "effect" ) || !jo.has_array( "false_effect" ) ) {
        return {};
    }
    const bool inner = id.size() >= 6 && id.compare( id.size() - 6, 6, "_PART2" ) == 0;
    const std::string trait = id.substr( prefix.size(), id.size() - prefix.size() - ( inner ? 6 : 0 ) );
    const auto match = rituals.find( trait );
    const auto yes = jo.get_array( "effect" );
    const auto no = jo.get_array( "false_effect" );
    if( match == rituals.end() || yes.size() != 1 || !yes.has_object( 0 ) ||
        no.size() != 1 || !no.has_object( 0 ) ) {
        return {};
    }
    const auto step = yes.get_object( 0 );
    const auto msg = no.get_object( 0 );
    step.allow_omitted_members();
    msg.allow_omitted_members();
    if( msg.size() != 1 || !msg.has_string( "u_message" ) ||
        msg.get_string( "u_message" ).find( '<' ) != std::string::npos ) {
        return {};
    }
    if( inner ) {
        const auto roll = jo.get_object( "condition" );
        roll.allow_omitted_members();
        if( roll.size() == 2 && roll.has_int( "difficulty" ) && roll.get_int( "difficulty" ) == 15 &&
            roll.has_object( "roll_contested" ) && matches_spell_math( roll.get_object( "roll_contested" ),
                { "u_spell_level('" + match->second + "') + (u_skill('spellcraft') / 2 )" } ) &&
            step.size() == 3 && step.has_string( "u_mutate_towards" ) &&
            step.get_string( "u_mutate_towards" ) == trait && step.has_string( "category" ) &&
            step.get_string( "category" ) == "MANATOUCHED" && step.has_bool( "use_vitamins" ) &&
            !step.get_bool( "use_vitamins" ) ) {
            return match->second + "_PART2";
        }
        return {};
    }
    if( step.size() != 1 || !step.has_array( "run_eocs" ) ||
        !ritual_condition( jo.get_member( "condition" ) ) ) {
        return {};
    }
    const auto calls = step.get_array( "run_eocs" );
    if( calls.size() == 1 && calls.has_object( 0 ) ) {
        const auto child = calls.get_object( 0 );
        child.allow_omitted_members();
        if( child.has_string( "id" ) && child.get_string( "id" ) == id + "_PART2" ) {
            return match->second;
        }
    }
    return {};
}

// These self spells schedule callbacks, operate on worn items, or cast nested
// spells. Pin the reviewed Magiclysm definitions without reimplementing their
// formulas. Each fingerprint covers the entire parsed object (FNV-1a over
// Json::str(), including ordered arrays). Recheck callbacks after all mods
// load, since a later override can replace even an inline EOC by ID.
struct personal_script_chain {
    std::string spell_name;
    std::uint64_t definition;
    std::map<std::string, std::uint64_t> callbacks;
};

const std::map<std::string, personal_script_chain> &personal_script_chains()
{
    static const std::map<std::string, personal_script_chain> chains = {
        { "EOC_ANIMIST_SPIRIT_WALKING", { "animist_spirit_walking", 0x72b2136dd1ed2f57ULL, {} } },
        { "EOC_CLEANSING_FLAME_FIRE_FOOSTEPS", { "burning_trail", 0x6ae4244f4e77290fULL, {
                    { "EOC_CLEANSING_FLAME_FIRE_FOOSTEPS_2", 0x06ac20687ccd4fe6ULL },
                    { "EOC_CLEANSING_FLAME_FIRE_FOOSTEPS_3", 0x45a86e9705e58e08ULL },
                    { "EOC_CLEANSING_FLAME_FIRE_FOOSTEPS_CLEANUP", 0x352c8f49c3157cd7ULL },
                } } },
        { "EOC_CLASSLESS_CLEAN_CLOTHING_AND_SELF", { "classless_clean_clothing_and_self", 0x1a95f061506e2ea7ULL, {
                    { "EOC_CLASSLESS_CLEAN_CLOTHING_AND_SELF_ITEMS", 0x53cd6ccf911da2a5ULL },
                } } },
        { "EOC_GAIN_WHISPER_LEAVES", { "druid_whisper_leaves", 0x0944a81534e59dddULL, {
                    { "EOC_LOSE_WHISPER_LEAVES", 0xf0959f4a1eab75efULL },
                } } },
        { "EOC_SOUL_AFTERBURNER", { "soul_afterburner", 0x84a19c0ca97b6b8cULL, {} } },
        { "EOC_CONJURE_UPS_INITIATE", { "technomancer_conjure_ups", 0x7aa6956653209558ULL, {
                    { "EOC_CONJURE_UPS_EFFECT", 0x5f26937c11d0a5d2ULL },
                    { "EOC_CONJURE_UPS_EFFECT_AMMEND_ITEM_COUNT", 0x00079938ed5dcfedULL },
                    { "EOC_CONJURE_UPS_EFFECT_BEGIN", 0x2bd3b8cd151e9cefULL },
                    { "EOC_CONJURE_UPS_EFFECT_GET_ITEM_COUNT", 0xa2cb531863fc3439ULL },
                    { "EOC_CONJURE_UPS_EFFECT_GET_ITEM_COUNT_2", 0xf32c2c7de63001afULL },
                    { "EOC_CONJURE_UPS_EFFECT_POWER_ITEMS", 0x3e169dea3d0117eaULL },
                    { "EOC_CONJURE_UPS_EFFECT_POWER_ITEMS_DISTRIBUTION", 0xb3109d757ac88dceULL },
                    { "EOC_CONJURE_UPS_REMOVER", 0xa156e11333002e2dULL },
                } } },
        { "EOC_ANIMIST_SLOW_FOOD_ROTTING_SPELL", { "animist_slow_food_rotting_spell", 0x3436c0d71f8f1c1aULL, {
                    { "EOC_ANIMIST_SLOW_FOOD_ROTTING_SPELL_ITEM", 0xb413f1cf425c5bbdULL },
                } } },
        { "EOC_GIANT_GROWTH_MUTATION", { "biomancer_giant_growth", 0x9ccee5b60ce3f8e7ULL, {
                    { "EOC_GIANT_GROWTH_MUTATION_REMOVE", 0x267fa9b4849a5410ULL },
                } } },
        { "eoc_crystal_spawn", { "crystallize_mana", 0x1f187f9487b03ba7ULL, {} } },
        { "EOC_DEMON_POSSESSION", { "demonic_possession", 0xa892666e64074551ULL, {
                    { "EOC_DEMON_POSSESSION_REMOVE", 0x837cde7d9fe4bdfbULL },
                } } },
        { "EOC_DRUID_TEMPORARY_SPRING", { "druid_create_temporary_spring", 0x35bae67c10749179ULL, {} } },
        { "EOC_DRUID_DISINFECTANT", { "druid_disinfectant", 0x553ff7d8ba947b56ULL, {
                    { "EOC_DRUID_DISINFECTANT_ITEM_ACTIVATE", 0x32dc18b9161dbb47ULL },
                    { "EOC_DRUID_DISINFECTANT_REMOVE", 0x95d8efcccb38121cULL },
                } } },
        { "EOC_DRUID_RENEW_FOREST_SPELL", { "druid_renew_forest_spell", 0x9f52b94e632f206bULL, {
                    { "EOC_DRUID_RENEW_FOREST_SPELL_2", 0x5ecd2f9819c120c1ULL },
                } } },
        { "EOC_DRUID_BRAMBLES_SELECTOR", { "druid_summon_brambles", 0xf1a40b40a3f50fc0ULL, {
                    { "EOC_DRUID_BRAMBLES_SELECTOR_ARC", 0x173951c525623943ULL },
                    { "EOC_DRUID_BRAMBLES_SELECTOR_LINE", 0xbe49e4ed6fa3e553ULL },
                } } },
        { "EOC_DRUID_TREE_AWAKENING", { "druid_turn_tree_into_treant", 0x1a230f548c6a4c0aULL, {
                    { "EOC_DRUID_TREE_AWAKENING_ACTION", 0x48ea1b7e109c3db0ULL },
                } } },
        { "EOC_EOC_DRUID_SHAPE_WOOD", { "druid_wood_living_tree_spell", 0xe736c2bcbd5e598fULL, {} } },
        { "EOC_DUST_REBORN_INITIAL", { "dust_reborn", 0x855eee4dff3ca8b3ULL, {} } },
        { "EOC_EARTHSHAPER_EARTH_GATE_TELEPORT_CHECK", { "earthshaper_diggable_teleport", 0xa1d285c3ff4b5a77ULL, {} } },
        { "EOC_EARTHSHAPER_GRANITE_AEGIS", { "earthshaper_granite_aegis", 0xc774501fc42ddca1ULL, {} } },
        { "EOC_EARTHSHAPER_REPAIR_METAL_STONE", { "earthshaper_repair_metal_stone", 0xe2085802aa9ce10bULL, {
                    { "EOC_EARTHSHAPER_REPAIR_METAL_STONE_ITEM", 0x306ccef75477869cULL },
                } } },
        { "EOC_EARTHSHAPER_MAP", { "earthshaper_reveal_world_map", 0x5638886550068252ULL, {
                    { "EOC_EARTHSHAPER_MAP_ITEM_01", 0xcb39ca7ca82586e5ULL },
                    { "EOC_EARTHSHAPER_MAP_ITEM_01_ACTIVATE", 0x8607a5a1eefac61eULL },
                    { "EOC_EARTHSHAPER_MAP_ITEM_02", 0xa23135f97d2eba58ULL },
                    { "EOC_EARTHSHAPER_MAP_ITEM_02_ACTIVATE", 0x8775389cd285b883ULL },
                    { "EOC_EARTHSHAPER_MAP_ITEM_03", 0xd4e799b6db37afcfULL },
                    { "EOC_EARTHSHAPER_MAP_ITEM_03_ACTIVATE", 0x8ebf6074b402eca4ULL },
                    { "EOC_EARTHSHAPER_MAP_ITEM_04", 0x2f87aff2cab8ae82ULL },
                    { "EOC_EARTHSHAPER_MAP_ITEM_04_ACTIVATE", 0x799600d6021600c9ULL },
                    { "EOC_EARTHSHAPER_MAP_ITEM_05", 0x9fd1468126d12821ULL },
                    { "EOC_EARTHSHAPER_MAP_ITEM_05_ACTIVATE", 0xfe673f7a9e348e3aULL },
                    { "EOC_EARTHSHAPER_MAP_ITEM_06", 0x78d6f6f2a93ae554ULL },
                    { "EOC_EARTHSHAPER_MAP_ITEM_06_ACTIVATE", 0x3c16fce6561a1e8fULL },
                } } },
        { "EOC_EARTHSHAPER_SLEEP_IN_EARTH", { "earthshaper_sleep_in_earth", 0x3c5b48c2bb294f67ULL, {
                    { "EOC_EARTHSHAPER_SLEEP_IN_EARTH_2", 0x13d324f574823d37ULL },
                } } },
        { "EOC_EARTHSHAPER_UTILITY_MOLDING", { "eshaper_spawn_tools", 0x79d6e9599050a17fULL, {
                    { "EOC_EARTHSHAPER_UTILITY_MOLDING_AXE", 0x768bd504f6dc56ccULL },
                    { "EOC_EARTHSHAPER_UTILITY_MOLDING_HAMMER", 0x762fc14abfc7c6b0ULL },
                    { "EOC_EARTHSHAPER_UTILITY_MOLDING_KNIFE", 0xb96c890b93bf7b4aULL },
                    { "EOC_EARTHSHAPER_UTILITY_MOLDING_PICKAXE", 0x47114678221242e6ULL },
                    { "EOC_EARTHSHAPER_UTILITY_MOLDING_SHOVEL", 0x0f4df9c774276508ULL },
                } } },
        { "EOC_GOBLIN_WARG_TAMING", { "goblin_tame_warg_spell", 0x600bf55d04c1dff2ULL, {
                    { "EOC_GOBLIN_WARG_TAMING_01", 0x2f3d2d3472951eeaULL },
                    { "EOC_GOBLIN_WARG_TAMING_01_ACTIVATE", 0x977e0b333e292a27ULL },
                } } },
        { "EOC_KELVINIST_HEAT_FOOD_SPELL", { "kelvinist_heat_food", 0xeeb8e5af812416ecULL, {
                    { "EOC_KELVINIST_HEAT_FOOD_SPELL_ITEM", 0xe6ad2202f39fad4dULL },
                } } },
        { "EOC_KELVINIST_SET_EVERYONE_ON_FIRE", { "kelvinist_set_everyone_on_fire", 0x87412a85505ed978ULL, {} } },
        { "EOC_MAGUS_DIAMOND_IMBUEMENT", { "magus_diamond_imbuement", 0xfc8680db4c5cb487ULL, {
                    { "EOC_MAGUS_DIAMOND_IMBUEMENT_ITEM", 0x3e13a5951793495eULL },
                } } },
        { "EOC_MAGUS_PUSH_NEARBY_ENEMIES_BACK", { "magus_push_nearby_enemies_back", 0xe3993d6ca5be8ff3ULL, {} } },
        { "EOC_SUMMON_ZOMBIE", { "summon_undead", 0x11e54262a96a0bcbULL, {} } },
        { "EOC_SUMMON_ZOMBIE_SWARM", { "summon_undead_swarm", 0x4f06ff0840918f35ULL, {} } },
        { "EOC_TECHNOMANCER_POWER_LINKAGE", { "technomancer_create_ups_connection", 0xbef80c1b2912bea2ULL, {
                    { "EOC_TECHNOMANCER_POWER_LINKAGE_ITEM", 0x1df561029569d75dULL },
                } } },
        { "EOC_DRUID_SHIFTER_RAVEN_FORM_ASCEND", { "druid_raven_form_fly_upward", 0x882ec070648251ebULL, {} } },
        { "EOC_FORGE_TELEPORT", { "forge_teleport", 0x9f564de3633fb123ULL, {
                    { "EOC_VALIDATE_FORGE", 0x637c76d5b67c3075ULL },
                } } },
        { "EOC_FORGE_RETURN_TELEPORT", { "forge_return_teleport", 0xbaef0913829ac223ULL, {} } },
        { "EOC_MANA_LEECH_UNLOCK", { "mana_leech_unlock", 0xcc0a432d81253dd0ULL, {} } },
        { "EOC_STAG_BEETLE_SELECTOR", { "mag_open_beetle_ball_large", 0xc71b7ac9ea42bf8dULL, {
                    { "EOC_CALL_STAG_BEETLE", 0xe513d13461698709ULL },
                    { "EOC_CALL_FORAGING_BEETLES", 0xfe14aa15d2faa603ULL },
                    { "EOC_SUMMON_STAG_BEETLE", 0xb3bfe15d231633e5ULL },
                    { "EOC_LOSE_STAG_BEETLE_BOND", 0x0cf6d09d292bfd6eULL },
                } } },
        { "EOC_GAIN_CLOAK_OF_FROG_MUTATIONS", { "stormshaper_cloak_frog_transform", 0xa0c72d34935a1902ULL, {
                    { "EOC_LOSE_CLOAK_OF_FROG_MUTATIONS", 0x0696c76782c77787ULL },
                } } },
    };
    return chains;
}

std::string checked_personal_script( const JsonObject &jo, const std::string &id )
{
    const auto matches = [&]( std::uint64_t expected ) {
        std::uint64_t value = 14695981039346656037ULL;
        for( const unsigned char byte : jo.str() ) {
            value = ( value ^ byte ) * 1099511628211ULL;
        }
        return value == expected;
    };
    for( const auto &[root, chain] : personal_script_chains() ) {
        if( id == root ) {
            return matches( chain.definition ) ? chain.spell_name : "";
        }
        const auto child = chain.callbacks.find( id );
        if( child != chain.callbacks.end() ) {
            return matches( child->second ) ? chain.spell_name + ":callback" : "";
        }
    }
    return {};
}

// Resolve indirect u_cast_spell targets after all overrides. The parent
// definition alone cannot establish what those spell IDs now do.
bool checked_script_spells( const std::string &name )
{
    struct linked_spell {
        const char *id;
        const char *effect;
        const char *data;
    };
    static const std::map<std::string, std::vector<linked_spell>> links = {
        { "mag_open_beetle_ball_large", {
                { "mag_summon_mushrooms", "spawn_item", "mushroom_collection" },
                { "mag_call_stag_beetle_real", "summon", "mon_mag_stag_beetle" },
            } },
        { "mana_leech_unlock", {
                { "gain_mana_leech_shackle_unlocked", "spawn_item", "mana_leech_shackle_unlocked" },
            } },
        { "crystallize_mana", {
                { "crystallize_mana_1", "spawn_item", "crystallized_mana" },
                { "crystallize_mana_crystal_5", "spawn_item", "crystallized_mana" },
            } },
        { "demonic_possession", {
                { "demonic_possession_real", "spawn_item", "demon_possession_aura" },
            } },
        { "druid_summon_brambles", {
                { "druid_summon_brambles_arc", "ter_transform", "druid_summoned_brambles" },
                { "druid_summon_brambles_line", "ter_transform", "druid_summoned_brambles" },
            } },
        { "eshaper_spawn_tools", {
                { "eshaper_spawn_axe", "spawn_item", "eshaper_ax" },
                { "eshaper_spawn_hammer", "spawn_item", "eshaper_hammer" },
                { "eshaper_spawn_knife", "spawn_item", "eshaper_knife" },
                { "eshaper_spawn_pickaxe", "spawn_item", "eshaper_pickaxe" },
                { "eshaper_spawn_shovel", "spawn_item", "eshaper_shovel" },
            } },
        { "kelvinist_set_everyone_on_fire", {
                { "kelvinist_set_everyone_on_fire_secondary", "attack", "onfire" },
            } },
        { "summon_undead", {
                { "summon_skeleton", "summon", "mon_skeleton" },
                { "summon_skeleton_brute", "summon", "mon_skeleton_brute" },
                { "summon_skeleton_hulk", "summon", "mon_skeleton_hulk" },
                { "summon_tough_zombie", "summon", "mon_zombie_tough" },
                { "summon_zombie", "summon", "mon_zombie" },
                { "summon_zombie_brute", "summon", "mon_zombie_brute" },
            } },
        { "summon_undead_swarm", {
                { "summon_dog_skeleton", "summon", "mon_dog_skeleton" },
                { "summon_dog_skeleton_brute", "summon", "mon_dog_skeleton_brute" },
                { "summon_dog_zombie_brute", "summon", "mon_dog_zombie_brute" },
                { "summon_dog_zombie_hulk", "summon", "mon_dog_zombie_hulk" },
                { "summon_wolf_skeleton", "summon", "mon_wolf_skeleton" },
                { "summon_zombie_dog", "summon", "mon_zombie_dog" },
                { "summon_zougar", "summon", "mon_zougar" },
                { "summon_zougar_hunter", "summon", "mon_zougar_hunter" },
            } },
    };
    const auto found = links.find( name );
    if( found == links.end() ) {
        return true;
    }
    for( const auto &link : found->second ) {
        const spell_id id( link.id );
        if( !id.is_valid() ) {
            return false;
        }
        const spell child( id );
        if( child.get_src().str() != "magiclysm" || id->effect_name != link.effect ||
            child.effect_data() != link.data || child.has_flag( spell_flag::WONDER ) ||
            child.has_flag( spell_flag::SWAP_POS ) || child.has_flag( spell_flag::RANDOM_TARGET ) ||
            child.has_flag( spell_flag::SPAWN_GROUP ) != ( id.str() == "mag_summon_mushrooms" ) ) {
            return false;
        }
        const auto &extras = id->additional_spells;
        if( id.str() == "demonic_possession_real" ) {
            if( extras.size() != 1 || !extras.front().self ||
                extras.front().id.str() != "eoc_summon_setup" || !extras.front().id.is_valid() ||
                extras.front().id->effect_name != "effect_on_condition" ||
                !extras.front().id->additional_spells.empty() ||
                !realtime::peer_proficiency_effect( effect_on_condition_id(
                            spell( extras.front().id ).effect_data() ) ) ) {
                return false;
            }
        } else if( !extras.empty() ) {
            return false;
        }
    }
    return true;
}

bool soul_afterburner_children()
{
    const spell_id boost( "soul_afterburner_real" );
    const spell_id burn( "soul_afterburner_effect_1" );
    const spell_id backlash( "soul_afterburner_cooldown_backlash" );
    const spell_id setup( "eoc_enhancement_setup" );
    for( const spell_id &child : { boost, burn, backlash, setup } ) {
        if( !child.is_valid() ) {
            return false;
        }
        const spell sp( child );
        auto targets = child->valid_targets;
        targets.reset( spell_target::self );
        if( sp.get_src().str() != "magiclysm" || targets.any() ||
            !sp.is_valid_target( spell_target::self ) || sp.has_flag( spell_flag::RANDOM_TARGET ) ||
            sp.has_flag( spell_flag::SWAP_POS ) || sp.has_flag( spell_flag::WONDER ) || child->field ||
            ( child != boost && !child->additional_spells.empty() ) ) {
            return false;
        }
    }
    const auto &extras = boost->additional_spells;
    return boost->effect_name == "mod_moves" && extras.size() == 2 &&
           extras[0].id == burn && extras[0].self && extras[1].id == setup && extras[1].self &&
           burn->effect_name == "attack" && spell( burn ).effect_data() == "soul_burn" &&
           backlash->effect_name == "attack" && spell( backlash ).effect_data().empty() &&
           setup->effect_name == "effect_on_condition" &&
           realtime::peer_proficiency_effect( effect_on_condition_id( spell( setup ).effect_data() ) );
}

// Keep the original interpreter and its target/caster binding. Only the
// audited branches may run inside an unattended guest simulation tick.
std::string personal_spell_script( const JsonObject &jo, const std::string &id )
{
    if( const std::string simple = checked_personal_script( jo, id ); !simple.empty() ) {
        return simple;
    }
    if( jo.has_member( "false_effect" ) ) {
        if( id.find( "EOC_SPELL_GRANT_MANA_" ) == 0 ) {
            return mana_ritual( jo, id );
        }
        if( id == "EOC_EARTHSHAPER_DANGERSENSE" || id == "EOC_DRUID_RESTORATION" ||
            id == "EOC_DRUID_TRAVERSE_THE_WILDS" || id == "EOC_NATURE_COMMUNE" ) {
            return conditional_buff( jo, id );
        }
        return {};
    }
    if( id == "EOC_BIO_GET_MORE_BLOOD" && !jo.has_member( "condition" ) && jo.has_array( "effect" ) ) {
        const auto steps = jo.get_array( "effect" );
        if( steps.size() != 2 ) {
            return {};
        }
        for( size_t i = 0; i < 2; ++i ) {
            if( !steps.has_object( i ) ) {
                return {};
            }
            const auto step = steps.get_object( i );
            step.allow_omitted_members();
            const std::string value = i == 0 ? "u_vitamin('blood')" : "u_vitamin('redcells')";
            if( step.size() != 2 || !step.has_object( "if" ) || !step.has_object( "then" ) ||
                !matches_spell_math( step.get_object( "if" ), { value + " < 0" } ) ||
                !matches_spell_math( step.get_object( "then" ),
                    { value, "+=", "300 + (u_spell_level('biomancer_get_more_blood') * 150)" } ) ) {
                return {};
            }
        }
        return "biomancer_get_more_blood";
    }
    if( id == "EOC_BIOMANCER_SLOW_BLEEDING" && !jo.has_member( "condition" ) && jo.has_object( "effect" ) ) {
        const auto step = jo.get_object( "effect" );
        step.allow_omitted_members();
        if( step.size() != 2 || !step.has_object( "switch" ) || !step.has_array( "cases" ) ||
            !matches_spell_math( step.get_object( "switch" ), { "u_spell_level('biomancer_slow_bleeding')" } ) ) {
            return {};
        }
        const auto levels = step.get_array( "cases" );
        if( levels.size() != 3 ) {
            return {};
        }
        static constexpr int thresholds[] = { 0, 8, 15 };
        for( size_t i = 0; i < 3; ++i ) {
            if( !levels.has_object( i ) ) {
                return {};
            }
            const auto tier = levels.get_object( i );
            tier.allow_omitted_members();
            if( tier.size() != 2 || !tier.has_int( "case" ) || tier.get_int( "case" ) != thresholds[i] ||
                !tier.has_object( "effect" ) || !timed_spell_buff( tier.get_object( "effect" ),
                    "effect_biomancer_slow_bleeding_0" + std::to_string( i + 1 ),
                    "(( u_spell_level('biomancer_slow_bleeding') * 360 ) + 900 ) * ( enhancement_proficiency_modifier() )" ) ) {
                return {};
            }
        }
        return "biomancer_slow_bleeding";
    }
    if( !jo.has_array( "effect" ) ) {
        return {};
    }
    const auto steps = jo.get_array( "effect" );
    const auto text_is = []( const JsonObject &obj, const std::string &key, const std::string &value ) {
        return obj.has_string( key ) && obj.get_string( key ) == value;
    };
    if( id == "EOC_CLASSLESS_ETHEREAL_GRASP" || id == "EOC_DRUID_VEGGRASP_ENTANGLED" ) {
        if( !text_is( jo, "condition", "has_alpha" ) || steps.size() != 3 ||
            !steps.has_object( 0 ) || !steps.has_object( 1 ) || !steps.has_object( 2 ) ) {
            return {};
        }
        const bool druid = id == "EOC_DRUID_VEGGRASP_ENTANGLED";
        const std::string spell_name = druid ? "druid_veggrasp" : "ethereal_grasp";
        const std::string level = druid ? "u_vegetative_grasp_affected_level" : "u_ethereal_grasp_affected_level";
        const auto last = steps.get_object( 2 );
        last.allow_omitted_members();
        if( matches_spell_math( steps.get_object( 0 ), { level + " = n_spell_level('" + spell_name + "')" } ) &&
            matches_spell_math( steps.get_object( 1 ), {
                "u_evocation_spell_affected_proficiency = (1 + (n_has_proficiency('prof_magic_evocation_beginner') * 0.1 ) + "
                "(n_has_proficiency('prof_magic_evocation_apprentice') * 0.1 ) + (n_has_proficiency('prof_magic_evocation_master') * 0.1 ) )"
            } ) && last.size() == 2 && text_is( last, "u_add_effect", druid ? "entangled" : "effect_ethereal_grasp" ) &&
            last.has_object( "duration" ) && matches_spell_math( last.get_object( "duration" ), {
                "10 + (" + level + ( druid ? " * 5)" : " * 2)" )
            } ) ) {
            return spell_name;
        }
        return {};
    }
    if( jo.has_member( "condition" ) ) {
        return {};
    }
    if( id == "EOC_DRUID_GOODBERRY" && steps.size() == 1 && steps.has_object( 0 ) ) {
        const auto item = steps.get_object( 0 );
        item.allow_omitted_members();
        if( item.size() == 3 && text_is( item, "u_spawn_item", "item_druid_goodberry" ) &&
            item.has_int( "count" ) && item.get_int( "count" ) == 1 &&
            item.has_bool( "suppress_message" ) && item.get_bool( "suppress_message" ) ) {
            return "druid_goodberry";
        }
    }
    if( ( id != "EOC_MAGUS_MARK" && id != "EOC_MAGUS_RECALL" ) || steps.size() != 2 ||
        !steps.has_object( 0 ) || !steps.has_object( 1 ) ) {
        return {};
    }
    const bool mark = id == "EOC_MAGUS_MARK";
    const auto action = steps.get_object( mark ? 0 : 1 );
    const auto msg = steps.get_object( mark ? 1 : 0 );
    action.allow_omitted_members();
    msg.allow_omitted_members();
    const std::string key = mark ? "u_location_variable" : "u_teleport";
    if( msg.size() != 2 || !text_is( msg, "type", "good" ) || !msg.has_string( "u_message" ) ||
        msg.get_string( "u_message" ).find( '<' ) != std::string::npos || !action.has_object( key ) ||
        action.size() != ( mark ? 3u : 1u ) || ( mark &&
        ( !action.has_int( "min_radius" ) || action.get_int( "min_radius" ) != 0 ||
          !action.has_int( "max_radius" ) || action.get_int( "max_radius" ) != 0 ) ) ) {
        return {};
    }
    const auto location = action.get_object( key );
    location.allow_omitted_members();
    if( location.size() == 1 && text_is( location, "u_val", "magus_teleport_mark" ) ) {
        return mark ? "magus_teleport_mark" : "magus_word_of_recall";
    }
    return {};
}

bool proficiency_branch( const JsonObject &branch, const spell_school &school, int tier )
{
    branch.allow_omitted_members();
    const std::string value = proficiency_percent( school, tier );
    if( branch.size() != 3 || !branch.has_object( "if" ) || !branch.has_array( "then" ) ||
        !branch.has_array( "else" ) ||
        !matches_spell_math( branch.get_object( "if" ), { value + " >= 100" } ) ) {
        return false;
    }
    const auto yes = branch.get_array( "then" );
    const auto no = branch.get_array( "else" );
    const std::string lowest = "u_prof_lowest = min(u_prof_level, u_prof_lowest)";
    if( no.size() != 3 || !no.has_object( 0 ) || !no.has_object( 1 ) || !no.has_object( 2 ) ||
        !matches_spell_math( no.get_object( 0 ), { value, "+=", "rng(1,4) / " + std::to_string( 16 << tier ) } ) ||
        !matches_spell_math( no.get_object( 1 ), { "u_prof_level = " + std::to_string( tier ) } ) ||
        !matches_spell_math( no.get_object( 2 ), { lowest } ) ) {
        return false;
    }
    if( tier < 2 ) {
        return yes.size() == 1 && yes.has_object( 0 ) && proficiency_branch( yes.get_object( 0 ), school, tier + 1 );
    }
    return yes.size() == 2 && yes.has_object( 0 ) && yes.has_object( 1 ) &&
           matches_spell_math( yes.get_object( 0 ), { "u_prof_level = 3" } ) &&
           matches_spell_math( yes.get_object( 1 ), { lowest } );
}

bool spell_bonus( const JsonArray &steps, const spell_school &school )
{
    const auto term = [&]( int tier ) {
        return "(" + proficiency_percent( school, tier ) + " / 1000)";
    };
    const std::string sum = "( " + term( 0 ) + " + " + term( 1 ) + " + " + term( 2 ) + " )";
    const auto check = [&]( int i, const std::string &field ) {
        return steps.has_object( i ) && matches_spell_math( steps.get_object( i ), {
            "u_spellcasting_adjustment('" + field + "', 'flag_whitelist': '" + school.flag + "_SPELL')",
            "=", sum + ( field == "cost" || field == "casting_time" ? " * -1" : "" )
        } );
    };
    return steps.size() == ( school.second.empty() ? 1u : 2u ) && check( 0, school.first ) &&
           ( school.second.empty() || check( 1, school.second ) );
}

bool local_failure_condition( const JsonObject &test, unsigned depth = 0 )
{
    test.allow_omitted_members();
    if( depth > 3 || test.size() != 1 ) {
        return false;
    }
    if( test.has_string( "u_has_trait" ) || test.has_string( "u_has_flag" ) ||
        test.has_string( "u_has_effect" ) ) {
        return true;
    }
    if( test.has_object( "not" ) ) {
        return local_failure_condition( test.get_object( "not" ), depth + 1 );
    }
    if( test.has_array( "and" ) ) {
        const auto terms = test.get_array( "and" );
        if( terms.size() > 8 ) {
            return false;
        }
        for( const JsonValue term : terms ) {
            if( !term.test_object() || !local_failure_condition( term.get_object(), depth + 1 ) ) {
                return false;
            }
        }
        return true;
    }
    if( !test.has_object( "x_in_y_chance" ) ) {
        return false;
    }
    const auto chance = test.get_object( "x_in_y_chance" );
    chance.allow_omitted_members();
    if( chance.size() != 2 || !chance.has_int( "x" ) || chance.get_int( "x" ) != 1 ||
        !chance.has_object( "y" ) ) {
        return false;
    }
    const auto denominator = chance.get_object( "y" );
    denominator.allow_omitted_members();
    if( denominator.size() != 1 || !denominator.has_array( "math" ) ) {
        return false;
    }
    const auto expression = denominator.get_array( "math" );
    return expression.size() == 1 && expression.has_string( 0 ) &&
           expression.get_string( 0 ) == "10 - u_vitamin('vitamin_afs_maintained_powers')";
}

bool local_failure_steps( const JsonArray &steps )
{
    if( steps.size() != 1 || !steps.has_object( 0 ) ) {
        return false;
    }
    const auto step = steps.get_object( 0 );
    step.allow_omitted_members();
    if( step.size() != 1 ) {
        return false;
    }
    if( step.has_string( "u_lose_effect" ) ) {
        return true;
    }
    if( !step.has_array( "math" ) ) {
        return false;
    }
    const auto math = step.get_array( "math" );
    return math.size() == 3 && math.has_string( 0 ) && math.has_string( 1 ) && math.has_string( 2 ) &&
           math.get_string( 0 ) == "u_pain()" && math.get_string( 1 ) == "+=" &&
           math.get_string( 2 ) == "rand(2)";
}

bool craft_expression( const JsonObject &obj, bool condition )
{
    if( obj.size() != 1 || !obj.has_array( "math" ) ) {
        return false;
    }
    const JsonArray parts = obj.get_array( "math" );
    if( parts.size() != 1 || !parts.has_string( 0 ) ) {
        return false;
    }
    const std::string expr = parts.get_string( 0 );
    const auto identifier = []( std::string_view name ) {
        return !name.empty() && name.find_first_not_of(
                   "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ_0123456789" ) == std::string_view::npos;
    };
    std::string_view lhs( expr );
    if( !condition ) {
        if( lhs.size() <= 4 || lhs.substr( lhs.size() - 2 ) != "++" ) {
            return false;
        }
        lhs.remove_suffix( 2 );
    } else {
        const size_t pos = lhs.find( " >= " );
        if( pos == std::string_view::npos || pos + 4 == lhs.size() ||
            lhs.find_first_not_of( "0123456789", pos + 4 ) != std::string_view::npos ) {
            return false;
        }
        lhs = lhs.substr( 0, pos );
        constexpr std::string_view skill = "u_skill('";
        if( lhs.size() > skill.size() + 2 && lhs.substr( 0, skill.size() ) == skill &&
            lhs.substr( lhs.size() - 2 ) == "')" ) {
            return identifier( lhs.substr( skill.size(), lhs.size() - skill.size() - 2 ) );
        }
    }
    return lhs.substr( 0, 2 ) == "u_" && identifier( lhs.substr( 2 ) );
}

bool craft_effects( const JsonObject &jo, const char *member )
{
    if( !jo.has_array( member ) ) {
        return false;
    }
    for( const JsonValue value : jo.get_array( member ) ) {
        if( !value.test_object() ) {
            return false;
        }
        const JsonObject step = value.get_object();
        step.allow_omitted_members();
        // Exact field sets exclude popups, indirect variable expressions,
        // nested EOCs and effects which replace the current activity.
        if( step.has_string( "u_message" ) && ( step.size() == 1 ||
                ( step.size() == 2 && step.has_string( "type" ) ) ) ) {
            continue;
        }
        if( step.size() == 5 && step.has_string( "u_add_morale" ) && step.has_int( "bonus" ) &&
            step.has_int( "max_bonus" ) && step.has_string( "duration" ) && step.has_string( "decay_start" ) ) {
            continue;
        }
        if( step.size() == 1 && ( step.has_string( "u_lose_trait" ) || step.has_string( "u_add_trait" ) ||
                                  step.has_string( "u_forget_recipe" ) || craft_expression( step, false ) ) ) {
            continue;
        }
        return false;
    }
    return true;
}

bool craft_activation( const JsonObject &jo )
{
    if( jo.has_member( "condition" ) ) {
        if( !jo.has_object( "condition" ) ) {
            return false;
        }
        const JsonObject check = jo.get_object( "condition" );
        check.allow_omitted_members();
        if( !craft_expression( check, true ) ) {
            return false;
        }
    }
    return craft_effects( jo, "effect" ) &&
           ( !jo.has_member( "false_effect" ) || craft_effects( jo, "false_effect" ) );
}
} // namespace

void effect_on_condition::load( const JsonObject &jo, std::string_view src )
{
    mandatory( jo, was_loaded, "id", id );
    optional( jo, was_loaded, "eoc_type", type, eoc_type::NUM_EOC_TYPES );
    if( jo.has_member( "recurrence" ) ) {
        if( type != eoc_type::NUM_EOC_TYPES && type != eoc_type::RECURRING ) {
            jo.throw_error( "A recurring effect_on_condition must be of type RECURRING." );
        }
        type = eoc_type::RECURRING;
        recurrence = get_duration_or_var( jo, "recurrence", false );
    }
    if( type == eoc_type::NUM_EOC_TYPES ) {
        type = eoc_type::ACTIVATION;
    }

    if( jo.has_member( "deactivate_condition" ) ) {
        read_condition( jo, "deactivate_condition", deactivate_condition, false );
        has_deactivate_condition = true;
    }
    if( jo.has_member( "condition" ) ) {
        read_condition( jo, "condition", condition, false );
        has_condition = true;
    }
    true_effect.load_effect( jo, "effect", std::string( src ) );

    if( jo.has_member( "false_effect" ) ) {
        false_effect.load_effect( jo, "false_effect", std::string( src ) );
        has_false_effect = true;
    }

    optional( jo, was_loaded, "run_for_npcs", run_for_npcs, false );
    optional( jo, was_loaded, "global", global, false );
    if( !global && run_for_npcs ) {
        jo.throw_error( "run_for_npcs should only be true for global effect_on_conditions." );
    }

    if( type == eoc_type::EVENT ) {
        mandatory( jo, was_loaded, "required_event", required_event );
    }
#if defined(TILES)
    verified_form_scripts.erase( id );
    if( src == "magiclysm" && type == eoc_type::ACTIVATION && !global && !was_loaded &&
        !jo.has_member( "copy-from" ) && !has_deactivate_condition ) {
        register_form_script( jo, id );
    }
    // IDs alone are insufficient: installed mods can replace either branch.
    if( id.str() == "EOC_bio_blood_filter" || id.str() == "EOC_BIO_SONAR_activated" ||
        id.str() == "EOC_BIO_SONAR_deactivated" ) {
        verified_health_scripts.erase( id );
        if( !was_loaded && !jo.has_member( "copy-from" ) && type == eoc_type::ACTIVATION &&
            !global && !has_deactivate_condition && !has_false_effect &&
            ( !has_condition || ( jo.has_object( "condition" ) && health_condition( jo.get_object( "condition" ) ) ) ) &&
            jo.has_array( "effect" ) && health_steps( jo.get_array( "effect" ) ) ) {
            verified_health_scripts.insert( id );
        }
    }
#endif
    verified_spell_scripts.erase( id );
    if( src == "magiclysm" && type == eoc_type::ACTIVATION && !global && !was_loaded &&
        !jo.has_member( "copy-from" ) && !has_deactivate_condition ) {
        const std::string name = personal_spell_script( jo, id.str() );
        if( !name.empty() ) {
            verified_spell_scripts.emplace( id, name );
        }
    }
    verified_proficiency_gains.erase( id );
    verified_spell_bonuses.erase( id );
    // Only replay the two actor-local adjustments for a remote spellbook.
    if( src == "bombastic_perks" && id.str() == "EOC_metamagic_quicken" &&
        type == eoc_type::EVENT && required_event == event_type::opens_spellbook && !global &&
        !was_loaded && !jo.has_member( "copy-from" ) && !has_deactivate_condition &&
        !has_false_effect && has_condition && jo.has_array( "effect" ) ) {
        const auto steps = jo.get_array( "effect" );
        const std::string filter = "', 'mod': 'magiclysm', 'flag_blacklist': 'CONSUMES_RUNES' )";
        if( steps.size() == 2 && steps.has_object( 0 ) && steps.has_object( 1 ) &&
            matches_spell_math( steps.get_object( 0 ), {
                "u_spellcasting_adjustment('casting_time" + filter + " = -0.95" } ) &&
            matches_spell_math( steps.get_object( 1 ), {
                "u_spellcasting_adjustment('cost" + filter + " = 1" } ) ) {
            verified_spell_bonuses.insert( id );
        }
    }
    if( !global && !was_loaded && !jo.has_member( "copy-from" ) && !has_deactivate_condition &&
        !has_false_effect && !has_condition && jo.has_array( "effect" ) &&
        id.str().find( "_PROFICIENCY_" ) != std::string::npos ) {
        const auto steps = jo.get_array( "effect" );
        for( const auto &school : schools ) {
            if( type == eoc_type::ACTIVATION && id.str() == "EOC_SPELLCASTING_" + school.gain + "_PROFICIENCY_ADD" &&
                steps.size() == 2 && steps.has_object( 0 ) && steps.has_object( 1 ) &&
                matches_spell_math( steps.get_object( 0 ), { "u_prof_lowest = 4" } ) &&
                proficiency_branch( steps.get_object( 1 ), school, 0 ) ) {
                verified_proficiency_gains.insert( id );
            }
            if( type == eoc_type::EVENT && required_event == event_type::opens_spellbook &&
                id.str() == "EOC_" + school.flag + "_SPELLS_PROFICIENCY_BONUSES" && spell_bonus( steps, school ) ) {
                verified_spell_bonuses.insert( id );
            }
        }
    }
    verified_spell_failures.erase( id );
    if( type == eoc_type::ACTIVATION && !global && !was_loaded && !jo.has_member( "copy-from" ) &&
        !has_deactivate_condition && !has_false_effect && jo.has_array( "effect" ) &&
        local_failure_steps( jo.get_array( "effect" ) ) &&
        ( !has_condition || ( jo.has_object( "condition" ) &&
                               local_failure_condition( jo.get_object( "condition" ) ) ) ) ) {
        verified_spell_failures.insert( id );
    }
    realtime_craft_compatible = type == eoc_type::ACTIVATION && !global && !was_loaded &&
                                !jo.has_member( "copy-from" ) && !has_deactivate_condition && craft_activation( jo );
}

effect_on_condition_id effect_on_conditions::load_inline_eoc( const JsonValue &jv,
        std::string_view src )
{
    if( jv.test_string() ) {
        return effect_on_condition_id( jv.get_string() );
    } else if( jv.test_object() ) {
        effect_on_condition inline_eoc;
        inline_eoc.load( jv.get_object(), src );
        mod_tracker::assign_src( inline_eoc, src );
        effect_on_condition_factory.insert( inline_eoc );
        return inline_eoc.id;
    } else {
        jv.throw_error( "effect_on_condition needs to be either a string or an effect_on_condition object." );
    }
}

static time_duration next_recurrence( const effect_on_condition_id &eoc, dialogue &d )
{
    return eoc->recurrence.evaluate( d );
}

static void process_new_eocs( queued_eocs &eoc_queue,
                              std::vector<effect_on_condition_id> &eoc_vector,
                              std::map<effect_on_condition_id, bool> &new_eocs, bool global_queue );

void effect_on_conditions::load_new_character( Character &you )
{
    bool is_avatar = you.is_avatar();
    // npcs do not have scenario, so check for that
    if( get_scenario() ) {
        for( const effect_on_condition_id &eoc_id : get_scenario()->eoc() ) {
            effect_on_condition eoc = eoc_id.obj();
            if( is_avatar || eoc.run_for_npcs ) {
                queued_eoc new_eoc = queued_eoc{ eoc.id, calendar::turn_zero, {} };
                you.queued_effect_on_conditions.push( new_eoc );
            }
        }
    }

    if( you.get_profession() ) {
        for( const effect_on_condition_id &eoc_id : you.get_profession()->get_eocs() ) {
            effect_on_condition eoc = eoc_id.obj();
            if( is_avatar || eoc.run_for_npcs ) {
                queued_eoc new_eoc = queued_eoc{ eoc.id, calendar::turn_zero, {} };
                you.queued_effect_on_conditions.push( new_eoc );
            }
        }
    }

    // A new survivor in a running world inherits scheduled and dormant global
    // scripts. Keep their existing deadlines and only seed missing definitions.
    std::map<effect_on_condition_id, bool> known_globals;
    const bool realtime = is_avatar && get_creature_tracker().continuous_projection();
    if( realtime ) {
        process_new_eocs( g->queued_global_effect_on_conditions,
                          g->inactive_global_effect_on_condition_vector, known_globals, true );
    }
    for( const effect_on_condition &eoc : effect_on_conditions::get_all() ) {
        if( eoc.type == eoc_type::RECURRING && ( ( is_avatar && eoc.global ) || !eoc.global ) ) {
            if( eoc.global && known_globals.count( eoc.id ) != 0 ) {
                continue;
            }
            dialogue d( get_talker_for( you ), nullptr );
            queued_eoc new_eoc = queued_eoc{ eoc.id, calendar::turn + next_recurrence( eoc.id, d ), {} };
            if( eoc.global ) {
                g->queued_global_effect_on_conditions.push( new_eoc );
            } else {
                you.queued_effect_on_conditions.push( new_eoc );
            }
        }
    }

    effect_on_conditions::process_effect_on_conditions( you, realtime );
}

static void process_new_eocs( queued_eocs &eoc_queue,
                              std::vector<effect_on_condition_id> &eoc_vector,
                              std::map<effect_on_condition_id, bool> &new_eocs, bool global_queue )
{
    queued_eocs temp_queued_eocs;
    while( !eoc_queue.empty() ) {
        // Check if EoC is moved from global to local, or vice versa
        if( eoc_queue.top().eoc.is_valid() && global_queue == eoc_queue.top().eoc->global ) {
            temp_queued_eocs.push( eoc_queue.top() );
            new_eocs[eoc_queue.top().eoc] = false;
        }
        eoc_queue.pop();
    }
    eoc_queue = std::move( temp_queued_eocs );
    for( auto eoc = eoc_vector.begin();
         eoc != eoc_vector.end(); ) {
        // Check if EoC is moved from global to local, or vice versa
        if( !eoc->is_valid() || global_queue != ( *eoc )->global ) {
            eoc = eoc_vector.erase( eoc );
        } else {
            new_eocs[*eoc] = false;
            eoc++;
        }
    }
}

void effect_on_conditions::load_existing_character( Character &you )
{
    bool is_avatar = you.is_avatar();
    std::map<effect_on_condition_id, bool> new_eocs;
    for( const effect_on_condition &eoc : effect_on_conditions::get_all() ) {
        if( eoc.type == eoc_type::RECURRING && ( is_avatar || !eoc.global ) ) {
            new_eocs[eoc.id] = true;
        }
    }
    process_new_eocs( you.queued_effect_on_conditions, you.inactive_effect_on_condition_vector,
                      new_eocs, false );
    if( is_avatar ) {
        process_new_eocs( g->queued_global_effect_on_conditions,
                          g->inactive_global_effect_on_condition_vector, new_eocs, true );
    }

    for( const std::pair<const effect_on_condition_id, bool> &eoc_pair : new_eocs ) {
        if( eoc_pair.second ) {
            dialogue d( get_talker_for( you ), nullptr );
            queue_effect_on_condition( next_recurrence( eoc_pair.first, d ),
                                       eoc_pair.first, you, {} );
        }
    }
}

void effect_on_conditions::queue_effect_on_condition( time_duration duration,
        effect_on_condition_id eoc, Character &you,
        global_variables::impl_t const &context )
{
    queued_eoc new_eoc = queued_eoc{ eoc, calendar::turn + duration, context };
    if( eoc->global ) {
        g->queued_global_effect_on_conditions.push( new_eoc );
    } else if( eoc->type == eoc_type::ACTIVATION || eoc->type == eoc_type::RECURRING ) {
        you.queued_effect_on_conditions.push( new_eoc );
    } else {
        debugmsg( "Invalid effect_on_condition and/or target.  EOC: %s", eoc->id.c_str() );
    }
}

static time_point next_realtime_deadline( time_point due, time_duration period )
{
    // Keep phase without replaying missed scripts against the same world snapshot.
    const auto now = to_turn<long long>( calendar::turn );
    const auto interval = std::max( 1LL, to_turns<long long>( period ) );
    const auto delay = interval - ( now - to_turn<long long>( due ) ) % interval;
    return time_point::from_turn( static_cast<int>( std::min( now + delay,
                                  to_turn<long long>( calendar::turn_max ) ) ) );
}

static void process_eocs( queued_eocs &eoc_queue, std::vector<effect_on_condition_id> &eoc_vector,
                          dialogue &d, bool realtime )
{
    static std::vector<queued_eocs::storage_iter> eocs_to_queue;
    eocs_to_queue.clear();

    while( !eoc_queue.empty() &&
           eoc_queue.top().time <= calendar::turn ) {
        queued_eocs::storage_iter it = eoc_queue.queue.top();
        queued_eoc &top = *it;
        eoc_queue.queue.pop();

        dialogue nested_d{ d };
        for( const auto &val : top.context ) {
            nested_d.set_value( val.first, val.second );
        }
        bool activated = top.eoc->activate( nested_d );
        if( top.eoc->type != eoc_type::RECURRING ) {
            eoc_queue.list.erase( it );
        } else if( !activated && top.eoc->check_deactivate( nested_d ) ) {
            eoc_vector.push_back( top.eoc );
            eoc_queue.list.erase( it );
        } else {
            const time_duration period = next_recurrence( top.eoc, d );
            it->time = realtime ? next_realtime_deadline( it->time, period ) : calendar::turn + period;
            eocs_to_queue.emplace_back( it );
        }
    }
    for( queued_eocs::storage_iter &q_eoc : eocs_to_queue ) {
        eoc_queue.queue.emplace( q_eoc );
    }
}

void effect_on_conditions::process_effect_on_conditions( Character &you, bool realtime )
{
    dialogue d( get_talker_for( you ), nullptr );
    process_eocs( you.queued_effect_on_conditions, you.inactive_effect_on_condition_vector, d, realtime );
    // A remote player is also an avatar. Only the world owner may consume
    // the global queue, even when the remote body ticks first.
    if( &you == &get_avatar() ) {
        process_eocs( g->queued_global_effect_on_conditions, g->inactive_global_effect_on_condition_vector,
                      d, realtime );
    }
}

static void process_reactivation( std::vector<effect_on_condition_id>
                                  &inactive_effect_on_condition_vector,
                                  queued_eocs &queued_effect_on_conditions, dialogue &d )
{
    std::vector<effect_on_condition_id> ids_to_reactivate;
    for( const effect_on_condition_id &eoc : inactive_effect_on_condition_vector ) {
        if( !eoc->check_deactivate( d ) ) {
            ids_to_reactivate.push_back( eoc );
        }
    }
    for( const effect_on_condition_id &eoc : ids_to_reactivate ) {
        queued_effect_on_conditions.push( queued_eoc{ eoc, calendar::turn + next_recurrence( eoc, d ), d.get_context() } );
        inactive_effect_on_condition_vector.erase( std::remove(
                    inactive_effect_on_condition_vector.begin(), inactive_effect_on_condition_vector.end(),
                    eoc ), inactive_effect_on_condition_vector.end() );
    }
}

void effect_on_conditions::process_reactivate( Character &you )
{
    dialogue d( get_talker_for( you ), nullptr );
    process_reactivation( you.inactive_effect_on_condition_vector, you.queued_effect_on_conditions, d );
}

void effect_on_conditions::process_reactivate()
{
    dialogue d( get_talker_for( get_avatar() ), nullptr );
    process_reactivation( g->inactive_global_effect_on_condition_vector,
                          g->queued_global_effect_on_conditions, d );
}

bool effect_on_condition::activate( dialogue &d, bool require_callstack_check ) const
{
    bool retval = false;
    if( require_callstack_check ) {
        d.amend_callstack( "EOC: " + id.str() );
        if( d.get_callstack().size() > 5000 ) {
            if( query_yn( string_format( _( "Possible infinite loop in EOC %s.  Stop execution?" ),
                                         id.str() ) ) ) {
                return false;
            }
        }
    }
    // each version needs a copy of the dialogue to pass down
    dialogue d_eoc( d );
    if( !has_condition || condition( d_eoc ) ) {
        true_effect.apply( d_eoc );
        retval = true;
    } else if( has_false_effect ) {
        false_effect.apply( d_eoc );
    }
    // This works because if global is true then this is recurring and thus should only ever be passed containing the player
    // Thus we just need to run the npcs.
    if( global && run_for_npcs ) {
        for( npc &guy : g->all_npcs() ) {
            dialogue d_npc( get_talker_for( guy ), nullptr, d.get_conditionals(), d.get_context() );
            if( !has_condition || condition( d_npc ) ) {
                true_effect.apply( d_npc );
            } else if( has_false_effect ) {
                false_effect.apply( d_npc );
            }
        }
    }
    return retval;
}

bool effect_on_condition::check_deactivate( const_dialogue const &d ) const
{
    if( !has_deactivate_condition || has_false_effect ) {
        return false;
    }
    return deactivate_condition( d );
}

bool effect_on_condition::test_condition( const_dialogue const &d ) const
{
    return !has_condition || condition( d );
}

void effect_on_condition::apply_true_effects( dialogue &d )  const
{
    true_effect.apply( d );
}

void effect_on_conditions::clear( Character &you )
{
    while( !you.queued_effect_on_conditions.empty() ) {
        you.queued_effect_on_conditions.pop();
    }
    you.inactive_effect_on_condition_vector.clear();
    while( !g->queued_global_effect_on_conditions.empty() ) {
        g->queued_global_effect_on_conditions.pop();
    }
    g->inactive_global_effect_on_condition_vector.clear();
}

void effect_on_conditions::write_eocs_to_file( Character &you )
{
    write_to_file( "eocs.output", [&you]( std::ostream & testfile ) {
        testfile << "Character Name: " + you.get_name() << std::endl;
        testfile << "id;timepoint;recurring" << std::endl;

        testfile << "queued eocs:" << std::endl;
        std::vector<queued_eoc> temp_queue;
        while( !you.queued_effect_on_conditions.empty() ) {
            temp_queue.push_back( you.queued_effect_on_conditions.top() );
            you.queued_effect_on_conditions.pop();
        }

        for( const queued_eoc &queue_entry : temp_queue ) {
            time_duration temp = queue_entry.time - calendar::turn;
            testfile << queue_entry.eoc.c_str() << ";" << to_string( temp ) << std::endl;
        }

        for( const queued_eoc &queued : temp_queue ) {
            you.queued_effect_on_conditions.push( queued );
        }

        testfile << "inactive eocs:" << std::endl;
        for( const effect_on_condition_id &eoc : you.inactive_effect_on_condition_vector ) {
            testfile << eoc.c_str() << std::endl;
        }

    }, "eocs test file" );
}

void effect_on_conditions::write_global_eocs_to_file( )
{
    write_to_file( "eocs.output", [&]( std::ostream & testfile ) {
        testfile << "global" << std::endl;
        testfile << "id;timepoint;recurring" << std::endl;

        testfile << "queued eocs:" << std::endl;
        std::vector<queued_eoc> temp_queue;
        while( !g->queued_global_effect_on_conditions.empty() ) {
            temp_queue.push_back( g->queued_global_effect_on_conditions.top() );
            g->queued_global_effect_on_conditions.pop();
        }

        for( const queued_eoc &queue_entry : temp_queue ) {
            time_duration temp = queue_entry.time - calendar::turn;
            testfile << queue_entry.eoc.c_str() << ";" << to_string( temp ) << std::endl;
        }

        for( const queued_eoc &queued : temp_queue ) {
            g->queued_global_effect_on_conditions.push( queued );
        }

        testfile << "inactive eocs:" << std::endl;
        for( const effect_on_condition_id &eoc : g->inactive_global_effect_on_condition_vector ) {
            testfile << eoc.c_str() << std::endl;
        }

    }, "eocs test file" );
}

void effect_on_conditions::prevent_death()
{
    avatar &player_character = get_avatar();
    dialogue d( get_talker_for( player_character ), nullptr );
    for( const effect_on_condition &eoc : effect_on_conditions::get_all() ) {
        if( eoc.type == eoc_type::PREVENT_DEATH ) {
            eoc.activate( d );
        }
        if( !player_character.is_dead_state() ) {
            player_character.clear_killer();
            break;
        }
    }
}

void effect_on_conditions::avatar_death()
{
    avatar &player_character = get_avatar();
    Creature *klr = player_character.get_killer();
    // Make sure the creature still exists in game
    klr = !klr ? klr : g->get_creature_if( [klr]( const Creature & c ) {
        return klr == &c;
    } );
    dialogue d( get_talker_for( get_avatar() ), klr == nullptr ? nullptr : get_talker_for( klr ) );
    for( const effect_on_condition &eoc : effect_on_conditions::get_all() ) {
        if( eoc.type == eoc_type::AVATAR_DEATH ) {
            eoc.activate( d );
        }
    }
}

void effect_on_condition::finalize()
{
}

void effect_on_conditions::finalize_all()
{
    effect_on_condition_factory.finalize();
    for( const effect_on_condition &eoc : effect_on_condition_factory.get_all() ) {
        const_cast<effect_on_condition &>( eoc ).finalize();
    }
}

void effect_on_condition::check() const
{
}

const std::vector<effect_on_condition> &effect_on_conditions::get_all()
{
    return effect_on_condition_factory.get_all();
}

#if defined(TILES)
namespace fp3d_abilities
{
bool verified_form( const trait_id &id )
{
    const std::string prefix = "EOC_" + id.str() + "_";
    for( const char *suffix : { "activated", "activated_2", "activated_3", "deactivated", "deactivate_future" } ) {
        const effect_on_condition_id step( prefix + suffix );
        if( !verified_form_scripts.count( step ) || !step.is_valid() ) {
            return false;
        }
    }
    return true;
}

bool peer_self_scripts( const std::vector<effect_on_condition_id> &effects )
{
    return std::all_of( effects.begin(), effects.end(), []( const effect_on_condition_id &id ) {
        return id.is_valid() && verified_health_scripts.count( id );
    } );
}
}
#endif

bool realtime::peer_failure_scripts( const std::vector<effect_on_condition_id> &effects )
{
    return effects.size() <= 32 && std::all_of( effects.begin(), effects.end(),
    []( const effect_on_condition_id &id ) {
        return id.is_valid() && verified_spell_failures.count( id );
    } );
}

bool realtime::peer_spell_script( const spell &sp )
{
    if( sp.get_src().str() != "magiclysm" || sp.id()->effect_name != "effect_on_condition" ) {
        return false;
    }
    const effect_on_condition_id script( sp.effect_data() );
    const auto it = verified_spell_scripts.find( script );
    if( it == verified_spell_scripts.end() || it->second != sp.id().str() || !script.is_valid() ) {
        return false;
    }
    const auto &chains = personal_script_chains();
    const auto chain = chains.find( script.str() );
    if( chain != chains.end() ) {
        for( const auto &callback : chain->second.callbacks ) {
            const effect_on_condition_id child( callback.first );
            const auto found = verified_spell_scripts.find( child );
            if( !child.is_valid() || found == verified_spell_scripts.end() ||
                found->second != it->second + ":callback" ) {
                return false;
            }
        }
        return it->second == "soul_afterburner" ? soul_afterburner_children() :
               checked_script_spells( it->second );
    }
    if( script.str().find( "EOC_SPELL_GRANT_MANA_" ) == 0 ) {
        const effect_on_condition_id part( script.str() + "_PART2" );
        const auto branch = verified_spell_scripts.find( part );
        return part.is_valid() && branch != verified_spell_scripts.end() &&
               branch->second == it->second + "_PART2";
    }
    return true;
}

bool realtime::peer_proficiency_effect( const effect_on_condition_id &id )
{
    return id.is_valid() && verified_proficiency_gains.count( id );
}

void realtime::prepare_peer_spellbook( Character &who )
{
    if( verified_spell_bonuses.empty() ) {
        return;
    }
    who.magic->clear_opens_spellbook_data();
    dialogue d( get_talker_for( who ), nullptr );
    for( const auto &id : verified_spell_bonuses ) {
        id->activate( d );
    }
    who.magic->evaluate_opens_spellbook_data();
}

void effect_on_conditions::reset()
{
    verified_proficiency_gains.clear();
    verified_spell_bonuses.clear();
    verified_spell_scripts.clear();
    verified_spell_failures.clear();
#if defined(TILES)
    verified_health_scripts.clear();
    verified_form_scripts.clear();
#endif
    effect_on_condition_factory.reset();
}

void effect_on_conditions::load( const JsonObject &jo, const std::string &src )
{
    effect_on_condition_factory.load( jo, src );
}

void eoc_events::clear()
{
    has_cached = false;
    event_EOCs.clear();
}

void eoc_events::notify( const cata::event &e )
{
    notify( e, nullptr, nullptr );
}

void eoc_events::notify( const cata::event &e, std::unique_ptr<talker> alpha,
                         std::unique_ptr<talker> beta )
{
    if( !has_cached ) {

        // initialize all events to an empty vector
        for( event_type et = static_cast<event_type>( 0 ); et < event_type::num_event_types;
             et = static_cast<event_type>( static_cast<size_t>( et ) + 1 ) ) {

            event_EOCs[et] = std::vector<effect_on_condition>();
        }

        //create a cache for the specific types of EOC's so they aren't constantly all itterated through
        for( const effect_on_condition &eoc : effect_on_conditions::get_all() ) {
            if( eoc.type == eoc_type::EVENT ) {
                event_EOCs[eoc.required_event].emplace_back( eoc );
            }
        }

        has_cached = true;
    }

    for( const effect_on_condition &eoc : event_EOCs[e.type()] ) {
        if( !alpha ) {
            // try to assign a character for the EOC
            // TODO: refactor event_spec to take consistent inputs
            npc *alpha_talker = nullptr;
            const std::vector<std::string> potential_alphas = { "avatar_id", "character", "attacker", "killer", "npc" };
            for( const std::string &potential_key : potential_alphas ) {
                cata_variant cv = e.get_variant_or_void( potential_key );
                if( cv != cata_variant() ) {
                    character_id potential_id = cv.get<cata_variant_type::character_id>();
                    if( potential_id.is_valid() ) {
                        alpha_talker = g->find_npc( potential_id );
                        // if we find a successful entry exit early
                        break;
                    }
                }
            }
            if( alpha_talker ) {
                alpha = get_talker_for( alpha_talker );
            } else {
                alpha = get_talker_for( get_avatar() );
            }
        }
        dialogue d;
        global_variables::impl_t context;
        for( const auto &val : e.data() ) {
            context[val.first] = diag_value{ val.second };
        }

        // if we have an NPC to trigger this event for, do so,
        // otherwise fallback to having it effect the player
        d = dialogue( alpha->clone(), beta ? beta->clone() : nullptr, {}, context );

        eoc.activate( d );
    }
}
