#pragma once
#ifndef CATA_SRC_FP3D_AI_API_H
#define CATA_SRC_FP3D_AI_API_H

#if defined(_WIN32) && defined(TILES) && defined(ENABLE_FP3D)
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace fp3d_ai_api
{
enum context_field {
    surroundings, temperature, weather, game_time, personality, condition, activity,
    equipment, inventory, relations, history,
    // Append fields to keep the bit positions in saved settings stable.
    visible_player_equipment, visible_nearby_creatures, long_term_memory, context_count
};

struct settings {
    std::string base_url;
    std::string api_key;
    std::string model;
    bool dialogue_enabled = false;
    bool ambient_chat = true;
    bool guest_dialogue = true;
    bool player_chat = true;
    bool social_effects = true;
    bool vanilla_chatter = true;
    bool pause_during_activities = true;
    int max_npcs = 5;
    int radius = 10;
    int cooldown_turns = 30;
    int ambient_per_minute = 3;
    int context = ( 1 << visible_player_equipment ) - 1;
    std::string system_prompt;

    bool includes( context_field field ) const {
        return context & ( 1 << field );
    }
    bool configured() const;

    bool operator==( const settings &other ) const;
};

// An absent settings file yields empty settings. An unreadable file yields nullopt.
std::optional<settings> load();
bool save( const settings &config );
const settings &current();

enum class test_status {
    success, missing_fields, invalid_key, invalid_url, https_required,
    timed_out, network_error, http_error, invalid_response, disabled_in_menu_demo
};

enum class request_kind { connection_test, player_dialogue, npc_chatter };

struct token_usage {
    std::optional<int> input;
    std::optional<int> output;
    std::optional<int> total;
};

struct test_result {
    test_status status;
    unsigned http_status = 0;
    std::string content{};
    token_usage tokens{};
};

struct request_log_entry {
    std::uint64_t number = 0;
    request_kind kind = request_kind::connection_test;
    std::optional<test_status> status;
    unsigned http_status = 0;
    std::int64_t wait_ms = 0;
    token_usage tokens;
};

struct token_totals {
    std::optional<std::uint64_t> input;
    std::optional<std::uint64_t> output;
    std::optional<std::uint64_t> total;
    std::uint64_t reports = 0;
};

struct request_log {
    std::uint64_t requests = 0;
    std::uint64_t http_attempts = 0;
    std::uint64_t succeeded = 0;
    std::uint64_t failed = 0;
    std::int64_t completed_wait_ms = 0;
    std::int64_t longest_wait_ms = 0;
    token_totals tokens;
    std::vector<request_log_entry> entries;
};

// Totals cover the current game process. Entries are newest-first and include live requests.
request_log request_log_snapshot();

bool requests_allowed();

// Performs one small Chat Completions request using a fixed prompt. Call off the UI thread.
test_result test_connection( const settings &config );
test_result complete( request_kind kind, const settings &config, const std::string &system,
                      const std::string &input, int output_tokens );
}
#endif

#endif // CATA_SRC_FP3D_AI_API_H
