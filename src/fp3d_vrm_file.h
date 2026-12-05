#pragma once
#ifndef CATA_SRC_FP3D_VRM_FILE_H
#define CATA_SRC_FP3D_VRM_FILE_H

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace fp3d_vrm::file_io
{
namespace fs = std::filesystem;

inline std::wstring extended_path( const fs::path &path )
{
    const auto native = fs::path( path ).make_preferred().native();
    if( native.compare( 0, 4, LR"(\\?\)" ) == 0 ) {
        return native;
    }
    if( native.compare( 0, 2, LR"(\\)" ) == 0 ) {
        return LR"(\\?\UNC\)" + native.substr( 2 );
    }
    return LR"(\\?\)" + native;
}

inline bool is_reparse_point( const fs::path &path )
{
    const auto attributes = GetFileAttributesW( extended_path( path ).c_str() );
    return attributes != INVALID_FILE_ATTRIBUTES && ( attributes & FILE_ATTRIBUTE_REPARSE_POINT );
}

inline std::uint64_t as_uint64( const DWORD high, const DWORD low )
{
    return std::uint64_t( high ) << 32 | low;
}

struct file_closer {
    void operator()( HANDLE handle ) const {
        CloseHandle( handle );
    }
};

using file_handle = std::unique_ptr<void, file_closer>;

inline bool resolved_inside( const HANDLE handle, const std::wstring &expected )
{
    const DWORD flags = FILE_NAME_NORMALIZED | VOLUME_NAME_DOS;
    const DWORD required = GetFinalPathNameByHandleW( handle, nullptr, 0, flags );
    if( required == 0 || required > 32768 || expected.size() > 32768 ) {
        return false;
    }
    std::wstring final_path( required, L'\0' );
    const DWORD length = GetFinalPathNameByHandleW( handle, final_path.data(), required, flags );
    return length > 0 && length < required &&
           CompareStringOrdinal( expected.c_str(), static_cast<int>( expected.size() ),
                                 final_path.data(), static_cast<int>( length ), TRUE ) == CSTR_EQUAL;
}

class read_file
{
    public:
        read_file( const fs::path &path, const std::size_t min_bytes, const std::size_t max_bytes ) {
            const auto expected = extended_path( path );
            HANDLE opened = CreateFileW( expected.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                         OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr );
            if( opened == INVALID_HANDLE_VALUE ) {
                throw std::runtime_error( "Could not open the VRM file" );
            }
            handle_.reset( opened );

            BY_HANDLE_FILE_INFORMATION info{};
            FILE_BASIC_INFO basic{};
            if( GetFileType( opened ) != FILE_TYPE_DISK || !GetFileInformationByHandle( opened, &info ) ||
                !GetFileInformationByHandleEx( opened, FileBasicInfo, &basic, sizeof( basic ) ) ||
                ( info.dwFileAttributes & ( FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY ) ) ||
                info.nNumberOfLinks != 1 || !resolved_inside( opened, expected ) ) {
                throw std::runtime_error( "VRM requires a regular file at the indexed location" );
            }
            const auto bytes = as_uint64( info.nFileSizeHigh, info.nFileSizeLow );
            if( bytes < min_bytes || bytes > max_bytes ) {
                throw std::runtime_error( "VRM file is truncated or exceeds its size limit" );
            }
            signature = { bytes, as_uint64( info.nFileIndexHigh, info.nFileIndexLow ),
                          info.dwVolumeSerialNumber, static_cast<std::uint64_t>( basic.LastWriteTime.QuadPart ),
                          static_cast<std::uint64_t>( basic.ChangeTime.QuadPart ) };
        }

        std::size_t size() const {
            return static_cast<std::size_t>( signature[0] );
        }

        std::string read( const std::size_t offset, const std::size_t length ) const {
            require_range( offset, length );
            std::string bytes( length, '\0' );
            read_range( offset, bytes.data(), length );
            return bytes;
        }

        void read_into( const std::size_t offset, char *destination, const std::size_t length ) const {
            require_range( offset, length );
            read_range( offset, destination, length );
        }

        std::array<std::uint64_t, 5> signature{};

    private:
        file_handle handle_;

        void require_range( const std::size_t offset, const std::size_t length ) const {
            if( offset > size() || length > size() - offset || length > MAXDWORD ) {
                throw std::runtime_error( "VRM data is outside the file" );
            }
        }

        void read_range( const std::size_t offset, char *destination, const std::size_t length ) const {
            LARGE_INTEGER position{};
            position.QuadPart = static_cast<LONGLONG>( offset );
            if( !SetFilePointerEx( handle_.get(), position, nullptr, FILE_BEGIN ) ) {
                throw std::runtime_error( "Could not seek inside the VRM file" );
            }
            DWORD count = 0;
            if( !ReadFile( handle_.get(), destination, static_cast<DWORD>( length ), &count, nullptr ) ||
                count != length ) {
                throw std::runtime_error( "Could not read the indexed VRM bytes" );
            }
        }
};

} // namespace fp3d_vrm::file_io

#endif // CATA_SRC_FP3D_VRM_FILE_H
