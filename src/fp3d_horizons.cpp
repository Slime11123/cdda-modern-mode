#include "fp3d_horizons.h"

#if defined(TILES) && defined(ENABLE_FP3D)
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <map>
#include <mutex>
#include <numeric>
#include <optional>
#include <set>
#include <sstream>
#include <string_view>
#include <thread>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>

#include <zstd/zstd.h>

#include "cata_utility.h"
#include "fp3d_camera.h"
#include "fp3d_horizons_budget.h"
#include "fp3d_horizons_search.h"
#include "fp3d_regression.h"
#include "fp3d_snapshot.h"
#include "json_loader.h"
#include "mapbuffer.h"
#include "mapdata.h"
#include "mapgen.h"
#include "omdata.h"
#include "options.h"
#include "overmap.h"
#include "overmapbuffer.h"
#include "path_info.h"
#include "submap.h"
#include "worldfactory.h"
#include "zzip.h"

namespace fp3d_horizons
{
namespace
{
using terrain_bounds = half_open_rectangle<point_abs_ms>;

std::array<terrain_bounds, 4> outside_terrain( const terrain_bounds &area,
        const terrain_bounds &near )
{
    if( !near.overlaps( area ) ) {
        return { area, {}, {}, {} };
    }
    const auto &first = area.p_min;
    const auto &end = area.p_max;
    const int left = std::max( first.x(), near.p_min.x() );
    const int right = std::min( end.x(), near.p_max.x() );
    const int north = std::max( first.y(), near.p_min.y() );
    const int south = std::min( end.y(), near.p_max.y() );
    return {
        terrain_bounds( first, point_abs_ms( left, end.y() ) ),
        terrain_bounds( point_abs_ms( right, first.y() ), end ),
        terrain_bounds( point_abs_ms( left, first.y() ), point_abs_ms( right, north ) ),
        terrain_bounds( point_abs_ms( left, south ), point_abs_ms( right, end.y() ) )
    };
}
} // namespace

std::array<half_open_rectangle<point_abs_ms>, 4> clip_to_distant_terrain(
    const patch &part, const half_open_rectangle<point_abs_ms> &near )
{
    const point_abs_ms first = part.position.xy();
    return outside_terrain( { first, first + point( part.width, part.depth ) }, near );
}

std::array<road_piece, 9> road_partition( int half_width, unsigned connections )
{
    const std::array<int, 4> xs{ 0, SEEX - half_width, SEEX + half_width, SEEX * 2 };
    const std::array<int, 4> ys{ 0, SEEY - half_width, SEEY + half_width, SEEY * 2 };
    static constexpr std::array<unsigned, 9> arms{ 0, 1, 0, 8, 0, 2, 0, 4, 0 };
    std::array<road_piece, 9> pieces;
    for( int row = 0; row < 3; ++row ) {
        for( int col = 0; col < 3; ++col ) {
            const int index = row * 3 + col;
            pieces[index] = { point( xs[col], ys[row] ), point( xs[col + 1], ys[row + 1] ),
                              index == 4 || ( connections & arms[index] ) != 0 };
        }
    }
    return pieces;
}

namespace
{
constexpr int omt_side = SEEX * 2;
constexpr int region_width = 4; // Number of overmap tiles on each side.
constexpr int region_side = omt_side * region_width;
using clock = std::chrono::steady_clock;
using key = std::pair<int, int>;

int floor_div( int coordinate, int side )
{
    return coordinate / side - ( coordinate % side < 0 );
}

struct column {
    std::vector<patch> patches;
    unsigned loaded = 0;
    bool overmap_present = false;
};

struct terrain_profile {
    bool open_air;
    bool water;
    bool deep;
    bool tree;
    bool wall;
    bool roof;
};

struct overmap_profile {
    surface ground_type = surface::ground;
    const char *ground = "t_grass";
    const char *road = "t_pavement";
    const char *wall = nullptr;
    const char *roof = nullptr;
    unsigned connections = 0;
    int road_half_width = 0;
    bool bridge = false;
    bool wooded = false;
    bool tower = false;
    bool building_floor = false;
    bool open_air = false;
    bool commercial = false;
};

terrain_profile describe( const ter_t &terrain )
{
    using flag = ter_furn_flag;
    const auto water = fp3d_snapshot::terrain_water( terrain );
    const bool water_surface = water && !water->submerged;
    return {
        terrain.is_null() || ( !water_surface && ( terrain.has_flag( flag::TFLAG_NO_FLOOR ) ||
                               terrain.has_flag( flag::TFLAG_NO_FLOOR_WATER ) ) ),
        water_surface,
        water_surface && water->depth == fp3d_snapshot::water_depth::deep,
        terrain.has_flag( flag::TFLAG_TREE ),
        terrain.has_flag( flag::TFLAG_WALL ) || terrain.has_flag( flag::TFLAG_WINDOW ),
        terrain.id.str().find( "roof" ) != std::string::npos
    };
}

struct world_data {
    std::filesystem::path root;
    std::filesystem::path cache;
    bool compressed;
    std::unordered_map<std::string, terrain_profile> terrain;
    std::unordered_map<std::string, overmap_profile> overmap;
};

struct request {
    key id;
    int cursor = 0;
    std::array<column, region_width * region_width> columns;
    std::shared_ptr<const world_data> world;
    bool persistent = false;
    bool native_handoff = false;
};

constexpr unsigned cache_format = 3;
constexpr size_t region_file_limit = 8 * 1024 * 1024;

std::uint64_t fingerprint( std::string_view bytes, std::uint64_t hash = 14695981039346656037ull )
{
    for( const unsigned char byte : bytes ) {
        hash = ( hash ^ byte ) * 1099511628211ull;
    }
    return hash;
}

void write_patch( std::ostream &out, const patch &p )
{
    out << p.position.x() << ' ' << p.position.y() << ' ' << p.position.z() << ' '
        << p.width << ' ' << p.depth << ' ' << static_cast<int>( p.type ) << ' '
        << static_cast<int>( p.provenance ) << ' ' << p.height << ' ' << p.hidden_sides << ' '
        << std::quoted( p.material ) << ' ' << std::quoted( p.roof ) << '\n';
}

bool restore_cache( const std::filesystem::path &path, region &output )
{
    std::ifstream in( path, std::ios::binary | std::ios::ate );
    const auto end = in.tellg();
    if( end <= 0 || static_cast<std::uintmax_t>( end ) > region_file_limit ) {
        return false;
    }
    std::string packed( end, '\0' );
    if( !in.seekg( 0 ).read( packed.data(), packed.size() ) ) {
        return false;
    }
    const auto size = ZSTD_getFrameContentSize( packed.data(), packed.size() );
    if( size == 0 || size > region_file_limit ) {
        return false;
    }
    std::string bytes( size, '\0' );
    if( ZSTD_decompress( bytes.data(), bytes.size(), packed.data(), packed.size() ) != size ) {
        return false;
    }
    std::istringstream raw( std::move( bytes ) );
    raw.imbue( std::locale::classic() );
    unsigned format;
    std::uint64_t version;
    int x, y, lod;
    size_t count;
    if( !( raw >> format >> version >> x >> y >> lod >> count ) ||
        format != cache_format || version != output.version || x != output.position.x() ||
        y != output.position.y() || lod != output.lod || count > 100000 ) {
        return false;
    }
    std::vector<patch> patches;
    patches.reserve( count );
    for( size_t i = 0; i < count; ++i ) {
        int px, py, pz, type, provenance;
        patch p{};
        if( !( raw >> px >> py >> pz >> p.width >> p.depth >> type >> provenance >> p.height >> p.hidden_sides >>
               std::quoted( p.material ) >> std::quoted( p.roof ) ) ||
            px < x || py < y || px >= x + output.side || py >= y + output.side ||
            pz < 0 || pz > OVERMAP_HEIGHT || p.width <= 0 || p.depth <= 0 ||
            p.width > x + output.side - px || p.depth > y + output.side - py ||
            p.height < 0 || p.height > ( OVERMAP_HEIGHT + 1 ) * fp3d_camera::floor_height || p.hidden_sides > 15 ||
            type < 0 || type > static_cast<int>( surface::tower ) ||
            provenance < 0 || provenance > static_cast<int>( source::loaded ) ) {
            return false;
        }
        p.position = tripoint_abs_ms( px, py, pz );
        p.type = static_cast<surface>( type );
        p.provenance = static_cast<source>( provenance );
        patches.push_back( std::move( p ) );
    }
    output.patches = std::move( patches );
    output.cached = true;
    std::error_code error;
    std::filesystem::last_write_time( path, std::filesystem::file_time_type::clock::now(), error );
    return true;
}

void store_cache( const std::filesystem::path &path, const region &data )
{
    std::ostringstream raw;
    raw.imbue( std::locale::classic() );
    raw << cache_format << ' ' << data.version << ' ' << data.position.x() << ' ' << data.position.y()
        << ' ' << data.lod << ' ' << data.patches.size() << '\n';
    for( const auto &p : data.patches ) {
        write_patch( raw, p );
    }
    const auto bytes = raw.str();
    if( bytes.size() > region_file_limit ) {
        return;
    }
    std::vector<char> packed( ZSTD_compressBound( bytes.size() ) );
    auto ctx = std::unique_ptr<ZSTD_CCtx, decltype( &ZSTD_freeCCtx )>( ZSTD_createCCtx(), &ZSTD_freeCCtx );
    if( !ctx ) {
        return;
    }
    ZSTD_CCtx_setParameter( ctx.get(), ZSTD_c_checksumFlag, 1 );
    const auto size = ZSTD_compress2( ctx.get(), packed.data(), packed.size(), bytes.data(), bytes.size() );
    if( ZSTD_isError( size ) ) {
        return;
    }
    std::error_code error;
    std::filesystem::create_directories( path.parent_path(), error );
    if( error ) {
        return;
    }
    auto temporary = path;
    temporary += "." + std::to_string( clock::now().time_since_epoch().count() ) + ".tmp";
    {
        std::ofstream out( temporary, std::ios::binary | std::ios::trunc );
        out.write( packed.data(), size );
        out.close();
        if( out ) {
            std::filesystem::rename( temporary, path, error );
        }
    }
    std::filesystem::remove( temporary, error );
    // The world directory holds one file per node/LOD. Sweep occasionally
    // from the worker, using the last successful cache access as the LRU key.
    if( ( ( data.position.x() / region_side + data.position.y() / region_side ) & 31 ) != 0 ) {
        return;
    }
    using cache_entry = std::tuple<std::filesystem::file_time_type, std::uintmax_t, std::filesystem::path>;
    std::vector<cache_entry> files;
    std::uintmax_t total = 0;
    for( std::filesystem::directory_iterator it( path.parent_path(), error ), end; !error && it != end;
         it.increment( error ) ) {
        if( it->path().extension() == ".chlod" && it->is_regular_file( error ) ) {
            const auto length = it->file_size( error );
            if( !error ) {
                const auto time = it->last_write_time( error );
                if( !error ) {
                    total += length;
                    files.emplace_back( time, length, it->path() );
                }
            }
        }
        error.clear();
    }
    constexpr std::uintmax_t disk_limit = 128 * 1024 * 1024;
    if( total > disk_limit ) {
        std::sort( files.begin(), files.end() );
        for( const auto &[time, length, old] : files ) {
            if( total <= disk_limit ) {
                break;
            }
            if( std::filesystem::remove( old, error ) ) {
                total -= length;
            }
        }
    }
}

overmap_profile describe( const oter_t &terrain )
{
    const auto &id = terrain.get_type_id().str();
    overmap_profile profile;
    profile.open_air = terrain.id.is_null() || id == "open_air";
    profile.building_floor = !profile.open_air && id != "field" &&
                             id.find( "roof" ) == std::string::npos;
    profile.wooded = terrain.is_wooded();
    profile.bridge = terrain.has_flag( oter_flags::bridge );
    if( terrain.is_ocean_shore() || id.find( "beach" ) != std::string::npos ) {
        profile.ground = "t_sand";
    } else if( profile.wooded || id.find( "swamp" ) != std::string::npos ) {
        profile.ground = "t_dirt";
    }
    if( terrain.is_lake_shore() || terrain.is_ocean_shore() ) {
        profile.ground_type = surface::water_shallow;
        profile.ground = "t_water_sh";
    } else if( terrain.is_river() || terrain.is_lake() || terrain.is_ocean() ) {
        profile.ground_type = surface::water_deep;
        profile.ground = "t_water_dp";
    }
    const bool highway = terrain.has_flag( oter_flags::highway );
    const bool rail = id.find( "railroad" ) != std::string::npos;
    if( highway || rail || profile.bridge || terrain.has_flag( oter_flags::road ) ) {
        profile.road_half_width = highway ? 5 : rail ? 1 : 3;
        profile.road = rail ? "t_railroad_track" : "t_pavement";
        const bool linear = terrain.has_flag( oter_flags::line_drawing );
        static constexpr std::array directions{ om_direction::type::north, om_direction::type::east,
                                                om_direction::type::south, om_direction::type::west };
        for( int side = 0; side < 4; ++side ) {
            if( terrain.has_connection( directions[side] ) ||
                ( !linear && terrain.get_rotation() % 2 == side % 2 ) ) {
                profile.connections |= 1u << side;
            }
        }
    } else if( profile.ground_type == surface::ground && !profile.wooded ) {
        profile.tower = id.find( "radio_tower" ) != std::string::npos;
        const auto &land = terrain.get_land_use_code().str();
        profile.commercial = land == "commercial";
        if( !profile.tower && ( land.compare( 0, 12, "residential_" ) == 0 ||
                                profile.commercial || land == "industrial" ||
                                land == "urban_public_institutional" ||
                                terrain.has_flag( oter_flags::has_sidewalk ) ) ) {
            profile.wall = land == "residential_low" ? "t_wall_wood" :
                           land == "industrial" ? "t_wall_metal" : "t_brick_wall";
            profile.roof = land == "residential_low" ? "t_shingle_flat_roof" : "t_flat_roof";
        }
    }
    return profile;
}

void append_overmap_quadrant( column &result, const tripoint_abs_ms &origin, int x, int y,
                              const overmap_profile &profile, source provenance,
                              int floors, unsigned adjacent )
{
    const auto add = [&]( int px, int py, int z, int width, int depth, surface type,
                          const char *material, float height = 0.f, const char *roof = "" ) {
        result.patches.push_back( { origin + tripoint_rel_ms( px, py, z ), width, depth,
                                    type, provenance, material, roof, height } );
    };
    if( !profile.road_half_width || profile.bridge ) {
        add( x, y, 0, SEEX, SEEY, profile.ground_type, profile.ground );
    }
    if( profile.wooded && profile.ground_type == surface::ground ) {
        add( x, y, 0, SEEX, SEEY, surface::canopy, "$plant:t_tree" );
    }
    if( profile.road_half_width ) {
        // A surface road shares the ground plane without overlapping it.
        // Bridge decks retain their own storey above the intact ground or water.
        for( const auto &piece : road_partition( profile.road_half_width, profile.connections ) ) {
            if( profile.bridge && !piece.paved ) {
                continue;
            }
            const int x0 = std::max( x, piece.begin.x );
            const int y0 = std::max( y, piece.begin.y );
            const int x1 = std::min( x + SEEX, piece.end.x );
            const int y1 = std::min( y + SEEY, piece.end.y );
            if( x0 < x1 && y0 < y1 ) {
                add( x0, y0, profile.bridge ? 1 : 0, x1 - x0, y1 - y0,
                     piece.paved ? surface::ground : profile.ground_type,
                     piece.paved ? profile.road : profile.ground );
            }
        }
    } else if( profile.tower ) {
        if( x == 0 && y == 0 ) {
            for( int z = 0; z < 8; ++z ) {
                add( SEEX - 1, SEEY - 1, z, 1, 1, surface::tower, "" );
            }
        }
    } else if( profile.wall ) {
        const int setback_x = x == 0 && !( adjacent & 8u ) ? ( profile.commercial ? 1 : 3 ) : 0;
        const int setback_y = y == 0 && !( adjacent & 1u ) ? 3 : 0;
        const int far_x = x != 0 && !( adjacent & 2u ) ? 3 : 0;
        const int far_y = y != 0 && !( adjacent & 4u ) ? 2 : 0;
        add( x + setback_x, y + setback_y, 0, SEEX - setback_x - far_x,
             SEEY - setback_y - far_y, surface::building, profile.wall,
             floors * fp3d_camera::floor_height, profile.roof );
    }
}

template<typename Continues>
unsigned adjacent_special_tiles( const point_om_omt &local, Continues continues )
{
    static constexpr std::array offsets{ point( 0, -1 ), point( 1, 0 ),
                                         point( 0, 1 ), point( -1, 0 ) };
    unsigned adjacent = 0;
    for( size_t side = 0; side < offsets.size(); ++side ) {
        const auto next = local + offsets[side];
        if( next.x() >= 0 && next.y() >= 0 && next.x() < OMAPX && next.y() < OMAPY && continues( next ) ) {
            adjacent |= 1u << side;
        }
    }
    return adjacent;
}

void append_terrain( std::vector<patch> &output, const tripoint_abs_ms &pos, int size,
                     source from, const std::string &id, const terrain_profile &profile )
{
    if( profile.open_air ) {
        return;
    }
    if( pos.z() == 0 || profile.water || profile.roof ) {
        const surface type = profile.water ? ( profile.deep ? surface::water_deep :
                                              surface::water_shallow ) : surface::ground;
        output.push_back( { pos, size, size, type, from, profile.tree ? "t_dirt" : id, {}, 0 } );
    }
    if( profile.wall ) {
        output.push_back( { pos, size, size, surface::building, from, id, {}, fp3d_camera::floor_height } );
    }
    if( profile.tree ) {
        output.push_back( { pos, size, size, surface::canopy, from, "$plant:t_tree", {}, 0 } );
    }
}

bool append_loaded( column &result, const tripoint_abs_ms &start )
{
    const auto base = project_to<coords::sm>( start );
    const submap *sub = MAPBUFFER.find_loaded( base );
    if( !sub ) {
        return false;
    }
    for( int z = 0; z <= OVERMAP_HEIGHT; ++z ) {
        const submap *level = z == 0 ? sub : MAPBUFFER.find_loaded( base + tripoint_rel_sm( 0, 0, z ) );
        if( !level ) {
            continue;
        }
        const int step = level->is_uniform() ? SEEX : 1;
        for( int y = 0; y < SEEY; y += step ) {
            for( int x = 0; x < SEEX; x += step ) {
                const ter_t &terrain = level->get_ter( point_sm_ms( x, y ) ).obj();
                append_terrain( result.patches, start + tripoint_rel_ms( x, y, z ), step,
                                source::loaded, terrain.id.str(), describe( terrain ) );
            }
        }
    }
    return true;
}

using preview_cache = std::unordered_map<oter_id, std::vector<ter_id>>;

column extract( const tripoint_abs_omt &absolute, preview_cache &previews )
{
    column result;
    point_abs_om parent;
    point_om_omt local;
    std::tie( parent, local ) = project_remain<coords::om>( absolute.xy() );
    const auto *om = overmap_buffer.find_loaded( parent );
    const tripoint_om_omt pos( local, 0 );
    const oter_id null_terrain = oter_str_id::NULL_ID().id();
    const oter_id id = om ? om->ter( pos ) : null_terrain;
    const oter_t *terrain = id == null_terrain ? nullptr : &id.obj();
    result.overmap_present = terrain != nullptr;
    const auto origin = project_to<coords::ms>( absolute );
    const auto special = om ? om->overmap_special_at( pos ) : std::nullopt;
    const source origin_type = special ? source::special : source::overmap;
    const auto profile = terrain ? describe( *terrain ) : overmap_profile{};
    int floors = 1;
    unsigned adjacent = 0;
    if( profile.wall ) {
        for( int z = 1; z <= OVERMAP_HEIGHT; ++z ) {
            const oter_id upper = om->ter( tripoint_om_omt( local, z ) );
            if( upper == null_terrain || !describe( upper.obj() ).building_floor ) {
                break;
            }
            ++floors;
        }
        if( special ) {
            adjacent = adjacent_special_tiles( local, [&]( const point_om_omt &next ) {
                return om->overmap_special_at( tripoint_om_omt( next, 0 ) ) == special;
            } );
        }
    }
    const auto append_mapgen = [&]( int sx, int sy ) {
        bool base_ready = false;
        for( int z = 0; z <= OVERMAP_HEIGHT; ++z ) {
            const oter_id level = z == 0 ? id : om->ter( tripoint_om_omt( local, z ) );
            if( level == null_terrain || level.obj().get_type_id().str() == "open_air" ) {
                break;
            }
            auto found = previews.find( level );
            if( found == previews.end() ) {
                found = previews.emplace( level, mapgen_terrain_preview( level.obj() ) ).first;
            }
            const auto &layout = found->second;
            if( layout.empty() ) {
                break;
            }
            base_ready = true;
            for( int y = sy; y < sy + SEEY; ++y ) {
                for( int x = sx; x < sx + SEEX; ++x ) {
                    const auto &tile = layout[y * omt_side + x].obj();
                    append_terrain( result.patches, origin + tripoint_rel_ms( x, y, z ), 1,
                                    special ? source::special : source::mapgen, tile.id.str(), describe( tile ) );
                }
            }
        }
        return base_ready;
    };
    for( int y = 0; y < omt_side; y += SEEY ) {
        for( int x = 0; x < omt_side; x += SEEX ) {
            if( append_loaded( result, origin + tripoint_rel_ms( x, y, 0 ) ) ) {
                result.loaded |= 1u << ( x / SEEX + 2 * y / SEEY );
                continue;
            }
            if( !terrain || profile.open_air || append_mapgen( x, y ) ) {
                continue;
            }
            append_overmap_quadrant( result, origin, x, y, profile, origin_type, floors, adjacent );
        }
    }
    return result;
}

std::string read_world_file( const std::filesystem::path &path, std::uintmax_t limit )
{
    std::error_code err;
    const auto size = std::filesystem::file_size( path, err );
    if( err || size == 0 || size > limit ) {
        return {};
    }
    std::ifstream in( path, std::ios::binary );
    std::string bytes( size, '\0' );
    if( !in.read( bytes.data(), bytes.size() ) ) {
        return {};
    }
    return bytes;
}

// Keep the surface and upper storeys in RLE form. The profiles belong to the
// immutable world data captured on the main thread.
struct saved_overmaps {
    struct run {
        int end;
        const overmap_profile *profile;
    };
    using layers = std::array<std::vector<run>, OVERMAP_HEIGHT + 1>;
    struct entry {
        layers terrain;
        std::unordered_map<int, unsigned> specials;
        std::filesystem::file_time_type stamp;
        unsigned used;

        const overmap_profile *at( int z, int index ) const {
            const auto &layer = terrain[z];
            const auto found = std::upper_bound( layer.begin(), layer.end(), index,
            []( int tile, const run &part ) {
                return tile < part.end;
            } );
            return found == layer.end() ? nullptr : found->profile;
        }
    };
    std::shared_ptr<const world_data> world;
    std::map<point_abs_om, entry> maps;
    unsigned clock = 0;

    const entry *find( const std::shared_ptr<const world_data> &context,
                       const point_abs_om &position ) {
        if( world != context ) {
            maps.clear();
            world = context;
        }
        const auto filename = overmapbuffer::terrain_filename( position );
        const auto path = world->compressed ? world->root / "overmaps" / ( filename + ".zzip" ) :
                          world->root / filename;
        std::error_code error;
        const auto stamp = std::filesystem::last_write_time( path, error );
        if( error ) {
            return nullptr;
        }
        auto existing = maps.find( position );
        if( existing == maps.end() || existing->second.stamp != stamp ) {
            constexpr size_t limit = 24 * 1024 * 1024;
            std::string bytes;
            if( world->compressed ) {
                try {
                    const auto data = zzip::read_file( path, filename, world->root / "overmaps.dict", limit );
                    if( !data.empty() ) {
                        bytes.assign( reinterpret_cast<const char *>( data.data() ), data.size() );
                    }
                } catch( const std::exception & ) {
                    // A corrupt or concurrently rewritten archive has no
                    // usable snapshot this time. Retry on its next revision.
                }
            } else {
                bytes = read_world_file( path, limit );
            }
            entry decoded{ {}, {}, stamp, 0 };
            try {
                if( !bytes.empty() ) {
                    if( bytes.front() == '#' ) {
                        const auto newline = bytes.find( '\n' );
                        bytes.erase( 0, newline == std::string::npos ? bytes.size() : newline + 1 );
                    }
                    const auto data = json_loader::from_string( std::move( bytes ) ).get_object();
                    data.allow_omitted_members();
                    const auto encoded = data.get_array( "layers" );
                    for( int z = 0; z <= OVERMAP_HEIGHT &&
                         static_cast<size_t>( OVERMAP_DEPTH + z ) < encoded.size(); ++z ) {
                        std::vector<run> layer;
                        int end = 0;
                        for( const JsonValue part : encoded.get_array( OVERMAP_DEPTH + z ) ) {
                            const JsonArray packed = part;
                            const int count = packed.size() == 2 ? packed.get_int( 1 ) : 0;
                            if( count <= 0 || count > OMAPX * OMAPY - end ) {
                                end = 0;
                                break;
                            }
                            end += count;
                            const auto profile = world->overmap.find( packed.get_string( 0 ) );
                            layer.push_back( { end, profile == world->overmap.end() ? nullptr : &profile->second } );
                        }
                        if( end == OMAPX * OMAPY ) {
                            decoded.terrain[z] = std::move( layer );
                        }
                    }
                    if( data.has_array( "overmap_special_placements" ) ) {
                        unsigned group_id = 0;
                        for( JsonObject group : data.get_array( "overmap_special_placements" ) ) {
                            group.allow_omitted_members();
                            ++group_id;
                            for( JsonObject placement : group.get_array( "placements" ) ) {
                                placement.allow_omitted_members();
                                for( JsonObject tile : placement.get_array( "points" ) ) {
                                    tile.allow_omitted_members();
                                    tripoint_om_omt p;
                                    if( tile.read( "p", p ) && p.z() == 0 && p.x() >= 0 && p.y() >= 0 &&
                                        p.x() < OMAPX && p.y() < OMAPY ) {
                                        decoded.specials.insert_or_assign( p.y() * OMAPX + p.x(), group_id );
                                    }
                                }
                            }
                        }
                    }
                }
            } catch( const std::exception & ) {
                // Retain complete layers when an upper layer could not be read.
            }
            constexpr size_t max_overmaps = 4;
            if( existing == maps.end() && maps.size() == max_overmaps ) {
                const auto oldest = std::min_element( maps.begin(), maps.end(), []( const auto &a, const auto &b ) {
                    return a.second.used < b.second.used;
                } );
                maps.erase( oldest );
            }
            existing = maps.insert_or_assign( position, std::move( decoded ) ).first;
        }
        existing->second.used = ++clock;
        return &existing->second;
    }
};

void append_saved_overmap( column &result, const tripoint_abs_omt &omt,
                           const std::shared_ptr<const world_data> &world, saved_overmaps &overmaps )
{
    const auto [position, local] = project_remain<coords::om>( omt.xy() );
    const auto *map = overmaps.find( world, position );
    if( !map ) {
        return;
    }
    const int index = local.y() * OMAPX + local.x();
    const auto *profile = map->at( 0, index );
    if( !profile || profile->open_air ) {
        return;
    }
    int floors = 1;
    const auto special = map->specials.find( index );
    const source provenance = special == map->specials.end() ? source::overmap : source::special;
    unsigned adjacent = 0;
    if( profile->wall ) {
        for( int z = 1; z <= OVERMAP_HEIGHT; ++z ) {
            const auto *upper = map->at( z, index );
            if( !upper || !upper->building_floor ) {
                break;
            }
            ++floors;
        }
        if( special != map->specials.end() ) {
            adjacent = adjacent_special_tiles( local, [&]( const point_om_omt &next ) {
                const auto neighbor = map->specials.find( next.y() * OMAPX + next.x() );
                return neighbor != map->specials.end() && neighbor->second == special->second;
            } );
        }
    }
    const auto base = project_to<coords::ms>( omt );
    for( int y = 0; y < omt_side; y += SEEY ) {
        for( int x = 0; x < omt_side; x += SEEX ) {
            if( !( result.loaded & ( 1u << ( x / SEEX + 2 * y / SEEY ) ) ) ) {
                append_overmap_quadrant( result, base, x, y, *profile, provenance, floors, adjacent );
            }
        }
    }
}

void append_saved( column &result, const tripoint_abs_omt &omt, const world_data &world )
{
    if( world.root.empty() || result.loaded == 15u ) {
        return;
    }
    constexpr std::uintmax_t read_limit = 4 * 1024 * 1024;
    const auto name = []( const auto &p ) {
        return std::to_string( p.x() ) + "." + std::to_string( p.y() ) + "." + std::to_string( p.z() );
    };
    const auto southwest = project_to<coords::sm>( omt );
    unsigned ground = 0;
    try {
        for( int z = 0; z <= OVERMAP_HEIGHT; ++z ) {
            if( z > 0 && ground == 0 ) {
                break;
            }
            const tripoint_abs_omt level( omt.xy(), z );
            const auto directory = world.root / "maps" / name( project_to<coords::seg>( level ) );
            const auto file = name( level ) + ".map";
            std::string serialized;
            std::error_code err;
            if( world.compressed ) {
                const auto archive_path = std::filesystem::path( directory ).concat( ".zzip" );
                if( !std::filesystem::is_regular_file( archive_path, err ) ) {
                    continue;
                }
                const auto bytes = zzip::read_file( archive_path, file, world.root / "maps.dict", read_limit );
                if( !bytes.empty() ) {
                    serialized.assign( reinterpret_cast<const char *>( bytes.data() ), bytes.size() );
                }
            } else {
                serialized = read_world_file( directory / file, read_limit );
            }
            if( serialized.empty() ) {
                continue;
            }
            const JsonArray quad = json_loader::from_string( std::move( serialized ) );
            for( JsonObject sub : quad ) {
                sub.allow_omitted_members();
                const auto coords = sub.get_array( "coordinates" );
                if( coords.size() != 3 ) {
                    continue;
                }
                const int sx = coords.get_int( 0 );
                const int sy = coords.get_int( 1 );
                const int dx = sx - southwest.x();
                const int dy = sy - southwest.y();
                if( dx < 0 || dx >= 2 || dy < 0 || dy >= 2 || coords.get_int( 2 ) != z ) {
                    continue;
                }
                const unsigned part = 1u << ( dx + 2 * dy );
                if( ( result.loaded & part ) || ( z > 0 && !( ground & part ) ) ) {
                    continue;
                }
                const auto base = project_to<coords::ms>( tripoint_abs_sm( sx, sy, z ) );
                const JsonArray terrain = sub.get_array( "terrain" );
                std::vector<patch> surfaces;
                int cursor = 0;
                for( const JsonValue element : terrain ) {
                    std::string id;
                    int run = 1;
                    if( element.test_array() ) {
                        const JsonArray rle = element;
                        if( rle.size() != 2 ) {
                            break;
                        }
                        id = rle.get_string( 0 );
                        run = rle.get_int( 1 );
                    } else if( element.test_string() ) {
                        id = element.get_string();
                    } else {
                        break;
                    }
                    if( run < 1 || run > SEEX * SEEY - cursor ) {
                        break;
                    }
                    const auto definition = world.terrain.find( id );
                    const terrain_profile fallback{};
                    for( int i = 0; i < run; ++i, ++cursor ) {
                        append_terrain( surfaces, base + tripoint_rel_ms( cursor % SEEX, cursor / SEEX, 0 ),
                                        1, source::saved, id,
                                        definition == world.terrain.end() ? fallback : definition->second );
                    }
                }
                if( cursor != SEEX * SEEY ) {
                    continue;
                }
                if( z == 0 ) {
                    ground |= part;
                    // The saved ground replaces estimates for this submap at
                    // all heights. Retain estimates for neighboring gaps.
                    result.patches.erase( std::remove_if( result.patches.begin(), result.patches.end(),
                    [&]( const patch &p ) {
                        return p.provenance != source::loaded && p.provenance != source::saved &&
                               project_to<coords::sm>( p.position ).xy() == point_abs_sm( sx, sy );
                    } ), result.patches.end() );
                }
                for( auto &surface : surfaces ) {
                    result.patches.push_back( std::move( surface ) );
                }
            }
        }
    } catch( const std::exception & ) {
        // Saves can be replaced while a job is reading. Keep available
        // observations and let the normal regional refresh retry.
    }
}

bool same_surface( const patch &a, const patch &b )
{
    return a.position.z() == b.position.z() && a.type == b.type && a.provenance == b.provenance &&
           a.material == b.material && a.roof == b.roof && a.height == b.height;
}

// Merge exact neighbors while retaining boundaries between roads, water,
// provenance and storeys. The worker has no references to live game state.
void merge( std::vector<patch> &surfaces, bool horizontal )
{
    const auto axis = [horizontal]( const patch &p ) {
        return horizontal ? p.position.x() : p.position.y();
    };
    const auto cross = [horizontal]( const patch &p ) {
        return horizontal ? p.position.y() : p.position.x();
    };
    const auto extent = [horizontal]( const patch &p ) {
        return horizontal ? p.depth : p.width;
    };
    std::sort( surfaces.begin(), surfaces.end(), [&]( const patch &a, const patch &b ) {
        return std::tuple( a.position.z(), a.type, a.provenance, std::string_view( a.material ),
                           std::string_view( a.roof ), a.height, cross( a ), extent( a ), axis( a ) ) <
               std::tuple( b.position.z(), b.type, b.provenance, std::string_view( b.material ),
                           std::string_view( b.roof ), b.height, cross( b ), extent( b ), axis( b ) );
    } );
    auto out = surfaces.begin();
    for( auto &part : surfaces ) {
        if( out != surfaces.begin() ) {
            auto &prev = *( out - 1 );
            auto &length = horizontal ? prev.width : prev.depth;
            if( part.type != surface::tower && same_surface( prev, part ) && cross( prev ) == cross( part ) &&
                extent( prev ) == extent( part ) && axis( prev ) + length == axis( part ) ) {
                length += horizontal ? part.width : part.depth;
                continue;
            }
        }
        if( &*out != &part ) {
            *out = std::move( part );
        }
        ++out;
    }
    surfaces.erase( out, surfaces.end() );
}

std::vector<patch> assemble_node( request &input, int x, int y, int side, int lod )
{
    if( side == 1 ) {
        auto patches = std::move( input.columns[y * region_width + x].patches );
        if( lod >= 3 ) {
            for( auto &part : patches ) {
                if( part.type == surface::canopy ) {
                    part.material = "t_tree";
                }
            }
        }
        merge( patches, true );
        merge( patches, false );
        return patches;
    }
    std::vector<patch> patches;
    const int half = side / 2;
    for( const auto &child : { key{ x, y }, key{ x + half, y }, key{ x, y + half },
                               key{ x + half, y + half } } ) {
        auto next = assemble_node( input, child.first, child.second, half, lod );
        patches.insert( patches.end(), std::make_move_iterator( next.begin() ),
                        std::make_move_iterator( next.end() ) );
    }
    if( lod >= ( side == region_width ? 3 : 2 ) ) {
        merge( patches, true );
        merge( patches, false );
    }
    return patches;
}

// At the farthest LOD, retain the footprint and roof but collapse aligned
// wall storeys into one facade.
void merge_wall_storeys( std::vector<patch> &patches )
{
    const auto first = std::partition( patches.begin(), patches.end(), []( const patch &p ) {
        return p.type != surface::building;
    } );
    const auto footprint = []( const patch &p ) {
        return std::tuple( p.position.x(), p.position.y(), p.width, p.depth, p.provenance,
                           std::string_view( p.material ), std::string_view( p.roof ) );
    };
    std::sort( first, patches.end(), [&]( const patch &a, const patch &b ) {
        return std::tuple( footprint( a ), a.position.z() ) < std::tuple( footprint( b ), b.position.z() );
    } );
    auto out = first;
    for( auto current = first; current != patches.end(); ++current ) {
        if( out != first ) {
            auto &previous = *( out - 1 );
            const int storeys = std::lround( previous.height / fp3d_camera::floor_height );
            if( previous.roof.empty() && footprint( previous ) == footprint( *current ) &&
                previous.position.z() + storeys == current->position.z() ) {
                const int upper_storeys = std::lround( current->height / fp3d_camera::floor_height );
                previous.height = ( storeys + upper_storeys ) * fp3d_camera::floor_height;
                continue;
            }
        }
        if( out != current ) {
            *out = std::move( *current );
        }
        ++out;
    }
    patches.erase( out, patches.end() );
}

void hide_interior_faces( region &area )
{
    if( std::none_of( area.patches.begin(), area.patches.end(), []( const patch &p ) {
        return p.type == surface::building;
    } ) ) {
        return;
    }
    const int side = area.side;
    std::vector<unsigned char> columns( ( OVERMAP_HEIGHT + 1 ) * side * side, 0 );
    const auto index = [side]( int x, int y, int z ) {
        return ( z * side + y ) * side + x;
    };
    for( const auto &p : area.patches ) {
        if( p.type != surface::building ) {
            continue;
        }
        const auto local = p.position - area.position;
        const auto storeys = static_cast<unsigned char>( std::lround( p.height / fp3d_camera::floor_height ) );
        for( int y = local.y(); y < local.y() + p.depth; ++y ) {
            for( int x = local.x(); x < local.x() + p.width; ++x ) {
                auto &high = columns[index( x, y, local.z() )];
                high = std::max( high, storeys );
            }
        }
    }
    for( auto &p : area.patches ) {
        if( p.type != surface::building ) {
            continue;
        }
        const auto p0 = p.position - area.position;
        const int x1 = p0.x() + p.width;
        const int y1 = p0.y() + p.depth;
        const int storeys = std::lround( p.height / fp3d_camera::floor_height );
        const auto covered = [&]( int x, int y ) {
            return x >= 0 && y >= 0 && x < side && y < side &&
                   columns[index( x, y, p0.z() )] >= storeys;
        };
        bool north = true, east = true, south = true, west = true;
        for( int x = p0.x(); x < x1; ++x ) {
            north &= covered( x, p0.y() - 1 );
            south &= covered( x, y1 );
        }
        for( int y = p0.y(); y < y1; ++y ) {
            east &= covered( x1, y );
            west &= covered( p0.x() - 1, y );
        }
        p.hidden_sides = north | ( east << 1 ) | ( south << 2 ) | ( west << 3 );
    }
}

std::shared_ptr<const region> build( request input, int lod, const std::atomic_uint &generation,
                                    unsigned ticket, saved_overmaps &overmaps )
{
    auto output = std::make_shared<region>();
    output->position = tripoint_abs_ms( input.id.first * region_side, input.id.second * region_side, 0 );
    output->side = region_side;
    output->lod = lod;
    output->height = 0.f;
    std::uint64_t signature = fingerprint( {} );
    const auto hash = [&]( auto number ) {
        signature = fingerprint( { reinterpret_cast<const char *>( &number ), sizeof( number ) }, signature );
    };
    for( int i = 0; i < region_width * region_width; ++i ) {
        if( generation.load( std::memory_order_relaxed ) != ticket ) {
            return {};
        }
        auto &entry = input.columns[i];
        const tripoint_abs_omt omt( input.id.first * region_width + i % region_width,
                                    input.id.second * region_width + i / region_width, 0 );
        if( !entry.overmap_present && entry.loaded != 15u ) {
            append_saved_overmap( entry, omt, input.world, overmaps );
        }
        append_saved( entry, omt, *input.world );
        for( const auto &part : entry.patches ) {
            hash( part.position.x() );
            hash( part.position.y() );
            hash( part.position.z() );
            hash( part.width );
            hash( part.depth );
            hash( part.type );
            hash( part.provenance );
            hash( part.height );
            hash( part.material.size() );
            signature = fingerprint( part.material, signature );
            hash( part.roof.size() );
            signature = fingerprint( part.roof, signature );
        }
    }
    output->version = signature;
    const auto file = input.world->cache / ( std::to_string( input.id.first ) + "." +
                      std::to_string( input.id.second ) + "." + std::to_string( lod ) + ".chlod" );
    if( !input.persistent || !restore_cache( file, *output ) ) {
        output->patches = assemble_node( input, 0, 0, region_width, lod );
        if( lod == 4 ) {
            merge_wall_storeys( output->patches );
        }
        hide_interior_faces( *output );
        if( input.persistent && !output->patches.empty() &&
            generation.load( std::memory_order_relaxed ) == ticket ) {
            store_cache( file, *output );
        }
    }
    if( output->patches.capacity() > 2 * output->patches.size() ) {
        output->patches.shrink_to_fit();
    }
    output->bytes = sizeof( region ) + output->patches.capacity() * sizeof( patch );
    std::unordered_set<std::string_view> seen;
    for( size_t i = 0; i < output->patches.size(); ++i ) {
        const auto &part = output->patches[i];
        output->bytes += part.material.capacity() + part.roof.capacity();
        const bool material = !part.material.empty() && seen.insert( part.material ).second;
        const bool roof = !part.roof.empty() && seen.insert( part.roof ).second;
        if( material || roof ) {
            output->material_patches.push_back( i );
        }
        output->height = std::max( output->height, part.position.z() * fp3d_camera::floor_height +
                                   std::max( part.height, fp3d_camera::floor_height ) );
    }
    output->bytes += output->material_patches.capacity() * sizeof( size_t );
    return output;
}

int choose_lod( float distance, int previous, bool hysteresis )
{
    static constexpr std::array limits{ 120.f, 300.f, 800.f };
    if( !hysteresis || previous == 0 ) {
        return 1 + static_cast<int>( std::lower_bound( limits.begin(), limits.end(), distance ) -
                                     limits.begin() );
    }
    int lod = std::clamp( previous, 1, 4 );
    while( lod < 4 && distance > limits[lod - 1] * 1.08f ) {
        ++lod;
    }
    while( lod > 1 && distance < limits[lod - 2] * .92f ) {
        --lod;
    }
    return lod;
}
} // namespace

mode selected_mode()
{
    if( !get_option<bool>( "FP3D_LANDSCAPE" ) ) {
        return mode::off;
    }
    return get_option<std::string>( "FP3D_LANDSCAPE_DETAIL" ) == "advanced" ?
           mode::advanced : mode::legacy;
}

struct lod_transition {
    std::shared_ptr<const region> previous;
    std::array<unsigned char, region_width * region_width> buildings;
    std::array<unsigned char, region_width * region_width> canopy;
};

const region *visible_region::previous() const
{
    return transition ? transition->previous.get() : nullptr;
}

bool visible_region::includes( const patch &part, bool previous_mesh ) const
{
    if( !transition || ( part.type != surface::building && part.type != surface::canopy ) ) {
        return !previous_mesh;
    }
    const auto local = part.position - data->position;
    const auto &phase = part.type == surface::building ? transition->buildings : transition->canopy;
    const unsigned replace_at = phase[( local.y() / omt_side ) * region_width + local.x() / omt_side];
    return previous_mesh ? step < replace_at : step >= replace_at;
}

namespace
{
constexpr unsigned transition_steps = 4;
constexpr auto transition_step_time = std::chrono::milliseconds( 45 );
} // namespace

std::shared_ptr<const lod_transition> plan_lod_transition( std::shared_ptr<const region> previous,
        const region &next )
{
    if( !previous || previous->lod == next.lod || previous->version != next.version ||
        previous->position != next.position || previous->side != region_side || next.side != region_side ) {
        return {};
    }
    using cells = std::array<unsigned char, region_width * region_width>;
    const auto phases_for = [&]( surface kind ) -> std::optional<cells> {
        cells parents;
        std::iota( parents.begin(), parents.end(), 0 );
        bool has_surface = false;
        const auto root = [&]( int index ) {
            while( index != parents[index] ) {
                index = parents[index];
            }
            return index;
        };
        // A patch can cover several cells. Keep its entire footprint on the
        // same phase in both meshes so a building or canopy is never split.
        for( const region *area : { previous.get(), &next } ) {
            for( const auto &part : area->patches ) {
                if( part.type != kind ) {
                    continue;
                }
                has_surface = true;
                const auto local = part.position - area->position;
                const int x0 = local.x() / omt_side;
                const int y0 = local.y() / omt_side;
                const int x1 = ( local.x() + part.width - 1 ) / omt_side;
                const int y1 = ( local.y() + part.depth - 1 ) / omt_side;
                const int anchor = y0 * region_width + x0;
                for( int y = y0; y <= y1; ++y ) {
                    for( int x = x0; x <= x1; ++x ) {
                        const int first = root( anchor );
                        const int other = root( y * region_width + x );
                        parents[std::max( first, other )] = std::min( first, other );
                    }
                }
            }
        }
        if( !has_surface ) {
            return std::nullopt;
        }
        static constexpr cells order{ 0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5 };
        const auto offset = ( static_cast<unsigned>( next.position.x() / region_side ) +
                              static_cast<unsigned>( next.position.y() / region_side ) * 3u ) % transition_steps;
        cells phases;
        for( size_t i = 0; i < phases.size(); ++i ) {
            phases[i] = 1 + ( order[root( i )] / transition_steps + offset ) % transition_steps;
        }
        return phases;
    };
    const auto buildings = phases_for( surface::building );
    const auto canopy = previous->lod <= 2 || next.lod <= 2 ? phases_for( surface::canopy ) : std::nullopt;
    if( !buildings && !canopy ) {
        return {};
    }
    return std::make_shared<lod_transition>( lod_transition{ std::move( previous ),
            buildings.value_or( cells{} ), canopy.value_or( cells{} ) } );
}

namespace
{
struct region_result {
    std::shared_ptr<const region> data;
    std::shared_ptr<const lod_transition> transition;
};
} // namespace

struct manager::state {
    struct entry {
        std::shared_ptr<const region> data;
        std::shared_ptr<const lod_transition> transition;
        clock::time_point transition_start{};
        clock::time_point refresh{};
        size_t bytes = 0;
        size_t transition_bytes = 0;
    };
    std::map<key, entry> regions;
    std::optional<request> capture;
    std::optional<key> pending;
    bool pending_handoff = false;
    std::optional<region_result> ready;
    clock::time_point ready_since{};
    far_frame_budget frame_budget;
    std::vector<visible_region> visible;
    float visible_east = 0;
    float visible_south = 0;
    bool visibility_dirty = true;
    std::shared_ptr<const world_data> world;
    preview_cache previews;
    size_t bytes = 0;
    unsigned active_transitions = 0;
    key camera_region{};
    int previous_distance = 0;
    std::optional<terrain_bounds> near_terrain;
    std::set<key> exposed;
    std::set<key> deferred;
    clock::time_point next_search{};
    clock::time_point idle_until{};
    float last_eye_height = 0;
    float last_error_scale = 0;
    bool last_hysteresis = false;

    void finish_transition( entry &area ) {
        if( area.transition ) {
            visibility_dirty = true;
            bytes -= area.transition_bytes;
            --active_transitions;
            area.transition.reset();
            area.transition_bytes = 0;
        }
    }
};

struct manager::scheduler {
    struct job {
        request input;
        std::shared_ptr<const region> previous;
        int lod;
        unsigned ticket;
    };
    std::mutex mutex;
    std::condition_variable wake;
    std::optional<job> queued;
    std::optional<region_result> completed;
    std::atomic_uint generation{ 0 };
    bool stopping = false;
    bool purge_overmaps = false;
    std::thread worker;

    scheduler() : worker( [this]() {
        saved_overmaps overmaps;
        for( ;; ) {
            std::unique_lock<std::mutex> lock( mutex );
            wake.wait( lock, [&]() { return stopping || purge_overmaps || queued.has_value(); } );
            if( stopping ) {
                return;
            }
            if( purge_overmaps ) {
                overmaps = {};
                purge_overmaps = false;
            }
            if( !queued ) {
                continue;
            }
            job current = std::move( *queued );
            queued.reset();
            lock.unlock();
            region_result result;
            result.data = build( std::move( current.input ), current.lod, generation, current.ticket, overmaps );
            if( result.data && current.previous && generation.load( std::memory_order_relaxed ) == current.ticket ) {
                result.transition = plan_lod_transition( std::move( current.previous ), *result.data );
            }
            lock.lock();
            if( current.ticket == generation.load( std::memory_order_relaxed ) ) {
                completed.emplace( std::move( result ) );
            }
        }
    } ) {}

    ~scheduler() {
        {
            std::lock_guard<std::mutex> lock( mutex );
            generation.fetch_add( 1, std::memory_order_relaxed );
            stopping = true;
        }
        wake.notify_one();
        worker.join();
    }

    void cancel( bool drop_world = false ) {
        {
            std::lock_guard<std::mutex> lock( mutex );
            generation.fetch_add( 1, std::memory_order_relaxed );
            queued.reset();
            completed.reset();
            purge_overmaps |= drop_world;
        }
        wake.notify_one();
    }

    void submit( request input, int lod, std::shared_ptr<const region> previous ) {
        {
            std::lock_guard<std::mutex> lock( mutex );
            queued.emplace( job{ std::move( input ), std::move( previous ), lod,
                                 generation.load( std::memory_order_relaxed ) } );
        }
        wake.notify_one();
    }

    std::optional<region_result> poll() {
        std::lock_guard<std::mutex> lock( mutex );
        return std::exchange( completed, std::nullopt );
    }
};

manager::manager() = default;
manager::~manager() = default;

void manager::clear()
{
    if( state_ ) {
        scheduler_->cancel( true );
    }
    state_.reset();
}

void manager::invalidate( const tripoint_abs_ms &position )
{
    if( !state_ ) {
        return;
    }
    const key id{ floor_div( position.x(), region_side ), floor_div( position.y(), region_side ) };
    auto &s = *state_;
    if( const auto found = s.regions.find( id ); found != s.regions.end() ) {
        s.finish_transition( found->second );
        found->second.refresh = {};
    }
    s.deferred.erase( id );
    s.next_search = {};
    if( s.capture && s.capture->id == id ) {
        s.capture.reset();
    }
    if( s.pending && *s.pending == id ) {
        scheduler_->cancel();
        s.pending.reset();
        s.ready.reset();
    }
}

const std::vector<visible_region> &manager::visible() const
{
    static const std::vector<visible_region> empty;
    return state_ ? state_->visible : empty;
}

bool manager::update( const tripoint_abs_ms &origin, const std::optional<terrain_bounds> &near_terrain,
                      float eye_x, float eye_y, float yaw, float eye_height, int viewport_height,
                      int distance, int quality, int budget, bool lod_hysteresis, bool animate_lod,
                      bool persistent, bool foreground_busy )
{
    fp3d_regression::turn_probe timing( "horizons_update" );
    if( !state_ ) {
        if( !world_generator || !world_generator->active_world ) {
            return false;
        }
        auto world = std::make_shared<world_data>();
        world->root = PATH_INFO::world_base_save_path().get_unrelative_path();
        world->cache = PATH_INFO::user_dir_path().get_unrelative_path() / "cache" / "horizons" /
                       std::to_string( fingerprint( world->root.generic_u8string() ) );
        world->compressed = world_generator->active_world->has_compression_enabled();
        world->terrain.reserve( ter_t::count() );
        for( size_t i = 0; i < ter_t::count(); ++i ) {
            const auto &terrain = ter_id( i ).obj();
            world->terrain.emplace( terrain.id.str(), describe( terrain ) );
        }
        const auto &all_overmap_terrain = overmap_terrains::get_all();
        const auto &migrations = overmap::terrain_id_migrations();
        world->overmap.reserve( all_overmap_terrain.size() + migrations.size() );
        for( const auto &terrain : all_overmap_terrain ) {
            world->overmap.emplace( terrain.id.str(), describe( terrain ) );
        }
        for( const auto &[obsolete, replacement] : migrations ) {
            const oter_str_id id( replacement );
            if( id.is_valid() ) {
                world->overmap.insert_or_assign( obsolete, describe( id.obj() ) );
            }
        }
        state_ = std::make_unique<state>();
        state_->world = std::move( world );
        if( !scheduler_ ) {
            scheduler_ = std::make_unique<scheduler>();
        }
    }
    auto &s = *state_;
    const auto now = clock::now();
    s.frame_budget.begin_frame();
    const float east = origin.x() + eye_x;
    const float south = origin.y() + eye_y;
    const key camera_region{ floor_div( static_cast<int>( std::floor( east ) ), region_side ),
                             floor_div( static_cast<int>( std::floor( south ) ), region_side ) };
    if( camera_region != s.camera_region || distance != s.previous_distance ) {
        s.visibility_dirty = true;
        s.camera_region = camera_region;
        s.previous_distance = distance;
        s.deferred.clear();
        s.next_search = {};
    }
    const auto region_distance = [&]( const key &id ) {
        return std::hypot( std::max( 0.f, std::abs( ( id.first + .5f ) * region_side - east ) -
                                     region_side * .5f ),
                           std::max( 0.f, std::abs( ( id.second + .5f ) * region_side - south ) -
                                     region_side * .5f ) );
    };
    ::erase_if( s.exposed, [&]( const key &id ) {
        return region_distance( id ) > distance;
    } );
    if( near_terrain && s.near_terrain && ( near_terrain->p_min != s.near_terrain->p_min ||
                                          near_terrain->p_max != s.near_terrain->p_max ) ) {
        // Refresh the strip handed from the loaded map to the distant mesh.
        // Keep drawing cached geometry while the budgeted job reads real submaps.
        // An optional partially sampled LOD must not block this strip.
        if( s.capture && !s.capture->native_handoff ) {
            s.capture.reset();
        }
        for( const auto &piece : outside_terrain( *s.near_terrain, *near_terrain ) ) {
            if( piece.p_min.x() >= piece.p_max.x() || piece.p_min.y() >= piece.p_max.y() ) {
                continue;
            }
            const int last_x = floor_div( piece.p_max.x() - 1, region_side );
            const int last_y = floor_div( piece.p_max.y() - 1, region_side );
            for( int y = floor_div( piece.p_min.y(), region_side ); y <= last_y; ++y ) {
                for( int x = floor_div( piece.p_min.x(), region_side ); x <= last_x; ++x ) {
                    const key id{ x, y };
                    if( region_distance( id ) <= distance ) {
                        s.exposed.insert( id );
                        s.deferred.erase( id );
                    }
                }
            }
        }
        s.next_search = {};
    }
    s.near_terrain = near_terrain;
    const float error_scale = ( 1.6f - .28f * quality ) * 960.f / std::max( 360, viewport_height );
    // A completed search remains valid until a near refresh expires or
    // the inputs to visibility / desired_lod change. Keep the original
    // 120 ms polling limit during movement.
    if( s.next_search == clock::time_point{} || east != s.visible_east || south != s.visible_south ||
        eye_height != s.last_eye_height || error_scale != s.last_error_scale ||
        lod_hysteresis != s.last_hysteresis ) {
        s.idle_until = {};
    }
    s.last_eye_height = eye_height;
    s.last_error_scale = error_scale;
    s.last_hysteresis = lod_hysteresis;
    const auto desired_lod = [&]( float range, int previous ) {
        return choose_lod( std::hypot( range, eye_height ) * error_scale, previous, lod_hysteresis );
    };
    bool updated = false;
    if( s.pending ) {
        const float incoming_range = region_distance( *s.pending );
        if( incoming_range > distance ) {
            scheduler_->cancel();
            s.pending.reset();
            s.ready.reset();
        } else {
            if( !s.ready ) {
                s.ready = scheduler_->poll();
                if( s.ready ) {
                    s.ready_since = now;
                }
            }
            const bool urgent = s.pending_handoff || incoming_range < region_side ||
                                !s.exposed.empty();
            if( s.ready && !s.frame_budget.may_publish( now, s.ready_since, foreground_busy, urgent ) ) {
                fp3d_regression::stage_sample( "horizons_publish_deferred", 0 );
            }
            if( s.ready && s.frame_budget.may_publish( now, s.ready_since, foreground_busy, urgent ) ) {
                if( !urgent ) {
                    s.frame_budget.published();
                }
                auto result = std::exchange( s.ready, std::nullopt );
                fp3d_regression::turn_probe publication( "horizons_publish" );
                const auto existing = s.regions.find( *s.pending );
                if( result->data && existing != s.regions.end() &&
                    existing->second.data->version == result->data->version &&
                    desired_lod( incoming_range, existing->second.data->lod ) != result->data->lod ) {
                    result->data.reset();
                    s.next_search = {};
                }
                if( result->data ) {
                    auto &entry = s.regions[*s.pending];
                    if( !entry.data || entry.data->lod != result->data->lod ||
                        entry.data->version != result->data->version ) {
                        constexpr size_t memory_limit = 128 * 1024 * 1024;
                        const size_t bytes = result->data->bytes;
                        s.finish_transition( entry );
                        while( s.bytes + bytes - entry.bytes > memory_limit ) {
                            auto farthest = s.regions.end();
                            float farthest_distance = incoming_range;
                            for( auto it = s.regions.begin(); it != s.regions.end(); ++it ) {
                                const float candidate_distance = region_distance( it->first );
                                if( it->first != *s.pending && candidate_distance > farthest_distance ) {
                                    farthest = it;
                                    farthest_distance = candidate_distance;
                                }
                            }
                            if( farthest == s.regions.end() ) {
                                break;
                            }
                            s.deferred.insert( farthest->first );
                            s.finish_transition( farthest->second );
                            s.bytes -= farthest->second.bytes;
                            s.regions.erase( farthest );
                            s.visibility_dirty = true;
                        }
                        if( s.bytes + bytes - entry.bytes <= memory_limit ) {
                            constexpr unsigned max_transitions = 4;
                            if( animate_lod && result->transition && result->transition->previous == entry.data &&
                                s.active_transitions < max_transitions &&
                                s.bytes + bytes + sizeof( lod_transition ) <= memory_limit ) {
                                entry.transition = std::move( result->transition );
                                entry.transition_start = now;
                                entry.transition_bytes = entry.bytes + sizeof( lod_transition );
                                s.bytes += entry.transition_bytes;
                                ++s.active_transitions;
                            }
                            s.bytes += bytes;
                            s.bytes -= entry.bytes;
                            entry.bytes = bytes;
                            entry.data = std::move( result->data );
                            updated = true;
                        } else {
                            s.deferred.insert( *s.pending );
                        }
                    }
                    entry.refresh = now + std::chrono::seconds( 8 );
                    if( !entry.data ) {
                        s.regions.erase( *s.pending );
                    }
                }
                s.pending.reset();
            }
        }
    }
    if( s.capture && region_distance( s.capture->id ) > distance ) {
        s.capture.reset();
    }
    if( !s.capture && !s.pending && now >= s.next_search && now >= s.idle_until ) {
        auto next_refresh = now + std::chrono::seconds( 8 );
        const float angle = yaw * 3.14159265358979323846f / 180.f;
        const float forward_x = -std::sin( angle );
        const float forward_y = -std::cos( angle );
        const int left = floor_div( static_cast<int>( std::floor( east ) ) - distance, region_side );
        const int top = floor_div( static_cast<int>( std::floor( south ) ) - distance, region_side );
        const int right = floor_div( static_cast<int>( std::ceil( east ) ) + distance, region_side );
        const int bottom = floor_div( static_cast<int>( std::ceil( south ) ) + distance, region_side );
        const auto score = [&]( const key &candidate, bool handoff ) -> std::optional<float> {
            const float range = region_distance( candidate );
            if( range > distance || s.deferred.count( candidate ) ) {
                return std::nullopt;
            }
            const auto existing = s.regions.find( candidate );
            if( !handoff && existing != s.regions.end() ) {
                const auto &entry = existing->second;
                if( range < region_side ) {
                    next_refresh = std::min( next_refresh, entry.refresh );
                }
                if( ( entry.transition && animate_lod ) ||
                    ( entry.refresh != clock::time_point{} &&
                      ( range >= region_side || entry.refresh > now ) &&
                      desired_lod( range, entry.data->lod ) == entry.data->lod ) ) {
                    return std::nullopt;
                }
            }
            const float dx = ( candidate.first + .5f ) * region_side - east;
            const float dy = ( candidate.second + .5f ) * region_side - south;
            return range - .2f * ( dx * forward_x + dy * forward_y ) +
                   ( existing == s.regions.end() ? 0.f : region_side );
        };
        std::optional<key> best;
        float priority = 0;
        for( const auto &id : s.exposed ) {
            if( id.first < left || id.first > right || id.second < top || id.second > bottom ) {
                continue;
            }
            const auto value = score( id, true );
            if( value && ( !best || std::tie( *value, id.second, id.first ) <
                           std::tie( priority, best->second, best->first ) ) ) {
                best = id;
                priority = *value;
            }
        }
        const bool handoff = best.has_value();
        if( !handoff ) {
            best = closest_request( camera_region.first, camera_region.second, region_side,
                                    left, top, right, bottom, [&]( int x, int y ) {
                return score( { x, y }, false );
            } );
        }
        if( best ) {
            s.capture = request{ *best, 0, {}, s.world, persistent, handoff };
            s.exposed.erase( *best );
        } else {
            s.next_search = now + std::chrono::milliseconds( 120 );
            s.idle_until = s.active_transitions ? now : next_refresh;
        }
    }
    const bool urgent_capture = s.capture &&
                                ( s.capture->native_handoff || region_distance( s.capture->id ) < region_side );
    if( s.capture && !s.frame_budget.may_capture( now, foreground_busy, urgent_capture ) ) {
        fp3d_regression::stage_sample( "horizons_capture_deferred", 0 );
    }
    if( s.capture && s.frame_budget.may_capture( now, foreground_busy, urgent_capture ) ) {
        fp3d_regression::turn_probe capture_timing( "horizons_capture" );
        s.frame_budget.captured( now, urgent_capture );
        auto &pending = *s.capture;
        const auto deadline = now + std::chrono::microseconds( budget * 600 );
        const bool throttle_capture = foreground_busy && !urgent_capture;
        if( throttle_capture ) {
            fp3d_regression::stage_sample( "horizons_capture_throttled", 0 );
        }
        const int step = throttle_capture ? 1 : budget * 2;
        const int end = std::min( pending.cursor + step, region_width * region_width );
        do {
            const int i = pending.cursor++;
            pending.columns[i] = extract( tripoint_abs_omt(
                                             pending.id.first * region_width + i % region_width,
                                             pending.id.second * region_width + i / region_width, 0 ), s.previews );
        } while( pending.cursor < end && clock::now() < deadline );
        if( pending.cursor == region_width * region_width ) {
            const float range = region_distance( pending.id );
            const auto existing = s.regions.find( pending.id );
            const int lod = desired_lod( range, existing == s.regions.end() ? 0 : existing->second.data->lod );
            auto previous = animate_lod && existing != s.regions.end() && existing->second.data->lod != lod ?
                            existing->second.data : nullptr;
            pending.persistent = persistent;
            s.pending = pending.id;
            s.pending_handoff = pending.native_handoff;
            scheduler_->submit( std::move( pending ), lod, std::move( previous ) );
            s.capture.reset();
        }
    }
    // Rotation only affects request priority and the renderer's frustum.
    // Keep polling jobs above, but leave unchanged published slots alone.
    if( !updated && !s.visibility_dirty && !s.active_transitions &&
        east == s.visible_east && south == s.visible_south ) {
        return false;
    }
    s.visible_east = east;
    s.visible_south = south;
    auto next = s.regions.begin();
    // Regions are iterated in stable key order. Reuse the published slots,
    // avoiding shared_ptr churn when only the transition phase changes.
    size_t visible_count = 0;
    while( next != s.regions.end() ) {
        const float range = region_distance( next->first );
        auto &entry = next->second;
        const auto elapsed = now - entry.transition_start;
        if( entry.transition && ( !animate_lod || range > distance ||
                                  elapsed >= transition_step_time * transition_steps ) ) {
            s.finish_transition( entry );
        }
        if( range > distance + region_side ) {
            s.bytes -= entry.bytes;
            next = s.regions.erase( next );
        } else {
            if( range <= distance ) {
                const auto step = entry.transition ? static_cast<unsigned>( elapsed / transition_step_time ) : 0u;
                if( visible_count == s.visible.size() ) {
                    s.visible.push_back( { entry.data, entry.transition, step } );
                    updated = true;
                } else {
                    auto &slot = s.visible[visible_count];
                    if( slot.data != entry.data || slot.transition != entry.transition ) {
                        slot = { entry.data, entry.transition, step };
                        updated = true;
                    } else {
                        slot.step = step;
                    }
                }
                ++visible_count;
            }
            ++next;
        }
    }
    // The atlas already contains both meshes. A phase change only changes
    // which geometry is drawn, so it does not invalidate material slots.
    if( visible_count < s.visible.size() ) {
        s.visible.resize( visible_count );
        updated = true;
    }
    s.visibility_dirty = false;
    return updated;
}
} // namespace fp3d_horizons
#endif
