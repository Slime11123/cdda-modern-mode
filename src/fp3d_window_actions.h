#pragma once
#ifndef CATA_SRC_FP3D_WINDOW_ACTIONS_H
#define CATA_SRC_FP3D_WINDOW_ACTIONS_H

#include "fp3d_quick_menu.h"
#include "fp3d_ui_language.h"
#include "mapdata.h"

namespace fp3d_window_actions
{
inline bool closed_curtains( const ter_t &terrain )
{
    return !terrain.transparent && !terrain.close &&
           ( terrain.has_flag( ter_furn_flag::TFLAG_BARRICADABLE_WINDOW_CURTAINS ) ||
             ( terrain.has_curtains() && terrain.open && terrain.open->transparent ) );
}

inline fp3d_quick_menu::entry peek_entry()
{
    return { fp3d_ui::text( "Peek through curtains", "透过窗帘窥视" ),
             fp3d_ui::text( "Esc or the upper-left X to exit.", "按 Esc 或点击左上角 X 退出。" ),
             ACTION_PEEK, nullptr };
}

// Native windows can offer two actions at once. Closing the sash keeps
// the glass transparent. Drawing the curtains changes transparency.
inline bool changes_curtains( const ter_t &terrain, bool opening )
{
    const auto &next = opening ? terrain.open : terrain.close;
    return terrain.has_curtains() && next && next->has_curtains() &&
           terrain.transparent != next->transparent;
}

inline void describe( fp3d_quick_menu::entry &entry, const ter_t &terrain )
{
    const bool opening = entry.action == ACTION_OPEN;
    if( !changes_curtains( terrain, opening ) ) {
        return;
    }
    entry.label = opening ? fp3d_ui::text( "Open Curtains", "拉开窗帘" ) :
                  fp3d_ui::text( "Close Curtains", "拉上窗帘" );
    if( entry.enabled ) {
        entry.description = opening ?
                            fp3d_ui::text( "Open the curtains to let light in.", "拉开窗帘，让光线透进来。" ) :
                            fp3d_ui::text( "Draw the curtains to block light and sight.", "拉上窗帘，遮挡光线和视线。" );
    }
}
} // namespace fp3d_window_actions

#endif
