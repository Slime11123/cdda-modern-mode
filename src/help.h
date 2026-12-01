#pragma once
#ifndef CATA_SRC_HELP_H
#define CATA_SRC_HELP_H

#include <map>
#include <string>
#include <utility>
#include <vector>

#include "cuboid_rectangle.h"
#include "point.h"
#include "translation.h"

class JsonObject;
struct input_event;

namespace catacurses
{
class window;
}  // namespace catacurses

class help
{
    public:
        static void load( const JsonObject &jo, const std::string &src );
        static void reset();
        void display_help( bool first_visit = false ) const;
    private:
        void load_object( const JsonObject &jo, const std::string &src );
        void reset_instance();
        std::map<int, inclusive_rectangle<point>> draw_menu( const catacurses::window &win,
                                               int selected, std::map<int, input_event> &hotkeys ) const;
        static std::string format_message( std::string text );
        static std::string get_note_colors();
        static std::string get_dir_grid();
        // Modifier for each mods order
        int current_order_start = 0;
        std::string current_src;
        struct chapter_data {
            std::string src;
            translation name;
            std::vector<translation> messages;
        };
        std::map<int, chapter_data> help_texts;
};

help &get_help();

std::string get_hint();

#endif // CATA_SRC_HELP_H
