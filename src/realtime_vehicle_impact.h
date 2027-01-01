#pragma once
#ifndef CATA_SRC_REALTIME_VEHICLE_IMPACT_H
#define CATA_SRC_REALTIME_VEHICLE_IMPACT_H

namespace realtime
{

// A continuous sweep concentrates the impulse on just the first contacting mount.
// Scale part wear only, leaving motion, rider injury and obstacle damage intact.
constexpr int impact_damage( float impulse )
{
    return static_cast<int>( impulse / 3.0f );
}

constexpr int impact_damage( float impulse, float own_mass, float other_mass )
{
    // Both sides start with half the impact. Discount the heavier chassis
    // by half the relative mass difference, at most 50%. Even a very light
    // vehicle can still damage it at speed. Never charge the other side more.
    if( own_mass > other_mass ) {
        impulse *= 0.5f + other_mass / ( own_mass + other_mass );
    }
    return impact_damage( impulse );
}

// Only a fraction of a hard hit propagates beyond the contact point.
// vehicle::damage_all applies the distance falloff and shock absorbers.
constexpr int impact_shock( int damage )
{
    return damage > 100 ? ( damage - 100 ) / 4 : 0;
}

} // namespace realtime

#endif // CATA_SRC_REALTIME_VEHICLE_IMPACT_H
