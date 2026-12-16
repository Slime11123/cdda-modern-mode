#pragma once

class map;
class Character;
class weather_manager;
class time_point;
namespace realtime
{
weather_manager &region_weather( weather_manager &primary );
void sample_weather( map &area, weather_manager &local, const weather_manager &primary );
void region_rain( map &area, int turns );
void player_exposure( Character &body, const time_point &previous );
}
