#pragma once
#ifndef CATA_SRC_FP3D_SURVIVAL_GUIDE_H
#define CATA_SRC_FP3D_SURVIVAL_GUIDE_H

#if defined(TILES) && defined(ENABLE_FP3D)
#include <string>
#include <vector>

namespace survival_guide
{
enum class chapter_view {
    current,
    first_person,
    overhead
};

struct chapter {
    int core_order = -1;
    std::string title;
    std::vector<std::string> body;
    chapter_view view = chapter_view::current;
};

std::string binding_text( const std::string &category, const std::string &action );
std::string world_binding( const std::string &action );
void show( std::vector<chapter> chapters, bool first_visit );
} // namespace survival_guide
#endif
#endif // CATA_SRC_FP3D_SURVIVAL_GUIDE_H
