#pragma once
#ifndef CATA_SRC_PIXEL_MINIMAP_H
#define CATA_SRC_PIXEL_MINIMAP_H

#include <map>
#include <memory>
#include <cstdint>
#include <optional>
#include <vector>

#include "color.h"

#include "coordinates.h"
#include "point.h"
#include "sdl_wrappers.h"
#include "sdl_geometry.h"

class pixel_minimap_projector;

enum class pixel_minimap_type : int {
    ortho,
    iso
};

enum class pixel_minimap_mode : int {
    solid,
    squares,
    dots
};

struct observed_minimap {
    struct cell {
        point offset;
        nc_color color;
        bool low = false;
        bool remembered = false;
    };
    struct beacon {
        point offset;
        nc_color color;
        bool hostile = false;
    };
    std::vector<cell> tiles;
    std::vector<beacon> actors;
    bool night_vision = false;
};

struct pixel_minimap_settings {
    static pixel_minimap_settings from_options();
    pixel_minimap_mode mode = pixel_minimap_mode::solid;
    int brightness = 100;
    int beacon_size = 2;
    int beacon_blink_interval = 0;
    bool square_pixels = true;
    bool scale_to_fit = false;
};

class pixel_minimap
{
    public:
        pixel_minimap( const SDL_Renderer_Ptr &renderer, const GeometryRenderer_Ptr &geometry );
        ~pixel_minimap();

        void set_type( pixel_minimap_type type );
        void set_settings( const pixel_minimap_settings &settings );

        void draw( const SDL_Rect &screen_rect, const tripoint_bub_ms &center,
                   SDL_Texture *output = nullptr );

        // Draw only the remote observer's samples. Never access the local
        // map, its caches, or its creatures while rendering this frame.
        void draw_observed( const SDL_Rect &area, const observed_minimap &frame, SDL_Texture *output );

    private:
        struct submap_cache;

        submap_cache &get_cache_at( const tripoint_abs_sm &abs_sm_pos );

        void set_screen_rect( const SDL_Rect &screen_rect, bool use_cache = true );
        void blit( SDL_Texture *output );
        point beacon_extent() const;
        void reset();

        void draw_beacon( const SDL_Rect &rect, const SDL_Color &color );

        void process_cache( const tripoint_bub_ms &center );

        void flush_cache_updates();
        void update_cache_at( const tripoint_bub_sm &pos );

        void render( const tripoint_bub_ms &center, SDL_Texture *output );
        void render_cache( const tripoint_bub_ms &center );
        void render_critters( const tripoint_bub_ms &center );

        std::unique_ptr<pixel_minimap_projector> create_projector( const SDL_Rect &max_screen_rect ) const;

        const SDL_Renderer_Ptr &renderer;
        const GeometryRenderer_Ptr &geometry;

        pixel_minimap_type type;
        pixel_minimap_settings settings;

        point pixel_size;

        bool drawing = false;

        SDL_Rect screen_rect;
        SDL_Rect main_tex_clip_rect;
        SDL_Rect screen_clip_rect;

        SDL_Texture_Ptr main_tex;
        SDL_Texture_Ptr terrain_tex;
        std::optional<tripoint_bub_ms> terrain_center;
        std::uint64_t terrain_generation = 0;

        std::unique_ptr<pixel_minimap_projector> projector;

        //the minimap texture pool which is used to reduce new texture allocation spam
        class shared_texture_pool;
        std::unique_ptr<shared_texture_pool> tex_pool;

        std::map<tripoint_abs_sm, submap_cache> cache;
};

#endif // CATA_SRC_PIXEL_MINIMAP_H
