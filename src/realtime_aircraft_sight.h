#pragma once

#include <memory>

#include "coordinates.h"
#include "mdarray.h"

class avatar;
class map;
class vehicle;

namespace realtime
{
// An observer's optical projection only. Never move the collision parts or
// change the shared terrain, lighting, vehicle or pathfinding caches.
class aircraft_sight
{
    public:
        static std::unique_ptr<aircraft_sight> project( const map &area, const avatar &viewer );
        static const aircraft_sight *at( const map &area, const tripoint_bub_ms &origin ) {
            return current && current->area == &area && current->eye == origin ? current : nullptr;
        }
        ~aircraft_sight() {
            current = previous;
        }
        aircraft_sight( const aircraft_sight & ) = delete;
        aircraft_sight &operator=( const aircraft_sight & ) = delete;

        cata::mdarray<float, point_bub_ms> transparency;
        cata::mdarray<bool, point_bub_ms> floor;
        cata::mdarray<bool, point_bub_ms> roof{};
        bool blocks_vertical( const tripoint_bub_ms &p ) const;

    private:
        aircraft_sight( const map &here, const avatar &viewer, const vehicle &car, int seat );
        static inline thread_local const aircraft_sight *current = nullptr;
        const aircraft_sight *previous = current;
        const map *area;
        const vehicle *plane;
        tripoint_bub_ms eye;
};
} // namespace realtime
