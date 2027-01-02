#include "realtime_game_save.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <optional>
#include <set>
#if defined(_WIN32)
#include "platform_win.h"
#else
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif
#include <fstream>
#include <sstream>
#include <string>
#include <system_error>

#include "calendar.h"
#include "debug.h"
#include "filesystem.h"
#include "json.h"
#include "json_file_path.h"
#include "json_loader.h"
#include "path_info.h"
#include "realtime_checkpoint.h"
#include "realtime_saved_seat.h"
#include "worldfactory.h"
#include "zzip.h"

namespace realtime
{
namespace fs = std::filesystem;

bool save_record_present( const fs::path &path )
{
    std::error_code error;
    return fs::is_regular_file( path, error ) && fs::file_size( path, error ) > 0 && !error;
}

std::optional<std::string> startup_character_id( const worldfactory &worlds,
        const std::string &world_name, const std::string &requested )
{
    const auto &entries = worlds.get_all_worlds();
    const auto found = entries.find( world_name );
    if( found == entries.end() || !found->second ) {
        return std::nullopt;
    }
    const WORLD &world = *found->second;
    const bool live = world.simulation_settings().mode == world_simulation_mode::modern_realtime;
    if( !requested.empty() ) {
        if( live && !world.save_exists( save_t::from_save_id( requested ) ) ) {
            return std::nullopt;
        }
        return requested;
    }
    if( world.world_saves.empty() ) {
        return std::nullopt;
    }
    // Directory order is unrelated to which character was last played. The
    // persisted ID also distinguishes two survivors with the same display name.
    if( live && worlds.last_world_name == world_name && !worlds.last_character_name.empty() &&
        world.save_exists( save_t::from_save_id( worlds.last_character_name ) ) ) {
        return worlds.last_character_name;
    }
    return world.world_saves.front().decoded_name();
}

std::optional<std::string> new_character_save_id( const WORLD &world, const std::string &name )
{
    if( name.empty() ) {
        return std::nullopt;
    }
    const auto directory = world.folder_path().get_unrelative_path();
    for( size_t index = 1; ; ++index ) {
        const auto id = index == 1 ? name : name + " (" + std::to_string( index ) + ")";
        const auto candidate = save_t::from_save_id( id );
        if( world.save_exists( candidate ) ) {
            continue;
        }
        // The menu only lists readable saves in the current compression format.
        // Also protect unlisted files and filesystem aliases on Windows.
        const auto file = directory / ( candidate.base_path() + SAVE_EXTENSION );
        std::error_code error;
        if( fs::exists( file, error ) ) {
            continue;
        }
        if( error ) {
            return std::nullopt;
        }
        auto compressed = file;
        compressed += zzip_suffix;
        if( fs::exists( compressed, error ) ) {
            continue;
        }
        if( error ) {
            return std::nullopt;
        }
        return id;
    }
}

bool read_local_seat( const JsonObject &record, saved_seat &seat )
{
    if( !record.has_object( "realtime_seat" ) ) {
        return false;
    }
    const auto obj = record.get_object( "realtime_seat" );
    obj.allow_omitted_members();
    return obj.get_int( "version", 0 ) == 1 &&
           obj.read( "vehicle", seat.chassis, false ) && obj.read( "part", seat.part, false ) &&
           obj.read( "forward", seat.forward, false ) && obj.read( "right", seat.right, false ) &&
           seat.valid();
}

bool valid_character_record( const JsonObject &record )
{
    saved_seat seat;
    if( record.has_member( "realtime_seat" ) && !read_local_seat( record, seat ) ) {
        return false;
    }
    if( !record.has_object( "player" ) || !record.has_int( "turn" ) ||
        !record.has_int( "levx" ) || !record.has_int( "levy" ) || !record.has_int( "levz" ) ||
        !record.has_int( "om_x" ) || !record.has_int( "om_y" ) ||
        ( record.has_member( "realtime_simulation" ) && !record.has_object( "realtime_simulation" ) ) ) {
        return false;
    }
    const JsonObject player = record.get_object( "player" );
    player.allow_omitted_members();
    return player.has_string( "name" );
}

bool valid_master_record( const JsonObject &record )
{
    if( record.has_member( "realtime_population" ) ) {
        if( !record.has_object( "realtime_population" ) ) {
            return false;
        }
        const auto population = record.get_object( "realtime_population" );
        population.allow_omitted_members();
        if( population.get_int( "version", 0 ) != 1 || !population.has_string( "owner" ) ||
            !population.has_array( "monsters" ) ) {
            return false;
        }
        for( const JsonValue entry : population.get_array( "monsters" ) ) {
            if( !entry.test_object() ) {
                return false;
            }
            const auto mon = entry.get_object();
            mon.allow_omitted_members();
            if( !mon.has_string( "typeid" ) || !mon.has_array( "location" ) ||
                mon.get_array( "location" ).size() != 3 ) {
                return false;
            }
        }
    }
    if( record.has_member( "realtime_world_scripts" ) ) {
        if( !record.has_object( "realtime_world_scripts" ) ) {
            return false;
        }
        const auto scripts = record.get_object( "realtime_world_scripts" );
        scripts.allow_omitted_members();
        if( scripts.get_int( "version", 0 ) != 1 || !scripts.has_object( "global_vals" ) ||
            !scripts.has_object( "unique_npcs" ) ||
            !scripts.has_array( "inactive_global_effect_on_condition_vector" ) ||
            !scripts.has_array( "queued_global_effect_on_conditions" ) ) {
            return false;
        }
        for( const JsonValue entry : scripts.get_array( "inactive_global_effect_on_condition_vector" ) ) {
            if( !entry.test_string() ) {
                return false;
            }
        }
        for( const JsonValue entry : scripts.get_array( "queued_global_effect_on_conditions" ) ) {
            if( !entry.test_object() ) {
                return false;
            }
            const auto job = entry.get_object();
            job.allow_omitted_members();
            if( !job.has_int( "time" ) || !job.has_string( "eoc" ) || !job.has_object( "context" ) ) {
                return false;
            }
        }
    }
    if( record.has_member( "realtime_world_clock" ) ) {
        if( !record.has_object( "realtime_world_clock" ) ) {
            return false;
        }
        const auto clock = record.get_object( "realtime_world_clock" );
        clock.allow_omitted_members();
        int day = 0;
        int season = 0;
        if( !clock.has_int( "turn" ) || !clock.has_int( "calendar_start" ) ||
            !clock.read( "initial_season", season, false ) || season < 0 || season >= NUM_SEASONS ||
            !clock.read( "day_minutes", day, false ) || !save_checkpoint::load( clock, day ) ) {
            return false;
        }
    }
    return record.has_int( "next_mission_id" ) && record.has_member( "next_npc_id" ) &&
           record.has_member( "factions" );
}

static bool check_plain_record( const fs::path &path, bool ( *validate )( const JsonObject & ) )
{
    if( !save_record_present( path ) ) {
        return false;
    }
    std::ifstream in( path, std::ios::binary );
    if( in.peek() == '#' ) {
        std::string header;
        std::getline( in, header );
    }
    std::ostringstream contents;
    contents << in.rdbuf();
    if( !contents || in.bad() ) {
        return false;
    }
    const JsonObject record = json_loader::from_string( contents.str() );
    record.allow_omitted_members();
    return validate( record );
}

bool can_quickload( const fs::path &character_file, bool compressed )
{
    try {
        if( !check_plain_record( character_file.parent_path() / SAVE_MASTER, valid_master_record ) ) {
            return false;
        }
        if( !compressed ) {
            return check_plain_record( character_file, valid_character_record );
        }
        fs::path archive = character_file;
        archive += zzip_suffix;
        // Only the quickload preflight is bounded. Normal loading still uses the
        // native archive reader, including its recovery of interrupted appends.
        constexpr size_t preflight_limit = 256ULL * 1024 * 1024;
        const auto bytes = zzip::read_file( archive, character_file.filename(), {}, preflight_limit );
        if( bytes.empty() ) {
            return false;
        }
        const JsonObject record = json_loader::from_string(
                                      std::string( reinterpret_cast<const char *>( bytes.data() ), bytes.size() ) );
        record.allow_omitted_members();
        return record.has_int( "savegame_loading_version" ) && valid_character_record( record );
    } catch( const std::exception &err ) {
        DebugLog( D_WARNING, DC_ALL ) << "Quickload validation failed: " << err.what();
        return false;
    }
}

pending_game_save::pending_game_save( const fs::path &character_file, bool compressed ) :
    character_path( character_file ), master_path( character_file.parent_path() / SAVE_MASTER ),
    compressed( compressed )
{
}

pending_game_save::~pending_game_save()
{
    if( directory.empty() || keep_backup ) {
        return;
    }
    std::error_code error;
    fs::remove( directory / "character", error );
    fs::remove( directory / "master", error );
    fs::remove( directory / "intent", error );
    for( const auto &record : records ) {
        fs::remove( record.staged, error );
        fs::remove( record.previous, error );
    }
    fs::remove( directory, error );
}

static bool write_record( const fs::path &path, const pending_game_save::writer &write )
{
    std::ofstream out( path, std::ios::binary | std::ios::trunc );
    if( !out ) {
        return false;
    }
    write( out );
    const bool nonempty = out.tellp() > 0;
    out.close();
    return nonempty && !out.fail();
}

namespace
{
// A second client may enumerate worlds while the host is in the middle of
// publishing. The kernel releases this lock even if the writer terminates.
class publication_lock
{
    public:
        explicit publication_lock( const fs::path &folder ) {
            const auto path = folder / ".publish-lock";
#if defined(_WIN32)
            handle = CreateFileW( path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                                  OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr );
#else
            fd = ::open( path.c_str(), O_RDWR | O_CREAT | O_NOFOLLOW, 0600 );
            if( fd >= 0 && ::flock( fd, LOCK_EX | LOCK_NB ) != 0 ) {
                ::close( fd );
                fd = -1;
            }
#endif
        }
        publication_lock( const publication_lock & ) = delete;
        publication_lock &operator=( const publication_lock & ) = delete;
        ~publication_lock() {
#if defined(_WIN32)
            if( locked() ) {
                CloseHandle( handle );
            }
#else
            if( locked() ) {
                ::close( fd );
            }
#endif
        }
        bool locked() const {
#if defined(_WIN32)
            return handle != INVALID_HANDLE_VALUE;
#else
            return fd >= 0;
#endif
        }
    private:
#if defined(_WIN32)
        HANDLE handle = INVALID_HANDLE_VALUE;
#else
        int fd = -1;
#endif
};

bool plain_file( const fs::path &file )
{
    return fs::is_regular_file( fs::symlink_status( file ) );
}

// Detect a damaged backup or a live file edited since the interruption.
// This is a consistency check, not authentication of imported save data.
std::optional<std::uint64_t> fingerprint( const fs::path &file )
{
    if( !plain_file( file ) ) {
        return std::nullopt;
    }
    std::ifstream input( file, std::ios::binary );
    std::array<char, 32768> buffer;
    std::uint64_t hash = 14695981039346656037ULL;
    while( input ) {
        input.read( buffer.data(), buffer.size() );
        for( std::streamsize i = 0; i < input.gcount(); ++i ) {
            hash = ( hash ^ static_cast<unsigned char>( buffer[i] ) ) * 1099511628211ULL;
        }
    }
    if( input.bad() || !input.eof() ) {
        return std::nullopt;
    }
    return hash;
}

bool multiplayer_name( const std::string &name )
{
    const auto dot = name.find( '.' );
    if( !dot || dot == std::string::npos || name.size() > 128 ||
        name.find_first_not_of( "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_" ) != dot ) {
        return false;
    }
    const auto suffix = name.substr( dot );
    return suffix == ".guest.json" || suffix == ".host.json" || suffix == ".explored.json";
}

struct recovery_record {
    fs::path target;
    fs::path staged;
    fs::path backup;
    bool existed;
    std::uint64_t before;
    std::uint64_t after;
    bool undo = false;
};

bool recover_publication( const fs::path &world )
{
    const auto folder = world / "multiplayer";
    const auto marker = folder / ".publishing";
    if( !fs::exists( marker ) ) {
        return true;
    }
    if( !fs::is_directory( fs::symlink_status( folder ) ) ) {
        return false;
    }
    const publication_lock guard( folder );
    if( !guard.locked() ) {
        return false;
    }
    if( !fs::exists( marker ) ) {
        return true;
    }
    if( !plain_file( marker ) || fs::file_size( marker ) > 1024 * 1024 ) {
        return false;
    }
    std::ifstream in( marker, std::ios::binary );
    std::string version;
    std::string stage;
    size_t count = 0;
    const std::string prefix = ".realtime-pending-";
    if( !( in >> version >> stage >> count ) || version != "MP1" || count < 1 || count > 4096 ||
        stage.compare( 0, prefix.size(), prefix ) != 0 || stage.size() == prefix.size() ||
        stage.size() > 48 || stage.find_first_not_of( "0123456789", prefix.size() ) != std::string::npos ) {
        return false;
    }
    const auto directory = world / stage;
    if( !fs::is_directory( fs::symlink_status( directory ) ) ) {
        return false;
    }
    std::set<std::string> names;
    std::vector<recovery_record> records;
    for( size_t i = 0; i < count; ++i ) {
        const bool master = i + 1 == count;
        std::string name;
        recovery_record entry{};
        if( !( in >> name >> entry.existed >> entry.before >> entry.after ) ||
            ( master ? name != "MASTER" : !multiplayer_name( name ) ) || !names.insert( name ).second ) {
            return false;
        }
        entry.target = master ? world / SAVE_MASTER : folder / name;
        entry.staged = directory / ( master ? "master" : "next-" + std::to_string( i ) );
        entry.backup = directory / ( master ? "previous" : "old-" + std::to_string( i ) );
        records.push_back( std::move( entry ) );
    }
    in >> std::ws;
    if( !in.eof() || in.bad() ) {
        return false;
    }
    in.close();
    const auto player = directory / "character";
    // The final, atomic rename consumes "character". Once consumed the
    // entire set was published. No guest should be rolled back in that case.
    if( fs::exists( player ) ) {
        if( !plain_file( player ) ) {
            return false;
        }
        for( auto &entry : records ) {
            if( fs::exists( entry.staged ) ) {
                continue;
            }
            if( !entry.existed && !fs::exists( entry.target ) ) {
                continue;
            }
            const auto live = fingerprint( entry.target );
            if( entry.existed && live == entry.before ) {
                continue; // already restored by an interrupted rollback
            }
            if( live != entry.after || ( entry.existed && fingerprint( entry.backup ) != entry.before ) ) {
                return false;
            }
            entry.undo = true;
        }
        for( auto it = records.rbegin(); it != records.rend(); ++it ) {
            if( it->undo && !( it->existed ? rename_file( it->backup, it->target ) :
                              rename_file( it->target, it->staged ) ) ) {
                return false;
            }
        }
    }
    if( !fs::remove( marker ) ) {
        return false;
    }
    std::error_code ignored;
    for( const auto &entry : records ) {
        fs::remove( entry.staged, ignored );
        fs::remove( entry.backup, ignored );
    }
    fs::remove( player, ignored );
    fs::remove( directory, ignored );
    return true;
}
} // namespace

bool recover_multiplayer_save( const fs::path &world )
{
    try {
        // Allow space for the staging directory, its files and the room lock.
        return recover_publication( json_file_path( world, 64 ) );
    } catch( const std::exception &err ) {
        DebugLog( D_WARNING, DC_ALL ) << "Multiplayer save recovery: " << err.what();
        return false;
    }
}

bool pending_game_save::prepare( const writer &character, const writer &master )
{
    if( !directory.empty() || character_path.extension() != SAVE_EXTENSION ) {
        return false;
    }
    const auto stamp = static_cast<std::uint64_t>( std::chrono::steady_clock::now().time_since_epoch().count() );
    // A successful commit or rollback can leave its journal behind when
    // cleanup is blocked. Retry under the same lock and integrity checks as
    // world discovery, without requiring the player to quit and reload.
    if( !recover_multiplayer_save( master_path.parent_path() ) ) {
        DebugLog( D_WARNING, DC_ALL ) << "Cannot recover previous realtime save in "
                                     << master_path.parent_path().u8string();
        return false;
    }
    const fs::path staging = json_file_path( character_path.parent_path(), 64 ) /
                             ( ".realtime-pending-" + std::to_string( stamp ) );
    std::error_code error;
    if( !fs::create_directory( staging, error ) ) {
        DebugLog( D_WARNING, DC_ALL ) << "Cannot create save staging directory " << staging.u8string()
                                     << ": " << error.value() << " " << error.message();
        return false;
    }
    directory = staging;
    const auto staged = directory / "character";
    if( compressed ) {
        const auto entry = character_path.filename();
        character_path += zzip_suffix;
        // A character archive contains a single entry. Never open the current
        // archive for writing or append a new generation to the old footer.
        std::ostringstream buffer;
        character( buffer );
        if( !buffer || buffer.tellp() <= 0 ) {
            return false;
        }
        auto archive = zzip::load( staged );
        if( !archive || !archive->add_file( entry, buffer.str() ) ||
            archive->get_entry_size( entry ) == 0 ) {
            return false;
        }
    } else if( !write_record( staged, character ) ) {
        return false;
    }
    ready = write_record( directory / "master", master );
    return ready;
}

bool pending_game_save::stage_multiplayer( const fs::path &path, const writer &write )
{
    if( !ready ) {
        return false;
    }
    // A failed or throwing writer invalidates the entire attempt.
    ready = false;
    if( path.parent_path().lexically_normal() !=
        ( master_path.parent_path() / "multiplayer" ).lexically_normal() ||
        !multiplayer_name( path.filename().u8string() ) || records.size() >= 4095 ) {
        return false;
    }
    const auto target = json_file_path( path );
    for( const auto &entry : records ) {
        if( entry.target == target ) {
            return false;
        }
    }
    const auto index = std::to_string( records.size() );
    records.push_back( { target, directory / ( "next-" + index ),
                         directory / ( "old-" + index ) } );
    ready = write_record( records.back().staged, write );
    return ready;
}

bool pending_game_save::commit()
{
    if( !ready ) {
        return false;
    }
    ready = false;
    const auto folder = directory.parent_path() / "multiplayer";
    const auto marker = folder / ".publishing";
    // A solo save also replaces two live files. Share the host's publication
    // lock and journal so recovery never exposes a new master with an old player.
    std::error_code error;
    fs::create_directory( folder, error );
    if( error || !fs::is_directory( fs::symlink_status( folder, error ) ) || error ) {
        DebugLog( D_WARNING, DC_ALL ) << "Cannot use save journal directory " << folder.u8string()
                                     << ": " << error.value() << " " << error.message();
        return false;
    }
    const publication_lock guard( folder );
    if( !guard.locked() || fs::exists( marker, error ) || error ) {
        DebugLog( D_WARNING, DC_ALL ) << "Cannot acquire save publication lock in " << folder.u8string();
        return false;
    }
    records.push_back( { master_path, directory / "master", directory / "previous" } );
    // Obtain every rollback copy before touching the first live file.
    for( auto &entry : records ) {
        entry.existed = fs::exists( entry.target, error );
        if( error || ( entry.existed && !fs::copy_file( entry.target, entry.previous, error ) ) ) {
            DebugLog( D_WARNING, DC_ALL ) << "Cannot back up " << entry.target.u8string()
                                         << ": " << error.value() << " " << error.message();
            return false;
        }
    }
    const auto intent = directory / "intent";
    if( !write_record( intent, [&]( std::ostream &out ) {
        out << "MP1 " << directory.filename().u8string() << ' ' << records.size() << '\n';
        for( const auto &entry : records ) {
            const auto before = entry.existed ? fingerprint( entry.previous ) : std::optional<std::uint64_t>( 0 );
            const auto after = fingerprint( entry.staged );
            if( !before || !after ) {
                out.setstate( std::ios::failbit );
                return;
            }
            out << ( entry.target == master_path ? "MASTER" : entry.target.filename().u8string() )
                << ' ' << entry.existed << ' ' << *before << ' ' << *after << '\n';
        }
    } ) || !rename_file( intent, marker ) ) {
        return false;
    }
    // From now on even exceptional exits must leave the rollback set intact.
    keep_backup = true;
    const auto finish = [&]() {
        keep_backup = !fs::remove( marker, error );
        if( keep_backup ) {
            DebugLog( D_WARNING, DC_ALL ) << "Retained realtime save journal " << marker.u8string();
        }
    };
    auto next = records.begin();
    while( next != records.end() && rename_file( next->staged, next->target ) ) {
        ++next;
    }
    // Publish the native player archive last, so it never needs a backup.
    if( next == records.end() && rename_file( directory / "character", character_path ) ) {
        finish();
        return true;
    }
    bool restored = true;
    while( next != records.begin() ) {
        const auto &entry = *--next;
        if( entry.existed ? !rename_file( entry.previous, entry.target ) :
            !fs::remove( entry.target, error ) ) {
            keep_backup = true;
            restored = false;
            DebugLog( D_ERROR, DC_ALL ) << "Could not roll back " << entry.target.u8string()
                                        << ". Preserved " << directory.u8string();
        }
    }
    if( restored ) {
        finish();
    }
    return false;
}

} // namespace realtime
