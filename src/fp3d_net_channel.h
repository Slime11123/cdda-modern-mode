#pragma once
#include <array>
#include <chrono>
#include <bitset>
#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <string_view>

namespace fp3d_net
{
// Total seats including the host. Shared by both providers and all player streams.
constexpr unsigned max_members = 10;

// Explicit protocol IDs. The underlying provider must authenticate and order packets.
enum class kind : std::uint8_t {
    ping = 1, pong = 2, ready = 3, characters_request = 4, characters = 5,
    create = 6, resume = 7, command = 8, chat = 9, snapshot = 10, delta = 11,
    poses = 12, resync = 13, interact = 14, inventory = 15, roster = 16, creatures = 17, movement_sample = 18,
    save_preview = 19, mod_request = 20, mod_reply = 21
};

struct message {
    kind type;
    std::string payload;
};

struct traffic {
    std::uint64_t sent = 0;
    std::uint64_t received = 0;
    size_t tcp_pending = 0;
    bool hybrid = false;
    int udp_rtt = -1;
    int reliable_rtt = -1;
    bool prefer_reliable = false;
    double jitter = 0;
    double loss = 0;
    int sync_hz = 0;
    std::uint64_t udp_bytes = 0;
    std::uint64_t wire_bytes = 0;
    enum class fallback { none, disabled, unavailable, probing, timeout, dns };
    fallback reason = fallback::none;
    int up_bps = 0;
    int down_bps = 0;
    int late = 0;
    int probes = 0;
    int datagrams = 0;
    int missing = 0;
    std::optional<bool> eos_relayed;
    int tcp_rtt = -1;
    int pump_gap_ms = 0;
    std::optional<std::uint32_t> tcp_retransmitted;
    std::uint32_t tcp_timeouts = 0;
};

class channel
{
    public:
        using clock = std::chrono::steady_clock;
        static constexpr size_t fragment_bytes = 896;
        static constexpr size_t poses_payload_limit = 160 * 1024;
        static constexpr size_t max_bytes = 2 * 1024 * 1024;
        bool enqueue( kind type, const std::string &data );
        // Bounded immediate write, respecting both order and bulk progress.
        int prompt_fragments() const;
        std::string next_packet();
        bool accept( std::string_view packet );
        std::optional<message> receive( bool command_only = false );
        bool has_received() const {
            return !received.empty();
        }
        bool heartbeat();
        // Optional provider diagnostics. These never advance ordered delivery,
        // refresh the heartbeat timeout or deliver gameplay commands.
        static std::string probe( std::uint32_t sequence, bool report );
        void record_probe( std::string_view bytes );
        const traffic &statistics() const {
            return stats;
        }
        size_t queued_bytes() const {
            return queued;
        }
        std::uint32_t last_pong() const {
            return latency < 0 ? 0 : ping_id - ( waiting_pong ? 1 : 0 );
        }
        int latency_ms() const {
            return latency;
        }
    private:
        struct transfer {
            kind type = kind::ping;
            std::uint32_t original = 0;
            std::uint32_t size = 0;
            std::uint32_t offset = 0;
            std::string bytes;
        };
        std::array<std::deque<transfer>, 2> sending;
        std::array<transfer, 2> incoming;
        std::deque<message> received;
        size_t queued = 0;
        size_t buffered = 0;
        unsigned urgent_run = 0;
        std::uint32_t tx = 0;
        std::uint32_t rx = 0;
        clock::time_point last_seen = clock::now();
        clock::time_point last_ping = last_seen;
        std::uint32_t ping_id = 0;
        int latency = -1;
        traffic stats;
        clock::time_point sampled = last_seen;
        std::uint64_t previous_sent = 0;
        std::uint64_t previous_received = 0;
        std::array<bool, 32> delayed{};
        size_t sample_index = 0;
        bool waiting_pong = false;
        std::uint32_t highest_probe = 0;
        std::bitset<68> probe_window;
};
}
