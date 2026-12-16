#include "realtime_workbench.h"

#include "character.h"
#include "iexamine.h"
#include "item.h"
#include "item_location.h"
#include "map.h"
#include "mapdata.h"
#include "player_activity.h"
#include "realtime_door_activity.h"
#include "realtime_item_work.h"
#include "realtime_sight.h"
#include "realtime_vehicle.h"
#include "recipe.h"
#include "veh_type.h"
#include "vehicle.h"
#include "vehicle_selector.h"
#include "vpart_position.h"

namespace realtime
{
std::string workbench_key( const Character &who, map &here, const tripoint_bub_ms &tile,
                           const vpart_reference *expected )
{
    if( who.is_dead_state() || who.in_sleep_state() || who.controlling_vehicle ||
        !here.inbounds( tile ) || tile.z() != who.posz() ||
        square_dist( tile, who.pos_bub( here ) ) > 1 ) {
        return {};
    }
    const auto site = here.get_abs( tile );
    if( const auto at = here.veh_at( tile ) ) {
        const auto part = at->avail_part_with_feature( "WORKBENCH" );
        if( !part || ( expected && ( &expected->vehicle() != &part->vehicle() ||
                                     expected->part_index() != part->part_index() ) ) ) {
            return {};
        }
        vehicle &car = part->vehicle();
        if( !car.realtime_entity_id || car.is_locked || !car.is_owned_by( who, true ) ||
            part->part().is_cleaner_on() || ( !part->part().realtime_part_id &&
                    !ensure_part_identity( car, part->part_index() ) ) ||
            ( vehicle_in_motion( car ) && ( !who.in_vehicle || passenger_vehicle( here, who ) != &car ) ) ||
            !sees_interaction_tile( who, here, tile ) ) {
            return {};
        }
        return site.to_string() + "/vehicle/" + std::to_string( car.realtime_entity_id ) +
               "/" + std::to_string( part->part().realtime_part_id ) + "/" +
               part->part().info().id.str() + "/" + car.get_owner().str();
    }
    if( expected || !here.furn( tile )->has_examine( iexamine::workbench ) ||
        !can_reach_door( who, here, site ) ) {
        return {};
    }
    return site.to_string() + "/fixture/" + storage_fixture_key( here, tile );
}

bool workbench_project( const Character &who, map &here, const tripoint_bub_ms &tile,
                        const item_location &project )
{
    if( !project || !project->is_craft() || project.pos_bub( here ) != tile ||
        !project->is_owned_by( who, true ) ) {
        return false;
    }
    if( const auto *cursor = project.veh_cursor() ) {
        const auto part = here.veh_at( tile ).avail_part_with_feature( "WORKBENCH" );
        return part && &part->vehicle() == &cursor->veh &&
               static_cast<int>( part->part_index() ) == cursor->part;
    }
    return project.where() == item_location::type::map && !here.veh_at( tile ) &&
           here.furn( tile )->has_examine( iexamine::workbench );
}

bool bind_craft_bench( const Character &who, map &here, player_activity &job )
{
    if( job.targets.size() != 1 || !job.targets.front() ) {
        return false;
    }
    const auto &project = job.targets.front();
    const auto tile = project.pos_bub( here );
    if( !here.inbounds( tile ) ) {
        return false;
    }
    if( ( project.where() != item_location::type::map ||
          !here.furn( tile )->has_examine( iexamine::workbench ) ) &&
        ( project.where() != item_location::type::vehicle ||
          !here.veh_at( tile ).part_with_feature( "WORKBENCH", false ) ) ) {
        return true;
    }
    if( !workbench_project( who, here, tile, project ) ) {
        return false;
    }
    const auto source = container_work_site( who, project );
    if( source.empty() ) {
        return false;
    }
    job.str_values = { "realtime_workbench", source, project->get_making().ident().str() };
    return true;
}

bool valid_craft_bench( const Character &who, map &here, const player_activity &job )
{
    if( job.str_values.empty() || job.str_values[0] != "realtime_workbench" ) {
        return true;
    }
    if( job.str_values.size() != 3 || job.targets.size() != 1 || !job.targets.front() ||
        who.controlling_vehicle || who.is_dead_state() || who.in_sleep_state() ) {
        return false;
    }
    const auto &project = job.targets.front();
    const auto tile = project.pos_bub( here );
    if( !here.inbounds( tile ) || !workbench_project( who, here, tile, project ) ||
        project->get_making().ident().str() != job.str_values[2] ) {
        return false;
    }
    if( const auto *cursor = project.veh_cursor(); cursor && cursor->veh.is_locked ) {
        return false;
    }
    return !job.str_values[1].empty() && container_work_site( who, project ) == job.str_values[1];
}
} // namespace realtime
