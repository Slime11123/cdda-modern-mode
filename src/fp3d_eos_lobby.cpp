#include "fp3d_eos_lobby.h"
#include "fp3d_eos_directory.h"
#include "fp3d_eos_rooms.h"

#include <algorithm>
#include <cctype>
#include <iterator>

namespace fp3d_eos
{
namespace
{
lobby_view current;
directory_view roster;
std::string directory_name;
activity playing = activity::online;
constexpr char alphabet[] = "23456789ABCDEFGHJKLMNPQRSTUVWXYZ";
}

std::string encode_status( const std::string &name, activity mode )
{
    const auto clean = normalize_name( name );
    if( clean.empty() || mode == activity::syncing ) {
        return {};
    }
    return ( mode == activity::solo ? "S:" : mode == activity::multiplayer ? "M:" : "O:" ) + clean;
}

std::optional<player_status> decode_status( const std::string &value, bool self )
{
    if( value.size() < 3 || value.size() > 98 || value[1] != ':' ||
        ( value[0] != 'O' && value[0] != 'S' && value[0] != 'M' ) ) {
        return std::nullopt;
    }
    const auto name = normalize_name( value.substr( 2 ) );
    if( name.empty() ) {
        return std::nullopt;
    }
    return player_status{ name, value[0] == 'S' ? activity::solo :
                          value[0] == 'M' ? activity::multiplayer : activity::online, self };
}

const directory_view &directory()
{
    return roster;
}

bool directory_requested()
{
    return !directory_name.empty();
}

void set_directory_name( const std::string &name )
{
    directory_name = normalize_name( name );
}

void set_activity( activity mode )
{
    playing = mode;
}

const lobby_view &view()
{
    return current;
}

std::string normalize_name( const std::string &name )
{
    const size_t first = name.find_first_not_of( " \t\r\n" );
    if( first == std::string::npos ) {
        return {};
    }
    const std::string trimmed = name.substr( first, name.find_last_not_of( " \t\r\n" ) - first + 1 );
    if( trimmed.size() > 96 || std::any_of( trimmed.begin(), trimmed.end(), []( unsigned char ch ) {
        return ch < 32 || ch == 127;
    } ) ) {
        return {};
    }
    return trimmed;
}

std::string normalize_code( const std::string &code )
{
    std::string result;
    for( unsigned char ch : code ) {
        if( ch == ' ' || ch == '-' ) {
            continue;
        }
        const char upper = static_cast<char>( std::toupper( ch ) );
        if( std::find( std::begin( alphabet ), std::end( alphabet ) - 1, upper ) ==
            std::end( alphabet ) - 1 || result.size() == 10 ) {
            return {};
        }
        result.push_back( upper );
    }
    return result.size() == 10 ? result : std::string();
}
}

#if !defined(FP3D_EOS_SDK)
namespace fp3d_eos
{
bool send_message( const std::string &, fp3d_net::kind, const std::string & ) { return false; }
bool hybrid( const std::string & ) { return false; }
bool send_fast( const std::string &, fp3d_net::fast_kind, std::uint64_t, const std::string & ) { return false; }
std::optional<fp3d_net::fast_message> receive_fast( const std::string & ) { return {}; }
bool update_ready( const std::string & ) { return false; }
std::optional<fp3d_net::message> receive_message( const std::string &, bool ) { return std::nullopt; }
int latency_ms( const std::string & ) { return -1; }
fp3d_net::traffic traffic_stats( const std::string & ) { return {}; }
bool transport_open( const std::string & ) { return false; }
void open_directory( const std::string & ) {}
void start() { current.error = issue::setup; }
void tick() {}
void stop() {}
void close_directory() {}
const room_browser &browse_rooms( bool ) { static const room_browser empty; return empty; }
const std::string &room_title() { static const std::string empty; return empty; }
bool room_locked() { return false; }
bool checking_password() { return false; }
access_error room_error() { return access_error::none; }
void forget_password() {}
void host_room( const std::string &, const std::string &, bool, const std::string & ) {}
void enter_room( const std::string &, const std::string &, const std::string & ) {}
void create( const std::string & ) {}
void join( const std::string &, const std::string & ) {}
void choose_save( const std::string & ) {}
bool kick( const std::string & ) { return false; }
void leave() {}
}
#endif

// Only compile this implementation against Epic's official SDK headers.
#if defined(FP3D_EOS_SDK)
#include "fp3d_eos_windows.h"
#include "fp3d_eos_roster.h"
#include "fp3d_eos_password.h"
#include <SDL3/SDL.h>
#include "fp3d_identity.h"
#include "fp3d_room_link.h"
#include "fp3d_room_chat.h"
#include "fp3d_ui_language.h"
#include <eos_sdk.h>
#include <eos_lobby.h>
#include <eos_p2p.h>
#include <array>
#include <map>
#include <cstring>
#if defined(FP3D_EOS_BUNDLED_SETTINGS)
#include "fp3d_eos_settings.h"
#endif

#include <chrono>
#include <cstdlib>
#if defined(FP3D_EOS_TRACE_RESULTS)
#include <cstdio>
#include <cstring>
#include <regex>
#include <eos_logging.h>
#endif
#include <iterator>
#include <random>
#include <utility>

namespace fp3d_eos
{
namespace
{
#define EOS_APIS(X) \
    X(EOS_Initialize) X(EOS_Shutdown) X(EOS_Platform_Create) X(EOS_Platform_Release) \
    X(EOS_Platform_Tick) X(EOS_Platform_GetConnectInterface) X(EOS_Platform_GetLobbyInterface) \
    X(EOS_Connect_CreateDeviceId) X(EOS_Connect_Login) X(EOS_Connect_CreateUser) \
    X(EOS_ProductUserId_ToString) X(EOS_Connect_GetLoginStatus) X(EOS_Lobby_CreateLobby) X(EOS_Lobby_DestroyLobby) \
    X(EOS_Lobby_JoinLobbyById) \
    X(EOS_Lobby_AddNotifyLobbyMemberUpdateReceived) X(EOS_Lobby_RemoveNotifyLobbyMemberUpdateReceived) \
    X(EOS_Lobby_AddNotifyLobbyMemberStatusReceived) X(EOS_Lobby_RemoveNotifyLobbyMemberStatusReceived) \
    X(EOS_P2P_AddNotifyPeerConnectionRequest) X(EOS_P2P_RemoveNotifyPeerConnectionRequest) \
    X(EOS_Lobby_KickMember) X(EOS_Lobby_LeaveLobby) X(EOS_Lobby_CreateLobbySearch) X(EOS_LobbySearch_SetParameter) \
    X(EOS_LobbySearch_SetLobbyId) X(EOS_LobbySearch_Find) X(EOS_LobbySearch_GetSearchResultCount) \
    X(EOS_LobbySearch_CopySearchResultByIndex) X(EOS_LobbySearch_Release) X(EOS_Lobby_JoinLobby) \
    X(EOS_Lobby_CopyLobbyDetailsHandle) X(EOS_LobbyDetails_Release) \
    X(EOS_LobbyDetails_CopyInfo) X(EOS_LobbyDetails_Info_Release) \
    X(EOS_LobbyDetails_GetLobbyOwner) X(EOS_LobbyDetails_GetMemberCount) \
    X(EOS_LobbyDetails_GetMemberByIndex) X(EOS_LobbyDetails_CopyMemberAttributeByKey) \
    X(EOS_LobbyDetails_CopyAttributeByKey) X(EOS_Lobby_Attribute_Release) \
    X(EOS_Lobby_UpdateLobbyModification) X(EOS_LobbyModification_AddAttribute) \
    X(EOS_LobbyModification_AddMemberAttribute) X(EOS_Lobby_UpdateLobby) \
    X(EOS_Platform_GetP2PInterface) X(EOS_P2P_SendPacket) X(EOS_P2P_ReceivePacket) \
    X(EOS_P2P_AcceptConnection) X(EOS_P2P_CloseConnection) X(EOS_LobbyModification_Release)

struct sdk_api {
#define DECLARE(fn) decltype( &::fn ) fn = nullptr;
    EOS_APIS(DECLARE)
    DECLARE( EOS_P2P_AddNotifyPeerConnectionEstablished )
    DECLARE( EOS_P2P_RemoveNotifyPeerConnectionEstablished )
#undef DECLARE
    bool load( SDL_SharedObject *module ) {
#define LOAD(fn) fn = reinterpret_cast<decltype( fn )>( SDL_LoadFunction( module, #fn ) ); if( !fn ) { return false; }
        EOS_APIS(LOAD)
#undef LOAD
        // Connection diagnostics are optional. Older runtimes can still play.
        EOS_P2P_AddNotifyPeerConnectionEstablished =
            reinterpret_cast<decltype( EOS_P2P_AddNotifyPeerConnectionEstablished )>(
                SDL_LoadFunction( module, "EOS_P2P_AddNotifyPeerConnectionEstablished" ) );
        EOS_P2P_RemoveNotifyPeerConnectionEstablished =
            reinterpret_cast<decltype( EOS_P2P_RemoveNotifyPeerConnectionEstablished )>(
                SDL_LoadFunction( module, "EOS_P2P_RemoveNotifyPeerConnectionEstablished" ) );
        return true;
    }
};
#undef EOS_APIS

using clock_type = std::chrono::steady_clock;
using namespace std::chrono_literals;
constexpr const char *game_bucket = "cdda-modern-lobby-v1";
constexpr const char *title_key = "cdda_title_v1";
constexpr const char *access_key = "cdda_access_v1";
constexpr const char *code_key = "cdda_room_code";
// A stable lookup key survives both an SDK reconnect and a client restart.
// Keep the public code attribute for older clients and verify it on lookup.
std::string game_lobby_id( const std::string &code )
{
    return "cddamodernroomv1" + code;
}

constexpr std::string_view save_prefix = "eos-save:";
namespace motion = fp3d_net::motion_link;
constexpr uint8_t motion_channel = 49;
// Each join creates fresh UUIDs. Bind the SDK-authenticated sender to both
// nonces in direction order, leaving space for the largest motion batch.
constexpr size_t nonce_pair = 2 * 36;
static_assert( nonce_pair + motion::header_bytes + fp3d_net::fast_limit <= EOS_P2P_MAX_PACKET_SIZE );
constexpr const char *name_key = "cdda_player_name";
constexpr const char *connection_key = "cdda_connection_v3";

constexpr uint8_t game_channel = 47;
constexpr uint8_t probe_channel = 48;
const EOS_P2P_SocketId game_socket{ EOS_P2P_SOCKETID_API_LATEST, "CDDAModernMP4" };

struct game_peer {
    std::string key;
    std::string self_key;
    bool authorized = false;
    bool rejected = false;
    clock_type::time_point next_proof{};
    std::string outgoing;
    std::string incoming;
    fp3d_net::channel channel;
    std::string pending_packet;
    std::string sent_save;
    motion::link fast;
    std::optional<bool> relayed;
    std::chrono::steady_clock::time_point next_probe{};
    std::uint32_t sent_probes = 0;
    bool failed = false;
};

struct environment {
    struct {
        std::string target;
        std::string id;
        std::string sending;
        std::string sent;
        directory_pages::cache pages;
        directory_pages::snapshot sending_page;
        directory_pages::snapshot sent_page;
        bool owner = false;
        clock_type::time_point publish_after{};
        clock_type::time_point scan_after{};
        int page = 1;
        bool busy = false;
        int misses = 0;
        clock_type::time_point next{};
    } hall;
    EOS_HLobbySearch directory_scan = nullptr;
    std::string scanning_from;
    sdk_api api;
    SDL_SharedObject *module = nullptr;
    bool initialized = false;
    EOS_HPlatform platform = nullptr;
    EOS_HConnect connect = nullptr;
    EOS_HLobby lobby = nullptr;
    EOS_HP2P p2p = nullptr;
    EOS_NotificationId requests = EOS_INVALID_NOTIFICATIONID;
    EOS_NotificationId established = EOS_INVALID_NOTIFICATIONID;
    EOS_NotificationId updates = EOS_INVALID_NOTIFICATIONID;
    EOS_NotificationId changes = EOS_INVALID_NOTIFICATIONID;

    void unsubscribe() {
        if( established != EOS_INVALID_NOTIFICATIONID ) {
            api.EOS_P2P_RemoveNotifyPeerConnectionEstablished( p2p, established );
            established = EOS_INVALID_NOTIFICATIONID;
        }
        if( requests != EOS_INVALID_NOTIFICATIONID ) {
            api.EOS_P2P_RemoveNotifyPeerConnectionRequest( p2p, requests );
            requests = EOS_INVALID_NOTIFICATIONID;
        }
        if( updates != EOS_INVALID_NOTIFICATIONID ) {
            api.EOS_Lobby_RemoveNotifyLobbyMemberUpdateReceived( lobby, updates );
            updates = EOS_INVALID_NOTIFICATIONID;
        }
        if( changes != EOS_INVALID_NOTIFICATIONID ) {
            api.EOS_Lobby_RemoveNotifyLobbyMemberStatusReceived( lobby, changes );
            changes = EOS_INVALID_NOTIFICATIONID;
        }
    }
    std::map<EOS_ProductUserId, game_peer> peers;

    void disconnect( EOS_ProductUserId remote ) {
        EOS_P2P_CloseConnectionOptions options{};
        options.ApiVersion = EOS_P2P_CLOSECONNECTION_API_LATEST;
        options.LocalUserId = local;
        options.RemoteUserId = remote;
        options.SocketId = &game_socket;
        api.EOS_P2P_CloseConnection( p2p, &options );
    }
    void clear_peers() {
        for( const auto &entry : peers ) {
            disconnect( entry.first );
        }
        peers.clear();
    }
    EOS_ProductUserId local = nullptr;
    EOS_ProductUserId owner = nullptr;
    EOS_HLobbySearch scan = nullptr;
    room_browser list;
    clock_type::time_point next_scan{};
    std::string title;
    room_key key;
    bool locked = false;
    bool checking = false;
    bool publish_failed = false;
    std::map<EOS_ProductUserId, clock_type::time_point> access_deadlines;
    access_error access_issue = access_error::none;
    EOS_HLobbySearch search = nullptr;
    std::string id;
    std::string requested_code;
    std::string requested_id;
    std::string last_guest_code;
    std::string last_guest_id;
    bool searching_by_id = false;
    std::string name;
    std::vector<EOS_ProductUserId> order;
    clock_type::time_point next_refresh{};
    clock_type::time_point connect_until{};
    clock_type::time_point operation_until{};
    bool close_requested = false;
    int misses = 0;

    void clear_search() {
        if( search ) {
            api.EOS_LobbySearch_Release( std::exchange( search, nullptr ) );
        }
    }
    void clear_room() {
        clear_peers();
        if( current.host || checking || publish_failed ) {
            key.clear();
        }
        current.pending = false;
        publish_failed = false;
        access_deadlines.clear();
        checking = false;
        locked = false;
        title.clear();
        next_scan = {};
        list.rooms.clear();
        list.scanned = false;
        id.clear();
        order.clear();
        owner = nullptr;
        current.code.clear();
        current.session_id.clear();
        current.save_label.clear();
        current.members.clear();
        current.host = false;
        close_requested = false;
        misses = 0;
    }
    void reset_platform() {
        unsubscribe();
        clear_peers();
        p2p = nullptr;
        clear_search();
        if( scan ) {
            api.EOS_LobbySearch_Release( std::exchange( scan, nullptr ) );
        }
        if( directory_scan ) {
            api.EOS_LobbySearch_Release( std::exchange( directory_scan, nullptr ) );
        }
        scanning_from.clear();
        list = {};
        if( platform ) {
            api.EOS_Platform_Release( std::exchange( platform, nullptr ) );
        }
        hall = {};
        roster = {};
        connect = nullptr;
        lobby = nullptr;
        local = nullptr;
        clear_room();
        current.pending = false;
    }
    void release() {
        reset_platform();
        // EOS_Shutdown is terminal for the process. A lost login or timed
        // out room request only needs a new platform, not a new SDK.
        if( initialized ) {
            api.EOS_Shutdown();
            initialized = false;
        }
        if( module ) {
            SDL_UnloadObject( std::exchange( module, nullptr ) );
        }
    }
    ~environment() {
        release();
    }
} state;

void report( EOS_EResult result )
{
#if defined(FP3D_EOS_TRACE_RESULTS)
    std::printf( "Lobby operation result=%d\n", static_cast<int>( result ) );
#endif
    current.pending = false;
    if( result != EOS_EResult::EOS_Success && state.id.empty() ) {
        state.close_requested = false;
    }
    current.error = result == EOS_EResult::EOS_Success ? issue::none :
                    result == EOS_EResult::EOS_NotFound ? issue::not_found :
                    result == EOS_EResult::EOS_Lobby_TooManyPlayers ? issue::full : issue::service;
}
#if defined(FP3D_EOS_TRACE_RESULTS)
void EOS_CALL trace_eos( const EOS_LogMessage *message )
{
    if( !message || !message->Message || !message->Category ) {
        return;
    }
    if( std::strcmp( message->Category, "LogEOSMessaging" ) == 0 &&
        static_cast<int>( message->Level ) <= 300 ) {
        std::string safe = std::regex_replace( message->Message,
                           std::regex( "(https?|wss)://([^/ ?]+)[^ ,]*" ), "$1://$2" );
        safe = std::regex_replace( safe, std::regex( "[A-Za-z0-9_+=/-]{16,}" ), "[redacted]" );
        std::fprintf( stderr, "EOS messaging: %s\n", safe.c_str() );
    }
    const char *keys[] = { "WebSocket", "websocket", "not permitted", "AccessDenied",
                           "Timeout", "timed out", "libcurl", "connect", "Forbidden",
                           "lobby", "Lobby", "HTTP", "heartbeat", "retry" };
    for( const char *token : keys ) {
        if( std::strstr( message->Message, token ) ) {
            std::fprintf( stderr, "EOS diagnostic: category=%s kind=%s level=%d\n",
                          message->Category, token, static_cast<int>( message->Level ) );
            return;
        }
    }
}
#endif

void begin_operation()
{
    current.pending = true;
    current.error = issue::none;
    state.operation_until = clock_type::now() + 15s;
}
void EOS_CALL probed( const EOS_LobbySearch_FindCallbackInfo *data )
{
    state.clear_search();
    const bool available = data->ResultCode == EOS_EResult::EOS_Success || data->ResultCode == EOS_EResult::EOS_NotFound;
    current.status = available ? connection::authenticated : connection::unavailable;
    current.error = available ? issue::none : issue::service;
}

bool accept_peer( EOS_ProductUserId id )
{
    EOS_P2P_AcceptConnectionOptions options{};
    options.ApiVersion = EOS_P2P_ACCEPTCONNECTION_API_LATEST;
    options.LocalUserId = state.local;
    options.RemoteUserId = id;
    options.SocketId = &game_socket;
    return state.api.EOS_P2P_AcceptConnection( state.p2p, &options ) == EOS_EResult::EOS_Success;
}

void EOS_CALL incoming_peer( const EOS_P2P_OnIncomingConnectionRequestInfo *request )
{
    if( state.id.empty() || request->LocalUserId != state.local || !request->SocketId ||
        std::strncmp( request->SocketId->SocketName, game_socket.SocketName,
                      sizeof( game_socket.SocketName ) ) != 0 ) {
        return;
    }
    // Requests may arrive before the membership event. Only reconcile_peers
    // may authorize a new sender, never a request from the public directory.
    state.next_refresh = {};
    const auto it = state.peers.find( request->RemoteUserId );
    if( it != state.peers.end() && !it->second.failed ) {
        accept_peer( it->first );
    }
}

void EOS_CALL connection_established( const EOS_P2P_OnPeerConnectionEstablishedInfo *info )
{
    if( state.id.empty() || info->LocalUserId != state.local || !info->SocketId ||
        std::strncmp( info->SocketId->SocketName, game_socket.SocketName,
                      sizeof( game_socket.SocketName ) ) != 0 ) {
        return;
    }
    const auto it = state.peers.find( info->RemoteUserId );
    if( it == state.peers.end() || it->second.failed ) {
        return;
    }
    using network = EOS_ENetworkConnectionType;
    if( info->NetworkType == network::EOS_NCT_DirectConnection ||
        info->NetworkType == network::EOS_NCT_RelayedConnection ) {
        it->second.relayed = info->NetworkType == network::EOS_NCT_RelayedConnection;
    } else {
        it->second.relayed.reset();
    }
}

void refresh_membership( EOS_LobbyId id )
{
    if( id && state.id == id ) {
        state.next_refresh = {};
    } else if( id && state.hall.id == id ) {
        state.hall.next = {};
    }
}

void EOS_CALL member_updated( const EOS_Lobby_LobbyMemberUpdateReceivedCallbackInfo *data )
{
    refresh_membership( data->LobbyId );
}

void EOS_CALL member_changed( const EOS_Lobby_LobbyMemberStatusReceivedCallbackInfo *data )
{
    using status = EOS_ELobbyMemberStatus;
    refresh_membership( data->LobbyId );
    if( !data->LobbyId || data->TargetUserId != state.local ||
        data->CurrentStatus == status::EOS_LMS_JOINED || data->CurrentStatus == status::EOS_LMS_PROMOTED ||
        data->CurrentStatus == status::EOS_LMS_LEFT ) {
        return;
    }
    // The notification can precede removal from the SDK's cached member list.
    if( state.id == data->LobbyId ) {
        state.clear_room();
        current.pending = false;
        current.error = data->CurrentStatus == status::EOS_LMS_KICKED ? issue::kicked :
                        data->CurrentStatus == status::EOS_LMS_DISCONNECTED ? issue::room_timeout : issue::closed;
    } else if( state.hall.id == data->LobbyId ) {
        state.hall = {};
        roster = {};
        roster.retrying = true;
    }
}

bool subscribe()
{
    state.unsubscribe();
    if( state.api.EOS_P2P_AddNotifyPeerConnectionEstablished &&
        state.api.EOS_P2P_RemoveNotifyPeerConnectionEstablished ) {
        EOS_P2P_AddNotifyPeerConnectionEstablishedOptions route{};
        route.ApiVersion = EOS_P2P_ADDNOTIFYPEERCONNECTIONESTABLISHED_API_LATEST;
        route.LocalUserId = state.local;
        route.SocketId = &game_socket;
        state.established = state.api.EOS_P2P_AddNotifyPeerConnectionEstablished(
                                state.p2p, &route, nullptr, connection_established );
    }
    EOS_P2P_AddNotifyPeerConnectionRequestOptions request{};
    request.ApiVersion = EOS_P2P_ADDNOTIFYPEERCONNECTIONREQUEST_API_LATEST;
    request.LocalUserId = state.local;
    request.SocketId = &game_socket;
    state.requests = state.api.EOS_P2P_AddNotifyPeerConnectionRequest( state.p2p, &request, nullptr,
                     incoming_peer );
    EOS_Lobby_AddNotifyLobbyMemberUpdateReceivedOptions update{};
    update.ApiVersion = EOS_LOBBY_ADDNOTIFYLOBBYMEMBERUPDATERECEIVED_API_LATEST;
    state.updates = state.api.EOS_Lobby_AddNotifyLobbyMemberUpdateReceived( state.lobby, &update,
                    nullptr, member_updated );
    EOS_Lobby_AddNotifyLobbyMemberStatusReceivedOptions change{};
    change.ApiVersion = EOS_LOBBY_ADDNOTIFYLOBBYMEMBERSTATUSRECEIVED_API_LATEST;
    state.changes = state.api.EOS_Lobby_AddNotifyLobbyMemberStatusReceived( state.lobby, &change,
                    nullptr, member_changed );
    return state.requests != EOS_INVALID_NOTIFICATIONID && state.updates != EOS_INVALID_NOTIFICATIONID &&
           state.changes != EOS_INVALID_NOTIFICATIONID;
}

void connected( EOS_EResult result, EOS_ProductUserId local )
{
    state.local = result == EOS_EResult::EOS_Success ? local : nullptr;
    if( !state.local || !subscribe() ) {
        current.status = connection::unavailable;
        current.error = issue::service;
        return;
    }
    EOS_Lobby_CreateLobbySearchOptions create{};
    create.ApiVersion = EOS_LOBBY_CREATELOBBYSEARCH_API_LATEST;
    create.MaxResults = 1;
    auto search_result = state.api.EOS_Lobby_CreateLobbySearch( state.lobby, &create, &state.search );
    if( search_result == EOS_EResult::EOS_Success ) {
        EOS_Lobby_AttributeData probe{};
        probe.ApiVersion = EOS_LOBBY_ATTRIBUTEDATA_API_LATEST;
        probe.Key = code_key;
        probe.ValueType = EOS_EAttributeType::EOS_AT_STRING;
        probe.Value.AsUtf8 = "EOS-SERVICE-PROBE";
        EOS_LobbySearch_SetParameterOptions filter{};
        filter.ApiVersion = EOS_LOBBYSEARCH_SETPARAMETER_API_LATEST;
        filter.Parameter = &probe;
        filter.ComparisonOp = EOS_EComparisonOp::EOS_CO_EQUAL;
        search_result = state.api.EOS_LobbySearch_SetParameter( state.search, &filter );
    }
    if( search_result != EOS_EResult::EOS_Success ) {
        state.clear_search();
        current.status = connection::unavailable;
        current.error = issue::service;
        return;
    }
    EOS_LobbySearch_FindOptions find{};
    find.ApiVersion = EOS_LOBBYSEARCH_FIND_API_LATEST;
    find.LocalUserId = state.local;
    state.api.EOS_LobbySearch_Find( state.search, &find, nullptr, probed );
}

void EOS_CALL user_created( const EOS_Connect_CreateUserCallbackInfo *data )
{
    connected( data->ResultCode, data->LocalUserId );
}
void EOS_CALL signed_in( const EOS_Connect_LoginCallbackInfo *data )
{
    if( data->ResultCode != EOS_EResult::EOS_InvalidUser ) {
        connected( data->ResultCode, data->LocalUserId );
        return;
    }
    EOS_Connect_CreateUserOptions options{};
    options.ApiVersion = EOS_CONNECT_CREATEUSER_API_LATEST;
    options.ContinuanceToken = data->ContinuanceToken;
    state.api.EOS_Connect_CreateUser( state.connect, &options, nullptr, user_created );
}
void login()
{
    EOS_Connect_Credentials credentials{};
    credentials.ApiVersion = EOS_CONNECT_CREDENTIALS_API_LATEST;
    credentials.Type = EOS_EExternalCredentialType::EOS_ECT_DEVICEID_ACCESS_TOKEN;
    EOS_Connect_UserLoginInfo info{};
    info.ApiVersion = EOS_CONNECT_USERLOGININFO_API_LATEST;
    info.DisplayName = "CDDA Guest";
    EOS_Connect_LoginOptions options{};
    options.ApiVersion = EOS_CONNECT_LOGIN_API_LATEST;
    options.Credentials = &credentials;
    options.UserLoginInfo = &info;
    state.api.EOS_Connect_Login( state.connect, &options, nullptr, signed_in );
}
void EOS_CALL device_ready( const EOS_Connect_CreateDeviceIdCallbackInfo *data )
{
    if( data->ResultCode == EOS_EResult::EOS_Success || data->ResultCode == EOS_EResult::EOS_DuplicateNotAllowed ) {
        login();
    } else {
        connected( data->ResultCode, nullptr );
    }
}

std::string attribute( EOS_HLobbyDetails details, const char *key, EOS_ProductUserId member )
{
    EOS_Lobby_Attribute *value = nullptr;
    EOS_EResult result;
    if( member ) {
        EOS_LobbyDetails_CopyMemberAttributeByKeyOptions options{};
        options.ApiVersion = EOS_LOBBYDETAILS_COPYMEMBERATTRIBUTEBYKEY_API_LATEST;
        options.TargetUserId = member;
        options.AttrKey = key;
        result = state.api.EOS_LobbyDetails_CopyMemberAttributeByKey( details, &options, &value );
    } else {
        EOS_LobbyDetails_CopyAttributeByKeyOptions options{};
        options.ApiVersion = EOS_LOBBYDETAILS_COPYATTRIBUTEBYKEY_API_LATEST;
        options.AttrKey = key;
        result = state.api.EOS_LobbyDetails_CopyAttributeByKey( details, &options, &value );
    }
    std::string text;
    if( result == EOS_EResult::EOS_Success && value ) {
        // A private local echo would falsely report a successful publication.
        if( value->Visibility == EOS_ELobbyAttributeVisibility::EOS_LAT_PUBLIC && value->Data &&
            value->Data->ValueType == EOS_EAttributeType::EOS_AT_STRING && value->Data->Value.AsUtf8 ) {
            text = value->Data->Value.AsUtf8;
        }
        state.api.EOS_Lobby_Attribute_Release( value );
    }
    return text;
}

#include "fp3d_eos_rooms.inc"
#include "fp3d_eos_directory.inc"

member read_member( EOS_HLobbyDetails details, EOS_ProductUserId user )
{
    member result{ normalize_name( attribute( details, name_key, user ) ), user == state.owner,
                   user == state.local };
    // Only the SDK membership record identifies the player. Member attributes are self-reported.
    char buffer[EOS_PRODUCTUSERID_MAX_LENGTH + 1] = {};
    int32_t length = sizeof( buffer );
    if( state.api.EOS_ProductUserId_ToString( user, buffer, &length ) == EOS_EResult::EOS_Success ) {
        result.player_id = std::string( "eos:" ) + buffer;
        const auto nonce = attribute( details, connection_key, user );
        if( fp3d_identity::valid_uuid( nonce ) ) {
            result.connection_id = result.player_id + "/" + nonce;
        }
    }
    return result;
}

// Bind both lobby connection nonces to the SDK-authenticated sender. Only the
// owner and the joining player communicate, never two non-owner members.
void reconcile_peers()
{
    const auto self = std::find_if( current.members.begin(), current.members.end(),
    []( const member &m ) { return m.self; } );
    if( self == current.members.end() || self->connection_id.empty() ) {
        state.clear_peers();
        return;
    }
    std::map<EOS_ProductUserId, std::string> wanted;
    for( size_t i = 0; i < current.members.size(); ++i ) {
        const auto &m = current.members[i];
        if( !m.self && ( current.host || m.host ) && !m.connection_id.empty() ) {
            wanted.emplace( i ? state.order[i - 1] : state.owner, m.connection_id );
        }
    }
    const auto prefix = [&]( const std::string &sender, const std::string &receiver ) {
        return state.id + "\n" + sender.substr( sender.size() - 36 ) + receiver.substr( receiver.size() - 36 );
    };
    for( auto it = state.peers.begin(); it != state.peers.end(); ) {
        auto remote = wanted.find( it->first );
        if( remote == wanted.end() || remote->second != it->second.key ||
            it->second.outgoing != prefix( self->connection_id, remote->second ) ) {
            state.disconnect( it->first );
            it = state.peers.erase( it );
        } else {
            ++it;
        }
    }
    for( const auto &[id, key] : wanted ) {
        if( state.peers.count( id ) ) {
            continue;
        }
        const auto outgoing = prefix( self->connection_id, key );
        if( outgoing.size() + 20 + fp3d_net::channel::fragment_bytes > EOS_P2P_MAX_PACKET_SIZE ) {
            continue;
        }
        if( accept_peer( id ) ) {
            auto &peer = state.peers[id];
            peer.key = key;
            peer.self_key = self->connection_id;
            peer.authorized = !state.locked;
            peer.outgoing = outgoing;
            peer.incoming = prefix( key, self->connection_id );
        }
    }
}

game_peer *lookup_peer( const std::string &key, EOS_ProductUserId *remote = nullptr )
{
    for( auto &entry : state.peers ) {
        if( entry.second.key == key && entry.second.authorized && !entry.second.failed ) {
            if( remote ) {
                *remote = entry.first;
            }
            return &entry.second;
        }
    }
    return nullptr;
}

EOS_P2P_SendPacketOptions send_reliable( EOS_ProductUserId id, game_peer &peer, int budget )
{
    EOS_P2P_SendPacketOptions tx{};
    tx.ApiVersion = EOS_P2P_SENDPACKET_API_LATEST;
    tx.LocalUserId = state.local;
    tx.RemoteUserId = id;
    tx.SocketId = &game_socket;
    tx.Channel = game_channel;
    tx.bAllowDelayedDelivery = EOS_TRUE;
    tx.bDisableAutoAcceptConnection = EOS_TRUE;
    tx.Reliability = EOS_EPacketReliability::EOS_PR_ReliableOrdered;
    for( int i = 0; i < budget; ++i ) {
        if( peer.pending_packet.empty() ) {
            const auto packet = peer.channel.next_packet();
            if( packet.empty() ) {
                break;
            }
            peer.pending_packet = peer.outgoing + packet;
        }
        tx.Data = peer.pending_packet.data();
        tx.DataLengthBytes = static_cast<uint32_t>( peer.pending_packet.size() );
        if( state.api.EOS_P2P_SendPacket( state.p2p, &tx ) != EOS_EResult::EOS_Success ) {
            break;
        }
        peer.fast.reliable_up += peer.pending_packet.size();
        peer.pending_packet.clear();
    }
    tx.Data = nullptr;
    tx.DataLengthBytes = 0;
    return tx;
}

bool transmit_motion( EOS_ProductUserId id, game_peer &peer, fp3d_net::fast_kind type,
                      std::uint64_t tick, const std::string &data )
{
    const auto now = clock_type::now();
    auto wire = peer.outgoing.substr( peer.outgoing.size() - nonce_pair );
    motion::append( wire, peer.fast, type, tick, data, now );
    EOS_P2P_SendPacketOptions tx{};
    tx.ApiVersion = EOS_P2P_SENDPACKET_API_LATEST;
    tx.LocalUserId = state.local;
    tx.RemoteUserId = id;
    tx.SocketId = &game_socket;
    tx.Channel = motion_channel;
    tx.bAllowDelayedDelivery = EOS_FALSE;
    tx.bDisableAutoAcceptConnection = EOS_TRUE;
    tx.Reliability = EOS_EPacketReliability::EOS_PR_UnreliableUnordered;
    tx.Data = wire.data();
    tx.DataLengthBytes = static_cast<uint32_t>( wire.size() );
    if( state.api.EOS_P2P_SendPacket( state.p2p, &tx ) != EOS_EResult::EOS_Success ) {
        return false;
    }
    motion::sent( peer.fast, type, wire.size(), now );
    return true;
}

void pump_peers()
{
    if( state.peers.empty() ) {
        return;
    }
    EOS_P2P_ReceivePacketOptions rx{};
    rx.ApiVersion = EOS_P2P_RECEIVEPACKET_API_LATEST;
    rx.LocalUserId = state.local;
    rx.MaxDataSizeBytes = EOS_P2P_MAX_PACKET_SIZE;
    std::array<char, EOS_P2P_MAX_PACKET_SIZE> data;
    for( const uint8_t requested : { game_channel, probe_channel, motion_channel } ) {
        rx.RequestedChannel = &requested;
        const int limit = requested == probe_channel ? 16 : 64;
        for( int i = 0; i < limit; ++i ) {
            EOS_ProductUserId sender = nullptr;
            EOS_P2P_SocketId socket{};
            uint8_t channel = 0;
            uint32_t n = 0;
            if( state.api.EOS_P2P_ReceivePacket( state.p2p, &rx, &sender, &socket, &channel, data.data(),
                                               &n ) != EOS_EResult::EOS_Success ) {
                break;
            }
            const auto found = state.peers.find( sender );
            if( found == state.peers.end() || found->second.failed || channel != requested ||
                n > data.size() || std::strncmp( socket.SocketName, game_socket.SocketName,
                                                 sizeof( socket.SocketName ) ) != 0 ) {
                continue;
            }
            auto &peer = found->second;
            const std::string_view bytes( data.data(), n );
            if( !peer.authorized ) {
                if( requested == game_channel && bytes.substr( 0, peer.incoming.size() ) == peer.incoming ) {
                    check_access( sender, peer, bytes.substr( peer.incoming.size() ) );
                }
                continue;
            }
            if( requested == motion_channel ) {
                const std::string_view expected( peer.incoming );
                if( bytes.substr( 0, nonce_pair ) == expected.substr( expected.size() - nonce_pair ) &&
                    motion::valid( peer.fast, current.host, bytes.substr( nonce_pair ) ) ) {
                    motion::accept( peer.fast, bytes.substr( nonce_pair ), n, clock_type::now() );
                }
                continue;
            }
            if( bytes.substr( 0, peer.incoming.size() ) != peer.incoming ) {
                continue;
            }
            peer.fast.reliable_down += n;
            const auto payload = bytes.substr( peer.incoming.size() );
            if( requested == probe_channel ) {
                peer.channel.record_probe( payload );
            } else if( !peer.channel.accept( payload ) ) {
                peer.failed = true;
                state.disconnect( sender );
            }
        }
    }
    for( auto &[id, peer] : state.peers ) {
        if( peer.failed ) {
            continue;
        }
        if( !peer.authorized ) {
            const auto now = clock_type::now();
            if( state.checking && !current.host && now >= peer.next_proof ) {
                const auto proof = state.key.proof( state.id, peer.key, peer.self_key );
                if( !proof.empty() && access_packet( id, peer, "PWD1" + proof ) ) {
                    peer.next_proof = clock_type::time_point::max();
                } else {
                    peer.next_proof = now + 500ms;
                }
            }
            continue;
        }
        if( !peer.channel.heartbeat() ) {
            peer.failed = true;
            state.disconnect( id );
            continue;
        }
        // Save names are not searchable lobby metadata. Sync each admitted
        // room peer separately, including late arrivals and cleared selections.
        if( current.host && peer.sent_save != current.save_label &&
            peer.channel.enqueue( fp3d_net::kind::roster, std::string( save_prefix ) + current.save_label ) ) {
            peer.sent_save = current.save_label;
        }
        auto tx = send_reliable( id, peer, 8 );
        const auto now = std::chrono::steady_clock::now();
        auto &fast = peer.fast;
        motion::sample_rates( fast, now );
        fast.update_route( peer.channel.latency_ms(), peer.channel.last_pong(),
                           peer.channel.queued_bytes() + peer.pending_packet.size() );
        if( !fast.active() ) {
            fast.inbox.clear();
        }
        if( now >= fast.next ) {
            fast.next = now + 220ms;
            transmit_motion( id, peer, fp3d_net::fast_kind::pulse, 0, {} );
        }
        if( now < peer.next_probe || !peer.pending_packet.empty() ) {
            continue;
        }
        peer.next_probe = now + std::chrono::milliseconds( 250 );
        tx.Channel = probe_channel;
        tx.bAllowDelayedDelivery = EOS_FALSE;
        const auto send_probe = [&]( std::uint32_t sequence, bool report ) {
            const auto bytes = peer.outgoing + fp3d_net::channel::probe( sequence, report );
            tx.Reliability = report ? EOS_EPacketReliability::EOS_PR_ReliableOrdered :
                             EOS_EPacketReliability::EOS_PR_UnreliableUnordered;
            tx.Data = bytes.data();
            tx.DataLengthBytes = static_cast<uint32_t>( bytes.size() );
            return state.api.EOS_P2P_SendPacket( state.p2p, &tx ) == EOS_EResult::EOS_Success;
        };
        // A locally rejected send is not network loss.
        if( send_probe( peer.sent_probes + 1, false ) && ++peer.sent_probes % 8 == 0 ) {
            send_probe( peer.sent_probes, true );
        }
    }
}

void EOS_CALL kicked( const EOS_Lobby_KickMemberCallbackInfo *data );

void remove_member( EOS_ProductUserId user )
{
    EOS_Lobby_KickMemberOptions options{};
    options.ApiVersion = EOS_LOBBY_KICKMEMBER_API_LATEST;
    options.LobbyId = state.id.c_str();
    options.LocalUserId = state.local;
    options.TargetUserId = user;
    state.api.EOS_Lobby_KickMember( state.lobby, &options, nullptr, kicked );
}

void refresh_room()
{
    if( state.id.empty() || ( current.pending && !state.checking ) ) {
        return;
    }
    EOS_Lobby_CopyLobbyDetailsHandleOptions copy{};
    copy.ApiVersion = EOS_LOBBY_COPYLOBBYDETAILSHANDLE_API_LATEST;
    copy.LocalUserId = state.local;
    copy.LobbyId = state.id.c_str();
    EOS_HLobbyDetails details = nullptr;
    if( state.api.EOS_Lobby_CopyLobbyDetailsHandle( state.lobby, &copy, &details ) != EOS_EResult::EOS_Success ) {
        if( ++state.misses >= 3 ) {
            state.clear_room();
            current.error = issue::closed;
        }
        return;
    }
    state.misses = 0;
    EOS_LobbyDetails_GetLobbyOwnerOptions owner_options{};
    owner_options.ApiVersion = EOS_LOBBYDETAILS_GETLOBBYOWNER_API_LATEST;
    const EOS_ProductUserId owner = state.api.EOS_LobbyDetails_GetLobbyOwner( details, &owner_options );
    if( !owner || ( state.owner && owner != state.owner ) ) {
        state.api.EOS_LobbyDetails_Release( details );
        state.clear_room();
        current.error = issue::closed;
        return;
    }
    state.owner = owner;
    current.host = owner == state.local;
    current.session_id = "eos:" + state.id;
    EOS_LobbyDetails_GetMemberCountOptions count_options{};
    count_options.ApiVersion = EOS_LOBBYDETAILS_GETMEMBERCOUNT_API_LATEST;
    const auto count = state.api.EOS_LobbyDetails_GetMemberCount( details, &count_options );
    std::vector<EOS_ProductUserId> seen;
    for( uint32_t i = 0; i < count; ++i ) {
        EOS_LobbyDetails_GetMemberByIndexOptions options{};
        options.ApiVersion = EOS_LOBBYDETAILS_GETMEMBERBYINDEX_API_LATEST;
        options.MemberIndex = i;
        if( const auto id = state.api.EOS_LobbyDetails_GetMemberByIndex( details, &options ) ) {
            seen.push_back( id );
        }
    }
    if( std::find( seen.begin(), seen.end(), state.local ) == seen.end() ) {
        state.api.EOS_LobbyDetails_Release( details );
        state.clear_room();
        current.error = issue::kicked;
        return;
    }
    state.order.erase( std::remove_if( state.order.begin(), state.order.end(), [&]( EOS_ProductUserId id ) {
        if( std::find( seen.begin(), seen.end(), id ) == seen.end() ) {
            state.access_deadlines.erase( id );
            return true;
        }
        return false;
    } ), state.order.end() );
    for( auto id : seen ) {
        if( id != owner && std::find( state.order.begin(), state.order.end(), id ) == state.order.end() ) {
            state.order.push_back( id );
        }
    }
    current.members.clear();
    current.members.push_back( read_member( details, owner ) );
    for( auto id : state.order ) {
        current.members.push_back( read_member( details, id ) );
    }
    reconcile_peers();
    if( current.host && state.locked ) {
        // Start the timeout at membership, including clients that never send
        // their connection attributes and therefore never create a game_peer.
        const auto now = clock_type::now();
        for( auto id : state.order ) {
            const auto peer = state.peers.find( id );
            if( peer != state.peers.end() && peer->second.authorized ) {
                state.access_deadlines.erase( id );
                continue;
            }
            auto &deadline = state.access_deadlines.try_emplace( id, now + 25s ).first->second;
            if( now >= deadline ) {
                deadline = now + 5s;
                if( peer != state.peers.end() ) {
                    peer->second.rejected = true;
                }
                remove_member( id );
            }
        }
        // Do not let unverified peers reach the roster, save preview or admission server.
        current.members.erase( std::remove_if( current.members.begin(), current.members.end(),
        []( const member &m ) {
            return !m.self && !transport_open( m.connection_id );
        } ), current.members.end() );
    }
    state.api.EOS_LobbyDetails_Release( details );
}

// Creation/join succeeded at the service, but no usable room exists until the
// listing and membership have been published. Release the slot on failure.
void abort_publication()
{
    state.publish_failed = true;
    current.pending = false;
    leave();
}

void EOS_CALL updated( const EOS_Lobby_UpdateLobbyCallbackInfo *data )
{
    if( state.id.empty() || ( data->LobbyId && state.id != data->LobbyId ) ) {
        return;
    }
    report( data->ResultCode );
    if( data->ResultCode == EOS_EResult::EOS_Success ) {
        current.status = connection::connected;
        if( !current.host && state.locked ) {
            state.checking = true;
            current.code.clear();
            begin_operation();
            state.operation_until = clock_type::now() + 23s;
        } else if( !current.host ) {
            state.last_guest_id = state.id;
            state.last_guest_code = current.code;
        }
    } else {
        abort_publication();
        return;
    }
    refresh_room();
}

void publish_membership( bool owner )
{
    EOS_Lobby_UpdateLobbyModificationOptions options{};
    options.ApiVersion = EOS_LOBBY_UPDATELOBBYMODIFICATION_API_LATEST;
    options.LocalUserId = state.local;
    options.LobbyId = state.id.c_str();
    EOS_HLobbyModification modification = nullptr;
    auto result = state.api.EOS_Lobby_UpdateLobbyModification( state.lobby, &options, &modification );
    if( result == EOS_EResult::EOS_Success ) {
        if( owner ) {
            EOS_Lobby_AttributeData data{};
            data.ApiVersion = EOS_LOBBY_ATTRIBUTEDATA_API_LATEST;
            data.ValueType = EOS_EAttributeType::EOS_AT_STRING;
            EOS_LobbyModification_AddAttributeOptions add{};
            add.ApiVersion = EOS_LOBBYMODIFICATION_ADDATTRIBUTE_API_LATEST;
            add.Attribute = &data;
            add.Visibility = EOS_ELobbyAttributeVisibility::EOS_LAT_PUBLIC;
            const auto publish = [&]( const char *key, const char *value ) {
                if( result == EOS_EResult::EOS_Success ) {
                    data.Key = key;
                    data.Value.AsUtf8 = value;
                    result = state.api.EOS_LobbyModification_AddAttribute( modification, &add );
                }
            };
            publish( code_key, state.requested_code.c_str() );
            publish( title_key, state.title.c_str() );
            publish( access_key, state.locked ? "locked" : "open" );
        }
        if( result == EOS_EResult::EOS_Success ) {
            EOS_Lobby_AttributeData data{};
            data.ApiVersion = EOS_LOBBY_ATTRIBUTEDATA_API_LATEST;
            data.Key = name_key;
            data.ValueType = EOS_EAttributeType::EOS_AT_STRING;
            data.Value.AsUtf8 = state.name.c_str();
            EOS_LobbyModification_AddMemberAttributeOptions add{};
            add.ApiVersion = EOS_LOBBYMODIFICATION_ADDMEMBERATTRIBUTE_API_LATEST;
            add.Attribute = &data;
            // Both peers need the display name and per-join nonce to open the channel.
            add.Visibility = EOS_ELobbyAttributeVisibility::EOS_LAT_PUBLIC;
            result = state.api.EOS_LobbyModification_AddMemberAttribute( modification, &add );
            if( result == EOS_EResult::EOS_Success ) {
                const auto nonce = fp3d_identity::uuid();
                data.Key = connection_key;
                data.Value.AsUtf8 = nonce.c_str();
                result = nonce.empty() ? EOS_EResult::EOS_UnexpectedError :
                         state.api.EOS_LobbyModification_AddMemberAttribute( modification, &add );
            }
        }
        if( result == EOS_EResult::EOS_Success ) {
            begin_operation();
            EOS_Lobby_UpdateLobbyOptions update{};
            update.ApiVersion = EOS_LOBBY_UPDATELOBBY_API_LATEST;
            update.LobbyModificationHandle = modification;
            state.api.EOS_Lobby_UpdateLobby( state.lobby, &update, nullptr, updated );
        }
        state.api.EOS_LobbyModification_Release( modification );
    }
    if( result != EOS_EResult::EOS_Success ) {
        abort_publication();
    }
}

void EOS_CALL created( const EOS_Lobby_CreateLobbyCallbackInfo *data )
{
#if defined(FP3D_EOS_TRACE_RESULTS)
    std::printf( "Create callback result=%d\n", static_cast<int>( data->ResultCode ) );
#endif
    report( data->ResultCode );
    if( data->ResultCode == EOS_EResult::EOS_Success && data->LobbyId ) {
        state.id = data->LobbyId;
        state.owner = state.local;
        current.host = true;
        current.code = state.requested_code;
        publish_membership( true );
    }
}
void EOS_CALL joined( const EOS_Lobby_JoinLobbyCallbackInfo *data )
{
    report( data->ResultCode );
    if( data->ResultCode == EOS_EResult::EOS_Success && data->LobbyId ) {
        state.id = data->LobbyId;
        if( !state.locked ) {
            current.code = state.requested_code;
        }
        publish_membership( false );
    }
}
void find_room( bool by_id );

bool valid_destination( EOS_HLobbyDetails details )
{
    EOS_LobbyDetails_GetLobbyOwnerOptions options{};
    options.ApiVersion = EOS_LOBBYDETAILS_GETLOBBYOWNER_API_LATEST;
    const auto owner = state.api.EOS_LobbyDetails_GetLobbyOwner( details, &options );
    if( !owner || attribute( details, code_key, nullptr ) != state.requested_code ) {
        report( EOS_EResult::EOS_NotFound );
        return false;
    }
    // Device login may give two processes the same product user. Never
    // replace a host's connection nonce, even on a cached membership.
    if( owner == state.local ) {
        current.pending = false;
        state.close_requested = false;
        current.error = issue::identity_in_use;
        return false;
    }
    const auto access = attribute( details, access_key, nullptr );
    if( !access.empty() && access != "open" && access != "locked" ) {
        report( EOS_EResult::EOS_NotFound );
        return false;
    }
    state.locked = access == "locked";
    state.title = listing_title( details, owner );
    if( state.locked && !state.key.matches( state.requested_id ) ) {
        report( EOS_EResult::EOS_Success );
        state.access_issue = access_error::password_required;
        return false;
    }
    return true;
}

bool resume_membership()
{
    // Ask the SDK for a fresh local membership handle. A prior search
    // result or a handle retained across a kick is not proof of membership.
    EOS_Lobby_CopyLobbyDetailsHandleOptions copy{};
    copy.ApiVersion = EOS_LOBBY_COPYLOBBYDETAILSHANDLE_API_LATEST;
    copy.LocalUserId = state.local;
    copy.LobbyId = state.requested_id.c_str();
    EOS_HLobbyDetails details = nullptr;
    if( state.api.EOS_Lobby_CopyLobbyDetailsHandle( state.lobby, &copy, &details ) !=
        EOS_EResult::EOS_Success || !details ) {
        return false;
    }
    const bool valid = valid_destination( details );
    state.api.EOS_LobbyDetails_Release( details );
    if( valid ) {
        state.id = state.requested_id;
        if( !state.locked ) {
            current.code = state.requested_code;
        }
        publish_membership( false );
    }
    return true;
}

void EOS_CALL found( const EOS_LobbySearch_FindCallbackInfo *data )
{
    EOS_LobbySearch_GetSearchResultCountOptions count{};
    count.ApiVersion = EOS_LOBBYSEARCH_GETSEARCHRESULTCOUNT_API_LATEST;
    EOS_HLobbyDetails details = nullptr;
    auto result = data->ResultCode;
    if( result == EOS_EResult::EOS_Success ) {
        const auto matches = state.api.EOS_LobbySearch_GetSearchResultCount( state.search, &count );
        if( matches == 1 ) {
            EOS_LobbySearch_CopySearchResultByIndexOptions copy{};
            copy.ApiVersion = EOS_LOBBYSEARCH_COPYSEARCHRESULTBYINDEX_API_LATEST;
            result = state.api.EOS_LobbySearch_CopySearchResultByIndex( state.search, &copy, &details );
        } else {
            result = matches == 0 ? EOS_EResult::EOS_NotFound : EOS_EResult::EOS_UnexpectedError;
        }
    }
    state.clear_search();
    if( state.close_requested ) {
        state.close_requested = false;
        report( EOS_EResult::EOS_Success );
        return;
    }
    if( result == EOS_EResult::EOS_NotFound && state.searching_by_id ) {
        // Old hosts use a service-assigned ID. Search only their code
        // attribute on a new handle, never mix both EOS search modes.
        find_room( false );
        return;
    }
    if( result != EOS_EResult::EOS_Success || !details ) {
        report( result == EOS_EResult::EOS_Success ? EOS_EResult::EOS_NotFound : result );
        return;
    }
    if( !valid_destination( details ) ) {
        state.api.EOS_LobbyDetails_Release( details );
        return;
    }
    EOS_Lobby_JoinLobbyOptions options{};
    options.ApiVersion = EOS_LOBBY_JOINLOBBY_API_LATEST;
    options.LocalUserId = state.local;
    options.LobbyDetailsHandle = details;
    begin_operation();
    state.api.EOS_Lobby_JoinLobby( state.lobby, &options, nullptr, joined );
    state.api.EOS_LobbyDetails_Release( details );
}

void find_room( bool by_id )
{
    state.searching_by_id = by_id;
    EOS_Lobby_CreateLobbySearchOptions create{};
    create.ApiVersion = EOS_LOBBY_CREATELOBBYSEARCH_API_LATEST;
    create.MaxResults = by_id ? 1 : 2;
    auto result = state.api.EOS_Lobby_CreateLobbySearch( state.lobby, &create, &state.search );
    if( result == EOS_EResult::EOS_Success && by_id ) {
        EOS_LobbySearch_SetLobbyIdOptions filter{};
        filter.ApiVersion = EOS_LOBBYSEARCH_SETLOBBYID_API_LATEST;
        filter.LobbyId = state.requested_id.c_str();
        result = state.api.EOS_LobbySearch_SetLobbyId( state.search, &filter );
    } else if( result == EOS_EResult::EOS_Success ) {
        EOS_Lobby_AttributeData data{};
        data.ApiVersion = EOS_LOBBY_ATTRIBUTEDATA_API_LATEST;
        data.Key = code_key;
        data.ValueType = EOS_EAttributeType::EOS_AT_STRING;
        data.Value.AsUtf8 = state.requested_code.c_str();
        EOS_LobbySearch_SetParameterOptions filter{};
        filter.ApiVersion = EOS_LOBBYSEARCH_SETPARAMETER_API_LATEST;
        filter.Parameter = &data;
        filter.ComparisonOp = EOS_EComparisonOp::EOS_CO_EQUAL;
        result = state.api.EOS_LobbySearch_SetParameter( state.search, &filter );
    }
    if( result != EOS_EResult::EOS_Success ) {
        state.clear_search();
        report( result );
        return;
    }
    EOS_LobbySearch_FindOptions find{};
    find.ApiVersion = EOS_LOBBYSEARCH_FIND_API_LATEST;
    find.LocalUserId = state.local;
    state.api.EOS_LobbySearch_Find( state.search, &find, nullptr, found );
}
void EOS_CALL kicked( const EOS_Lobby_KickMemberCallbackInfo *data )
{
    if( current.host && data->LobbyId && state.id == data->LobbyId ) {
        state.next_refresh = {};
        if( data->ResultCode != EOS_EResult::EOS_Success ) {
            fp3d_multiplayer::chat::notice( fp3d_ui::text( "Kick failed.", "踢出玩家失败。" ) );
        }
    }
}

void finish_departure( EOS_EResult result )
{
    if( result == EOS_EResult::EOS_Success || result == EOS_EResult::EOS_NotFound ) {
        const bool failed = state.publish_failed;
        state.clear_room();
        report( failed ? EOS_EResult::EOS_UnexpectedError : EOS_EResult::EOS_Success );
    } else {
        // A rejected guest has no room UI to leave from. A future password
        // attempt will check the SDK membership again and publish a new nonce.
        if( !current.host && ( current.code.empty() || state.publish_failed ) ) {
            state.clear_room();
        }
        state.close_requested = false;
        report( result );
    }
}
void EOS_CALL destroyed( const EOS_Lobby_DestroyLobbyCallbackInfo *data )
{
    finish_departure( data->ResultCode );
}
void EOS_CALL left( const EOS_Lobby_LeaveLobbyCallbackInfo *data )
{
    finish_departure( data->ResultCode );
}
}

bool send_message( const std::string &key, fp3d_net::kind type, const std::string &data )
{
    EOS_ProductUserId id = nullptr;
    auto *peer = lookup_peer( key, &id );
    if( !peer || !peer->channel.enqueue( type, data ) ) {
        return false;
    }
    if( type == fp3d_net::kind::poses && !peer->fast.send_motion() ) {
        ++peer->fast.frames;
    }
    const int budget = peer->channel.prompt_fragments();
    if( peer->pending_packet.empty() && budget ) {
        send_reliable( id, *peer, budget );
    }
    return true;
}

bool hybrid( const std::string &key )
{
    const auto *peer = lookup_peer( key );
    return peer && peer->fast.active();
}

bool send_fast( const std::string &key, fp3d_net::fast_kind type, std::uint64_t tick,
                const std::string &data )
{
    EOS_ProductUserId id = nullptr;
    auto *peer = lookup_peer( key, &id );
    return peer && peer->fast.send_motion() && !data.empty() && motion::allowed( current.host, type, data ) &&
           transmit_motion( id, *peer, type, tick, data );
}

std::optional<fp3d_net::fast_message> receive_fast( const std::string &key )
{
    auto *peer = lookup_peer( key );
    return peer ? motion::receive( peer->fast, current.host && peer->channel.has_received() ) : std::nullopt;
}

bool update_ready( const std::string &key )
{
    const auto *peer = lookup_peer( key );
    return peer && ( peer->channel.has_received() || motion::correction_ready( peer->fast ) );
}

std::optional<fp3d_net::message> receive_message( const std::string &key, bool command_only )
{
    EOS_ProductUserId remote = nullptr;
    auto *peer = lookup_peer( key, &remote );
    auto msg = peer ? peer->channel.receive( command_only ) : std::nullopt;
    if( msg && msg->type == fp3d_net::kind::roster &&
        msg->payload.compare( 0, save_prefix.size(), save_prefix ) == 0 ) {
        if( !current.host && remote == state.owner ) {
            current.save_label = fp3d_net::room_save_label( msg->payload.substr( save_prefix.size() ) );
        }
        return std::nullopt;
    }
    if( msg && msg->type == fp3d_net::kind::poses && !peer->fast.send_motion() ) {
        ++peer->fast.frames;
    }
    return msg;
}

fp3d_net::traffic traffic_stats( const std::string &key )
{
    const auto *link = lookup_peer( key );
    if( !link ) {
        return {};
    }
    auto data = link->channel.statistics();
    data.reliable_rtt = link->channel.latency_ms();
    data.eos_relayed = link->relayed;
    motion::statistics( link->fast, data );
    data.tcp_pending = link->channel.queued_bytes() + link->pending_packet.size();
    using fallback = fp3d_net::traffic::fallback;
    data.reason = data.hybrid ? fallback::none : link->fast.sent < 6 ? fallback::probing : fallback::timeout;
    return data;
}

int latency_ms( const std::string &key )
{
    const auto *peer = lookup_peer( key );
    if( !peer ) {
        return -1;
    }
    return peer->fast.send_motion() ? peer->fast.rtt : peer->channel.latency_ms();
}

bool kick( const std::string &connection )
{
    if( !current.host || state.local != state.owner || state.id.empty() || connection.empty() ) {
        return false;
    }
    for( const auto &[user, peer] : state.peers ) {
        if( peer.key == connection && user != state.local ) {
            remove_member( user );
            return true;
        }
    }
    return false;
}

bool transport_open( const std::string &key )
{
    return lookup_peer( key ) != nullptr;
}

void open_directory( const std::string &saved_name )
{
    // The directory is shared by the title, solo play and both multiplayer roles.
    // A temporary alias lasts for this run only, without writing a profile,
    // exposing OS account information or consuming world simulation randomness.
    const std::string clean = normalize_name( saved_name );
    if( !clean.empty() ) {
        directory_name = clean;
    } else if( directory_name.empty() ) {
        directory_name = fp3d_ui::text( "Player ", "玩家 " ) + std::to_string( 10000 + SDL_rand( 90000 ) );
    }
    if( current.status == connection::unavailable ) {
        start();
    }
}

void start()
{
    if( current.pending || !state.id.empty() || current.status == connection::connecting ||
        ( current.status == connection::connected && current.error == issue::none ) ||
        ( current.status == connection::authenticated && current.error == issue::none ) ) {
        return;
    }
#if defined(FP3D_EOS_BUNDLED_SETTINGS)
    const char *product = bundled_eos::product_id;
    const char *sandbox = bundled_eos::sandbox_id;
    const char *deployment = bundled_eos::deployment_id;
    const char *client = bundled_eos::client_id;
    const char *credential = bundled_eos::client_secret;
#else
    const char *product = std::getenv( "CDDA_EOS_PRODUCT_ID" );
    const char *sandbox = std::getenv( "CDDA_EOS_SANDBOX_ID" );
    const char *deployment = std::getenv( "CDDA_EOS_DEPLOYMENT_ID" );
    const char *client = std::getenv( "CDDA_EOS_CLIENT_ID" );
    const char *credential = std::getenv( "CDDA_EOS_CLIENT_SECRET" );
#endif
    if( !product || !*product || !sandbox || !*sandbox || !deployment || !*deployment ||
        !client || !*client || !credential || !*credential ) {
        current.error = issue::setup;
        return;
    }
    if( !state.initialized ) {
        const char *base = SDL_GetBasePath();
        if( !base ) {
            current.error = issue::setup;
            return;
        }
        const std::string path = std::string( base ) + "EOSSDK-Win64-Shipping.dll";
        state.module = SDL_LoadObject( path.c_str() );
        if( !state.module || !state.api.load( state.module ) ) {
            state.release();
            current.error = issue::setup;
            return;
        }
        EOS_InitializeOptions initialize{};
        initialize.ApiVersion = EOS_INITIALIZE_API_LATEST;
        initialize.ProductName = "CDDA Modern Mode";
        initialize.ProductVersion = "1.0";
        const auto init_result = [&]() {
#if defined(_WIN64)
            windows::scoped_root_reader roots( reinterpret_cast<ULONG_PTR>( state.api.EOS_Initialize ) );
#endif
            return state.api.EOS_Initialize( &initialize );
        }();
        if( init_result != EOS_EResult::EOS_Success ) {
            state.release();
            current.error = issue::service;
            return;
        }
        state.initialized = true;
#if defined(FP3D_EOS_TRACE_RESULTS)
        const auto set_log = reinterpret_cast<decltype( &EOS_Logging_SetCallback )>(
                             SDL_LoadFunction( state.module, "EOS_Logging_SetCallback" ) );
        if( set_log ) {
            set_log( trace_eos );
        }
#endif
    }
    if( !state.platform ) {
        EOS_Platform_Options options{};
        options.ApiVersion = EOS_PLATFORM_OPTIONS_API_LATEST;
        options.ProductId = product;
        options.SandboxId = sandbox;
        options.DeploymentId = deployment;
        options.ClientCredentials.ClientId = client;
        options.ClientCredentials.ClientSecret = credential;
        options.Flags = EOS_PF_DISABLE_OVERLAY | EOS_PF_DISABLE_SOCIAL_OVERLAY;
        state.platform = state.api.EOS_Platform_Create( &options );
        if( !state.platform ) {
            state.reset_platform();
            current.error = issue::setup;
            return;
        }
        state.connect = state.api.EOS_Platform_GetConnectInterface( state.platform );
        state.lobby = state.api.EOS_Platform_GetLobbyInterface( state.platform );
        state.p2p = state.api.EOS_Platform_GetP2PInterface( state.platform );
        if( !state.connect || !state.lobby || !state.p2p ) {
            state.reset_platform();
            current.error = issue::setup;
            return;
        }
    }
    current.status = connection::connecting;
    current.error = issue::none;
    state.connect_until = clock_type::now() + 15s;
    EOS_Connect_CreateDeviceIdOptions options{};
    options.ApiVersion = EOS_CONNECT_CREATEDEVICEID_API_LATEST;
    options.DeviceModel = "Windows PC";
    state.api.EOS_Connect_CreateDeviceId( state.connect, &options, nullptr, device_ready );
}

void tick()
{
    if( !state.platform ) {
        return;
    }
    state.api.EOS_Platform_Tick( state.platform );
    const auto now = clock_type::now();
    if( state.checking && ( now >= state.operation_until || state.close_requested ) ) {
        reject_join( state.close_requested ? access_error::none : access_error::timed_out );
    }
    if( ( current.status == connection::connecting && now >= state.connect_until ) ||
        ( current.pending && now >= state.operation_until ) ||
        ( ( current.status == connection::authenticated || current.status == connection::connected ) &&
          state.api.EOS_Connect_GetLoginStatus( state.connect, state.local ) != EOS_ELoginStatus::EOS_LS_LoggedIn ) ) {
        const bool room_operation_timed_out = current.pending && now >= state.operation_until;
        state.reset_platform();
        current.status = connection::unavailable;
        current.error = room_operation_timed_out ? issue::room_timeout : issue::service;
        return;
    }
    if( state.close_requested && !current.pending && !state.id.empty() ) {
        leave();
    }
    if( now >= state.next_refresh ) {
        state.next_refresh = now + 400ms;
        refresh_room();
    }
    pump_peers();
    tick_directory( now );
}

void close_directory()
{
    directory_name.clear();
    const auto until = clock_type::now() + 600ms;
    while( state.platform && ( state.hall.busy || !state.hall.id.empty() ) &&
           clock_type::now() < until ) {
        tick();
        SDL_Delay( 8 );
    }
    roster = {};
}

const room_browser &browse_rooms( bool refresh )
{
    const auto now = clock_type::now();
    if( !state.scan && state.platform && !current.pending && state.local &&
        ( current.status == connection::authenticated || current.status == connection::connected ) &&
        ( refresh ? state.list.request_refresh( now ) : now >= state.next_scan ) ) {
        scan_rooms();
    }
    return state.list;
}

const std::string &room_title()
{
    return state.title;
}

bool room_locked()
{
    return state.locked;
}

bool checking_password()
{
    return state.checking;
}

access_error room_error()
{
    return state.access_issue;
}

void forget_password()
{
    state.key.clear();
    state.access_issue = access_error::none;
}

void create( const std::string &name )
{
    host_room( name, {}, false, {} );
}

void host_room( const std::string &name, const std::string &title, bool locked,
                const std::string &password )
{
    if( ( current.status != connection::connected && current.status != connection::authenticated ) ||
        current.pending || !state.id.empty() ) {
        return;
    }
    state.name = normalize_name( name );
    if( state.name.empty() ) {
        return;
    }
    forget_password();
    state.title = normalize_name( title );
    if( state.title.empty() ) {
        if( title.find_first_not_of( " \t\r\n" ) != std::string::npos ) {
            state.access_issue = access_error::invalid_settings;
            return;
        }
        state.title = default_title( state.name );
    }
    state.locked = locked;
    std::random_device random;
    std::uniform_int_distribution<size_t> letter( 0, sizeof( alphabet ) - 2 );
    state.requested_code.clear();
    for( int i = 0; i < 10; ++i ) {
        state.requested_code.push_back( alphabet[letter( random )] );
    }
    state.requested_id = game_lobby_id( state.requested_code );
    if( locked && ( !valid_password( password ) || !state.key.derive( state.requested_id, password ) ) ) {
        state.access_issue = access_error::invalid_settings;
        return;
    }
    begin_operation();
    EOS_Lobby_CreateLobbyOptions options{};
    options.ApiVersion = EOS_LOBBY_CREATELOBBY_API_LATEST;
    options.LocalUserId = state.local;
    options.MaxLobbyMembers = fp3d_net::max_members;
    options.PermissionLevel = EOS_ELobbyPermissionLevel::EOS_LPL_PUBLICADVERTISED;
    options.bDisableHostMigration = EOS_TRUE;
    options.BucketId = game_bucket;
    options.LobbyId = state.requested_id.c_str();
    state.api.EOS_Lobby_CreateLobby( state.lobby, &options, nullptr, created );
}

void enter_room( const std::string &code, const std::string &name, const std::string &password )
{
    if( current.pending || !state.id.empty() ) {
        return;
    }
    forget_password();
    const auto clean = normalize_code( code );
    if( !password.empty() && ( !valid_password( password ) || clean.empty() ||
                               !state.key.derive( game_lobby_id( clean ), password ) ) ) {
        state.access_issue = access_error::invalid_settings;
        return;
    }
    join( clean, name );
}

void join( const std::string &code, const std::string &name )
{
    if( ( current.status != connection::connected && current.status != connection::authenticated ) ||
        current.pending || !state.id.empty() ) {
        return;
    }
    state.access_issue = access_error::none;
    state.requested_code = normalize_code( code );
    state.name = normalize_name( name );
    if( state.requested_code.empty() || state.name.empty() ) {
        return;
    }
    state.requested_id = state.requested_code == state.last_guest_code ?
                         state.last_guest_id : game_lobby_id( state.requested_code );
    if( !state.key.matches( state.requested_id ) ) {
        state.key.clear();
    }
    begin_operation();
    if( !resume_membership() ) {
        find_room( true );
    }
}

void choose_save( const std::string &label )
{
    if( current.host && !current.pending && !state.id.empty() ) {
        current.save_label = fp3d_net::room_save_label( label );
    }
}

void leave()
{
    if( current.pending ) {
        state.close_requested = true;
        return;
    }
    if( state.id.empty() ) {
        state.close_requested = false;
        return;
    }
    state.close_requested = false;
    begin_operation();
    if( current.host ) {
        EOS_Lobby_DestroyLobbyOptions options{};
        options.ApiVersion = EOS_LOBBY_DESTROYLOBBY_API_LATEST;
        options.LocalUserId = state.local;
        options.LobbyId = state.id.c_str();
        state.api.EOS_Lobby_DestroyLobby( state.lobby, &options, nullptr, destroyed );
    } else {
        EOS_Lobby_LeaveLobbyOptions options{};
        options.ApiVersion = EOS_LOBBY_LEAVELOBBY_API_LATEST;
        options.LocalUserId = state.local;
        options.LobbyId = state.id.c_str();
        state.api.EOS_Lobby_LeaveLobby( state.lobby, &options, nullptr, left );
    }
}

void stop()
{
    leave();
    const auto until = clock_type::now() + 350ms;
    while( current.pending && clock_type::now() < until ) {
        tick();
        SDL_Delay( 8 );
    }
    // Leaving a game must not tear down a separate directory still in use.
    // The regular tick handles a slow room close and enforces its timeout.
    if( !directory_name.empty() && ( current.pending || current.status == connection::connecting ) ) {
        return;
    }
    if( current.pending || !state.id.empty() || current.status == connection::connecting ) {
        state.reset_platform();
        current = {};
    }
}
}
#endif
