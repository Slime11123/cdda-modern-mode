#pragma once
#ifndef CATA_SRC_FP3D_UPLOAD_BUDGET_H
#define CATA_SRC_FP3D_UPLOAD_BUDGET_H

#include <algorithm>
#include <cstdint>

namespace fp3d_gpu
{
// Only immutable, unpublished player assets can span several frames.
// Visible scene buffers must always correspond to the current draw commands.
class upload_budget
{
    public:
        enum class priority { preload, preview, live };

        std::uint32_t bytes( priority request ) const {
            const std::uint32_t limit = request == priority::live ? 8 * mib :
                                        request == priority::preview ? 4 * mib : 2 * mib;
            const double target_ms = request == priority::live ? 1.5 :
                                     request == priority::preview ? 1.0 : 0.5;
            const double estimate = target_ms * mib / ms_per_mib;
            return static_cast<std::uint32_t>( std::clamp( estimate, double( minimum ), double( limit ) ) )
                   & ~std::uint32_t( 255 );
        }

        void observe( std::uint32_t transferred, double cpu_ms ) {
            // Ignore tiny tails dominated by fixed command submission costs.
            if( transferred < minimum || !( cpu_ms > 0 ) ) {
                return;
            }
            const double sample = std::clamp( cpu_ms * mib / transferred, 0.05, 16.0 );
            // Respond quickly to stalls, recover slowly after contention.
            ms_per_mib += ( sample - ms_per_mib ) * ( sample > ms_per_mib ? 0.5 : 0.125 );
        }

        static std::uint32_t rows( std::uint32_t row_bytes, std::uint32_t remaining,
                                   std::uint32_t capacity, std::uint32_t budget ) {
            if( !row_bytes || capacity < row_bytes ) {
                return 0;
            }
            const auto available = std::min( capacity, std::max( row_bytes, budget ) );
            return std::min( remaining, available / row_bytes );
        }

    private:
        static constexpr std::uint32_t mib = 1024 * 1024;
        static constexpr std::uint32_t minimum = mib / 4;
        double ms_per_mib = 0.5;
};
} // namespace fp3d_gpu
#endif
