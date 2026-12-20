#pragma once
#ifndef CATA_SRC_FP3D_GUEST_DIARY_H
#define CATA_SRC_FP3D_GUEST_DIARY_H
#if defined(TILES) && defined(ENABLE_FP3D)

#include <chrono>
#include <cstdint>
#include <string>

namespace fp3d_multiplayer
{
struct inventory_snapshot;

// Export is initiated by a local click. The peer supplies diary pages, never a path.
class guest_diary_export
{
    public:
        using clock = std::chrono::steady_clock;
        void start( const inventory_snapshot &panel, clock::time_point now );
        void update( inventory_snapshot &panel, clock::time_point now );
        bool active() const {
            return count > 0;
        }
        int page = 0;
        int count = 0;
        std::string status;
        std::string saved_path;
    private:
        std::uint64_t version = 0;
        std::uint64_t sequence = 0;
        clock::time_point next{};
        std::string contents;
        void finish();
};
} // namespace fp3d_multiplayer
#endif
#endif // CATA_SRC_FP3D_GUEST_DIARY_H
