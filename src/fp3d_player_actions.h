#pragma once
#ifndef CATA_SRC_FP3D_PLAYER_ACTIONS_H
#define CATA_SRC_FP3D_PLAYER_ACTIONS_H

#include <array>
#include <string_view>

namespace fp3d_player_model
{
enum class player_action : unsigned { idle, walk, run, crouch_idle, crouch_walk, death, count };
inline constexpr std::array<std::string_view, static_cast<unsigned>( player_action::count )>
player_action_names{ "Idle", "Walk", "Run", "Crouch Idle", "Crouch Walk", "Death" };

enum class activity_action : unsigned {
    swim, tread_water, driving, seated, melee, aim, fire, reload, hit,
    kneel_down, kneeling_work, stand_from_kneel, talk, pick_up_high, door_interact,
    harvest, plant, water, chop_tree, lie_down, get_up, eat, drink, think, search,
    standing_work, build, sleep, light_exercise, moderate_exercise, active_exercise,
    hard_exercise, listen, pick_up_low, nod_yes, unarmed_punch,
    throw_item, put_down_low, put_down_high, equip, unequip, wield,
    read, bandage, lockpick, fish, start_fire, wash, pry,
    melee_stab, melee_blunt, melee_thrust,
    sidearm_idle, long_idle, long_fire, long_reload, long_aim, bow_aim, bow_release, bow_ready, bow_low,
    crossbow_reload, count
};

enum class activity_mask { full_body, upper_body };

struct activity_clip_definition {
    std::string_view name;
    bool loops;
    activity_mask mask = activity_mask::full_body;
};

inline constexpr std::array<activity_clip_definition, static_cast<unsigned>( activity_action::count )>
activity_clips{ {
    { "Swim", true }, { "Tread Water", true }, { "Driving", true }, { "Seated", true },
    { "Melee", false, activity_mask::upper_body }, { "Aim", true, activity_mask::upper_body },
    { "Fire", false, activity_mask::upper_body }, { "Reload", false, activity_mask::upper_body },
    { "Hit", false, activity_mask::upper_body },
    { "Kneel Down", false }, { "Kneeling Work", true }, { "Stand From Kneel", false },
    { "Talk", true, activity_mask::upper_body }, { "Pick Up High", false, activity_mask::upper_body },
    { "Door Interact", false, activity_mask::upper_body },
    { "Harvest", true }, { "Plant", true }, { "Water", true }, { "Chop Tree", true },
    { "Lie Down", false }, { "Get Up", false }, { "Eat", false, activity_mask::upper_body },
    { "Drink", false, activity_mask::upper_body }, { "Think", true, activity_mask::upper_body },
    { "Search", true }, { "Standing Work", true, activity_mask::upper_body }, { "Build", true },
    { "Sleep", true }, { "Light Exercise", true },
    { "Moderate Exercise", true }, { "Active Exercise", true }, { "Hard Exercise", true },
    { "Listen", true, activity_mask::upper_body }, { "Pick Up Low", false },
    { "Yes", false, activity_mask::upper_body }, { "Unarmed Punch", false, activity_mask::upper_body },
    { "Throw Item", false, activity_mask::upper_body },
    { "Put Down Low", false },
    { "Put Down High", false, activity_mask::upper_body },
    { "Equip", false, activity_mask::upper_body },
    { "Unequip", false, activity_mask::upper_body },
    { "Wield", false, activity_mask::upper_body },
    { "Read", true, activity_mask::upper_body },
    { "Bandage", true, activity_mask::upper_body },
    { "Lockpick", true, activity_mask::upper_body },
    { "Fish", true, activity_mask::upper_body },
    { "Start Fire", true },
    { "Wash", true, activity_mask::upper_body },
    { "Pry", true, activity_mask::upper_body },
    { "Melee Stab", false, activity_mask::upper_body },
    { "Melee Blunt", false, activity_mask::upper_body },
    { "Melee Thrust", false, activity_mask::upper_body },
    { "Sidearm Idle", true, activity_mask::upper_body },
    { "Long Idle", true, activity_mask::upper_body },
    { "Long Fire", false, activity_mask::upper_body },
    { "Long Reload", false, activity_mask::upper_body },
    { "Long Aim", true, activity_mask::upper_body },
    { "Bow Aim", true, activity_mask::upper_body },
    { "Bow Release", false, activity_mask::upper_body },
    { "Bow Ready", false, activity_mask::upper_body },
    { "Bow Low", true, activity_mask::upper_body },
    { "Crossbow Reload", false, activity_mask::upper_body }
} };

struct animation_sample {
    player_action action = player_action::idle;
    float time = 0.f;
};
} // namespace fp3d_player_model

#endif // CATA_SRC_FP3D_PLAYER_ACTIONS_H
