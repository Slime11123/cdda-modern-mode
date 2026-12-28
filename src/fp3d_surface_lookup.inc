// Per-slot data is discarded on a native reload, seasonal change or repack.
enum class face_target { front, top, all };
struct face_recipe {
    const char *id;
    int mask, width, height;
    std::array<int, 4> top, front, side;
    struct panel {
        int first = -1, last = -1;
        face_target target = face_target::front;
        std::array<int, 4> bounds{};
    };
    panel details[16]{};
};
struct face_binding {
    const face_recipe *recipe = nullptr;
    bool stock = false;
    // Signed sprite origin inside the slot. Large transparent margins can
    // extend outside it. Only the referenced pixels must fit.
    std::optional<SDL_Point> native_origin = std::nullopt;
};
std::array<face_binding, max_slots> face_slots{};

std::optional<SDL_Point> panel_origin( const face_recipe &recipe )
{
    int left = recipe.width, top = recipe.height, right = 0, bottom = 0;
    const auto include = [&]( const std::array<int, 4> &rect ) {
        left = std::min( left, rect[0] );
        top = std::min( top, rect[1] );
        right = std::max( right, rect[2] );
        bottom = std::max( bottom, rect[3] );
    };
    include( recipe.top );
    include( recipe.front );
    include( recipe.side );
    for( const auto &detail : recipe.details ) {
        if( detail.first < 0 ) { break; }
        include( detail.bounds );
    }
    constexpr int padding = 2;
    constexpr int last = slot_size - padding - 1;
    if( right - left > last - padding || bottom - top > last - padding ) {
        return std::nullopt;
    }
    return SDL_Point{ std::clamp( ( slot_size - recipe.width ) / 2, padding - left, last - right ),
                      std::clamp( ( slot_size - recipe.height ) / 2, padding - top, last - bottom ) };
}

template<size_t N>
const face_recipe *find_faces( const face_recipe ( &faces )[N], const std::string &id, int bit )
{
    const auto end = std::end( faces );
    auto it = std::lower_bound( std::begin( faces ), end, id,
    []( const face_recipe &entry, const std::string &name ) { return name.compare( entry.id ) > 0; } );
    for( ; it != end && id == it->id; ++it ) {
        if( bit & it->mask ) { return it; }
    }
    return nullptr;
}

const face_recipe *native_faces( const std::string &id )
{
    static constexpr face_recipe faces[]{
#include "fp3d_native_surfaces.inc"
    };
    const auto pack = fp3d_models::current();
    return find_faces( faces, id, pack == fp3d_models::pack::chibi ? 4 :
                       pack == fp3d_models::pack::altica ? 2 : 1 );
}

const face_recipe *undead_faces( const std::string &id )
{
    static constexpr face_recipe faces[]{
#include "fp3d_undead_surfaces.inc"
    };
    return find_faces( faces, id, 8 );
}

// The foreground of a locked cabinet can be just the floating key.
// Choose the same layer during dimension validation and atlas painting.
int model_frame( const tile_type &tile, const face_recipe &recipe )
{
    const std::string_view id = recipe.id;
    const bool key = recipe.mask != 8 && ( id == "f_safe_l" || id == "f_displaycase" );
    const auto *fg = key ? nullptr : tile.fg.pick( 0 );
    const auto *frames = fg && !fg->empty() ? fg : tile.bg.pick( 0 );
    return frames && !frames->empty() ? frames->front() : -1;
}

const tile_type *model_source( const tileset &set, std::string id, season_type when, unsigned slot )
{
    const auto find = [&]( const std::string &key ) -> const tile_type * {
        if( auto art = set.find_tile_type_by_season( key, when ) ) {
            const auto &tile = art->tile();
            const auto *recipe = native_faces( art->id() );
            if( !recipe ) { return nullptr; }
            const int frame = model_frame( tile, *recipe );
            if( frame < 0 ) { return nullptr; }
            if( const auto *sprite = set.get_tile( frame ) ) {
                const auto [w, h] = sprite->dimension();
                // A whole pseudo-3D sprite is never safe to wrap onto a solid.
                // Try the next same-pack alias if the source art changed.
                if( w != recipe->width || h != recipe->height ) { return nullptr; }
                face_slots[slot] = { recipe, false, panel_origin( *recipe ) };
                return &tile;
            }
        }
        return nullptr;
    };
    const std::string original = id;
    if( id.compare( 0, 12, "f_dirtmound_" ) == 0 ) { id = "t_dirt"; }
    if( id.compare( 0, 10, "f_planter_" ) == 0 ) { id = "f_planter"; }
    for( int i = 0; i < 10 && !id.empty(); ++i ) {
        if( const auto *art = find( id ) ) { return art; }
        if( id.compare( 0, 2, "f_" ) == 0 ) {
            const furn_str_id f( id );
            if( !f.is_valid() ) { break; }
            id = f->looks_like;
        } else {
            const ter_str_id t( id );
            if( !t.is_valid() ) { break; }
            id = t->looks_like;
        }
    }
    if( original == "f_hedge_short" || original == "f_hedge_tall" ) {
        if( const auto *art = find( "t_shrub" ) ) { return art; }
    }
    if( original == "f_bed_down" || original == "f_bunkbed_down" ) {
        if( const auto *art = find( "f_bed" ) ) { return art; }
    }
    if( original == "f_vitrified_mailbox" ) {
        if( const auto *art = find( "f_mailbox" ) ) { return art; }
    }
    if( const auto stone = fp3d_stone::item( original ); stone.art.source ) {
        if( const auto *art = find( stone.art.source ) ) { return art; }
        return find( "t_rock_floor" );
    }
    if( const auto *prop = fp3d_furniture::world_prop( original ) ) {
        if( const auto *art = find( prop->art ) ) { return art; }
    }
    const auto contains = [&]( const char *term ) { return original.find( term ) != std::string::npos; };
    const char *stock = contains( "rock" ) || contains( "boulder" ) || contains( "stone" ) ? "t_rock_floor" :
                        contains( "mound" ) || contains( "pit" ) ? "t_dirt" :
                        contains( "wood" ) || contains( "bed" ) || contains( "log" ) ||
                        contains( "fence" ) || contains( "plank" ) ? "f_table" : "t_metal_floor";
    const auto *art = find( stock );
    if( art ) { face_slots[slot].stock = true; }
    return art;
}

furniture_uv pack_faces( const std::string &key, unsigned part = 0 )
{
    const auto found = slots.find( key );
    if( found == slots.end() || !painted_slots[found->second] ) { return {}; }
    const auto surface = lookup_gpu( key );
    if( !surface ) { return {}; }
    const auto &binding = face_slots[found->second];
    const auto *recipe = binding.recipe;
    if( !recipe ) { return {}; }
    // Match paint()'s centered integer destination, including non-square sprites.
    // Snap each endpoint to a texel center to keep adjacent transparent pixels out.
    const float scale = ( slot_size - 4.f ) / std::max( recipe->width, recipe->height );
    const auto center = [&]( int origin, int size, int pixel ) {
        const int span = std::max( 1, static_cast<int>( size * scale ) );
        const int sample = ( 2 * pixel + 1 ) * span / ( 2 * size );
        return ( origin + ( slot_size - span ) / 2 + sample + .5f ) / atlas_size;
    };
    const int x = ( found->second % slots_per_row ) * slot_size;
    const int y = ( found->second / slots_per_row ) * slot_size;
    const auto face = [&]( const std::array<int, 4> &r ) {
        if( binding.native_origin ) {
            const int u = x + binding.native_origin->x;
            const int v = y + binding.native_origin->y;
            // Keep edge pixels almost full width, even on one-pixel trim.
            constexpr float inset = .03125f;
            return uv_rect{ ( u + r[0] + inset ) / atlas_size, ( v + r[1] + inset ) / atlas_size,
                            ( u + r[2] + 1 - inset ) / atlas_size, ( v + r[3] + 1 - inset ) / atlas_size };
        }
        return uv_rect{ center( x, recipe->width, r[0] ), center( y, recipe->height, r[1] ),
                        center( x, recipe->width, r[2] ), center( y, recipe->height, r[3] ) };
    };
    auto side = face( recipe->side );
    // A generic wooden support borrowing table timber has no tabletop.
    if( binding.stock ) { return { side, side, side, side }; }
    auto top = face( recipe->top );
    auto front = face( recipe->front );
    for( const auto &detail : recipe->details ) {
        if( detail.first < 0 ) { break; }
        if( part < static_cast<unsigned>( detail.first ) || part > static_cast<unsigned>( detail.last ) ) {
            continue;
        }
        const auto swatch = face( detail.bounds );
        switch( detail.target ) {
            case face_target::all: top = front = side = swatch; break;
            case face_target::front: front = swatch; break;
            case face_target::top: top = swatch; break;
        }
    }
    return { top, front, side, side };
}
