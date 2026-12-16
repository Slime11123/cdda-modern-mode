#pragma once

#include <optional>
#include <string>
#include <vector>

#include "coordinates.h"

class Character;
class item;
class item_location;

namespace realtime
{
// A full project may already have rolled an empty byproduct group.
enum class craft_roll { unrolled, restored, invalid };
craft_roll load_craft_output( const item &project, std::vector<item> &results,
                              std::vector<item> &byproducts );
void remember_craft_output( item &project, const std::vector<item> &results,
                            const std::vector<item> &byproducts );

// A selection is a snapshot, never a vehicle pointer or a part index.
inline constexpr char craft_tank_prefix[] = "realtime_craft_tank/";
struct craft_tank_choice {
    std::string key;
    std::string label;
    std::string tank;
    std::string liquid;
    int available = 0;
    int capacity = 0;
    int quantity = 0;

    int limit( const std::vector<craft_tank_choice> &choices ) const;
};
std::vector<craft_tank_choice> craft_tank_choices( const Character &who, const item &project );
std::string craft_tank_request( const std::vector<craft_tank_choice> &choices );
bool valid_craft_tank_request( const Character &who, const item &project, const std::string &request );

// One synchronous completion attempt. Neither item references nor reservations
// may survive a world update. A rejected batch remains in its original project.
bool store_craft_liquids( Character &who, const std::vector<const item *> &liquids,
                          const std::string &tank_key = {} );
bool finish_craft( Character &who, item &copy, const std::optional<tripoint_bub_ms> &site,
                   item_location project );
} // namespace realtime
