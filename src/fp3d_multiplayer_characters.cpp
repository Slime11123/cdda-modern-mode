#include "fp3d_multiplayer_characters.h"

#include <algorithm>
#include <cmath>
#include <ctime>
#include <filesystem>
#include <ostream>
#include <sstream>

#include "avatar.h"
#include "fp3d_hotbar.h"
#include "cata_path.h"
#include "realtime_game_save.h"
#include "realtime_guest_work.h"
#include "cata_utility.h"
#include "character_id.h"
#include "coordinates.h"
#include "filesystem.h"
#include "flexbuffer_json.h"
#include "fp3d_identity.h"
#include "fp3d_multiplayer.h"
#include "game.h"
#include "json.h"
#include "json_loader.h"
#include "map.h"
#include "profession.h"
#include "scenario.h"
#include "cata_scope_helpers.h"

namespace fp3d_multiplayer
{
namespace
{
using fp3d_identity::valid_uuid;

// The first guest records were written with native format 36.
int native_version( const JsonObject &obj )
{
    return obj.get_int( "savegame_loading_version", 36 );
}

bool valid( const character_record &r )
{
    return valid_uuid( r.world ) && valid_uuid( r.id ) && !r.owner.empty() && r.native_id > 0 &&
           !r.name.empty() && std::isfinite( r.x ) && std::isfinite( r.y ) &&
           std::isfinite( r.heading ) && r.last_played >= 0 &&
           ( !r.seat || ( r.seat->valid() && !r.awaiting_respawn ) );
}

std::optional<character_record> read_record( const cata_path &path )
{
    character_record r;
    const bool ok = read_from_file_json( path, [&]( const JsonValue &value ) {
        const JsonObject obj = value.get_object();
        obj.allow_omitted_members();
        if( obj.get_int( "version" ) != 1 || native_version( obj ) < 36 ||
            native_version( obj ) > savegame_version ) {
            return;
        }
        r.world = obj.get_string( "world" );
        r.owner = obj.get_string( "owner" );
        r.id = obj.get_string( "character" );
        r.native_id = obj.get_int( "native_id" );
        r.host = obj.get_bool( "host" );
        r.nickname = obj.get_string( "nickname" );
        r.name = obj.get_string( "name" );
        r.profession = obj.get_string( "profession" );
        r.x = obj.get_float( "x" );
        r.y = obj.get_float( "y" );
        r.z = obj.get_int( "z" );
        r.heading = obj.get_float( "heading" );
        r.last_played = obj.get_member( "last_played" ).get_int64();
        r.awaiting_respawn = obj.get_bool( "awaiting_respawn" );
        if( obj.has_member( "seat" ) ) {
            const auto seat = obj.get_object( "seat" );
            r.seat = realtime::saved_seat{ seat.get_member( "vehicle" ).get_uint64(),
                                          seat.get_member( "part" ).get_uint64(),
                                          seat.get_float( "forward" ), seat.get_float( "right" ) };
        }
    } );
    return ok && valid( r ) ? std::optional<character_record>( r ) : std::nullopt;
}

cata_path guest_path( const cata_path &dir, const std::string &id )
{
    return dir / "multiplayer" / ( id + ".guest.json" );
}

bool write_character_record( const cata_path &path, const realtime::pending_game_save::writer &write )
{
#if defined(_WIN32)
    // ofstream_wrapper appends ".<process id>.temp". A readable UUID save can
    // otherwise become unwritable solely because the process ID grew longer.
    std::error_code error;
    const auto full = std::filesystem::absolute( path.get_unrelative_path(), error );
    if( error ) {
        return false;
    }
    constexpr size_t path_limit = 260;
    constexpr size_t suffix = sizeof( ".4294967295.temp" ) - 1;
    if( full.native().size() + suffix >= path_limit && full.native().size() < path_limit &&
        full.stem().extension() == ".guest" ) {
        const auto token = fp3d_identity::uuid();
        if( !valid_uuid( token ) ) {
            return false;
        }
        // Keep the replacement on the same volume and outside *.guest.json
        // enumeration. Never discard the previous record before publication.
        const auto staged = path.parent_path() / ( ".rt-" + token.substr( 0, 20 ) );
        if( file_exist( staged ) || !write_to_file( staged, write, nullptr ) ) {
            return false;
        }
        if( !rename_file( staged, path ) ) {
            remove_file( staged );
            return false;
        }
        return true;
    }
#endif
    return write_to_file( path, write, nullptr );
}
}

bool restore_guest( const cata_path &dir, const character_record &record, avatar &guest,
                    std::string &scenario_name, fp3d_inventory::hotbar *bar,
                    realtime::guest_work_checkpoint *work, const std::string *snapshot )
{
    const auto existing = guest_character( dir, record.world, record.owner, record.id );
    if( !existing || existing->native_id != record.native_id ||
        ( !snapshot && existing->awaiting_respawn != record.awaiting_respawn ) ) {
        return false;
    }
    const auto *previous = get_scenario();
    const on_out_of_scope restore( [previous] { set_scenario( previous ); } );
    bool valid_avatar = false;
    const auto load = [&]( const JsonValue &value ) {
        const auto obj = value.get_object();
        obj.allow_omitted_members();
        const int version = native_version( obj );
        if( !obj.has_object( "avatar" ) || version < 36 || version > savegame_version ||
            obj.get_string( "world" ) != record.world || obj.get_string( "owner" ) != record.owner ||
            obj.get_string( "character" ) != record.id || obj.get_int( "native_id" ) != record.native_id ||
            obj.get_bool( "awaiting_respawn" ) != record.awaiting_respawn ) {
            return;
        }
        const int previous_version = savegame_loading_version;
        const on_out_of_scope reset_version( [previous_version] {
            savegame_loading_version = previous_version;
        } );
        savegame_loading_version = version;
        const auto data = obj.get_object( "avatar" );
        guest.deserialize( data );
        if( work ) {
            *work = {};
            if( obj.has_object( "work" ) ) {
                const auto w = obj.get_object( "work" );
                w.allow_omitted_members();
                realtime::guest_work_checkpoint saved;
                if( w.read( "character", saved.character, false ) &&
                    w.read( "assignment", saved.assignment, false ) &&
                    w.read( "activity", saved.activity, false ) &&
                    w.read( "moves_left", saved.moves_left, false ) &&
                    w.read( "moves_total", saved.moves_total, false ) &&
                    w.read( "age_ms", saved.age_ms, false ) && w.read( "paid_ms", saved.paid_ms, false ) &&
                    w.read( "partial_ms", saved.partial_ms, false ) && w.read( "credit", saved.credit, false ) ) {
                    *work = saved;
                }
            } else if( obj.has_string( "loot_walk" ) && !record.awaiting_respawn && !record.seat &&
                       !guest.activity && !guest.in_vehicle ) {
                work->character = record.native_id;
                work->loot_walk = obj.get_string( "loot_walk" );
            } else if( obj.has_member( "walking_to" ) && !record.awaiting_respawn && !record.seat ) {
                tripoint_abs_omt destination;
                if( obj.read( "walking_to", destination, false ) && !destination.is_invalid() &&
                    destination.z() == guest.posz() ) {
                    work->character = record.native_id;
                    work->walking_to = destination;
                }
            }
        }
        if( bar ) {
            const fp3d_inventory::scoped_hotbar use( *bar );
            fp3d_inventory::load_slots( guest, obj );
        }
        scenario_name = get_scenario()->ident().str();
        valid_avatar = guest.getID().get_value() == record.native_id &&
                       guest.is_dead_state() == record.awaiting_respawn &&
                       guest.prof && guest.prof->ident().str() == record.profession;
    };
    if( snapshot ) {
        load( json_loader::from_string( *snapshot ) );
        return valid_avatar;
    }
    return read_from_file_json( guest_path( dir, record.id ), load ) && valid_avatar;
}

bool store_character( const cata_path &world_dir, character_record &record,
                      const avatar *guest, const std::string &scenario_name,
                      fp3d_inventory::hotbar *bar, realtime::pending_game_save *pending,
                      const realtime::guest_work_checkpoint *work, std::string *snapshot )
{
    const auto *previous = get_scenario();
    const on_out_of_scope restore( [previous] { set_scenario( previous ); } );
    if( guest ) {
        const string_id<scenario> sc( scenario_name );
        if( record.host || !sc.is_valid() || guest->getID().get_value() != record.native_id ) {
            return false;
        }
        set_scenario( &sc.obj() );
    }
    character_record r = record;
    const auto folder = world_dir / "multiplayer";
    if( !valid_uuid( r.world ) || r.owner.empty() || r.native_id <= 0 ||
        ( !r.id.empty() && !valid_uuid( r.id ) ) || !assure_dir_exist( folder ) ) {
        return false;
    }
    const bool creating = r.id.empty();
    const auto id = creating ? fp3d_identity::uuid() : r.id;
    if( !valid_uuid( id ) ) {
        return false;
    }
    const auto path = r.host ? folder / ( std::to_string( r.native_id ) + ".host.json" ) :
                      guest_path( world_dir, id );
    if( file_exist( path ) ) {
        const auto old = read_record( path );
        if( !old || old->world != r.world || old->host != r.host || old->native_id != r.native_id ||
            ( !r.host && ( creating || old->owner != r.owner ) ) ||
            ( !creating && old->id != id ) ) {
            return false;
        }
        // A host can open the same native save over EOS or LAN. A guest cannot claim it.
        r.id = old->id;
    } else if( creating ) {
        r.id = id;
    } else {
        return false;
    }
    if( !valid( r ) ) {
        return false;
    }
    const auto serialize = [&]( std::ostream &stream ) {
        JsonOut out( stream );
        out.start_object();
        out.member( "version", 1 );
        out.member( "savegame_loading_version", savegame_version );
        out.member( "world", r.world );
        out.member( "owner", r.owner );
        out.member( "character", r.id );
        out.member( "native_id", r.native_id );
        out.member( "host", r.host );
        out.member( "nickname", r.nickname );
        out.member( "name", r.name );
        out.member( "profession", r.profession );
        out.member( "x", r.x );
        out.member( "y", r.y );
        out.member( "z", r.z );
        out.member( "heading", r.heading );
        out.member( "last_played", r.last_played );
        out.member( "awaiting_respawn", r.awaiting_respawn );
        if( r.seat ) {
            out.member( "seat" );
            out.start_object();
            out.member( "vehicle", r.seat->chassis );
            out.member( "part", r.seat->part );
            out.member( "forward", r.seat->forward );
            out.member( "right", r.seat->right );
            out.end_object();
        }
        if( guest ) {
            out.member( "avatar" );
            guest->serialize( out );
            if( work && work->assignment ) {
                out.member( "work" );
                out.start_object();
                out.member( "character", work->character );
                out.member( "assignment", work->assignment );
                out.member( "activity", work->activity );
                out.member( "moves_left", work->moves_left );
                out.member( "moves_total", work->moves_total );
                out.member( "age_ms", work->age_ms );
                out.member( "paid_ms", work->paid_ms );
                out.member( "partial_ms", work->partial_ms );
                out.member( "credit", work->credit );
                out.end_object();
            } else if( work && work->character == r.native_id && !r.awaiting_respawn &&
                       !r.seat && !guest->activity && !guest->in_vehicle ) {
                if( work->walking_to ) {
                    out.member( "walking_to", *work->walking_to );
                } else if( !work->loot_walk.empty() ) {
                    out.member( "loot_walk", work->loot_walk );
                }
            }
            if( bar ) {
                const fp3d_inventory::scoped_hotbar use( *bar );
                fp3d_inventory::save_slots( *guest, out );
            }
        }
        out.end_object();
    };
    if( snapshot ) {
        if( creating || pending || !guest ) {
            return false;
        }
        std::ostringstream buffer;
        serialize( buffer );
        if( !buffer ) {
            return false;
        }
        *snapshot = buffer.str();
        return true;
    }
    const bool written = pending ? pending->stage_multiplayer( path.get_unrelative_path(), serialize ) :
                         write_character_record( path, serialize );
    if( written ) {
        record.id = r.id;
    }
    return written;
}

std::optional<character_record> guest_character( const cata_path &dir, const std::string &world,
        const std::string &owner, const std::string &id )
{
    if( !valid_uuid( id ) || !valid_uuid( world ) || owner.empty() ) {
        return std::nullopt;
    }
    const auto path = guest_path( dir, id );
    if( file_exist( path ) ) {
        const auto r = read_record( path );
        if( r && !r->host && r->id == id && r->world == world && r->owner == owner ) {
            return r;
        }
    }
    return std::nullopt;
}

bool delete_guest_character( const cata_path &dir, const std::string &world,
                             const std::string &owner, const std::string &id )
{
    if( !guest_character( dir, world, owner, id ) ) {
        return false;
    }
    return remove_file( guest_path( dir, id ) );
}

std::vector<character_record> guest_characters( const cata_path &dir, const std::string &world,
        const std::string &owner )
{
    std::vector<character_record> result;
    if( !valid_uuid( world ) || owner.empty() || !dir_exist( ( dir / "multiplayer" ).get_unrelative_path() ) ) {
        return result;
    }
    for( const auto &file : get_files_from_path( ".guest.json", dir / "multiplayer", false, true ) ) {
        auto r = read_record( file );
        if( r && !r->host && r->world == world && r->owner == owner &&
            file == guest_path( dir, r->id ) ) {
            result.push_back( *r );
        }
    }
    std::sort( result.begin(), result.end(), []( const auto &a, const auto &b ) {
        return a.last_played != b.last_played ? a.last_played > b.last_played : a.id < b.id;
    } );
    return result;
}

bool save_host_character( const cata_path &dir, const avatar &who, double heading,
                          realtime::pending_game_save *pending )
{
    const auto &host = host_identity();
    character_record r;
    r.world = world_id();
    r.owner = host.player_id;
    r.native_id = who.getID().get_value();
    r.host = true;
    r.nickname = host.name;
    r.name = who.name;
    if( who.prof ) {
        r.profession = who.prof->ident().str();
    }
    const auto &tile = who.pos_abs();
    const auto &offset = who.realtime_tile_position();
    r.x = tile.x() + offset[0];
    r.y = tile.y() + offset[1];
    r.z = tile.z();
    r.heading = heading;
    r.last_played = std::time( nullptr );
    r.awaiting_respawn = who.is_dead_state();
    r.seat = realtime::remember_seat( get_map(), who );
    return store_character( dir, r, nullptr, {}, nullptr, pending );
}
}
