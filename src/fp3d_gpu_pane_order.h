#pragma once
#ifndef CATA_SRC_FP3D_GPU_PANE_ORDER_H
#define CATA_SRC_FP3D_GPU_PANE_ORDER_H

#include <algorithm>
#include <cstddef>
#include <numeric>
#include <vector>

namespace fp3d_gpu
{
// An old permutation is safe to reuse if every adjacent pair is still
// correctly ordered by the CURRENT keys, including stable ties. This works
// even if objects entered/left the view or a new snapshot reused an ordinal.
class pane_order
{
    public:
        template<typename Key>
        bool update( std::size_t size, const Key &key ) {
            const auto less = [&]( std::size_t left, std::size_t right ) {
                const auto a = key( left );
                const auto b = key( right );
                if( a != b ) {
                    return a < b;
                }
                return left < right;
            };
            if( order_.size() == size && std::is_sorted( order_.begin(), order_.end(), less ) ) {
                return true;
            }
            if( order_.size() != size ) {
                order_.resize( size );
                std::iota( order_.begin(), order_.end(), std::size_t{ 0 } );
            }
            std::sort( order_.begin(), order_.end(), less );
            return false;
        }

        const std::vector<std::size_t> &ordinals() const {
            return order_;
        }

    private:
        std::vector<std::size_t> order_;
};
} // namespace fp3d_gpu

#endif // CATA_SRC_FP3D_GPU_PANE_ORDER_H
