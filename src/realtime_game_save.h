#pragma once
#ifndef CATA_SRC_REALTIME_GAME_SAVE_H
#define CATA_SRC_REALTIME_GAME_SAVE_H

#include <filesystem>
#include <functional>
#include <iosfwd>
#include <optional>
#include <string>
#include <vector>

class JsonObject;
class worldfactory;
struct WORLD;

namespace realtime
{
struct saved_seat;
bool read_local_seat( const JsonObject &record, saved_seat &seat );
bool save_record_present( const std::filesystem::path &path );
// An explicit quickload must never fall back to another survivor.
std::optional<std::string> startup_character_id( const worldfactory &worlds,
        const std::string &world_name, const std::string &requested = {} );
// Never reuse an existing character's save slot when starting a new life.
std::optional<std::string> new_character_save_id( const WORLD &world, const std::string &name );
// At world discovery, resolve an interrupted solo or multiplayer realtime commit
// before exposing the master, guest roster, or native player archive.
bool recover_multiplayer_save( const std::filesystem::path &world );
bool valid_character_record( const JsonObject &record );
bool valid_master_record( const JsonObject &record );
// Check both records without changing the running game or repairing the archive.
bool can_quickload( const std::filesystem::path &character_file, bool compressed );

// Root records and multiplayer character data share a single save attempt.
// Maps retain their native writers. Staging stays on the destination volume.
class pending_game_save
{
    public:
        pending_game_save( const std::filesystem::path &character_file, bool compressed );
        ~pending_game_save();
        pending_game_save( const pending_game_save & ) = delete;
        pending_game_save &operator=( const pending_game_save & ) = delete;

        using writer = std::function<void( std::ostream & )>;
        bool prepare( const writer &character, const writer &master );
        bool stage_multiplayer( const std::filesystem::path &path, const writer &write );
        bool commit();

    private:
        struct staged_record {
            std::filesystem::path target;
            std::filesystem::path staged;
            std::filesystem::path previous;
            bool existed = false;
        };
        std::vector<staged_record> records;
        std::filesystem::path character_path;
        std::filesystem::path master_path;
        std::filesystem::path directory;
        bool compressed;
        bool ready = false;
        bool keep_backup = false;
};
}

#endif // CATA_SRC_REALTIME_GAME_SAVE_H
