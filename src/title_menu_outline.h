#pragma once

struct ImVec2;

namespace title_menu_outline
{

// This scope only marks the title-screen lifetime; it does not hold an ImGui
// stack entry across frames or across graphics settings reloads.
class screen_scope
{
    public:
        screen_scope();
        ~screen_scope();
        screen_scope( const screen_scope & ) = delete;
        screen_scope &operator=( const screen_scope & ) = delete;

    private:
        bool previous;
};

class widget_style
{
    public:
        widget_style();
        ~widget_style();
        widget_style( const widget_style & ) = delete;
        widget_style &operator=( const widget_style & ) = delete;

    private:
        bool enabled;
};

bool active();
bool selectable( const char *label, bool selected, int flags, const ImVec2 &size );
} // namespace title_menu_outline
