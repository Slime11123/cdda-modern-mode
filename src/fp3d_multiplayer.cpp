#include "fp3d_multiplayer.h"
#include "fp3d_identity.h"

#include <set>

namespace fp3d_multiplayer
{
namespace
{
method selected = method::eos;
phase current_phase = phase::lobby;
std::string active_world_id;
fp3d_eos::member active_host;
std::set<std::string> notified_loading;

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
}

void create( const std::string &name, std::uint16_t port )
{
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

void choose_save( const std::string &label )
{
    if( is_direct() ) {
        fp3d_lan::choose_save( label );
    } else {
        fp3d_eos::choose_save( label );
    }
}

void leave()
{
    if( is_direct() ) {
        fp3d_lan::reset();
    } else {
        fp3d_eos::leave();
    }
}
}
