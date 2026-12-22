#include "fp3d_ui_language.h"
#include "fp3d_survival_style.h"
#include "fp3d_dialogue.h"
#if defined(TILES) && defined(ENABLE_FP3D)
#include <algorithm>
#include <array>
#include <cstdint>
#include <utility>
#include "catacharset.h"
#include "fp3d_compositor.h"
#include "fp3d_input.h"
#include "fp3d_materials.h"
#include "fp3d_npc_dialogue.h"
#include "fp3d_multiplayer.h"
#include "fp3d_snapshot.h"
#include "imgui/imgui.h"
#include "imgui/imgui_stdlib.h"
#include "mutation.h"
#include "npc.h"

namespace fp3d_dialogue
{
namespace
{
const ImVec4 gold = fp3d_survival_style::color( fp3d_survival_style::heading );
}

static fp3d_snapshot::sprite speaker_image( const npc &speaker )
{
    fp3d_snapshot::sprite image;
    image.kind = fp3d_snapshot::sprite_kind::character;
    image.male = speaker.male;
    const auto overrides = speaker.get_functioning_mutations( true, false,
    []( const mutation_branch & mutation ) {
        return mutation.override_look.has_value();
    } );
    image.id = overrides.empty() ? ( speaker.male ? "npc_male" : "npc_female" ) :
               overrides.front()->override_look->id;
    image.overlays = overrides.empty() ? speaker.get_overlay_ids() :
                     speaker.get_overlay_ids_when_override_look();
    return image;
}

window::window( const npc &speaker, const std::string &history, int &selection,
                bool can_close, int scale_percent, bool face_to_face ) :
    window( speaker.disp_name(), speaker_image( speaker ), history, selection, can_close, scale_percent )
{
    if( face_to_face ) {
        fp3d_compositor::set_player_dialogue_target( speaker.pos_abs() );
    }
}

window::window( const std::string &speaker, const fp3d_snapshot::sprite &image,
                const std::string &history, int &selection, bool can_close, int scale_percent ) :
    cataimgui::window( "NPC dialogue", ImGuiWindowFlags_NoTitleBar |
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse ),
    name( remove_color_tags( speaker ) ), transcript( remove_color_tags( history ) ),
    selected( selection ), can_close( can_close ), font_percent( scale_percent ),
    scale( scale_percent / 100.0f ),
    restore_no_mouse( ImGui::GetIO().ConfigFlags & ImGuiConfigFlags_NoMouse ),
    background( fp3d_compositor::copy_view() )
{
    force_to_back = true;
    use_default_theme = false;
    window_flags &= ~ImGuiWindowFlags_NoBringToFrontOnFocus;
    selected = 0;
    ImGui::GetIO().ConfigFlags &= ~ImGuiConfigFlags_NoMouse;
    fp3d_input::world_gestures().cancel();
    fp3d_compositor::set_input_context( "DIALOGUE_CHOOSE_RESPONSE" );
    portrait = fp3d_materials::item_icon( image );
}

window::~window()
{
    fp3d_compositor::set_player_dialogue_target( std::nullopt );
    if( restore_no_mouse ) {
        ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NoMouse;
    }
    fp3d_input::world_gestures().cancel();
}

void window::set_responses( const std::vector<talk_data> &lines, const std::vector<bool> &enabled )
{
    responses = lines;
    available = enabled;
    selected = std::clamp( selected, 0, std::max( 0, static_cast<int>( responses.size() ) - 1 ) );
}

void window::set_history( const std::string &history )
{
    transcript = remove_color_tags( history );
    scroll_to_history = true;
}

void window::handle_action( std::string &action )
{
    if( !pending_action.empty() ) {
        action = std::exchange( pending_action, {} );
        return;
    }
#if defined(_WIN32)
    if( editing_free_text ) {
        action = "NONE";
        return;
    }
#endif
    const int count = responses.size();
    const int previous = selected;
    if( count > 0 ) {
        if( action == "UP" ) {
            selected = ( selected + count - 1 ) % count;
        }
        if( action == "DOWN" ) {
            selected = ( selected + 1 ) % count;
        }
        if( action == "HOME" ) {
            selected = 0;
        }
        if( action == "END" ) {
            selected = count - 1;
        }
        if( action == "PAGE_UP" ) {
            selected = std::max( 0, selected - 5 );
        }
        if( action == "PAGE_DOWN" ) {
            selected = std::min( count - 1, selected + 5 );
        }
    }
    scroll_to_selection = scroll_to_selection || previous != selected;
    // Mouse selection and scrolling belong to ImGui, never the hidden curses list.
    if( action == "SELECT" || action == "MOUSE_MOVE" || action == "SCROLL_UP" ||
        action == "SCROLL_DOWN" ) {
        action = "NONE";
    }
}

#if defined(_WIN32)
void window::enable_free_dialogue( bool enabled )
{
    free_dialogue = enabled;
    if( !enabled ) {
        editing_free_text = false;
        free_state = free_status::idle;
    }
}

const std::string &window::free_input() const
{
    return draft;
}

void window::free_dialogue_pending()
{
    free_state = free_status::waiting;
    free_sent_at = ImGui::GetTime();
}

void window::free_dialogue_result( bool success )
{
    free_state = success ? free_status::idle : free_status::failed;
    if( success ) {
        draft.clear();
    }
}
#endif

void window::request_confirmation( const std::string &text )
{
    warning = remove_color_tags( text );
    confirmation.reset();
    pending_action.clear();
    open_warning = true;
}

std::optional<bool> window::take_confirmation()
{
    return std::exchange( confirmation, std::nullopt );
}

cataimgui::bounds window::get_bounds()
{
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    const float width = std::min( 1180 * scale, display.x * .92f );
    const float height = std::min( 820 * scale, display.y * .90f );
    return { ( display.x - width ) / 2, ( display.y - height ) / 2, width, height };
}

void window::draw()
{
    ImGui::GetIO().ConfigFlags &= ~ImGuiConfigFlags_NoMouse;
    const bool modern_2d = fp3d_compositor::controls() == fp3d_input::mode::modern_2d;
    if( background && !fp3d_compositor::player_dialogue_view() ) {
        ImGui::GetBackgroundDrawList()->AddImage( ( ImTextureID )( intptr_t )background.get(),
                ImVec2( 0, 0 ), ImGui::GetIO().DisplaySize,
                ImVec2( 0, modern_2d ? 0 : 1 ), ImVec2( 1, modern_2d ? 1 : 0 ) );
    }
    const fp3d_survival_style::scoped_theme theme( fp3d_compositor::view_3d() ? .95f : 1.f );
    ImGui::PushStyleVar( ImGuiStyleVar_WindowPadding, ImVec2( 18 * scale, 16 * scale ) );
    ImGui::PushStyleVar( ImGuiStyleVar_ItemSpacing, ImVec2( 10 * scale, 8 * scale ) );
    ImGui::PushStyleVar( ImGuiStyleVar_FrameRounding, 4 * scale );
    // Begin the window with the dialogue atlas so the portrait restores that texture.
    ImFont *zoom_font = cataimgui::survival_font( font_percent );
    if( zoom_font ) {
        ImGui::PushFont( zoom_font );
    }
    cataimgui::window::draw();
    if( zoom_font ) {
        ImGui::PopFont();
    }
    ImGui::PopStyleVar( 3 );
}

void window::draw_controls()
{
    ImGui::SetWindowFontScale( cataimgui::survival_font( font_percent ) ? 1.f : scale );
    if( reset_scroll ) {
        ImGui::SetScrollY( 0 );
    }
    ImGui::BeginDisabled( !warning.empty() );
    const float avatar_size = 80 * scale;
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    ImGui::GetWindowDrawList()->AddRectFilled( origin,
            ImVec2( origin.x + avatar_size, origin.y + avatar_size ), fp3d_survival_style::container, 5 );
    if( portrait ) {
        // Crop the upper body, preserving the source aspect ratio.
        ImGui::Image( ( ImTextureID )( intptr_t )portrait.get(), ImVec2( avatar_size, avatar_size ),
                      ImVec2( .2f, 0 ), ImVec2( .8f, .6f ) );
    } else {
        ImGui::Dummy( ImVec2( avatar_size, avatar_size ) );
        ImGui::GetWindowDrawList()->AddText( ImVec2( origin.x + 24 * scale, origin.y + 24 * scale ),
                                             fp3d_survival_style::accent, "?" );
    }
    ImGui::SameLine();
    ImGui::BeginGroup();
    ImGui::TextColored( gold, fp3d_ui::text( "Conversation", "正在交谈" ) );
    const float close_width = 100 * scale;
    ImGui::PushTextWrapPos( ImGui::GetWindowWidth() - close_width - 40 * scale );
    ImGui::TextWrapped( "%s", name.c_str() );
    ImGui::PopTextWrapPos();
    ImGui::TextDisabled( fp3d_ui::text( "Click a reply · Scroll to browse", "点击回复 · 滚轮浏览" ) );
    ImGui::EndGroup();
    ImGui::SameLine( ImGui::GetWindowWidth() - close_width - 18 * scale );
    ImGui::BeginDisabled( !can_close );
    if( ImGui::Button( fp3d_ui::text( "End Conversation", "结束对话" ), ImVec2( close_width, 36 * scale ) ) ) {
        pending_action = "QUIT";
    }
    ImGui::EndDisabled();
    ImGui::Separator();

    if( ask_camp_name ) {
        ImGui::InputText( fp3d_ui::text( "Camp name", "营地名称" ), &camp_name );
    }
    const float content_height = ImGui::GetContentRegionAvail().y;
    const bool narrow = ImGui::GetContentRegionAvail().x < 850 * scale;
    float footer_height = ( narrow ? 84 : 46 ) * scale;
#if defined(_WIN32)
    if( free_dialogue ) {
        footer_height += 2 * ImGui::GetFrameHeightWithSpacing() + 10 * scale;
    }
#endif
    const float history_height = std::max( 60 * scale, std::min( content_height * .38f,
                                 content_height - footer_height - 180 * scale ) );
    const float history_width = route_preview ? ImGui::GetContentRegionAvail().x * .44f : 0;
    ImGui::BeginChild( fp3d_ui::text( "Conversation History", "交谈记录" ),
                       ImVec2( history_width, history_height ), true );
    ImGui::TextWrapped( "%s", transcript.c_str() );
    if( reset_scroll || scroll_to_history || ImGui::IsWindowAppearing() ) {
        ImGui::SetScrollHereY( 1 );
    }
    scroll_to_history = false;
    ImGui::EndChild();
    if( route_preview ) {
        ImGui::SameLine();
        if( ImGui::BeginChild( "##follower_route", ImVec2( 0, history_height ), true ) ) {
            route_preview();
        }
        ImGui::EndChild();
    }

    ImGui::TextColored( gold, fp3d_ui::text( "Your Reply", "你的回复" ) );
    ImGui::BeginChild( fp3d_ui::text( "Reply Options", "回复选项" ), ImVec2( 0, -footer_height ), true );
    if( reset_scroll ) {
        ImGui::SetScrollY( 0 );
    }
    for( size_t i = 0; i < responses.size(); ++i ) {
        ImGui::PushID( static_cast<int>( i ) );
        const std::string text = remove_color_tags( responses[i].text );
        const float width = std::max( 1.0f, ImGui::GetContentRegionAvail().x - 24 * scale );
        const float height = std::max( 38 * scale, ImGui::CalcTextSize( text.c_str(), nullptr,
                                       false, width ).y + 16 * scale );
        const bool enabled = i < available.size() && available[i];
        ImGui::BeginDisabled( !enabled );
        const ImVec2 start = ImGui::GetCursorScreenPos();
        if( ImGui::Selectable( "##response", selected == static_cast<int>( i ), 0, ImVec2( 0, height ) ) ) {
            selected = i;
            pending_action = "CONFIRM";
        }
        ImGui::GetWindowDrawList()->AddText( ImGui::GetFont(), ImGui::GetFontSize(),
                                             ImVec2( start.x + 10 * scale, start.y + 8 * scale ),
                                             ImGui::GetColorU32( enabled && selected == static_cast<int>( i ) ? gold :
                                                     ImGui::GetStyleColorVec4( enabled ? ImGuiCol_Text : ImGuiCol_TextDisabled ) ),
                                             text.c_str(), nullptr, width );
        if( scroll_to_selection && selected == static_cast<int>( i ) ) {
            ImGui::SetScrollHereY( selected == static_cast<int>( responses.size() ) - 1 ? 1 : .5f );
        }
        ImGui::EndDisabled();
        ImGui::PopID();
    }
    scroll_to_selection = false;
    reset_scroll = false;
    ImGui::EndChild();

#if defined(_WIN32)
    if( free_dialogue ) {
        const bool waiting = free_state == free_status::waiting;
        const float button_width = ImGui::CalcTextSize( fp3d_ui::text( "Send", "发送" ) ).x + 28 * scale;
        ImGui::BeginDisabled( waiting );
        ImGui::SetNextItemWidth( -button_width - ImGui::GetStyle().ItemSpacing.x );
        const bool submitted = ImGui::InputTextWithHint( "##free_dialogue",
                               fp3d_ui::text( "Say something…", "输入想对 NPC 说的话…" ), &draft,
                               ImGuiInputTextFlags_EnterReturnsTrue );
        editing_free_text = ImGui::IsItemActive();
        ImGui::SameLine();
        const bool valid = draft.find_first_not_of( " \t" ) != std::string::npos &&
                           draft.size() <= fp3d_npc_dialogue::max_input_bytes;
        ImGui::BeginDisabled( !valid );
        const bool clicked = ImGui::Button( fp3d_ui::text( "Send", "发送" ), ImVec2( button_width, 0 ) );
        ImGui::EndDisabled();
        ImGui::EndDisabled();
        if( valid && !waiting && ( submitted || clicked ) ) {
            pending_action = "AI_FREE_DIALOGUE";
        }
        if( waiting ) {
            ImGui::TextDisabled( fp3d_ui::text( "Waiting for a reply… %.1f s", "等待对方回复… %.1f 秒" ),
                                 ImGui::GetTime() - free_sent_at );
        } else if( draft.size() > fp3d_npc_dialogue::max_input_bytes ) {
            ImGui::TextDisabled( "%s", fp3d_ui::text( "Shorten your message.", "请缩短这句话。" ) );
        } else if( const auto &room = fp3d_multiplayer::view();
                   room.status == fp3d_multiplayer::connection::connected && !room.host ) {
            ImGui::TextDisabled( "%s", free_state == free_status::failed ?
                                 fp3d_ui::text( "No reply. Retry or ask the host to check API settings.",
                                         "未收到回复。请重试或让房主检查 API 设置。" ) :
                                 fp3d_ui::text( "Free dialogue uses the host's API.",
                                         "自由对话会将输入发送给房主的 API 服务商。" ) );
        } else if( free_state == free_status::failed ) {
            ImGui::TextDisabled( "%s", fp3d_ui::text( "No reply. Check the API settings or try again.",
                                 "未收到回复。请检查 API 设置或重试。" ) );
        } else {
            ImGui::TextDisabled( "%s", fp3d_ui::text( "Free dialogue", "自由对话" ) );
        }
    }
#endif

    const std::array<std::pair<const char *, const char *>, 5> actions = {{
            { fp3d_ui::text( "Look at Them", "审视对方" ), "LOOK_AT" }, { fp3d_ui::text( "Size Them Up", "估测状态" ), "SIZE_UP_STATS" },
            { fp3d_ui::text( "Assess Their Personality", "评估性格" ), "ASSESS_PERSONALITY" }, { fp3d_ui::text( "Shout", "叫喊" ), "YELL" }, { fp3d_ui::text( "Check Their Attitude", "观察态度" ), "CHECK_OPINION" }
        }
    };
    const float button_width = ( ImGui::GetContentRegionAvail().x - ( narrow ? 2 : 4 ) *
                                 ImGui::GetStyle().ItemSpacing.x ) / ( narrow ? 3 : 5 );
    for( size_t i = 0; i < actions.size(); ++i ) {
        if( i && ( !narrow || i != 3 ) ) {
            ImGui::SameLine();
        }
        if( ImGui::Button( actions[i].first, ImVec2( button_width, 30 * scale ) ) ) {
            pending_action = actions[i].second;
        }
    }
    ImGui::EndDisabled();

    if( open_warning ) {
        ImGui::OpenPopup( fp3d_ui::text( "Confirm Selection", "确认选择" ) );
        open_warning = false;
    }
    ImGui::SetNextWindowPos( ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing,
                             ImVec2( .5f, .5f ) );
    ImGui::SetNextWindowSize( ImVec2( std::min( 500 * scale, ImGui::GetIO().DisplaySize.x * .85f ), 0 ),
                              ImGuiCond_Appearing );
    if( ImGui::BeginPopupModal( fp3d_ui::text( "Confirm Selection", "确认选择" ), nullptr, ImGuiWindowFlags_AlwaysAutoResize ) ) {
        ImGui::TextWrapped( "%s", warning.c_str() );
        ImGui::Separator();
        if( ImGui::Button( fp3d_ui::text( "Continue", "继续" ), ImVec2( 120 * scale, 36 * scale ) ) ) {
            confirmation = true;
        }
        ImGui::SameLine();
        if( ImGui::Button( fp3d_ui::text( "Return to Conversation", "返回对话" ), ImVec2( 120 * scale, 36 * scale ) ) ||
            ImGui::IsKeyPressed( ImGuiKey_Escape ) ) {
            confirmation = false;
        }
        if( confirmation ) {
            warning.clear();
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}
}
#endif
