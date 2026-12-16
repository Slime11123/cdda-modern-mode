#pragma once
#ifndef CATA_SRC_FP3D_MEMORY_PROBE_H
#define CATA_SRC_FP3D_MEMORY_PROBE_H

#include <cstdint>
#include <memory>
#include <optional>
#include <type_traits>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dxgi1_4.h>
#include <psapi.h>
#endif

namespace fp3d_regression
{
// Thread accounting excludes sleeps and GPU waits. The OS can report time
// in coarse increments, so aggregate several frames for short workloads.
inline std::optional<std::uint64_t> thread_cpu_100ns()
{
#ifdef _WIN32
    FILETIME created, exited, kernel, user;
    if( GetThreadTimes( GetCurrentThread(), &created, &exited, &kernel, &user ) ) {
        const auto ticks = []( FILETIME t ) {
            return ( std::uint64_t( t.dwHighDateTime ) << 32 ) | t.dwLowDateTime;
        };
        return ticks( kernel ) + ticks( user );
    }
#endif
    return std::nullopt;
}

struct memory_reading {
    std::optional<std::uint64_t> working_set;
    std::optional<std::uint64_t> private_bytes;
    struct adapter {
        std::uint64_t luid;
        std::optional<std::uint64_t> local;
        std::optional<std::uint64_t> nonlocal;
    };
    std::vector<adapter> adapters;
};

// Created only during frame QA. DXGI reports process usage per adapter,
// including allocations outside the world's mesh and instance buffers.
class memory_probe
{
    public:
        memory_probe() {
#ifdef _WIN32
            if( !library ) {
                return;
            }
            const auto create = reinterpret_cast<decltype( &CreateDXGIFactory1 )>(
                                    GetProcAddress( library.get(), "CreateDXGIFactory1" ) );
            IDXGIFactory1 *raw = nullptr;
            if( !create || FAILED( create( IID_PPV_ARGS( &raw ) ) ) ) {
                return;
            }
            const std::unique_ptr<IDXGIFactory1, release> factory( raw );
            IDXGIAdapter1 *base = nullptr;
            for( UINT index = 0; SUCCEEDED( factory->EnumAdapters1( index, &base ) ); ++index ) {
                const std::unique_ptr<IDXGIAdapter1, release> handle( base );
                DXGI_ADAPTER_DESC1 desc{};
                IDXGIAdapter3 *extended = nullptr;
                if( SUCCEEDED( handle->GetDesc1( &desc ) ) && !( desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE ) &&
                    SUCCEEDED( handle->QueryInterface( IID_PPV_ARGS( &extended ) ) ) ) {
                    const std::uint64_t id = ( std::uint64_t( desc.AdapterLuid.HighPart ) << 32 ) |
                                             desc.AdapterLuid.LowPart;
                    adapters.push_back( { id, std::unique_ptr<IDXGIAdapter3, release>( extended ) } );
                }
            }
#endif
        }

        memory_reading read() const {
            memory_reading result;
#ifdef _WIN32
            PROCESS_MEMORY_COUNTERS_EX counters{};
            counters.cb = sizeof( counters );
            const auto query = reinterpret_cast<decltype( &GetProcessMemoryInfo )>(
                                   GetProcAddress( GetModuleHandleW( L"kernel32.dll" ), "K32GetProcessMemoryInfo" ) );
            if( query && query( GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS *>( &counters ),
                               sizeof( counters ) ) ) {
                result.working_set = counters.WorkingSetSize;
                result.private_bytes = counters.PrivateUsage;
            }
            for( const auto &gpu : adapters ) {
                const auto usage = [&]( DXGI_MEMORY_SEGMENT_GROUP group ) -> std::optional<std::uint64_t> {
                    DXGI_QUERY_VIDEO_MEMORY_INFO info{};
                    if( SUCCEEDED( gpu.handle->QueryVideoMemoryInfo( 0, group, &info ) ) ) {
                        return info.CurrentUsage;
                    }
                    return std::nullopt;
                };
                result.adapters.push_back( { gpu.id, usage( DXGI_MEMORY_SEGMENT_GROUP_LOCAL ),
                                             usage( DXGI_MEMORY_SEGMENT_GROUP_NON_LOCAL ) } );
            }
#endif
            return result;
        }
#ifdef _WIN32
    private:
        struct release {
            void operator()( IUnknown *value ) const {
                value->Release();
            }
        };
        struct adapter {
            std::uint64_t id;
            std::unique_ptr<IDXGIAdapter3, release> handle;
        };
        struct unload {
            void operator()( HMODULE handle ) const {
                FreeLibrary( handle );
            }
        };
        std::unique_ptr<std::remove_pointer_t<HMODULE>, unload> library{
            LoadLibraryExW( L"dxgi.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32 )
        };
        std::vector<adapter> adapters;
#endif
};

} // namespace fp3d_regression
#endif
