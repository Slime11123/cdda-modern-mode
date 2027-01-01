#pragma once
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "coordinates.h"
#include "type_id.h"

class avatar;
class JsonObject;
class scenario;
enum action_id : int;

namespace fp3d_multiplayer
{
std::vector<matype_id> choose_guest_starting_styles( const avatar &who );
std::string guest_choices( const avatar &who, const std::vector<matype_id> &styles = {} );
std::unique_ptr<avatar> create_guest_avatar( const JsonObject &choices, const tripoint_abs_ms &pos,
        std::string *rejection = nullptr );
struct guest_starting_mission_notices {
    bool needs_world_start = false;
    std::vector<std::string> missing_sites;
};
// Only new admissions call this. If any missions are added, the publisher
// must durably save both the world mission registry and the guest avatar.
bool publish_guest_starting_missions( avatar &who, const scenario &start,
                                      const std::function<bool( bool added )> &publish,
                                      guest_starting_mission_notices &notices );
enum class guest_escape { ignore, dismiss_overlay, cancelled_work, open_menu };
guest_escape route_guest_escape( bool unavailable, bool overlay,
                                 const std::function<bool()> &cancel_work );
// ACTION_MAIN_MENU is the explicit Leave Multiplayer choice.
action_id guest_main_menu();
bool guest_outfit();
bool finish_guest( avatar &who, bool selected_outfit,
                   const std::optional<std::vector<matype_id>> &choices );
}
