#pragma once

#include <chrono>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "fp3d_multiplayer.h"
#include "fp3d_multiplayer_characters.h"
#include "fp3d_room_mods.h"
#include "fp3d_peer_view.h"

namespace realtime
{
struct world_snapshot;
class native_player_simulation;
class game_session;
class room_item_index;
}
struct WORLD;
class JsonOut;
class JsonObject;

namespace fp3d_multiplayer
{
// Fingerprint the gameplay files and serializable world options. Local
// rendering, language and input settings never enter this value.
std::string room_rules( const WORLD &world );
enum class join_check { ready, declined, protocol, save_format, data, missing_mod, invalid };
join_check accept_room_rules( const JsonObject &offer, const std::string &local,
                              const std::function<bool()> &confirm, std::string &accepted );

// Append a queued notice for exactly this packet's recipient. Consume it only after send succeeds.
bool write_guest_notice( JsonOut &out, const avatar &recipient, size_t packet_size );

class admission_server
{
    public:
        admission_server( realtime::native_player_simulation &authority, realtime::game_session &session );
        static bool save_all( realtime::pending_game_save *pending = nullptr );
        static void mark_memory_saved();
        static bool prepare_item_save();
        static bool identify_item( item &object );
        static bool broadcast_event( const std::string &message );
        static std::vector<std::pair<const avatar *, std::string>> visible_guests();
        static std::optional<float> player_progress( const avatar &who );
        static std::string player_label( const avatar &who, const std::string &name );
        static std::optional<fp3d_hud::activity_view> local_activity();
        static bool toggle_local_work_speed( std::uint64_t offer );
        ~admission_server();
        respawn_targets living_players() const;
        bool using_room_start() const {
            return legacy_start;
        }
        bool try_respawn( std::uint64_t endpoint, std::uint64_t near );
        bool initialized() const {
            return !initial.empty();
        }
        void initialize( const realtime::world_snapshot &snapshot );
        std::optional<bool> checkpoint_changes( bool host_watching );
        void collect_motion();
        void service();
    private:
        struct active_guest;
        void submit_input( active_guest &guest, const std::string &payload );
        bool life_changed = false;
        std::chrono::steady_clock::time_point life_save_due{};
        std::optional<tripoint_abs_ms> respawn_origin;
        bool legacy_start = false;
        bool ensure_item_index();
        std::unique_ptr<realtime::room_item_index> items;
        std::chrono::steady_clock::time_point next_item_refresh{};
        std::chrono::steady_clock::time_point next_item_prune{};
        std::chrono::steady_clock::time_point retry_checkpoint{};
        realtime::native_player_simulation &authority;
        realtime::game_session &session;
        std::uint64_t next_endpoint = 2;
        // The live room may be ahead of its last committed map. Keep departed
        // inventories in that same timeline until the next world save succeeds.
        struct offline_guest {
            character_record record;
            std::string snapshot;
        };
        std::map<std::string, offline_guest> departures;
        std::string character_list( const WORLD &world, const std::string &owner ) const;
        bool save_guest( active_guest &guest, realtime::pending_game_save *pending = nullptr,
                         std::string *snapshot = nullptr );
        void publish( active_guest &viewer, const std::string &key );
        void publish_roster();
        void run_host_commands();
        std::map<std::string, int> marker_colors;
        std::chrono::steady_clock::time_point next_roster{};
        std::vector<std::string> join_order;
        std::map<std::string, std::string> preparing;
        std::map<std::string, std::string> lobby_sent;
        std::map<std::string, std::unique_ptr<active_guest>> guests;
        std::string admit( const std::string &key, const std::string &owner, const std::string &nickname,
                           bool creating, const std::string &payload );
        std::string initial;
        std::string rules_digest;
        room_mods::catalog shared_mods;
        std::map<std::string, std::chrono::steady_clock::time_point> peers;
};

// In-memory only. A changed endpoint occupant must never receive a resume
// request, even when it knows the public room code or uses the same name.
struct rejoin_target {
    method provider;
    std::string code;
    std::string session;
    std::string host;
    std::string owner;
    std::string nickname;
    std::string world;
    std::string character;
    std::string rules;
    std::vector<mod_id> mods{};
    bool matches( method selected, const lobby_view &lobby ) const;
    bool offered( const std::string &id, const std::vector<character_record> &list,
                  const std::vector<mod_id> &order ) const;
};

class admission_client
{
    public:
        std::shared_ptr<const std::string> save_preview;
        room_mods::download mod_download;
        void service();
        bool reconnecting() const {
            return rejoining;
        }
        void cancel_reconnect();
        bool recovery_failed = false;
        const char *lobby_status( const fp3d_eos::member &member ) const;
        void report_preparation( const std::string &status ) const;
        bool request();
        bool enter( const std::string &choice );
        bool delete_character( const std::string &id );
        std::string error;
        character_record admitted;
        peer_view world_view;
        bool play_program();
        void draw_world() {
            if( !running_program ) {
                world_view.draw( connection );
            }
        }
        bool cancel_work() { return !admitted.id.empty() && world_view.cancel_work( connection ); }
        void suspend_local_input() { world_view.suspend_local_input( connection ); }
        void open_guest_page( action_id action ) {
            world_view.request_inventory( connection, 7, action );
        }
        join_check configure( WORLD &world, const std::function<bool()> &confirm, std::string &missing );
        const std::string &selected_save() const {
            return confirmed_save.empty() ? view().save_label : confirmed_save;
        }
        bool can_join() const {
            return ready() && !selected_save().empty() && !view().pending && !waiting;
        }
        bool ready() const {
            return !world_id.empty();
        }
        bool waiting = false;
        bool choosing = false;
        bool failed = false;
        std::vector<character_record> characters;
        std::string world_id;
        std::string draft;
    private:
        std::string confirmed_save;
        std::optional<rejoin_target> resume;
        std::deque<std::string> resume_chat;
        bool rejoining = false;
        std::chrono::steady_clock::time_point retry_at;
        std::chrono::steady_clock::time_point retry_until;
        void lost_transport();
        std::chrono::steady_clock::time_point next_resync{};
        bool resync_needed = false;
        bool retry_transport();
        void remember_room();
        bool running_program = false;
        std::map<std::string, std::string> lobby_states;
        bool entering = false;
        std::string connection;
        std::string settings;
        std::string accepted_rules;
        std::chrono::steady_clock::time_point deadline;
};
}
