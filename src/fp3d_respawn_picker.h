#pragma once
#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace cataimgui
{
class window;
}

namespace fp3d_multiplayer
{
void queue_lobby_return();
bool take_lobby_return();
using respawn_targets = std::vector<std::pair<std::uint64_t, std::string>>;
enum class respawn_role { solo, host, guest };
struct respawn_choice {
    bool leave = false;
    std::uint64_t endpoint = 0; // Zero selects the saved world origin.
    bool new_character = false;
};

struct respawn_picker {
    respawn_targets displayed;
    std::shared_ptr<cataimgui::window> panel;
    std::chrono::steady_clock::time_point waiting_until{};
    std::uint64_t replies = 0;
    bool nearby = false;
    bool unavailable = false;
    std::optional<respawn_choice> poll( const respawn_targets &players, bool failed,
                                       respawn_role role, bool fallback_start );
};
}
