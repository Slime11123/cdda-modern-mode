#pragma once
#ifndef CATA_SRC_OVERLAY_ORDERING_H
#define CATA_SRC_OVERLAY_ORDERING_H

#include <map>
#include <string>

class JsonObject;

extern std::map<std::string, int> base_mutation_overlay_ordering;
extern std::map<std::string, int> tileset_mutation_overlay_ordering;

void load_overlay_ordering( const JsonObject &jsobj );
void load_overlay_ordering_into_array( const JsonObject &jsobj,
                                       std::map<std::string, int> &orderarray );
int get_overlay_order_of_mutation( const std::string &mutation_id_string );
void reset_overlay_ordering();

#if defined(TILES)
class tileset;
struct tile_type;
// Resolve the same character layer for the 2D renderer and 3D sprite compositor.
const tile_type *resolve_character_overlay( const tileset &set, bool male, const std::string &overlay,
        const std::string &variant, std::string &draw_id );
#endif

#endif // CATA_SRC_OVERLAY_ORDERING_H
