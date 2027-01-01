#pragma once

#include <unordered_map>
#include <unordered_set>

#include "point.h"

class avatar;
class map;

namespace realtime
{
// A sprite capture sees the moving cabin in mount coordinates, and the
// rest of the world on the map grid. Never mutate a shared visibility cache.
class cabin_sight
{
    public:
        cabin_sight( const map &area, const avatar &viewer );
        ~cabin_sight() {
            current = previous;
        }
        cabin_sight( const cabin_sight & ) = delete;
        cabin_sight &operator=( const cabin_sight & ) = delete;
        static const cabin_sight *at( const map &here, const avatar *observer ) {
            return current && current->area == &here && current->viewer == observer ? current : nullptr;
        }
        bool clear( double dx, double dy ) const;
        float transmission( int x, int y, float native ) const;

    private:
        static inline thread_local const cabin_sight *current = nullptr;
        const cabin_sight *previous = current;
        const map *area;
        const avatar *viewer;
        double eye_x = 0;
        double eye_y = 0;
        double c = 1;
        double s = 0;
        std::unordered_set<point> opaque;
        std::unordered_map<point, float> underlying;
};
} // namespace realtime
