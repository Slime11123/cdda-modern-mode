#pragma once
#ifndef CATA_SRC_REALTIME_VENDING_H
#define CATA_SRC_REALTIME_VENDING_H

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

#include "item.h"
#include "realtime_device_work.h"

namespace realtime
{
// The UI reads a stable copy. A sale always transfers the actual current stock.
class vending_session
{
    public:
        static std::optional<vending_session> open( Character &who, map &here,
                const tripoint_abs_ms &site );
        bool available() const;
        bool buy( size_t index );
        int money() const;
        const item &preview( size_t index ) const {
            return goods.at( index ).display;
        }
        size_t size() const {
            return goods.size();
        }
    private:
        struct offer {
            safe_reference<item> source;
            item display;
            int price;
        };
        vending_session( Character &who, map &here, const tripoint_abs_ms &site );
        Character &customer;
        map &area;
        tripoint_abs_ms location;
        std::string fixture;
        bool networked;
        int bank;
        bool used = false;
        std::vector<device_item> cards;
        std::vector<offer> goods;
};
} // namespace realtime

#endif // CATA_SRC_REALTIME_VENDING_H
