#pragma once
#ifndef CATA_SRC_FP3D_UDP_PLANTS_H
#define CATA_SRC_FP3D_UDP_PLANTS_H

#include <algorithm>
#include <cmath>
#include <string_view>

#include "fp3d_model_profile.h"

namespace fp3d_models
{
// Furniture with a plant silhouette, even when the game treats it as a barrier.
inline float udp_foliage_height( std::string_view id )
{
    if( id == "f_hedge_short" ) { return .77f; }
    if( id == "f_hedge_tall" ) { return 1.85f; }
    if( id == "f_alien_gasper" ) { return 1.14f; }
    if( id == "f_alien_anemone" ) { return 1.25f; }
    if( id == "f_lotus" ) { return .37f; }
    return 0.f;
}

struct planting {
    float height;
    float width;
    float soil;
};

// Width is the span on a map axis. A diagonal card is sqrt(2) times as wide.
inline planting udp_planting( const fp3d_furniture::model &model )
{
    using fp3d_furniture::kind;
    if( model.shape == kind::gap_pot ) {
        const auto &pot = object_parts( model.shape, model.id );
        return { model.id == "f_indoor_plant_y" ? .53f : .46f, .46f, pot[2].top };
    }
    if( model.shape != kind::planter || model.id == "f_planter" ) { return {}; }
    const float soil = object_parts( model.shape, model.id )[1].top;
    if( model.id == "f_planter_seed" ) { return { 0.f, .72f, soil }; }
    if( model.id == "f_planter_seedling" ) { return { .29f, .20f, soil }; }
    if( model.id == "f_planter_mature" ) { return { .56f, .32f, soil }; }
    if( model.id == "f_planter_harvest" ) { return { .72f, .44f, soil }; }
    if( model.id == "f_planter_unharvested_overgrown" ) { return { .91f, .60f, soil }; }
    return {};
}

// The native unconnected crop still depicts four shoots at different depths.
// Raised beds share the same transparent foreground, without their soil.
inline std::string_view udp_field_crop( std::string_view id )
{
    if( id == "f_plant_seedling" || id == "f_dirtmound_shallow_seedling" ||
        id == "f_dirtmound_pile_seedling" ) { return "f_plant_seedling"; }
    if( id == "f_plant_mature" || id == "f_dirtmound_shallow_mature" ||
        id == "f_dirtmound_pile_mature" ) { return "f_plant_mature"; }
    if( id == "f_plant_harvest" || id == "f_plant_unharvested_overgrown" ||
        id == "f_dirtmound_shallow_harvest" || id == "f_dirtmound_pile_harvest" ) {
        return "f_plant_harvest";
    }
    return {};
}

inline float udp_plant_width( std::string_view id, float height )
{
    if( id == "f_hedge_short" || id == "f_hedge_tall" ) { return 1.f; }
    if( id == "t_grass_long" || id == "t_grass_tall" || id == "f_brambles" ) { return .92f; }
    if( id == "f_lotus" ) { return .39f; }
    return std::clamp( height * .72f, .20f, 3.55f );
}

// Source pixel coordinates of a 32x32 UDP foreground. A group of seedlings
// painted in perspective has several different ground lines. Cut out one
// complete shoot, so neither of the two cards grows roots in mid-air.
inline bool udp_plant_pixel( std::string_view id, int x, int y, const unsigned char *p )
{
    if( id == "f_indoor_plant" || id == "f_indoor_plant_y" ) {
        const bool yellow = id == "f_indoor_plant_y";
        if( y >= 24 ) {
            return y <= ( yellow ? 26 : 25 ) && p[3] >= 145 &&
                   ( p[1] > p[0] || ( x >= 14 && x <= 18 && p[0] == 0 ) );
        }
    }
    if( id == "f_planter_seedling" || id == "f_plant_seedling" ) {
        return x >= 9 && x <= 13 && y <= 12 && p[3] >= 128;
    }
    if( id == "f_planter_mature" || id == "f_plant_mature" ) {
        return x >= ( y < 10 ? 21 : 23 ) && x <= 29 && y <= 17 && p[3] >= 128;
    }
    if( id == "f_plant_harvest" ) { return x >= ( y < 12 ? 22 : 20 ) && p[3] >= 128; }
    if( id == "f_planter_harvest" || id == "f_planter_unharvested_overgrown" ) {
        return x >= ( y < 11 ? 22 : 21 ) && y <= 23 && p[3] >= 128;
    }
    if( id == "f_hedge_tall" || id == "f_hedge_short" ) {
        // The isolated hedge tile has a lighter cap above a dark cut face.
        const int corner = std::max( 0, std::abs( 2 * x - 31 ) - 23 );
        return y >= ( id == "f_hedge_tall" ? 12 : 11 ) + corner / 3 + ( x * 7 % 3 );
    }
    if( id == "t_grass_long" || id == "t_grass_tall" ) {
        // These tiles have opaque ground baked in. Cut a fan of pixel blades
        // in alpha, keeping the actual grass pixels on two unbroken quads.
        if( y >= 30 ) { return false; }
        for( int blade = 0; blade < 11; ++blade ) {
            const int tip = ( blade * 7 + 3 ) % 11 + std::abs( blade - 5 );
            if( y < tip ) { continue; }
            const int stem = 5 + 2 * blade;
            const int lean = blade - 5 + ( blade % 3 ) - 1;
            const int length = 30 - tip;
            const int d = ( x - stem ) * length - lean * ( 30 - y );
            if( std::abs( d ) <= length / 2 + ( y - tip ) * 2 ) { return true; }
        }
        return false;
    }
    return true;
}
} // namespace fp3d_models
#endif
