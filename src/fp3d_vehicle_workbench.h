#pragma once
#ifndef CATA_SRC_FP3D_VEHICLE_WORKBENCH_H
#define CATA_SRC_FP3D_VEHICLE_WORKBENCH_H

#include <functional>
#include <map>
#include <string>
#include <vector>
#include "point.h"
#include "sdl_wrappers.h"

class vehicle;
class map;

struct workbench_part {
    int index;
    point mount;
    std::string type;
    std::string variant;
    int hp;
    bool broken;
    bool open;
    int site_x = 0;
    int site_y = 0;
    std::string label = {};
    std::string detail = {};
    bool leaking = false;
};

struct vehicle_workbench {
    std::vector<workbench_part> parts;
    point cursor = point::zero;
    int selected = -1;
    std::string action;
    std::string summary;
    bool reveal = true;
    std::map<std::string, SDL_Texture_Ptr> icons;
    unsigned revision = 0;

    void read_vehicle( map &here, const vehicle &car );
    // Callbacks only request an action. Native loops or the server validate it.
    void draw( float height, bool allow_empty,
               const std::function<void( point, int )> &select,
               const std::function<void( int )> &actions );
};

#endif
