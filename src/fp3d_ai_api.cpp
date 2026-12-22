#include "fp3d_ai_api.h"

#if defined(_WIN32) && defined(TILES) && defined(ENABLE_FP3D)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <wincrypt.h>
#include <winhttp.h>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <deque>
#include <iterator>
#include <limits>
#include <memory>
#include <mutex>
#include <sstream>
#include <string_view>
#include <tuple>

#include "cata_utility.h"
#include "catacharset.h"
#include "filesystem.h"
#include "json.h"
#include "json_loader.h"
#include "path_info.h"

namespace fp3d_ai_api
{
namespace
{
using request_clock = std::chrono::steady_clock;
constexpr std::size_t max_log_entries = 100;

struct logged_request {
    request_log_entry entry;
    request_clock::time_point started;
};

struct request_log_state {
    std::mutex mutex;
    request_log summary;
    std::deque<logged_request> entries;
};

std::shared_ptr<request_log_state> log_state()
{
    static const auto state = std::make_shared<request_log_state>();
    return state;
}

std::int64_t wait_ms( request_clock::time_point from, request_clock::time_point to )
{
    return std::chrono::duration_cast<std::chrono::milliseconds>( to - from ).count();
}

token_usage read_usage( const JsonObject &reply )
{
    if( !reply.has_object( "usage" ) ) {
        return {};
    }
    const JsonObject usage = reply.get_object( "usage" );
    usage.allow_omitted_members();
    const auto count = [&]( std::string_view key ) -> std::optional<int> {
        try {
            if( usage.has_int( key ) ) {
                const auto value = usage.get_member( key ).get_int64();
                if( value >= 0 && value <= std::numeric_limits<int>::max() ) {
                    return static_cast<int>( value );
                }
            }
        } catch( const JsonError & ) {
            // Usage is optional, including when the provider reports a bad count.
        }
        return std::nullopt;
    };
    token_usage tokens{ count( "prompt_tokens" ), count( "completion_tokens" ),
                        count( "total_tokens" ) };
    if( !tokens.total && tokens.input && tokens.output &&
        *tokens.input <= std::numeric_limits<int>::max() - *tokens.output ) {
        tokens.total = *tokens.input + *tokens.output;
    }
    return tokens;
}

cata_path settings_path()
{
    return PATH_INFO::config_dir_path() / "ai_api.dat";
}

std::optional<std::string> protect_settings( std::string bytes, bool encrypt )
{
    DATA_BLOB input{ static_cast<DWORD>( bytes.size() ), reinterpret_cast<BYTE *>( bytes.data() ) };
    DATA_BLOB output{};
    const BOOL ok = encrypt ? CryptProtectData( &input, nullptr, nullptr, nullptr, nullptr,
                    CRYPTPROTECT_UI_FORBIDDEN, &output ) :
                    CryptUnprotectData( &input, nullptr, nullptr, nullptr, nullptr,
                                        CRYPTPROTECT_UI_FORBIDDEN, &output );
    if( !ok ) {
        return std::nullopt;
    }
    const std::unique_ptr<BYTE, decltype( &LocalFree )> buffer( output.pbData, &LocalFree );
    return std::string( reinterpret_cast<const char *>( buffer.get() ), output.cbData );
}

using http_handle = std::unique_ptr<void, decltype( &WinHttpCloseHandle )>;

test_result network_failure()
{
    return { GetLastError() == ERROR_WINHTTP_TIMEOUT ? test_status::timed_out :
             test_status::network_error };
}

test_result send_request( HINTERNET connection, const std::wstring &path, bool secure,
                          const settings &config, const std::string &system,
                          const std::string &input, int output_tokens, bool use_completion_token_limit,
                          request_log_state &log )
{
    const http_handle request( WinHttpOpenRequest( connection, L"POST", path.c_str(), nullptr,
                               WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                               secure ? WINHTTP_FLAG_SECURE : 0 ), &WinHttpCloseHandle );
    DWORD disabled = WINHTTP_DISABLE_REDIRECTS | WINHTTP_DISABLE_COOKIES | WINHTTP_DISABLE_AUTHENTICATION;
    if( !request || !WinHttpSetOption( request.get(), WINHTTP_OPTION_DISABLE_FEATURE, &disabled,
                                      sizeof( disabled ) ) ) {
        return network_failure();
    }

    std::ostringstream payload;
    JsonOut json( payload );
    json.start_object();
    json.member( "model", config.model );
    json.member( use_completion_token_limit ? "max_completion_tokens" : "max_tokens", output_tokens );
    json.member( "messages" );
    json.start_array();
    if( !system.empty() ) {
        json.start_object();
        json.member( "role", "system" );
        json.member( "content", system );
        json.end_object();
    }
    json.start_object();
    json.member( "role", "user" );
    json.member( "content", input );
    json.end_object();
    json.end_array();
    json.end_object();
    std::string body = payload.str();
    const std::wstring headers = L"Content-Type: application/json\r\nAuthorization: Bearer " +
                                 utf8_to_wstr( config.api_key ) + L"\r\n";
    const DWORD body_size = static_cast<DWORD>( body.size() );
    {
        const std::lock_guard guard( log.mutex );
        ++log.summary.http_attempts;
    }
    if( !WinHttpSendRequest( request.get(), headers.c_str(), static_cast<DWORD>( headers.size() ),
                             body.data(), body_size, body_size, 0 ) ||
        !WinHttpReceiveResponse( request.get(), nullptr ) ) {
        return network_failure();
    }

    DWORD status = 0;
    DWORD status_size = sizeof( status );
    if( !WinHttpQueryHeaders( request.get(), WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                             WINHTTP_HEADER_NAME_BY_INDEX, &status, &status_size, WINHTTP_NO_HEADER_INDEX ) ) {
        return network_failure();
    }
    // Only inspect an HTTP 400 body to detect servers that require the newer token limit field.
    test_result result{ status == 200 ? test_status::invalid_response : test_status::http_error,
                        static_cast<unsigned>( status ) };
    if( status != 200 && ( status != 400 || use_completion_token_limit ) ) {
        return result;
    }

    std::string response;
    char chunk[4096];
    DWORD received = 0;
    do {
        if( !WinHttpReadData( request.get(), chunk, sizeof( chunk ), &received ) ) {
            return network_failure();
        }
        response.append( chunk, received );
        if( response.size() > 64 * 1024 ) {
            return result;
        }
    } while( received > 0 );

    try {
        const JsonObject reply = json_loader::from_string( std::move( response ) ).get_object();
        reply.allow_omitted_members();
        if( status == 400 && reply.has_object( "error" ) ) {
            const JsonObject error = reply.get_object( "error" );
            error.allow_omitted_members();
            if( error.has_string( "param" ) && error.get_string( "param" ) == "max_tokens" &&
                error.has_string( "code" ) && error.get_string( "code" ) == "unsupported_parameter" ) {
                return send_request( connection, path, secure, config, system, input, output_tokens,
                                     true, log );
            }
        }
        result.tokens = read_usage( reply );
        if( status == 200 && !reply.has_member( "error" ) && reply.has_array( "choices" ) ) {
            const JsonArray choices = reply.get_array( "choices" );
            if( choices.size() > 0 && choices.has_object( 0 ) ) {
                const JsonObject choice = choices.get_object( 0 );
                choice.allow_omitted_members();
                if( choice.has_object( "message" ) ) {
                    const JsonObject message = choice.get_object( "message" );
                    message.allow_omitted_members();
                    const std::string content = message.get_string( "content", "" );
                    if( !content.empty() || system.empty() ) {
                        result.status = test_status::success;
                        result.content = content;
                    }
                }
            }
        }
    } catch( const JsonError & ) {
        // A provider response may contain sensitive text. Report only the result category.
    }
    return result;
}
settings &cached_settings()
{
    static settings config = load().value_or( settings{} );
    return config;
}
} // namespace

const settings &current()
{
    return cached_settings();
}

bool settings::configured() const
{
    return !base_url.empty() && !api_key.empty() &&
           model.find_first_not_of( " \t\r\n" ) != std::string::npos;
}

bool settings::operator==( const settings &other ) const
{
    const auto fields = []( const settings &s ) {
        return std::tie( s.base_url, s.api_key, s.model, s.dialogue_enabled, s.ambient_chat, s.guest_dialogue,
                         s.player_chat, s.social_effects, s.vanilla_chatter, s.pause_during_activities,
                         s.max_npcs, s.radius, s.cooldown_turns, s.ambient_per_minute, s.context,
                         s.system_prompt );
    };
    return fields( *this ) == fields( other );
}

std::optional<settings> load()
{
    const cata_path path = settings_path();
    if( !file_exist( path ) ) {
        return settings{};
    }
    try {
        const auto bytes = read_whole_file( path );
        const auto decrypted = bytes ? protect_settings( *bytes, false ) : std::nullopt;
        if( decrypted ) {
            const JsonObject json = json_loader::from_string( *decrypted ).get_object();
            json.allow_omitted_members();
            settings config;
            config.base_url = json.get_string( "base_url", "" );
            config.api_key = json.get_string( "api_key", "" );
            config.model = json.get_string( "model", "" );
            config.dialogue_enabled = json.get_bool( "dialogue_enabled", config.dialogue_enabled );
            config.ambient_chat = json.get_bool( "ambient_chat", config.ambient_chat );
            config.guest_dialogue = json.get_bool( "guest_dialogue", config.guest_dialogue );
            config.player_chat = json.get_bool( "player_chat", config.player_chat );
            config.social_effects = json.get_bool( "social_effects", config.social_effects );
            config.vanilla_chatter = json.get_bool( "vanilla_chatter", config.vanilla_chatter );
            config.pause_during_activities = json.get_bool( "pause_during_activities",
                                             config.pause_during_activities );
            config.max_npcs = std::clamp( json.get_int( "max_npcs", config.max_npcs ), 2, 5 );
            config.radius = std::clamp( json.get_int( "radius", config.radius ), 2, 20 );
            config.cooldown_turns = std::clamp( json.get_int( "cooldown_turns", config.cooldown_turns ),
                                              5, 300 );
            config.ambient_per_minute = std::clamp( json.get_int( "ambient_per_minute",
                                                   config.ambient_per_minute ), 1, 10 );
            config.context = json.get_int( "context", config.context ) & ( ( 1 << context_count ) - 1 );
            config.system_prompt = json.get_string( "system_prompt", "" );
            return config;
        }
    } catch( const std::exception & ) {
        // Keep file and parser errors containing configuration data out of the logs.
    }
    return std::nullopt;
}

bool save( const settings &config )
{
    std::ostringstream data;
    JsonOut json( data );
    json.start_object();
    json.member( "base_url", config.base_url );
    json.member( "api_key", config.api_key );
    json.member( "model", config.model );
    json.member( "dialogue_enabled", config.dialogue_enabled );
    json.member( "ambient_chat", config.ambient_chat );
    json.member( "guest_dialogue", config.guest_dialogue );
    json.member( "player_chat", config.player_chat );
    json.member( "social_effects", config.social_effects );
    json.member( "vanilla_chatter", config.vanilla_chatter );
    json.member( "pause_during_activities", config.pause_during_activities );
    json.member( "max_npcs", config.max_npcs );
    json.member( "radius", config.radius );
    json.member( "cooldown_turns", config.cooldown_turns );
    json.member( "ambient_per_minute", config.ambient_per_minute );
    json.member( "context", config.context );
    json.member( "system_prompt", config.system_prompt );
    json.end_object();
    const auto encrypted = protect_settings( data.str(), true );
    const bool saved = encrypted && assure_dir_exist( PATH_INFO::config_dir_path() ) &&
           write_to_file( settings_path(), [&]( std::ostream &output ) {
        output.write( encrypted->data(), encrypted->size() );
    }, nullptr );
    if( saved ) {
        cached_settings() = config;
    }
    return saved;
}

test_result test_connection( const settings &config )
{
    return complete( request_kind::connection_test, config, {}, "Reply with only OK.", 16 );
}

namespace
{
test_result perform_completion( const settings &config, const std::string &system,
                                const std::string &input, int output_tokens, request_log_state &log )
{
    if( !config.configured() ) {
        return { test_status::missing_fields };
    }
    if( std::any_of( config.api_key.begin(), config.api_key.end(), []( unsigned char ch ) {
    return ch <= ' ' || ch >= 127;
    } ) ) {
        return { test_status::invalid_key };
    }

    const std::wstring url = utf8_to_wstr( config.base_url );
    URL_COMPONENTS parts{};
    parts.dwStructSize = sizeof( parts );
    parts.dwHostNameLength = parts.dwUrlPathLength = 1;
    if( url.find_first_of( L"?# \t\r\n" ) != std::wstring::npos ||
        !WinHttpCrackUrl( url.c_str(), static_cast<DWORD>( url.size() ), ICU_REJECT_USERPWD, &parts ) ||
        parts.dwHostNameLength == 0 || ( parts.nScheme != INTERNET_SCHEME_HTTP &&
                                        parts.nScheme != INTERNET_SCHEME_HTTPS ) ) {
        return { test_status::invalid_url };
    }
    const std::wstring host( parts.lpszHostName, parts.dwHostNameLength );
    const bool loopback = _wcsicmp( host.c_str(), L"localhost" ) == 0 || host == L"127.0.0.1" ||
                          host == L"[::1]" || host == L"::1";
    const bool secure = parts.nScheme == INTERNET_SCHEME_HTTPS;
    if( !secure && !loopback ) {
        return { test_status::https_required };
    }
    std::wstring path = parts.dwUrlPathLength ? std::wstring( parts.lpszUrlPath,
                        parts.dwUrlPathLength ) : L"";
    path.erase( path.find_last_not_of( L'/' ) + 1 );
    constexpr std::wstring_view endpoint = L"/chat/completions";
    if( path.size() < endpoint.size() || path.compare( path.size() - endpoint.size(), endpoint.size(),
            endpoint ) != 0 ) {
        path += endpoint;
    }

    const http_handle session( WinHttpOpen( L"CDDA Modern Mode", loopback ? WINHTTP_ACCESS_TYPE_NO_PROXY :
                               WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                               WINHTTP_NO_PROXY_BYPASS, 0 ), &WinHttpCloseHandle );
    if( !session || !WinHttpSetTimeouts( session.get(), 5000, 5000, 5000, 15000 ) ) {
        return network_failure();
    }
    const http_handle connection( WinHttpConnect( session.get(), host.c_str(), parts.nPort, 0 ),
                                  &WinHttpCloseHandle );
    return connection ? send_request( connection.get(), path, secure, config, system, input,
                                      output_tokens, false, log ) :
           network_failure();
}
} // namespace

bool requests_allowed()
{
    // Set before initialization in the isolated native title-screen worker.
    return std::getenv( "CDDA_NATIVE_MENU_DEMO" ) == nullptr;
}

test_result complete( request_kind kind, const settings &config, const std::string &system,
                      const std::string &input, int output_tokens )
{
    if( !requests_allowed() ) {
        return { test_status::disabled_in_menu_demo };
    }
    const auto state = log_state();
    const auto started = request_clock::now();
    std::uint64_t number;
    {
        const std::lock_guard guard( state->mutex );
        number = ++state->summary.requests;
        logged_request record;
        record.entry.number = number;
        record.entry.kind = kind;
        record.started = started;
        state->entries.push_front( std::move( record ) );
    }
    test_result result{ test_status::network_error };
    try {
        result = perform_completion( config, system, input, output_tokens, *state );
    } catch( const std::exception & ) {
        // The request may contain credentials or dialogue text.
    }
    const std::int64_t elapsed = wait_ms( started, request_clock::now() );
    const std::lock_guard guard( state->mutex );
    auto record = std::find_if( state->entries.begin(), state->entries.end(), [&]( const logged_request &r ) {
        return r.entry.number == number;
    } );
    record->entry.status = result.status;
    record->entry.http_status = result.http_status;
    record->entry.wait_ms = elapsed;
    record->entry.tokens = result.tokens;
    request_log &summary = state->summary;
    if( result.status == test_status::success ) {
        ++summary.succeeded;
    } else {
        ++summary.failed;
    }
    summary.completed_wait_ms += elapsed;
    summary.longest_wait_ms = std::max( summary.longest_wait_ms, elapsed );
    const auto add = []( std::optional<std::uint64_t> &sum, std::optional<int> amount ) {
        if( amount ) {
            sum = sum.value_or( 0 ) + *amount;
        }
    };
    add( summary.tokens.input, result.tokens.input );
    add( summary.tokens.output, result.tokens.output );
    add( summary.tokens.total, result.tokens.total );
    if( result.tokens.input || result.tokens.output || result.tokens.total ) {
        ++summary.tokens.reports;
    }
    if( state->entries.size() > max_log_entries ) {
        const auto oldest = std::find_if( state->entries.rbegin(), state->entries.rend(),
        []( const logged_request &r ) {
            return r.entry.status.has_value();
        } );
        state->entries.erase( std::prev( oldest.base() ) );
    }
    return result;
}

request_log request_log_snapshot()
{
    const auto state = log_state();
    const std::lock_guard guard( state->mutex );
    const auto now = request_clock::now();
    request_log snapshot = state->summary;
    snapshot.entries.reserve( state->entries.size() );
    for( const logged_request &record : state->entries ) {
        snapshot.entries.push_back( record.entry );
        if( !record.entry.status ) {
            snapshot.entries.back().wait_ms = wait_ms( record.started, now );
        }
    }
    return snapshot;
}
} // namespace fp3d_ai_api
#endif
