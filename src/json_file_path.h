#pragma once

#include <cstddef>
#include <filesystem>
#include <string>

// Keep portable relative names for cache keys and multiplayer fingerprints.
// Only the OS-facing path needs the Windows extended-length prefix.
inline std::filesystem::path json_file_path( const std::filesystem::path &path,
        [[maybe_unused]] std::size_t suffix_space = 0 )
{
#ifdef _WIN32
    if( path.native().compare( 0, 4, LR"(\\?\)" ) == 0 ||
        path.native().compare( 0, 4, LR"(\\.\)" ) == 0 ) {
        return path;
    }
    std::error_code ec;
    auto absolute = std::filesystem::absolute( path, ec );
    if( !ec && absolute.native().size() + suffix_space >= 260 ) {
        absolute = absolute.lexically_normal().make_preferred();
        const auto &name = absolute.native();
        if( name.compare( 0, 2, LR"(\\)" ) == 0 ) {
            return std::wstring( LR"(\\?\UNC\)" ) + name.substr( 2 );
        }
        return std::wstring( LR"(\\?\)" ) + name;
    }
#endif
    return path;
}
