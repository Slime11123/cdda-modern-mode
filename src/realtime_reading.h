#pragma once
#ifndef CATA_SRC_REALTIME_READING_H
#define CATA_SRC_REALTIME_READING_H

class avatar;
class item_location;

namespace realtime
{
enum class reading_goal { once, next_level, book_limit };
inline constexpr reading_goal study_goals[] = { reading_goal::next_level, reading_goal::book_limit };

// ACT_READ already saves its name, independently of the device charge timer.
inline constexpr char study_to_limit[] = "realtime_read_to_book_limit";
bool start_reading( avatar &who, item_location book, item_location device, reading_goal goal );
const char *study_label( reading_goal goal );
}

#endif
