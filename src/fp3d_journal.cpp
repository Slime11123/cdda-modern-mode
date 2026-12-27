#include "fp3d_ui_language.h"
#include "fp3d_journal.h"
#if defined(TILES) && defined(ENABLE_FP3D)
#include <algorithm>
#include "avatar.h"
#include "calendar.h"
#include "creature_tracker.h"
#include "dialogue.h"
#include "dialogue_helpers.h"
#include "faction.h"
#include "scoped_rng.h"
#include "string_formatter.h"
#include "talker.h"
#include "translations.h"
#include "units.h"
#include "units_utility.h"
#include "game.h"
#include "map.h"
#include "messages.h"
#include "mission.h"
#include "mission_companion.h"
#include "npc.h"
#include "output.h"
#include "realtime_collision.h"
#include "realtime_regions.h"
namespace fp3d_journal
{
namespace
{
std::string current_work( const npc &person )
{
    std::string result = person.activity ? person.activity.get_verb().translated() : std::string();
    if( !person.has_companion_mission() || !person.is_player_ally() ||
        ( !get_creature_tracker().continuous_projection() && realtime::online_guests().empty() ) ) {
        return result;
    }
    const auto kind = person.get_companion_mission().miss_id.id;
    if( kind > No_Mission && kind < last_mission_kind ) {
        const std::string task = trim( action_of( kind ) );
        if( !task.empty() ) {
            result = task;
        }
    }
    const auto due = person.companion_mission_time_ret;
    if( due > calendar::before_time_starts && due != calendar::turn_max ) {
        if( !result.empty() ) {
            result += " ";
        }
        result += person.companion_return_due() ?
                  fp3d_ui::text( "Scheduled return time reached", "已到预计返回时间" ) :
                  fp3d_ui::text( "Expected return ", "预计返回时间 " ) + to_string( due );
    }
    return result;
}

npc *visible_person( const avatar &you, const map &here, int npc_id,
                     std::optional<tripoint_abs_ms> expected_position )
{
    if( npc_id <= 0 || you.is_dead_state() || you.is_blind() ) {
        return nullptr;
    }
    npc *person = g->find_npc( character_id( npc_id ) );
    return person && ( !expected_position || person->pos_abs() == *expected_position ) &&
           here.inbounds( person->pos_abs() ) && person->posz() == you.posz() && !person->is_dead_state() &&
           you.sees( here, *person ) ? person : nullptr;
}
}
model capture( const avatar &you, map &here, bool include_people )
{
    model result;
    const scoped_rng_restore preserve;
    const auto origin = you.pos_abs_omt();
    const auto duration = [&]( const time_duration &time ) {
        return you.has_watch() ? to_string( time ) : to_string_approx( time );
    };
    const auto append = [&]( const std::vector<mission *> &missions, int state ) {
        for( const mission *entry : missions ) {
            if( !entry ) {
                continue;
            }
            mission_entry row;
            row.id = entry->get_id();
            row.state = state;
            row.tracked = entry == you.get_active_mission();
            row.name = remove_color_tags( entry->name() );
            std::string description = entry->get_description();
            if( description.find( "<reward_count:" ) != std::string::npos ) {
                const const_dialogue d( get_const_talker_for( you ), nullptr );
                for( const auto &reward : entry->get_likely_rewards() ) {
                    const auto token = "<reward_count:" + reward.second.evaluate( d ) + ">";
                    description = string_replace( description, token, string_format( "%g", reward.first.evaluate( d ) ) );
                }
            }
            if( description.find( '<' ) != std::string::npos ) {
                parse_tags( description, you, you );
            }
            if( state == 0 ) {
                if( const auto progress = entry->kill_progress( you ) ) {
                    if( !description.empty() ) {
                        description += "\n";
                    }
                    description += string_format( fp3d_ui::text( "Kills: %d/%d", "击杀进度：%d/%d" ),
                                                  progress->first, progress->second );
                }
            }
            row.description = remove_color_tags( description );
            if( entry->get_npc_id().is_valid() ) {
                if( const auto *giver = g->find_npc( entry->get_npc_id() ) ) {
                    std::string source = string_format( _( "Given by: %s" ), giver->disp_name() );
                    if( const auto *faction = giver->get_faction() ) {
                        source += "\n" + string_format( _( "Faction: %s" ), faction->name );
                    }
                    // A mission is not live tracking permission for its giver.
                    if( visible_person( you, here, entry->get_npc_id().get_value(), std::nullopt ) ) {
                        source += "\n" + string_format( _( "Map location: %s" ), giver->pos_abs_omt().to_string() );
                    }
                    row.description = remove_color_tags( source ) + "\n\n" + row.description;
                }
            }
            if( entry->has_target() ) {
                const auto target = entry->get_target();
                const int distance = rl_dist( origin, target );
                row.destination = string_format( _( "Target: %s" ), target.to_string() ) + "\n" +
                                  string_format( _( "You:    %s" ), origin.to_string() ) + "\n" +
                                  string_format( _( "Distance: %1$s tiles (%2$s)" ), distance,
                                                 length_to_string_approx( distance * 24_meter ) ) +
                                  fp3d_ui::text( " / Level difference: ", " / 楼层差 " ) +
                                  std::to_string( target.z() - you.posz() );
            } else {
                row.destination = fp3d_ui::text( "No destination set", "目的地尚未确定" );
            }
            if( state != 0 && entry->has_deadline() && entry->get_deadline() != calendar::turn_zero ) {
                // The native mission stores its completion or failure time in the deadline field.
                row.deadline = ( state == 1 ? fp3d_ui::text( "Completed: ", "完成时间：" ) :
                                 fp3d_ui::text( "Failed at: ", "失败时间：" ) ) + to_string( entry->get_deadline() );
                if( calendar::turn >= entry->get_deadline() ) {
                    row.deadline += "\n" + string_format( _( "%s ago" ), duration( calendar::turn - entry->get_deadline() ) );
                }
            } else if( state == 0 && entry->has_deadline() ) {
                row.deadline = string_format( _( "Deadline: %s" ), to_string( entry->get_deadline() ) ) + "\n";
                row.deadline += entry->get_deadline() > calendar::turn ?
                                string_format( _( "Time remaining: %s" ), duration( entry->get_deadline() - calendar::turn ) ) :
                                fp3d_ui::text( "Deadline reached", "已到截止时间" );
            }
            result.missions.push_back( std::move( row ) );
        }
    };
    append( you.get_active_missions(), 0 );
    append( you.get_completed_missions(), 1 );
    append( you.get_failed_missions(), 2 );
    if( include_people ) {
        result.people = capture_people( you, here );
    }
    return result;
}

std::vector<person_entry> capture_people( const avatar &you, const map &here )
{
    std::vector<person_entry> people;
    for( const npc *person : g->get_npcs_if( [&]( const npc & candidate ) {
    return !candidate.is_dead_state() && candidate.posz() == you.posz() && you.sees( here, candidate );
    } ) ) {
        const avatar *leader = person->is_following() ? npc_orders::leader( *person ) : nullptr;
        const bool known = leader && ( leader == &you ||
                                       ( here.inbounds( leader->pos_abs() ) && leader->posz() == you.posz() &&
                                         you.sees( here, *leader ) ) );
        people.push_back( { person->pos_abs(), person->get_name(),
                                   Creature::get_attitude_ui_data( person->attitude_to( you ) ).first.translated(),
                                   square_dist( person->pos_bub( here ), you.pos_bub( here ) ),
                                   person->is_player_ally(), person->is_following(), person->getID().get_value(),
                                   npc_orders::can_issue( you, *person, npc_orders::kind::follow ),
                                   npc_orders::can_issue( you, *person, npc_orders::kind::guard ),
                                   known ? leader->get_name() : std::string(),
                                   npc_orders::speaking( *person ),
                                   current_work( *person ),
                                   person->is_player_ally() && person->assigned_camp.has_value(),
                                   person->is_player_ally() && person->has_companion_mission(),
                                   person->in_vehicle, person->controlling_vehicle, std::nullopt } );
        if( !realtime::online_guests().empty() && !person->is_hallucination() ) {
            people.back().opinion = npc_orders::opinion_for( *person, you );
        }
    }
    std::sort( people.begin(), people.end(), []( const auto & a, const auto & b ) {
        return a.distance < b.distance || ( a.distance == b.distance && a.name < b.name );
    } );
    return people;
}
std::optional<tripoint_bub_ms> dialogue_target( const avatar &you, const map &here, int npc_id,
        const tripoint_abs_ms &expected_position )
{
    const auto position = here.get_bub( expected_position );
    const npc *person = visible_person( you, here, npc_id, expected_position );
    if( !person || !realtime::can_speak_to_npc( you, *person, here ) ) {
        return std::nullopt;
    }
    return position;
}
npc *realtime_dialogue_target( const avatar &you, const map &here, int npc_id )
{
    npc *person = npc_id > 0 ? g->find_npc( character_id( npc_id ) ) : nullptr;
    return person && realtime::can_speak_to_npc( you, *person, here ) ? person : nullptr;
}
bool issue_order( avatar &you, const map &here, int npc_id,
                  const tripoint_abs_ms &expected_position, npc_orders::kind order )
{
    npc *person = visible_person( you, here, npc_id,
                                  get_creature_tracker().continuous_projection() ? std::nullopt :
                                  std::optional<tripoint_abs_ms>( expected_position ) );
    return person && npc_orders::issue( you, *person, order );
}
int issue_squad_order( avatar &you, const map &here, npc_orders::kind order )
{
    return npc_orders::issue_squad( you, g->get_npcs_if( [&]( const npc & person ) {
        return person.posz() == you.posz() && person.is_player_ally() && you.sees( here, person );
    } ), order );
}
bool track( avatar &you, int mission_id )
{
    if( you.is_dead_state() ) {
        return false;
    }
    for( mission *entry : you.get_active_missions() ) {
        if( entry && entry->get_id() == mission_id ) {
            you.set_active_mission( *entry );
            return true;
        }
    }
    add_msg( m_info, fp3d_ui::text( "This mission changed or is no longer active. Reopen the Missions tab.", "此任务已变化或不再进行中，请重新打开任务页。" ) );
    return false;
}
}
#endif
