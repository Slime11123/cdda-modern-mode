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
#include <optional>
#include <set>
#include <sstream>
#include <string_view>
#include <thread>
#include <tuple>
#include <unordered_map>
#include <utility>

#include <zstd/zstd.h>

#include "fp3d_camera.h"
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

terrain_profile describe( const ter_t &terrain )
{
    using flag = ter_furn_flag;
    return {
        terrain.is_null() || terrain.has_flag( flag::TFLAG_NO_FLOOR ),
        terrain.has_flag( flag::TFLAG_SWIMMABLE ),
        terrain.has_flag( flag::TFLAG_DEEP_WATER ),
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
};

struct request {
    key id;
    int cursor = 0;
    std::array<column, region_width * region_width> columns;
    std::shared_ptr<const world_data> world;
    bool persistent = false;
};

constexpr unsigned cache_format = 2;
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

std::string ground_material( const oter_t &terrain )
{
    const auto &id = terrain.get_type_id().str();
    if( terrain.is_ocean_shore() || id.find( "beach" ) != std::string::npos ) {
        return "t_sand";
    }
    if( terrain.is_wooded() || id.find( "swamp" ) != std::string::npos ) {
        return "t_dirt";
    }
    return "t_grass";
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
    const oter_id id = om ? om->ter( pos ) : oter_id();
    const oter_t *terrain = id == oter_id() ? nullptr : &id.obj();
    result.overmap_present = terrain != nullptr;
    const auto origin = project_to<coords::ms>( absolute );
    const auto special = om ? om->overmap_special_at( pos ) : std::nullopt;
    const source origin_type = special ? source::special : source::overmap;
    const bool river = terrain && ( terrain->is_river() || terrain->is_lake() || terrain->is_ocean() );
    const bool shallow = terrain && ( terrain->is_lake_shore() || terrain->is_ocean_shore() );
    const bool road = terrain && ( terrain->has_flag( oter_flags::road ) ||
                                   terrain->has_flag( oter_flags::highway ) ||
                                   terrain->has_flag( oter_flags::bridge ) );
    const bool rail = terrain && terrain->get_type_id().str().find( "railroad" ) != std::string::npos;
    static constexpr std::array directions{ om_direction::type::north, om_direction::type::east,
                                            om_direction::type::south, om_direction::type::west };
    const auto add = [&]( int x, int y, int z, int width, int depth, surface type,
                          const std::string &material, float height = 0, const std::string &roof = {} ) {
        result.patches.push_back( { origin + tripoint_rel_ms( x, y, z ), width, depth, type,
                                    origin_type, material, roof, height } );
    };
    const auto append_mapgen = [&]( int sx, int sy ) {
        bool base_ready = false;
        for( int z = 0; z <= OVERMAP_HEIGHT; ++z ) {
            const oter_id level = z == 0 ? id : om->ter( tripoint_om_omt( local, z ) );
            if( level == oter_id() || level.obj().get_type_id().str() == "open_air" ) {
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
            if( !terrain ) {
                continue;
            }
            if( append_mapgen( x, y ) ) {
                continue;
            }
            if( river || shallow ) {
                add( x, y, 0, SEEX, SEEY, shallow ? surface::water_shallow : surface::water_deep,
                     shallow ? "t_water_sh" : "t_water_dp" );
            } else {
                add( x, y, 0, SEEX, SEEY, surface::ground, ground_material( *terrain ) );
                if( terrain->is_wooded() ) {
                    add( x, y, 0, SEEX, SEEY, surface::canopy, "$plant:t_tree" );
                }
            }
            // Split road arms at the four submap boundaries so they agree
            // with adjacent real data, including partly loaded overmap tiles.
            if( road || rail ) {
                const int half_width = terrain->has_flag( oter_flags::highway ) ? 5 : rail ? 1 : 3;
                const auto intersects = [&]( int x0, int y0, int x1, int y1 ) {
                    x0 = std::max( x, x0 );
                    y0 = std::max( y, y0 );
                    x1 = std::min( x + SEEX, x1 );
                    y1 = std::min( y + SEEY, y1 );
                    if( x0 < x1 && y0 < y1 ) {
                        const bool bridge = terrain->has_flag( oter_flags::bridge );
                        add( x0, y0, bridge ? 1 : 0, x1 - x0, y1 - y0, surface::ground,
                             rail ? "t_railroad_track" : "t_pavement", .02f );
                    }
                };
                const int low = SEEX - half_width;
                const int high = SEEX + half_width;
                const bool linear = terrain->has_flag( oter_flags::line_drawing );
                for( int side = 0; side < 4; ++side ) {
                    const bool toward = terrain->has_connection( directions[side] ) ||
                                        ( !linear && terrain->get_rotation() % 2 == side % 2 );
                    if( toward ) {
                        intersects( side == 3 ? 0 : side == 1 ? high : low,
                                    side == 0 ? 0 : side == 2 ? high : low,
                                    side == 1 ? omt_side : side == 3 ? low : high,
                                    side == 2 ? omt_side : side == 0 ? low : high );
                    }
                }
                intersects( low, low, high, high );
            }
            if( road || rail || river || terrain->is_wooded() ) {
                continue;
            }
            const auto &name = terrain->get_type_id().str();
            const auto land = terrain->get_land_use_code().str();
            const bool tower = name.find( "radio_tower" ) != std::string::npos;
            if( tower ) {
                if( x == 0 && y == 0 ) {
                    for( int z = 0; z < 8; ++z ) {
                        add( SEEX - 1, SEEY - 1, z, 1, 1, surface::tower, "" );
                    }
                }
                continue;
            }
            if( land.compare( 0, 12, "residential_" ) != 0 && land != "commercial" &&
                land != "industrial" && land != "urban_public_institutional" &&
                !terrain->has_flag( oter_flags::has_sidewalk ) ) {
                continue;
            }
            int floors = 1;
            for( int z = 1; z <= OVERMAP_HEIGHT; ++z ) {
                const oter_id upper = om->ter( tripoint_om_omt( local, z ) );
                if( upper == oter_id() ) {
                    break;
                }
                const auto &upper_name = upper.obj().get_type_id().str();
                if( upper_name == "open_air" || upper_name == "field" ||
                    upper_name.find( "roof" ) != std::string::npos ) {
                    break;
                }
                ++floors;
            }
            const auto wall = land == "residential_low" ? "t_wall_wood" :
                              land == "industrial" ? "t_wall_metal" : "t_brick_wall";
            const auto roof = land == "residential_low" ? "t_shingle_flat_roof" : "t_flat_roof";
            const auto continues = [&]( int dx, int dy ) {
                if( !special ) {
                    return false;
                }
                const tripoint_om_omt next( local.x() + dx, local.y() + dy, 0 );
                if( next.x() < 0 || next.y() < 0 || next.x() >= OMAPX || next.y() >= OMAPY ) {
                    return false;
                }
                return om->overmap_special_at( next ) == special;
            };
            const int setback_x = x == 0 && !continues( -1, 0 ) ? ( land == "commercial" ? 1 : 3 ) : 0;
            const int setback_y = y == 0 && !continues( 0, -1 ) ? 3 : 0;
            const int far_x = x != 0 && !continues( 1, 0 ) ? 3 : 0;
            const int far_y = y != 0 && !continues( 0, 1 ) ? 2 : 0;
            add( x + setback_x, y + setback_y, 0, SEEX - setback_x - far_x,
                 SEEY - setback_y - far_y, surface::building, wall,
                 floors * fp3d_camera::floor_height, roof );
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

// Each saved overmap is opened on the worker. The cache only retains ground
// IDs for a few neighboring overmaps and never shares parsed game objects.
struct saved_overmaps {
    struct entry {
        std::vector<std::string> tiles;
        std::filesystem::file_time_type stamp;
        unsigned used;
    };
    std::shared_ptr<const world_data> world;
    std::map<point_abs_om, entry> maps;
    unsigned clock = 0;

    std::string_view ground( const std::shared_ptr<const world_data> &context,
                             const tripoint_abs_omt &omt ) {
        if( world != context ) {
            maps.clear();
            world = context;
        }
        point_abs_om position;
        point_om_omt local;
        std::tie( position, local ) = project_remain<coords::om>( omt.xy() );
        const auto filename = overmapbuffer::terrain_filename( position );
        const auto path = world->compressed ? world->root / "overmaps" / ( filename + ".zzip" ) :
                          world->root / filename;
        std::error_code error;
        const auto stamp = std::filesystem::last_write_time( path, error );
        if( error ) {
            return {};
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
            std::vector<std::string> tiles;
            try {
                if( !bytes.empty() ) {
                    if( bytes.front() == '#' ) {
                        const auto newline = bytes.find( '\n' );
                        bytes.erase( 0, newline == std::string::npos ? bytes.size() : newline + 1 );
                    }
                    const auto data = json_loader::from_string( std::move( bytes ) ).get_object();
                    data.allow_omitted_members();
                    const auto layers = data.get_array( "layers" );
                    if( layers.size() > OVERMAP_DEPTH ) {
                        const JsonArray ground = layers.get_array( OVERMAP_DEPTH );
                        tiles.reserve( OMAPX * OMAPY );
                        for( const JsonValue part : ground ) {
                            const JsonArray run = part;
                            if( run.size() != 2 ) {
                                break;
                            }
                            const int count = run.get_int( 1 );
                            if( count <= 0 || static_cast<size_t>( count ) > OMAPX * OMAPY - tiles.size() ) {
                                break;
                            }
                            tiles.insert( tiles.end(), count, run.get_string( 0 ) );
                        }
                    }
                }
            } catch( const std::exception & ) {
                tiles.clear();
            }
            if( tiles.size() != OMAPX * OMAPY ) {
                tiles.clear();
            }
            constexpr size_t max_overmaps = 4;
            if( existing == maps.end() && maps.size() == max_overmaps ) {
                const auto oldest = std::min_element( maps.begin(), maps.end(), []( const auto &a, const auto &b ) {
                    return a.second.used < b.second.used;
                } );
                maps.erase( oldest );
            }
            existing = maps.insert_or_assign( position, entry{ std::move( tiles ), stamp, 0 } ).first;
        }
        existing->second.used = ++clock;
        const auto &tiles = existing->second.tiles;
        return tiles.empty() ? std::string_view{} : tiles[local.y() * OMAPX + local.x()];
    }
};

void append_saved_overmap( column &result, const tripoint_abs_omt &omt, std::string_view id )
{
    if( id.empty() || id == "null" || id == "open_air" ) {
        return;
    }
    const auto contains = [&]( std::string_view part ) {
        return id.find( part ) != id.npos;
    };
    const bool water = contains( "river" ) || contains( "lake_surface" ) || contains( "ocean_surface" );
    const bool wooded = contains( "forest" );
    const bool sand = contains( "beach" );
    const bool road = id.substr( 0, 5 ) == "road_" || id.substr( 0, 8 ) == "highway_";
    const bool settlement = contains( "house" ) || contains( "office" ) || contains( "apartment" );
    const auto base = project_to<coords::ms>( omt );
    for( int y = 0; y < 2; ++y ) {
        for( int x = 0; x < 2; ++x ) {
            if( result.loaded & ( 1u << ( x + 2 * y ) ) ) {
                continue;
            }
            const auto position = base + tripoint_rel_ms( x * SEEX, y * SEEY, 0 );
            result.patches.push_back( { position, SEEX, SEEY, water ? surface::water_deep : surface::ground,
                                        source::overmap, water ? "t_water_dp" : road ? "t_pavement" :
                                        sand ? "t_sand" : wooded ? "t_dirt" : "t_grass", {}, 0 } );
            if( wooded ) {
                result.patches.push_back( { position, SEEX, SEEY, surface::canopy, source::overmap,
                                            "$plant:t_tree", {}, 0 } );
            }
            if( settlement ) {
                result.patches.push_back( { position + tripoint_rel_ms( 2, 2, 0 ), SEEX - 2, SEEY - 2,
                                            surface::building, source::overmap, "t_brick_wall", "t_flat_roof",
                                            fp3d_camera::floor_height * ( contains( "apartment" ) ? 3 : 1 ) } );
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
    std::vector<patch> merged;
    merged.reserve( surfaces.size() );
    for( auto &part : surfaces ) {
        if( !merged.empty() ) {
            auto &prev = merged.back();
            auto &length = horizontal ? prev.width : prev.depth;
            if( part.type != surface::tower && same_surface( prev, part ) && cross( prev ) == cross( part ) &&
                extent( prev ) == extent( part ) && axis( prev ) + length == axis( part ) ) {
                length += horizontal ? part.width : part.depth;
                continue;
            }
        }
        merged.push_back( std::move( part ) );
    }
    surfaces = std::move( merged );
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
            append_saved_overmap( entry, omt, overmaps.ground( input.world, omt ) );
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
        hide_interior_faces( *output );
        if( input.persistent && !output->patches.empty() &&
            generation.load( std::memory_order_relaxed ) == ticket ) {
            store_cache( file, *output );
        }
    }
    for( const auto &part : output->patches ) {
        output->height = std::max( output->height, part.position.z() * fp3d_camera::floor_height +
                                   std::max( part.height, fp3d_camera::floor_height ) );
    }
    return output;
}

int choose_lod( float distance, int previous )
{
    static constexpr std::array limits{ 120.f, 300.f, 800.f };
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

struct manager::state {
    struct entry {
        std::shared_ptr<const region> data;
        clock::time_point refresh{};
        size_t bytes = 0;
    };
    std::map<key, entry> regions;
    std::optional<request> capture;
    std::optional<key> pending;
    std::vector<std::shared_ptr<const region>> visible;
    std::shared_ptr<const world_data> world;
    preview_cache previews;
    size_t bytes = 0;
    key camera_region{};
    int previous_distance = 0;
    std::set<key> deferred;
    clock::time_point next_search{};
};

struct manager::scheduler {
    struct job {
        request input;
        int lod;
        unsigned ticket;
    };
    std::mutex mutex;
    std::condition_variable wake;
    std::optional<job> queued;
    std::optional<std::shared_ptr<const region>> completed;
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
            auto result = build( std::move( current.input ), current.lod, generation, current.ticket, overmaps );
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

    void submit( request input, int lod ) {
        {
            std::lock_guard<std::mutex> lock( mutex );
            queued.emplace( job{ std::move( input ), lod, generation.load( std::memory_order_relaxed ) } );
        }
        wake.notify_one();
    }

    std::optional<std::shared_ptr<const region>> poll() {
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
    }
}

const std::vector<std::shared_ptr<const region>> &manager::visible() const
{
    static const std::vector<std::shared_ptr<const region>> empty;
    return state_ ? state_->visible : empty;
}

bool manager::update( const tripoint_abs_ms &origin, float eye_x, float eye_y,
                      float yaw, float eye_height, int viewport_height, int distance, int quality,
                      int budget, bool persistent )
{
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
        state_ = std::make_unique<state>();
        state_->world = std::move( world );
        if( !scheduler_ ) {
            scheduler_ = std::make_unique<scheduler>();
        }
    }
    auto &s = *state_;
    const auto now = clock::now();
    const float east = origin.x() + eye_x;
    const float south = origin.y() + eye_y;
    const key camera_region{ floor_div( static_cast<int>( std::floor( east ) ), region_side ),
                             floor_div( static_cast<int>( std::floor( south ) ), region_side ) };
    if( camera_region != s.camera_region || distance != s.previous_distance ) {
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
    const float error_scale = ( 1.6f - .28f * quality ) * 960.f / std::max( 360, viewport_height );
    const auto desired_lod = [&]( float range, int previous ) {
        return choose_lod( std::hypot( range, eye_height ) * error_scale, previous );
    };
    bool updated = false;
    if( s.pending ) {
        if( region_distance( *s.pending ) > distance ) {
            scheduler_->cancel();
            s.pending.reset();
        } else if( auto result = scheduler_->poll() ) {
            if( *result ) {
                auto &entry = s.regions[*s.pending];
                if( !entry.data || entry.data->lod != ( *result )->lod ||
                    entry.data->version != ( *result )->version ) {
                    constexpr size_t memory_limit = 128 * 1024 * 1024;
                    size_t bytes = sizeof( region ) + ( *result )->patches.capacity() * sizeof( patch );
                    for( const auto &p : ( *result )->patches ) {
                        bytes += p.material.capacity() + p.roof.capacity();
                    }
                    const float incoming_range = region_distance( *s.pending );
                    while( s.bytes + bytes - entry.bytes > memory_limit ) {
                        auto farthest = s.regions.end();
                        float farthest_distance = incoming_range;
                        for( auto it = s.regions.begin(); it != s.regions.end(); ++it ) {
                            if( it->first != *s.pending && region_distance( it->first ) > farthest_distance ) {
                                farthest = it;
                                farthest_distance = region_distance( it->first );
                            }
                        }
                        if( farthest == s.regions.end() ) {
                            break;
                        }
                        s.deferred.insert( farthest->first );
                        s.bytes -= farthest->second.bytes;
                        s.regions.erase( farthest );
                    }
                    if( s.bytes + bytes - entry.bytes <= memory_limit ) {
                        s.bytes += bytes;
                        s.bytes -= entry.bytes;
                        entry.bytes = bytes;
                        entry.data = std::move( *result );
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
    if( s.capture && region_distance( s.capture->id ) > distance ) {
        s.capture.reset();
    }
    if( !s.capture && !s.pending && now >= s.next_search ) {
        const float angle = yaw * 3.14159265358979323846f / 180.f;
        const float forward_x = -std::sin( angle );
        const float forward_y = -std::cos( angle );
        float priority = static_cast<float>( distance * 3 );
        for( int y = floor_div( static_cast<int>( std::floor( south ) ) - distance, region_side );
             y <= floor_div( static_cast<int>( std::ceil( south ) ) + distance, region_side ); ++y ) {
            for( int x = floor_div( static_cast<int>( std::floor( east ) ) - distance, region_side );
                 x <= floor_div( static_cast<int>( std::ceil( east ) ) + distance, region_side ); ++x ) {
                const key candidate{ x, y };
                const float range = region_distance( candidate );
                if( range > distance || s.deferred.count( candidate ) ) {
                    continue;
                }
                const auto existing = s.regions.find( candidate );
                if( existing != s.regions.end() &&
                    desired_lod( range, existing->second.data->lod ) == existing->second.data->lod &&
                    existing->second.refresh != clock::time_point{} &&
                    ( range >= region_side || existing->second.refresh > now ) ) {
                    continue;
                }
                const float dx = ( x + .5f ) * region_side - east;
                const float dy = ( y + .5f ) * region_side - south;
                const float score = range - .2f * ( dx * forward_x + dy * forward_y ) +
                                    ( existing == s.regions.end() ? 0.f : region_side );
                if( score < priority ) {
                    priority = score;
                    s.capture = request{ candidate, 0, {}, s.world, persistent };
                }
            }
        }
        if( !s.capture ) {
            s.next_search = now + std::chrono::milliseconds( 120 );
        }
    }
    if( s.capture ) {
        auto &pending = *s.capture;
        const auto deadline = now + std::chrono::microseconds( budget * 600 );
        const int end = std::min( pending.cursor + budget * 2, region_width * region_width );
        do {
            const int i = pending.cursor++;
            pending.columns[i] = extract( tripoint_abs_omt(
                                             pending.id.first * region_width + i % region_width,
                                             pending.id.second * region_width + i / region_width, 0 ), s.previews );
        } while( pending.cursor < end && clock::now() < deadline );
        if( pending.cursor == region_width * region_width ) {
            const float range = region_distance( pending.id );
            const auto existing = s.regions.find( pending.id );
            const int lod = desired_lod( range, existing == s.regions.end() ? 1 : existing->second.data->lod );
            s.pending = pending.id;
            scheduler_->submit( std::move( pending ), lod );
            s.capture.reset();
        }
    }
    auto next = s.regions.begin();
    std::vector<std::shared_ptr<const region>> visible;
    visible.reserve( s.regions.size() );
    while( next != s.regions.end() ) {
        const float range = region_distance( next->first );
        if( range > distance + region_side ) {
            s.bytes -= next->second.bytes;
            next = s.regions.erase( next );
        } else {
            if( range <= distance ) {
                visible.push_back( next->second.data );
            }
            ++next;
        }
    }
    updated |= visible != s.visible;
    s.visible = std::move( visible );
    return updated;
}
} // namespace fp3d_horizons
#endif
