#include "fp3d_peer_dialogue.h"
#if defined(TILES) && defined(ENABLE_FP3D)
#include <algorithm>
#include <chrono>
#include <limits>
#include <sstream>
#include <utility>
#include <vector>

#include "avatar.h"
#include "basecamp.h"
#include "faction.h"
#include "game_constants.h"
#include "overmap.h"
#include "rng.h"
#include "dialogue.h"
#include "dialogue_win.h"
#include "fp3d_peer_inventory.h"
#include "fp3d_npc_dialogue.h"
#include "fp3d_dialogue_pages.h"
#include "fp3d_peer_trade.h"
#include "fp3d_peer_view.h"
#include "fp3d_ui_language.h"
#include "game.h"
#include "faction_camp.h"
#include "map.h"
#include "input.h"
#include "json.h"
#include "json_loader.h"
#include "mapgen.h"
#include "magic.h"
#include "martialarts.h"
#include "realtime_spell_study.h"
#include "mission.h"
#include "mission_player.h"
#include "npc.h"
#include "npc_orders.h"
#include "faction_reports.h"
#include "overmapbuffer.h"
#include "npc_customer.h"
#include "realtime_grooming.h"
#include "npctalk.h"
#include "npctalk_rules.h"
#include "bionics.h"
#include "bodypart.h"
#include "effect.h"
#include "scoped_rng.h"
#include "npctrade_utils.h"
#include "output.h"
#include "realtime_collision.h"
#include "proficiency.h"
#include "skill.h"
#include "talker_npc.h"

namespace fp3d_multiplayer
{
int follower_contact( const avatar &viewer, const npc &person, const map &here, std::string *description )
{
    const auto *owner = person.maybe_get_value( "mp_follow_player" );
    if( !owner && person.is_guarding() ) {
        owner = person.maybe_get_value( "mp_guard_player" );
    }
    if( !viewer.getID().is_valid() || !owner || owner->dbl() != viewer.getID().get_value() ||
        person.is_hallucination() || person.is_dead_state() || !person.is_player_ally() ||
        viewer.is_dead_state() || !viewer.get_faction() ) {
        return 0;
    }
    const bool nearby = here.inbounds( person.pos_abs() ) &&
                        rl_dist( viewer.pos_abs_omt(), person.pos_abs_omt() ) <= 3 &&
                        rl_dist( viewer.pos_abs(), person.pos_abs() ) <= SEEX * 2 &&
                        guest_sees_tile( viewer, person.pos_abs() ) && viewer.sees( here, person );
    int mode;
    if( description ) {
        std::vector<std::pair<nc_color, std::string>> lines;
        mode = faction_reports::follower( person, viewer, nearby, lines );
        for( const auto &line : lines ) {
            if( !description->empty() ) {
                *description += "\n";
            }
            *description += remove_color_tags( line.second );
        }
    } else {
        std::string label;
        nc_color color;
        mode = faction_reports::contact( person, viewer, nearby, label, color );
    }
    return viewer.in_sleep_state() || person.has_companion_mission() ||
           !realtime::npc_available_for_dialogue( person ) ? 0 : mode;
}

namespace
{
using clock_type = std::chrono::steady_clock;

bool available( const avatar &you, const npc &person, const map &area )
{
    return !you.is_dead_state() && !you.in_sleep_state() && !person.is_hallucination() &&
           guest_sees_tile( you, person.pos_abs() ) &&
           fp3d_journal::realtime_dialogue_target( you, area, person.getID().get_value() ) == &person;
}

// Never accept an arbitrary mission ID from the network. Only an offer from
// this speaker or the acting player's assignment may become the current topic.
bool belongs( const npc &speaker, const character_id &who, const mission *entry )
{
    const auto &bin = speaker.chatbin;
    if( std::find( bin.missions.begin(), bin.missions.end(), entry ) != bin.missions.end() ) {
        return !entry->is_assigned() && entry->get_npc_id() == speaker.getID();
    }
    return std::find( bin.missions_assigned.begin(), bin.missions_assigned.end(), entry ) !=
           bin.missions_assigned.end() && entry->get_assigned_player_id() == who &&
           entry->get_npc_id() == speaker.getID();
}

// Credit and its receipt are persisted together on the giving NPC. A player
// may disconnect while the reward trade is open and return to it later.
std::string receipt( const mission &m )
{
    return "mp_reward_" + std::to_string( m.get_id() );
}

static bool artisan_reply( const talk_effect_t &effect, dialogue &d )
{
    using step = talk_effect_t::artisan_step;
    const auto *customer = d.actor( false )->get_character();
    const auto *smith = d.actor( true )->get_npc();
    if( !customer || !smith || customer->activity || smith->activity || d.topic_stack.empty() ||
        smith->has_effect( efftype_id( "currently_busy" ) ) ||
        effect.get_consequence( d ) != dialogue_consequence::none ) {
        return false;
    }
    const auto &topic = d.topic_stack.back().id;
    const auto &next = effect.next_topic.id;
    const bool ordering = customer->get_value( "dialogue_artisans_blacksmith_crafting" ).str() == "yes";
    if( effect.artisan_service() == step::deliver ) {
        return ordering && topic == "TALK_BLACKSMITH_ARMOR_READY" && next == "TALK_BLACKSMITH_SERVICES" &&
               customer->get_value( "dialogue_artisans_u_current_project" ).str() == "armor" &&
               peer_topic_supported( next );
    }
    if( ordering || customer->get_value( "dialogue_artisans_gunsmith_mentioned_quest" ).str() != "yes" ||
        !peer_topic_supported( next ) ) {
        return false;
    }
    if( effect.artisan_service() == step::size ) {
        return topic == "TALK_BLACKSMITH_FABRICATE" && next == "TALK_BLACKSMITH_FABRICATE_TYPE";
    }
    if( effect.artisan_service() == step::grade ) {
        return topic == "TALK_BLACKSMITH_FABRICATE_TYPE" && next == "TALK_BLACKSMITH_FABRICATE_MEASUREMENTS";
    }
    if( effect.artisan_service() != step::measure || topic != "TALK_BLACKSMITH_FABRICATE_MEASUREMENTS" ||
        next != "TALK_DONE" || !d.actor( true )->get_faction() ) {
        return false;
    }
    // The dialogue holds the price, never the client. Revalidate after the
    // selection has been displayed, before invoking the native sale.
    const double thickness = customer->get_value( "number_artisans_blacksmith_thickness" ).dbl();
    const double cost = customer->get_value( "number_artisans_blacksmith_armor_cost" ).dbl();
    const double weeks = customer->get_value( "number_artisans_blacksmith_wait" ).dbl();
    return ( ( thickness == 1.2 && cost == 350 ) || ( thickness == 2 && cost == 400 ) ||
             ( thickness == 4 && cost == 500 ) || ( thickness == 6 && cost == 600 ) ) &&
           ( weeks == 3 || weeks == 4 || ( weeks == 5 &&
             customer->get_value( "dialogue_artisans_blacksmith_has_exodii_items" ).str() == "yes" ) ) &&
           d.actor( false )->has_amount( itype_id( "FMCNote" ), static_cast<int>( cost ) );
}

constexpr char warehouse_report[] = "TALK_EXODII_MERCHANT_mission_2_complete";
constexpr char warehouse_payment[] = "TALK_EXODII_MERCHANT_mission_2_complete_pay";

std::string warehouse_receipt( const npc &doctor )
{
    return npc_orders::warehouse_receipt( doctor.getID().get_value() );
}

bool warehouse_reply( talk_effect_t::exodii_step service, const std::string &topic,
                      const std::string &next, avatar &patient, const npc &doctor )
{
    using step = talk_effect_t::exodii_step;
    const auto state = patient.get_value( warehouse_receipt( doctor ) ).str();
    const mission_type_id type( "EXODII_MISSION_WAREHOUSE" );
    const auto completed = patient.get_completed_missions();
    const bool found = std::any_of( completed.begin(), completed.end(), [&]( const mission *m ) {
        return m && m->mission_id() == type && m->get_assigned_player_id() == patient.getID();
    } );
    if( service == step::warehouse ) {
        return state.empty() && !found && !patient.has_mission_id( type ) && next == "TALK_DONE" &&
               ( topic == "TALK_EXODII_MERCHANT_mission_2_intro1" ||
                 topic == "TALK_EXODII_MERCHANT_mission_2_explain" ||
                 topic == "TALK_EXODII_MERCHANT_mission_2_find" ||
                 topic == "TALK_EXODII_MERCHANT_mission_2_reward" );
    }
    if( !found ) {
        return false;
    }
    if( service == step::report ) {
        return state.empty() && topic == "TALK_EXODII_MERCHANT_TalkJob" && next == warehouse_report &&
               patient.get_value( "mission_completed_u_found_warehouse" ).str() == "yes";
    }
    if( service == step::directions || service == step::locator ) {
        // The native response condition checks this player's locator flag again on click.
        return state == "reported" && topic == warehouse_report && next == warehouse_payment;
    }
    if( state != "pay" || topic != warehouse_payment || next != "TALK_DONE" ) {
        return false;
    }
    if( service == step::credit || service == step::goodwill ) {
        return true;
    }
    if( patient.has_effect( efftype_id( "narcosis" ) ) ) {
        return false;
    }
    const auto eligible = [&]( const char *name ) {
        const bionic_id id( name );
        return id.is_valid() && !patient.has_bionic( id );
    };
    return ( service == step::purifier && eligible( "bio_purifier" ) ) ||
           ( service == step::analysis && eligible( "bio_blood_anal" ) ) ||
           ( service == step::scrubber && eligible( "bio_radscrubber" ) );
}

bool exodii_reply( const talk_effect_t &effect, dialogue &d )
{
    using step = talk_effect_t::exodii_step;
    avatar &patient = scoped_mission_player::get();
    const npc *doctor = d.actor( true )->get_npc();
    const auto &next = effect.next_topic.id;
    if( d.topic_stack.empty() || !doctor || &patient != d.actor( false )->get_character() ||
        !d.actor( true )->get_faction() || effect.get_consequence( d ) != dialogue_consequence::none ||
        !peer_topic_supported( next ) ) {
        return false;
    }
    const auto &topic = d.topic_stack.back().id;
    if( effect.exodii_service() == step::lore ) {
        return topic.find( "TALK_EXODII_MERCHANT" ) == 0 && next.find( "TALK_EXODII_MERCHANT_" ) == 0;
    }
    if( patient.activity || patient.in_sleep_state() || doctor->activity ||
        doctor->has_effect( efftype_id( "currently_busy" ) ) ) {
        return false;
    }
    if( effect.exodii_service() >= step::warehouse ) {
        return warehouse_reply( effect.exodii_service(), topic, next, patient, *doctor );
    }
    if( patient.has_trait( trait_id( "CBM_Interface" ) ) ) {
        return false;
    }
    const bool paid = patient.get_value( "mission_completed_anusfetick" ).str() == "yes";
    const mission_type_id job( "RUBIK_ANUS_FETICK" );
    switch( effect.exodii_service() ) {
        case step::request:
            return topic == "TALK_EXODII_MERCHANT_ExodizeMe1" &&
                   ( next == "TALK_DONE" || next == "TALK_EXODII_MERCHANT_Talk" ) &&
                   !paid && !patient.has_mission_id( job );
        case step::deliver: {
            if( topic != "TALK_EXODII_MERCHANT_TalkJob" || next != "TALK_EXODII_MERCHANT_ExodizeMe2" ||
                paid || !patient.has_charges( itype_id( "anesthetic" ), 1000 ) ) {
                return false;
            }
            for( const mission *m : patient.get_active_missions() ) {
                if( m->mission_id() == job ) {
                    return m->in_progress() && m->get_assigned_player_id() == patient.getID();
                }
            }
            return false;
        }
        case step::install:
            return paid && topic == "TALK_EXODII_MERCHANT_ExodizeMe2" &&
                   next == "TALK_EXODII_MERCHANT_Exodized" &&
                   !patient.has_effect( efftype_id( "narcosis" ) );
        default:
            return false;
    }
}

// The UI sends a response index. The subject and fee are derived from
// the native response and must still match when the student confirms.
std::optional<int> tuition( const talk_function::teach_domain &subject, const npc &teacher,
                            const avatar &student )
{
    if( teacher.activity || student.activity || student.in_sleep_state() || student.is_blind() ||
        teacher.has_effect( efftype_id( "currently_busy" ) ) || teacher.has_companion_mission() ||
        teacher.is_hallucination() || student.is_mounted() ||
        !realtime::within_interaction_reach( student, teacher, get_map() ) ) {
        return std::nullopt;
    }
    if( subject.skill.is_valid() && !subject.skill.is_null() &&
        teacher.get_knowledge_level( subject.skill ) > student.get_knowledge_level( subject.skill ) ) {
        const auto skills = teacher.skills_offered_to( &student );
        if( std::find( skills.begin(), skills.end(), subject.skill ) != skills.end() ) {
            return calc_skill_training_cost_char( teacher, student, subject.skill );
        }
    } else if( subject.prof != proficiency_id() && subject.prof.is_valid() &&
               student.has_prof_prereqs( subject.prof ) && !skill_id( subject.prof.str() ).is_valid() &&
               calc_proficiency_training_time( teacher, student, subject.prof ) > 0_turns ) {
        const auto profs = teacher.proficiencies_offered_to( &student );
        if( std::find( profs.begin(), profs.end(), subject.prof ) != profs.end() ) {
            return calc_proficiency_training_cost( teacher, student, subject.prof );
        }
    } else if( subject.style != matype_id() && subject.style.is_valid() &&
               !skill_id( subject.style.str() ).is_valid() && !proficiency_id( subject.style.str() ).is_valid() ) {
        const auto styles = teacher.styles_offered_to( &student );
        if( std::find( styles.begin(), styles.end(), subject.style ) != styles.end() ) {
            return calc_ma_style_training_cost( teacher, student, subject.style );
        }
    } else if( subject.spell != spell_id() && subject.spell.is_valid() &&
               !skill_id( subject.spell.str() ).is_valid() && !proficiency_id( subject.spell.str() ).is_valid() &&
               !matype_id( subject.spell.str() ).is_valid() ) {
        const auto spells = teacher.spells_offered_to( &student );
        if( std::find( spells.begin(), spells.end(), subject.spell ) != spells.end() ) {
            return calc_spell_training_cost( teacher, student, subject.spell );
        }
    }
    return std::nullopt;
}

talk_function::teach_domain lesson_subject( const talk_response &choice )
{
    return { choice.skill, choice.style, choice.dialogue_spell, choice.proficiency };
}

std::string lesson_class( const talk_function::teach_domain &subject, const avatar &student )
{
    if( subject.spell == spell_id() || !subject.spell.is_valid() ||
        student.magic->knows_spell( subject.spell ) ) {
        return {};
    }
    const auto &required = subject.spell->spell_class;
    return required.str() == "NONE" || student.has_trait( required ) ? std::string() : required.str();
}

bool training_reward( const npc &teacher, const avatar &student, const mission *job )
{
    return job && job->get_assigned_player_id() == student.getID() &&
           belongs( teacher, student.getID(), job ) && !job->in_progress() && !job->has_failed() &&
           job->has_generic_rewards() && !teacher.maybe_get_value( receipt( *job ) );
}

using barber_kind = talk_effect_t::barber_kind;

bool ranch_service( barber_kind kind )
{
    return kind == barber_kind::ranch_hair || kind == barber_kind::ranch_beard;
}

bool beard_service( barber_kind kind )
{
    return kind == barber_kind::beard || kind == barber_kind::ranch_beard;
}

// Restrict native effects to actions that can run without opening a host modal.
bool supported( const talk_effect_t &effect, dialogue &d )
{
    const std::string &next = effect.next_topic.id;
    if( effect.grants_equipment() || effect.acknowledges_equipment() ) {
        if( d.by_radio || d.topic_stack.empty() || !d.has_alpha || !d.has_beta ||
            d.actor( false )->get_character() != &scoped_mission_player::get() ||
            !d.actor( true )->get_npc() || !peer_topic_supported( next ) ||
            effect.get_consequence( d ) != dialogue_consequence::none ) {
            return false;
        }
        const auto &from = d.topic_stack.back().id;
        if( effect.grants_equipment() ) {
            return from == "TALK_SHARE_EQUIPMENT" && next == "TALK_GIVE_EQUIPMENT" &&
                   !d.actor( true )->get_npc()->has_effect( efftype_id( "asked_for_item" ) );
        }
        return from == "TALK_GIVE_EQUIPMENT" &&
               ( next == "TALK_NONE" || next == "TALK_SHARE_EQUIPMENT" || next == "TALK_DONE" );
    }
    const auto haircut = effect.barber_service();
    if( haircut != barber_kind::none ) {
        const auto *customer = d.actor( false )->get_character();
        const auto *person = d.actor( true )->get_npc();
        if( !customer || !person || !person->get_faction() || d.topic_stack.empty() ||
            customer->activity || person->activity || person->has_effect( efftype_id( "currently_busy" ) ) ||
            ( haircut != barber_kind::reward_hair &&
              !d.actor( false )->has_amount( itype_id( "FMCNote" ), beard_service( haircut ) ? 3 : 6 ) ) ||
            effect.get_consequence( d ) != dialogue_consequence::none ) {
            return false;
        }
        const auto &from = d.topic_stack.back().id;
        return ranch_service( haircut ) ? from == "TALK_RANCH_BARBER" && next == "TALK_RANCH_BARBER_CUT" :
               from == "TALK_REFUGEE_Vanessa_Haircut" &&
               next == ( beard_service( haircut ) ? "TALK_CUT_YOUR_BEARD" : "TALK_CUT_YOUR_HAIR" );
    }
    if( effect.exodii_service() != talk_effect_t::exodii_step::none ) {
        return exodii_reply( effect, d );
    }
    using music = talk_effect_t::music_step;
    if( effect.music_service() != music::none ) {
        const auto *customer = d.actor( false )->get_character();
        const auto *performer = d.actor( true )->get_npc();
        if( !customer || !performer || customer->activity || performer->activity || d.topic_stack.empty() ||
            performer->has_effect( efftype_id( "currently_busy" ) ) ||
            effect.get_consequence( d ) != dialogue_consequence::none ) {
            return false;
        }
        const auto &topic = d.topic_stack.back().id;
        if( effect.music_service() == music::meet ) {
            return topic == "TALK_GODCO_Sonia" && next == "TALK_GODCO_Sonia_Feeling" &&
                   peer_topic_supported( next );
        }
        return effect.music_service() == music::play && topic == "TALK_GODCO_Sonia_Play_For_U" &&
               next == "TALK_DONE" && performer->get_value( "mission_completed_sonia_guitar_fixed" ).str() == "yes" &&
               d.actor( true )->has_amount( itype_id( "acoustic_guitar" ), 1 ) &&
               d.actor( false )->has_amount( itype_id( "icon" ), 1 );
    }
    if( effect.artisan_service() != talk_effect_t::artisan_step::none ) {
        return artisan_reply( effect, d );
    }
    const bool enlist = effect.is_recruitment() || effect.is_single_action( &talk_function::follow ) ||
                        effect.is_single_action( &talk_function::follow_only );
    const npc &speaker = *d.actor( true )->get_npc();
    if( !d.topic_stack.empty() ) {
        const auto &from = d.topic_stack.back().id;
        const bool lesson = next == "TALK_TRAIN" ||
                            ( from == "TALK_TRAIN" && next == "TALK_TRAIN_START" ) ||
                            ( from == "TALK_TRAIN_START" && next == "TALK_TRAIN_FORCE" );
        const bool confirm = ( from == "TALK_TRAIN_START" || from == "TALK_TRAIN_FORCE" ) &&
                             next == "TALK_DONE" && effect.is_single_action( &talk_function::start_training );
        if( ( lesson && effect.effects.empty() ) || confirm ) {
            return effect.get_consequence( d ) == dialogue_consequence::none && peer_topic_supported( next ) &&
                   !speaker.activity && !speaker.has_effect( efftype_id( "currently_busy" ) );
        }
    }
    if( !d.topic_stack.empty() && next == "TALK_DONE" &&
        effect.get_consequence( d ) == dialogue_consequence::none ) {
        const auto &topic = d.topic_stack.back().id;
        const auto *customer = d.actor( false )->get_character();
        // Orders are addressed only to this player's follower, not a
        // stranger, someone else's follower, or a camp/mission worker.
        if( customer && speaker.is_ally( *customer ) && !speaker.assigned_camp &&
            !speaker.has_companion_mission() && !speaker.has_effect( efftype_id( "currently_busy" ) ) ) {
            static const std::pair<talkfunction_ptr, const char *> jobs[] = {
                { &talk_function::sort_loot, "ACT_MOVE_LOOT" },
                { &talk_function::do_construction, "ACT_MULTIPLE_CONSTRUCTION" },
                { &talk_function::do_mining, "ACT_MULTIPLE_MINE" },
                { &talk_function::do_mopping, "ACT_MULTIPLE_MOP" },
                { &talk_function::do_read_repeatedly, "ACT_MULTIPLE_READ" },
                { &talk_function::do_chop_plank, "ACT_MULTIPLE_CHOP_PLANKS" },
                { &talk_function::do_vehicle_deconstruct, "ACT_VEHICLE_DECONSTRUCTION" },
                { &talk_function::do_vehicle_repair, "ACT_VEHICLE_REPAIR" },
                { &talk_function::do_chop_trees, "ACT_MULTIPLE_CHOP_TREES" },
                { &talk_function::do_fishing, "ACT_MULTIPLE_FISH" },
                { &talk_function::do_farming, "ACT_MULTIPLE_FARM" },
                { &talk_function::do_butcher, "ACT_MULTIPLE_BUTCHER" },
                { &talk_function::do_disassembly, "ACT_MULTIPLE_DIS" }
            };
            if( topic == "TALK_ACTIVITIES" && effect.is_single_action( &talk_function::revert_activity ) ) {
                // Native assignment enters NPCATT_ACTIVITY, so leader() no longer
                // consults the saved binding. Only stop this guest's local orders.
                const auto *leader = speaker.maybe_get_value( "mp_follow_player" );
                return leader && customer->getID().is_valid() && leader->dbl() == customer->getID().get_value() &&
                       speaker.has_activity() && speaker.activity &&
                       std::any_of( std::begin( jobs ), std::end( jobs ), [&]( const auto &job ) {
                    return speaker.activity.id().str() == job.second ||
                           ( !speaker.backlog.empty() && speaker.backlog.front().id().str() == job.second );
                } );
            }
            if( speaker.is_following() && npc_orders::leader( speaker ) == customer ) {
                if( topic == "TALK_CAMP" && effect.is_single_action( &talk_function::start_camp ) ) {
                    return !speaker.activity && !customer->activity && customer->pos_abs_omt() == speaker.pos_abs_omt();
                }
                if( topic == "TALK_ACTIVITIES" ) {
                    return !speaker.activity && std::any_of( std::begin( jobs ), std::end( jobs ),
                    [&]( const auto &job ) { return effect.is_single_action( job.first ); } );
                }
            }
        }
    }
    if( enlist && ( speaker.is_following() || speaker.is_player_ally() || speaker.is_enemy() ||
                    speaker.has_effect( efftype_id( "asked_to_follow" ) ) ) ) {
        return false;
    }
    if( const auto *fee = effect.aid_payment() ) {
        const auto *customer = d.actor( false )->get_character();
        if( !customer || customer->activity || speaker.activity ||
            speaker.has_effect( efftype_id( "currently_busy" ) ) ||
            !d.actor( false )->has_amount( fee->currency, fee->count ) ) {
            return false;
        }
    }
    if( effect.is_social_chat() ) {
        const auto *customer = d.actor( false )->get_character();
        return next == "TALK_DONE" && customer && !customer->activity && !speaker.activity &&
               speaker.is_player_ally() && !speaker.has_effect( efftype_id( "asked_to_socialize" ) ) &&
               !customer->has_trait( trait_id( "PSYCHOPATH" ) ) &&
               effect.get_consequence( d ) == dialogue_consequence::none;
    }
    return ( effect.effects.empty() || enlist || effect.aid_payment() ||
             effect.is_single_action( &talk_function::deny_follow ) ||
             effect.is_single_action( &talk_function::start_trade ) ||
             effect.is_single_action( &talk_function::mission_reward ) ||
             effect.is_single_action( &talk_function::assign_mission ) ||
             effect.is_single_action( &talk_function::mission_success ) ||
             effect.is_single_action( &talk_function::mission_failure ) ||
             effect.is_single_action( &talk_function::clear_mission ) ) &&
           effect.get_consequence( d ) == dialogue_consequence::none &&
           next != "TALK_MIND_CONTROL" && next != "TALK_SHOUT" &&
           next.compare( 0, 10, "TALK_TRAIN" ) != 0 &&
           peer_topic_supported( d.actor( true )->get_npc()->get_specified_talk_topic( next ) );
}

bool enabled( dialogue &d, size_t i, bool remote_contact = false )
{
    const talk_response &reply = d.responses[i];
    const bool guard = reply.success.is_single_action( &talk_function::assign_guard );
    const bool recall = reply.success.is_single_action( &talk_function::stop_guard );
    const bool rules = reply.success.is_single_action( &follower_rules_ui::open );
    if( guard || recall || rules || reply.success.is_single_action( &talk_function::reveal_stats ) ) {
        auto &person = *d.actor( true )->get_npc();
        const auto *player = d.actor( false )->get_character();
        const auto &next = person.get_specified_talk_topic( reply.success.next_topic.id );
        if( !player || !player->getID().is_valid() || d.topic_stack.empty() ||
            reply.ignore_conditionals || reply.trial.type != TALK_TRIAL_NONE || reply.mission_selected ||
            ( d.response_condition_exists[i] && !d.response_condition_eval[i] ) ||
            reply.success.get_consequence( d ) != dialogue_consequence::none ||
            !peer_topic_supported( next ) || !person.is_player_ally() || person.assigned_camp ||
            person.has_companion_mission() || person.companion_mission_role_id == "FACTION_CAMP" ||
            person.activity ||
            person.has_effect( efftype_id( "currently_busy" ) ) ) {
            return false;
        }
        const auto &from = d.topic_stack.back().id;
        if( guard ) {
            return person.is_following() && npc_orders::leader( person ) == player &&
                   ( d.by_radio ? from == person.chatbin.talk_radio && next == "TALK_DONE" :
                     next == person.chatbin.talk_friend_guard );
        }
        if( recall && ( d.by_radio || from != person.chatbin.talk_friend_guard ||
                        next != person.chatbin.talk_friend ) ) {
            return false;
        }
        if( rules && next != "TALK_DONE" ) {
            return false;
        }
        if( !recall && person.is_following() ) {
            return npc_orders::leader( person ) == player;
        }
        const auto *owner = person.maybe_get_value( "mp_guard_player" );
        return person.mission == NPC_MISSION_GUARD_ALLY && owner &&
               owner->dbl() == player->getID().get_value();
    }
    if( reply.success.is_single_action( &talk_function::goto_location ) ) {
        const auto &person = *d.actor( true )->get_npc();
        const auto *player = d.actor( false )->get_character();
        const auto &next = reply.success.next_topic.id;
        return player && !d.topic_stack.empty() && reply.trial.type == TALK_TRIAL_NONE &&
               !reply.ignore_conditionals && !reply.mission_selected &&
               ( !d.response_condition_exists[i] || d.response_condition_eval[i] ) &&
               reply.success.get_consequence( d ) == dialogue_consequence::none &&
               next == ( d.by_radio ? "TALK_GOTO_LOCATION_RADIO" : "TALK_GOTO_LOCATION" ) &&
               peer_topic_supported( next ) && person.is_following() && !person.assigned_camp &&
               !person.activity && !person.has_companion_mission() &&
               !person.has_effect( efftype_id( "currently_busy" ) ) &&
               npc_orders::leader( person ) == player;
    }
    if( remote_contact ) {
        // Radio and distant speech must not enable trades, treatment or physical handovers.
        const auto &effect = reply.success;
        const auto &next = effect.next_topic.id;
        npc &person = *d.actor( true )->get_npc();
        if( reply.ignore_conditionals || reply.trial.type != TALK_TRIAL_NONE || reply.mission_selected ||
            ( d.response_condition_exists[i] && !d.response_condition_eval[i] ) ||
            effect.get_consequence( d ) != dialogue_consequence::none ) {
            return false;
        }
        return effect.effects.empty() && next != "TALK_MIND_CONTROL" && next != "TALK_SHOUT" &&
               next.compare( 0, 10, "TALK_TRAIN" ) != 0 && next != "TALK_ALLY_DEBUG" &&
               peer_topic_supported( person.get_specified_talk_topic( next ) );
    }
    return !reply.ignore_conditionals &&
           ( !reply.mission_selected || belongs( *d.actor( true )->get_npc(), d.actor( false )->getID(),
                   reply.mission_selected ) ) &&
           ( !d.response_condition_exists[i] || d.response_condition_eval[i] ) &&
           supported( reply.success, d ) &&
           ( reply.trial.type == TALK_TRIAL_NONE || supported( reply.failure, d ) );
}
}

// A dialogue page reads the speaker directly. Never call the native player
// display, which takes over the local input loop and allows customization.
struct follower_details {
    std::string overview;
    std::vector<std::pair<std::string, std::string>> entries;

    explicit follower_details( const npc &person ) {
        const scoped_rng_restore restore;
        const auto stat = [&]( const char *label, int value, int base ) {
            overview += string_format( "%s %d/%d   ", label, value, base );
        };
        stat( _( "Strength" ), person.get_str(), person.get_str_base() );
        stat( _( "Dexterity" ), person.get_dex(), person.get_dex_base() );
        stat( _( "Intelligence" ), person.get_int(), person.get_int_base() );
        stat( _( "Perception" ), person.get_per(), person.get_per_base() );
        overview += string_format( "\n%s %d   %s %d\n", _( "Speed" ), person.get_speed(),
                                   _( "Pain" ), person.get_perceived_pain() );
        for( const auto &part : person.get_all_body_parts() ) {
            overview += string_format( "%s  %d/%d   %s %d\n", body_part_name( part ),
                                       person.get_part_hp_cur( part ), person.get_part_hp_max( part ),
                                       _( "Encumbrance" ), person.encumb( part ) );
        }
        const auto levels = person.get_all_skills();
        for( const Skill &skill : Skill::skills ) {
            if( skill.is_contextual_skill() ) {
                continue;
            }
            const auto &level = levels.get_skill_level_object( skill.ident() );
            const auto name = string_format( "%s · %s  %d/%d  (%d%%)", _( "Skills" ), skill.name(),
                                             level.level(), level.knowledgeLevel(), level.exercise() );
            entries.emplace_back( name, skill.description() );
        }
        std::sort( entries.begin(), entries.end() );
        for( const auto &id : person.get_mutations( false ) ) {
            entries.emplace_back( string_format( "%s · %s", _( "Traits" ), person.mutation_name( id ) ),
                                  person.mutation_desc( id ) );
        }
        for( const auto &ref : person.get_effects() ) {
            const auto &status = ref.get();
            if( !status.disp_name().empty() ) {
                entries.emplace_back( string_format( "%s · %s", _( "Effects" ), status.disp_name() ),
                                      status.disp_desc() );
            }
        }
        for( const auto &id : person.get_bionics() ) {
            entries.emplace_back( string_format( "%s · %s", _( "Bionics" ), id->name.translated() ),
                                  id->description.translated() );
        }
        for( const auto &prof : person.display_proficiencies() ) {
            entries.emplace_back( string_format( "%s · %s  %.2f%%", _( "Proficiencies" ), prof.id->name(),
                                                  prof.known ? 100.0 : prof.practice * 100.0 ), prof.id->description() );
        }
    }
};

struct peer_conversation {
#if defined(_WIN32)
    std::optional<fp3d_npc_dialogue::exchange> ai;
    clock_type::time_point ai_deadline;
    bool ai_allowed() const {
        return !d.by_radio && !deal && !companion && !camp_reply && fp3d_npc_dialogue::guest_enabled();
    }
#endif
    shared_ptr_fast<npc> speaker;
    npc_orders::conversation claim;
    dialogue d;
    int contact = 0;
    int health;
    int speaker_health;
    clock_type::time_point expires;
    std::uint64_t step = 0;
    std::vector<size_t> options;
    std::vector<int> patients;
    std::vector<int> patient_ids( const avatar &you, std::string *names = nullptr ) const {
        std::vector<int> ids;
        for( const npc *patient : talk_function::aid_companions( you, *speaker ) ) {
            ids.push_back( patient->getID().get_value() );
            if( names ) {
                *names += "  " + patient->get_name();
            }
        }
        return ids;
    }
    std::vector<std::string> lines;
    response_page page_rows;
    std::string history;
    int selected = -1;
    std::optional<peer_trade> deal;
    std::optional<talk_effect_t> after_trade;
    std::optional<talk_function::teach_domain> lesson;
    int quoted_price = 0;
    std::string quoted_class;
    int lesson_reward = -1;
    struct travel_choice {
        enum class source { camp, current, destination };
        source kind;
        tripoint_abs_omt position;
        std::string label;
        bool operator==( const travel_choice &other ) const {
            return kind == other.kind && position == other.position && label == other.label;
        }
    };
    struct travel_order {
        size_t reply;
        tripoint_abs_omt from;
        std::vector<travel_choice> choices;
        std::optional<travel_choice> selected;
        std::vector<tripoint_abs_omt> route;
    };
    std::optional<travel_order> travel;
    struct companion_page {
        size_t reply = 0;
        std::vector<std::string> original;
        std::optional<follower_details> details;
        std::vector<follower_rule_choice> switches;
        std::string version;
        std::string description;
        bool confirm_reset = false;
    };
    std::optional<companion_page> companion;

    std::string rules_version() const {
        std::ostringstream buffer;
        JsonOut json( buffer );
        speaker->rules.serialize( json );
        return ( speaker->get_bionics().empty() ? "basic" : "cbm" ) + buffer.str();
    }

    void show_rules( avatar &you ) {
        auto &panel = *companion;
        panel.version = rules_version();
        panel.switches = follower_rules_ui::choices( *speaker );
        panel.description = _( "Rules for your follower" );
        lines = { _( "Back" ), _( "Default ALL" ) };
        const scoped_rng_restore restore;
        for( const auto &choice : panel.switches ) {
            std::string line = choice.label;
            parse_tags( line, you, *speaker, d );
            lines.push_back( remove_color_tags( line ) );
        }
    }

    bool advance_companion() {
        ++step;
        expires = clock_type::now() + std::chrono::seconds( 15 );
        return true;
    }

    bool open_companion( avatar &you, size_t reply, bool rules ) {
        auto &panel = companion.emplace();
        panel.reply = reply;
        panel.original = std::move( lines );
        page_rows = {};
        if( rules ) {
            show_rules( you );
        } else {
            auto &details = panel.details.emplace( *speaker );
            panel.description = details.overview;
            lines = { _( "Back" ) };
            for( const auto &entry : details.entries ) {
                lines.push_back( remove_color_tags( entry.first ) );
            }
        }
        return advance_companion();
    }

    bool select_companion( avatar &you, int row ) {
        auto &panel = *companion;
        if( row < 0 || static_cast<size_t>( row ) >= lines.size() ||
            !enabled( d, panel.reply, contact != 0 ) ) {
            return false;
        }
        const auto &choice = d.responses[panel.reply];
        if( choice.condition && !choice.condition( d ) ) {
            return false;
        }
        if( row == 0 && !panel.confirm_reset ) {
            lines = std::move( panel.original );
            companion.reset();
            page_rows = {};
        } else if( panel.details ) {
            panel.description = lines[row] + "\n" + remove_color_tags( panel.details->entries[row - 1].second );
        } else {
            if( rules_version() != panel.version ) {
                return false;
            }
            if( panel.confirm_reset ) {
                if( row == 1 ) {
                    speaker->rules = npc_follower_rules();
                }
                panel.confirm_reset = false;
                show_rules( you );
            } else if( row == 1 ) {
                panel.confirm_reset = true;
                panel.description = fp3d_ui::text( "Reset all rules and the pickup whitelist for this follower?",
                                                   "重置这名随从的所有规则和拾取白名单？" );
                lines = { _( "Cancel" ), _( "Default ALL" ) };
            } else {
                panel.switches[row - 2].apply( speaker->rules );
                show_rules( you );
            }
            page_rows = {};
        }
        return advance_companion();
    }


    std::vector<travel_choice> destinations( const avatar &you ) const {
        std::vector<travel_choice> result;
        const auto from = speaker->pos_abs_omt();
        const auto add = [&]( travel_choice::source kind, const tripoint_abs_omt &pos,
                              const std::string &label ) {
            if( pos != from && !pos.is_invalid() && pos != tripoint_abs_omt::zero ) {
                result.push_back( { kind, pos, label + "  " + pos.to_string() } );
            }
        };
        for( const auto &pos : you.camps ) {
            if( overmap_buffer.seen( pos ) == om_vision_level::unseen ) {
                continue;
            }
            const auto camp = overmap_buffer.find_camp( pos.xy() );
            if( camp && ( *camp )->camp_omt_pos() == pos && you.get_faction() &&
                ( *camp )->get_owner() == you.get_faction()->id ) {
                add( travel_choice::source::camp, pos, ( *camp )->camp_name() );
            }
        }
        add( travel_choice::source::current, you.pos_abs_omt(), _( "My current location" ) );
        if( !you.omt_path.empty() ) {
            add( travel_choice::source::destination, you.omt_path.front(), _( "My destination" ) );
        }
        return result;
    }

    bool travel_page( const std::string &message ) {
        history += message + "\n";
        if( history.size() > 32768 ) {
            return false;
        }
        page_rows = {};
        ++step;
        expires = clock_type::now() + std::chrono::seconds( 15 );
        return true;
    }

    bool select_travel( avatar &you, int row ) {
        auto &order = *travel;
        if( row <= 0 || order.from != speaker->pos_abs_omt() ||
            !enabled( d, order.reply, contact != 0 ) ) {
            return false;
        }
        const auto &reply = d.responses[order.reply];
        if( reply.condition && !reply.condition( d ) ) {
            return false;
        }
        const auto fresh = destinations( you );
        if( !order.selected ) {
            if( static_cast<size_t>( row ) > order.choices.size() ) {
                return false;
            }
            order.selected = order.choices[row - 1];
        } else if( row != 1 || order.route.empty() ) {
            return false;
        }
        if( std::find( fresh.begin(), fresh.end(), *order.selected ) == fresh.end() ) {
            return false;
        }
        const auto &goal = order.selected->position;
        auto path = overmap_buffer.get_travel_path( order.from, goal,
                    overmap_path_params::for_npc() ).points;
        if( path.empty() ) {
            lines = { _( "Cancel" ) };
            return travel_page( string_format( _( "That is not a valid destination for %s." ),
                                               speaker->disp_name() ) );
        }
        if( order.route.empty() ) {
            order.route = std::move( path );
            const int tiles = static_cast<int>( order.route.size() );
            const auto eta = time_between_npc_OM_moves * tiles * rng_float( 0.8, 1.2 );
            lines = { _( "Cancel" ), fp3d_ui::text( "Confirm route", "确认路线" ) };
            return travel_page( order.selected->label + "\n" + string_format(
                                    _( "Estimated time to arrival: %1$s  \nTiles to travel: %2$s  \nIs this path and destination acceptable?" ),
                                    to_string_approx( eta ), tiles ) );
        }
        if( order.route != path ) {
            return false;
        }
        speaker->goal = goal;
        speaker->omt_path = std::move( path );
        talk_function::begin_travel( *speaker );
        const auto next = reply.success.next_topic;
        travel.reset();
        d.add_topic( next );
        return show( you );
    }

    std::optional<size_t> camp_reply;
    std::optional<tripoint_abs_omt> camp_site;
    std::vector<std::pair<recipe_id, std::string>> camp_types;
    std::optional<size_t> barber_reply;
    std::vector<realtime::grooming_option> styles;
    size_t style_offset = 0;
    static constexpr size_t styles_per_page = 48;

    peer_conversation( shared_ptr_fast<npc> person, avatar &you ) :
        speaker( std::move( person ) ), claim( speaker.get(), you ),
        d( get_talker_for( you ), get_talker_for( *speaker ) ),
        health( you.get_hp() ), speaker_health( speaker->get_hp() ) {}

    bool valid( const avatar &you, const map &here ) const {
        return clock_type::now() < expires && d.actor( false )->get_character() == &you &&
               ( contact ? g->get_follower_list().count( speaker->getID() ) &&
                 g->find_npc( speaker->getID() ) == speaker.get() &&
                 follower_contact( you, *speaker, here ) == contact :
                 available( you, *speaker, here ) ) && you.get_hp() >= health &&
               speaker->get_hp() >= speaker_health;
    }

    // Only while resolving this synchronous request. Other players and world
    // ticks always observe the NPC's original host relationship and mission.
    struct context {
        peer_conversation &talk;
        avatar &you;
        scoped_mission_player actor;
        scoped_npc_customer customer;
        npc_opinion host;
        mission *host_selection;
        context( peer_conversation &t, avatar &player ) : talk( t ), you( player ),
            actor( player ), customer( player ), host( t.speaker->op_of_u ), host_selection( t.speaker->chatbin.mission_selected ) {
            t.speaker->op_of_u = npc_orders::opinion_for( *t.speaker, player );
            mission *m = t.selected < 0 ? nullptr : mission::find( t.selected, true );
            t.speaker->chatbin.mission_selected = m && belongs( *t.speaker, player.getID(), m ) ? m : nullptr;
        }
        ~context() {
            auto &person = *talk.speaker;
            if( host_selection && !belongs( person, get_avatar().getID(), host_selection ) ) {
                host_selection = nullptr;
            }
            const mission *selected = std::exchange( person.chatbin.mission_selected, host_selection );
            talk.selected = selected ? selected->get_id() : -1;
            const auto own = std::exchange( person.op_of_u, host );
            npc_orders::remember_opinion( person, you, own );
        }
    };

    bool start( avatar &you ) {
        talker_npc other( speaker.get() );
        if( !claim.accepted() || !other.will_talk_to_u( you, false ) ) {
            return false;
        }
        context use( *this, you );
        if( contact ) {
            d.by_radio = contact == 2;
            d.add_topic( d.by_radio ? speaker->chatbin.talk_radio :
                         speaker->is_guarding() ? speaker->chatbin.talk_friend_guard : speaker->chatbin.talk_friend );
            return show( you );
        }
        other.check_missions();
        talk_effect_t::update_missions( d );
        for( const std::string &topic : other.get_topics_for( you, false ) ) {
            d.add_topic( topic );
        }
        const auto state = you.get_value( warehouse_receipt( *speaker ) ).str();
        if( !you.activity && ( state == "reported" || state == "pay" ) ) {
            d.add_topic( state == "reported" ? warehouse_report : warehouse_payment );
        }
        return show( you );
    }

    void trim_history() {
        if( history.size() > 32768 ) {
            const auto line = history.find( '\n', history.size() - 24576 );
            history.erase( 0, line == std::string::npos ? history.size() : line + 1 );
        }
    }

    bool show( avatar &you ) {
        if( d.topic_stack.empty() || d.topic_stack.size() > 64 ) {
            return false;
        }
        talk_topic &topic = d.topic_stack.back();
        // Vanessa's native introduction rewrites the NPC's first topic for everyone.
        // Resolve the greeting from this guest's meeting flag and skip that script.
        const char *met = "general_meeting_u_met_Vanessa_Toby";
        if( topic.id == "TALK_REFUGEE_Vanessa_1" || topic.id == "TALK_REFUGEE_Vanessa_1a" ) {
            topic.id = you.get_value( met ).str() == "yes" ? "TALK_REFUGEE_Vanessa_1a" :
                       "TALK_REFUGEE_Vanessa_1";
        }
        const bool introduction = topic.id == "TALK_REFUGEE_Vanessa_1";
        if( ( !introduction && !peer_topic_supported( topic.id ) ) || topic.id == "TALK_MIND_CONTROL" ) {
            return false;
        }
        talk_effect_t::update_missions( d );
        d.actor( true )->update_missions( d.missions_assigned );
        if( topic.id == "TALK_MISSION_INQUIRE" &&
            std::find( d.missions_assigned.begin(), d.missions_assigned.end(),
                       speaker->chatbin.mission_selected ) == d.missions_assigned.end() ) {
            if( d.missions_assigned.size() != 1 ) {
                topic = talk_topic( "TALK_MISSION_LIST_ASSIGNED" );
            } else {
                d.actor( true )->select_mission( d.missions_assigned.front() );
            }
        }
        const mission *m = speaker->chatbin.mission_selected;
        if( topic.id == "TALK_MISSION_INQUIRE" && m && !m->in_progress() && !m->has_failed() &&
            m->get_assigned_player_id() == you.getID() ) {
            // Returning after disconnect must not execute mission_success twice.
            topic = talk_topic( speaker->maybe_get_value( receipt( *m ) ) ?
                                "TALK_MISSION_REWARD" : "TALK_MISSION_SUCCESS" );
        }
        std::string text = d.dynamic_line( topic );
        d.gen_responses( topic );
        // Every speaker effect has passed peer_topic_supported. A shop update
        // belongs to the actual operation, never to revisiting a topic by name.
        if( topic.id.find( "TALK_EXODII_MERCHANT" ) == 0 && !d.actor( true )->get_faction() ) {
            return false;
        }
        if( introduction ) {
            you.set_value( met, "yes" );
        } else if( topic.id == "TALK_EXODII_MERCHANT_Exodized" ) {
            if( you.activity.id() != activity_id( "ACT_CBM_SURGERY" ) ||
                !you.has_trait( trait_id( "CBM_Interface" ) ) ) {
                return false;
            }
            if( has_update_mapgen_for( update_mapgen_id( "tier1_CBM_shop_update" ) ) ) {
                d.apply_speaker_effects( topic );
            }
        } else {
            d.apply_speaker_effects( topic );
        }
        const bool confirming = topic.id == "TALK_TRAIN_START" || topic.id == "TALK_TRAIN_FORCE";
        if( confirming ) {
            if( !lesson ) {
                return false;
            }
            if( !quoted_class.empty() ) {
                text += "\n" + remove_color_tags( realtime::spell_class_prompt( lesson->spell.obj(), you ) );
            }
            if( lesson_reward >= 0 ) {
                text += fp3d_ui::text( "\nThis lesson will settle the mission reward.",
                                       "\n确认开课将结清本次任务奖励。" );
            } else if( quoted_price > 0 ) {
                text += string_format( fp3d_ui::text( "\nTuition %s. Your credit with this teacher is %s.",
                                       "\n学费 %s。你在这位老师处的余额为 %s。" ),
                                       format_money( quoted_price ), format_money( speaker->op_of_u.owed ) );
                if( speaker->op_of_u.owed < quoted_price ) {
                    text += fp3d_ui::text( "\nTrade with the teacher to earn more credit.",
                                           "\n余额不足，请先与这位老师交易。" );
                }
            }
        }
        parse_tags( text, you, *speaker, d, topic.item_type );
        if( !text.empty() ) {
            const char prefix = text[0];
            if( prefix == '&' || prefix == '*' ) {
                text.erase( 0, 1 );
            }
            history += ( prefix == '&' ? "" : speaker->disp_name() + "\n" ) + text + "\n";
        }
        trim_history();
        options.clear();
        patients.clear();
        lines.clear();
        page_rows = {};
        for( size_t i = 0; i < d.responses.size(); ++i ) {
            if( enabled( d, i, contact != 0 ) ) {
                const auto &reply = d.responses[i];
                if( reply.success.next_topic.id == "TALK_TRAIN_START" ) {
                    if( !tuition( lesson_subject( reply ), *speaker, you ) ) {
                        continue;
                    }
                }
                if( confirming && lesson_reward < 0 && quoted_price > 0 &&
                    speaker->op_of_u.owed < quoted_price &&
                    reply.success.is_single_action( &talk_function::start_training ) ) {
                    continue;
                }
                auto line = d.responses[i].create_option_line( d, input_event(), false );
                if( reply.success.group_aid() ) {
                    patients = patient_ids( you, &line.text );
                    if( patients.empty() ) {
                        continue;
                    }
                }
                options.push_back( i );
                lines.push_back( std::move( line.text ) );
            }
        }
        ++step;
        expires = clock_type::now() + std::chrono::seconds( 15 );
        return true;
    }

    bool show_styles() {
        if( styles.empty() || style_offset >= styles.size() ) {
            return false;
        }
        const bool free_cut = d.responses[*barber_reply].success.barber_service() == barber_kind::reward_hair;
        page_rows = {};
        lines = { free_cut ? fp3d_ui::text( "Cancel and keep your free haircut", "取消，保留免费理发" ) :
                  fp3d_ui::text( "Cancel without paying", "取消，不付款" ) };
        if( style_offset > 0 ) {
            lines.emplace_back( fp3d_ui::text( "Previous page", "上一页" ) );
        }
        const size_t end = std::min( styles.size(), style_offset + styles_per_page );
        for( size_t i = style_offset; i < end; ++i ) {
            lines.push_back( styles[i].label );
        }
        if( end < styles.size() ) {
            lines.emplace_back( fp3d_ui::text( "Next page", "下一页" ) );
        }
        ++step;
        expires = clock_type::now() + std::chrono::seconds( 15 );
        return true;
    }

    bool select_style( avatar &you, int n ) {
        if( n <= 0 || static_cast<size_t>( n ) >= lines.size() || !enabled( d, *barber_reply ) ) {
            return false;
        }
        auto &response = d.responses[*barber_reply];
        if( response.condition && !response.condition( d ) ) {
            return false;
        }
        if( style_offset && n == 1 ) {
            style_offset -= styles_per_page;
            return show_styles();
        }
        if( style_offset + styles_per_page < styles.size() && static_cast<size_t>( n ) == lines.size() - 1 ) {
            style_offset += styles_per_page;
            return show_styles();
        }
        const size_t index = style_offset + n - ( style_offset ? 2 : 1 );
        const auto service = response.success.barber_service();
        const bool beard = beard_service( service );
        const bool ranch = ranch_service( service );
        const auto current = realtime::barber_options( you, beard, ranch );
        if( service == barber_kind::none || index >= current.size() || index >= styles.size() ||
            current[index].key != styles[index].key || current[index].label != styles[index].label ) {
            return false;
        }
        response.success.apply( d );
        if( you.activity.id() == activity_id( "ACT_WAIT_NPC" ) &&
            you.activity.index == speaker->getID().get_value() ) {
            realtime::apply_barber_style( you, beard, ranch, styles[index].key );
        }
        return false;
    }

    bool reply( avatar &you, const JsonObject &request ) {
        context use( *this, you );
        talk_effect_t::update_missions( d );
        if( selected >= 0 && !speaker->chatbin.mission_selected ) {
            return false;
        }
        const std::string action = request.get_string( "action" );
        if( contact && action != "CONFIRM" ) {
            return false;
        }
        talk_topic next( "TALK_NONE" );
        int selected_row = response_page::invalid;
        if( action == "CONFIRM" && !deal && !barber_reply ) {
            selected_row = page_rows.select( lines.size(), request.get_int( "option", -1 ) );
            if( selected_row == response_page::moved ) {
                ++step;
                expires = clock_type::now() + std::chrono::seconds( 15 );
                return true;
            }
        }
        if( companion ) {
            return action == "CONFIRM" && select_companion( you, selected_row );
        }
        if( travel ) {
            return action == "CONFIRM" && select_travel( you, selected_row );
        }
        if( camp_reply ) {
            const int index = selected_row;
            if( action != "CONFIRM" || index < 1 || static_cast<size_t>( index ) > camp_types.size() ||
                !enabled( d, *camp_reply ) || !camp_site || *camp_site != speaker->pos_abs_omt() ) {
                return false;
            }
            auto &choice = d.responses[*camp_reply];
            if( choice.condition && !choice.condition( d ) ) {
                return false;
            }
            const auto error = talk_function::found_named_camp( *speaker, you, camp_types[index - 1].first,
                               request.get_string( "camp_name", "" ) );
            if( error.empty() ) {
                return false;
            }
            history += error + "\n";
            if( history.size() > 32768 ) {
                return false;
            }
            ++step;
            expires = clock_type::now() + std::chrono::seconds( 15 );
            return true;
        }
        if( barber_reply ) {
            return action == "CONFIRM" && select_style( you, request.get_int( "option" ) );
        }
        if( deal ) {
            if( action != "trade" || !after_trade ) {
                return false;
            }
            const int command = request.get_int( "command" );
            if( command < static_cast<int>( fp3d_trade::action::quantity ) ||
                command > static_cast<int>( fp3d_trade::action::cancel ) ) {
                return false;
            }
            const auto outcome = deal->handle( you, *speaker, {
                static_cast<fp3d_trade::action>( command ), request.get_int( "option" ), request.get_int( "count" )
            } );
            if( outcome == peer_trade::outcome::editing ) {
                ++step;
                expires = clock_type::now() + std::chrono::seconds( 15 );
                return true;
            }
            deal.reset();
            next = after_trade->apply( d );
            after_trade.reset();
            talk_effect_t::update_missions( d );
        } else if( action == "CONFIRM" ) {
            const int n = selected_row;
            if( n < 0 || static_cast<size_t>( n ) >= options.size() || !enabled( d, options[n], contact != 0 ) ) {
                return false;
            }
            auto &choice = d.responses[options[n]];
            if( ( choice.condition && !choice.condition( d ) ) ||
                ( choice.success.group_aid() && ( patients.empty() || patients != patient_ids( you ) ) ) ) {
                return false;
            }
            history += std::string( _( "You" ) ) + "\n" + lines[n] + "\n";
            const bool rules = choice.success.is_single_action( &follower_rules_ui::open );
            if( rules || choice.success.is_single_action( &talk_function::reveal_stats ) ) {
                return open_companion( you, options[n], rules );
            }
            if( choice.success.is_single_action( &talk_function::goto_location ) ) {
                travel = travel_order{ options[n], speaker->pos_abs_omt(), destinations( you ), {}, {} };
                lines = { _( "Cancel" ) };
                for( const auto &entry : travel->choices ) {
                    lines.push_back( entry.label );
                }
                return travel_page( travel->choices.empty() ?
                                    fp3d_ui::text( "No other destinations.", "暂无其他可选目的地。" ) :
                                    _( "Select a destination" ) );
            }
            if( choice.success.is_single_action( &talk_function::start_camp ) ) {
                if( choice.trial.type != TALK_TRIAL_NONE ) {
                    return false;
                }
                camp_types = talk_function::camp_types_here( *speaker );
                if( camp_types.empty() ) {
                    return false;
                }
                camp_reply = options[n];
                camp_site = speaker->pos_abs_omt();
                history += fp3d_ui::text( "Name your camp and select its type.", "输入营地名称，然后选择营地类型。" );
                history += "\n";
                page_rows = {};
                lines = { fp3d_ui::text( "Cancel", "取消" ) };
                for( const auto &type : camp_types ) {
                    lines.push_back( type.second );
                }
                ++step;
                expires = clock_type::now() + std::chrono::seconds( 15 );
                return true;
            }
            const auto haircut = choice.success.barber_service();
            if( haircut != barber_kind::none ) {
                if( choice.trial.type != TALK_TRIAL_NONE ) {
                    return false;
                }
                barber_reply = options[n];
                styles = realtime::barber_options( you, beard_service( haircut ), ranch_service( haircut ) );
                history += haircut == barber_kind::reward_hair ?
                           fp3d_ui::text( "Choose a style to use your free haircut.", "选好发型后会用掉这次免费理发。" ) :
                           fp3d_ui::text( "Choose a style to confirm payment.", "选择造型即确认付款。" );
                history += "\n";
                return show_styles();
            }
            if( choice.mission_selected ) {
                d.actor( true )->select_mission( choice.mission_selected );
            }
            const bool success = choice.trial.roll( d );
            const auto &effect = success ? choice.success : choice.failure;
            const mission *m = speaker->chatbin.mission_selected;
            if( effect.next_topic.id == "TALK_TRAIN" ) {
                lesson.reset();
                lesson_reward = -1;
                if( d.topic_stack.back().id == "TALK_MISSION_SUCCESS" ) {
                    if( !training_reward( *speaker, you, m ) ) {
                        return false;
                    }
                    lesson_reward = m->get_id();
                }
            } else if( effect.next_topic.id == "TALK_TRAIN_START" ) {
                const auto subject = lesson_subject( choice );
                const auto price = tuition( subject, *speaker, you );
                if( !price || *price < 0 ) {
                    return false;
                }
                lesson = subject;
                quoted_price = *price;
                quoted_class = lesson_class( subject, you );
            } else if( effect.is_single_action( &talk_function::start_training ) ) {
                if( !lesson || tuition( *lesson, *speaker, you ) != quoted_price ||
                    lesson_class( *lesson, you ) != quoted_class ||
                    ( lesson_reward >= 0 ? !training_reward( *speaker, you, m ) || m->get_id() != lesson_reward :
                      quoted_price > 0 && speaker->op_of_u.owed < quoted_price ) ) {
                    return false;
                }
                std::vector<Character *> students{ &you };
                talk_function::start_training_gen( *speaker, students, *lesson, false,
                                                   quoted_price, quoted_class );
                if( you.activity.realtime_lesson() && speaker->activity.realtime_lesson() ) {
                    if( lesson_reward >= 0 ) {
                        talk_function::clear_mission( *speaker );
                    } else {
                        speaker->op_of_u.owed -= quoted_price;
                    }
                }
                return false;
            }
            if( effect.is_single_action( &talk_function::assign_mission ) ) {
                if( !m || m->is_assigned() || !belongs( *speaker, you.getID(), m ) ) {
                    return false;
                }
            } else if( effect.is_single_action( &talk_function::mission_success ) ||
                       effect.is_single_action( &talk_function::mission_failure ) ||
                       effect.is_single_action( &talk_function::clear_mission ) ) {
                if( !m || m->get_assigned_player_id() != you.getID() || !belongs( *speaker, you.getID(), m ) ) {
                    return false;
                }
                if( effect.is_single_action( &talk_function::mission_success ) &&
                    ( !m->in_progress() || ( choice.trial.type == TALK_TRIAL_NONE &&
                                             !m->is_complete( speaker->getID() ) ) ) ) {
                    return false;
                }
            }
            const bool reward = effect.is_single_action( &talk_function::mission_reward );
            using service = talk_effect_t::exodii_step;
            const auto job = effect.exodii_service();
            const bool credit_reward = job == service::credit;
            if( reward || credit_reward || effect.is_single_action( &talk_function::start_trade ) ) {
                const int previous = speaker->op_of_u.owed;
                if( reward ) {
                    if( !m || m->get_assigned_player_id() != you.getID() || !belongs( *speaker, you.getID(), m ) ||
                        m->in_progress() || m->has_failed() || !m->has_generic_rewards() ||
                        speaker->maybe_get_value( receipt( *m ) ) ) {
                        return false;
                    }
                    const auto credit = static_cast<int64_t>( previous ) + m->get_value();
                    if( credit < -std::numeric_limits<int>::max() || credit > std::numeric_limits<int>::max() ) {
                        return false;
                    }
                    speaker->op_of_u.owed = static_cast<int>( credit );
                } else if( credit_reward ) {
                    // The only accepted shop credit chain has a fixed -150000 price.
                    if( previous > std::numeric_limits<int>::max() - 150000 ) {
                        return false;
                    }
                    speaker->op_of_u.owed = previous + 150000;
                }
                speaker->shop_restock();
                speaker->drop_invalid_inventory();
                if( speaker->is_shopkeeper() ) {
                    add_fallback_zone( *speaker );
                }
                if( !deal.emplace().open( you, *speaker ) ) {
                    speaker->op_of_u.owed = previous;
                    return false;
                }
                if( reward ) {
                    speaker->set_value( receipt( *m ), "paid" );
                } else if( credit_reward ) {
                    you.set_value( warehouse_receipt( *speaker ), "paid" );
                }
                // The trade itself is resolved on the server. Keep only the
                // original topic and opinion transition for leaving the pane.
                after_trade = effect;
                after_trade->effects.clear();
                ++step;
                expires = clock_type::now() + std::chrono::seconds( 15 );
                return true;
            }
            const bool clear = effect.is_single_action( &talk_function::clear_mission );
            const auto paid = clear && m ? receipt( *m ) : std::string();
            if( job == service::directions ) {
                // Only start the native timer. Trust and entitlement are awarded
                // together at completion, so leaving early never grants a repeatable bonus.
                auto timer = effect;
                timer.effects.pop_back();
                timer.apply( d );
                if( you.activity.id() == activity_id( "ACT_GENERIC_EOC" ) ) {
                    you.activity.index = speaker->getID().get_value();
                    you.activity.str_values = { speaker->get_name(), "warehouse_directions" };
                }
                return false;
            }
            // Keep private handover feedback in this guest's dialogue snapshot.
            std::string gift_receipt;
            next = effect.apply_with_equipment_receipt( d, gift_receipt );
            if( !gift_receipt.empty() ) {
                history += gift_receipt + "\n";
            }
            if( job == service::report || job == service::locator ) {
                you.set_value( warehouse_receipt( *speaker ), job == service::report ? "reported" : "pay" );
            } else if( job == service::goodwill || job == service::purifier || job == service::analysis ||
                       job == service::scrubber ) {
                you.set_value( warehouse_receipt( *speaker ), "paid" );
            }
            if( ( effect.artisan_service() == talk_effect_t::artisan_step::measure &&
                  you.activity.id() == activity_id( "ACT_MEASURE" ) ) ||
                ( effect.music_service() == talk_effect_t::music_step::play &&
                  you.activity.id() == activity_id( "ACT_GENERIC_EOC" ) ) ) {
                you.activity.index = speaker->getID().get_value();
                you.activity.str_values = { speaker->get_name() };
                if( effect.music_service() == talk_effect_t::music_step::play ) {
                    you.activity.str_values.push_back( "sonia_performance" );
                }
            }
            if( !paid.empty() ) {
                speaker->remove_value( paid );
            }
            talk_effect_t::update_missions( d );
        } else {
            next = special_talk( action );
            if( next.id == "TALK_NONE" ) {
                return false;
            }
        }
        if( next.id == "TALK_DONE" ) {
            return false;
        } else if( next.id == "TALK_NONE" ) {
            pop_peer_topic( d );
        } else {
            d.add_topic( next );
        }
        return show( you );
    }

    std::string page( std::uint64_t revision, const std::string &result = {} ) const {
        std::ostringstream buffer;
        JsonOut out( buffer );
        out.start_object();
        out.member( "revision", revision );
        out.member( "step", step );
#if defined(_WIN32)
        out.member( "ai_enabled", ai_allowed() );
        out.member( "ai_state", ai ? "waiting" : result );
#else
        ( void )result;
#endif
        out.member( "entity", speaker->realtime_entity_id() );
        out.member( "name", speaker->disp_name() );
        out.member( "history", companion ? speaker->disp_name() + "\n" + companion->description : history );
        out.member( "lines", page_rows.display( lines ) );
        if( travel && !travel->route.empty() ) {
            out.member( "travel_route", travel->route );
        }
        if( camp_reply ) {
            out.member( "camp_name", true );
        }
        if( deal ) {
            out.member( "trade" );
            deal->view.write( out );
        }
        out.end_object();
        return "talk:" + buffer.str();
    }
};

std::string inventory_session::end_talk()
{
    conversation.reset();
    // The next request retrieves authoritative inventories after a transfer.
    next_request = {};
    offered_talk.clear();
    records.contacts.clear();
    return "talk:end:" + std::to_string( revision++ );
}

std::string inventory_session::check_talk( avatar &you, const map &here )
{
    if( conversation && !conversation->valid( you, here ) ) {
        return end_talk();
    }
#if defined(_WIN32)
    if( conversation && conversation->ai ) {
        auto &talk = *conversation;
        std::optional<fp3d_npc_dialogue::reply> answer;
        if( talk.ai_allowed() && clock_type::now() < talk.ai_deadline ) {
            if( talk.ai->response.wait_for( std::chrono::seconds( 0 ) ) != std::future_status::ready ) {
                return {};
            }
            const peer_conversation::context scoped( talk, you );
            answer = fp3d_npc_dialogue::poll( *talk.ai, talk.d, *talk.speaker );
            if( !answer ) {
                return {};
            }
        }
        if( answer && answer->hostile ) {
            return end_talk();
        }
        const bool success = answer && !answer->text.empty();
        if( success ) {
            talk.history += std::string( _( "You" ) ) + "\n" + talk.ai->input + "\n" +
                            talk.speaker->disp_name() + "\n" + answer->text + "\n";
            talk.trim_history();
        }
        talk.ai.reset();
        ++talk.step;
        return talk.page( revision, success ? "answered" : "failed" );
    }
#endif
    return {};
}

std::string inventory_session::talk( avatar &you, map &here, const std::string &payload,
                                     std::chrono::milliseconds action_time )
{
    try {
        const auto obj = json_loader::from_string( payload.substr( 5 ) ).get_object();
        obj.allow_omitted_members();
        if( !revision || obj.get_member( "revision" ).get_uint64() != revision ) {
            return {};
        }
        const auto step = obj.get_member( "step" ).get_uint64();
        const auto action = obj.get_string( "action" );
        if( !conversation ) {
            const bool contact = action == "contact";
            if( ( contact ? step != zone_revision : action != "start" || step ) ||
                action_time < order_ready || panel_actor != you.getID().get_value() ) {
                return end_talk();
            }
            const int id = obj.get_int( "person" );
            shared_ptr_fast<npc> keep;
            int mode = 0;
            if( contact ) {
                if( !records.contacts.count( id ) || !g->get_follower_list().count( character_id( id ) ) ) {
                    return end_talk();
                }
                keep = overmap_buffer.find_npc( character_id( id ) );
                if( !keep || npc_orders::speaking( *keep ) ||
                    !( mode = follower_contact( you, *keep, here ) ) ) {
                    return end_talk();
                }
                if( mode == 1 && available( you, *keep, here ) ) {
                    mode = 0;
                }
            } else {
                npc *person = fp3d_journal::realtime_dialogue_target( you, here, id );
                if( !person || !offered_talk.count( id ) || npc_orders::speaking( *person ) ||
                    !available( you, *person, here ) ) {
                    return end_talk();
                }
                keep = g->shared_from( *person );
            }
            if( !keep ) {
                return end_talk();
            }
            conversation = std::make_shared<peer_conversation>( std::move( keep ), you );
            conversation->contact = mode;
            if( !conversation->start( you ) ) {
                return end_talk();
            }
            order_ready = action_time + std::chrono::seconds( 1 );
        } else if( !conversation->valid( you, here ) || action == "QUIT" ) {
            return end_talk();
        } else if( step == conversation->step && action != "contact" ) {
            if( action == "keep" ) {
                conversation->expires = clock_type::now() + std::chrono::seconds( 15 );
                return {};
            }
#if defined(_WIN32)
            if( conversation->ai ) {
                return conversation->page( revision );
            }
            if( action == "AI_FREE_DIALOGUE" ) {
                if( conversation->ai_allowed() ) {
                    const peer_conversation::context scoped( *conversation, you );
                    conversation->ai = fp3d_npc_dialogue::ask( *conversation->speaker,
                                       obj.get_string( "text", "" ), you );
                }
                ++conversation->step;
                conversation->expires = clock_type::now() + std::chrono::seconds( 15 );
                conversation->ai_deadline = clock_type::now() + std::chrono::seconds( 35 );
                return conversation->page( revision, conversation->ai ? "" : "failed" );
            }
#endif
            if( action == "YELL" ) {
                if( action_time < order_ready ) {
                    return conversation->page( revision );
                }
                order_ready = action_time + std::chrono::seconds( 1 );
            }
            const bool idle_before = !you.activity;
            const bool more = conversation->reply( you, obj );
            // A service can start on the penultimate line, before TALK_DONE.
            if( idle_before && you.activity && peer_activity_visible( you.activity.id().str() ) ) {
                return end_talk() + ":work";
            }
            if( !more ) {
                return end_talk();
            }
        }
        return conversation->page( revision );
    } catch( const std::exception & ) {
        return end_talk();
    }
}

std::string trade_request( std::uint64_t revision, std::uint64_t step, int command, int token,
                           int count )
{
    std::ostringstream buffer;
    JsonOut out( buffer );
    out.start_object();
    out.member( "revision", revision );
    out.member( "step", step );
    out.member( "action", "trade" );
    out.member( "command", command );
    out.member( "option", token );
    out.member( "count", count );
    out.end_object();
    return "talk:" + buffer.str();
}

std::string dialogue_request( std::uint64_t revision, std::uint64_t step, const std::string &action,
                              int option, int person, const std::string &input )
{
    std::ostringstream buffer;
    JsonOut out( buffer );
    out.start_object();
    out.member( "revision", revision );
    out.member( "step", step );
    out.member( "action", action );
    out.member( "option", option );
    out.member( "person", person );
    if( action == "AI_FREE_DIALOGUE" ) {
        out.member( "text", input );
    } else if( !input.empty() ) {
        out.member( "camp_name", input );
    }
    out.end_object();
    return "talk:" + buffer.str();
}
}
#endif
