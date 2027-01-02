#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace fp3d_net
{
// Every datagram is self contained. No application object is created by a motion row.
constexpr size_t datagram_limit = 1200;
constexpr size_t fast_limit = 1060;
enum class fast_kind : std::uint8_t { pulse, input, players, actors, vehicles };
struct fast_message {
    fast_kind type = fast_kind::pulse;
    std::uint64_t tick = 0;
    std::string bytes;
};

struct held_motion {
    std::uint64_t sequence = 0;
    std::uint64_t version = 0;
    int x = 0;
    int y = 0;
    int stance = 0;
    bool brake = false;
    double camera = 0;
    bool auto_melee = false;
};
struct motion {
    std::uint64_t id = 0;
    double x = 0, y = 0;
    int z = 0;
    bool left = false;
    int posture = 0;
    double heading = 0;
    double vx = 0, vy = 0;
    int pivot_x = 0, pivot_y = 0;
};
struct motion_batch {
    std::uint64_t ack = 0;
    std::uint64_t version = 0;
    std::vector<motion> rows;
};

std::string encode_input( const held_motion &in );
std::optional<held_motion> decode_input( std::string_view data );
std::string encode_motion( fast_kind type, const motion_batch &batch );
std::optional<motion_batch> decode_motion( fast_kind type, std::string_view data );
}
