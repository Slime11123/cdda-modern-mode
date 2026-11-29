#pragma once
#ifndef CATA_SRC_FP3D_IRIS_STAGE_TRACE_H
#define CATA_SRC_FP3D_IRIS_STAGE_TRACE_H

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "fp3d_iris_gpu_images.h"

namespace fp3d_iris
{
// Read back a crop from selected attachments of a QA frame. The normal
// renderer only constructs this object for an explicit city QA request.
class stage_trace
{
    public:
        stage_trace( SDL_GPUDevice *device, SDL_GPUCommandBuffer *command, Uint32 width, Uint32 height )
            : device_( device ), command_( command ), frame_width_( width ), frame_height_( height ),
              width_( std::min( width, 1536u ) ), height_( std::min( height, 768u ) ),
              x_( ( width - width_ ) / 2 ), y_( ( height - height_ ) / 8 ),
              transfer_( nullptr, [device]( SDL_GPUTransferBuffer *buffer ) {
            SDL_ReleaseGPUTransferBuffer( device, buffer );
        } ) {
            const SDL_GPUTransferBufferCreateInfo info{
                SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, 16 * width_ * height_ * 8, 0
            };
            transfer_.reset( SDL_CreateGPUTransferBuffer( device, &info ) );
        }

        void record( const std::string &stage, const std::string &attachment, SDL_GPUTexture *texture,
                     const graph_image_spec &spec ) {
            if( !transfer_ || !texture || spec.width != frame_width_ || spec.height != frame_height_ ) {
                return;
            }
            const char *format = nullptr;
            Uint32 texel_bytes = 4;
            switch( spec.format ) {
                case SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT:
                    format = "rgba16f";
                    texel_bytes = 8;
                    break;
                case SDL_GPU_TEXTUREFORMAT_R11G11B10_UFLOAT:
                    format = "r11g11b10";
                    break;
                case SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM:
                    format = "rgba8";
                    break;
                case SDL_GPU_TEXTUREFORMAT_D32_FLOAT:
                    format = "d32f";
                    break;
                default:
                    return;
            }
            const Uint32 bytes = width_ * height_ * texel_bytes;
            if( size_ + bytes > 16 * width_ * height_ * 8 ) {
                return;
            }
            auto *copy = SDL_BeginGPUCopyPass( command_ );
            if( !copy ) {
                return;
            }
            SDL_GPUTextureRegion region{};
            region.texture = texture;
            region.x = x_;
            region.y = y_;
            region.w = width_;
            region.h = height_;
            region.d = 1;
            const SDL_GPUTextureTransferInfo dst{ transfer_.get(), size_, width_, height_ };
            SDL_DownloadFromGPUTexture( copy, &region, &dst );
            SDL_EndGPUCopyPass( copy );
            planes_.push_back( { stage, attachment, format, size_, bytes } );
            size_ += bytes;
        }

        bool save( SDL_GPUFence *fence, const std::string &prefix ) const {
            if( planes_.empty() || !SDL_WaitForGPUFences( device_, true, &fence, 1 ) ) {
                return false;
            }
            const auto *pixels = static_cast<const char *>( SDL_MapGPUTransferBuffer( device_,
                                 transfer_.get(), false ) );
            if( !pixels ) {
                return false;
            }
            std::ofstream raw( std::filesystem::u8path( prefix + ".raw" ), std::ios::binary );
            raw.write( pixels, size_ );
            raw.close();
            SDL_UnmapGPUTransferBuffer( device_, transfer_.get() );
            std::ofstream csv( std::filesystem::u8path( prefix + ".csv" ) );
            csv << "stage,attachment,format,offset,bytes,x,y,width,height,frame_width,frame_height\n";
            for( const auto &plane : planes_ ) {
                csv << plane.stage << ',' << plane.attachment << ',' << plane.format << ',' <<
                    plane.offset << ',' << plane.bytes << ',' << x_ << ',' << y_ << ',' <<
                    width_ << ',' << height_ << ',' << frame_width_ << ',' << frame_height_ << '\n';
            }
            csv.close();
            return raw.good() && csv.good();
        }

    private:
        struct plane_record {
            std::string stage;
            std::string attachment;
            const char *format;
            Uint32 offset;
            Uint32 bytes;
        };
        SDL_GPUDevice *device_;
        SDL_GPUCommandBuffer *command_;
        Uint32 frame_width_;
        Uint32 frame_height_;
        Uint32 width_;
        Uint32 height_;
        Uint32 x_;
        Uint32 y_;
        std::unique_ptr<SDL_GPUTransferBuffer, std::function<void( SDL_GPUTransferBuffer * )>> transfer_;
        std::vector<plane_record> planes_;
        Uint32 size_ = 0;
};
} // namespace fp3d_iris
#endif
