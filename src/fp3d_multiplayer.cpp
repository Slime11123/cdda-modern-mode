#include "fp3d_multiplayer.h"
#include "fp3d_identity.h"
#include "fp3d_eos_rooms.h"

#include <chrono>
#include <set>
#include <utility>

namespace fp3d_multiplayer
{
namespace
{
method selected = method::eos;
phase current_phase = phase::lobby;
std::string active_world_id;
fp3d_eos::member active_host;
std::set<std::string> notified_loading;
std::string selected_preview;
std::set<std::string> preview_sent;
std::chrono::steady_clock::time_point next_preview_check;

void clear_preview()
{
    selected_preview.clear();
    preview_sent.clear();
}

void publish_preview()
{
    if( selected_preview.empty() ) {
        return;
    }
    const auto &room = view();
    if( !room.host || room.code.empty() ) {
        clear_preview();
        return;
    }
    // The room pump runs even between render frames. Avoid polling each connection
    // on every tick while playing, but publish a new choice immediately.
    const auto now = std::chrono::steady_clock::now();
    if( now < next_preview_check ) {
        return;
    }
    next_preview_check = now + std::chrono::milliseconds( 150 );
    // Send once per connection, including late joiners after the host has loaded.
    // Failed enqueues stay pending until the reliable queue has space.
    for( auto it = preview_sent.begin(); it != preview_sent.end(); ) {
        if( !transport_open( *it ) ) {
            it = preview_sent.erase( it );
        } else {
            ++it;
        }
    }
    for( const auto &member : room.members ) {
        const auto &key = member.connection_id;
        if( !member.host && !key.empty() && !preview_sent.count( key ) &&
            transport_open( key ) && send_message( key, fp3d_net::kind::save_preview, selected_preview ) ) {
            preview_sent.insert( key );
        }
    }
}

void notify_loading()
{
    for( const auto &member : view().members ) {
        const auto &key = member.connection_id;
        if( !member.host && !key.empty() && !notified_loading.count( key ) &&
            transport_open( key ) && send_message( key, fp3d_net::kind::roster, "loading" ) ) {
            notified_loading.insert( key );
        }
    }
}
}

bool has_saved_name( const std::string &saved, const std::string &draft )
{
    return !saved.empty() && saved == normalize_name( draft );
}

bool is_direct()
{
    return selected != method::eos;
}

method selected_method()
{
    return selected;
}

void select_method( method value )
{
    if( selected == value || !view().code.empty() || view().pending ) {
        return;
    }
    fp3d_lan::reset();
    fp3d_lan::configure( {} );
    selected = value;
}

const lobby_view &eos_view()
{
    return fp3d_eos::view();
}

const lobby_view &view()
{
    return is_direct() ? fp3d_lan::view() : eos_view();
}

bool send_message( const std::string &key, fp3d_net::kind type, const std::string &data )
{
    return is_direct() ? fp3d_lan::send_message( key, type, data ) :
           fp3d_eos::send_message( key, type, data );
}

std::optional<fp3d_net::message> receive_message( const std::string &key, bool command_only )
{
    return is_direct() ? fp3d_lan::receive_message( key, command_only ) : fp3d_eos::receive_message( key, command_only );
}

fp3d_net::traffic traffic_stats( const std::string &key )
{
    return is_direct() ? fp3d_lan::traffic_stats( key ) : fp3d_eos::traffic_stats( key );
}

int latency_ms( const std::string &key )
{
    return is_direct() ? fp3d_lan::latency_ms( key ) : fp3d_eos::latency_ms( key );
}

bool kick( const std::string &key )
{
    return is_direct() ? fp3d_lan::kick( key ) : fp3d_eos::kick( key );
}

bool hybrid( const std::string &key )
{
    return is_direct() ? fp3d_lan::hybrid( key ) : fp3d_eos::hybrid( key );
}

bool send_fast( const std::string &key, fp3d_net::fast_kind type, std::uint64_t tick,
                const std::string &data )
{
    return is_direct() ? fp3d_lan::send_fast( key, type, tick, data ) :
           fp3d_eos::send_fast( key, type, tick, data );
}

std::optional<fp3d_net::fast_message> receive_fast( const std::string &key )
{
    return is_direct() ? fp3d_lan::receive_fast( key ) : fp3d_eos::receive_fast( key );
}

bool transport_open( const std::string &key )
{
    if( !is_direct() ) {
        return fp3d_eos::transport_open( key );
    }
    for( const auto &m : view().members ) {
        if( !m.self && ( view().host || m.host ) && !key.empty() && m.connection_id == key ) {
            return true;
        }
    }
    return false;
}

void start()
{
    if( is_direct() ) {
        fp3d_lan::reset();
    } else {
        fp3d_eos::start();
    }
}

phase session_phase()
{
    return current_phase;
}

const fp3d_eos::member &host_identity()
{
    return active_host;
}

const std::string &world_id()
{
    return active_world_id;
}

bool begin_loading( const std::filesystem::path &world )
{
    const auto &room = view();
    if( current_phase != phase::lobby || !room.host || room.pending || room.code.empty() ) {
        return false;
    }
    if( room.members.empty() || !room.members.front().self || !room.members.front().host ||
        room.members.front().player_id.empty() ) {
        return false;
    }
    active_world_id = fp3d_identity::world_uuid( world );
    if( active_world_id.empty() ) {
        return false;
    }
    active_host = room.members.front();
    current_phase = phase::loading;
    notified_loading.clear();
    notify_loading();
    return true;
}

void guest_creation( bool active )
{
    if( active && current_phase == phase::lobby && !view().host && !view().code.empty() ) {
        current_phase = phase::creating_guest;
    } else if( !active && current_phase == phase::creating_guest ) {
        current_phase = phase::lobby;
    }
}

void finish_loading( bool success )
{
    if( current_phase == phase::loading ) {
        if( !success ) {
            for( const auto &key : notified_loading ) {
                send_message( key, fp3d_net::kind::roster, "waiting" );
            }
            active_host = {};
            active_world_id.clear();
        }
        current_phase = success ? phase::hosting : phase::lobby;
    }
}

void stop()
{
    clear_preview();
    active_host = {};
    active_world_id.clear();
    current_phase = phase::lobby;
    fp3d_lan::reset();
    fp3d_eos::stop();
    selected = method::eos;
}

bool guest_update_ready()
{
    const auto &room = view();
    if( room.host || room.pending || room.members.empty() || !room.members.front().host ) {
        return false;
    }
    const auto &key = room.members.front().connection_id;
    return is_direct() ? fp3d_lan::update_ready( key ) : fp3d_eos::update_ready( key );
}

void tick()
{
    fp3d_eos::tick();
    if( is_direct() ) {
        fp3d_lan::tick();
    }
    if( current_phase == phase::loading ) {
        notify_loading();
    }
    publish_preview();
}

void host_eos( const std::string &nickname, const std::string &title, bool locked,
               const std::string &password )
{
    clear_preview();
    fp3d_eos::host_room( nickname, title, locked, password );
}

void enter_eos( const std::string &code, const std::string &nickname, const std::string &password )
{
    clear_preview();
    fp3d_eos::enter_room( code, nickname, password );
}

void create( const std::string &name, std::uint16_t port )
{
    clear_preview();
    if( is_direct() ) {
        fp3d_lan::create( name, port, selected == method::lan );
    } else {
        fp3d_eos::create( name );
    }
}

void join( const std::string &code, const std::string &name )
{
    if( is_direct() ) {
        fp3d_lan::join( code, name );
    } else {
        fp3d_eos::join( code, name );
    }
}

void choose_save( const std::string &label, std::string preview )
{
    if( !view().host ) {
        return;
    }
    if( preview.empty() && !selected_preview.empty() ) {
        preview = "-"; // Explicitly clear the previous image on already connected clients.
    }
    if( selected_preview != preview ) {
        next_preview_check = {};
        selected_preview = std::move( preview );
        preview_sent.clear();
    }
    if( is_direct() ) {
        fp3d_lan::choose_save( label );
    } else {
        fp3d_eos::choose_save( label );
    }
    publish_preview();
}

void leave()
{
    clear_preview();
    if( is_direct() ) {
        fp3d_lan::reset();
    } else {
        fp3d_eos::leave();
    }
}
}
