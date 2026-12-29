#pragma once

#include <algorithm>
#include <utility>

#include "cata_imgui.h"
#include "fp3d_hud.h"
#include "fp3d_simple_ui.h"
#include "fp3d_ui_language.h"

enum class fp3d_vehicle_popup_choice { close, control, stop_driving, devices, ascend, descend };

// Draw the same live vehicle information as the persistent HUD. The existing
// modal input context suspends the reticle and regular HUD until this closes.
class fp3d_vehicle_status_window : public cataimgui::window
{
    public:
        fp3d_hud::vehicle_view info;
        bool can_control;
        fp3d_vehicle_popup_choice result = fp3d_vehicle_popup_choice::close;
        fp3d_vehicle_status_window( fp3d_hud::vehicle_view data, bool control ) :
            cataimgui::window( fp3d_ui::text( "Vehicle Status", "车辆状态" ), ImGuiWindowFlags_NoCollapse |
                               ImGuiWindowFlags_NoResize | ImGuiWindowFlags_AlwaysAutoResize ),
            info( std::move( data ) ), can_control( control ) {}
        cataimgui::bounds get_bounds() override {
            const auto size = ImGui::GetIO().DisplaySize;
            return { -1, -1, std::min( 520.f, size.x * .85f ), -1 };
        }
        void draw_controls() override {
            const float width = ImGui::GetContentRegionAvail().x;
            fp3d_simple_ui::accent_text( info.name + " · " +
                                        ( info.controlling ? fp3d_ui::text( "Driving", "已接管" ) :
                                          fp3d_ui::text( "Not driving", "未接管" ) ) );
            ImGui::TextWrapped( "%s", ( fp3d_ui::text( "Speed ", "车速 " ) + info.speed + "  ·  " +
                                       fp3d_ui::text( "Cruise ", "巡航 " ) + info.cruise ).c_str() );
            ImGui::ProgressBar( info.speed_fraction, ImVec2( -1, 0 ), "" );
            for( const auto &status : info.status ) {
                ImGui::TextWrapped( "%s", status.c_str() );
            }
            ImGui::Separator();
            const float half = ( width - ImGui::GetStyle().ItemSpacing.x ) * .5f;
            ImGui::BeginDisabled( !can_control );
            if( ImGui::Button( info.controlling ? fp3d_ui::text( "Stop driving", "停止驾驶" ) :
                               fp3d_ui::text( "Drive", "驾驶" ), ImVec2( half, 0 ) ) ) {
                result = info.controlling ? fp3d_vehicle_popup_choice::stop_driving :
                         fp3d_vehicle_popup_choice::control;
                is_open = false;
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            if( ImGui::Button( fp3d_ui::text( "Devices", "设备" ), ImVec2( half, 0 ) ) ) {
                result = fp3d_vehicle_popup_choice::devices;
                is_open = false;
            }
            if( info.flight_ready ) {
                ImGui::BeginDisabled( !can_control );
                if( ImGui::Button( info.flight_label( true ).c_str(), ImVec2( half, 0 ) ) ) {
                    result = fp3d_vehicle_popup_choice::ascend;
                    is_open = false;
                }
                ImGui::SameLine();
                ImGui::BeginDisabled( !info.airborne );
                if( ImGui::Button( info.flight_label( false ).c_str(), ImVec2( half, 0 ) ) ) {
                    result = fp3d_vehicle_popup_choice::descend;
                    is_open = false;
                }
                ImGui::EndDisabled();
                ImGui::EndDisabled();
            }
            if( ImGui::Button( fp3d_ui::text( "Close", "关闭" ), ImVec2( -1, 0 ) ) ) {
                is_open = false;
            }
        }
};
