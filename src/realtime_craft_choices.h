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
        struct playback {
            private:
                friend class craft_choices;
                struct decision {
                    options rows;
                    int answer;
                };
                std::vector<decision> history;
        };
        enum class result { rejected, prompt, started };
        // A network prompt suspends only the value history. A new step creates
        // a new draft against current world state rather than resuming a stack.
        static result step( const Character &actor, playback &history,
                            const std::function<bool()> &attempt, std::unique_ptr<uilist> &prompt );
        static bool answer( playback &history, int row );
        static bool run( const Character &actor, const std::function<bool()> &attempt,
                         const std::function<int( uilist & )> &ask );
        static craft_choices *current( const Character &actor );
        int choose( uilist &menu, options rows );
        bool confirm( const key &selected );
        bool complete() const;

    private:
        craft_choices( const Character &actor, playback &history );
        const Character &actor;
        std::vector<playback::decision> &history;
        static thread_local craft_choices *active;
        size_t cursor = 0;
        std::unique_ptr<uilist> pending;
};
} // namespace realtime
