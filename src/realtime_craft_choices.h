#pragma once

#include <functional>
#include <memory>
#include <string>
#include <tuple>
#include <vector>

class Character;
class requirement_data;
class uilist;
enum class usage_from : int;

namespace realtime
{
// An attempt must finish (and discard its inventory snapshots) before the menu
// advances the world. Only recipe definitions and value keys survive a prompt.
class craft_choices
{
    public:
        using key = std::tuple<const requirement_data *, usage_from, std::string, int>;
        using options = std::vector<key>;
        static bool run( const Character &actor, const std::function<bool()> &attempt,
                         const std::function<int( uilist & )> &ask );
        static craft_choices *current( const Character &actor );
        int choose( uilist &menu, options rows );
        bool confirm( const key &selected );
        bool complete() const;

    private:
        explicit craft_choices( const Character &actor );
        const Character &actor;
        static thread_local craft_choices *active;
        struct decision {
            options rows;
            int answer;
        };
        std::vector<decision> history;
        size_t cursor = 0;
        std::unique_ptr<uilist> pending;
};
} // namespace realtime
