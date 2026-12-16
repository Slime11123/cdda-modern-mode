#pragma once
#include <memory>
#include <string>

#include "coordinates.h"

class avatar;
class JsonObject;

namespace fp3d_multiplayer
{
std::string guest_choices( const avatar &who );
std::unique_ptr<avatar> create_guest_avatar( const JsonObject &choices, const tripoint_abs_ms &pos );
bool guest_outfit();
bool finish_guest( avatar &who, bool selected_outfit );
}
