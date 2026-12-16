#pragma once
#ifndef CATA_SRC_FP3D_MENU_H
#define CATA_SRC_FP3D_MENU_H

#include <functional>
#include <memory>
#include <string>
#include <vector>
#include "cursesdef.h"
#include "input_context.h"

namespace fp3d_menu
{
// Short-lived views of the current native selection. No game state is changed
// by the renderer. Row callbacks run only after the input loop returns.
struct row {
    std::string label;
    std::string detail;
    std::string icon;
    int index = -1;
    bool selected = false;
};

struct pane {
    std::string title;
    catacurses::window win;
    std::function<void( int )> select;
    std::vector<row> rows;
    int first = 0;
    int last = -1;
    int skip = 0;
    // Draw optional controls against a local draft. Return true when ready to apply.
    std::function<bool()> edit = {};
    std::string subtitle = {};
};

#if defined(TILES) && (defined(ENABLE_FP3D) || defined(CDDA_MODERN_MENUS))
bool enabled();
std::string read( input_context &ctxt, std::vector<pane> panes );
#else
inline bool enabled() { return false; }
inline std::string read( input_context &ctxt, const std::vector<pane> & ) {
    return ctxt.handle_input();
}
#endif

#if defined(TILES) && defined(ENABLE_FP3D)
bool bound_to( const input_context &ctxt );
class controls
{
    public:
        controls( input_context &ctxt, const std::string &category,
                  const std::vector<std::string> &actions );
        ~controls();
        controls( const controls & ) = delete;
        controls &operator=( const controls & ) = delete;
        bool visible() const;
        bool pointer_busy() const;
        bool intercept( input_event &event );
        std::string take();
        static void draw();
    private:
        struct state;
        state *previous;
        std::unique_ptr<state> current;
        static thread_local state *active;
};
#endif
}
#endif
