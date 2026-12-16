#pragma once
#ifndef CATA_SRC_FP3D_SHADERPACKS_INTERNAL_H
#define CATA_SRC_FP3D_SHADERPACKS_INTERNAL_H
#if defined(TILES) && defined(ENABLE_FP3D)
#include <cstdint>
#include <filesystem>
#include <string>

namespace fp3d_shaderpacks::detail
{
extern std::string choice;
extern std::string report;
extern std::uint64_t selection_revision;
std::filesystem::path root_path();
std::string read_choice( const std::filesystem::path &config, const std::filesystem::path &packs );
bool write_choice( const std::filesystem::path &config, const std::string &id );
void restore_choice();
}
#endif
#endif
