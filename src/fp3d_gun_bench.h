#pragma once
#include <map>
#include <string>
#include <vector>
#include "imgui/imgui.h"
#include "item_location.h"
#include "fp3d_gun_stats.h"
#include "realtime_gunmod.h"
#include "sdl_wrappers.h"

struct gun_bench_image {
    SDL_Texture_Ptr art;
    ImVec2 first{ 0, 0 };
    ImVec2 last{ 1, 1 };
};

namespace fp3d_materials
{
gun_bench_image bench_icon( const std::string &id, const std::string &variant );
}

struct fp3d_gun_bench {
    struct candidate {
        std::string mount, name, type, variant;
        realtime::gunmod_offer offer;
        item_location location;
        size_t row = 0;
    };
    fp3d_gun_stats stats;
    bool active = false;
    std::string name, type, variant;
    item_location gun;
    size_t row = 0;
    std::vector<std::pair<std::string, std::string>> slots;
    std::vector<candidate> choices;
    int selected = -1;
    int method = 0;
    int mount = -1;

    void open();
    bool draw( bool busy );

    private:
        std::map<std::pair<std::string, std::string>, gun_bench_image> images;
        unsigned revision = 0;
        void picture( const std::string &id, const std::string &variation,
                      ImVec2 center, float width, float height );
};
