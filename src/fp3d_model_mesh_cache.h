#pragma once
#ifndef CATA_SRC_FP3D_MODEL_MESH_CACHE_H
#define CATA_SRC_FP3D_MODEL_MESH_CACHE_H

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <utility>
#include <tuple>
#include "fp3d_geometry.h"

namespace fp3d_geometry
{
// Local-space meshes are reusable even when their world position, visibility,
// tint or instance count changes. The caller owns those per-frame decisions.
template<typename Key>
class model_mesh_cache
{
    public:
        void set_atlas_layout( unsigned revision, std::size_t slots ) {
            const auto next = std::make_pair( revision, slots );
            if( layout_ != next ) {
                clear();
                layout_ = next;
            }
        }

        template<typename Build>
        void append( const Key &key, mesh &output, const Build &build ) {
            auto found = meshes_.find( key );
            if( found == meshes_.end() ) {
                mesh generated;
                build( generated );
                const std::size_t bytes = generated.vertices.capacity() * sizeof( vertex ) +
                                          generated.indices.capacity() * sizeof( std::uint32_t );
                if( bytes > byte_limit ) {
                    append_mesh( output, generated );
                    return;
                }
                if( bytes > byte_limit - bytes_ || meshes_.size() >= model_limit ) {
                    trim( bytes );
                }
                found = meshes_.emplace( key, entry{ std::move( generated ), bytes, 0 } ).first;
                bytes_ += bytes;
            }
            found->second.last_use = ++use_;
            append_mesh( output, found->second.data );
        }

    private:
        static void append_mesh( mesh &output, const mesh &source ) {
            const auto base = static_cast<std::uint32_t>( output.vertices.size() );
            output.vertices.insert( output.vertices.end(), source.vertices.begin(), source.vertices.end() );
            for( const std::uint32_t index : source.indices ) {
                output.indices.push_back( base + index );
            }
        }

        void clear() {
            meshes_.clear();
            bytes_ = 0;
        }

        struct entry {
            mesh data;
            std::size_t bytes;
            std::uint64_t last_use;
        };
        using meshes_type = std::map<Key, entry>;

        void trim( std::size_t incoming ) {
            // Keep the hot meshes when a city exceeds the cache budget.
            // Trim in batches so a stream of new models does not sort per insertion.
            std::vector<typename meshes_type::iterator> oldest;
            oldest.reserve( meshes_.size() );
            for( auto it = meshes_.begin(); it != meshes_.end(); ++it ) {
                oldest.push_back( it );
            }
            std::sort( oldest.begin(), oldest.end(), []( auto left, auto right ) {
                return left->second.last_use < right->second.last_use;
            } );
            const std::size_t byte_target = std::min( byte_limit * 3 / 4, byte_limit - incoming );
            for( auto it : oldest ) {
                if( bytes_ <= byte_target && meshes_.size() <= model_limit * 3 / 4 ) {
                    break;
                }
                bytes_ -= it->second.bytes;
                meshes_.erase( it );
            }
        }
        static constexpr std::size_t byte_limit = 32 * 1024 * 1024;
        static constexpr std::size_t model_limit = 2048;
        std::pair<unsigned, std::size_t> layout_{};
        meshes_type meshes_;
        std::size_t bytes_ = 0;
        std::uint64_t use_ = 0;
};
struct model_range {
    std::uint32_t first;
    std::uint32_t count;
};

// Append-only offsets keep an uploaded palette valid as visibility changes.
// A previous frame may still hold the old contents during atlas changes.
template<typename Key>
class resident_model_meshes
{
    public:
        void set_atlas_layout( unsigned revision, std::size_t slots, bool shader_pack = false ) {
            const auto next = std::make_tuple( revision, slots, shader_pack );
            if( layout_ != next ) {
                ranges_.clear();
                rejected_.clear();
                geometry_.reset();
                layout_ = next;
            }
        }

        template<typename Build>
        std::optional<model_range> retain( const Key &key, const Build &build,
                                           std::optional<mesh> *overflow = nullptr ) {
            if( overflow ) {
                overflow->reset();
            }
            const auto found = ranges_.find( key );
            if( found != ranges_.end() ) {
                return found->second;
            }
            const bool shader_pack = std::get<2>( layout_ );
            const auto model_budget = shader_pack ? shader_model_limit : model_limit;
            if( ranges_.size() >= model_budget ||
                rejected_.count( key ) ) {
                return std::nullopt;
            }
            mesh model;
            build( model );
            const std::size_t bytes = storage( model ) + ( geometry_ ? storage( *geometry_ ) : 0 );
            if( bytes > ( shader_pack ? shader_byte_limit : byte_limit ) ) {
                // The atlas is append-only. A mesh that does not fit cannot
                // become resident before the next atlas revision.
                if( overflow ) {
                    overflow->emplace( std::move( model ) );
                }
                if( rejected_.size() < model_budget ) {
                    rejected_.insert( key );
                }
                return std::nullopt;
            }
            if( !geometry_ ) {
                geometry_ = std::make_shared<mesh>();
            } else if( !geometry_.unique() ) {
                geometry_ = std::make_shared<mesh>( *geometry_ );
            }
            const auto base = static_cast<std::uint32_t>( geometry_->vertices.size() );
            const model_range range{ static_cast<std::uint32_t>( geometry_->indices.size() ),
                                     static_cast<std::uint32_t>( model.indices.size() ) };
            geometry_->vertices.insert( geometry_->vertices.end(), model.vertices.begin(), model.vertices.end() );
            for( const std::uint32_t index : model.indices ) {
                geometry_->indices.push_back( base + index );
            }
            ranges_.emplace( key, range );
            return range;
        }

        std::shared_ptr<const mesh> geometry() const {
            return geometry_;
        }

    private:
        static std::size_t storage( const mesh &m ) {
            return m.vertices.size() * sizeof( vertex ) + m.indices.size() * sizeof( std::uint32_t );
        }

        static constexpr std::size_t byte_limit = 4 * 1024 * 1024;
        static constexpr std::size_t model_limit = 512;
        // World shader passes often reuse a large palette of plant meshes.
        // Bound that palette separately; the ordinary renderer keeps its limit.
        static constexpr std::size_t shader_byte_limit = 16 * 1024 * 1024;
        static constexpr std::size_t shader_model_limit = 1024;
        std::tuple<unsigned, std::size_t, bool> layout_{};
        std::map<Key, model_range> ranges_;
        std::set<Key> rejected_;
        std::shared_ptr<mesh> geometry_;
};
} // namespace fp3d_geometry

#endif // CATA_SRC_FP3D_MODEL_MESH_CACHE_H
