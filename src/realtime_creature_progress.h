#pragma once
#ifndef CATA_SRC_REALTIME_CREATURE_PROGRESS_H
#define CATA_SRC_REALTIME_CREATURE_PROGRESS_H

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>

#include "realtime_monster_motion.h"

class Creature;
class monster;
class mattack_actor;
struct mtype;

namespace realtime::creature_progress
{
// Observe only the actor making this decision. Reactions by other creatures
// and turn-based actions must not start a recovery bar.
class decision
{
    private:
        static inline thread_local decision *current = nullptr;
        decision *previous = current;
        const Creature *actor;
        bool performed = false;
        Creature *pending = nullptr;
        std::optional<monster_bash> obstacle;
        const std::string *candidate = nullptr;
        std::string special;
        std::string released;
        const mtype *released_type = nullptr;

    public:
        explicit decision( const Creature &who ) : actor( &who ) {
            current = this;
        }
        decision( const decision & ) = delete;
        decision &operator=( const decision & ) = delete;
        ~decision() {
            current = previous;
        }
        static void record( const Creature &who ) {
            if( current && current->actor == &who ) {
                current->performed = true;
            }
        }
        static bool prepare_bash( const Creature &who, const monster_bash &strike ) {
            if( !current || current->actor != &who || current->performed || current->pending ) {
                return false;
            }
            current->obstacle = strike;
            current->performed = true;
            return true;
        }
        const std::optional<monster_bash> &bash() const {
            return obstacle;
        }
        static bool prepare( const Creature &who, Creature &target ) {
            if( !current || current->actor != &who || current->performed ) {
                return false;
            }
            current->pending = &target;
            return true;
        }
        // Only a native special dispatched by the realtime scheduler may defer.
        // Scripted attacks, reactions and ordinary turn-based calls stay synchronous.
        static bool invoke( monster &who, const std::string &key, const mattack_actor &attack );
        static bool prepare_special( monster &who, Creature *target, int cost );
        static bool resolve_special( monster &who, Creature &victim, const std::string &key );
        static bool deferred( const Creature &who ) {
            return current && current->actor == &who && !current->special.empty();
        }
        const std::string &special_id() const {
            return special;
        }
        static void release( const Creature &who ) {
            if( current && current->actor == &who && current->candidate ) {
                current->released = *current->candidate;
            }
        }
        const mtype *release_source() const {
            return released_type;
        }
        const std::string &released_id() const {
            return released;
        }
        Creature *target() const {
            return pending;
        }
        bool completed() const {
            return performed;
        }
};

struct sample {
    std::chrono::milliseconds started{};
    std::chrono::milliseconds ready{};
    float fraction = 0;
    bool windup = false;
    int attack_style = -1;
};
extern thread_local std::unordered_map<std::uint64_t, sample> actions;

inline void cooldown( std::uint64_t id, std::chrono::milliseconds now,
                      std::chrono::milliseconds ready, int attack_style = -1 )
{
    if( id && ready > now ) {
        actions[id] = { now, ready, 0.f, false, attack_style };
    }
}

// A scheduler deadline alone (waiting, pathfinding, walking) cannot create a bar.
inline void begin_step( std::chrono::milliseconds now )
{
    for( auto it = actions.begin(); it != actions.end(); ) {
        sample &s = it->second;
        if( now >= s.ready || now < s.started ) {
            it = actions.erase( it );
        } else {
            s.fraction = static_cast<float>( ( now - s.started ).count() ) /
                         ( s.ready - s.started ).count();
            ++it;
        }
    }
}

inline bool winding_up( std::uint64_t id )
{
    const auto found = actions.find( id );
    return found != actions.end() && found->second.windup;
}

inline std::optional<float> get( std::uint64_t id )
{
    const auto found = actions.find( id );
    if( found == actions.end() ) {
        return std::nullopt;
    }
    return found->second.fraction;
}
}
#endif
