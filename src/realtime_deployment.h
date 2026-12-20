#pragma once

#include <optional>
#include <string>

#include "coordinates.h"

class Character;
class item_location;
class map;

namespace realtime
{
// Number of storeys requiring confirmation, or zero for a normal deployment.
int deployment_fall( map &here, const tripoint_bub_ms &target );
bool deployment_needs_heading( const item_location &source );
bool deploy_selected( Character &who, map &here, item_location source,
                      const std::string &method, const tripoint_bub_ms &target,
                      int confirmed_fall, std::optional<int> heading, std::string &feedback );
}
