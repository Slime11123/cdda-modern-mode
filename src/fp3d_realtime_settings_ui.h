#pragma once
#ifndef CATA_SRC_FP3D_REALTIME_SETTINGS_UI_H
#define CATA_SRC_FP3D_REALTIME_SETTINGS_UI_H

#include "fp3d_ui_language.h"
#include "imgui/imgui.h"
#include "world_simulation_settings.h"

namespace fp3d_realtime_settings
{
enum class result { editing, save, cancel };

inline result draw( world_simulation_settings &draft )
{
    using fp3d_ui::text;
    const auto number = []( const char *label, const char *id, ImGuiKey shortcut, int &value,
                            int maximum ) {
        ImGui::TextWrapped( "%s  (1–%d)", label, maximum );
        if( ImGui::IsKeyPressed( shortcut, false ) ) {
            ImGui::SetKeyboardFocusHere();
        }
        ImGui::SetNextItemWidth( -1.f );
        ImGui::InputInt( id, &value, 1, 10, ImGuiInputTextFlags_AutoSelectAll );
        return value >= 1 && value <= maximum;
    };
    const bool rate_ok = number( text( "[I] Interaction speed", "[I] 互动时间缩减倍率" ),
                                "##rate", ImGuiKey_I, draft.interaction_rate,
                                world_simulation_settings::max_interaction_rate );
    ImGui::TextWrapped( "%s", text(
        "Jobs use a fixed 50-minute day, then divide by this speed. Jobs originally under 2s are instant, others take at least 2s. Health and drug effects use only the multiplier.",
        "工作按固定 50 分钟一天换算，再除以倍率。原耗时不足 2 秒即时完成，其余至少用现实 2 秒。疾病、中毒、药效、戒断、缓痛、恢复及长时状态只应用倍率。" ) );
    ImGui::Spacing();
    const bool day_ok = number( text( "[T] Real minutes per game day", "[T] 游戏一天对应的现实分钟数" ),
                               "##day", ImGuiKey_T, draft.day_minutes, world_simulation_settings::max_day_minutes );
    ImGui::Spacing();
    ImGui::Checkbox( text( "[K] Keep inventory on death", "[K] 死亡不掉落" ),
                     &draft.keep_inventory_on_death );
    if( ImGui::IsKeyPressed( ImGuiKey_K, false ) ) {
        draft.keep_inventory_on_death = !draft.keep_inventory_on_death;
    }
    if( !rate_ok || !day_ok ) {
        ImGui::TextWrapped( "%s", text( "Enter a value in the indicated range.", "请按标出的范围输入数值。" ) );
    }
    ImGui::Separator();
    ImGui::BeginDisabled( !rate_ok || !day_ok );
    const bool save = ImGui::Button( text( "[S] Save", "[S] 保存设置" ) ) ||
                      ImGui::IsKeyPressed( ImGuiKey_S, false );
    ImGui::EndDisabled();
    ImGui::SameLine();
    if( ImGui::Button( text( "[Q] Cancel", "[Q] 取消" ) ) || ImGui::IsKeyPressed( ImGuiKey_Q, false ) ) {
        return result::cancel;
    }
    return save && rate_ok && day_ok ? result::save : result::editing;
}
} // namespace fp3d_realtime_settings

#endif
