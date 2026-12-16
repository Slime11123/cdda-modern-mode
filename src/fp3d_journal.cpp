#include "fp3d_ui_language.h"
#include "fp3d_journal.h"
#if defined(TILES) && defined(ENABLE_FP3D)
#include <algorithm>
#include "avatar.h"
#include "calendar.h"
#include "creature_tracker.h"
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
model capture( const avatar &you, map &here )
{
    model result;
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
            row.description = remove_color_tags( entry->get_description() );
            if( entry->has_target() ) {
                const auto target = entry->get_target();
                row.destination = fp3d_ui::text( "Destination: ", "目的地距离 " ) + std::to_string( square_dist( target.xy(),
                                  you.pos_abs_omt().xy() ) ) +
                                  fp3d_ui::text( " overmap tiles / Level difference: ", " 个大地图格 / 楼层差 " ) + std::to_string( target.z() - you.posz() );
            } else {
                row.destination = fp3d_ui::text( "No destination set", "目的地尚未确定" );
            }
            if( state != 0 && entry->has_deadline() && entry->get_deadline() != calendar::turn_zero ) {
                // The native mission stores its completion or failure time in the deadline field.
                row.deadline = ( state == 1 ? fp3d_ui::text( "Completed: ", "完成时间：" ) :
                                 fp3d_ui::text( "Failed at: ", "失败时间：" ) ) + to_string( entry->get_deadline() );
            } else if( state == 0 && entry->has_deadline() ) {
                row.deadline = entry->get_deadline() > calendar::turn ?
                               fp3d_ui::text( "Time remaining: ", "剩余时间：" ) + to_string_clipped( entry->get_deadline() - calendar::turn ) :
                               fp3d_ui::text( "Deadline reached", "已到截止时间" );
            }
            result.missions.push_back( std::move( row ) );
        }
    };
    append( you.get_active_missions(), 0 );
    append( you.get_completed_missions(), 1 );
    append( you.get_failed_missions(), 2 );
    result.people = capture_people( you, here );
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
    if( !visible_person( you, here, npc_id, expected_position ) ||
        square_dist( position, you.pos_bub( here ) ) > 1 ) {
        return std::nullopt;
    }
    return position;
}
npc *realtime_dialogue_target( const avatar &you, const map &here, int npc_id )
{
    npc *person = npc_id > 0 ? g->find_npc( character_id( npc_id ) ) : nullptr;
    return person && realtime::can_interact_with_npc( you, *person, here ) ? person : nullptr;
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
