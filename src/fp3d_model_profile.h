#pragma once
#ifndef CATA_SRC_FP3D_MODEL_PROFILE_H
#define CATA_SRC_FP3D_MODEL_PROFILE_H
#include <atomic>
#include "fp3d_furniture.h"
#include <string_view>

namespace fp3d_models
{
// Publish only after native tileset loading succeeds. Geometry and picking use
// the same immutable recipes. Atlas revision owns all GPU buffers and UVs.
enum class pack { generic, undead, ultica, altica, chibi };
inline std::atomic<pack> active{ pack::generic };

inline pack identify( std::string_view id )
{
    if( id == "UNDEAD_PEOPLE_BASE" ) { return pack::undead; }
    if( id == "UltimateCataclysm" ) { return pack::ultica; }
    if( id == "Alternative Ultica" ) { return pack::altica; }
    if( id == "Chibi_Ultica" ) { return pack::chibi; }
    return pack::generic;
}

inline pack current()
{
    return active.load( std::memory_order_relaxed );
}

inline bool undead()
{
    return current() == pack::undead;
}

inline bool family()
{
    const auto p = current();
    return p == pack::ultica || p == pack::altica || p == pack::chibi;
}
const std::vector<fp3d_furniture::part> &native_object_parts( fp3d_furniture::kind k,
        std::string_view id );

inline int bunk_levels( std::string_view id )
{
    if( id == "f_triple_bunkbed" ) { return 3; }
    return id == "f_bunkbed" || id == "f_bunkbed_down" ? 2 : 1;
}

// Use this same local-space shape for GPU assembly, placement bounds and picking.
inline const std::vector<fp3d_furniture::part> &object_parts( fp3d_furniture::kind k,
        std::string_view id )
{
    if( k == fp3d_furniture::kind::udp_gate && id.size() >= 2 && id.substr( id.size() - 2 ) == "_o" ) {
        static const std::vector<fp3d_furniture::part> counter{
            { -.44f, 0.f, .095f, .95f, .765f, .89f },
            { -.44f, -.43f, .105f, .09f, 0, .765f }
        };
        static const std::vector<fp3d_furniture::part> door{
            { -.445f, 0.f, .095f, .94f, .07f, 1.95f },
            { -.445f, -.43f, .11f, .11f, 0.f, 2.f }
        };
        return id == "f_counter_gate_o" ? counter : door;
    }
    if( k == fp3d_furniture::kind::udp_gate && !undead() ) {
        static const std::vector<fp3d_furniture::part> counter{
            { 0, 0, 1.f, .65f, .765f, .89f },
            { -.44f, 0, .105f, .55f, 0, .765f }
        };
        static const std::vector<fp3d_furniture::part> door{
            { 0, 0, .96f, .075f, .07f, 1.95f },
            { -.445f, 0, .11f, .11f, 0, 2.f }
        };
        return id == "f_counter_gate_c" ? counter : door;
    }
    if( family() || ( k == fp3d_furniture::kind::bed && undead() && bunk_levels( id ) > 1 ) ) {
        return native_object_parts( k, id );
    }
    return fp3d_furniture::parts( k );
}
}
#endif
