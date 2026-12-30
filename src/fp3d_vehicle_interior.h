#pragma once
#ifndef CATA_SRC_FP3D_VEHICLE_INTERIOR_H
#define CATA_SRC_FP3D_VEHICLE_INTERIOR_H

#include <string_view>
#include <vector>

namespace fp3d_vehicle
{
struct vehicle_view;
struct part_view;

// Bounds in the swung panel's own axes. Retain the stationary native
// part index for the interaction even when the leaf is in another tile.
struct door_bounds {
    int index;
    float dx, dz;
    float left, right, near_z, far_z, bottom, top;
};
std::vector<door_bounds> open_door_bounds( const vehicle_view &car );

namespace interior
{
// The snapshot role alone is insufficient. A floor hatch and a storage
// wall are both body parts, and a bench can also have the SEAT flag.
enum class fitting {
    none, tray, trunk, wooden_box, aisle, planks, hatch, locker, bed, bench,
    table, workbench, workshop, kitchen, fridge, freezer, washer, dishwasher
};

inline fitting identify( std::string_view id )
{
    if( id == "cargo_space" ) { return fitting::tray; }
    if( id == "trunk" || id == "trunk_sedan" ) { return fitting::trunk; }
    if( id == "wood box" ) { return fitting::wooden_box; }
    if( id == "aisle" ) { return fitting::aisle; }
    if( id == "wooden_aisle" ) { return fitting::planks; }
    if( id == "trunk_floor" ) { return fitting::hatch; }
    if( id == "stowboard" ) { return fitting::locker; }
    if( id == "bed" ) { return fitting::bed; }
    if( id == "metal_bench" ) { return fitting::bench; }
    if( id == "veh_table" || id == "veh_table_wood" ) { return fitting::table; }
    if( id == "workbench" ) { return fitting::workbench; }
    if( id == "veh_tools_workshop" ) { return fitting::workshop; }
    if( id == "veh_tools_kitchen" ) { return fitting::kitchen; }
    if( id == "minifridge" || id == "big_portable_fridge" ) { return fitting::fridge; }
    if( id == "big_portable_freezer" || id == "chest_minifreezer" ) { return fitting::freezer; }
    if( id == "washing_machine" ) { return fitting::washer; }
    if( id == "dishwasher" ) { return fitting::dishwasher; }
    return fitting::none;
}

struct bounds {
    float width;
    float depth;
    float top;
};

// In local vehicle space, before the same cab-height scale as the shell.
inline bounds dimensions( fitting kind, std::string_view id, bool broken )
{
    switch( kind ) {
        case fitting::tray:
        case fitting::wooden_box:
        case fitting::trunk:
            return { .75f, .75f, broken ? .44f : kind == fitting::trunk ? .52f : .61f };
        case fitting::aisle:
        case fitting::planks:
        case fitting::hatch:
            return { .99f, .86f, broken ? .36f : .38f };
        case fitting::locker:
            return { .88f, .40f, broken ? .58f : 1.22f };
        case fitting::bed:
            return { .96f, .83f, broken ? .49f : .67f };
        case fitting::bench:
            return { .94f, .83f, broken ? .49f : .94f };
        case fitting::table:
        case fitting::workbench:
            return { .87f, .75f, broken ? .49f : .85f };
        case fitting::kitchen:
            return { .86f, .80f, broken ? .55f : 1.06f };
        default:
            return { .86f, .80f, broken ? .55f : id == "big_portable_fridge" ? 1.27f : .94f };
    }
}

bool pick_bounds( const vehicle_view &car, const part_view &part, bounds &size,
                  float &offset_x, float &offset_z );
} // namespace interior
} // namespace fp3d_vehicle

#endif
