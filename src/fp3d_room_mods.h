#pragma once

#include <chrono>
#include <cstddef>
#include <map>
#include <string>
#include <vector>

class JsonObject;
struct WORLD;

namespace fp3d_multiplayer::room_mods
{
struct entry {
    std::string id;
    std::string name;
    std::string digest;
    size_t size = 0;
    std::string bytes;
};

// An offer belongs to one running host world. Remote requests never supply paths.
class catalog
{
    public:
        std::string reply( const WORLD &world, const std::string &world_id,
                           const std::string &request );
    private:
        std::map<std::string, entry> offered;
        size_t cached = 0;
};

enum class stage { none, checking, offered, downloading, failed };
class download
{
    public:
        void inspect( const JsonObject &offer );
        void start();
        void cancel();
        void tick( const std::string &connection, const std::string &world );
        void receive( const std::string &reply );
        stage state() const {
            return status;
        }
        const std::vector<entry> &list() const {
            return needed;
        }
        const std::string &error() const {
            return failure;
        }
        size_t total() const {
            return expected;
        }
        size_t progress() const {
            return received;
        }
    private:
        void fail( const std::string &reason );
        void install();
        stage status = stage::none;
        std::vector<entry> needed;
        std::string pending;
        std::string failure;
        size_t current = 0;
        size_t received = 0;
        size_t expected = 0;
        std::chrono::steady_clock::time_point deadline{};
};
} // namespace fp3d_multiplayer::room_mods
