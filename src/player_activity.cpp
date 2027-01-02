#include "player_activity.h"

#include <algorithm>
#include <memory>

#include "activity_actor_definitions.h"
#include "realtime_corpse_work.h"
#include "realtime_item_work.h"
#include "realtime_reading.h"
#include "fp3d_ui_language.h"
#include "fp3d_workout.h"
#include "activity_handlers.h"
#include "activity_type.h"
#include "avatar.h"
#include "bodypart.h"
#include "calendar.h"
#include "character.h"
#include "construction.h"
#include "creature.h"
#include "creature_tracker.h"
#include "debug.h"
#include "dialogue.h"
#include "effect_on_condition.h"
#include "event.h"
#include "event_bus.h"
#include "field.h"
#include "game.h"
#include "gates.h"
#include "item.h"
#include "itype.h"
#include "magic.h"
#include "map.h"
#include "mapdata.h"
#include "npc.h"
#include "npc_orders.h"
#include "rng.h"
#include "skill.h"
#include "sounds.h"
#include "stomach.h"
#include "string_formatter.h"
#include "talker.h"
#include "translation.h"
#include "translations.h"
#include "uilist.h"
#include "uistate.h"
#include "units.h"
#include "value_ptr.h"
#include "weather.h"

static const activity_id ACT_AIM( "ACT_AIM" );
static const activity_id ACT_ARMOR_LAYERS( "ACT_ARMOR_LAYERS" );
static const activity_id ACT_ATM( "ACT_ATM" );
static const activity_id ACT_BUILD( "ACT_BUILD" );
static const activity_id ACT_CHOP_LOGS( "ACT_CHOP_LOGS" );
static const activity_id ACT_CHOP_PLANKS( "ACT_CHOP_PLANKS" );
static const activity_id ACT_CHOP_TREE( "ACT_CHOP_TREE" );
static const activity_id ACT_CLEAR_RUBBLE( "ACT_CLEAR_RUBBLE" );
static const activity_id ACT_CONSUME_DRINK_MENU( "ACT_CONSUME_DRINK_MENU" );
static const activity_id ACT_CONSUME_FOOD_MENU( "ACT_CONSUME_FOOD_MENU" );
static const activity_id ACT_CONSUME_MEDS_MENU( "ACT_CONSUME_MEDS_MENU" );
static const activity_id ACT_EAT_MENU( "ACT_EAT_MENU" );
static const activity_id ACT_HACKSAW( "ACT_HACKSAW" );
static const activity_id ACT_HEATING( "ACT_HEATING" );
static const activity_id ACT_INVOKE_ITEM( "ACT_INVOKE_ITEM" );
static const activity_id ACT_JACKHAMMER( "ACT_JACKHAMMER" );
static const activity_id ACT_MIGRATION_CANCEL( "ACT_MIGRATION_CANCEL" );
static const activity_id ACT_NULL( "ACT_NULL" );
static const activity_id ACT_PICKAXE( "ACT_PICKAXE" );
static const activity_id ACT_READ( "ACT_READ" );
static const activity_id ACT_SPELLCASTING( "ACT_SPELLCASTING" );
static const activity_id ACT_TRAVELLING( "ACT_TRAVELLING" );
static const activity_id ACT_VEHICLE( "ACT_VEHICLE" );
static const activity_id ACT_WORKOUT_ACTIVE( "ACT_WORKOUT_ACTIVE" );
static const activity_id ACT_WORKOUT_HARD( "ACT_WORKOUT_HARD" );
static const activity_id ACT_WORKOUT_LIGHT( "ACT_WORKOUT_LIGHT" );
static const activity_id ACT_WORKOUT_MODERATE( "ACT_WORKOUT_MODERATE" );

static const efftype_id effect_nausea( "nausea" );

player_activity::player_activity() : type( activity_id::NULL_ID() ) { }

player_activity::player_activity( activity_id t, int turns, int Index, int pos,
                                  const std::string &name_in ) :
    type( t ), moves_total( turns ), moves_left( turns ),
    index( Index ),
    position( pos ), name( name_in ),
    placement( tripoint_abs_ms::min )
{
    if( type != ACT_NULL ) {
        for( const distraction_type dt : type->default_ignored_distractions() ) {
            ignored_distractions.emplace( dt );
        }
    }
}

player_activity::player_activity( const activity_actor &actor ) : type( actor.get_type() ),
    actor( actor.clone() )
{
    if( type != ACT_NULL ) {
        for( const distraction_type dt : type->default_ignored_distractions() ) {
            ignored_distractions.emplace( dt );
        }
    }
}

void player_activity::set_to_null()
{
    type = activity_id::NULL_ID();
    sfx::end_activity_sounds(); // kill activity sounds when activity is nullified
}

void player_activity::synchronize_type_with_actor()
{
    if( actor && type != activity_id::NULL_ID() ) {
        type = actor->get_type();
    }
}

bool player_activity::realtime_stationary() const
{
    return ( type.str() == "ACT_STUDY_SPELL" && get_str_value( 2 ) == "realtime_spell" ) ||
           read_activity_actor::is_realtime( *this ) ||
           realtime::file_work( *this ) ||
           ( ( type.str() == "ACT_BINDER_COPY_RECIPE" || type.str() == "ACT_HAND_CRANK" ||
               type.str() == "ACT_CRACKING" || type.str() == "ACT_EBOOKSAVE" ||
               type.str() == "ACT_WASH" || type == ACT_HEATING || type.str() == "ACT_START_FIRE" ||
               type.str() == "ACT_MEND_ITEM" || type.str() == "ACT_TREE_COMMUNION" ||
               type.str() == "ACT_OUTFIT_SWAP" || type.str() == "ACT_HAIRCUT" ||
               ( type.str() == "ACT_SHAVE" && get_str_value( 0 ) == "realtime_grooming" ) ||
               ( type.str() == "ACT_DISASSEMBLE" && get_str_value( 0 ) == "realtime_single_disassembly" ) ||
               type.str() == "ACT_FISH" || type.str() == "ACT_BIKERACK_RACKING" ||
               type.str() == "ACT_BIKERACK_UNRACKING" || type.str() == "ACT_HOTWIRE_CAR" ) &&
             get_creature_tracker().continuous_projection() );
}

bool player_activity::rooted() const
{
    return type->rooted();
}

std::string player_activity::get_stop_phrase() const
{
    return type->stop_phrase();
}

const translation &player_activity::get_verb() const
{
    return type->verb();
}

int player_activity::get_value( size_t index, int def ) const
{
    return index < values.size() ? values[index] : def;
}

bool player_activity::realtime_lesson() const
{
    return !str_values.empty() && str_values.front() == "realtime_lesson" &&
           ( id().str() == "ACT_TRAIN" || id().str() == "ACT_TRAIN_TEACHER" );
}

bool player_activity::can_resume() const
{
    // A live build resumes from the map. Vehicle work requires fresh target
    // and permission checks after cancellation, never an automatic restart.
    // A cancelled meal abandons its serving and picker continuation. The
    // next selection must validate a fresh location, even for identical food.
    if( ( id() == ACT_BUILD || id() == ACT_VEHICLE || realtime_lesson() ||
          activity_handlers::shared_game( *this ) ||
          ( id().str() == "ACT_CONSUME" && ( get_str_value( 0 ) == "realtime_food" ||
                  get_str_value( 0 ) == "realtime_map_drink" ) ) ||
          ( realtime::is_loot_job( id() ) && get_str_value( 1 ) == "live_loot" ) ) &&
        get_creature_tracker().continuous_projection() ) {
        return false;
    }
    return type->can_resume();
}

bool player_activity::is_multi_type() const
{
    return type->multi_activity();
}

std::string player_activity::get_str_value( size_t index, std::string_view def ) const
{
    return std::string( index < str_values.size() ? str_values[index] : def );
}

std::optional<std::string> player_activity::get_progress_message( const avatar &u ) const
{
    if( type == ACT_NULL || get_verb().empty() ) {
        return std::optional<std::string>();
    }

    if( type.str() == "ACT_REALTIME_PROCESSOR" ) {
        return fp3d_ui::text( "Loading or unloading the equipment", "正在装卸加工设备中的物品" );
    }
    if( type.str() == "ACT_REALTIME_MAPLE" ) {
        if( get_str_value( 0 ) == "tap" ) {
            return fp3d_ui::text( "Tapping the maple", "正在安装枫树采汁嘴" );
        }
        if( get_str_value( 0 ) == "remove" ) {
            return fp3d_ui::text( "Removing the tap", "正在拆除采汁嘴" );
        }
        return fp3d_ui::text( "Handling the sap container", "正在装卸树汁容器" );
    }
    if( type.str() == "ACT_REALTIME_VAT" ) {
        return get_str_value( 0 ) == "load" ?
               fp3d_ui::text( "Loading the vat", "正在投料" ) :
               fp3d_ui::text( "Finishing fermentation", "正在收取发酵产物" );
    }
    if( type == ACT_AIM ||
        type == ACT_ARMOR_LAYERS ||
        ( type == ACT_ATM && get_str_value( 0 ) != "realtime_atm" ) ||
        type == ACT_CONSUME_DRINK_MENU ||
        type == ACT_CONSUME_FOOD_MENU ||
        type == ACT_CONSUME_MEDS_MENU ||
        type == ACT_EAT_MENU ||
        type == ACT_INVOKE_ITEM
      ) {
        return std::nullopt;
    }

    std::string extra_info;
    if( type == ACT_READ ) {
        if( const item *book = targets.empty() ? nullptr : targets.front().get_item() ) {
            if( const auto &reading = book->type->book ) {
                const skill_id &skill = reading->skill;
                if( skill && u.get_knowledge_level( skill ) < reading->level &&
                    u.get_skill_level_object( skill ).can_train() && u.has_identified( book->typeId() ) ) {
                    const SkillLevel &skill_level = u.get_skill_level_object( skill );
                    //~ skill_name current_skill_level -> next_skill_level (% to next level)
                    extra_info = string_format( pgettext( "reading progress", "%s %d -> %d (%d%%)" ),
                                                skill.obj().name(),
                                                skill_level.knowledgeLevel(),
                                                skill_level.knowledgeLevel() + 1,
                                                skill_level.knowledgeExperience() );
                    if( name == realtime::study_to_limit && read_activity_actor::is_realtime( *this ) ) {
                        extra_info += string_format( fp3d_ui::text( " · Goal Lv. %d", " · 读至 %d 级" ),
                                                     reading->level );
                    }
                }
            }
        }
    } else if( moves_total > 0 ) {
        if( type == ACT_ATM ) {
            const int percentage = static_cast<int>( ( moves_total - static_cast<std::int64_t>( moves_left ) ) *
                                   100 / moves_total );
            extra_info = string_format( "%d%%", percentage );
        } else if( type == ACT_HACKSAW ||
            type == ACT_JACKHAMMER ||
            type == ACT_PICKAXE ||
            type == ACT_VEHICLE ||
            type == ACT_CHOP_TREE ||
            type == ACT_CHOP_LOGS ||
            type == ACT_CHOP_PLANKS ||
            type == ACT_HEATING
          ) {
            const int percentage = ( ( moves_total - moves_left ) * 100 ) / moves_total;

            extra_info = string_format( "%d%%", percentage );
        }

        if( type == ACT_BUILD ) {
            map &here = get_map();

            partial_con *pc =
                here.partial_con_at( here.get_bub( u.activity.placement ) );
            if( pc ) {
                int counter = std::min( pc->counter, 10000000 );
                const int percentage = counter / 100000;

                extra_info = string_format( "%d%%", percentage );
            }
        }

        if( type == ACT_SPELLCASTING && spell_id( name ).is_valid() ) {
            const std::string spell_name = spell_id( name )->name.translated();
            extra_info = string_format( "%s …", spell_name );
        }
    }

    // The reading actor uses the local avatar. Preserve the actual reader's
    // progress calculated above when building a guest's realtime HUD.
    if( actor && !read_activity_actor::is_realtime( *this ) ) {
        extra_info = actor->get_progress_message( *this );
    }

    return extra_info.empty() ? string_format( _( "%s…" ),
            get_verb().translated() ) : string_format( _( "%s: %s" ),
                    get_verb().translated(), extra_info );
}

void player_activity::start_or_resume( Character &who, bool resuming )
{
    if( !resuming && realtime_work_id ) {
        // A new assignment can be a copy of a still-active job.
        realtime_work_id = 0;
    }
    // Native selections can outlive the menu that listed the corpse. Refuse
    // a late reservation before the next guest tick sees a competing worker.
    if( actor && who.is_avatar() && get_creature_tracker().continuous_projection() ) {
        if( const auto *job = dynamic_cast<const butchery_activity_actor *>( get_actor() ) ) {
            const auto *target = job->current_corpse();
            if( target && *target && realtime::corpse_in_use( **target, &who ) ) {
                who.add_msg_if_player( m_info, _( "The item is no longer available." ) );
                set_to_null();
                return;
            }
        }
    }
    if( actor && !resuming ) {
        actor->start( *this, who );
    }
    if( !type.is_null() && rooted() ) {
        who.rooted_message();
    }
    // last, as start function may have changed the type
    synchronize_type_with_actor();
    get_event_bus().send<event_type::character_starts_activity>( who.getID(), type, resuming );
}

int player_activity::minute_ticks() const
{
    return work_minutes >= 0 ? work_minutes : static_cast<int>( calendar::once_every( 1_minutes ) );
}

void player_activity::do_turn( Character &you, bool actor_controls_completion, int calendar_turns )
{
    // Specifically call the do turn function for the cancellation activity early
    // This is because the game can get stuck trying to fuel a fire when it's not...
    if( type == ACT_MIGRATION_CANCEL ) {
        actor->do_turn( *this, you );
        activity_handlers::clean_may_activity_occupancy_items_var_if_is_avatar_and_no_activity_now( you );
        return;
    }
    // first to ensure sync with actor
    synchronize_type_with_actor();
    if( you.is_avatar() && actor && get_creature_tracker().continuous_projection() ) {
        if( auto *work = dynamic_cast<butchery_activity_actor *>( &*actor );
            work && !work->prepare_realtime( *this, you ) ) {
            you.cancel_activity();
            return;
        }
    }
    const bool stationary_tick = ( you.is_avatar() || read_activity_actor::is_realtime( *this ) ||
                                 ( type.str() == "ACT_FISH" &&
                                 get_str_value( 0 ) == "realtime_tool" ) ) && realtime_stationary();
    // Should happen before activity or it may fail due to 0 moves
    if( *this && !stationary_tick && calendar_turns == 0 && type->will_refuel_fires() && have_fire ) {
        have_fire = try_fuel_fire( *this, you );
    }
    if( calendar::once_every( 30_minutes ) ) {
        no_food_nearby_for_auto_consume = false;
        no_drink_nearby_for_auto_consume = false;
    }
    // Only do once every two minutes to loosely simulate consume times,
    // the exact amount of time is added correctly below, here we just want to prevent eating something every second
    if( !stationary_tick && !actor_controls_completion && calendar_turns == 0 &&
        calendar::once_every( 2_minutes ) && *this &&
        !you.is_npc() ) {
        if( type->valid_auto_needs() && !you.has_effect( effect_nausea ) ) {
            if( you.stomach.contains() <= you.stomach.capacity( you ) / 4 && you.get_kcal_percent() < 0.95f &&
                !no_food_nearby_for_auto_consume ) {
                int consume_moves = get_auto_consume_moves( you, true );
                moves_left += consume_moves;
                moves_total += consume_moves;
                if( consume_moves == 0 ) {
                    no_food_nearby_for_auto_consume = true;
                }
            }
            if( you.get_thirst() > 130 && !no_drink_nearby_for_auto_consume ) {
                int consume_moves = get_auto_consume_moves( you, false );
                moves_left += consume_moves;
                moves_total += consume_moves;
                if( consume_moves == 0 ) {
                    no_drink_nearby_for_auto_consume = true;
                }
            }
        }
    }
    const int before_work = moves_left;
    const float activity_mult = you.exertion_adjusted_move_multiplier( exertion_level() );
    if( type->based_on() == based_on_type::TIME ) {
        if( calendar_turns > 0 ) {
            moves_left = std::max( 0, moves_left - to_moves<int>( time_duration::from_turns( calendar_turns ) ) );
            you.set_moves( 0 );
        } else if( moves_left >= 100 ) {
            moves_left -= 100 * activity_mult;
            you.set_moves( 0 );
        } else {
            you.mod_moves( -you.get_moves() * moves_left / 100 );
            moves_left = 0;
        }
    } else if( type->based_on() == based_on_type::SPEED ) {
        if( you.get_moves() <= moves_left ) {
            moves_left -= you.get_moves() * activity_mult;
            you.set_moves( 0 );
        } else {
            you.mod_moves( -moves_left );
            moves_left = 0;
        }
    }
    int previous_stamina = you.get_stamina();
    if( you.is_npc() && you.check_outbounds_activity( *this ) ) {
        // npc might be operating at the edge of the reality bubble.
        // or just now reloaded back into it, and their activity target might
        // be still unloaded, can cause infinite loops.
        set_to_null();
        you.drop_invalid_inventory();
        return;
    }
    const bool travel_activity = id() == ACT_TRAVELLING;
    you.set_activity_level( exertion_level() );

    if( !type->do_turn_EOC.is_null() ) {
        // if we have an EOC defined in json do that
        dialogue d( get_talker_for( you ), nullptr );
        if( type->do_turn_EOC->type == eoc_type::ACTIVATION ) {
            type->do_turn_EOC->activate( d );
        } else {
            debugmsg( "Must use an activation eoc for player activities.  Otherwise, create a non-recurring effect_on_condition for this with its condition and effects, then have a recurring one queue it." );
        }
        // We may have canceled this via a message interrupt.
        if( type.is_null() ) {
            activity_handlers::clean_may_activity_occupancy_items_var_if_is_avatar_and_no_activity_now( you );
            return;
        }
    }

    // This might finish the activity (set it to null)
    if( actor ) {
        actor->do_turn( *this, you );
    } else {
        // Count complete minutes of actual work, including the last partial step.
        // Both endpoints come from saved progress, so a reload needs no extra timer.
        if( calendar_turns > 0 && you.is_avatar() && get_creature_tracker().continuous_projection() &&
            type->based_on() == based_on_type::TIME && moves_total >= before_work &&
            before_work >= moves_left && moves_left >= 0 ) {
            const int minute = to_moves<int>( 1_minutes );
            // Forest reports start a full minute after rooting, which can
            // finish partway through a calendar minute or simulation step.
            const int moves_per_turn = to_moves<int>( 1_turns );
            int start = moves_total;
            if( type.str() == "ACT_TREE_COMMUNION" && values.size() == 2 &&
                values[1] >= 0 && values[1] <= moves_total / moves_per_turn ) {
                start -= values[1] * moves_per_turn;
            }
            work_minutes = std::max( 0, start - moves_left ) / minute -
                           std::max( 0, start - before_work ) / minute;
        }
        type->call_do_turn( this, &you );
        work_minutes = -1;
    }

    // Activities should never excessively drain stamina.
    // adjusted stamina because
    // autotravel doesn't reduce stamina after do_turn()
    // it just sets a destination, clears the activity, then moves afterwards
    // so set stamina -1 if that is the case
    // to simulate that the next step will surely use up some stamina anyway
    // this is to ensure that resting will occur when traveling overburdened
    const int adjusted_stamina = travel_activity ? you.get_stamina() - 1 : you.get_stamina();
    activity_id act_id = actor ? actor->get_type() : type;
    bool excluded = act_id == ACT_WORKOUT_HARD ||
                    act_id == ACT_WORKOUT_ACTIVE ||
                    act_id == ACT_WORKOUT_MODERATE ||
                    act_id == ACT_WORKOUT_LIGHT;
    if( !excluded && adjusted_stamina < previous_stamina &&
        you.get_stamina() < you.get_stamina_max() / 3 ) {
        if( one_in( 50 ) ) {
            you.add_msg_if_player( _( "You pause for a moment to catch your breath." ) );
        }

        auto_resume = true;
        if( you.is_avatar() && !ignoreQuery && !get_creature_tracker().continuous_projection() ) {
            uilist tired_query;
            tired_query.text = _( "You struggle to continue.  Keep trying?" );
            tired_query.addentry( 1, true, 'c', _( "Continue after a break." ) );
            tired_query.addentry( 2, true, 'm', _( "Maybe later." ) );
            tired_query.addentry( 3, true, 'f', _( "Finish it." ) );
            tired_query.query();
            switch( tired_query.ret ) {
                case UILIST_CANCEL:
                case 2:
                    auto_resume = false;
                    you.cancel_activity();
                    break;
                case 3:
                    ignoreQuery = true;
                    break;
                default:
                    canceled( you );
                    break;
            }
        }
        if( !ignoreQuery && auto_resume ) {
            you.assign_activity( wait_stamina_activity_actor( you.get_stamina_max() ) );
        }
        activity_handlers::clean_may_activity_occupancy_items_var_if_is_avatar_and_no_activity_now( you );
        return;
    }
    // The realtime simulation handles stationary effects once per action second.
    if( *this && type->rooted() && !stationary_tick ) {
        you.rooted();
        you.pause();
    }

    if( *this && moves_left <= 0 && !actor_controls_completion ) {
        // Note: For some activities "finish" is a misnomer; that's why we explicitly check if the
        // type is ACT_NULL below.
        if( !type->completion_EOC.is_null() ) {
            // if we have an EOC defined in json do that
            dialogue d( get_talker_for( you ), nullptr );
            if( type->completion_EOC->type == eoc_type::ACTIVATION ) {
                type->completion_EOC->activate( d );
            } else {
                debugmsg( "Must use an activation eoc for player activities.  Otherwise, create a non-recurring effect_on_condition for this with its condition and effects, then have a recurring one queue it." );
            }
        }
        if( get_creature_tracker().continuous_projection() && you.is_avatar() && &you != &get_avatar() &&
            id().str() == "ACT_GENERIC_EOC" && get_str_value( 1 ) == "warehouse_directions" &&
            moves_total == to_moves<int>( 10_minutes ) ) {
            npc_orders::finish_warehouse_directions( static_cast<avatar &>( you ), index );
        }
        get_event_bus().send<event_type::character_finished_activity>( you.getID(), type, false );
        if( !get_creature_tracker().continuous_projection() || &you == &get_avatar() ) {
            g->wait_popup_reset();
        }
        if( actor ) {
            actor->finish( *this, you );
        } else {
            if( !type->call_finish( this, &you ) ) {
                // "Finish" is never a misnomer for any activity without a finish function
                set_to_null();
            }
        }
    }
    if( !*this ) {
        // Make sure data of previous activity is cleared
        you.activity = player_activity();
        you.resume_backlog_activity();
        // If whatever activity we were doing forced us to pick something up to
        // handle it, drop any overflow that may have caused
        you.drop_invalid_inventory();
    }
    // According to the existing code, if 'you' is an NPC, the outer layer may try to resume activity from the
    // backlog  (in npc::do_player_activity()), which results is (!you.activity) && (!you.get_destination_activity())
    // is true here not meaning that mult_activity ends, so npc's activity_var cannot be handled here.
    // only avatar's activity_var is erased in player_activity::do_turn.
    activity_handlers::clean_may_activity_occupancy_items_var_if_is_avatar_and_no_activity_now( you );
}

// A guest can be checkpointed and detached before the next simulation step.
// Release only the NPCs on this teacher's roster, even for parallel classes
// on the same subject.
static void release_lesson_npcs( const player_activity &lesson, const Character &who )
{
    const bool teaching = lesson.id().str() == "ACT_TRAIN_TEACHER";
    npc *teacher = teaching ? nullptr : g->find_npc( character_id( lesson.index ) );
    if( !teaching && ( !teacher || !teacher->has_player_activity() ) ) {
        return;
    }
    const player_activity &course = teacher ? teacher->activity : lesson;
    const int player = who.getID().get_value();
    if( !course.realtime_lesson() || course.id().str() != "ACT_TRAIN_TEACHER" ||
        course.index != lesson.index || course.name != lesson.name ||
        ( teaching ? course.index != player :
          std::find( course.values.begin(), course.values.end(), player ) == course.values.end() ) ) {
        return;
    }
    for( const int id : course.values ) {
        npc *student = g->find_npc( character_id( id ) );
        if( student && student->has_player_activity() && student->activity.realtime_lesson() &&
            student->activity.id().str() == "ACT_TRAIN" && student->activity.index == course.index &&
            student->activity.name == course.name ) {
            student->revert_after_activity();
        }
    }
    if( teacher ) {
        teacher->revert_after_activity();
    }
}

void player_activity::canceled( Character &who )
{
    if( who.is_avatar() && activity_handlers::shared_game( *this ) ) {
        activity_handlers::release_game_friends( *this );
    }
    if( id().str() == "ACT_OPERATION" && get_creature_tracker().continuous_projection() ) {
        who.remove_effect( efftype_id( "under_operation" ) );
    }
    if( who.is_avatar() && realtime_lesson() && get_creature_tracker().continuous_projection() ) {
        release_lesson_npcs( *this, who );
        if( id().str() == "ACT_TRAIN_TEACHER" ) {
            who.remove_effect( efftype_id( "asked_to_train" ) );
        }
    }
    if( *this && actor ) {
        actor->canceled( *this, who );
    }
    activity_handlers::clean_may_activity_occupancy_items_var( who );
    get_event_bus().send<event_type::character_finished_activity>( who.getID(), type, true );
    if( !get_creature_tracker().continuous_projection() || &who == &get_avatar() ) {
        g->wait_popup_reset();
    }
}

float player_activity::exertion_level() const
{
    if( actor ) {
        return actor->exertion_level();
    }
    return type->exertion_level();
}

template <typename T>
bool containers_equal( const T &left, const T &right )
{
    if( left.size() != right.size() ) {
        return false;
    }

    return std::equal( left.begin(), left.end(), right.begin() );
}

bool player_activity::can_resume_with( const player_activity &other, const Character &who ) const
{
    // Should be used for relative positions
    // And to forbid resuming now-invalid crafting

    if( !*this || !other || !can_resume() ||
        ( ( other.realtime_lesson() || activity_handlers::shared_game( other ) ) &&
          get_creature_tracker().continuous_projection() ) ) {
        return false;
    }

    // A new workout actor defaults to light until start() reads the menu
    // choice. Compare that choice before the generic activity-id check.
    if( other.id() == ACT_WORKOUT_LIGHT && other.get_str_value( 0 ) == "peer_workout_choice" &&
        who.is_avatar() && get_creature_tracker().continuous_projection() ) {
        return fp3d_workout::can_resume( *this, other, who );
    }

    if( id() != other.id() ) {
        return false;
    }

    if( ( id().str() == "ACT_GAME" || id().str() == "ACT_GENERIC_GAME" || id().str() == "ACT_VIBE" ) &&
        who.is_avatar() && get_creature_tracker().continuous_projection() &&
        ( str_values != other.str_values || moves_total != other.moves_total ||
          targets.size() != 1 || !targets.front() || targets != other.targets ) ) {
        return false;
    }

    if( id().str() == "ACT_MEND_ITEM" && who.is_avatar() &&
        get_creature_tracker().continuous_projection() &&
        ( str_values != other.str_values || moves_total != other.moves_total ||
          targets.size() != 1 || !targets.front() || targets != other.targets ||
          ( !targets.front().held_by( who ) && placement != other.placement ) ) ) {
        return false;
    }

    // A paused plot may have a different crop or belong to a different zone job.
    if( ( id().str() == "ACT_PLANT_SEED" || id().str() == "ACT_HARVEST" ||
          id().str() == "ACT_FERTILIZE_PLOT" ) && who.is_avatar() &&
        get_creature_tracker().continuous_projection() &&
        ( placement != other.placement || str_values != other.str_values || targets != other.targets ) ) {
        return false;
    }

    // if actor XOR other.actor then id() != other.id() so
    // we will correctly return false based on final return statement
    if( actor && other.actor ) {
        // An incoming request uses current bubble coordinates. The paused
        // job may have been started before the bubble shifted.
        if( who.is_avatar() && get_creature_tracker().continuous_projection() ) {
            const auto same_site = [&]( const tripoint_bub_ms &tile ) {
                const map &here = get_map();
                return here.inbounds( tile ) && placement == here.get_abs( tile ) &&
                       here.ter( tile ).id().str() == get_str_value( 1 ) &&
                       here.furn( tile ).id().str() == get_str_value( 2 );
            };
            if( id().str() == "ACT_CRACKING" ) {
                const auto *safe = dynamic_cast<const safecracking_activity_actor *>( other.get_actor() );
                return safe && get_str_value( 0 ) == "realtime_safe" && targets == other.targets &&
                       same_site( safe->target_tile() );
            }
            if( id().str() == "ACT_OPEN_GATE" ) {
                const auto *gate = dynamic_cast<const open_gate_activity_actor *>( other.get_actor() );
                return gate && get_str_value( 0 ) == "realtime_gate" &&
                       same_site( gate->target_tile() ) &&
                       ( str_values.size() < 4 || str_values[3] == gates::gate_state( gate->target_tile() ) );
            }
        }
        return actor->can_resume_with( *other.actor, who );
    }

    if( id() == ACT_CLEAR_RUBBLE ) {
        if( other.coords.empty() || other.coords[0] != coords[0] ) {
            return false;
        }
    } else if( id() == ACT_VEHICLE ) {
        if( values != other.values || str_values != other.str_values ) {
            return false;
        }
    }

    return !auto_resume && index == other.index &&
           position == other.position && name == other.name && targets == other.targets;
}

bool player_activity::is_interruptible() const
{
    return ( type.is_null() || type->interruptable() ) && interruptable;
}

bool player_activity::is_interruptible_with_kb() const
{
    return ( type.is_null() || type->interruptable_with_kb() ) && interruptable_with_kb;
}

bool player_activity::is_distraction_ignored( distraction_type distraction ) const
{
    return !is_interruptible() || ignored_distractions.count( distraction );
}

void player_activity::ignore_distraction( distraction_type type )
{
    ignored_distractions.emplace( type );
}

void player_activity::allow_distractions()
{
    ignored_distractions.clear();
}

void player_activity::inherit_distractions( const player_activity &other )
{
    for( const distraction_type &type : other.ignored_distractions ) {
        ignore_distraction( type );
    }
}

std::map<distraction_type, std::string> player_activity::get_distractions() const
{
    std::map<distraction_type, std::string> res;
    if( moves_left <= 0 ) {
        return res;
    }
    if( uistate.distraction_hostile_close &&
        !is_distraction_ignored( distraction_type::hostile_spotted_near ) ) {
        if( Creature *hostile_critter = g->is_hostile_very_close( true ) ) {
            res.emplace( distraction_type::hostile_spotted_near,
                         string_format( _( "The %s is dangerously close!" ), hostile_critter->get_name() ) );
        }
    }
    if( uistate.distraction_dangerous_field &&
        !is_distraction_ignored( distraction_type::dangerous_field ) ) {
        if( field_entry *field = g->is_in_dangerous_field() ) {
            res.emplace( distraction_type::dangerous_field,
                         string_format( _( "You stand in %s!" ), field->name() ) );
        }
    }
    avatar &u = get_avatar();
    if( uistate.distraction_hunger && !is_distraction_ignored( distraction_type::hunger ) ) {
        // Starvation value of 5300 equates to about 5kCal.
        if( calendar::once_every( 2_hours ) &&
            u.get_hunger() >= 300 &&
            u.get_starvation() > 5300 ) {
            res.emplace( distraction_type::hunger, _( "You are at risk of starving!" ) );
        }
    }
    if( uistate.distraction_thirst && !is_distraction_ignored( distraction_type::thirst ) ) {
        if( u.get_thirst() > 520 ) {
            res.emplace( distraction_type::thirst, _( "You are dangerously dehydrated!" ) );
        }
    }
    if( uistate.distraction_temperature && !is_distraction_ignored( distraction_type::temperature ) ) {
        for( const bodypart_id &bp : u.get_all_body_parts() ) {
            const units::temperature bp_temp = u.get_part_temp_cur( bp );
            if( bp_temp > BODYTEMP_VERY_HOT ) {
                res.emplace( distraction_type::temperature, _( "You are overheating!" ) );
                break;
            } else if( bp_temp < BODYTEMP_VERY_COLD ) {
                res.emplace( distraction_type::temperature, _( "You are freezing!" ) );
                break;
            }
        }
    }
    return res;
}
