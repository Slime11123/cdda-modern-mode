#pragma once
#ifndef CATA_SRC_REALTIME_DEVICE_WORK_H
#define CATA_SRC_REALTIME_DEVICE_WORK_H

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>
#include "coordinates.h"
#include "safe_reference.h"

class Character;
class item;
class item_location;
class map;
class player_activity;

namespace realtime
{
struct device_item {
    safe_reference<item> ref;
    int amount;
    bool operator==( const device_item &other ) const {
        return ref && ref.get() == other.ref.get() && amount == other.amount;
    }
};

// Authority-only. Never send reservoir coordinates to the client.
struct station_quote {
    tripoint_abs_ms terminal;
    tripoint_abs_ms pump;
    tripoint_abs_ms tank;
    std::string terrain;
    std::string furniture;
    int number;
    bool diesel;
    int stock;
    int dispensed;
    int price;
    int maximum;
    int refund;
    std::array<std::uint64_t, 3> revisions; // terminal, pump and reservoir
    std::vector<device_item> liquids;
    std::vector<device_item> cards;
    bool operator==( const station_quote &other ) const {
        return terminal == other.terminal && pump == other.pump && tank == other.tank &&
               terrain == other.terrain && furniture == other.furniture &&
               number == other.number && diesel == other.diesel && stock == other.stock &&
               dispensed == other.dispensed && price == other.price && maximum == other.maximum &&
               refund == other.refund && revisions == other.revisions &&
               liquids == other.liquids && cards == other.cards;
    }
};
std::optional<station_quote> quote_fuel( Character &who, map &here, const tripoint_abs_ms &site,
                                        int number );
// Roll only on a committed pump action, never when listing containers.
bool spill_pump_fuel( Character &who, map &here, const tripoint_bub_ms &pump, item &fuel );
bool pay_for_fuel( Character &who, map &here, const station_quote &quote, int liters );
bool start_device_work( Character &who, map &here, const tripoint_bub_ms &site,
                        item_location tool, int selected_pump );
bool valid_device_work( const Character &who, map &here, const player_activity &job );
} // namespace realtime

#endif // CATA_SRC_REALTIME_DEVICE_WORK_H
