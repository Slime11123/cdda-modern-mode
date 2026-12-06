#pragma once
#ifndef CATA_SRC_FP3D_GPU_INSTANCE_PAGES_H
#define CATA_SRC_FP3D_GPU_INSTANCE_PAGES_H

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <map>
#include <memory>
#include <optional>
#include <type_traits>
#include <vector>

#include "fp3d_gpu_page_revision.h"

namespace fp3d_gpu
{

// Slots cover map blocks for a key. Keeping recently unseen slots avoids
// reuploading them every time the camera crosses a block edge.
template<typename Key, typename Instance>
class instance_pages
{
        static_assert( std::is_trivially_copyable_v<Instance> );

    public:
        static constexpr std::size_t page_size = 64;
        static constexpr std::size_t page_count = 512;
        static constexpr std::size_t max_extent = page_size * page_count;
        static constexpr std::size_t batch_extent = 128 * 1024;
        enum class layout { block_8, block_16, batch_ranges };

        // Dense paging leaves packed instances after the page arena. Keep
        // their GPU offsets fixed when previously unseen blocks allocate slots.
        explicit instance_pages( bool fixed_extent = false, layout tiles = layout::block_8 ) :
            fixed_extent_( fixed_extent ), slot_size_( tiles == layout::block_16 ? 256 : page_size ),
            variable_ranges_( tiles == layout::batch_ranges ) {}

        std::size_t slot_size() const { return slot_size_; }
        std::size_t capacity() const { return variable_ranges_ ? batch_extent : max_extent; }

        void begin_frame() {
            ++frame_;
            for( auto it = pages_.begin(); it != pages_.end(); ) {
                const auto &page = it->second;
                if( frame_ - page.last_used > 32 ) {
                    std::fill_n( occupied_.begin() + page.slot, page.slots, false );
                    it = pages_.erase( it );
                } else {
                    ++it;
                }
            }
        }

        template<typename Encode>
        std::optional<std::uint32_t> write( const Key &key, const std::vector<Instance> &instances,
                                            const Encode &encode ) {
            if( instances.empty() || instances.size() > ( variable_ranges_ ? capacity() : slot_size_ ) ) {
                return std::nullopt;
            }
            const std::size_t required = ( instances.size() + slot_size_ - 1 ) / slot_size_;
            auto found = pages_.find( key );
            if( found == pages_.end() || found->second.slots < required ) {
                const auto limit = capacity() / slot_size_;
                const auto first_free = [&]( std::size_t count ) -> std::optional<std::size_t> {
                    auto end = occupied_.begin() + limit;
                    auto match = std::search_n( occupied_.begin(), end, count, false );
                    if( match != end ) {
                        return static_cast<std::size_t>( match - occupied_.begin() );
                    }
                    return std::nullopt;
                };
                const std::size_t preferred = variable_ranges_ ?
                                              std::min( limit, required + std::max<std::size_t>( 1, required / 4 ) ) :
                                              required;
                const auto can_grow = [&]( const entry &page, std::size_t count ) {
                    return count <= limit - page.slot &&
                           std::none_of( occupied_.begin() + page.slot + page.slots,
                                        occupied_.begin() + page.slot + count, []( bool used ) { return used; } );
                };
                if( found != pages_.end() && can_grow( found->second, required ) ) {
                    auto &page = found->second;
                    page.slots = can_grow( page, preferred ) ? preferred : required;
                } else {
                    auto slots = preferred;
                    auto first = first_free( slots );
                    if( !first && slots != required ) {
                        slots = required;
                        first = first_free( slots );
                    }
                    if( !first ) {
                        return std::nullopt;
                    }
                    if( found != pages_.end() ) {
                        std::fill_n( occupied_.begin() + found->second.slot, found->second.slots, false );
                        found->second = { *first, slots, frame_ };
                    } else {
                        found = pages_.emplace( key, entry{ *first, slots, frame_ } ).first;
                    }
                }
                const auto &page = found->second;
                std::fill_n( occupied_.begin() + page.slot, page.slots, true );
                const auto end = fixed_extent_ ? capacity() : ( page.slot + page.slots ) * slot_size_;
                if( end > data_->size() ) {
                    writable_data().resize( end );
                    page_stamps_.resize( end / page_size );
                }
            }
            auto &page = found->second;
            page.last_used = frame_;
            const auto first = static_cast<std::uint32_t>( page.slot * slot_size_ );
            for( std::size_t i = 0; i < instances.size(); ++i ) {
                const Instance encoded = encode( instances[i] );
                if( std::memcmp( &(*data_)[first + i], &encoded, sizeof( Instance ) ) != 0 ) {
                    std::memcpy( &writable_data()[first + i], &encoded, sizeof( Instance ) );
                    page_stamps_[( first + i ) / page_size] = next_stamp_;
                }
            }
            return first;
        }

        const std::vector<Instance> &data() const {
            return *data_;
        }

        std::shared_ptr<const std::vector<Instance>> snapshot() const {
            return data_;
        }

        std::shared_ptr<const instance_page_revision> snapshot_revision() {
            if( !revision_ ) {
                revision_ = std::make_shared<instance_page_revision>( instance_page_revision{
                    arena_, page_stamps_
                } );
                ++next_stamp_;
            }
            return revision_;
        }

        void clear() {
            pages_.clear();
            occupied_.fill( false );
            data_ = std::make_shared<std::vector<Instance>>();
            arena_ = std::make_shared<char>();
            page_stamps_.clear();
            next_stamp_ = 1;
            revision_.reset();
        }

    private:
        std::vector<Instance> &writable_data() {
            revision_.reset();
            if( !data_.unique() ) {
                data_ = std::make_shared<std::vector<Instance>>( *data_ );
            }
            return *data_;
        }

        struct entry {
            std::size_t slot;
            std::size_t slots;
            std::uint64_t last_used;
        };
        std::map<Key, entry> pages_;
        std::array<bool, batch_extent / page_size> occupied_{};
        std::shared_ptr<std::vector<Instance>> data_ = std::make_shared<std::vector<Instance>>();
        std::shared_ptr<const void> arena_ = std::make_shared<char>();
        std::vector<std::uint64_t> page_stamps_;
        std::uint64_t next_stamp_ = 1;
        std::shared_ptr<const instance_page_revision> revision_;
        std::uint64_t frame_ = 0;
        const bool fixed_extent_;
        const std::size_t slot_size_;
        const bool variable_ranges_;
};
} // namespace fp3d_gpu

#endif // CATA_SRC_FP3D_GPU_INSTANCE_PAGES_H
