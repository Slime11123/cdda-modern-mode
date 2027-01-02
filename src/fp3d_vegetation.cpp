#include "fp3d_vegetation.h"

#if defined(TILES) && defined(ENABLE_FP3D)
#include <cmath>

#include "fp3d_pixel_effects.h"
#include "mapdata.h"
#include "options.h"

namespace fp3d_vegetation
{
static constexpr double tau = 6.283185307179586;

void wind::update( uint64_t now, int mph, bool visible )
{
    const uint64_t elapsed = now >= last ? now - last : 0;
    last = now;
    if( !visible || mph <= 0 || !get_option<bool>( "FP3D_2D_VEGETATION" ) ||
        !get_option<bool>( "ANIMATIONS" ) ) {
        strength = 0.f;
        return;
    }
    // Integrate the rate so a change of weather never retimes the entire session.
    const float power = mph / ( mph + 24.f );
    if( active() ) {
        phase = std::fmod( phase + elapsed * .001 * tau * ( .20 + 1.70 * power ), tau );
    }
    // Half the travel, capped at 5% of one tile even for tall trees.
    strength = .018f + .032f * power;
}

pose wind::sample( const map_data_common_t &plant, const std::string &id, point_abs_ms pos ) const
{
    if( !active() ) {
        return {};
    }
    using flag = ter_furn_flag;
    pose result;
    if( id == "t_grass_long" || id == "t_grass_tall" ) {
        // Only blades that extend above the ground tile can bend.
        result.ground_cover = true;
    } else if( id.compare( 0, 7, "t_grass" ) == 0 ) {
        return {};
    } else if( plant.has_flag( flag::TFLAG_TREE ) || plant.has_flag( flag::TFLAG_YOUNG ) ||
               id.compare( 0, 9, "t_treetop" ) == 0 || id == "f_decorative_tree" ) {
        if( id.find( "dead" ) != std::string::npos || id == "t_vitrified_tree" ) {
            return {};
        }
        result.tree = true;
    } else if( plant.has_flag( flag::TFLAG_PLANT ) ) {
        if( !plant.has_flag( flag::TFLAG_GROWTH_SEEDLING ) &&
            !plant.has_flag( flag::TFLAG_GROWTH_MATURE ) &&
            !plant.has_flag( flag::TFLAG_GROWTH_HARVEST ) &&
            !plant.has_flag( flag::TFLAG_GROWTH_OVERGROWN ) ) {
            return {}; // Unsprouted seeds.
        }
        if( id.compare( 0, 10, "f_planter_" ) == 0 || id.compare( 0, 12, "f_dirtmound_" ) == 0 ) {
            result.base = .45f;
        }
    } else if( plant.has_flag( flag::TFLAG_SHRUB ) || plant.has_flag( flag::TFLAG_FLOWER ) ) {
        if( id == "f_lilypad" || id == "t_vitrified_bush" || id == "f_vitrified_flower" ) {
            return {};
        }
    } else if( id != "f_cattails" && id != "f_brambles" &&
               id != "f_datura" && id != "f_flower_marloss" && id != "t_bamboo" &&
               id != "t_bamboo_long" && id != "t_bamboo_tall" ) {
        return {};
    }

    // Give each plant a stable phase without moving the center of its swing.
    const uint32_t seed = fp3d_pixel_effects::mix( uint32_t( pos.x() ) * 73856093u ^
                          uint32_t( pos.y() ) * 19349663u );
    result.animated = true;
    result.bend = strength * std::sin( phase + ( seed & 65535 ) * ( tau / 65536 ) );
    return result;
}
} // namespace fp3d_vegetation
#endif
