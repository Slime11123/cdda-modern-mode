#pragma once
#ifndef CATA_SRC_IUSE_SOFTWARE_H
#define CATA_SRC_IUSE_SOFTWARE_H

#include <map>
#include <string>

constexpr int portable_program_count = 5;
// The native menu and the peer inventory share the same one-based choices.
const char *portable_program( int choice );
std::string portable_program_name( int choice );

bool play_videogame( const std::string &function_name,
                     std::map<std::string, std::string> &game_data,
                     int &score );

#endif // CATA_SRC_IUSE_SOFTWARE_H
