#pragma once
#ifndef CATA_SRC_FP3D_VRM_CATALOG_H
#define CATA_SRC_FP3D_VRM_CATALOG_H

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "fp3d_vrm_data.h"

namespace fp3d_vrm
{
namespace detail
{
template<typename T> struct serialized_fields;
}
namespace file_io
{
class read_file;
}

struct thumbnail_range {
    std::size_t offset;
    std::size_t size;
};

struct catalog_entry {
    std::string name;
    std::vector<std::string> authors;
    std::string version;
    format_version format = format_version::unknown;
    bool humanoid = false;
    bool expressions = false;
    bool look_at = false;
    bool spring_bones = false;
    std::optional<thumbnail_range> thumbnail;
    std::string error;

    private:
        std::array<std::uint64_t, 5> file_signature{};
        friend class model_catalog;
        friend struct detail::serialized_fields<catalog_entry>;
};

class model_catalog
{
    public:
        using index = std::map<std::string, catalog_entry, std::less<>>;

        explicit model_catalog( std::filesystem::path directory, std::filesystem::path cache = {} );

        bool ensure_directory();
        bool refresh();
        const index &entries() const;
        const std::string &error() const;

        // Read only an indexed version of the file. If the source changes,
        // callers refresh and resolve the ID again before loading its data.
        std::string read_model( std::string_view id ) const;
        void verify_model( std::string_view id ) const;
        std::optional<std::string> read_thumbnail( std::string_view id ) const;
        std::string read_companion_file( std::string_view id, std::string_view relative,
                                         std::size_t encoded_limit ) const;

    private:
        file_io::read_file open_indexed_model( std::string_view id ) const;
        std::filesystem::path directory_;
        std::filesystem::path cache_;
        index entries_;
        std::string error_;
        bool index_restored_ = false;
};

model_catalog &game_catalog();
std::filesystem::path game_model_directory();
std::string default_game_model_selection();

} // namespace fp3d_vrm

#endif // CATA_SRC_FP3D_VRM_CATALOG_H
