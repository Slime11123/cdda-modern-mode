#pragma once
#ifndef CATA_SRC_REALTIME_ROBOT_H
#define CATA_SRC_REALTIME_ROBOT_H

class Character;
class creature_tracker;
class map;
class item;
class monster;
class player_activity;

namespace realtime
{
bool can_read_robot_controller( const Character &who, const item &device );
bool robot_mode_target( const monster &bot, const map &here, bool passive );
void set_robot_mode( Character &who, monster &bot, bool passive );
bool start_robot_control( Character &who, monster &robot, const map &here,
                          const creature_tracker &creatures );
bool valid_robot_control( player_activity &job, Character &who, const creature_tracker &creatures );
bool can_service_robot( const Character &who, const monster &robot );
bool start_robot_work( Character &who, monster &robot, bool reprogram, const map &here,
                       const creature_tracker &creatures );
monster *robot_work_target( player_activity &job, const Character &who, const map &here,
                            const creature_tracker &creatures );
void show_robot_menu( Character &who, monster &robot, const map &here, const creature_tracker &creatures );
} // namespace realtime

#endif // CATA_SRC_REALTIME_ROBOT_H
