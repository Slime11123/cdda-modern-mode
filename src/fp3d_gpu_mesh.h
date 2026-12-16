#pragma once
#ifndef CATA_SRC_FP3D_GPU_MESH_H
#define CATA_SRC_FP3D_GPU_MESH_H

#include "fp3d_draw_probe.h"
#include "fp3d_geometry.h"
#include "fp3d_gpu_buffer.h"
#include "fp3d_iris_tangents.h"
#include <type_traits>

namespace fp3d_gpu
{
// Immutable indexed mesh upload. The caller owns the scene's material/pipeline
// and in-flight lifetime. No legacy graphics API is involved.
class indexed_mesh
{
    public:
        indexed_mesh() = default;
        indexed_mesh( const indexed_mesh & ) = delete;
        indexed_mesh &operator=( const indexed_mesh & ) = delete;

        bool initialize( SDL_GPUDevice *device, const fp3d_geometry::mesh &mesh,
                         bool include_tangents = false ) {
            if( count_ ) {
                return SDL_SetError( "FP3D indexed mesh already initialized" );
            }
            return stage( device, mesh, false, include_tangents );
        }

        // The pipeline declares the input layout for this vertex stream.
        template<typename Vertex>
        bool initialize( SDL_GPUDevice *device, const std::vector<Vertex> &vertices,
                         const std::vector<std::uint32_t> &indices, Uint32 vertex_usage = 0 ) {
            static_assert( std::is_trivially_copyable_v<Vertex> );
            if( count_ ) {
                return SDL_SetError( "FP3D indexed mesh already initialized" );
            }
            return stage_vertices( device, vertices.data(), vertices.size(), sizeof( Vertex ), indices, false,
                                   vertex_usage );
        }

        template<typename Vertex>
        bool initialize_batched( SDL_GPUDevice *device, const std::vector<Vertex> &vertices,
                                 const std::vector<std::uint32_t> &indices, Uint32 vertex_usage,
                                 Uint32 transfer_limit ) {
            static_assert( std::is_trivially_copyable_v<Vertex> );
            if( count_ || vertices.empty() || indices.empty() || indices.size() % 3 != 0 ||
                vertices.size() > SDL_MAX_UINT32 / sizeof( Vertex ) ||
                indices.size() > SDL_MAX_UINT32 / sizeof( std::uint32_t ) ) {
                return SDL_SetError( "Invalid FP3D batched mesh" );
            }
            vertex_bytes_ = static_cast<Uint32>( vertices.size() * sizeof( Vertex ) );
            vertex_stride_ = sizeof( Vertex );
            count_ = static_cast<Uint32>( indices.size() );
            return vertices_.initialize( device, vertex_bytes_, SDL_GPU_BUFFERUSAGE_VERTEX | vertex_usage,
                                         transfer_limit ) && indices_.initialize( device,
                                         count_ * sizeof( std::uint32_t ), SDL_GPU_BUFFERUSAGE_INDEX, transfer_limit );
        }

        // Map a single slice before beginning the copy pass. The immutable source spans outlive the upload.
        bool stage_batched( const void *vertices, const std::uint32_t *indices,
                            Uint32 budget = SDL_MAX_UINT32 ) {
            if( uploaded_ || !count_ || batch_size_ ) {
                return SDL_SetError( "Invalid FP3D mesh upload slice" );
            }
            const bool vertex = vertex_uploaded_ < vertex_bytes_;
            auto &buffer = vertex ? vertices_ : indices_;
            const auto offset = vertex ? vertex_uploaded_ : indices_uploaded_;
            const auto *source = static_cast<const Uint8 *>( vertex ? vertices : static_cast<const void *>( indices ) );
            batch_size_ = std::min( { buffer.transfer_capacity(), buffer.capacity() - offset, budget & ~3u } );
            return buffer.stage( source + offset, batch_size_, true );
        }

        Uint32 staged_batch_bytes() const {
            return batch_size_;
        }

        bool record_batched( SDL_GPUCopyPass *pass ) {
            const bool vertex = vertex_uploaded_ < vertex_bytes_;
            auto &offset = vertex ? vertex_uploaded_ : indices_uploaded_;
            if( !batch_size_ || !( vertex ? vertices_ : indices_ ).record( pass, offset ) ) {
                return false;
            }
            offset += std::exchange( batch_size_, 0 );
            uploaded_ = indices_uploaded_ == indices_.capacity();
            return true;
        }

        // A slot must retire its previous GPU use before staging another mesh.
        bool stage( SDL_GPUDevice *device, const fp3d_geometry::mesh &mesh, bool retain = false,
                    bool include_tangents = false ) {
            if( !stage_vertices( device, mesh.vertices.data(), mesh.vertices.size(),
                                sizeof( fp3d_geometry::vertex ), mesh.indices, retain,
                                SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ ) ) {
                return false;
            }
            // Retained uploads borrow their CPU source until commit(), not
            // just until stage() returns. Keep generated tangents owned by
            // this mesh until the delta has been committed or discarded.
            pending_tangents_.clear();
            if( include_tangents ) {
                pending_tangents_ = fp3d_iris::packed_mesh_tangents( mesh );
                if( pending_tangents_.size() > SDL_MAX_UINT32 / sizeof( Uint32 ) ) {
                    reset();
                    return SDL_SetError( "FP3D tangent stream exceeds GPU buffer limit" );
                }
                const auto bytes = static_cast<Uint32>( pending_tangents_.size() * sizeof( Uint32 ) );
                if( !tangents_.reserve( device, bytes, SDL_GPU_BUFFERUSAGE_VERTEX ) ||
                    !( retain ? tangents_.stage_trimmed( pending_tangents_.data(), bytes ) :
                       tangents_.stage( pending_tangents_.data(), bytes ) ) ) {
                    reset();
                    return false;
                }
                has_tangents_ = true;
                if( !retain ) {
                    pending_tangents_.clear();
                }
            }
            return true;
        }

    private:
        bool stage_vertices( SDL_GPUDevice *device, const void *vertices, size_t vertex_count,
                             size_t stride, const std::vector<std::uint32_t> &indices, bool retain,
                             Uint32 vertex_usage = 0 ) {
            count_ = 0;
            uploaded_ = false;
            vertex_uploaded_ = indices_uploaded_ = batch_size_ = 0;
            retained_ = retain;
            has_tangents_ = false;
            if( !vertex_count || indices.empty() || indices.size() % 3 != 0 ||
                vertex_count > SDL_MAX_UINT32 / stride ||
                indices.size() > SDL_MAX_UINT32 / sizeof( std::uint32_t ) ) {
                return SDL_SetError( "Invalid FP3D indexed mesh" );
            }
            for( const auto index : indices ) {
                if( index >= vertex_count ) {
                    return SDL_SetError( "FP3D vertex index out of range" );
                }
            }
            const Uint32 vb = static_cast<Uint32>( vertex_count * stride );
            const Uint32 ib = static_cast<Uint32>( indices.size() * sizeof( std::uint32_t ) );
            if( !vertices_.reserve( device, vb, SDL_GPU_BUFFERUSAGE_VERTEX | vertex_usage ) ||
                !indices_.reserve( device, ib, SDL_GPU_BUFFERUSAGE_INDEX | SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ ) ||
                !( retain ? vertices_.stage_trimmed( vertices, vb ) : vertices_.stage( vertices, vb ) ) ||
                !( retain ? indices_.stage_trimmed( indices.data(), ib ) :
                   indices_.stage( indices.data(), ib ) ) ) {
                reset();
                return false;
            }
            count_ = static_cast<Uint32>( indices.size() );
            vertex_bytes_ = vb;
            vertex_stride_ = stride;
            return true;
        }

    public:
        // The copy pass and later render pass must be on ordered GPU commands.
        bool record( SDL_GPUCopyPass *pass ) {
            if( !count_ || uploaded_ || !pass ) {
                return SDL_SetError( "Invalid FP3D mesh copy" );
            }
            if( !( retained_ ? vertices_.record_delta( pass ) && indices_.record_delta( pass ) :
                   vertices_.record( pass ) && indices_.record( pass ) ) ) {
                return false;
            }
            if( has_tangents_ && !( retained_ ? tangents_.record_delta( pass ) : tangents_.record( pass ) ) ) {
                return false;
            }
            uploaded_ = true;
            return true;
        }
        void commit() {
            if( retained_ ) {
                vertices_.commit_delta();
                indices_.commit_delta();
                if( has_tangents_ ) {
                    tangents_.commit_delta();
                }
            }
            pending_tangents_.clear();
        }

        bool draw( SDL_GPURenderPass *pass, Uint32 instance_count = 1,
                   Uint32 first_instance = 0 ) const {
            return draw_range( pass, 0, count_, instance_count, first_instance );
        }

        bool ready() const {
            return uploaded_ && count_ != 0;
        }

        Uint32 index_count() const {
            return count_;
        }

        SDL_GPUBuffer *vertex_buffer() const {
            return vertices_.get();
        }
        SDL_GPUBuffer *index_buffer() const {
            return indices_.get();
        }
        SDL_GPUBuffer *tangent_buffer() const {
            return has_tangents_ ? tangents_.get() : nullptr;
        }
        Uint32 native_vertex_bytes() const {
            return vertex_stride_ == sizeof( fp3d_geometry::vertex ) ? vertex_bytes_ : 0;
        }

        bool can_draw_range( Uint32 first, Uint32 count, Uint32 instances ) const {
            return ready() && count && instances && first <= count_ && count <= count_ - first;
        }

        bool draw_range( SDL_GPURenderPass *pass, Uint32 first_index, Uint32 index_count,
                         Uint32 instance_count, Uint32 first_instance,
                         SDL_GPUBuffer *vertex_override = nullptr ) const {
            if( !pass || !can_draw_range( first_index, index_count, instance_count ) ) {
                return SDL_SetError( "FP3D mesh not ready for indexed draw" );
            }
            bind_buffers( pass, vertex_override );
            fp3d_regression::draw_probe::direct();
            SDL_DrawGPUIndexedPrimitives( pass, index_count, instance_count, first_index, 0,
                                          first_instance );
            return true;
        }

        bool draw_indirect( SDL_GPURenderPass *pass, SDL_GPUBuffer *commands,
                            Uint32 command_count, Uint32 byte_offset = 0,
                            SDL_GPUBuffer *vertex_override = nullptr ) const {
            if( !pass || !uploaded_ || !commands || !command_count ) {
                return SDL_SetError( "FP3D mesh not ready for indirect draw" );
            }
            bind_buffers( pass, vertex_override );
            fp3d_regression::draw_probe::indirect( command_count );
            SDL_DrawGPUIndexedPrimitivesIndirect( pass, commands, byte_offset, command_count );
            return true;
        }

        std::uint64_t buffer_capacity() const {
            return std::uint64_t( vertices_.capacity() ) + indices_.capacity() + tangents_.capacity();
        }

        std::uint64_t release_immutable_transfers() {
            return std::uint64_t( vertices_.release_transfer() ) + indices_.release_transfer() +
                   tangents_.release_transfer();
        }

        std::uint64_t delta_bytes() const {
            return std::uint64_t( vertices_.delta_bytes() ) + indices_.delta_bytes() +
                   ( has_tangents_ ? tangents_.delta_bytes() : 0 );
        }

        size_t delta_copy_count() const {
            return vertices_.delta_copy_count() + indices_.delta_copy_count() +
                   ( has_tangents_ ? tangents_.delta_copy_count() : 0 );
        }

        // Retire GPU use before reset; destruction is subject to same lifetime.
        void reset() {
            vertices_.reset();
            indices_.reset();
            tangents_.reset();
            pending_tangents_.clear();
            count_ = 0;
            uploaded_ = false;
            vertex_uploaded_ = indices_uploaded_ = batch_size_ = 0;
            has_tangents_ = false;
        }

    private:
        void bind_buffers( SDL_GPURenderPass *pass, SDL_GPUBuffer *vertex_override = nullptr ) const {
            SDL_GPUBufferBinding vertex_binding{};
            vertex_binding.buffer = vertex_override ? vertex_override : vertices_.get();
            SDL_GPUBufferBinding index_binding{};
            index_binding.buffer = indices_.get();
            SDL_BindGPUVertexBuffers( pass, 0, &vertex_binding, 1 );
            SDL_BindGPUIndexBuffer( pass, &index_binding, SDL_GPU_INDEXELEMENTSIZE_32BIT );
        }

        upload_buffer vertices_;
        upload_buffer indices_;
        upload_buffer tangents_;
        std::vector<Uint32> pending_tangents_;
        Uint32 count_ = 0;
        Uint32 vertex_bytes_ = 0;
        Uint32 vertex_uploaded_ = 0;
        Uint32 indices_uploaded_ = 0;
        Uint32 batch_size_ = 0;
        size_t vertex_stride_ = 0;
        bool uploaded_ = false;
        bool retained_ = false;
        bool has_tangents_ = false;
};

// Borrow the uploaded GPU mesh and its optional instance stream for a draw.
struct indexed_draw {
    const indexed_mesh *mesh;
    Uint32 first_index;
    Uint32 index_count;
    Uint32 first_instance;
    Uint32 instance_count;
    SDL_GPUBuffer *instances;
    SDL_GPUBuffer *instance_light = nullptr;
    SDL_GPUBuffer *vertex_override = nullptr;
    Uint32 vertex_override_bytes = 0;
    SDL_GPUBuffer *tangent_override = nullptr;
    bool use_tangents = false;
    Uint32 indirect_index = SDL_MAX_UINT32;
    bool compute_readable_geometry = false;

    indexed_draw( const indexed_mesh *mesh, Uint32 first_index, Uint32 index_count,
                  Uint32 first_instance, Uint32 instance_count, SDL_GPUBuffer *instances ) :
        mesh( mesh ), first_index( first_index ), index_count( index_count ),
        first_instance( first_instance ), instance_count( instance_count ), instances( instances ) {}

    indexed_draw( const indexed_mesh *mesh ) : indexed_draw( mesh, 0, mesh ? mesh->index_count() : 0,
                0, 1, nullptr ) {}

    bool ready() const {
        return mesh && mesh->can_draw_range( first_index, index_count, instance_count );
    }

    SDL_GPUBuffer *vertex_buffer() const {
        return vertex_override ? vertex_override : mesh->vertex_buffer();
    }

    Uint32 native_vertex_bytes() const {
        return vertex_override ? vertex_override_bytes : mesh->native_vertex_bytes();
    }

    bool record( SDL_GPURenderPass *pass ) const {
        if( !bind_instance_streams( pass ) ) {
            return false;
        }
        return mesh->draw_range( pass, first_index, index_count, instance_count, first_instance, vertex_override );
    }

    bool record_indirect( SDL_GPURenderPass *pass, SDL_GPUBuffer *commands, Uint32 count ) const {
        return bind_instance_streams( pass ) && mesh->draw_indirect( pass, commands, count,
                indirect_index * sizeof( SDL_GPUIndexedIndirectDrawCommand ), vertex_override );
    }

    bool shares_bindings( const indexed_draw &other ) const {
        return mesh == other.mesh && instances == other.instances &&
               instance_light == other.instance_light && use_tangents == other.use_tangents &&
               vertex_override == other.vertex_override && tangent_override == other.tangent_override;
    }

    private:
        bool bind_instance_streams( SDL_GPURenderPass *pass ) const {
            if( !pass || !ready() ) {
            return SDL_SetError( "FP3D indexed draw is not ready" );
            }
            if( instances ) {
                const SDL_GPUBufferBinding binding{ instances, 0 };
                SDL_BindGPUVertexBuffers( pass, 1, &binding, 1 );
            }
            if( instance_light ) {
                const SDL_GPUBufferBinding binding{ instance_light, 0 };
                SDL_BindGPUVertexBuffers( pass, 2, &binding, 1 );
            }
            if( use_tangents ) {
                auto *tangent = tangent_override ? tangent_override : mesh->tangent_buffer();
                if( !tangent ) {
                    return SDL_SetError( "Missing Iris mesh tangent buffer" );
                }
                const SDL_GPUBufferBinding binding{ tangent, 0 };
                SDL_BindGPUVertexBuffers( pass, instance_light ? 3 : 2, &binding, 1 );
            }
            return true;
        }
};
} // namespace fp3d_gpu
#endif // CATA_SRC_FP3D_GPU_MESH_H
