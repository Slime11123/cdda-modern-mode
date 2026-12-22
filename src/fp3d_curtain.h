#pragma once

#if defined(TILES) && defined(ENABLE_FP3D)
#include "cata_imgui.h"
#include "fp3d_compositor.h"
#include "fp3d_ui_language.h"
#include "imgui/imgui.h"

namespace fp3d_curtain
{
class panel final : public cataimgui::window
{
    public:
        const tripoint_abs_ms site;
        const tripoint_abs_ms body;
        panel( const tripoint_abs_ms &target, const tripoint_abs_ms &player ) :
            window( "##curtain_peek", ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                    ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize |
                    ImGuiWindowFlags_NoNav ), site( target ), body( player ) {
            fp3d_compositor::set_curtain_peek( site, ( site - body ).raw().xy() );
            ImGui::GetIO().ConfigFlags &= ~ImGuiConfigFlags_NoMouse;
        }
        ~panel() override {
            fp3d_compositor::set_curtain_peek( std::nullopt );
            if( restore_mouse && ImGui::GetCurrentContext() ) {
                ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NoMouse;
            }
        }
    private:
        const bool restore_mouse = ImGui::GetIO().ConfigFlags & ImGuiConfigFlags_NoMouse;
        cataimgui::bounds get_bounds() override {
            return { 8, 8, 0, 0 };
        }
        void draw_controls() override {
            ImGui::GetIO().ConfigFlags &= ~ImGuiConfigFlags_NoMouse;
            const float size = ImGui::GetFrameHeight() * 1.25f;
            if( ImGui::Button( "X##exit_peek", ImVec2( size, size ) ) ||
                ImGui::IsKeyPressed( ImGuiKey_Escape, false ) ) {
                is_open = false;
            }
            ImGui::SameLine();
            ImGui::TextUnformatted( fp3d_ui::text( "Peeking through curtains   Esc",
                                    "透过窗帘窥视    Esc 退出" ) );
        }
};
} // namespace fp3d_curtain
#endif
