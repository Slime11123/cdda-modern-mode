#include "kill_tracker.h"

#include <limits>
#include <memory>
#include <set>
#include <string>
#include <utility>

#include "avatar.h"
#include "cata_variant.h"
#include "character.h"
#include "character_id.h"
#include "event.h"
#include "game.h"
#include "mission.h"
#include "mtype.h"
#include "npc.h"
#include "realtime_regions.h"
#include "weakpoint.h"

kill_tracker::kill_tracker( avatar &guest )
{
    for( const auto &[key, value] : guest.get_values() ) {
        if( key == "fp3d_npc_kills" && value.is_array() ) {
            for( const diag_value &name : value.array() ) {
                if( name.is_str() ) {
                    npc_kills.push_back( name.str() );
                }
            }
        } else if( key.compare( 0, 10, "fp3d_kill_" ) == 0 && value.is_dbl() ) {
            const mtype_id id( key.substr( 10 ) );
            if( id.is_valid() && value.dbl() > 0 && value.dbl() <= std::numeric_limits<int>::max() ) {
                kills.emplace( id, static_cast<int>( value.dbl() ) );
            }
        }
    }
}

void kill_tracker::reset( const std::map<mtype_id, int> &kills_,
                          const std::vector<std::string> &npc_kills_ )
{
    kills = kills_;
    npc_kills = npc_kills_;
}

int kill_tracker::kill_count( const mtype_id &mon ) const
{
    auto it = kills.find( mon );
    if( it != kills.end() ) {
        return it->second;
    }
    return 0;
}

int kill_tracker::kill_count( const species_id &spec ) const
{
    int result = 0;
    for( const auto &pair : kills ) {
        if( pair.first->in_species( spec ) ) {
            result += pair.second;
        }
    }
    return result;
}

int kill_tracker::guilt_kill_count( const mtype_id &mon ) const
{
    int count = 0;
    mon_flag_id flag;
    if( mon->has_flag( mon_flag_GUILT_ANIMAL ) ) {
        flag = mon_flag_GUILT_ANIMAL;
    } else if( mon->has_flag( mon_flag_GUILT_CHILD ) ) {
        flag = mon_flag_GUILT_CHILD;
    } else if( mon->has_flag( mon_flag_GUILT_HUMAN ) ) {
        flag = mon_flag_GUILT_HUMAN;
    } else if( mon->has_flag( mon_flag_GUILT_OTHERS ) ) {
        flag = mon_flag_GUILT_OTHERS;
    } else { // worst case scenario when no guilt flags are found
        auto noflag = kills.find( mon );
        if( noflag != kills.end() ) {
            return noflag->second;
        }
    }
    for( const auto &it : kills ) {
        if( it.first->has_flag( flag ) ) {
            count += it.second;
        }
    }
    return count;
}

int kill_tracker::monster_kill_count() const
{
    int result = 0;
    for( const auto &pair : kills ) {
        result += pair.second;
    }
    return result;
}

int kill_tracker::npc_kill_count() const
{
    return npc_kills.size();
}

int kill_tracker::total_kill_count() const
{
    return monster_kill_count() + npc_kill_count();
}

int kill_tracker::legacy_kill_xp() const
{
    int ret = 0;
    for( const std::pair<const mtype_id, int> &pair : kills ) {
        ret += ( pair.first->difficulty + pair.first->difficulty_base ) * pair.second;
    }
    ret += npc_kills.size() * 10;
    return ret;
}

void kill_tracker::clear()
{
    kills.clear();
    npc_kills.clear();
}

namespace
{
// The killer earns experience. A registered follower contributes to its
// leader's records, which are stored separately for each guest.
struct kill_credit {
    Character *killer = nullptr;
    avatar *leader = nullptr;
};

kill_credit resolve_credit( const character_id &id )
{
    avatar &host = get_avatar();
    if( host.getID() == id ) {
        return { &host, &host };
    }
    const auto &guests = realtime::online_guests();
    const auto guest = guests.find( id.get_value() );
    if( guest != guests.end() ) {
        return { guest->second, guest->second };
    }
    if( g->get_follower_list().count( id ) ) {
        if( npc *follower = g->find_npc( id ) ) {
            if( const auto *saved = follower->maybe_get_value( "mp_follow_player" ) ) {
                const auto leader = guests.find( static_cast<int>( saved->dbl() ) );
                return { follower, leader == guests.end() ? nullptr : leader->second };
            }
            return { follower, &host };
        }
    }
    return {};
}
} // namespace

static constexpr int npc_kill_xp = 10;

void kill_tracker::notify( const cata::event &e )
{
    switch( e.type() ) {
        case event_type::character_kills_monster: {
            const character_id killer_id = e.get<character_id>( "killer" );
            const auto [killer, leader] = resolve_credit( killer_id );
            if( killer ) {
                const mtype_id victim_type = e.get<mtype_id>( "victim_type" );
                if( leader == &get_avatar() ) {
                    kills[victim_type]++;
                } else if( leader ) {
                    const std::string key = "fp3d_kill_" + victim_type.str();
                    const auto *count = leader->maybe_get_value( key );
                    leader->set_value( key, ( count ? count->dbl() : 0.0 ) + 1.0 );
                    for( mission *entry : leader->get_active_missions() ) {
                        entry->record_guest_kill( *leader, victim_type );
                    }
                }
                killer->kill_xp += e.get<int>( "exp" );
                victim_type.obj().families.practice_kill( *killer );
            }
            break;
        }
        case event_type::character_kills_character: {
            const character_id killer_id = e.get<character_id>( "killer" );
            const auto [killer, leader] = resolve_credit( killer_id );
            if( killer ) {
                const auto name = e.get<cata_variant_type::string>( "victim_name" );
                if( leader == &get_avatar() ) {
                    npc_kills.push_back( name );
                } else if( leader ) {
                    const auto *saved = leader->maybe_get_value( "fp3d_npc_kills" );
                    diag_array names = saved && saved->is_array() ? saved->array() : diag_array{};
                    names.emplace_back( name );
                    leader->set_value( "fp3d_npc_kills", diag_value( std::move( names ) ) );
                }
                killer->kill_xp += npc_kill_xp;
            }
            break;
        }
        default:
            break;
    }
}
