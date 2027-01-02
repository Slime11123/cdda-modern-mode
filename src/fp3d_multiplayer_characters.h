#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "realtime_saved_seat.h"

class avatar;
namespace fp3d_inventory
{
struct hotbar;
}
class cata_path;
namespace realtime
{
class pending_game_save;
struct guest_work_checkpoint;
}

namespace fp3d_multiplayer
{
struct character_record {
    std::string world;
    std::string owner;
    std::string id;
    int native_id = 0;
    bool host = false;
    std::string nickname;
    std::string name;
    std::string profession;
    double x = 0;
    double y = 0;
    int z = 0;
    double heading = 0;
    std::int64_t last_played = 0;
    bool awaiting_respawn = false;
    std::optional<realtime::saved_seat> seat;
};

// Only pass the authenticated peer identity, never an owner supplied in a character request.
std::vector<character_record> guest_characters( const cata_path &world_dir,
        const std::string &world, const std::string &owner );
std::optional<character_record> guest_character( const cata_path &world_dir,
        const std::string &world, const std::string &owner, const std::string &id );
bool delete_guest_character( const cata_path &world_dir, const std::string &world,
                             const std::string &owner, const std::string &id );
bool store_character( const cata_path &world_dir, character_record &record,
                      const avatar *guest = nullptr, const std::string &scenario_name = {},
                      fp3d_inventory::hotbar *bar = nullptr,
                      realtime::pending_game_save *pending = nullptr,
                      const realtime::guest_work_checkpoint *work = nullptr,
                      std::string *snapshot = nullptr );
bool restore_guest( const cata_path &dir, const character_record &record, avatar &guest,
                    std::string &scenario_name, fp3d_inventory::hotbar *bar = nullptr,
                    realtime::guest_work_checkpoint *work = nullptr,
                    const std::string *snapshot = nullptr );
bool save_host_character( const cata_path &world_dir, const avatar &who, double heading,
                          realtime::pending_game_save *pending = nullptr );
}
