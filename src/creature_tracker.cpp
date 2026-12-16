#include "creature_tracker.h"

#include <algorithm>
#include <array>
#include <bitset>
#include <limits>
#include <ostream>
#include <string>
#include <type_traits>
#include <utility>

#include "avatar.h"
#include "realtime_regions.h"
#include "cata_assert.h"
#include "debug.h"
#include "flood_fill.h"
#include "monster_ai_profile.h"
#include "game.h"
#include "level_cache.h"
#include "map.h"
#include "map_scale_constants.h"
#include "mapdata.h"
#include "maptile_fwd.h"
#include "mongroup.h"
#include "monster.h"
#include "mtype.h"
#include "npc.h"
#include "point.h"
#include "string_formatter.h"
#include "submap.h"  // IWYU pragma: keep
#include "type_id.h"

static const efftype_id effect_ridden( "ridden" );

#define dbg(x) DebugLog((x),D_GAME) << __FILE__ << ":" << __LINE__ << ": "

creature_tracker::creature_tracker() = default;

creature_tracker::~creature_tracker() = default;

shared_ptr_fast<monster> creature_tracker::find( const tripoint_abs_ms &pos ) const
{
    if( continuous_projection_ ) {
        shared_ptr_fast<monster> hallucination;
        const auto occupants = projected_monsters.equal_range( pos );
        for( auto entry = occupants.first; entry != occupants.second; ++entry ) {
            if( !entry->second->is_dead() ) {
                if( !entry->second->is_hallucination() ) {
                    return entry->second;
                }
                hallucination = entry->second;
            }
        }
        return hallucination;
    }
    const auto iter = monsters_by_location.find( pos );
    if( iter != monsters_by_location.end() ) {
        const shared_ptr_fast<monster> &mon_ptr = iter->second;
        if( !mon_ptr->is_dead() ) {
            return mon_ptr;
        }
    }
    return nullptr;
}

void creature_tracker::set_continuous_projection( bool enabled )
{
    if( enabled != continuous_projection_ ) {
        continuous_projection_ = enabled;
        rebuild_cache();
        invalidate_reachability_cache();
    }
}

shared_ptr_fast<monster> creature_tracker::shared_monster( const monster &critter ) const
{
    if( !continuous_projection_ ) {
        const shared_ptr_fast<monster> result = find( critter.pos_abs() );
        return result.get() == &critter ? result : nullptr;
    }
    const auto occupants = projected_monsters.equal_range( critter.pos_abs() );
    const auto entry = std::find_if( occupants.first, occupants.second, [&]( const auto & candidate ) {
        return candidate.second.get() == &critter && !candidate.second->is_dead();
    } );
    return entry == occupants.second ? nullptr : entry->second;
}

bool creature_tracker::is_projected_monster_at( const tripoint_abs_ms &pos,
        const monster *identity ) const
{
    const auto occupants = projected_monsters.equal_range( pos );
    return std::any_of( occupants.first, occupants.second, [&]( const auto &entry ) {
        return entry.second.get() == identity && !entry.second->is_dead();
    } );
}

void creature_tracker::projected_occupants( const tripoint_abs_ms &pos, std::vector<Creature *> &out )
{
    out.clear();
    if( !continuous_projection_ ) {
        if( Creature *single = creature_at( pos ) ) {
            out.push_back( single );
        }
        return;
    }
    const auto occupants = projected_monsters.equal_range( pos );
    for( auto entry = occupants.first; entry != occupants.second; ++entry ) {
        monster &mon = *entry->second;
        if( !mon.is_dead() && !mon.is_hallucination() ) {
            out.push_back( &mon );
        }
    }
    avatar &player = get_avatar();
    if( player.pos_abs() == pos && !player.is_dead_state() ) {
        out.push_back( &player );
    }
    if( avatar *guest = realtime::guest_at( pos ) ) {
        out.push_back( guest );
    }
    for( const auto &person : active_npc ) {
        if( person->pos_abs() == pos && !person->is_dead() && !person->is_hallucination() ) {
            out.push_back( person.get() );
        }
    }
}

int creature_tracker::temporary_id( const monster &critter ) const
{
    const auto iter = std::find_if( monsters_list.begin(), monsters_list.end(),
    [&]( const shared_ptr_fast<monster> &ptr ) {
        return ptr.get() == &critter;
    } );
    if( iter == monsters_list.end() ) {
        return -1;
    }
    return iter - monsters_list.begin();
}

shared_ptr_fast<monster> creature_tracker::from_temporary_id( const int id )
{
    if( static_cast<size_t>( id ) < monsters_list.size() ) {
        return monsters_list[id];
    } else {
        return nullptr;
    }
}

bool creature_tracker::add( const shared_ptr_fast<monster> &critter_ptr )
{
    cata_assert( critter_ptr );
    map *here = &get_map();
    monster &critter = *critter_ptr;

    if( critter.type->id.is_null() ) { // Don't want to spawn null monsters o.O
        return false;
    }

    if( const shared_ptr_fast<monster> existing_mon_ptr = find( critter.pos_abs() ) ) {
        // We can spawn stuff on hallucinations, but we need to kill them first
        if( existing_mon_ptr->is_hallucination() ) {
            existing_mon_ptr->die( here, nullptr );
            // But don't remove - that would change the monster order and could segfault
        } else if( critter.is_hallucination() ) {
            return false;
        } else if( !continuous_projection_ ) {
            debugmsg( "there's already a monster at %s", critter.pos_abs().to_string_writable() );
            return false;
        }
    }

    if( MonsterGroupManager::monster_is_blacklisted( critter.type->id ) ) {
        return false;
    }

    monsters_list.emplace_back( critter_ptr );
    if( continuous_projection_ ) {
        projected_monsters.emplace( critter.pos_abs(), critter_ptr );
        invalidate_reachability_cache();
    } else {
        monsters_by_location[critter.pos_abs()] = critter_ptr;
    }
    return true;
}

size_t creature_tracker::size() const
{
    return monsters_list.size();
}

bool creature_tracker::update_pos( const monster &critter, const tripoint_abs_ms &old_pos,
                                   const tripoint_abs_ms &new_pos )
{
    map &here = get_map();

    if( critter.is_dead() ) {
        // find ignores dead critters anyway, changing their position in the
        // monsters_by_location map is useless.
        remove_from_location_map( critter );
        return true;
    }

    if( continuous_projection_ ) {
        const auto occupants = projected_monsters.equal_range( old_pos );
        const auto entry = std::find_if( occupants.first, occupants.second, [&]( const auto & occupant ) {
            return occupant.second.get() == &critter;
        } );
        if( entry == occupants.second ) {
            return false;
        }
        if( old_pos != new_pos ) {
            auto node = projected_monsters.extract( entry );
            node.key() = new_pos;
            projected_monsters.insert( std::move( node ) );
        }
        return true;
    }

    if( const shared_ptr_fast<monster> new_critter_ptr = find( new_pos ) ) {
        auto &othermon = *new_critter_ptr;
        if( othermon.is_hallucination() ) {
            othermon.die( &here, nullptr );
        } else {
            debugmsg( "update_zombie_pos: wanted to move %s to %s, but new location already has %s",
                      critter.disp_name(), new_pos.to_string_writable(), othermon.disp_name() );
            return false;
        }
    }

    const auto iter = std::find_if( monsters_list.begin(), monsters_list.end(),
    [&]( const shared_ptr_fast<monster> &ptr ) {
        return ptr.get() == &critter;
    } );
    if( iter != monsters_list.end() ) {
        monsters_by_location.erase( old_pos );
        monsters_by_location[new_pos] = *iter;
        return true;
    } else {
        // We're changing the x/y/z coordinates of a zombie that hasn't been added
        // to the game yet. `add` will update monsters_by_location for us.
        debugmsg( "update_zombie_pos: no %s at %s (moving to %s)",
                  critter.disp_name(), old_pos.to_string_writable(), new_pos.to_string_writable() );
        // Rebuild cache in case the monster actually IS in the game, just bugged
        rebuild_cache();
        return false;
    }
}

void creature_tracker::remove_from_location_map( const monster &critter )
{
    if( continuous_projection_ ) {
        const auto occupants = projected_monsters.equal_range( critter.pos_abs() );
        const auto entry = std::find_if( occupants.first, occupants.second, [&]( const auto & occupant ) {
            return occupant.second.get() == &critter;
        } );
        if( entry != occupants.second ) {
            projected_monsters.erase( entry );
        }
        invalidate_reachability_cache();
        return;
    }
    const auto pos_iter = monsters_by_location.find( critter.pos_abs() );
    if( pos_iter != monsters_by_location.end() && pos_iter->second.get() == &critter ) {
        monsters_by_location.erase( pos_iter );
        return;
    }

    // When it's not in the map at its current location, it might still be there under,
    // another location, so look for it.
    const auto iter = std::find_if( monsters_by_location.begin(), monsters_by_location.end(),
    [&]( const decltype( monsters_by_location )::value_type & v ) {
        return v.second.get() == &critter;
    } );
    if( iter != monsters_by_location.end() ) {
        monsters_by_location.erase( iter );
    }
}

void creature_tracker::remove( const monster &critter )
{
    const auto iter = std::find_if( monsters_list.begin(), monsters_list.end(),
    [&]( const shared_ptr_fast<monster> &ptr ) {
        return ptr.get() == &critter;
    } );
    if( iter == monsters_list.end() ) {
        debugmsg( "Tried to remove invalid monster %s", critter.name() );
        return;
    }

    remove_from_location_map( critter );
    removed_this_turn_.emplace( *iter );
    monsters_list.erase( iter );
}

void creature_tracker::clear()
{
    monsters_list.clear();
    monsters_by_location.clear();
    projected_monsters.clear();
    removed_this_turn_.clear();
    creatures_by_zone_and_faction_.clear();
    invalidate_reachability_cache();
}

void creature_tracker::rebuild_cache()
{
    monsters_by_location.clear();
    projected_monsters.clear();
    for( const shared_ptr_fast<monster> &mon_ptr : monsters_list ) {
        if( continuous_projection_ ) {
            projected_monsters.emplace( mon_ptr->pos_abs(), mon_ptr );
        } else {
            monsters_by_location[mon_ptr->pos_abs()] = mon_ptr;
        }
    }
}

bool creature_tracker::is_present( Creature *creature ) const
{
    if( creature->is_monster() ) {
        if( continuous_projection_ ) {
            const auto occupants = projected_monsters.equal_range( creature->pos_abs() );
            return std::any_of( occupants.first, occupants.second, [&]( const auto & entry ) {
                return static_cast<const Creature *>( entry.second.get() ) == creature &&
                       !entry.second->is_dead();
            } );
        }
        if( const auto iter = monsters_by_location.find( creature->pos_abs() );
            iter != monsters_by_location.end() ) {
            if( static_cast<const Creature *>( iter->second.get() ) == creature ) {
                return !iter->second->is_dead();
            }
        }
    } else if( creature->is_avatar() ) {
        return true;
    } else if( creature->is_npc() ) {
        for( const shared_ptr_fast<npc> &cur_npc : active_npc ) {
            if( static_cast<const Creature *>( cur_npc.get() ) == creature ) {
                return !cur_npc->is_dead();
            }
        }
    }
    return false;
}

void creature_tracker::swap_positions( monster &first, monster &second )
{
    if( first.pos_abs() == second.pos_abs() && !continuous_projection_ ) {
        return;
    }

    if( first.get_reachable_zone() != second.get_reachable_zone() ) {
        invalidate_reachability_cache();
    }

    if( continuous_projection_ ) {
        const tripoint_abs_ms first_pos = first.pos_abs();
        const tripoint_abs_ms second_pos = second.pos_abs();
        const auto first_offset = first.realtime_tile_position();
        const auto second_offset = second.realtime_tile_position();
        update_pos( first, first_pos, second_pos );
        update_pos( second, second_pos, first_pos );
        second.spawn( first_pos );
        first.spawn( second_pos );
        first.set_realtime_tile_position( second_offset[0], second_offset[1] );
        second.set_realtime_tile_position( first_offset[0], first_offset[1] );
        return;
    }

    // Either of them may be invalid!
    const auto first_iter = monsters_by_location.find( first.pos_abs() );
    const auto second_iter = monsters_by_location.find( second.pos_abs() );
    // implied: first_iter != second_iter

    shared_ptr_fast<monster> first_ptr;
    if( first_iter != monsters_by_location.end() ) {
        first_ptr = first_iter->second;
        monsters_by_location.erase( first_iter );
    }

    shared_ptr_fast<monster> second_ptr;
    if( second_iter != monsters_by_location.end() ) {
        second_ptr = second_iter->second;
        monsters_by_location.erase( second_iter );
    }
    // implied: (first_ptr != second_ptr) or (first_ptr == nullptr && second_ptr == nullptr)

    const tripoint_abs_ms temp = second.pos_abs();
    second.spawn( first.pos_abs() );
    first.spawn( temp );

    // If the pointers have been taken out of the list, put them back in.
    if( first_ptr ) {
        monsters_by_location[first.pos_abs()] = first_ptr;
    }
    if( second_ptr ) {
        monsters_by_location[second.pos_abs()] = second_ptr;
    }
}

bool creature_tracker::kill_marked_for_death()
{
    map &here = get_map();
    // Important: `Creature::die` must not be called after creature objects (NPCs, monsters) have
    // been removed, the dying creature could still have a pointer (the killer) to another creature.
    bool monster_is_dead = false;
    // Copy the list so we can iterate the copy safely *and* add new monsters from within monster::die
    // This happens for example with blob monsters (they split into two smaller monsters).
    const auto copy = monsters_list;
    for( const shared_ptr_fast<monster> &mon_ptr : copy ) {
        cata_assert( mon_ptr );
        monster &critter = *mon_ptr;
        if( !critter.is_dead() ) {
            continue;
        }
        dbg( D_INFO ) << string_format( "cleanup_dead: critter at %s hp:%d %s",
                                        critter.pos_abs().to_string_writable(),
                                        critter.get_hp(), critter.name() );
        critter.die( &here, nullptr );
        monster_is_dead = true;
    }

    return monster_is_dead;
}

void creature_tracker::remove_dead()
{
    // Can't use game::all_monsters() as it would not contain *dead* monsters.
    for( auto iter = monsters_list.begin(); iter != monsters_list.end(); ) {
        monster *const critter = iter->get();
        if( critter->is_dead() ) {
            remove_from_location_map( *critter );
            iter = monsters_list.erase( iter );
        } else {
            ++iter;
        }
    }
    removed_this_turn_.clear();
}

template<typename T>
T *creature_tracker::creature_at( const tripoint_bub_ms &p, bool allow_hallucination )
{
    return creature_at<T>( get_map().get_abs( p ), allow_hallucination );
}

template<typename T>
T *creature_tracker::creature_at( const tripoint_abs_ms &p, bool allow_hallucination )
{
    if( continuous_projection_ ) {
        // Queries for an explicit character type must also work in a shared tile.
        if constexpr( std::is_base_of_v<Character, std::remove_const_t<T>> ) {
            if( p == get_avatar().pos_abs() ) {
                if( T *result = dynamic_cast<T *>( &get_avatar() ) ) {
                    return result;
                }
            }
            if( auto *guest = dynamic_cast<T *>( realtime::guest_at( p ) ) ) {
                return guest;
            }
            for( const shared_ptr_fast<npc> &candidate : active_npc ) {
                if( candidate->pos_abs() == p && !candidate->is_dead() ) {
                    if( T *result = dynamic_cast<T *>( candidate.get() ) ) {
                        return result;
                    }
                }
            }
            return nullptr;
        }
    }
    if( const shared_ptr_fast<monster> mon_ptr = find( p ) ) {
        if( !allow_hallucination && mon_ptr->is_hallucination() ) {
            return nullptr;
        }
        // if we wanted to check for an NPC / player / avatar,
        // there is sometimes a monster AND an NPC/player there at the same time.
        // because the NPC/player etc may be riding that monster.
        // so only return the monster if we were actually looking for a monster.
        // otherwise, keep looking for the rider.
        // creature_at<creature> or creature_at() with no template will still default to returning monster first,
        // which is ok for the occasions where that happens.
        if( !mon_ptr->has_effect( effect_ridden ) || ( std::is_same<T, monster>::value ||
                std::is_same<T, Creature>::value || std::is_same<T, const monster>::value ||
                std::is_same<T, const Creature>::value ) ) {
            return dynamic_cast<T *>( mon_ptr.get() );
        }
    }
    if( !std::is_same<T, npc>::value && !std::is_same<T, const npc>::value ) {
        avatar &you = get_avatar();
        if( p == you.pos_abs() ) {
            return dynamic_cast<T *>( &you );
        }
        if( continuous_projection_ ) {
            if( auto *guest = dynamic_cast<T *>( realtime::guest_at( p ) ) ) {
                return guest;
            }
        }
    }
    for( auto &cur_npc : active_npc ) {
        if( cur_npc->pos_abs() == p && !cur_npc->is_dead() ) {
            return dynamic_cast<T *>( cur_npc.get() );
        }
    }
    return nullptr;
}

/** This is lazily evaluated on demand. Each creature in a zone is visited
 * as it flood fills, then the zone number is incremented. At the end all creatures in
 * the same zone will have the same zone number assigned, which can be used to have creatures in
 * different zones ignore each other very cheaply.
 */
void creature_tracker::flood_fill_zone( const Creature &origin )
{
    if( dirty_ ) {
        creatures_by_zone_and_faction_.clear();
        zone_tick_ = zone_tick_ > 0 ? -1 : 1;
        zone_number_ = 1;
        dirty_ = false;
    }

    // This check insures we only flood fill when the target monster has an uninitialized zone,
    // or if it has a zone from last turn.  In other words it only triggers on
    // the first monster in a zone each turn. We can detect this because the sign
    // of the zone numbers changes on every invalidation.
    int old_zone = origin.get_reachable_zone();
    // Compare with zone_tick == old_zone && old_zone != 0
    if( old_zone * zone_tick_ > 0 ) {
        return;
    }

    map &map = get_map();
    monster_ai_profile::scope zone_time( &monster_ai_profile::statistics::zone_rebuild );
    // Reachability may visit most of the loaded bubble. Mark occupied cells
    // first so the visitor can skip native creature lookup on empty cells.
    // Use the tracker's location keys (not the monsters' positions) so that
    // any overlaps and lookup precedence are still resolved by creature_at.
    std::array<std::bitset<MAPSIZE_X * MAPSIZE_Y>, OVERMAP_LAYERS> occupied{};
    const auto cell_index = []( const tripoint_bub_ms &loc ) {
        return loc.y() * MAPSIZE_X + loc.x();
    };
    const auto mark_occupied = [&]( const tripoint_abs_ms &pos ) {
        const tripoint_bub_ms loc = map.get_bub( pos );
        if( loc.z() >= -OVERMAP_DEPTH && loc.z() <= OVERMAP_HEIGHT &&
            loc.x() >= 0 && loc.x() < MAPSIZE_X && loc.y() >= 0 && loc.y() < MAPSIZE_Y ) {
            occupied[loc.z() + OVERMAP_DEPTH].set( cell_index( loc ) );
        }
    };
    mark_occupied( get_avatar().pos_abs() );
    for( const auto &entry : monsters_by_location ) {
        mark_occupied( entry.first );
    }
    for( const auto &entry : projected_monsters ) {
        mark_occupied( entry.first );
    }
    for( const auto &entry : active_npc ) {
        mark_occupied( entry->pos_abs() );
    }

    // The map cannot shift during this traversal. Cache its read-only lookup
    // pointers only for this fill, so the next fill sees all tile mutations.
    struct vertical_submap {
        const submap *tiles = nullptr;
        const ter_t *uniform_terrain = nullptr;
    };
    std::array<std::array<vertical_submap, MAPSIZE * MAPSIZE>, OVERMAP_LAYERS> vertical{};
    std::array<const level_cache *, OVERMAP_LAYERS> levels{};
    const int width = map.getmapsize() * SEEX;
    const int height = map.getmapsize() * SEEY;
    const auto transparent = [&]( const tripoint_bub_ms &pos ) {
        const level_cache *&level = levels[pos.z() + OVERMAP_DEPTH];
        if( !level ) {
            level = &map.get_cache_ref( pos.z() );
        }
        return level->transparent_cache_wo_fields[pos.x()][pos.y()];
    };
    const auto spans_down = []( const ter_t &terrain ) {
        return terrain.has_flag( ter_furn_flag::TFLAG_NO_FLOOR ) ||
               terrain.has_flag( ter_furn_flag::TFLAG_GOES_DOWN );
    };
    ff::flood_fill_visit_10_connected( origin.pos_bub(),
    [&]( const tripoint_bub_ms & loc, int direction ) {
        // The span walker checks ordinary bubble bounds before calling us.
        // Also exclude tiles outside smaller maps used by native logic.
        if( loc.x() >= width || loc.y() >= height ) {
            return false;
        }
        if( direction == 0 ) {
            return transparent( loc ) || map.passable( loc );
        }
        const int upper_z = loc.z() + ( direction == -1 );
        if( upper_z > OVERMAP_HEIGHT ) {
            return false;
        }
        const int chunk_index = ( loc.y() / SEEY ) * MAPSIZE + loc.x() / SEEX;
        vertical_submap &entry = vertical[upper_z + OVERMAP_DEPTH][chunk_index];
        if( !entry.tiles ) {
            const tripoint_bub_ms upper_pos( loc.xy(), upper_z );
            const const_maptile tile = std::as_const( map ).maptile_at( upper_pos );
            entry.tiles = tile.wrapped_submap();
            if( entry.tiles->is_uniform() ) {
                entry.uniform_terrain = &tile.get_ter_t();
            }
        }
        const point_sm_ms inside( loc.x() % SEEX, loc.y() % SEEY );
        const ter_t &terrain = entry.uniform_terrain ? *entry.uniform_terrain :
                               entry.tiles->get_ter( inside ).obj();
        if( terrain.id.is_null() || !spans_down( terrain ) ) {
            return false;
        }
        if( transparent( loc ) ) {
            return true;
        }
        if( terrain.movecost == 0 ) {
            return false;
        }
        // Descending checks the upper terrain and the destination furniture.
        if( direction == -1 ) {
            return map.maptile_at( loc ).get_furn_t().movecost >= 0;
        }
        return entry.tiles->get_furn( inside )->movecost >= 0;
    },
    [this, &map, &occupied, &cell_index]( const tripoint_bub_ms & loc ) {
        if( !occupied[loc.z() + OVERMAP_DEPTH][cell_index( loc )] ) {
            return;
        }
        const auto add_creature = [&]( Creature *creature ) {
            if( !creature ) {
                return;
            }
            const monster *mon = creature->as_monster();
            const npc *person = creature->as_npc();
            // Preserve the concrete death flags as well as the base HP check.
            const bool dead = mon ? mon->is_dead() : person ? person->is_dead() :
                              creature->is_dead_state();
            if( dead ) {
                return;
            }
            if( shared_ptr_fast<Creature> ptr = g->shared_from( *creature ) ) {
                const int n = zone_number_ * zone_tick_;
                creatures_by_zone_and_faction_[n][creature->get_monster_faction()].emplace_back( std::move( ptr ) );
                creature->set_reachable_zone( n );
            }
        };
        if( continuous_projection_ ) {
            const tripoint_abs_ms abs = map.get_abs( loc );
            const auto occupants = projected_monsters.equal_range( abs );
            for( auto it = occupants.first; it != occupants.second; ++it ) {
                add_creature( it->second.get() );
            }
            if( get_avatar().pos_abs() == abs ) {
                add_creature( &get_avatar() );
            }
            for( const shared_ptr_fast<npc> &entry : active_npc ) {
                if( entry->pos_abs() == abs ) {
                    add_creature( entry.get() );
                }
            }
        } else {
            add_creature( this->creature_at<Creature>( loc, true ) );
        }
    } );
    if( zone_number_ == std::numeric_limits<int>::max() ) {
        zone_number_ = 1;
    } else {
        zone_number_++;
    }
}

template<typename T>
const T *creature_tracker::creature_at( const tripoint_bub_ms &p, bool allow_hallucination ) const
{
    return creature_at<T>( get_map().get_abs( p ), allow_hallucination );
}

template<typename T>
const T *creature_tracker::creature_at( const tripoint_abs_ms &p, bool allow_hallucination ) const
{
    return const_cast<creature_tracker *>( this )->creature_at<T>( p, allow_hallucination );
}

template const monster *creature_tracker::creature_at<monster>( const tripoint_bub_ms &,
        bool ) const;
template const monster *creature_tracker::creature_at<monster>( const tripoint_abs_ms &,
        bool ) const;
template monster *creature_tracker::creature_at<monster>( const tripoint_bub_ms &, bool );
template monster *creature_tracker::creature_at<monster>( const tripoint_abs_ms &, bool );
template const npc *creature_tracker::creature_at<npc>( const tripoint_bub_ms &, bool ) const;
template const npc *creature_tracker::creature_at<npc>( const tripoint_abs_ms &, bool ) const;
template npc *creature_tracker::creature_at<npc>( const tripoint_bub_ms &, bool );
template npc *creature_tracker::creature_at<npc>( const tripoint_abs_ms &, bool );
template const avatar *creature_tracker::creature_at<avatar>( const tripoint_bub_ms &, bool ) const;
template const avatar *creature_tracker::creature_at<avatar>( const tripoint_abs_ms &, bool ) const;
template avatar *creature_tracker::creature_at<avatar>( const tripoint_bub_ms &, bool );
template avatar *creature_tracker::creature_at<avatar>( const tripoint_abs_ms &, bool );
template const Character *creature_tracker::creature_at<Character>( const tripoint_bub_ms &,
        bool ) const;
template const Character *creature_tracker::creature_at<Character>( const tripoint_abs_ms &,
        bool ) const;
template Character *creature_tracker::creature_at<Character>( const tripoint_bub_ms &, bool );
template Character *creature_tracker::creature_at<Character>( const tripoint_abs_ms &, bool );
template const Creature *creature_tracker::creature_at<Creature>( const tripoint_bub_ms &,
        bool ) const;
template const Creature *creature_tracker::creature_at<Creature>( const tripoint_abs_ms &,
        bool ) const;
template Creature *creature_tracker::creature_at<Creature>( const tripoint_bub_ms &, bool );
template Creature *creature_tracker::creature_at<Creature>( const tripoint_abs_ms &, bool );
