#include "modern_throw.h"
#include "modern_reach.h"
#include "fp3d_admission.h"
#include "realtime_achievements.h"
#include "fp3d_curtain_sight.h"

#include <algorithm>
#include <cmath>
#include <ctime>
#include <deque>
#include <memory>
#include <array>
#include <fstream>
#include <zlib.h>
#include "filesystem.h"
#include "path_info.h"
#include <set>
#include "avatar.h"
#include "bodypart.h"
#include "gun_mode.h"
#include "item.h"
#include "itype.h"
#include "fp3d_snapshot.h"
#include "item_location.h"
#include "effect.h"
#include "fp3d_hotbar.h"
#include "fp3d_peer_inventory.h"
#include "overmap_sight.h"
#include "fp3d_peer_vehicles.h"
#include "iuse_software.h"
#include "realtime_modal_input.h"
#include "character_id.h"
#include "crash.h"
#include "debug.h"
#include "fp3d_guest.h"
#include "fp3d_ui_language.h"
#include "fp3d_abilities.h"
#include "cata_tiles.h"
#include "sdltiles.h"
#include "calendar.h"
#include "game.h"
#include "weather.h"
#include "weather_type.h"
#include "fp3d_spawn.h"
#include "fp3d_respawn.h"
#include "profession.h"
#include "scenario.h"
#include <sstream>
#include <utility>

#include "fp3d_identity.h"
#include "fp3d_item_registry.h"
#include "npc.h"
#include "fp3d_multiplayer.h"
#include "fp3d_room_link.h"
#include "fp3d_room_chat.h"
#include "json.h"
#include "json_loader.h"
#include "json_file_path.h"
#include "mod_manager.h"
#include "options.h"
#include "realtime_session.h"
#include "realtime_game_save.h"
#include "weapon_mode.h"
#include "realtime_regions.h"
#include "realtime_corpse_work.h"
#include "realtime_scent.h"
#include "realtime_spell_cast.h"
#include "realtime_spell_choice.h"
#include "npc_speech.h"
#include "realtime_hearing.h"
#include "realtime_messages.h"
#include "realtime_cabin_sight.h"
#include "realtime_vehicle.h"
#include "vehicle.h"
#include "current_map.h"
#include "map.h"
#include "mapbuffer.h"
#include "realtime_player_simulation.h"
#include "cata_scope_helpers.h"
#include "ui_manager.h"
#include "worldfactory.h"

namespace fp3d_multiplayer
{
namespace
{
using fp3d_net::kind;
admission_server *running_server = nullptr;
using clock_type = std::chrono::steady_clock;

// The packet format and native character schema evolve independently.
// CRC is a compatibility check for installed game data, not authentication.
// Protocol 5 was shared by two incompatible builds. Older receivers
// cannot decode cell_art, item variants or the new inventory row layout.
constexpr int room_protocol = 6;

std::map<std::string, std::string> room_options( const WORLD &world )
{
    std::map<std::string, std::string> result;
    for( const auto &entry : world.WORLD_OPTIONS ) {
        if( !entry.second.getDefaultText( false ).empty() ) {
            result.emplace( entry.first, entry.second.getValue( true ) );
        }
    }
    return result;
}
} // namespace

std::string room_rules( const WORLD &world )
{
    try {
        uLong hash = crc32( 0, Z_NULL, 0 );
        std::uint64_t size = 0;
        auto append = [&]( const char *data, size_t length ) {
            hash = crc32( hash, reinterpret_cast<const Bytef *>( data ), static_cast<uInt>( length ) );
            size += length;
        };
        const auto field = [&]( const std::string &text ) {
            append( text.c_str(), text.size() + 1 );
        };
        const auto core = PATH_INFO::jsondir().lexically_normal();
        const auto pack = [&]( const cata_path &root, bool base_game, bool optional ) {
            const auto base = root.get_unrelative_path().lexically_normal();
            std::vector<cata_path> files;
            if( dir_exist( base ) ) {
                if( base_game ) {
                    files = get_files_from_path( ".json", root, true, true );
                } else {
                    files = get_files_from_path_with_path_exclusion( ".json", "mod_interactions", root, true, true );
                    // As in DynamicDataLoader, only interactions with a loaded
                    // mod contribute to this world's content.
                    const auto interactions = root / "mod_interactions";
                    if( dir_exist( interactions.get_unrelative_path() ) ) {
                        for( const auto &mod : world.active_mod_order ) {
                            const auto folder = interactions / mod.str();
                            if( dir_exist( folder.get_unrelative_path() ) ) {
                                const auto extra = get_files_from_path( ".json", folder, true, true );
                                files.insert( files.end(), extra.begin(), extra.end() );
                            }
                        }
                    }
                }
            } else if( file_exist( base ) ) {
                files.emplace_back( root );
            }
            if( files.empty() ) {
                return optional;
            }
            std::sort( files.begin(), files.end(), []( const cata_path &a, const cata_path &b ) {
                return a.get_unrelative_path() < b.get_unrelative_path();
            } );
            std::array<char, 32768> buffer;
            for( const auto &file : files ) {
                const auto path = file.get_unrelative_path().lexically_normal();
                field( path.lexically_relative( base ).generic_u8string() );
                std::ifstream input( json_file_path( path ), std::ios::binary );
                if( !input ) {
                    return false;
                }
                while( input.read( buffer.data(), buffer.size() ) || input.gcount() ) {
                    // Accept both LF and CRLF checkouts of the same data.
                    const auto end = std::remove( buffer.begin(), buffer.begin() + input.gcount(), '\r' );
                    append( buffer.data(), end - buffer.begin() );
                }
                if( input.bad() || !input.eof() ) {
                    return false;
                }
                field( "" );
            }
            return true;
        };
        const auto &sim = world.simulation_settings();
        if( sim.mode != world_simulation_mode::modern_realtime || world.active_mod_order.empty() ||
            !pack( core, true, false ) ) {
            return {};
        }
        field( std::to_string( sim.day_minutes ) );
        field( std::to_string( sim.interaction_rate ) );
        field( sim.keep_inventory_on_death ? "retain" : "drop" );
        for( const auto &entry : room_options( world ) ) {
            field( entry.first );
            field( entry.second );
        }
        for( const auto &mod : world.active_mod_order ) {
            if( !mod.is_valid() ) {
                return {};
            }
            field( mod.str() );
            field( mod->version );
            const auto root = mod->path.lexically_normal();
            if( root.get_unrelative_path() == core.get_unrelative_path() ) {
                field( "core" );
            } else if( !pack( root, false, false ) ) {
                return {};
            }
        }
        if( !pack( world.folder_path() / "mods", false, true ) ) {
            return {};
        }
        return std::to_string( size ) + "-" + std::to_string( hash );
    } catch( const std::exception & ) {
        return {};
    }
}

namespace
{
void write_rules( JsonOut &out, const std::string &digest )
{
    out.member( "protocol", room_protocol );
    out.member( "save_version", savegame_version );
    out.member( "rules", digest );
}

bool matching_rules( const JsonObject &obj, const std::string &digest )
{
    return !digest.empty() && obj.get_int( "protocol", -1 ) == room_protocol &&
           obj.get_int( "save_version", -1 ) == savegame_version &&
           obj.get_string( "rules", "" ) == digest;
}

} // namespace

std::string admission_server::character_list( const WORLD &world, const std::string &owner ) const
{
    auto records = guest_characters( world.folder_path(), world_id(), owner );
    for( auto &record : records ) {
        const auto it = departures.find( record.id );
        if( it != departures.end() && it->second.record.owner == owner &&
            it->second.record.native_id == record.native_id ) {
            record = it->second.record;
        }
    }
    std::stable_sort( records.begin(), records.end(), []( const auto &a, const auto &b ) {
        return a.last_played > b.last_played;
    } );
    std::ostringstream buffer;
    JsonOut out( buffer );
    out.start_object();
    out.member( "world", world_id() );
    write_rules( out, rules_digest );
    out.member( "mods", world.active_mod_order );
    out.member( "mod_sync", 1 );
    out.member( "options" );
    out.start_array();
    const auto option = [&]( const std::string &key, const std::string &value ) {
        out.start_object();
        out.member( "name", key );
        out.member( "value", value );
        out.end_object();
    };
    option( "WORLD_SIMULATION_MODE", "modern_realtime" );
    option( "REALTIME_DAY_MINUTES", std::to_string( world.simulation_settings().day_minutes ) );
    option( "REALTIME_INTERACTION_RATE", std::to_string( world.simulation_settings().interaction_rate ) );
    option( "MULTIPLAYER_KEEP_INVENTORY", world.simulation_settings().keep_inventory_on_death ? "true" : "false" );
    for( const auto &entry : room_options( world ) ) {
        option( entry.first, entry.second );
    }
    out.end_array();
    out.member( "characters" );
    out.start_array();
    for( const auto &r : records ) {
        out.start_object();
        out.member( "id", r.id );
        out.member( "name", r.name );
        out.member( "profession", r.profession );
        out.member( "x", r.x );
        out.member( "y", r.y );
        out.member( "z", r.z );
        out.member( "last", r.last_played );
        out.member( "dead", r.awaiting_respawn );
        out.end_object();
    }
    out.end_array();
    out.end_object();
    return buffer.str();
}

void admission_server::initialize( const realtime::world_snapshot &snapshot )
{
    if( initialized() || !snapshot.viewer || !snapshot.viewer->connected || !snapshot.clock.tick.value ||
        session_phase() != phase::hosting || !fp3d_identity::valid_uuid( world_id() ) ) {
        return;
    }
    const auto entity = snapshot.entities.find( snapshot.viewer->entity );
    if( entity == snapshot.entities.end() || entity->second.kind != realtime::entity_kind::player ) {
        return;
    }
    const auto &pos = entity->second.position;
    if( !std::isfinite( pos.x ) || !std::isfinite( pos.y ) ) {
        return;
    }
    std::ostringstream buffer;
    JsonOut out( buffer );
    out.start_object();
    out.member( "world", world_id() );
    // A late join or a coalesced lobby update must never strand a ready guest.
    out.member( "save", view().save_label );
    out.member( "tick", snapshot.clock.tick.value );
    out.member( "version", snapshot.version );
    out.member( "host", entity->first.value );
    out.member( "x", pos.x );
    out.member( "y", pos.y );
    out.member( "z", pos.z );
    out.end_object();
    // Pre-origin saves do not contain exact starting coordinates. Keep
    // the room's first host position separate from the permanent world origin.
    if( world_generator->active_world ) {
        rules_digest = room_rules( *world_generator->active_world );
        respawn_origin = restore_origin( get_avatar(), world_generator->active_world->folder_path() );
    }
    legacy_start = !respawn_origin;
    if( legacy_start ) {
        respawn_origin = get_avatar().pos_abs();
    }
    initial = buffer.str();
    chat::begin( {} );
}

struct admission_server::active_guest {
    character_record record;
    std::string scenario;
    std::unique_ptr<avatar> player;
    fp3d_inventory::hotbar bar;
    inventory_session inventory;
    std::uint64_t interaction_inventory_revision = 0;
    realtime::player_id endpoint;
    peer_sight sight = peer_sight::all;
    clock_type::time_point next_command{};
    bool leaving = false;
    std::uint64_t death_tick = 0;
    std::optional<std::uint64_t> respawn_near;
    bool respawn_failed = false;
    std::uint64_t respawn_replies = 0;
    clock_type::time_point next_respawn{};
    clock_type::time_point next_map{};
    clock_type::time_point next_poses{};
    clock_type::time_point next_reliable{};
    std::uint64_t fast_tick = 0;
    std::uint64_t reliable_pose_tick = 0;
    std::uint64_t next_far_tick = 0;
    std::uint64_t last_motion_ack = 0;
    std::uint64_t refresh_motion = 0;
    size_t actor_cursor = 0;
    size_t car_cursor = 0;
    std::map<std::uint64_t, fp3d_net::motion> last_players;
    clock_type::time_point next_creatures{};
    clock_type::time_point next_distant{};
    clock_type::time_point actor_keepalive{};
    creature_frame sent_creatures;
    bool resend_creatures = false;
    peer_map terrain;
    std::map<std::uint64_t, player_outfit> outfits;

    std::uint64_t hit_sequence = 0;
    std::uint64_t audio_sequence = 0;
    std::optional<peer_environment> environment;
    clock_type::time_point next_hud{};
    fp3d_inventory::slot_icon last_held;
    std::uint64_t last_speed_offer = 0;
    bool announced = false;
    bool awaiting_receipt = true;
    std::string last_roster;
};

admission_server::admission_server( realtime::native_player_simulation &authority,
                                    realtime::game_session &session ) : authority( authority ), session( session )
{
    running_server = this;
}

admission_server::~admission_server()
{
    running_server = nullptr;
    chat::clear();
    for( const auto &entry : guests ) {
        realtime::forget_guest_scent( *entry.second->player );
        sounds::forget_listener( *entry.second->player );
        authority.detach_guest( entry.second->endpoint );
    }
}

std::optional<float> admission_server::player_progress( const avatar &who )
{
    if( !running_server || who.is_dead_state() ) {
        return std::nullopt;
    }
    const auto &sim = running_server->authority;
    std::optional<float> progress;
    if( &who == &get_avatar() ) {
        progress = sim.local_attack_progress();
        if( !progress ) {
            progress = sim.interaction_progress();
        }
    } else {
        for( const auto &entry : running_server->guests ) {
            if( entry.second->player.get() == &who ) {
                progress = sim.guest_attack_progress( entry.second->endpoint );
                break;
            }
        }
    }
    if( !progress && who.activity && who.activity.moves_total > 0 ) {
        progress = std::clamp( 1.f - static_cast<float>( who.activity.moves_left ) /
                               who.activity.moves_total, 0.f, 1.f );
    }
    return progress;
}

std::string admission_server::player_label( const avatar &who, const std::string &name )
{
    return running_server ? working_name( name, running_server->authority.work_for( who ) ) : name;
}

std::optional<fp3d_hud::activity_view> admission_server::local_activity()
{
    return running_server ? fp3d_hud::room_activity_status( running_server->authority, get_avatar(), get_map() ) :
           fp3d_hud::activity_status( get_avatar(), get_map() );
}

bool admission_server::toggle_local_work_speed( std::uint64_t offer )
{
    return running_server && running_server->authority.toggle_work_speed( get_avatar(), offer );
}

std::vector<std::pair<const avatar *, std::string>> admission_server::visible_guests()
{
    std::vector<std::pair<const avatar *, std::string>> result;
    if( running_server ) {
        for( const auto &entry : running_server->guests ) {
            result.emplace_back( entry.second->player.get(), entry.second->record.nickname );
        }
    }
    return result;
}

void admission_server::publish( active_guest &viewer, const std::string &key )
{
    const scoped_crash_stage crash( "host publishing (guests, endpoint, tick)",
                                    static_cast<int>( guests.size() ), static_cast<int>( viewer.endpoint.value ),
                                    static_cast<int>( authority.time().tick.value ) );
    const auto now = clock_type::now();
    const realtime::scoped_player_messages personal( viewer.player.get() );
    map &area = authority.guest_map( viewer.endpoint );
    const swap_map context( area );
    // The host's camera option and yaw belong only to the host. Keep the
    // observer's cone on their own avatar, including in a detached region.
    std::optional<int> heading;
    if( viewer.sight != peer_sight::all ) {
        if( const auto input = authority.player_input( viewer.endpoint ) ) {
            double degrees = input->view_heading_degrees;
            if( viewer.sight == peer_sight::planar && viewer.player->controlling_vehicle ) {
                if( const vehicle *car = realtime::passenger_vehicle( area, *viewer.player ) ) {
                    degrees = to_degrees( car->face.dir() ) + 90.0;
                }
            }
            heading = static_cast<int>( std::lround( std::remainder( degrees, 360.0 ) ) );
        }
    }
    viewer.player->set_realtime_view_heading( heading );
    // A newer panel owns its own offers and revisions. Do not overwrite them
    // even if the client would discard the delayed pickup response.
    if( const auto pickup = authority.take_guest_pickup( viewer.endpoint );
        pickup && pickup->sequence == viewer.terrain.last_action &&
        viewer.inventory.revision == viewer.interaction_inventory_revision ) {
        const fp3d_inventory::scoped_hotbar use( viewer.bar );
        const auto result = viewer.inventory.handle( *viewer.player, area, browse_request( pickup->target ),
                            viewer.terrain.surveyed, authority.time().action_time );
        if( !result.empty() ) {
            send_message( key, kind::inventory, "pickup:" + std::to_string( pickup->sequence ) + ":" + result );
        }
    }
    const bool map_due = now >= viewer.next_map;
    if( map_due ) {
        realtime::refresh_region( area );
        // Evaluate sight with this player's light and equipment.
        viewer.player->recalc_sight_limits();
        viewer.next_map = now + std::chrono::milliseconds( 200 );
    }
    const auto publish_map = [&]() {
        if( !map_due ) {
            return;
        }
        viewer.inventory.share_sight( *viewer.player );
        viewer.terrain.publish( *viewer.player, key, authority.time().tick.value, &viewer.inventory );
        const auto closed = viewer.inventory.check_talk( *viewer.player, area );
        if( !closed.empty() ) {
            send_message( key, kind::inventory, closed );
        }
    };
    const auto tick = authority.time().tick.value;
    const auto link = fp3d_multiplayer::traffic_stats( key );
    const bool hybrid = link.hybrid && !link.prefer_reliable;
    // A wall-clock deadline can fall just after a simulation step. Don't
    // skip that tick or consume the next tick's slot on a redraw.
    const bool fresh_motion = hybrid && tick > viewer.fast_tick;
    const bool new_reliable_pose = !hybrid && tick > viewer.reliable_pose_tick;
    if( !tilecontext || ( !fresh_motion && !new_reliable_pose && now < viewer.next_poses ) ) {
        publish_map();
        return;
    }
    if( !hybrid ) {
        // Send the result of the step that consumed input, not a second
        // wall-clock poll of the previous step. Retain an idle keepalive.
        viewer.next_poses = now + std::chrono::milliseconds( 100 );
    } else if( now >= viewer.next_poses ) {
        const auto period = std::chrono::milliseconds( 50 );
        viewer.next_poses = viewer.next_poses + period <= now ? now + period : viewer.next_poses + period;
    }
    auto cars = chassis_motion( *viewer.player, area, viewer.terrain );
    if( fresh_motion ) {
        using namespace fp3d_net;
        const bool pressure = link.loss >= 5 || link.jitter > 35 || link.tcp_pending > 65536;
        const auto pos = viewer.player->pos_abs();
        motion_batch players;
        bool moving = false;
        players.version = authority.state_version();
        std::map<std::uint64_t, motion> latest;
        const auto player = [&]( const avatar &who, realtime::player_id endpoint ) {
            const auto input = authority.player_input( endpoint );
            if( !input || ( &who != viewer.player.get() && !guest_sees( *viewer.player, who ) ) ) {
                return;
            }
            if( &who == viewer.player.get() ) {
                players.ack = input->acknowledged_sequence;
            }
            const auto offset = who.realtime_tile_position();
            motion m;
            m.id = input->entity.value;
            m.x = who.pos_abs().x() + offset[0];
            m.y = who.pos_abs().y() + offset[1];
            m.z = who.posz();
            m.left = who.facing == FacingDirection::LEFT;
            m.posture = peer_pose::posture( who, area );
            m.heading = input->view_heading_degrees;
            const auto old = viewer.last_players.find( m.id );
            if( old != viewer.last_players.end() && old->second.z == m.z ) {
                const double dt = ( tick - viewer.fast_tick ) * .05;
                m.vx = ( m.x - old->second.x ) / dt;
                m.vy = ( m.y - old->second.y ) / dt;
                moving |= m.vx || m.vy || old->second.vx || old->second.vy ||
                          m.left != old->second.left || m.posture != old->second.posture ||
                          m.heading != old->second.heading;
            } else {
                moving = true;
            }
            latest[m.id] = m;
            players.rows.push_back( m );
        };
        player( *viewer.player, viewer.endpoint );
        player( get_avatar(), realtime::player_id{ 1 } );
        for( const auto &entry : guests ) {
            if( entry.second.get() != &viewer ) {
                player( *entry.second->player, entry.second->endpoint );
            }
        }
        viewer.last_players = std::move( latest );
        viewer.fast_tick = tick;
        if( !players.rows.empty() && ( moving || players.ack != viewer.last_motion_ack ||
                                       tick >= viewer.refresh_motion ) &&
            fp3d_multiplayer::send_fast( key, fast_kind::players, tick, encode_motion( fast_kind::players, players ) ) ) {
            viewer.last_motion_ack = players.ack;
            viewer.refresh_motion = tick + 4;
        }
        const auto dist = [&]( const motion &m ) {
            return std::max( std::abs( m.x - pos.x() ), std::abs( m.y - pos.y() ) );
        };
        const auto dispatch = [&]( fast_kind type, std::vector<motion> rows, size_t width, size_t packets ) {
            std::sort( rows.begin(), rows.end(), [&]( const motion &lhs, const motion &rhs ) {
                return dist( lhs ) < dist( rhs );
            } );
            if( rows.size() > width * packets ) {
                // Reserve the last packet for a rotating slice of the overflow.
                // The nearest one or more packets retain their regular cadence.
                size_t &cursor = type == fast_kind::actors ? viewer.actor_cursor : viewer.car_cursor;
                const size_t fixed = ( packets - 1 ) * width;
                const size_t count = rows.size() - fixed;
                auto begin = rows.begin() + fixed;
                std::rotate( begin, begin + cursor % count, rows.end() );
                cursor = ( cursor + width ) % count;
            }
            motion_batch batch;
            for( size_t offset = 0; offset < rows.size() && offset / width < packets; offset += width ) {
                batch.rows.assign( rows.begin() + offset, rows.begin() + std::min( rows.size(), offset + width ) );
                fp3d_multiplayer::send_fast( key, type, tick, encode_motion( type, batch ) );
            }
        };
        dispatch( fast_kind::vehicles, cars, 32, 2 );
        // This pass captures no JSON, outfits, health, effects or other reliable state.
        // The reliable stream must have established visibility before a transform can be sent.
        std::vector<motion> actors;
        const bool distant = tick >= viewer.next_far_tick;
        if( distant ) {
            viewer.next_far_tick = tick + ( pressure ? 4 : 3 );
        }
        if( viewer.sent_creatures.z == pos.z() && !viewer.sent_creatures.positions.empty() ) {
            std::optional<realtime::cabin_sight> cabin;
            if( viewer.player->in_vehicle ) {
                cabin.emplace( area, *viewer.player );
            }
            for( const Creature &who : g->all_creatures() ) {
                const auto id = who.realtime_entity_id();
                if( !id || who.is_avatar() || who.is_dead_state() || who.is_hallucination() ||
                    who.posz() != pos.z() || !viewer.sent_creatures.positions.count( id ) ||
                    ( !distant && square_dist( pos, who.pos_abs() ) > 12 ) ||
                    !guest_sees_tile( *viewer.player, who.pos_abs() ) || !viewer.player->sees( area, who ) ) {
                    continue;
                }
                const auto offset = who.realtime_tile_position();
                motion m;
                m.id = id;
                m.x = who.pos_abs().x() + offset[0];
                m.y = who.pos_abs().y() + offset[1];
                m.z = pos.z();
                m.left = who.facing == FacingDirection::LEFT;
                const auto &old = viewer.sent_creatures.positions.at( id );
                m.vx = m.x - old.x;
                m.vy = m.y - old.y;
                if( m.x != old.x || m.y != old.y || m.left != old.left || distant ) {
                    actors.push_back( m );
                }
            }
        }
        dispatch( fast_kind::actors, std::move( actors ), 48, pressure ? 2 : 5 );
    }
    // Send transforms for known entities before building/compressing a map update.
    publish_map();
    // Keep first-person art and grip in the same reliable update as the
    // character's weapon, including swaps and returning to empty hands.
    const auto held = viewer.player->get_wielded_item();
    const fp3d_inventory::slot_icon hand{
        held ? fp3d_snapshot::item_sprite_id( *held ) : std::string(),
        held && held->has_itype_variant( false ) ? held->itype_variant().id : std::string()
    };
    if( viewer.last_speed_offer != authority.work_speed_offer() ||
        hand.id != viewer.last_held.id || hand.variant != viewer.last_held.variant ) {
        viewer.next_hud = {};
    }
    const bool hit = realtime::guest_hit_pending( *viewer.player );
    // Keep the striking pose and its visible map effect in the same reliable
    // update, even when ordinary actor updates are throttled.
    const bool impact = fp3d_debris::pending_after( viewer.player->getID().get_value(),
                        viewer.player->posz(), viewer.sent_creatures.last_impact );
    if( hybrid && !hit && !impact && !viewer.resend_creatures && !realtime::guest_notice( *viewer.player ) &&
        viewer.terrain.payment_warning == realtime::spell_refusal::none &&
        now < viewer.next_hud && now < viewer.next_reliable &&
        viewer.player->is_dead_state() == ( viewer.death_tick != 0 ) ) {
        return;
    }
    viewer.next_reliable = now + std::chrono::milliseconds( 200 );
    if( ( impact || now >= viewer.next_creatures ) && tick > viewer.sent_creatures.tick ) {
        viewer.next_creatures = now + std::chrono::milliseconds( 100 );
        const auto &sent = viewer.sent_creatures;
        const creature_frame empty;
        const auto &base = viewer.resend_creatures ? empty : sent;
        const bool refresh_all = !base.tick || now >= viewer.next_distant || base.z != viewer.player->posz();
        std::optional<fp3d_curtain::sight> eye;
        if( viewer.terrain.validate_peek( *viewer.player, area ) ) {
            eye.emplace( *viewer.player, *viewer.terrain.peek_window );
        }
        auto frame = creature_frame::capture( *viewer.player, tick, refresh_all ? nullptr : &base );
        if( refresh_all ) {
            viewer.next_distant = now + std::chrono::milliseconds( 300 );
        }
        if( ( !base.tick || base.z != frame.z || base.rows != frame.rows ||
              ( !frame.captions.empty() && frame.captions.back().serial > base.last_impact ) ||
              ( !frame.impacts.empty() && frame.impacts.back().serial > base.last_impact ) ||
              ( !frame.projectiles.empty() && frame.projectiles.back().serial > base.last_impact ) ||
              ( !frame.spell_effects.empty() && frame.spell_effects.back().serial > base.last_impact ) ||
              ( !frame.debris.empty() && frame.debris.back().serial > base.last_impact ) ||
              now >= viewer.actor_keepalive ) &&
            send_message( key, kind::creatures, frame.encode( base ) ) ) {
            viewer.resend_creatures = false;
            viewer.sent_creatures = std::move( frame );
            viewer.actor_keepalive = now + std::chrono::milliseconds( 500 );
        }
    }
    std::ostringstream buffer;
    JsonOut out( buffer );
    out.start_object();
    out.member( "tick", authority.time().tick.value );
    out.member( "version", authority.state_version() );
    if( const auto prompt = authority.guest_water_request( viewer.endpoint ) ) {
        out.member( "water_prompt", prompt );
        if( authority.guest_drop_request( viewer.endpoint ) ) {
            out.member( "drop_prompt", true );
        }
    }
    if( map_due ) {
        // A fresh map may have introduced or removed chassis IDs.
        cars = chassis_motion( *viewer.player, area, viewer.terrain );
    }
    write_chassis_motion( out, cars );
    if( const auto input = authority.player_input( viewer.endpoint ) ) {
        out.member( "ack", input->acknowledged_sequence );
    }
    if( viewer.player->is_dead_state() && awaiting_respawn( *viewer.player ) ) {
        if( !viewer.death_tick ) {
            viewer.death_tick = std::max<std::uint64_t>( 1, tick );
        }
        out.member( "death_tick", viewer.death_tick );
        out.member( "room_start", !character_origin( *viewer.player ) && legacy_start );
        out.member( "respawn_failed", viewer.respawn_failed );
        out.member( "respawn_replies", viewer.respawn_replies );
        out.member( "respawn_targets" );
        out.start_array();
        for( const auto &[endpoint, name] : living_players() ) {
            out.start_object();
            out.member( "id", endpoint );
            out.member( "name", name );
            out.end_object();
        }
        out.end_array();
    }
    if( const auto progress = authority.guest_attack_progress( viewer.endpoint ) ) {
        out.member( "attack_progress", *progress );
    }
    const int reach = modern_reach::range( *viewer.player, held );
    if( reach && !viewer.player->is_dead_state() ) {
        out.member( "aim_range", std::min( 64, reach ) );
        out.member( "reach_weapon", held->typeId().str() );
        const auto result = authority.reach_feedback( viewer.endpoint );
        out.member( "reach_cue", static_cast<int>( result.status ) );
        out.member( "reach_strike", result.strike );
    } else if( modern_throw::ready( held ) && !viewer.player->is_dead_state() ) {
        out.member( "aim_range", std::clamp( viewer.player->throw_range( *held ), 0, 64 ) );
        out.member( "throwing", true );
        out.member( "armed_throw", held->active && held->countdown_point != calendar::turn_max );
    } else if( held && held->is_gun() && !viewer.player->is_dead_state() ) {
        const auto mode = held->gun_current_mode();
        if( mode && !mode.melee() ) {
            out.member( "aim_range", std::clamp( mode->gun_range( viewer.player.get() ), 1, 64 ) );
        }
    }
    if( const auto value = authority.guest_steadiness( viewer.endpoint ) ) {
        out.member( "steadiness", *value );
    }
    auto next_environment = viewer.environment;
    if( now >= viewer.next_hud ) {
        const auto &weather = get_weather();
        next_environment = peer_environment{
            g->get_seed(), authority.world_day_minutes(), to_turn<int>( calendar::turn ),
            static_cast<int>( season_of_year( calendar::turn ) ), weather.weather_id.str(),
            static_cast<int>( std::lround( 100 * units::to_celsius(
                    get_weather().get_temperature( viewer.player->pos_bub( area ) ) ) ) ),
            weather.winddirection, weather.windspeed, weather.lightning_active
        };
        next_environment->write_changes( out, viewer.environment );
        viewer.next_hud = now + std::chrono::milliseconds( 200 );
        viewer.last_speed_offer = authority.work_speed_offer();
        const fp3d_inventory::scoped_hotbar use( viewer.bar );
        auto hud = fp3d_hud::capture_peer( *viewer.player );
        viewer.inventory.append_markers( *viewer.player, hud );
        out.member( "hud" );
        out.start_object();
        out.member( "survey", overmap_sight_revision() );
        out.member( "ping", latency_ms( key ) );
        viewer.terrain.cabin.publish( *viewer.player, area, out, hud );
        out.member( "time", hud.day_time );
        out.member( "temp", hud.temperature );
        out.member( "summary", hud.status );
        out.member( "classic_rows", hud.expanded );
        const avatar &worker = authority.work_owner( *viewer.player );
        const auto work_id = worker.has_effect( efftype_id( "sleep" ) ) ?
                             std::string( "sleep" ) : worker.activity.id().str();
        if( peer_activity_visible( work_id ) || &worker != viewer.player.get() ||
            ( viewer.last_speed_offer && worker.activity ) ) {
            if( const auto work = fp3d_hud::room_activity_status( authority, *viewer.player, area ) ) {
                out.member( "work" );
                out.start_array();
                out.write( work_id );
                out.write( work->title );
                out.write( work->progress.value_or( -1.f ) );
                out.write( work->remaining );
                out.write( work->can_cancel );
                out.write( work->icon );
                if( work->assisting.entity ) {
                    out.write( work->assisting.entity );
                    out.write( work->assisting.work );
                }
                out.end_array();
                if( work->speed_offer ) {
                    out.member( "work_speed", work->speed_offer );
                    out.member( "work_accelerated", work->accelerated );
                }
            }
        }
        viewer.terrain.publish_payment( *viewer.player, out );
        if( &worker == viewer.player.get() && work_id == "ACT_PULL_CREATURE" &&
            worker.activity.moves_left == 0 && worker.activity.realtime_work_id ) {
            out.member( "pull_job", worker.activity.realtime_work_id );
            out.member( "pull_options" );
            out.start_array();
            size_t count = 0;
            for( const auto &option : authority.pull_targets( worker, area ) ) {
                if( ++count > 64 ) {
                    break;
                }
                out.start_array();
                out.write( option.id.value );
                out.write( option.name );
                out.write( option.dx );
                out.write( option.dy );
                out.end_array();
            }
            out.end_array();
        }
        if( &worker == viewer.player.get() && work_id == "ACT_INVOKE_ITEM" ) {
            viewer.terrain.cabin.publish_links( worker, area, out );
        }
        if( &worker == viewer.player.get() && work_id == "ACT_GAME" &&
            worker.activity.realtime_work_id && portable_program( worker.activity.get_value( 0 ) ) ) {
            out.member( "game_job", worker.activity.realtime_work_id );
            out.member( "program", worker.activity.get_value( 0 ) );
        }
        out.member( "mission", hud.mission );
        out.member( "compass" );
        out.start_array();
        size_t count = 0;
        for( const auto &marker : hud.map_markers ) {
            if( ++count > 64 ) {
                break;
            }
            out.start_array();
            out.write( marker.heading );
            out.write( marker.distance );
            out.write( static_cast<int>( marker.red ) );
            out.write( static_cast<int>( marker.green ) );
            out.write( static_cast<int>( marker.blue ) );
            out.write( static_cast<int>( marker.mission_icon ) );
            out.write( marker.tracked );
            out.end_array();
        }
        out.end_array();
        out.member( "movement", hud.movement_mode );
        out.member( "noise", hud.nearby_sound );
        out.member( "sounds" );
        out.start_array();
        for( const auto &marker : sounds::get_realtime_markers( *viewer.player ) ) {
            out.start_array();
            out.write( marker.position.x() );
            out.write( marker.position.y() );
            out.write( marker.position.z() );
            out.write( marker.opacity );
            out.end_array();
        }
        out.end_array();
        out.member( "held", hud.held_item_icon.id );
        if( hud.held_two_handed.has_value() ) {
            out.member( "held_two_handed", *hud.held_two_handed );
        }
        const auto sources = realtime::equipped_spell_sources( *viewer.player );
        if( !sources.empty() ) {
            out.member( "spell_sources", sources );
        }
        if( held && hud.held_item_icon.id.compare( 0, 5, "wand_" ) == 0 &&
            ( held->is_broken() || !held->ammo_sufficient( viewer.player.get(), "cast_spell" ) ) ) {
            out.member( "wand_empty", true );
        }
        out.member( "weapon_mode", hud.weapon_mode );
        // A lobby guest has no finalized world item factory. Send display data,
        // never trust the guest's labels or a menu index for combat resolution.
        out.member( "weapon_choices" );
        out.start_array();
        for( const auto &entry : weapon_mode::options( *viewer.player, true ) ) {
            out.start_array();
            out.write( entry.id );
            out.write( entry.label );
            out.write( entry.detail );
            out.write( entry.locked ? 2 : entry.passive ? 1 : 0 );
            out.end_array();
        }
        out.end_array();
        if( hand.id != hud.held_item_icon.id ) {
            out.member( "held_sprite", hand.id );
        }
        out.member( "variant", hand.variant );
        out.member( "active", fp3d_inventory::active_slot() );
        out.member( "bar" );
        out.start_array();
        for( const auto &icon : fp3d_inventory::slot_icons( *viewer.player, false ) ) {
            out.start_array();
            out.write( icon.id );
            out.write( icon.variant );
            out.end_array();
        }
        out.end_array();
        out.member( "weapon", hud.weapon_status );
        out.member( "empty", hud.weapon_empty );
        out.member( "warnings", hud.warnings );
        out.member( "effects" );
        out.start_array();
        for( const auto &icon : hud.effect_icons ) {
            out.start_array();
            out.write( icon.tile_id );
            out.write( icon.label );
            out.end_array();
        }
        out.end_array();
        out.member( "body" );
        out.start_array();
        for( const auto &part : hud.body_regions ) {
            out.start_array();
            out.write( part.current );
            out.write( part.maximum );
            out.write( string_from_color( part.color ) );
            out.end_array();
        }
        out.end_array();
        out.member( "status" );
        out.start_array();
        // Keep the original five meters on the wire. Send exact mana separately
        // so the receiving screen can preview its own selected spell cost.
        for( const auto &meter : hud.status_entries ) {
            if( hud.mana && &meter == &hud.status_entries.back() ) {
                break;
            }
            out.start_array();
            out.write( meter.label );
            out.write( meter.value );
            out.write( meter.fill );
            out.write( meter.rgb );
            out.end_array();
        }
        out.end_array();
        if( hud.mana ) {
            out.member( "mana", std::array<int, 2>{ hud.mana->current, hud.mana->maximum } );
        }
        out.end_object();
    }
    decltype( viewer.outfits ) visible_outfits;
    out.member( "players" );
    out.start_array();
    const auto pose = [&]( const avatar &who, const std::string &name, realtime::player_id id ) {
        const auto input = authority.player_input( id );
        if( !input || ( &who != viewer.player.get() && !guest_sees( *viewer.player, who ) ) ) {
            return;
        }
        const auto pos = who.pos_abs();
        const auto offset = who.realtime_tile_position();
        out.start_object();
        out.member( "id", input->entity.value );
        out.member( "name", name );
        out.member( "x", pos.x() + offset[0] );
        out.member( "y", pos.y() + offset[1] );
        out.member( "z", pos.z() );
        out.member( "left", who.facing == FacingDirection::LEFT );
        if( &who != viewer.player.get() ) {
            if( const auto progress = player_progress( who ) ) {
                out.member( "attack_progress", *progress );
            }
        }
        if( const auto drag = realtime::dragging_furniture( who ) ) {
            // Send only a visible fixture's anchor, never off-screen terrain.
            if( guest_sees_tile( *viewer.player, drag->tile ) ) {
                out.member( "drag", std::array<int, 4>{ drag->tile.x(), drag->tile.y(),
                            drag->grip.x, drag->grip.y } );
            }
        }
        out.member( "posture", peer_pose::posture( who, area ) );
        out.member( "map_color", string_from_color( who.symbol_color() ) );
        const auto job = authority.work_for( who );
        if( !job.activity.empty() ) {
            out.member( "job", job.activity );
            out.member( "assignment", job.work );
            out.member( "helping", job.helping );
            out.member( "crew", job.participants );
            if( job.listening ) {
                out.member( "listening", true );
            }
        }
        if( const vehicle *car = realtime::passenger_vehicle( area, who );
            car && car->realtime_entity_id ) {
            const int seat = realtime::passenger_seat( *car, who );
            const auto mount = car->part( seat ).mount;
            out.member( "rider" );
            out.start_array();
            out.write( car->realtime_entity_id );
            out.write( mount.x() );
            out.write( mount.y() );
            out.end_array();
        }
        const auto old = viewer.outfits.find( input->entity.value );
        auto &look = visible_outfits[input->entity.value];
        look = player_outfit::capture( who );
        look.write_changes( out, old == viewer.outfits.end() ? nullptr : &old->second );
        out.end_object();
    };
    pose( *viewer.player, viewer.record.nickname, viewer.endpoint );
    pose( get_avatar(), host_identity().name, realtime::player_id{ 1 } );
    for( const auto &entry : guests ) {
        const auto &guest = *entry.second;
        if( &guest != &viewer ) {
            pose( *guest.player, guest.record.nickname, guest.endpoint );
        }
    }
    out.end_array();
    // One pending result per caster. Clear it only after reliable enqueue.
    using realtime::spell_refusal;
    const auto refusal = viewer.terrain.payment_warning;
    if( refusal != spell_refusal::none ) {
        out.member( "spell_refusal", refusal == spell_refusal::tools ? "tools" :
                    refusal == spell_refusal::bionic ? "bionic" : "changed" );
    }

    if( hit ) {
        out.member( "hit_seq", viewer.hit_sequence + 1 );
    }
    const auto effects = sounds::pending_effects( *viewer.player );
    if( !effects.empty() ) {
        out.member( "audio_seq", viewer.audio_sequence + 1 );
        out.member( "audio" );
        out.start_array();
        for( const auto &effect : effects ) {
            out.start_array();
            out.write( effect.id );
            out.write( effect.variant );
            out.write( effect.season );
            out.write( effect.indoors );
            out.write( effect.night );
            out.write( effect.volume );
            out.write( effect.bearing );
            out.end_array();
        }
        out.end_array();
    }
    const bool notice = write_guest_notice( out, *viewer.player, static_cast<size_t>( buffer.tellp() ) );
    out.end_object();
    if( send_message( key, kind::poses, buffer.str() ) ) {
        viewer.reliable_pose_tick = tick;
        if( hit ) {
            ++viewer.hit_sequence;
            realtime::consume_guest_hit( *viewer.player );
        }
        viewer.terrain.payment_warning = spell_refusal::none;
        if( !effects.empty() ) {
            ++viewer.audio_sequence;
            sounds::consume_effects( *viewer.player, effects.size() );
        }
        if( notice ) {
            realtime::consume_guest_notice( *viewer.player );
        }
        viewer.environment = std::move( next_environment );
        viewer.last_held = hand;
        viewer.outfits = std::move( visible_outfits );
    }
}

respawn_targets admission_server::living_players() const
{
    respawn_targets result;
    if( !get_avatar().is_dead_state() ) {
        result.emplace_back( 1, host_identity().name );
    }
    for( const auto &[key, guest] : guests ) {
        if( !guest->leaving && transport_open( key ) && !guest->player->is_dead_state() ) {
            result.emplace_back( guest->endpoint.value, guest->record.nickname );
        }
    }
    return result;
}

bool admission_server::try_respawn( std::uint64_t endpoint, std::uint64_t near )
{
    if( session_phase() != phase::hosting || !world_generator->active_world ) {
        return false;
    }
    std::optional<tripoint_abs_ms> center;
    if( !near ) {
        center = world_origin( world_generator->active_world->folder_path(), true );
        if( !center && endpoint == 1 ) {
            center = respawn_origin;
        }
    }
    std::vector<tripoint_abs_ms> occupied;
    if( !get_avatar().is_dead_state() ) {
        occupied.push_back( get_avatar().pos_abs() );
        if( near == 1 ) {
            center = get_avatar().pos_abs();
        }
    }
    for( const auto &[key, guest] : guests ) {
        if( !near && !center && guest->endpoint.value == endpoint ) {
            center = character_origin( *guest->player );
            if( !center ) {
                center = respawn_origin;
            }
        }
        if( !guest->player->is_dead_state() ) {
            occupied.push_back( guest->player->pos_abs() );
            if( near == guest->endpoint.value && !guest->leaving && transport_open( key ) ) {
                center = guest->player->pos_abs();
            }
        }
    }
    if( !center ) {
        return false;
    }
    const auto spawn = find_respawn( reality_bubble(), *center, occupied );
    if( !spawn || !authority.respawn_player( realtime::player_id{ endpoint }, *spawn ) ) {
        return false;
    }
    next_roster = {};
    const auto due = clock_type::now() + std::chrono::seconds( 1 );
    life_save_due = life_changed ? std::min( life_save_due, due ) : due;
    life_changed = true;
    return true;
}

void admission_server::run_host_commands()
{
    if( !initialized() || session_phase() != phase::hosting || !view().host ) {
        return;
    }
    // Run at a frame boundary, outside SDL input, network iteration and
    // nested menus. All targets are bound to the original connection nonce.
    using action = chat::host_command::action;
    while( const auto command = chat::take_command() ) {
        const auto &room = view();
        const auto member_for = [&]( const std::string &key ) {
            return std::find_if( room.members.begin(), room.members.end(), [&]( const auto &member ) {
                return !key.empty() && member.connection_id == key;
            } );
        };
        const auto from = member_for( command->source );
        if( command->kind == action::set_spawn ) {
            if( from == room.members.end() || !from->host || !from->self ||
                !world_generator->active_world || get_avatar().is_dead_state() ) {
                chat::notice( fp3d_ui::text( "Cannot set world spawn now.", "当前无法设置世界重生点。" ) );
                continue;
            }
            const auto pos = get_avatar().pos_abs();
            if( !set_world_spawn( world_generator->active_world->folder_path(), pos ) ) {
                chat::notice( fp3d_ui::text( "Failed to save world spawn.", "世界重生点保存失败。" ) );
                continue;
            }
            respawn_origin = pos;
            legacy_start = false;
            chat::notice( fp3d_ui::text( "World spawn updated.", "已更改世界重生点" ) );
            continue;
        }
        const auto to = member_for( command->destination );
        if( !room.host || from == room.members.end() || to == room.members.end() ||
            ( from == to && command->kind != action::kill ) ) {
            chat::notice( fp3d_ui::text( "Player disconnected.", "玩家已离线。" ) );
            continue;
        }
        const auto &key = command->destination;
        const std::string name = to->name;
        if( command->kind == action::kick ) {
            // The transport may immediately invalidate both roster iterators.
            if( !from->host || !from->self || to->host || to->self ||
                !kick( key ) ) {
                chat::notice( fp3d_ui::text( "Unable to kick ", "无法踢出 " ) + name );
                continue;
            }
            if( !transport_open( key ) ) {
                const auto entry = guests.find( key );
                if( entry != guests.end() ) {
                    entry->second->leaving = true;
                    authority.set_guest_active( entry->second->endpoint, false );
                }
            }
            // Departures follow the normal save-before-detach path. EOS
            // completes asynchronously and is observed in service().
            chat::notice( fp3d_ui::text( "Kick requested for ", "已请求踢出 " ) + name );
            next_roster = {};
            continue;
        }
        const auto endpoint = [&]( const fp3d_eos::member &member ) -> realtime::player_id {
            if( member.host && member.self ) {
                return realtime::player_id{ 1 };
            }
            const auto it = guests.find( member.connection_id );
            if( it == guests.end() || it->second->leaving || !transport_open( member.connection_id ) ) {
                return {};
            }
            return it->second->endpoint;
        };
        const auto source = endpoint( *from );
        const auto destination = endpoint( *to );
        if( !source.value || !destination.value ) {
            chat::notice( fp3d_ui::text( "Both players must be in the game.", "双方都需要已进入游戏。" ) );
            continue;
        }
        if( command->kind == action::kill ) {
            if( !from->host || !from->self ) {
                chat::notice( fp3d_ui::text( "Only the host can use this command.", "仅房主可使用此指令。" ) );
                continue;
            }
            avatar &target = to->host && to->self ? get_avatar() : *guests.at( key )->player;
            if( target.is_dead_state() || awaiting_respawn( target ) ) {
                chat::notice( name + fp3d_ui::text( " is already dead.", " 已经死亡。" ) );
                continue;
            }
            // Use the character's own anatomy. Normal death processing handles
            // the host's watch mode and each guest's map, hotbar and inventory.
            for( const bodypart_id &part : target.get_all_body_parts( get_body_part_flags::only_main ) ) {
                if( part->is_vital ) {
                    target.clear_killer();
                    target.set_part_hp_cur( part, 0 );
                    break;
                }
            }
            if( !target.is_dead_state() ) {
                chat::notice( fp3d_ui::text( "Cannot kill ", "无法杀死 " ) + name );
                continue;
            }
            next_roster = {};
            for( auto &[connection, guest] : guests ) {
                guest->next_poses = {};
                guest->next_reliable = {};
                if( guest->endpoint == destination ) {
                    guest->next_hud = {};
                }
            }
            continue;
        }
        if( !authority.teleport_player( source, destination ) ) {
            chat::notice( fp3d_ui::text( "Cannot teleport. Check for a safe tile, death, sleep, work, hauling or riding.",
                                        "无法传送。请检查附近是否有安全空地、双方是否存活，以及被传送者是否在睡眠、工作、拖拽或乘骑。" ) );
            continue;
        }
        for( auto &[connection, guest] : guests ) {
            guest->next_poses = {};
            guest->next_reliable = {};
            guest->next_creatures = {};
            guest->resend_creatures = true;
            guest->last_players.clear();
            if( guest->endpoint == source ) {
                guest->terrain.force_full = true;
                guest->environment.reset();
                guest->next_map = {};
                guest->next_hud = {};
            }
        }
        next_roster = {};
        chat::notice( from->name + fp3d_ui::text( " teleported near ", " 已传送到 " ) + name +
                      fp3d_ui::text( ".", " 附近。" ) );
    }
}

std::optional<bool> admission_server::checkpoint_changes( bool host_watching )
{
    if( session_phase() != phase::hosting || !world_generator->active_world ) {
        return std::nullopt;
    }
    run_host_commands();
    const bool keep = world_generator->active_world->simulation_settings().keep_inventory_on_death;
    const auto settle = [&]( avatar &who, map &area ) {
        if( who.is_dead_state() && !awaiting_respawn( who ) && settle_death( who, area, keep ) ) {
            if( !life_changed ) {
                life_save_due = clock_type::now() + std::chrono::seconds( 3 );
            }
            life_changed = true;
        }
    };
    if( host_watching ) {
        settle( get_avatar(), reality_bubble() );
    }
    for( const auto &entry : guests ) {
        auto &guest = *entry.second;
        const realtime::scoped_player_messages personal( guest.player.get() );
        if( guest.leaving || guest.player->is_dead_state() ) {
            // Save progress and free shared targets before the checkpoint, not just on detach.
            authority.release_guest_reservations( guest.endpoint );
        }
        if( guest.player->is_dead_state() ) {
            const fp3d_inventory::scoped_hotbar use( guest.bar );
            settle( *guest.player, authority.guest_map( guest.endpoint ) );
            if( guest.respawn_near && !guest.leaving && transport_open( entry.first ) ) {
                guest.respawn_failed = !try_respawn( guest.endpoint.value, *guest.respawn_near );
                guest.respawn_near.reset();
                ++guest.respawn_replies;
                guest.next_reliable = {};
                guest.next_poses = {};
                if( !guest.respawn_failed ) {
                    guest.death_tick = 0;
                    guest.next_hud = {};
                    guest.next_map = {};
                    guest.resend_creatures = true;
                    // Invalidate old item handles and dialogue without reusing
                    // a pre-death panel revision or losing explored map markers.
                    auto &panel = guest.inventory;
                    inventory_session fresh;
                    fresh.revision = panel.revision + 1;
                    fresh.item_revision = panel.item_revision;
                    fresh.health_revision = panel.health_revision;
                    fresh.order_revision = panel.order_revision;
                    panel = std::move( fresh );
                    panel.join_survey( guest.terrain.surveyed );
                    panel.restore_markers( *guest.player, guest.terrain.surveyed );
                }
            }
        }
    }
    // Publish death/respawn first. A quick respawn shares the death checkpoint.
    if( clock_type::now() < retry_checkpoint ||
        ( ( !life_changed || clock_type::now() < life_save_due ) &&
          std::none_of( guests.begin(), guests.end(), []( const auto &entry ) {
              return entry.second->leaving;
          } ) ) ) {
        return std::nullopt;
    }
    // A standalone character file would duplicate items after a rollback of the
    // map. Freeze the avatar before detaching, and publish it with the same
    // transaction as the map. Reconnects in this room use the frozen record.
    // Keep the death checkpoint and the normal manual/autosave schedule intact.
    const bool world_checkpoint = life_changed && clock_type::now() >= life_save_due;
    if( world_checkpoint ) {
        if( !g->save() ) {
            retry_checkpoint = clock_type::now() + std::chrono::seconds( 3 );
            return false;
        }
        life_changed = false;
    }
    for( auto it = guests.begin(); it != guests.end(); ) {
        auto &guest = *it->second;
        if( !guest.leaving ) {
            ++it;
            continue;
        }
        if( !world_checkpoint ) {
            std::string snapshot;
            bool saved = false;
            try {
                saved = save_guest( guest, nullptr, &snapshot );
            } catch( const std::exception &error ) {
                DebugLog( D_WARNING, D_MAIN ) << "Guest departure save failed: " << error.what();
            }
            if( !saved ) {
                retry_checkpoint = clock_type::now() + std::chrono::seconds( 3 );
                return false;
            }
            departures.insert_or_assign( guest.record.id, offline_guest{ guest.record, std::move( snapshot ) } );
        }
        const auto &key = it->first;
        chat::remove( key );
        if( guest.announced ) {
            chat::departed( guest.record.owner, guest.record.id, guest.record.nickname );
        }
        realtime::forget_guest_scent( *guest.player );
        sounds::forget_listener( *guest.player );
        authority.detach_guest( guest.endpoint );
        join_order.erase( std::remove( join_order.begin(), join_order.end(), key ), join_order.end() );
        preparing.erase( key );
        lobby_sent.erase( key );
        peers.erase( key );
        it = guests.erase( it );
    }
    // A departure alone has not advanced the world's last-save timestamp.
    return world_checkpoint ? std::optional<bool>( true ) : std::nullopt;
}

bool admission_server::ensure_item_index()
{
    if( items ) {
        return true;
    }
    if( !world_generator->active_world || session_phase() != phase::hosting ) {
        return false;
    }
    auto index = std::make_unique<realtime::room_item_index>( authority );
    if( !index->open( world_generator->active_world->folder_path(), world_id() ) ) {
        return false;
    }
    items = std::move( index );
    return true;
}

bool admission_server::identify_item( item &object )
{
    if( !running_server || session_phase() != phase::hosting ) {
        return true;
    }
    return running_server->ensure_item_index() && running_server->items->identify( object );
}

bool admission_server::prepare_item_save()
{
    auto *server = running_server;
    if( !server || session_phase() != phase::hosting ) {
        return true;
    }
    if( !server->ensure_item_index() ) {
        return false;
    }
    const scoped_crash_stage crash( "host saving items (guests, peers, tick)",
                                    static_cast<int>( server->guests.size() ), static_cast<int>( server->peers.size() ),
                                    static_cast<int>( server->authority.time().tick.value ) );
    // save_maps() runs before the character files, so allocate the part
    // identifiers while the vehicles are still going to be serialized.
    realtime::remember_seat( reality_bubble(), get_avatar() );
    for( const auto &entry : server->guests ) {
        auto &guest = *entry.second;
        guest.record.seat = realtime::remember_seat( server->authority.guest_map( guest.endpoint ),
                            *guest.player );
    }
    auto &index = *server->items;
    index.prune();
    // Includes distant active regions and buffered terrain awaiting a save.
    // Do not walk the map buffer on every simulation step.
    for( const auto &entry : MAPBUFFER ) {
        if( entry.second && !index.identify( *entry.second ) ) {
            return false;
        }
    }
    if( !index.identify( get_avatar() ) ) {
        return false;
    }
    for( auto &entry : server->guests ) {
        if( !index.identify( *entry.second->player ) ) {
            return false;
        }
    }
    for( npc &person : g->all_npcs() ) {
        if( !person.is_hallucination() && !index.identify( person ) ) {
            return false;
        }
    }
    return true;
}

bool admission_server::save_guest( active_guest &guest, realtime::pending_game_save *pending,
                                   std::string *snapshot )
{
    const scoped_crash_stage crash( "host saving (guests, endpoint, tick)",
                                    static_cast<int>( guests.size() ), static_cast<int>( guest.endpoint.value ),
                                    static_cast<int>( authority.time().tick.value ) );
    if( !world_generator->active_world || !ensure_item_index() || !items->identify( *guest.player ) ) {
        return false;
    }
    auto &r = guest.record;
    const auto &body = *guest.player;
    const auto offset = body.realtime_tile_position();
    const auto pos = body.pos_abs();
    r.x = pos.x() + offset[0];
    r.y = pos.y() + offset[1];
    r.z = pos.z();
    r.awaiting_respawn = body.is_dead_state();
    r.seat = realtime::remember_seat( authority.guest_map( guest.endpoint ), body );
    r.last_played = std::time( nullptr );
    if( const auto input = authority.player_input( guest.endpoint ) ) {
        r.heading = input->view_heading_degrees;
    }
    const auto dir = world_generator->active_world->folder_path();
    realtime::checkpoint_guest_progress( *guest.player );
    const auto work = authority.guest_work( guest.endpoint );
    return store_character( dir, r, &body, guest.scenario, &guest.bar, pending, &work, snapshot ) &&
           guest.terrain.save_memory( dir, r.id, pending );
}

bool write_guest_notice( JsonOut &out, const avatar &recipient, size_t packet_size )
{
    const auto *notice = realtime::guest_notice( recipient );
    if( !notice ) {
        return false;
    }
    if( notice->size() > 15000 ) {
        // Do not let an invalid notice block this recipient's queue.
        realtime::consume_guest_notice( recipient );
        return false;
    }
    std::ostringstream encoded;
    JsonOut value( encoded );
    value.write( *notice );
    // Use the ordered poses stream's actual limit, not the generic control packet limit.
    if( packet_size + static_cast<size_t>( encoded.tellp() ) + 48 > fp3d_net::channel::poses_payload_limit ) {
        return false;
    }
    out.member( "notice", *notice );
    out.member( "notice_type", static_cast<int>( realtime::guest_notice_type( recipient ) ) );
    return true;
}

bool admission_server::broadcast_event( const std::string &message )
{
    if( !running_server || session_phase() != phase::hosting ) {
        return false;
    }
    // Only callers with an explicit public event use this path.
    for( const auto &entry : running_server->guests ) {
        realtime::queue_guest_notice( *entry.second->player, message );
    }
    return true;
}

void admission_server::mark_memory_saved()
{
    if( running_server ) {
        for( auto &entry : running_server->guests ) {
            entry.second->terrain.memory_dirty = false;
        }
        // Called only after pending_game_save::commit succeeds. Failed attempts
        // must leave the previous departure available for reconnect and retry.
        running_server->departures.clear();
    }
}

bool admission_server::save_all( realtime::pending_game_save *pending )
{
    if( running_server ) {
        for( const auto &[id, offline] : running_server->departures ) {
            const auto dir = world_generator->active_world->folder_path();
            const auto old = guest_character( dir, world_id(), offline.record.owner, id );
            const auto path = dir / "multiplayer" / ( id + ".guest.json" );
            if( !pending || !old || old->native_id != offline.record.native_id ||
                !pending->stage_multiplayer( path.get_unrelative_path(), [&]( std::ostream &stream ) {
                    stream << offline.snapshot;
                } ) ) {
                return false;
            }
        }
        for( auto &entry : running_server->guests ) {
            if( !running_server->save_guest( *entry.second, pending ) ) {
                return false;
            }
        }
    }
    return true;
}

std::string admission_server::admit( const std::string &key, const std::string &owner,
                                    const std::string &nickname, bool creating, const std::string &payload )
{
    if( payload.size() > 65536 ) {
        return "invalid";
    }
    const auto obj = json_loader::from_string( payload ).get_object();
    obj.allow_omitted_members();
    if( obj.get_string( "world" ) != world_id() ) {
        return "world";
    }
    const auto dir = world_generator->active_world->folder_path();
    if( !matching_rules( obj, rules_digest ) ) {
        return "incompatible";
    }
    const auto choice = obj.get_string( "choice" );
    if( guests.count( key ) == 0 ) {
        std::vector<tripoint_abs_ms> reserved = { get_avatar().pos_abs() };
        for( const auto &entry : guests ) {
            if( entry.second->record.owner == owner ) {
                return "occupied";
            }
            reserved.push_back( entry.second->player->pos_abs() );
        }
        const auto allowed = [&]( const tripoint_abs_ms &p ) { return safe_spawn( p, reserved ); };
        realtime::guest_work_checkpoint work;
        auto guest = std::make_unique<active_guest>();
        auto &r = guest->record;
        std::shared_ptr<map> region;
        map *restored_cabin = nullptr;
        const on_out_of_scope release_seat( [&] {
            if( restored_cabin ) {
                auto &rider = *guest->player;
                restored_cabin->unboard_passenger( rider, rider.pos_bub( *restored_cabin ) );
            }
        } );
        if( creating ) {
            if( choice != "host" && choice != "origin" ) {
                return "invalid";
            }
            auto center = std::make_optional( get_avatar().pos_abs() );
            if( choice == "origin" ) {
                center = world_origin( dir );
                if( !center ) {
                    return "origin";
                }
            }
            region = realtime::region_for( reality_bubble(), *center );
            const swap_map context( region ? *region : reality_bubble() );
            const auto pos = nearest_spawn( *center, allowed );
            if( !pos ) {
                return "space";
            }
            const auto draft = json_loader::from_string( obj.get_string( "draft" ) ).get_object();
            std::string rejection;
            guest->player = create_guest_avatar( draft, *pos, &rejection );
            if( !guest->player || guest->player->is_dead_state() ) {
                return rejection.empty() ? "invalid" : rejection;
            }
            guest->scenario = draft.get_string( "scenario" );
            r.world = world_id();
            r.owner = owner;
            r.name = guest->player->name;
            r.native_id = guest->player->getID().get_value();
            r.profession = guest->player->prof->ident().str();
        } else {
            const auto saved = guest_character( dir, world_id(), owner, choice );
            if( !saved ) {
                return "character";
            }
            r = *saved;
            const auto offline = departures.find( choice );
            const std::string *snapshot = nullptr;
            if( offline != departures.end() ) {
                if( offline->second.record.owner != owner || offline->second.record.native_id != r.native_id ) {
                    return "character";
                }
                r = offline->second.record;
                snapshot = &offline->second.snapshot;
            }
            guest->player = std::make_unique<avatar>();
            if( !restore_guest( dir, r, *guest->player, guest->scenario, &guest->bar, &work, snapshot ) ||
                !guest->terrain.load_memory( dir, r.id ) ) {
                return "character";
            }
            const auto pos = guest->player->pos_abs();
            if( pos.x() != std::floor( r.x ) || pos.y() != std::floor( r.y ) || pos.z() != r.z ) {
                return "character";
            }
            region = realtime::region_for( reality_bubble(), pos );
            const swap_map context( region ? *region : reality_bubble() );
            avatar &body = *guest->player;
            // Reconnecting does not reclaim driving control from the
            // current driver, even for old saves with native seat flags.
            body.controlling_vehicle = false;
            if( body.activity.id().str() == "ACT_START_ENGINES" ||
                body.activity.id().str() == "ACT_AUTODRIVE" ) {
                body.cancel_activity();
            }
            if( body.in_vehicle && r.seat && !r.awaiting_respawn ) {
                const auto try_region = [&]( map &area ) {
                    if( !restored_cabin && realtime::rejoin_seat( area, body, *r.seat ) ) {
                        restored_cabin = &area;
                    }
                };
                try_region( get_map() );
                if( region ) {
                    try_region( reality_bubble() );
                }
                for( const auto &active : realtime::active_regions() ) {
                    try_region( *active );
                }
            }
            // Prefer the original seat in a moving vehicle. If it was
            // taken, destroyed or unloaded, use an unoccupied safe tile.
            if( !restored_cabin && !r.awaiting_respawn && ( body.in_vehicle ?
                r.seat || !realtime::passenger_vehicle( get_map(), body ) : !allowed( pos ) ) ) {
                const auto landing = nearest_spawn( pos, allowed );
                if( !landing ) {
                    return "occupied";
                }
                body.in_vehicle = false;
                work.walking_to.reset(); // The original departure tile was no longer safe.
                body.setpos( *landing, false );
                body.set_realtime_tile_position( 0.5, 0.5 );
            } else if( !restored_cabin ) {
                body.set_realtime_tile_position( r.x - pos.x(), r.y - pos.y() );
            }
        }
        restore_origin( *guest->player, dir );
        r.nickname = nickname;
        // Never reuse a retired endpoint. Any queued command for it dies with the old binding.
        const realtime::player_id endpoint{ next_endpoint++ };
        guest->endpoint = endpoint;
        if( !authority.attach_guest( endpoint, *guest->player, r.heading, r.awaiting_respawn,
                                    { &guest->terrain.surveyed, &guest->terrain.memory_dirty, true }, &work ) ) {
            return "occupied";
        }
        // Loading and character selection do not vote on world time.
        authority.set_guest_active( endpoint, false );
        restored_cabin = nullptr; // detach_guest now owns cleanup.
        bool published = false;
        const on_out_of_scope rollback( [&] {
            if( !published ) {
                authority.detach_guest( endpoint );
                guests.erase( key );
            }
        } );
        // The normal realtime save stages both master and guest records.
        // Include this provisional guest in that save, but do not acknowledge
        // the admission until publication succeeds.
        auto &entry = guests.try_emplace( key ).first->second;
        entry = std::move( guest );
        guest_starting_mission_notices starting_mission_notices;
        if( creating ) {
            const string_id<scenario> start( entry->scenario );
            published = publish_guest_starting_missions( *entry->player, start.obj(), [&]( bool added ) {
                return added ? g->save() : save_guest( *entry );
            }, starting_mission_notices );
        } else if( departures.count( choice ) ) {
            // Do not write a newer inventory over the last committed world.
            published = ensure_item_index() && items->identify( *entry->player );
            if( published ) {
                departures.erase( choice );
            }
        } else {
            published = save_guest( *entry );
        }
        if( !published ) {
            return "save";
        }
        entry->inventory.join_survey( entry->terrain.surveyed );
        entry->inventory.restore_markers( *entry->player, entry->terrain.surveyed );
        if( starting_mission_notices.needs_world_start ) {
            realtime::queue_guest_notice( *entry->player, fp3d_ui::text(
                "Some starting missions require generating a new world and were not assigned when joining this room.",
                "部分开局任务需要生成新世界，加入此房间时未发放。" ), m_warning );
        }
        for( const std::string &name : starting_mission_notices.missing_sites ) {
            realtime::queue_guest_notice( *entry->player, fp3d_ui::text(
                "Starting mission not assigned (no matching site in the loaded area): ",
                "已加载范围无匹配地点，未分配开局任务：" ) + name, m_warning );
        }
    }
    const auto &r = guests.at( key )->record;
    std::ostringstream buffer;
    JsonOut out( buffer );
    out.start_object();
    out.member( "world", r.world );
    out.member( "id", r.id );
    out.member( "name", r.name );
    out.member( "x", r.x );
    out.member( "y", r.y );
    out.member( "z", r.z );
    out.end_object();
    return buffer.str();
}

void admission_server::publish_roster()
{
    const auto now = clock_type::now();
    if( now < next_roster ) {
        return;
    }
    next_roster = now + std::chrono::milliseconds( 200 );
    using chat::presence;
    const auto status = []( const avatar &body ) {
        return body.is_dead_state() ? presence::respawn :
               body.in_sleep_state() ? presence::asleep : presence::online;
    };
    chat::observe_life( host_identity().player_id, host_identity().name, get_avatar().is_dead_state() );
    std::vector<chat::player_row> rows{ { host_identity().name, true, true, status( get_avatar() ), 0 } };
    std::vector<const avatar *> bodies{ &get_avatar() };
    std::vector<std::string> owners{ host_identity().player_id };
    const auto &members = view().members;
    std::map<std::string, size_t> recipients;
    for( const auto &key : join_order ) {
        const auto member = std::find_if( members.begin(), members.end(), [&]( const auto &entry ) {
            return !entry.host && entry.connection_id == key;
        } );
        if( member == members.end() ) {
            continue;
        }
        auto current = presence::waiting;
        if( !transport_open( key ) ) {
            current = presence::reconnecting;
        } else if( const auto guest = guests.find( key ); guest != guests.end() ) {
            current = status( *guest->second->player );
            chat::observe_life( member->player_id, member->name, current == presence::respawn );
            recipients.emplace( key, rows.size() );
        } else if( const auto stage = preparing.find( key ); stage != preparing.end() ) {
            current = stage->second == "creating" ? presence::creating : presence::loading;
        } else if( chat::returning( member->player_id ) ) {
            current = presence::reconnecting;
        }
        rows.push_back( { member->name, false, false, current, latency_ms( key ) } );
        owners.push_back( member->player_id );
        bodies.push_back( recipients.count( key ) ? guests.at( key )->player.get() : nullptr );
    }
    // Use persistent identity, not a nickname or transport endpoint. An old
    // color may have been reused while a returning player was away.
    std::set<int> used;
    for( size_t i = 0; i < rows.size(); ++i ) {
        const int prior = marker_colors[owners[i]];
        if( prior && used.insert( prior ).second ) {
            rows[i].color = prior;
        }
    }
    chat::assign_colors( rows );
    for( size_t i = 0; i < rows.size(); ++i ) {
        marker_colors[owners[i]] = rows[i].color;
    }
    const auto relative_to = [&]( size_t viewer ) {
        const auto &eye = *bodies[viewer];
        const auto offset = eye.realtime_tile_position();
        for( size_t i = 0; i < rows.size(); ++i ) {
            auto &row = rows[i];
            row.self = i == viewer;
            row.entity = 0;
            if( row.self || !bodies[i] || bodies[i]->is_dead_state() || eye.is_dead_state() ) {
                continue;
            }
            const auto &other = *bodies[i];
            const auto delta = other.pos_abs() - eye.pos_abs();
            const auto pos = other.realtime_tile_position();
            row.entity = other.realtime_entity_id();
            row.east = delta.x() + pos[0] - offset[0];
            row.south = delta.y() + pos[1] - offset[1];
            row.floors = delta.z();
        }
    };
    // Waiting clients need phases, never map positions or character data.
    // Connection IDs are already shared by the lobby, even for duplicate names.
    std::ostringstream buffer;
    JsonOut lobby( buffer );
    lobby.start_array();
    for( const auto &member : members ) {
        const auto &key = member.connection_id;
        if( member.host || key.empty() ) {
            continue;
        }
        lobby.start_array();
        lobby.write( key );
        const auto stage = preparing.find( key );
        lobby.write( guests.count( key ) ? std::string( "playing" ) :
                     stage == preparing.end() ? std::string( "waiting" ) : stage->second );
        lobby.end_array();
    }
    lobby.end_array();
    const std::string phases = "lobby:" + buffer.str();
    for( const auto &key : join_order ) {
        if( !guests.count( key ) && lobby_sent[key] != phases &&
            send_message( key, kind::roster, phases ) ) {
            lobby_sent[key] = phases;
        }
    }
    relative_to( 0 );
    chat::publish_players( rows );
    for( const auto &[key, index] : recipients ) {
        relative_to( index );
        auto payload = chat::encode_players( rows );
        auto &sent = guests.at( key )->last_roster;
        if( sent != payload && send_message( key, kind::roster, payload ) ) {
            sent = std::move( payload );
        }
    }
}

// Match the solo camera, aim and movement priority. Stopping in overhead
// view keeps the last heading. Both input transports must do the same.
static void update_sight_heading( realtime::player_command &command, peer_sight sight )
{
    if( sight == peer_sight::all ) {
        return;
    }
    const auto &move = command.movement;
    if( sight == peer_sight::camera ) {
        command.view_heading_degrees = move.heading_degrees;
    } else if( command.combat.aim_point ) {
        command.view_heading_degrees = command.combat.heading_degrees;
    } else if( move.x || move.y ) {
        command.view_heading_degrees = move.heading_degrees +
                                       std::atan2( move.x, -move.y ) * 57.295779513;
    } else {
        command.view_heading_degrees.reset();
    }
}

void admission_server::submit_input( active_guest &guest, const std::string &payload )
{
    const auto now = clock_type::now();
    if( now < guest.next_command ) {
        return;
    }
    guest.next_command = now + std::chrono::milliseconds( 10 );
    try {
        const auto obj = json_loader::from_string( payload ).get_object();
        obj.allow_omitted_members();
        realtime::player_command command;
        command.sequence = obj.get_member( "sequence" ).get_uint64();
        command.observed_tick.value = obj.get_member( "tick" ).get_uint64();
        command.observed_version = obj.get_member( "version" ).get_uint64();
        command.movement.x = obj.get_int( "x" );
        command.movement.y = obj.get_int( "y" );
        command.movement.brake = obj.get_bool( "brake", false ) && guest.player->controlling_vehicle;
        const int stance = obj.get_int( "stance" );
        const auto heading = obj.get_float( "heading" );
        if( stance >= 0 && stance <= 3 && std::isfinite( heading ) &&
            command.movement.x >= -1 && command.movement.x <= 1 &&
            command.movement.y >= -1 && command.movement.y <= 1 ) {
            command.movement.stance = static_cast<realtime::movement_stance>( stance );
            command.view_heading_degrees = heading;
            const auto movement_heading = obj.get_float( "camera", 0.f );
            if( !std::isfinite( movement_heading ) || std::abs( movement_heading ) > 360.f ) {
                return;
            }
            command.movement.heading_degrees = movement_heading;
            if( obj.has_member( "primary" ) ) {
                const auto primary = obj.get_array( "primary" );
                if( primary.size() != 3 ) {
                    return;
                }
                const double bearing = primary.get_float( 0 );
                if( !std::isfinite( bearing ) || std::abs( bearing ) > 360.0 ) {
                    return;
                }
                command.combat.heading_degrees = bearing;
                command.combat.primary_pressed = primary[1].get_bool();
                command.combat.primary_held = primary[2].get_bool();
                command.view_heading_degrees = bearing;
            }
            if( obj.has_member( "melee_target" ) ) {
                const auto id = obj.get_member( "melee_target" ).get_uint64();
                if( obj.has_member( "aim" ) || ( !command.combat.primary_pressed &&
                    !command.combat.primary_held ) || !id ||
                    guest.sent_creatures.z != guest.player->posz() ||
                    !guest.sent_creatures.positions.count( id ) ) {
                    return;
                }
                command.combat.melee_target.value = id;
            }
            command.combat.cycle_fire_mode = obj.get_bool( "cycle_mode", false );
            command.combat.auto_melee = obj.get_bool( "auto_melee", false );
            if( obj.get_bool( "thrust", false ) ) {
                if( !obj.has_member( "primary" ) || obj.has_member( "aim" ) ||
                    command.combat.melee_target.value ||
                    !modern_reach::range( *guest.player, guest.player->get_wielded_item() ) ) {
                    return;
                }
                command.combat.aim_held = true;
                if( obj.has_member( "thrust_pitch" ) ) {
                    command.combat.aim_camera_pitch_degrees = obj.get_float( "thrust_pitch" );
                }
            } else if( obj.has_member( "aim" ) ) {
                const auto aim = obj.get_array( "aim" );
                if( ( aim.size() != 3 && aim.size() != 4 ) || !obj.has_member( "primary" ) ) {
                    return;
                }
                const auto origin = guest.player->pos_abs();
                const int x = aim.get_int( 0 );
                const int y = aim.get_int( 1 );
                const int z = aim.get_int( 2 );
                // Check absolute coordinates before any map conversion.
                if( std::abs( x - double( origin.x() ) ) > 65 ||
                    std::abs( y - double( origin.y() ) ) > 65 || z != origin.z() ) {
                    return;
                }
                if( aim.size() == 4 ) {
                    command.combat.aim_camera_pitch_degrees = aim.get_float( 3 );
                }
                command.combat.aim_held = true;
                command.combat.aim_point = realtime::world_position{ x + .5, y + .5, z };
            }
            if( obj.has_member( "ranged_mutation" ) ) {
                const std::string id = obj.get_string( "ranged_mutation" );
                if( id.empty() || id.size() > 128 || !command.combat.primary_pressed ||
                    command.combat.primary_held || !command.combat.aim_point ||
                    !fp3d_abilities::targeted_mutation( trait_id( id ) ) ) {
                    return;
                }
                command.combat.ranged_mutation = id;
            }
            const int mode = obj.get_int( "sight", static_cast<int>( guest.sight ) );
            if( mode < 0 || mode > static_cast<int>( peer_sight::camera ) ) {
                return;
            }
            const auto sight = static_cast<peer_sight>( mode );
            update_sight_heading( command, sight );
            if( session.submit( guest.endpoint, command ) ) {
                if( guest.sight != sight ) {
                    guest.terrain.next_storeys = {};
                }
                guest.sight = sight;
                authority.set_guest_active( guest.endpoint, true );
            }
        }
    } catch( const std::exception & ) {
        // Invalid input has no effects. Movement also expires without a fresh command.
    }
}

// Feed the next fixed step from either transport. Other reliable messages
// remain at the head of the queue for service() on the game thread.
void admission_server::collect_motion()
{
    const auto tick = authority.time().tick.value;
    for( const auto &[key, active] : guests ) {
        auto &guest = *active;
        if( guest.leaving || guest.player->is_dead_state() || !transport_open( key ) ) {
            continue;
        }
        if( clock_type::now() >= guest.next_command ) {
            if( const auto request = receive_message( key, true ) ) {
                if( request->payload.size() <= 512 ) {
                    submit_input( guest, request->payload );
                }
                continue;
            }
        }
        const auto packet = fp3d_multiplayer::receive_fast( key );
        if( !packet || packet->type != fp3d_net::fast_kind::input ||
            packet->tick > tick || tick - packet->tick > 16 ) {
            continue;
        }
        const auto held = fp3d_net::decode_input( packet->bytes );
        if( !held || held->version > authority.state_version() ) {
            continue;
        }
        realtime::player_command command;
        command.sequence = held->sequence;
        command.observed_tick.value = packet->tick;
        command.observed_version = held->version;
        command.movement.x = held->x;
        command.movement.y = held->y;
        command.movement.stance = static_cast<realtime::movement_stance>( held->stance );
        command.movement.brake = held->brake && guest.player->controlling_vehicle;
        command.movement.heading_degrees = held->camera;
        command.combat.auto_melee = held->auto_melee;
        command.view_heading_degrees = std::remainder(
            std::atan2( held->y, held->x ) * 57.295779513 + held->camera, 360. );
        update_sight_heading( command, guest.sight );
        if( session.submit( guest.endpoint, command ) ) {
            authority.set_guest_active( guest.endpoint, true );
        }
    }
}

void admission_server::service()
{
    if( !initialized() || !view().host || !world_generator->active_world ) {
        return;
    }
    const scoped_crash_stage crash( "host service (guests, peers, tick)",
                                    static_cast<int>( guests.size() ), static_cast<int>( peers.size() ),
                                    static_cast<int>( authority.time().tick.value ) );
    const auto now = clock_type::now();
    if( now >= next_item_refresh ) {
        const scoped_crash_stage refresh( "host item refresh (guests, prune, tick)",
                                          static_cast<int>( guests.size() ), now >= next_item_prune,
                                          static_cast<int>( authority.time().tick.value ) );
        next_item_refresh = now + std::chrono::seconds( 1 );
        if( ensure_item_index() ) {
            if( now >= next_item_prune ) {
                items->prune();
                next_item_prune = now + std::chrono::minutes( 1 );
            }
            items->identify( get_avatar() );
            for( auto &entry : guests ) {
                items->identify( *entry.second->player );
            }
        }
    }
    for( auto &[connection, guest] : guests ) {
        if( guest->terrain.held_spell_sequence ) {
            const swap_map context( authority.guest_map( guest->endpoint ) );
            guest->terrain.expire_spell( *guest->player, guest->leaving || !transport_open( connection ) );
        }
    }
    const auto &members = view().members;
    for( auto it = peers.begin(); it != peers.end(); ) {
        if( !transport_open( it->first ) ) {
            const auto found = guests.find( it->first );
            if( found != guests.end() ) {
                if( !found->second->leaving ) {
                    found->second->leaving = true;
                    authority.set_guest_active( found->second->endpoint, false );
                }
                ++it;
                continue;
            }
            join_order.erase( std::remove( join_order.begin(), join_order.end(), it->first ), join_order.end() );
            preparing.erase( it->first );
            lobby_sent.erase( it->first );
            it = peers.erase( it );
        } else {
            ++it;
        }
    }
    for( const auto &m : members ) {
        const auto &key = m.connection_id;
        if( m.host || key.empty() || m.player_id.empty() ) {
            continue;
        }
        if( !peers.count( key ) ) {
            if( !send_message( key, kind::ready, initial ) ) {
                continue;
            }
            peers.emplace( key, clock_type::time_point{} );
            join_order.push_back( key );
        }
        if( auto found = guests.find( key ); found != guests.end() ) {
            if( found->second->leaving ) {
                continue;
            }
            // The lobby nickname is independent of the saved character name.
            found->second->record.nickname = m.name;
            publish( *found->second, key );
        }
        // Drain bursts independently of display FPS, with a per-peer work limit.
        for( int count = 0; count < 16; ++count ) {
            // Leave the next edge in the queue until the input budget resets.
            // Consuming and dropping it here can lose a single click in a burst.
            const auto active = guests.find( key );
            if( active != guests.end() && clock_type::now() < active->second->next_command &&
                !active->second->player->is_dead_state() ) {
                break;
            }
            const auto request = receive_message( key );
            if( !request ) {
                break;
            }
            if( request->type == kind::roster && !guests.count( key ) ) {
                if( request->payload == "creating" || request->payload == "loading" ) {
                    preparing[key] = request->payload;
                } else if( request->payload == "waiting" ) {
                    preparing.erase( key );
                }
                continue;
            }
            if( request->type == kind::interact && guests.count( key ) &&
                request->payload.compare( 0, 8, "respawn:" ) == 0 ) {
                auto &guest = *guests.at( key );
                // Queue until the outer simulation save point. Only the owner
                // can act, and a packet for an earlier death cannot be reused.
                if( guest.death_tick && guest.player->is_dead_state() && !guest.respawn_near &&
                    request->payload.size() <= 128 && now >= guest.next_respawn ) {
                    try {
                        const auto obj = json_loader::from_string( request->payload.substr( 8 ) ).get_object();
                        obj.allow_omitted_members();
                        if( obj.get_member( "death" ).get_uint64() == guest.death_tick ) {
                            guest.respawn_near = obj.get_member( "near" ).get_uint64();
                            guest.next_respawn = now + std::chrono::milliseconds( 100 );
                        }
                    } catch( const std::exception & ) {
                        // Malformed requests have no effect.
                    }
                }
                continue;
            }
            if( guests.count( key ) && guests.at( key )->player->is_dead_state() &&
                ( request->type == kind::inventory || request->type == kind::interact ||
                  request->type == kind::command ) ) {
                continue;
            }
            if( request->type == kind::interact && guests.count( key ) &&
                request->payload.compare( 0, 6, "water:" ) == 0 ) {
                auto &guest = *guests.at( key );
                const auto serial = authority.guest_water_request( guest.endpoint );
                if( serial ) {
                    const auto prefix = "water:" + std::to_string( serial );
                    if( request->payload == prefix + ":yes" || request->payload == prefix + ":no" ) {
                        authority.answer_guest_water( guest.endpoint, serial, request->payload == prefix + ":yes" );
                        guest.next_poses = {};
                        guest.next_hud = {};
                    }
                }
                continue;
            }
            if( request->type == kind::inventory && guests.count( key ) ) {
                auto &guest = *guests.at( key );
                const realtime::scoped_player_messages personal( guest.player.get() );
                map &area = authority.guest_map( guest.endpoint );
                const swap_map context( area );
                const fp3d_inventory::scoped_hotbar use( guest.bar );
                if( request->payload.compare( 0, 8, "preview:" ) == 0 ) {
                    const auto reply = guest.terrain.spell_preview( *guest.player, request->payload );
                    if( !reply.empty() ) {
                        send_message( key, kind::inventory, reply );
                    }
                    continue;
                }
                if( request->payload.compare( 0, 5, "look:" ) == 0 ) {
                    const auto details = guest.terrain.look( *guest.player, area, request->payload );
                    if( !details.empty() ) {
                        send_message( key, kind::inventory, details );
                    }
                    continue;
                }
                const auto result = guest.inventory.handle( *guest.player, area, request->payload,
                                    guest.terrain.surveyed, authority.time().action_time );
                if( !result.empty() ) {
                    send_message( key, kind::inventory, result );
                    guest.next_hud = {};
                    guest.next_poses = {};
                }
                continue;
            }
            if( request && request->type == kind::interact && guests.count( key ) ) {
                auto &guest = *guests.at( key );
                const realtime::scoped_player_messages personal( guest.player.get() );
                int stairs = 0;
                std::optional<tripoint_abs_ms> walk;
                {
                    const swap_map context( authority.guest_map( guest.endpoint ) );
                    const fp3d_inventory::scoped_hotbar use( guest.bar );
                    const auto previous = guest.terrain.last_action;
                    if( !guest.terrain.interact( *guest.player, request->payload, &stairs, &walk, &authority ) ) {
                        // A rejected menu action needs feedback on the initiating client.
                        // Preserve a more specific refusal from the underlying game rule.
                        if( guest.terrain.last_action != previous && !realtime::guest_notice( *guest.player ) ) {
                            realtime::queue_guest_notice( *guest.player, fp3d_ui::text(
                                "Action unavailable. Check the target, distance and requirements.",
                                "当前无法操作，请检查目标、距离和所需条件。" ), m_warning );
                        }
                        continue;
                    }
                    guest.interaction_inventory_revision = guest.inventory.revision;
                }
                if( walk ) {
                    authority.guest_travel( guest.endpoint, *walk, false, stairs );
                } else if( !stairs || authority.guest_stairs( guest.endpoint, stairs ) ) {
                    guest.next_map = {};
                    guest.next_poses = {};
                    guest.next_hud = {};
                }
                continue;
            }
            if( request && request->type == kind::chat && guests.count( key ) ) {
                chat::accept( key, request->payload );
                continue;
            }
            if( request && request->type == kind::resync && guests.count( key ) ) {
                auto &guest = *guests.at( key );
                // The legacy client also sends the world id as its admission receipt.
                // The initial terrain/creatures follow create on the same ordered
                // bulk stream (and resume is a small control packet). Only the
                // separate control stream can overtake create and need replay.
                const bool receipt = guest.awaiting_receipt && request->payload == world_id();
                guest.awaiting_receipt = false;
                if( !receipt ) {
                    // Keep action revisions monotonic across a real repair.
                    guest.terrain.force_full = true;
                    guest.resend_creatures = true;
                    guest.next_map = {};
                }
                guest.last_roster.clear();
                guest.environment.reset();
                guest.outfits.clear();
                guest.next_hud = {};
                continue;
            }
            if( request && request->type == kind::command && request->payload.size() <= 512 &&
                guests.count( key ) ) {
                submit_input( *guests.at( key ), request->payload );
            } else if( request->type == kind::mod_request && !guests.count( key ) ) {
                const auto reply = shared_mods.reply( *world_generator->active_world, world_id(),
                                                      request->payload );
                if( !reply.empty() ) {
                    send_message( key, kind::mod_reply, reply );
                }
                break;
            } else if( request && request->type == kind::characters_request && !guests.count( key ) ) {
                const auto &world = *world_generator->active_world;
                const std::string prefix = "delete:" + world_id() + ":";
                if( request->payload.rfind( prefix, 0 ) == 0 ) {
                    const auto id = request->payload.substr( prefix.size() );
                    const bool active = std::any_of( guests.begin(), guests.end(),
                    [&]( const auto &entry ) { return entry.second->record.id == id; } );
                    const bool removed = !active && fp3d_identity::valid_uuid( id ) &&
                                         delete_guest_character( world.folder_path(), world_id(), m.player_id, id );
                    if( removed ) {
                        departures.erase( id );
                    }
                    send_message( key, kind::characters, removed ?
                                  character_list( world, m.player_id ) : "delete_failed" );
                } else if( request->payload == world_id() && clock_type::now() >= peers.at( key ) ) {
                    peers.at( key ) = clock_type::now() + std::chrono::milliseconds( 250 );
                    send_message( key, kind::characters, character_list( world, m.player_id ) );
                }
            } else if( request && ( request->type == kind::create || request->type == kind::resume ) ) {
                std::string result = "busy";
                if( clock_type::now() >= peers.at( key ) ) {
                    peers.at( key ) = clock_type::now() + std::chrono::milliseconds( 500 );
                    try {
                        const realtime::scoped_player_messages personal( nullptr );
                        result = admit( key, m.player_id, m.name, request->type == kind::create,
                                        request->payload );
                    } catch( const std::exception & ) {
                        result = "invalid";
                    }
                }
                if( send_message( key, request->type, result ) && guests.count( key ) &&
                    !guests.at( key )->announced ) {
                    guests.at( key )->announced = true;
                    chat::add( key, guests.at( key )->player->realtime_entity_id() );
                    chat::joined( m.player_id, guests.at( key )->record.id, m.name );
                }
            }
        }
    }
    publish_roster();
}

const char *admission_client::lobby_status( const fp3d_eos::member &member ) const
{
    using fp3d_ui::text;
    const auto entry = lobby_states.find( member.connection_id );
    const std::string_view stage = entry == lobby_states.end() ? "" : std::string_view( entry->second );
    if( stage == "creating" ) {
        return text( "Creating character", "创建角色中" );
    }
    if( stage == "loading" || ( member.self && entering && waiting ) ) {
        return text( "Loading game", "载入游戏中" );
    }
    if( stage == "playing" || ( member.host && ready() ) || ( member.self && !admitted.id.empty() ) ) {
        return text( "In game", "游戏中" );
    }
    return text( "In room", "房间中" );
}

void admission_client::report_preparation( const std::string &status ) const
{
    if( !connection.empty() && admitted.id.empty() ) {
        send_message( connection, kind::roster, status );
    }
}

bool admission_client::play_program()
{
    auto &screen = world_view;
    if( !screen.requested_program || screen.death_tick || screen.inventory || screen.menu ||
        chat::typing() ||
        screen.requested_program != screen.program || !screen.game_job || admitted.id.empty() ) {
        return false;
    }
    const int choice = std::exchange( screen.requested_program, 0 );
    const auto job = screen.game_job;
    const auto peer = connection;
    const auto *name = portable_program( choice );
    if( !name ) {
        return false;
    }
    // This is called outside the outer ImGui frame. Keep receiving world
    // updates from the normal input pump while the native game owns the keys.
    const auto current = [&] {
        return connection == peer && !admitted.id.empty() && !screen.death_tick &&
               screen.game_job == job && screen.program == choice;
    };
    realtime::modal_input_state modal;
    modal.idle = [&] {
        fp3d_multiplayer::tick();
        service();
        return current();
    };
    auto previous = realtime::exchange_modal_input( std::move( modal ) );
    running_program = true;
    const on_out_of_scope restore( [&] {
        running_program = false;
        realtime::exchange_modal_input( std::move( previous ) );
    } );
    // Only the activity handler on the host grants morale for paid minutes.
    // Local minigame scores are never accepted as character state.
    std::map<std::string, std::string> result;
    int score = 0;
    // The guest still runs inside the lobby. Keep its menu and Enter shortcut
    // out of the native game, including nested prompts such as difficulty.
    const auto backdrop = std::make_shared<background_pane>();
    chat::block_input_while_open( backdrop );
    play_videogame( name, result, score );
    if( current() ) {
        cancel_work();
    }
    return true;
}

bool rejoin_target::matches( method selected, const lobby_view &lobby ) const
{
    return selected == provider && !lobby.host && !session.empty() && session == lobby.session_id &&
           !code.empty() && code == lobby.code && !lobby.members.empty() && lobby.members.front().host &&
           !host.empty() && host == lobby.members.front().player_id && !owner.empty() &&
           std::any_of( lobby.members.begin(), lobby.members.end(), [&]( const auto &member ) {
        return member.self && !member.host && member.player_id == owner;
    } );
}

bool rejoin_target::offered( const std::string &id, const std::vector<character_record> &list,
                             const std::vector<mod_id> &order ) const
{
    return !mods.empty() && mods == order && world == id && !world.empty() && !character.empty() &&
           std::count_if( list.begin(), list.end(), [&]( const auto &row ) {
        return row.id == character;
    } ) == 1;
}

void admission_client::remember_room()
{
    const auto &room = view();
    const auto self = std::find_if( room.members.begin(), room.members.end(),
    []( const auto &member ) { return member.self; } );
    if( self != room.members.end() && !self->name.empty() && !accepted_rules.empty() ) {
        resume = rejoin_target{ selected_method(), room.code, room.session_id, room.members.front().player_id,
                                self->player_id, self->name, admitted.world, admitted.id, accepted_rules,
                                world_view.room_mods };
    }
}

void admission_client::cancel_reconnect()
{
    if( rejoining ) {
        leave();
        chat::clear();
        *this = {};
    }
}

void admission_client::lost_transport()
{
    fp3d_abilities::aimed_mutation.reset();
    fp3d_spell_mode::selected.reset();
    fp3d_spell_mode::shortcuts = {};
    fp3d_spell_mode::buttons = {};
    fp3d_spell_mode::overlay.reset();
    const auto &room = view();
    const bool transient = room.error == issue::room_timeout ||
                           ( selected_method() == method::eos && room.error == issue::service &&
                             room.status == fp3d_eos::connection::unavailable ) ||
                           ( !room.host && !room.code.empty() && room.error != issue::closed &&
                             room.error != issue::kicked );
    auto target = std::move( resume );
    const auto until = rejoining ? retry_until : clock_type::now() + std::chrono::seconds( 30 );
    // Only completed lines survive an automatic reconnect. Keep them off the
    // lobby HUD until the original room, rules and character are verified.
    auto history = rejoining ? std::move( resume_chat ) : chat::take_history();
    *this = {};
    if( transient && target && target->provider == selected_method() ) {
        if( !room.code.empty() ) {
            leave();
        }
        rejoining = true;
        resume_chat = std::move( history );
        resume = std::move( target );
        retry_at = clock_type::now() + std::chrono::seconds( 1 );
        retry_until = until;
    }
}

bool admission_client::retry_transport()
{
    const auto now = clock_type::now();
    const auto &room = view();
    if( room.error == issue::closed || room.error == issue::kicked ) {
        // Keep the provider's closure message visible in the lobby.
        *this = {};
        return false;
    }
    if( !resume || now >= retry_until || selected_method() != resume->provider || failed ||
        ( !error.empty() && error != "busy" && error != "occupied" ) ) {
        cancel_reconnect();
        recovery_failed = true;
        return false;
    }
    if( room.pending ) {
        return false;
    }
    if( room.code.empty() ) {
        if( !connection.empty() ) {
            lost_transport();
        } else if( now >= retry_at ) {
            retry_at = now + std::chrono::seconds( 3 );
            if( resume->provider == method::eos && room.status == fp3d_eos::connection::unavailable ) {
                // The platform can lose its login independently of the P2P
                // channel. Joining is only possible after Connect succeeds.
                fp3d_eos::start();
            } else {
                join( resume->code, resume->nickname );
            }
        }
        return false;
    }
    if( room.members.empty() ) {
        return false;
    }
    if( !resume->matches( selected_method(), room ) || ( ready() && world_id != resume->world ) ) {
        cancel_reconnect();
        recovery_failed = true;
        return false;
    }
    if( ready() && !waiting && now >= retry_at ) {
        retry_at = now + std::chrono::seconds( 1 );
        if( !choosing ) {
            request();
        } else if( resume->offered( world_id, characters, world_view.room_mods ) && accepted_rules == resume->rules ) {
            enter( resume->character );
        } else {
            cancel_reconnect();
            recovery_failed = true;
            return false;
        }
    }
    return true;
}

void admission_client::service()
{
    if( rejoining && !retry_transport() ) {
        return;
    }
    const auto &room = view();
    if( room.host || room.code.empty() || room.members.empty() ||
        !transport_open( room.members.front().connection_id ) ) {
        if( !connection.empty() ) {
            lost_transport();
        }
        return;
    }
    const auto &host = room.members.front();
    if( !connection.empty() && connection != host.connection_id ) {
        lost_transport();
        return;
    }
    if( connection.empty() ) {
        chat::clear();
        recovery_failed = false;
        lobby_states.clear();
        connection = host.connection_id;
    }
    if( waiting && clock_type::now() > deadline ) {
        waiting = false;
        failed = true;
    }
    if( !running_program ) {
        world_view.service_menu( connection );
    }
    if( choosing && !rejoining && !waiting && admitted.id.empty() ) {
        mod_download.tick( connection, world_id );
    }
    if( world_view.return_to_lobby ) {
        leave();
        chat::clear();
        *this = {};
        return;
    }
    // Several deltas can fail together behind one lost baseline. Request
    // one replacement, not a full map per rejected row. Retry after pressure.
    if( resync_needed && !admitted.id.empty() && clock_type::now() >= next_resync &&
        send_message( connection, kind::resync, "repair:" + world_id ) ) {
        resync_needed = false;
        next_resync = clock_type::now() + std::chrono::seconds( 2 );
    }
    const auto receive_motion = [&]() {
        const double jitter = fp3d_multiplayer::traffic_stats( connection ).jitter;
        while( const auto packet = fp3d_multiplayer::receive_fast( connection ) ) {
            world_view.apply_fast( *packet, jitter );
        }
    };
    if( !admitted.id.empty() && fp3d_multiplayer::hybrid( connection ) ) {
        receive_motion();
        // Pump a recent held sample at network cadence, even between draw calls.
        world_view.flush_motion( connection );
    }
    // Drain bursts independently of display FPS, with a per-peer work limit.
    for( int count = 0; count < 16; ++count ) {
        auto msg = receive_message( connection );
        if( !msg ) {
            return;
        }
        try {
            if( msg->type == kind::mod_reply ) {
                if( choosing && !rejoining && !waiting && admitted.id.empty() ) {
                    mod_download.receive( msg->payload );
                }
            } else if( msg->type == kind::save_preview ) {
                if( admitted.id.empty() ) {
                    save_preview = msg->payload == "-" ? nullptr :
                                   std::make_shared<const std::string>( std::move( msg->payload ) );
                }
            } else if( admitted.id.empty() && msg->type == kind::roster ) {
                if( msg->payload == "loading" || msg->payload == "waiting" ) {
                    lobby_states.clear();
                    lobby_states[connection] = msg->payload;
                } else if( msg->payload.compare( 0, 6, "lobby:" ) == 0 ) {
                    std::map<std::string, std::string> next;
                    const auto list = json_loader::from_string( msg->payload.substr( 6 ) ).get_array();
                    for( const JsonArray row : list ) {
                        if( row.size() == 2 && next.size() < fp3d_net::max_members ) {
                            next.emplace( row.get_string( 0 ), row.get_string( 1 ) );
                        }
                    }
                    lobby_states = std::move( next );
                }
            } else if( !admitted.id.empty() && msg->type == kind::chat ) {
                chat::accept( connection, msg->payload );
            } else if( !admitted.id.empty() && msg->type == kind::roster ) {
                chat::receive_players( msg->payload );
            } else if( !admitted.id.empty() && msg->type == kind::inventory ) {
                world_view.receive_inventory( msg->payload );
            } else if( !admitted.id.empty() && msg->type == kind::creatures ) {
                if( !world_view.apply_creatures( msg->payload ) ) {
                    resync_needed = true;
                }
            } else if( !admitted.id.empty() && msg->type == kind::poses ) {
                if( !world_view.apply_poses( msg->payload ) ) {
                    resync_needed = true;
                }
            } else if( !admitted.id.empty() && ( msg->type == kind::snapshot || msg->type == kind::delta ) ) {
                if( !world_view.apply_terrain( msg->payload, msg->type == kind::snapshot ) ) {
                    resync_needed = true;
                } else {
                    if( world_view.inventory ) {
                        world_view.inventory->sightings = world_view.terrain.sightings;
                    }
                    // A reliable map can take most of a frame to decode. Apply
                    // any newer motion that arrived during that work before
                    // drawing, through the same tick and identity checks.
                    if( fp3d_multiplayer::hybrid( connection ) ) {
                        receive_motion();
                    }
                }
            } else if( msg->type == kind::ready ) {
                const JsonObject obj = json_loader::from_string( msg->payload ).get_object();
                obj.allow_omitted_members();
                const auto id = obj.get_string( "world" );
                if( fp3d_identity::valid_uuid( id ) && obj.get_member( "tick" ).get_uint64() &&
                    obj.get_member( "host" ).get_uint64() && std::isfinite( obj.get_float( "x" ) ) &&
                    std::isfinite( obj.get_float( "y" ) ) ) {
                    const auto save = fp3d_net::room_save_label( obj.get_string( "save", "" ) );
                    if( !world_id.empty() && world_id != id ) {
                        mod_download = {};
                        choosing = false;
                        settings.clear();
                        accepted_rules.clear();
                    }
                    world_id = id;
                    confirmed_save = save;
                    lobby_states.erase( connection );
                }
            } else if( waiting && entering && ( msg->type == kind::create || msg->type == kind::resume ) ) {
                waiting = false;
                if( msg->payload.empty() || msg->payload.front() != '{' ) {
                    error = msg->payload.empty() ? "invalid" : msg->payload;
                    return;
                }
                const auto obj = json_loader::from_string( msg->payload ).get_object();
                character_record r;
                r.world = obj.get_string( "world" );
                r.id = obj.get_string( "id" );
                r.name = obj.get_string( "name" );
                r.x = obj.get_float( "x" );
                r.y = obj.get_float( "y" );
                r.z = obj.get_int( "z" );
                if( world_id != r.world || !fp3d_identity::valid_uuid( r.id ) || r.name.size() > 256 ||
                    !std::isfinite( r.x ) || !std::isfinite( r.y ) ) {
                    failed = true;
                    return;
                }
                if( rejoining && ( msg->type != kind::resume || !resume ||
                                   r.world != resume->world || r.id != resume->character ) ) {
                    failed = true;
                    return;
                }
                admitted = std::move( r );
                fp3d_spell_mode::load_shortcuts( "guest/" + admitted.world + "/" + admitted.id );
                chat::begin( connection, rejoining ? std::move( resume_chat ) : std::deque<std::string>{} );
                rejoining = false;
                remember_room();
                // Acknowledge admission. A repair request is distinct even if
                // queue pressure prevents this acknowledgement from being sent.
                resync_needed = !send_message( connection, kind::resync, world_id );
                draft.clear();
            } else if( waiting && !entering && msg->type == kind::characters ) {
                if( msg->payload == "delete_failed" ) {
                    error = msg->payload;
                    waiting = false;
                    continue;
                }
                const JsonObject obj = json_loader::from_string( msg->payload ).get_object();
                obj.allow_omitted_members();
                if( obj.get_string( "world" ) != world_id ) {
                    return;
                }
                std::vector<character_record> rows;
                for( const JsonObject row : obj.get_array( "characters" ) ) {
                    row.allow_omitted_members();
                    character_record r;
                    r.id = row.get_string( "id" );
                    r.name = row.get_string( "name" );
                    r.profession = row.get_string( "profession" );
                    r.x = row.get_float( "x" );
                    r.y = row.get_float( "y" );
                    r.z = row.get_int( "z" );
                    r.last_played = row.get_member( "last" ).get_int64();
                    r.awaiting_respawn = row.get_bool( "dead" );
                    if( !fp3d_identity::valid_uuid( r.id ) || !std::isfinite( r.x ) || !std::isfinite( r.y ) ||
                        r.name.size() > 512 || r.profession.size() > 512 ) {
                        return;
                    }
                    rows.push_back( std::move( r ) );
                }
                accepted_rules.clear();
                if( rejoining ) {
                    if( !resume || !matching_rules( obj, resume->rules ) ||
                        !obj.read( "mods", world_view.room_mods ) || world_view.room_mods != resume->mods ) {
                        failed = true;
                        return;
                    }
                    accepted_rules = resume->rules;
                } else if( obj.get_int( "protocol", -1 ) == room_protocol &&
                           obj.get_int( "save_version", -1 ) == savegame_version ) {
                    mod_download.inspect( obj );
                }
                settings = msg->payload;
                characters = std::move( rows );
                waiting = false;
                choosing = true;
            }
        } catch( const std::exception & ) {
            waiting = false;
            failed = true;
        }
    }
}

bool admission_client::enter( const std::string &choice )
{
    if( waiting || !choosing || !ready() || accepted_rules.empty() || !admitted.id.empty() ) {
        return false;
    }
    std::ostringstream buffer;
    JsonOut out( buffer );
    out.start_object();
    out.member( "world", world_id );
    write_rules( out, accepted_rules );
    out.member( "choice", choice );
    if( !draft.empty() ) {
        out.member( "draft", draft );
    }
    out.end_object();
    entering = true;
    error.clear();
    waiting = send_message( connection, draft.empty() ? kind::resume : kind::create, buffer.str() );
    failed = !waiting;
    deadline = clock_type::now() + std::chrono::seconds( 30 );
    return waiting;
}

bool admission_client::delete_character( const std::string &id )
{
    if( waiting || !choosing || !ready() || rejoining || !admitted.id.empty() ||
        !draft.empty() || !fp3d_identity::valid_uuid( id ) ||
        std::none_of( characters.begin(), characters.end(), [&]( const auto &r ) { return r.id == id; } ) ) {
        return false;
    }
    entering = false;
    error.clear();
    waiting = send_message( connection, kind::characters_request, "delete:" + world_id + ":" + id );
    failed = !waiting;
    deadline = clock_type::now() + std::chrono::seconds( 15 );
    return waiting;
}

bool admission_client::request()
{
    if( waiting || !ready() ) {
        return false;
    }
    entering = false;
    mod_download = {};
    error.clear();
    waiting = send_message( connection, kind::characters_request, world_id );
    failed = !waiting;
    deadline = clock_type::now() + std::chrono::seconds( 15 );
    return waiting;
}

join_check accept_room_rules( const JsonObject &offer, const std::string &local,
                              const std::function<bool()> &confirm, std::string &accepted )
{
    accepted.clear();
    if( offer.get_int( "protocol", -1 ) != room_protocol ) {
        return join_check::protocol;
    }
    if( offer.get_int( "save_version", -1 ) != savegame_version ) {
        return join_check::save_format;
    }
    const auto host = offer.get_string( "rules", "" );
    if( local.empty() || host.empty() ) {
        return join_check::data;
    }
    if( local != host && ( !confirm || !confirm() ) ) {
        return join_check::declined;
    }
    // Acknowledge only this offer. The host still checks its current rules
    // and character choices, and a changed offer cannot auto-reconnect.
    accepted = host;
    return join_check::ready;
}

join_check admission_client::configure( WORLD &world, const std::function<bool()> &confirm,
                                        std::string &missing )
{
    accepted_rules.clear();
    world_view.room_mods.clear();
    fp3d_abilities::aimed_mutation.reset();
    fp3d_spell_mode::selected.reset();
    fp3d_spell_mode::shortcuts = {};
    fp3d_spell_mode::buttons = {};
    fp3d_spell_mode::overlay.reset();
    if( !choosing || settings.empty() ) {
        return join_check::invalid;
    }
    try {
        const JsonObject obj = json_loader::from_string( settings ).get_object();
        obj.allow_omitted_members();
        std::vector<mod_id> mods;
        for( const std::string id : obj.get_array( "mods" ) ) {
            const mod_id mod( id );
            if( !mod.is_valid() ) {
                missing = id;
                return join_check::missing_mod;
            }
            if( std::find( mods.begin(), mods.end(), mod ) != mods.end() ) {
                return join_check::invalid;
            }
            mods.push_back( mod );
        }
        if( mods.empty() ) {
            return join_check::invalid;
        }
        world.active_mod_order = std::move( mods );
        world.load_options( obj.get_array( "options" ) );
        const auto result = accept_room_rules( obj, room_rules( world ), confirm, accepted_rules );
        if( result != join_check::ready ) {
            return result;
        }
        world_view.room_mods = world.active_mod_order;
        return join_check::ready;
    } catch( const std::exception & ) {
        return join_check::invalid;
    }
}
}
