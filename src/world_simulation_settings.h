#pragma once
#ifndef CATA_SRC_WORLD_SIMULATION_SETTINGS_H
#define CATA_SRC_WORLD_SIMULATION_SETTINGS_H

enum class world_simulation_mode {
    classic,
    modern_realtime
};

struct world_simulation_settings {
    static constexpr int minutes_per_game_day = 24 * 60;
    static constexpr int default_day_minutes = 50;
    static constexpr int min_day_minutes = 1;
    static constexpr int max_day_minutes = 1440;
    static constexpr int default_interaction_rate = 10;
    static constexpr int max_interaction_rate = 100;

    world_simulation_mode mode = world_simulation_mode::classic;
    int day_minutes = default_day_minutes;
    bool keep_inventory_on_death = false;
    int interaction_rate = default_interaction_rate;
};

namespace realtime
{
int interaction_rate();
}

bool modern_realtime_preview_available();

#endif // CATA_SRC_WORLD_SIMULATION_SETTINGS_H
