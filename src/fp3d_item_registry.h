#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>

#include "cata_path.h"
#include "safe_reference.h"

class Character;
class item;
class submap;

namespace realtime
{
class native_player_simulation;

// Saved claims share the native entity counter. Keeping a separate weak index
// avoids adding every inactive object to the simulation's per-tick snapshots.
class room_item_index
{
    public:
        explicit room_item_index( native_player_simulation &owner ) : owner( owner ) {}
        bool open( const cata_path &directory, const std::string &world_id );
        static bool read_floor( const cata_path &directory, const std::string &world_id,
                                std::uint64_t &floor );
        bool identify( submap &area );
        bool identify( item &root );
        bool identify( Character &carrier );
        void prune();
        item *find( std::uint64_t id ) const;
    private:
        native_player_simulation &owner;
        cata_path path;
        std::string world;
        std::uint64_t next = 0;
        std::uint64_t through = 0;
        std::unordered_map<std::uint64_t, safe_reference<item>> claims;
        bool reserve( std::uint64_t floor );
        bool claim( item &object );
};
}
