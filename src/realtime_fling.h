#pragma once
#ifndef CATA_SRC_REALTIME_FLING_H
#define CATA_SRC_REALTIME_FLING_H

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <functional>
#include <map>
#include <utility>

#include "coordinates.h"

class Creature;

namespace realtime
{
// Motion is owned by the authority. Only the visual lift is sent to viewers.
// Keep ordinary floor coordinates for collisions, visibility and map shifts.
struct fling_path {
    double distance;
    double elapsed = 0;
    bool ground = false;

    double advance( std::chrono::milliseconds dt ) {
        // Fast launch, then decelerate slightly. Limit diagonal strides to the
        // existing interpolation window (0.85 tiles per 50 ms tick).
        elapsed += dt.count();
        if( ground ) {
            // A brief take-up phase, then accelerating traction along the floor.
            const double t = std::clamp( ( elapsed - 100 ) / ( 110 + 115 * distance ), 0.0, 1.0 );
            return t * t;
        }
        const double t = std::min( 1.0, elapsed / ( 120 + 100 * distance ) );
        return t * ( 1.18 - .18 * t );
    }
    float lift() const {
        if( ground ) {
            return 0;
        }
        const double t = std::min( 1.0, elapsed / ( 120 + 100 * distance ) );
        return static_cast<float>( std::min( 1.12, .16 * distance ) * 4 * t * ( 1 - t ) );
    }
};

class fling_queue
{
    public:
        using resolve = std::function<bool( Creature &, double )>;
    private:
        struct flight {
            tripoint_abs_ms tile;
            fling_path path;
            resolve move;
            std::uint64_t tick;
            bool ground_anchor = false;
        };
        std::map<std::uint64_t, flight> flights;
        std::uint64_t tick = 0;
        inline static thread_local fling_queue *current = nullptr;
        fling_queue *previous = current;
    public:
        fling_queue() {
            current = this;
        }
        fling_queue( const fling_queue & ) = delete;
        ~fling_queue() {
            current = previous;
        }
        static fling_queue *active() {
            return current;
        }
        void begin_step() {
            for( auto it = flights.begin(); it != flights.end(); ) {
                if( it->second.tick < tick ) {
                    it = flights.erase( it );
                } else {
                    ++it;
                }
            }
            ++tick;
        }
        void launch( std::uint64_t id, tripoint_abs_ms tile, int range, resolve move ) {
            flights.insert_or_assign( id, flight{ tile, { double( range ) }, std::move( move ), tick } );
        }
        bool launch_ground( std::uint64_t id, tripoint_abs_ms tile, double range, resolve move,
                            bool ground_anchor = false ) {
            // Never replace an existing fling or let a second attacker apply
            // another displacement to the same victim during this motion.
            return flights.try_emplace( id, flight{ tile, { range, 0, true },
                                                    std::move( move ), tick, ground_anchor } ).second;
        }
        bool move_ground_anchor( std::uint64_t id, const tripoint_abs_ms &old_tile,
                                 const tripoint_abs_ms &next_tile ) {
            const auto it = flights.find( id );
            if( it == flights.end() || !it->second.ground_anchor || it->second.tile != old_tile ) {
                return false;
            }
            it->second.tile = next_tile;
            return true;
        }
        bool advance( std::uint64_t id, Creature &who, const tripoint_abs_ms &tile,
                      std::chrono::milliseconds dt );
        bool contains( std::uint64_t id ) const {
            return flights.count( id ) != 0;
        }
        static bool moves_on_ground( std::uint64_t id ) {
            if( current && id ) {
                const auto it = current->flights.find( id );
                return it != current->flights.end() && it->second.path.ground;
            }
            return false;
        }
        static float height( std::uint64_t id ) {
            if( current && id ) {
                const auto it = current->flights.find( id );
                if( it != current->flights.end() ) {
                    return it->second.path.lift();
                }
            }
            return 0;
        }
};
} // namespace realtime
#endif
