#pragma once
#ifndef CATA_SRC_FP3D_IRIS_STORAGE_BUFFERS_H
#define CATA_SRC_FP3D_IRIS_STORAGE_BUFFERS_H

#include <cmath>
#include <limits>
#include <map>
#include <memory>
#include <string>
#include <string_view>

#include "fp3d_iris_properties.h"
#include "sdl_wrappers.h"

namespace fp3d_iris
{
struct storage_buffer_requirement {
    unsigned minimum_size = 0;
    SDL_GPUBufferUsageFlags usage = 0;
};

struct storage_buffer_resource {
    std::shared_ptr<SDL_GPUBuffer> buffer;
    Uint32 size;
};

inline std::shared_ptr<SDL_GPUBuffer> create_storage_buffer( SDL_GPUCommandBuffer *command,
        SDL_GPUDevice *device, Uint32 size, SDL_GPUBufferUsageFlags usage, std::string_view initializer )
{
    const SDL_GPUBufferCreateInfo description{ usage, size, 0 };
    std::shared_ptr<SDL_GPUBuffer> buffer( SDL_CreateGPUBuffer( device, &description ),
    [device]( SDL_GPUBuffer *object ) {
        if( object ) {
            SDL_ReleaseGPUBuffer( device, object );
        }
    } );
    if( !buffer ) {
        return {};
    }
    const SDL_GPUTransferBufferCreateInfo info{ SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, size, 0 };
    const auto release = [device]( SDL_GPUTransferBuffer *transfer ) {
        SDL_ReleaseGPUTransferBuffer( device, transfer );
    };
    std::unique_ptr<SDL_GPUTransferBuffer, decltype( release )> transfer(
        SDL_CreateGPUTransferBuffer( device, &info ), release );
    auto *bytes = transfer ? SDL_MapGPUTransferBuffer( device, transfer.get(), false ) : nullptr;
    if( !bytes ) {
        return {};
    }
    SDL_memset( bytes, 0, size );
    if( !initializer.empty() ) {
        SDL_memcpy( bytes, initializer.data(), initializer.size() );
    }
    SDL_UnmapGPUTransferBuffer( device, transfer.get() );
    auto *copy = SDL_BeginGPUCopyPass( command );
    if( !copy ) {
        return {};
    }
    const SDL_GPUTransferBufferLocation source{ transfer.get(), 0 };
    const SDL_GPUBufferRegion destination{ buffer.get(), 0, size };
    SDL_UploadToGPUBuffer( copy, &source, &destination, false );
    SDL_EndGPUCopyPass( copy );
    return buffer;
}

inline bool prepare_storage_buffers( SDL_GPUCommandBuffer *command, SDL_GPUDevice *device, Uint32 width,
                                    Uint32 height, const pack_properties &properties,
                                    const std::map<unsigned, storage_buffer_requirement> &requirements,
                                    const std::map<unsigned, std::string> &initializers,
                                    const std::map<unsigned, storage_buffer_resource> *previous,
                                    std::map<unsigned, storage_buffer_resource> &result )
{
    result.clear();
    for( const auto &[index, requirement] : requirements ) {
        const auto &property = properties.storage_buffers.at( index );
        double bytes = property.bytes;
        if( const auto &scale = property.scale ) {
            bytes *= std::floor( width * ( *scale )[0] ) * std::floor( height * ( *scale )[1] );
        }
        if( !std::isfinite( bytes ) || bytes < 4 || bytes < requirement.minimum_size ||
            bytes > std::numeric_limits<Uint32>::max() || std::fmod( bytes, 4.0 ) != 0 ) {
            return SDL_SetError( "Iris SSBO bufferObject.%u has an invalid size for SDL3 GPU or the shader layout", index );
        }
        const auto size = static_cast<Uint32>( bytes );
        if( previous ) {
            const auto existing = previous->find( index );
            if( existing != previous->end() && existing->second.size == size ) {
                result.emplace( index, existing->second );
                continue;
            }
        }
        const auto data = initializers.find( index );
        const std::string_view initializer = data == initializers.end() ? std::string_view{} : data->second;
        if( initializer.size() > size ) {
            return SDL_SetError( "Iris SSBO initializer exceeds bufferObject.%u", index );
        }
        auto buffer = create_storage_buffer( command, device, size, requirement.usage, initializer );
        if( !buffer ) {
            const std::string error = SDL_GetError();
            return SDL_SetError( "Iris SSBO bufferObject.%u: %s", index, error.c_str() );
        }
        result.emplace( index, storage_buffer_resource{ std::move( buffer ), size } );
    }
    return true;
}
} // namespace fp3d_iris
#endif
