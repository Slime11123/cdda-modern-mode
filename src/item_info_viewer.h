#pragma once
#ifndef CATA_SRC_ITEM_INFO_VIEWER_H
#define CATA_SRC_ITEM_INFO_VIEWER_H

#include <string>

class avatar;
class item;

// Only presentation code consults this binding. Simulation still sees the local avatar.
avatar &item_info_viewer();

class scoped_item_viewer
{
    avatar *previous;
    public:
        explicit scoped_item_viewer( avatar &viewer );
        scoped_item_viewer( const scoped_item_viewer & ) = delete;
        scoped_item_viewer &operator=( const scoped_item_viewer & ) = delete;
        ~scoped_item_viewer();
};

// Render the full native description without running on-examine snippet effects.
std::string preview_item_info( const item &object, avatar &viewer );

#endif // CATA_SRC_ITEM_INFO_VIEWER_H
