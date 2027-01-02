#include "fp3d_survival_guide.h"

#if defined(TILES) && defined(ENABLE_FP3D)
#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <string>
#include <unordered_map>
#include <utility>

#include <SDL3_image/SDL_image.h>
#include "action.h"
#include "cata_imgui.h"
#include "cata_path.h"
#include "cata_scope_helpers.h"
#include "fp3d_compositor.h"
#include "fp3d_input.h"
#include "fp3d_modern_ui.h"
#include "fp3d_survival_style.h"
#include "fp3d_ui_language.h"
#include "game.h"
#include "imgui/imgui.h"
#include "input.h"
#include "input_context.h"
#include "options.h"
#include "output.h"
#include "path_info.h"
#include "string_formatter.h"
#include "translations.h"
#include "ui_manager.h"

extern std::unique_ptr<cataimgui::client> imclient;

namespace survival_guide
{
std::string binding_text( const std::string &category, const std::string &action )
{
    // A text-entry modal can temporarily suppress keycode input. Describe the
    // saved world bindings independently of the active modal's input filter.
    std::vector<std::string> names;
    for( const auto &event : inp_mngr.get_input_for_action( action, category ) ) {
        if( event.type == input_event_t::error || event.type == input_event_t::timeout ||
            event.sequence.empty() ) {
            continue;
        }
        const auto name = event.long_description();
        if( !name.empty() && std::find( names.begin(), names.end(), name ) == names.end() ) {
            names.push_back( name );
        }
    }
    std::string result;
    for( const auto &name : names ) {
        if( !result.empty() ) {
            result += _( " or " );
        }
        result += name;
    }
    return result.empty() ? _( "Unbound" ) : result;
}

std::string world_binding( const std::string &action )
{
    const auto controls = fp3d_compositor::controls();
    if( controls != fp3d_input::mode::original_2d ) {
        const bool camera = controls == fp3d_input::mode::first_person_3d;
        struct mapping {
            const char *native;
            const char *overhead;
            const char *perspective;
        };
        static constexpr mapping actions[] = {
            { "UP", "MODERN_2D_NORTH", "FP3D_FORWARD" },
            { "DOWN", "MODERN_2D_SOUTH", "FP3D_BACKWARD" },
            { "LEFT", "MODERN_2D_WEST", "FP3D_LEFT" },
            { "RIGHT", "MODERN_2D_EAST", "FP3D_RIGHT" },
            { "pause", "MODERN_2D_WAIT", "FP3D_WAIT" },
            { "examine", "FP3D_INTERACT", "FP3D_INTERACT" },
            { "reload", "FP3D_RELOAD", "FP3D_RELOAD" },
            { "select_fire_mode", "FP3D_FIRE_MODE", "FP3D_FIRE_MODE" },
            { "pickup", nullptr, "FP3D_PICKUP" },
            { "map", nullptr, "FP3D_MAP" }
        };
        for( const auto &entry : actions ) {
            const char *id = camera ? entry.perspective : entry.overhead;
            if( id && action == entry.native ) {
                return binding_text( camera ? "FP3D" : "MODERN_2D", id );
            }
        }
    }
    return binding_text( "DEFAULTMODE", action );
}

namespace
{
namespace palette = fp3d_survival_style;

struct chapter_tip {
    const char *text;
    const char *illustration;
};

constexpr std::array<chapter_tip, 23> tips = {{
        { translate_marker( "Find a place to sleep and a source of clean water before you range far from shelter." ), "shelter.png" },
        { translate_marker( "Check your movement mode and keep safe mode enabled while learning the controls." ), "navigation.png" },
        { translate_marker( "Look around before stepping into an unfamiliar area." ), "navigation.png" },
        { translate_marker( "Plan for safe drinking water and somewhere sheltered to sleep." ), "supplies.png" },
        { translate_marker( "Pain makes it harder to fight and move. Make time to recover." ), "supplies.png" },
        { translate_marker( "Check wounds by body part and treat bleeding promptly." ), "supplies.png" },
        { translate_marker( "Check a substance's effects and risks before using it repeatedly." ), "supplies.png" },
        { translate_marker( "Take breaks to recover focus before important practice or study." ), "supplies.png" },
        { translate_marker( "Inspect suspicious areas before lingering in them." ), "navigation.png" },
        { translate_marker( "Check power use and available energy before activating bionics." ), "workshop.png" },
        { translate_marker( "Check the recipe for tools, components, skills, and light before starting." ), "workshop.png" },
        { translate_marker( "Inspect a suspicious tile before walking onto it." ), "navigation.png" },
        { translate_marker( "Choose storage that lets you reach important supplies quickly." ), "supplies.png" },
        { translate_marker( "Leave yourself an escape route and monitor your stamina." ), "navigation.png" },
        { translate_marker( "Check whether your current weapon matches the selected style." ), "shelter.png" },
        { translate_marker( "Take a short supply run while there is still enough daylight to return." ), "shelter.png" },
        { translate_marker( "Start slowly while you learn how the vehicle turns and stops." ), "workshop.png" },
        { translate_marker( "Use your character sheet to check skills, practice, and proficiencies." ), "workshop.png" },
        { translate_marker( "Read the item details to check its actual uses and properties." ), "supplies.png" },
        { translate_marker( "Use the map legend and your own notes to plan a route." ), "navigation.png" },
        { translate_marker( "Check ammunition, magazine compatibility, and effective range in the item details." ), "workshop.png" },
        { translate_marker( "Inspect a book for the skill, prerequisites, or recipes it can teach." ), "supplies.png" },
        { translate_marker( "Use this reference when you're stuck. This chapter contains spoilers." ), "shelter.png" }
    }};

struct guide_mode {
    bool three_d = fp3d_compositor::view_3d();
    bool overhead = three_d && fp3d_compositor::preferred_overhead();
    fp3d_input::mode controls = fp3d_compositor::controls();

    bool classic() const {
        return controls == fp3d_input::mode::original_2d;
    }

    const char *image_suffix() const {
        if( three_d ) {
            return overhead ? "3d-overhead" : "3d-first-person";
        }
        return classic() ? "2d-classic" : "2d-modern";
    }

    std::string label() const {
        const std::string view = three_d ? ( overhead ? _( "3D overhead" ) : _( "3D first person" ) ) :
                                 _( "2D" );
        return string_format( _( "%1$s / %2$s" ), view,
                              classic() ? _( "Classic controls" ) : _( "Modern controls" ) );
    }
};

struct guide_image {
    SDL_Texture_Ptr texture;
    int width = 0;
    int height = 0;
};

class guide_window : public cataimgui::window
{
    public:
        explicit guide_window( const std::vector<chapter> &chapters ) :
            window( _( "Cataclysm Survival Guide" ), ImGuiWindowFlags_NoScrollbar |
                    ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoTitleBar |
                    ImGuiWindowFlags_NoNav ), chapters( chapters ) {
            use_default_theme = false;
        }

        void turn_page( int amount ) {
            select( current + amount );
        }

        void scroll_article( int amount ) {
            narrow_panel = 1;
            scroll_pages += amount;
        }

        void change_panel( int amount ) {
            narrow_panel = ( narrow_panel + amount + 3 ) % 3;
        }

        bool displayed = false;
        // Native SELECT preserves the configured mouse binding and handles fast clicks.
        bool mouse_select = false;

    private:
        const std::vector<chapter> &chapters;
        const guide_mode mode;
        std::unordered_map<std::string, guide_image> images;
        int current = 0;
        int narrow_panel = 1;
        int scroll_pages = 0;
        bool follow_chapter = true;
        bool reset_article = true;

        cataimgui::bounds get_bounds() override {
            return { -1.f, -1.f, .97f, .94f };
        }

        void draw() override {
            const palette::scoped_theme theme( 1.f );
            const int zoom = fp3d_modern_ui::scale_percent();
            const float scale = zoom / 100.f;
            const ImVec2 screen = ImGui::GetIO().DisplaySize;
            const float padding = std::clamp( 12.f * scale, 5.f, screen.x * .025f + 5.f );
            ImGui::PushStyleVar( ImGuiStyleVar_WindowPadding, ImVec2( padding, padding ) );
            ImGui::PushStyleVar( ImGuiStyleVar_FrameRounding, 3.f );
            ImGui::PushStyleVar( ImGuiStyleVar_ChildRounding, 4.f );
            ImGui::PushStyleVar( ImGuiStyleVar_ItemSpacing, ImVec2( padding * .65f, padding * .65f ) );
            ImFont *zoom_font = get_bounds().w * screen.x - 2 * padding >= 360.f * scale ?
                                cataimgui::survival_font( zoom ) : nullptr;
            if( zoom_font ) {
                ImGui::PushFont( zoom_font );
            }
            cataimgui::window::draw();
            if( zoom_font ) {
                ImGui::PopFont();
            }
            ImGui::PopStyleVar( 4 );
        }

        void select( int index ) {
            index = std::clamp( index, 0, static_cast<int>( chapters.size() ) - 1 );
            if( current != index ) {
                current = index;
                follow_chapter = true;
                reset_article = true;
                scroll_pages = 0;
            }
        }

        const guide_image &image( const std::string &name ) {
            auto [entry, inserted] = images.try_emplace( name );
            guide_image &asset = entry->second;
            if( inserted ) {
                const std::string path = ( PATH_INFO::gfxdir() / "survival_guide" / name ).generic_u8string();
                SDL_Surface_Ptr surface( IMG_Load( path.c_str() ) );
                if( surface ) {
                    asset.texture.reset( SDL_CreateTextureFromSurface( imclient->sdl_renderer.get(), surface.get() ) );
                    if( asset.texture ) {
                        SDL_SetTextureScaleMode( asset.texture.get(), SDL_SCALEMODE_NEAREST );
                    }
                    asset.width = surface->w;
                    asset.height = surface->h;
                }
            }
            return asset;
        }

        void draw_image( const guide_image &asset, float height ) {
            if( !asset.texture || asset.width <= 0 || asset.height <= 0 ) {
                return;
            }
            const float width = ImGui::GetContentRegionAvail().x;
            const float scale = std::min( width / asset.width, height / asset.height );
            ImGui::SetCursorPosX( ImGui::GetCursorPosX() + ( width - asset.width * scale ) / 2.f );
            ImGui::Image( reinterpret_cast<ImTextureID>( asset.texture.get() ),
                          ImVec2( asset.width * scale, asset.height * scale ) );
        }

        bool clicked_item() const {
            return mouse_select && ImGui::IsItemHovered( ImGuiHoveredFlags_AllowWhenBlockedByActiveItem );
        }

        void draw_contents( float width, float height, float scale, bool compact ) {
            ImGui::BeginChild( "chapters", ImVec2( width, height ), ImGuiChildFlags_Borders |
                               ImGuiChildFlags_AlwaysUseWindowPadding );
            palette::title( _( "Chapters" ) );
            for( int i = 0; i < static_cast<int>( chapters.size() ); ++i ) {
                ImGui::PushID( i );
                const char *label = chapters[i].title.c_str();
                const float wrap = std::max( 1.f, ImGui::GetContentRegionAvail().x );
                const float text_height = ImGui::CalcTextSize( label, nullptr, false, wrap ).y;
                const ImVec2 start = ImGui::GetCursorScreenPos();
                ImGui::PushStyleColor( ImGuiCol_Header, palette::color( palette::selected ) );
                ImGui::Selectable( "##chapter", i == current, 0, ImVec2( 0, text_height + 4 * scale ) );
                if( clicked_item() ) {
                    select( i );
                    if( compact ) {
                        narrow_panel = 1;
                    }
                }
                ImGui::PopStyleColor();
                ImGui::GetWindowDrawList()->AddText( ImGui::GetFont(), ImGui::GetFontSize(),
                                                    ImVec2( start.x, start.y + 2 * scale ),
                                                    i == current ? palette::heading : palette::text,
                                                    label, nullptr, wrap );
                if( follow_chapter && i == current ) {
                    ImGui::SetScrollHereY( .5f );
                }
                ImGui::PopID();
            }
            follow_chapter = false;
            ImGui::EndChild();
        }

        struct guide_bindings {
            input_context context;
            const char *category;
        };

        void binding( const guide_bindings &source, const std::string &action ) {
            const std::string keys = binding_text( source.category, action );
            const std::string label = string_format( _( "%1$s: %2$s" ), source.context.get_action_name( action ),
                                      keys );
            ImGui::TextWrapped( "%s", label.c_str() );
        }

        void draw_fire_mode_help( const guide_bindings &modern ) {
            binding( modern, "FP3D_RELOAD" );
            ImGui::TextWrapped( "%s", fp3d_ui::text(
                                    "Tap to reload. Hold to choose compatible ammunition from your inventory. Click a sector to confirm or press Esc to cancel.",
                                    "短按换弹，长按打开轮盘，选择随身携带的可用弹药。点击扇区确认，按 Esc 取消。" ) );
            binding( modern, "FP3D_FIRE_MODE" );
            ImGui::TextWrapped( "%s", fp3d_ui::text(
                                    "With modern controls, this key cycles the firing modes available on the wielded weapon (such as semi-auto and full-auto). It works in turn-based and Modern Real-Time worlds.",
                                    "使用现代键位时，此键在手持武器支持的射击模式间切换，例如半自动和全自动。回合制和现代实时制均可用。" ) );
        }

        void draw_bindings( int order ) {
            const guide_bindings native{ get_default_mode_input_context(), "DEFAULTMODE" };
            const bool use_native = mode.classic();
            const guide_bindings active = use_native ? native :
                mode.controls == fp3d_input::mode::first_person_3d ?
                guide_bindings{ fp3d_input::context(), "FP3D" } :
                guide_bindings{ fp3d_input::modern_2d_context(), "MODERN_2D" };
            if( order == 0 || order == 1 || order == 2 ) {
                palette::title( _( "Current controls" ) );
                if( order != 2 ) {
                    if( use_native ) {
                        for( const char *action : { "UP", "LEFT", "DOWN", "RIGHT", "pause" } ) {
                            binding( native, action );
                        }
                    } else if( mode.three_d ) {
                        ImGui::TextWrapped( "%s", mode.overhead ?
                                            _( "Movement follows the overhead camera orientation." ) :
                                            _( "Movement follows the direction you are facing." ) );
                        for( const char *action : { "FP3D_FORWARD", "FP3D_LEFT", "FP3D_BACKWARD", "FP3D_RIGHT", "FP3D_WAIT" } ) {
                            binding( active, action );
                        }
                    } else {
                        for( const char *action : { "MODERN_2D_NORTH", "MODERN_2D_WEST", "MODERN_2D_SOUTH",
                                                    "MODERN_2D_EAST", "MODERN_2D_WAIT" } ) {
                            binding( active, action );
                        }
                    }
                    if( !use_native ) {
                        binding( active, "FP3D_CROUCH" );
                        binding( active, "FP3D_PRONE" );
                    }
                    binding( use_native ? native : active, use_native ? "examine" : "FP3D_INTERACT" );
                }
                if( order != 1 ) {
                    binding( use_native ? native : active, use_native ? "inventory" : "FP3D_PANEL" );
                    if( mode.three_d && !use_native ) {
                        binding( active, "FP3D_MAP" );
                    } else {
                        binding( native, "map" );
                    }
                    const bool turn_keys = !use_native && active.context.is_registered_action( "look" );
                    binding( turn_keys ? active : native, "look" );
                    binding( turn_keys ? active : native, "listitems" );
                    if( turn_keys ) {
                        binding( active, "insert" );
                    }
                    binding( native, action_ident( ACTION_HELP ) );
                }
                ImGui::Spacing();
            } else if( order == 12 || order == 13 || order == 14 ||
                       ( order == 10 && !use_native ) || ( order == 16 && use_native ) ) {
                palette::title( _( "Current controls" ) );
                if( !use_native ) {
                    binding( active, "FP3D_PANEL" );
                }
                if( mode.three_d && !use_native && order == 12 ) {
                    binding( active, "FP3D_PICKUP" );
                }
                if( mode.three_d && !use_native && order == 13 ) {
                    binding( active, "FP3D_ATTACK" );
                    if( !mode.overhead ) {
                        binding( active, "FP3D_AIM" );
                    }
                }
                if( order == 12 ) {
                    binding( { input_context( "LIST_ITEMS", keyboard_mode::keycode ), "LIST_ITEMS" }, "COMPARE" );
                } else if( order == 13 ) {
                    if( use_native ) {
                        binding( native, action_ident( ACTION_SELECT_FIRE_MODE ) );
                    } else {
                        draw_fire_mode_help( active );
                    }
                    const guide_bindings target{ input_context( "TARGET", keyboard_mode::keycode ), "TARGET" };
                    for( const char *action : { "AIM", "FIRE", "AIMED_SHOT", "CAREFUL_SHOT", "PRECISE_SHOT" } ) {
                        binding( target, action );
                    }
                } else if( order == 14 ) {
                    ImGui::TextWrapped( "%s", fp3d_ui::text(
                        "Reach weapons in real time: hold RMB to brace, then click or hold LMB to thrust. LMB alone attacks up close. In turn-based first or third person, use RMB to aim, LMB to thrust and RMB or Esc to cancel.",
                        "长柄武器在实时制下单按左键近战，按住右键架起武器，再点按或按住左键突刺。回合制第一、第三人称下，右键瞄准，左键突刺，右键或 Esc 取消。" ) );
                    binding( { input_context( "MELEE_STYLE_PICKER", keyboard_mode::keycode ), "MELEE_STYLE_PICKER" },
                             "SHOW_DESCRIPTION" );
                } else if( order == 16 ) {
                    const std::string keys = world_binding( "smash" );
                    ImGui::TextWrapped( _( "Handbrake while driving: %s" ), keys.c_str() );
                }
                ImGui::Spacing();
            }
        }

        void draw_camera_controls( chapter_view view, float height ) {
            const bool overhead = view == chapter_view::overhead;
            ImGui::TextWrapped( "%s", _( "In Mode Settings, set the display to 3D and choose the camera. "
                                         "The bindings below are for the modern controls profile." ) );
            draw_screenshot( image( overhead ? "2-3d-overhead.png" : "2-3d-first-person.png" ), height );

            palette::title( _( "Camera and movement" ) );
            if( overhead ) {
                ImGui::TextWrapped( "%s", _( "Use the free cursor to inspect the scene. Scroll over the world "
                                             "to zoom, drag with the middle mouse button to rotate, and drag "
                                             "with the right mouse button to pan." ) );
                ImGui::TextWrapped( "%s", _( "Movement follows the overhead camera orientation." ) );
            } else {
                ImGui::TextWrapped( "%s", _( "Move the mouse to look around. Center the crosshair on a "
                                             "nearby object to interact with it." ) );
                ImGui::TextWrapped( "%s", _( "Movement follows the direction you are facing." ) );
            }

            const guide_bindings modern{ fp3d_input::context(), "FP3D" };
            for( const char *action : { "FP3D_FORWARD", "FP3D_BACKWARD", "FP3D_LEFT", "FP3D_RIGHT",
                                        "FP3D_RUN", "FP3D_CROUCH", "FP3D_PRONE", "FP3D_WAIT" } ) {
                binding( modern, action );
            }

            ImGui::Spacing();
            palette::title( _( "Interaction and menus" ) );
            ImGui::TextWrapped( "%s", overhead ?
                                _( "Point at a nearby object and tap Interact for its default action. "
                                   "Hold Interact to see the available actions." ) :
                                _( "Tap Interact for the default action or hold it for more choices. "
                                   "Tap Pickup to collect items, or hold it to browse nearby items." ) );
            ImGui::TextWrapped( "%s", fp3d_ui::text(
                                    "In Modern Real-Time, point at an accessible locker within reach. Tap Interact (default E) to open Quick Pickup, even for a single item. Hold the same key for the action wheel. Time keeps passing in both menus.",
                                    "现代实时模式下，对准身旁可取物的锁柜，短按互动键（默认 E）打开简易拾取。柜里只有一件物品也会打开。长按同一按键可打开智能操作轮盘。两个界面里时间都会继续推进。" ) );
            binding( modern, "FP3D_INTERACT" );
            if( overhead ) {
                binding( modern, "FP3D_HIGHLIGHT" );
                const guide_bindings native{ get_default_mode_input_context(), "DEFAULTMODE" };
                binding( native, action_ident( ACTION_SEC_SELECT ) );
                binding( native, action_ident( ACTION_FIRE ) );
            } else {
                for( const char *action : { "FP3D_PICKUP", "FP3D_ATTACK", "FP3D_AIM" } ) {
                    binding( modern, action );
                }
            }
            draw_fire_mode_help( modern );
            for( const char *action : { "FP3D_PANEL", "FP3D_ACTIONS", "FP3D_MAP" } ) {
                binding( modern, action );
            }
        }

        void draw_screenshot( const guide_image &screenshot, float height ) {
            if( screenshot.texture ) {
                draw_image( screenshot, height * .44f );
                ImGui::Spacing();
            }
        }

        void draw_article( float width, float height ) {
            const chapter &entry = chapters[current];
            if( reset_article ) {
                ImGui::SetNextWindowScroll( ImVec2( -1, 0 ) );
                reset_article = false;
            }
            ImGui::BeginChild( "article", ImVec2( width, height ), ImGuiChildFlags_Borders |
                               ImGuiChildFlags_AlwaysUseWindowPadding );
            if( scroll_pages ) {
                ImGui::SetScrollY( ImGui::GetScrollY() + scroll_pages * height * .8f );
                scroll_pages = 0;
            }
            palette::title( entry.title.c_str() );
            if( entry.view != chapter_view::current ) {
                draw_camera_controls( entry.view, height );
                ImGui::EndChild();
                return;
            }
            ImGui::PushStyleColor( ImGuiCol_Text, palette::color( palette::muted ) );
            ImGui::TextWrapped( "%s", mode.label().c_str() );
            ImGui::PopStyleColor();
            ImGui::Spacing();
            draw_bindings( entry.core_order );
            if( entry.core_order >= 0 ) {
                const std::string file = std::to_string( entry.core_order );
                const guide_image &capture = image( file + "-" + mode.image_suffix() + ".png" );
                const guide_image &screenshot = capture.texture ? capture : image( file + ".png" );
                draw_screenshot( screenshot, height );
            }
            for( const std::string &paragraph : entry.body ) {
                if( paragraph.find( "<color_" ) == std::string::npos ) {
                    ImGui::TextWrapped( "%s", paragraph.c_str() );
                } else {
                    cataimgui::draw_colored_text( paragraph, ImGui::GetContentRegionAvail().x );
                }
                ImGui::Spacing();
            }
            ImGui::EndChild();
        }

        void draw_tip( float width, float height ) {
            ImGui::BeginChild( "survivor-tips", ImVec2( width, height ), ImGuiChildFlags_Borders |
                               ImGuiChildFlags_AlwaysUseWindowPadding );
            const chapter &entry = chapters[current];
            const int order = entry.core_order;
            if( entry.view != chapter_view::current ) {
                draw_image( image( "navigation.png" ), height * .60f );
                palette::title( _( "Survival tip" ) );
                ImGui::TextWrapped( "%s", entry.view == chapter_view::overhead ?
                                    _( "Zoom out to plan a route, then zoom in before choosing an interaction target." ) :
                                    _( "Check doors, corners, and your retreat route before moving deeper indoors." ) );
            } else if( order >= 0 && order < static_cast<int>( tips.size() ) ) {
                const chapter_tip &tip = tips[order];
                const guide_image &illustration = image( std::to_string( order ) + "-illustration.png" );
                draw_image( illustration.texture ? illustration : image( tip.illustration ), height * .60f );
                palette::title( _( "Survival tip" ) );
                ImGui::TextWrapped( "%s", _( tip.text ) );
            } else {
                draw_image( image( "shelter.png" ), height * .60f );
            }
            ImGui::EndChild();
        }

        void draw_controls() override {
            displayed = true;
            const float available = ImGui::GetContentRegionAvail().x;
            const int zoom = fp3d_modern_ui::scale_percent();
            const float scale = std::min( zoom / 100.f, std::max( .70f, available / 360.f ) );
            const bool compact = available < 660.f * scale;
            const float gap = ImGui::GetStyle().ItemSpacing.x;
            const float button_width = ImGui::GetFrameHeight();
            const float right = ImGui::GetCursorPosX() + available - button_width;
            ImGui::PushTextWrapPos( right - gap );
            ImGui::TextColored( palette::color( palette::heading ), "%s", _( "Cataclysm Survival Guide" ) );
            ImGui::PopTextWrapPos();
            ImGui::SameLine( right );
            ImGui::Button( "X##close", ImVec2( button_width, button_width ) );
            if( ImGui::IsItemHovered() ) {
                ImGui::SetTooltip( "%s", _( "Close" ) );
                if( clicked_item() ) {
                    is_open = false;
                }
            }
            ImGui::Separator();
            if( compact ) {
                const float tab_width = ( available - 2.f * gap ) / 3.f;
                const std::array<const char *, 3> labels = { _( "Chapters" ), _( "Article" ), _( "Survival tip" ) };
                for( int i = 0; i < 3; ++i ) {
                    if( i > 0 ) {
                        ImGui::SameLine();
                    }
                    ImGui::PushID( i );
                    ImGui::Selectable( labels[i], narrow_panel == i, 0, ImVec2( tab_width, 0 ) );
                    if( clicked_item() ) {
                        narrow_panel = i;
                    }
                    ImGui::PopID();
                }
            }
            const float height = std::max( 1.f, ImGui::GetContentRegionAvail().y -
                                           ImGui::GetFrameHeightWithSpacing() );
            if( compact ) {
                if( narrow_panel == 0 ) {
                    draw_contents( available, height, scale, true );
                } else if( narrow_panel == 1 ) {
                    draw_article( available, height );
                } else {
                    draw_tip( available, height );
                }
            } else {
                const float columns = available - 2.f * gap;
                draw_contents( std::floor( columns * .22f ), height, scale, false );
                ImGui::SameLine();
                draw_article( std::floor( columns * .53f ), height );
                ImGui::SameLine();
                draw_tip( 0, height );
            }
            ImGui::PushStyleColor( ImGuiCol_Text, palette::color( palette::accent ) );
            ImGui::BeginDisabled( current == 0 );
            if( ImGui::Button( _( "Previous page" ) ) ) {
                turn_page( -1 );
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            ImGui::Text( "%d / %d", current + 1, static_cast<int>( chapters.size() ) );
            ImGui::SameLine();
            ImGui::BeginDisabled( current + 1 == static_cast<int>( chapters.size() ) );
            if( ImGui::Button( _( "Next page" ) ) ) {
                turn_page( 1 );
            }
            ImGui::EndDisabled();
            ImGui::PopStyleColor();
        }
};
} // namespace

void show( std::vector<chapter> chapters, bool first_visit )
{
    if( chapters.empty() ) {
        return;
    }
    chapters.insert( std::next( chapters.begin() ), {
        -1, fp3d_ui::text( "Game modes", "游戏模式" ),
        {
            fp3d_ui::text(
                "<color_yellow>Classic turn-based</color>\nTime advances when you take an action that costs time, such as moving, waiting, or using an item. Standing still without issuing a command gives you time to plan.",
                "<color_yellow>原版回合制</color>\n移动、等待、使用物品等耗时行动会推进游戏时间。停在原地不下指令，可以先观察和规划。" ),
            fp3d_ui::text(
                "<color_yellow>Modern Real-Time</color>\nTime and creatures keep moving while you stand still. Solo and multiplayer jobs always use a 50-minute day, then divide the result by the world's interaction speed (5× in new worlds). At 5×, one hour of work takes 25 real seconds. Jobs originally under 2 seconds are instant, others take at least 2 real seconds.",
                "<color_yellow>现代实时制</color>\n即使角色停在原地，时间也会继续走，附近生物仍会行动。单人和联机的制作、建造、拆解等工作都按固定 50 分钟一天换算，再除以互动倍率，不受游戏日长度设置影响。新世界默认 5 倍，原耗时 1 小时的工作需要现实 25 秒。原耗时不足 2 秒的动作即时完成，其余至少用现实 2 秒。" ),
            fp3d_ui::text(
                "<color_yellow>Death in solo Modern Real-Time</color>\nYour world and character save are kept. Choose Respawn to return with the same character, or New character to start a separate survivor in this world. You can also save and return to the main menu, then load the original character to choose again. Keep inventory on death lets the original survivor retain equipment and carried items. When off, look for them in the corpse. A new survivor starts with their own gear.",
                "<color_yellow>单人现代实时制下的死亡</color>\n死亡后会保留世界和角色存档。选择「复活」继续使用原角色，或选「新建角色」在同一世界另建幸存者。也可以保存后返回主菜单，下次载入原角色时再选。开启「死亡不掉落」后，原角色复活时保留装备和随身物品。关闭时可回到遗体处找回物品。新角色使用自己的初始装备。" ),
            fp3d_ui::text(
                "<color_yellow>Driving in Modern Real-Time</color>\nOpen Vehicle Devices from the driver seat to take control. While driving, use the wheel to raise, lower or cancel cruise speed. You can steer while cruising. Manual acceleration, reversing or braking cancels cruise control.",
                "<color_yellow>现代实时模式下的驾驶</color>\n坐在驾驶座上，打开「载具设备」即可接管车辆。驾驶时可以在轮盘里提高或降低巡航目标速度，也可以取消巡航。巡航中仍可转向，手动加速、倒车或刹车会取消巡航。" ),
            fp3d_ui::text(
                "<color_yellow>Moving inside a vehicle</color>\nIn Modern Real-Time, aim at a free seat or aisle as a passenger. Hold Interact (default E) in 3D or right-click in 2D and choose Walk Here Inside Vehicle. You can change seats while the vehicle moves. To get out, wait for a full stop and select a clear spot next to you.",
                "<color_yellow>车内移动</color>\n现代实时模式下，乘客可以对准空座位或过道，在 3D 视角长按互动键（默认 E），或在 2D 视角点击右键，选择「在车内走到这里」。行驶中也能换座。下车时先等车辆停稳，再选择身旁的安全空地。" ),
            fp3d_ui::text(
                "<color_yellow>Loading furniture and harnessing animals</color>\nIn Modern Real-Time, stop the vehicle and stand next to an empty cargo space with furniture tie-downs. Use the vehicle menu to choose nearby furniture or a clear spot to unload it. At a yoke, choose a friendly animal within reach. The world keeps moving while you choose.",
                "<color_yellow>装卸家具与使用挽具</color>\n现代实时模式下，先停稳车辆。站在带家具固定装置的空货舱旁，从载具菜单选择附近的家具。卸货时选择一处空地。站在挽具旁，可以选择身边的友好动物来拉车。选择期间世界仍会继续运行。" ),
            fp3d_ui::text(
                "<color_yellow>Seed drills and animal carriers</color>\nStop beside the implement. Choose the seed type and quantity from the vehicle menu. Excess seeds stay in your inventory. At an animal carrier, select a nearby creature. If the stall is blocked when releasing it, choose a clear tile nearby.",
                "<color_yellow>播种机和动物运输笼</color>\n停稳车辆，靠近设备。通过载具菜单选择种类和数量，播种机装不下的种子会留在身上。在动物运输笼旁可以选择附近的动物。放出动物时，如果原位被挡住，可以另选附近的空地。" ),
            fp3d_ui::text(
                "<color_yellow>Opening sealed containers</color>\nIn Modern Real-Time, right-click a container in Quick Pickup or Inventory and choose Open seal. For multiple pockets, pick the pocket number. Wield a container that could spill or set it on the ground first. To transfer liquid, right-click the liquid and choose Pour into.",
                "<color_yellow>拆封容器</color>\n现代实时模式下，在简易拾取或背包中右键点击容器，选择「拆封」。有多个口袋时，按编号选择要拆开的口袋。容易洒出的容器需要先拿在手里或放到地上。转移液体时，右键点击液体并选择「倒入容器」。" ),
            fp3d_ui::text(
                "<color_yellow>Pouring a measured amount</color>\nIn Modern Real-Time, right-click a liquid in Quick Pickup or Inventory and choose Pour into. Set the quantity or leave it at 0 to fill as much as possible. Select a pocket in a carried or nearby container, including containers in cargo. To refill a parked vehicle, stand next to its tank and choose the vehicle and tank from the same list. You can also drag a liquid onto a pocket. Keep open buckets in hand or on the ground.",
                "<color_yellow>按量倒入液体</color>\n现代实时模式下，在简易拾取或背包中右键点击液体，选择「倒入容器」。填写数量，或保留 0 尽量装满。选择随身、附近或货舱中容器的口袋，也可以直接把液体拖到指定口袋。要给车辆补液，停稳后站到储罐旁，在同一列表里按车名和相对位置选择储罐。敞口桶需要拿在手上或放在地上。" ),
            fp3d_ui::text(
                "<color_yellow>Emptying a container</color>\nIn Modern Real-Time, right-click the liquid inside an open container. Choose Pour on the ground and select a direction, or choose Pour into to fill a nearby keg. Enter a quantity before choosing the destination. Zero transfers as much as possible. Liquid poured on ordinary ground gets dirty. If you stop, the rest stays in the original container.",
                "<color_yellow>倒出容器里的液体</color>\n现代实时模式下，右键点击已开封容器里的液体。选择「倒在地上」后指定方向，或从「倒入容器」中选择身旁的储液桶。先填数量再选目标，0 表示尽量倒出。倒在普通地面上的液体会变脏。中途停止时，剩余液体留在原容器内。" ),
            fp3d_ui::text(
                "<color_yellow>Charcoal kilns and grain stooks</color>\nIn Modern Real-Time, examine a kiln to load wood or bone and light it. Empty any containers first. After 24 in-game hours, tap Interact to browse the charcoal. At an outdoor stooking spot, load fresh grain and stand it up. Examine it after 14 in-game days to take it down. Hold Interact for the full menu.",
                "<color_yellow>炭窑与晾谷架</color>\n现代实时模式下，检查炭窑可以装入木料或骨料并点火。请先清空原料容器。烧制满 24 个游戏小时后，短按互动键查看木炭。到室外晾晒点装入新鲜谷物，架起后等 14 个游戏日，再次检查即可收取。长按互动键打开完整菜单。" ),
            fp3d_ui::text(
                "<color_yellow>Mills and smoking racks</color>\nIn Modern Real-Time, examine the equipment to load it. Start the mill with complete batches of grain or add charcoal and light the rack. Both take six in-game hours. Stopping early leaves the ingredients in place. Charcoal already burned is lost.",
                "<color_yellow>磨坊与烟熏架</color>\n现代实时模式下，检查设备即可装料。磨坊凑够一批原料后就能启动，烟熏架需要加入木炭再点火。两种设备加工都需要游戏内六小时。中途停机可取回原料，已消耗的木炭不会退还。" ),
            fp3d_ui::text(
                "<color_yellow>Collecting maple sap</color>\nIn Modern Real-Time, examine a maple with a drill, a hammer and a spile nearby. Choose the spile and a container. Sap collects in late winter and early spring, even when you stay nearby. Examine the tapped tree to collect a measured amount, change the container or remove the spile with a hammer.",
                "<color_yellow>采集枫树汁</color>\n现代实时模式下，在附近备好钻孔工具、锤击工具和采汁嘴，检查枫树，选择采汁嘴与收集容器。冬末和初春会产汁，留在附近也能收集。再次检查枫树可以按量取汁、更换容器，或用锤击工具拆下采汁嘴。" ),
            fp3d_ui::text(
                "<color_yellow>Fermentation vats and digesters</color>\nIn Modern Real-Time, examine the vat and choose an open container and the amount to add. You can withdraw ingredients until you seal the vat. Once fermentation finishes, examine it to collect the products and draw the liquid. Digesters store up to five days of biogas after day 30. Collecting gas preserves fermentation progress.",
                "<color_yellow>发酵桶与堆肥罐</color>\n现代实时模式下，检查设备，选择已开封的原料容器和投料份数。密封前可以取回原料。发酵完成后再次检查设备，收取产物并按量取液。堆肥罐在第 30 天后开始积存沼气，最多存五天的量。集气会保留发酵进度。" ),
            fp3d_ui::text(
                "<color_yellow>Water sources and kegs</color>\nIn Modern Real-Time, examine a pump, dispenser or keg. Choose a destination and enter how many servings to take. The default fills as much as possible. To refill a keg, select the bottle to pour from. If you stop, only the transferred amount is deducted. Drinking uses one serving when you finish.",
                "<color_yellow>水源与储液桶</color>\n现代实时模式下，检查水泵、饮水机或储液桶，选择去向后输入取用份数。默认尽量装满。给储液桶补液时，先选要倒出的那瓶饮料。中途停止只扣已转移的份数，直接饮用则在喝完后扣一份。" ),
            fp3d_ui::text(
                "<color_yellow>Drawing from a vehicle tank</color>\nIn Modern Real-Time, stop the vehicle, select the tank and destination, then enter the amount. The default is the most you can transfer. If the vehicle moves, the transfer stops. Liquid already moved stays at its destination.",
                "<color_yellow>从车辆储罐按量取液</color>\n现代实时模式下，停稳车辆，选好储罐和去向，再输入转移数量。默认值为本次能转移的最大数量。车辆移动会中断操作，已经转出的液体保留在目标里。" ),
            fp3d_ui::text(
                "<color_yellow>Arcade machines</color>\nIn Modern Real-Time, switch on the powered machine and interact with that cabinet to choose a game. Stay beside it. The world keeps running while you play. Losing power or access to the cabinet ends play.",
                "<color_yellow>街机</color>\n现代实时模式下，给街机接通电源并开机，与这台街机互动即可选择游戏。游玩时世界照常运行。断电或离开街机都会结束游玩。" ),
            fp3d_ui::text(
                "<color_yellow>Using a vehicle faucet</color>\nIn Modern Real-Time, stop the vehicle and stand by the faucet. Choose Have a drink or fill a container. Stay within reach until you finish. If interrupted, you keep the water already poured and an unfinished drink costs no water.",
                "<color_yellow>使用车载水龙头</color>\n现代实时模式下，停稳车辆，靠近水龙头，选择喝水或往容器里装水。操作完成前请留在水龙头旁。中断时，已装入容器的水会保留，尚未喝完的一份不会扣除。" ),
            fp3d_ui::text(
                "<color_yellow>Purifying tank water</color>\nIn Modern Real-Time, stop beside the purifier and select Purify water in vehicle tank. If several tanks contain untreated water, choose one by position and energy cost. A funnel mounted with a purifier treats incoming rain and any untreated water already in the tank. Without enough power, the mixture stays untreated.",
                "<color_yellow>车载净水</color>\n现代实时模式下，停稳车辆，在净水器旁选择净化车内储罐的水。若有多个储罐装着未净化的水，可按安装位置和耗电量选择。集雨漏斗与净水器装在同一位置时，会一起净化新收的雨水和罐内原有的污水。电量不足时，混合后的水仍需净化。" ),
            fp3d_ui::text(
                "<color_yellow>Taking items out of a bag</color>\nIn Modern Real-Time, right-click the bag in Quick Pickup or Inventory. Choose Take individual items to select a stack and quantity. Use Unload contents for one pocket or all available solids. Liquids and items in sealed or protected pockets stay in place. If your pockets are full, items may go into cargo at your position or onto the ground at your feet. In a moving vehicle, items that do not fit stay in the bag. They also stay there if the ground cannot accept them.",
                "<color_yellow>取出包内物品</color>\n现代实时模式下，在简易拾取或背包里右键点击包，选择「按物品取出」可指定物品和数量。用「取出容器内物品」可选择一个口袋或全部可取的固体物品。液体、密封口袋和受保护口袋里的物品会留在原处。随身放不下时，优先使用脚下的车辆货位，其次放在脚边。车辆行驶中不会把物品扔到车外。没有合适落点时，物品留在原容器中。" ),
            fp3d_ui::text(
                "<color_yellow>Repeating a craft</color>\nIn Modern Real-Time, set the batch size in Crafting or at a workbench. Craft Selected Batch makes one batch. Repeat Selected Batch continues while the requirements are met. Cancel the activity to stop. If a finished batch needs more liquid storage, bring an open container and resume the project. You can also right-click the finished project and choose Collect into vehicle tank. Enter the amount for each nearby tank, then choose Collect batch. Use one liquid per tank. Other containers must hold any unassigned liquid. If the whole batch cannot fit, nothing is transferred.",
                "<color_yellow>连续制作</color>\n现代实时模式下，在制作页或工作台设置批量。「制作所选批量」只做一批。「连续制作所选批量」会在条件满足时继续下一批，取消活动即可停止。成品装不下时，备好未密封的液体容器，再继续已完成的制作项目。也可以右键已完工的半成品，选择「收取到车辆储罐」，为附近各储罐填写份数，再选「收取整批」。每罐只能装一种液体，未分配的液体需要另备容器。整批装不下时，所有产物都会保留在制作项目中。" ),
            fp3d_ui::text(
                "<color_yellow>Moving a stack</color>\nIn Modern Real-Time, drop a stack on a bag to distribute it among its open pockets. Drop it on a numbered pocket to use only that pocket. Anything that does not fit stays at the source. Open sealed pockets separately.",
                "<color_yellow>转移成堆物品</color>\n现代实时模式下，把一叠物品拖到包上，可以分装到多个未密封的口袋。拖到指定编号的口袋时，只会放入该口袋。放不下的部分留在原处。密封口袋需要先单独拆封。" ),
            fp3d_ui::text(
                "<color_yellow>Reading a memory card in Modern Real-Time</color>\nRight-click a powered reader and use Manage files to browse the reader and a compatible card. Choose Read e-book on either device to read directly from the card. Keep both devices within reach.",
                "<color_yellow>现代实时模式下阅读存储卡</color>\n右键点击有电的阅读器，在「管理文件」中浏览本机和兼容的存储卡。右键点击任一设备，选择「阅读电子书」即可直接读卡。阅读期间两台设备都要在手边。" ),
            fp3d_ui::text(
                "<color_yellow>Choose a mode when creating a world</color>\nLeave Modern Real-Time off for turn-based play, or turn it on for real-time play. A new real-time world defaults to 50 real minutes per game day; you can adjust that in world creation. The simulation mode belongs to the world. Camera and control profiles are separate.",
                "<color_yellow>在哪里选择</color>\n在「创建世界」里，关闭「现代实时模式」是原版回合制，打开则是现代实时制。新建实时世界默认现实 50 分钟过完游戏一天，可以在创建时调整。模式跟着世界走，切换视角或键位不会切换世界的时间规则。" )
        },
        chapter_view::current
    } );
    const auto viewing = std::find_if( chapters.begin(), chapters.end(), []( const chapter &page ) {
        return page.core_order == 2;
    } );
    chapters.insert( viewing == chapters.end() ? viewing : std::next( viewing ), {
        { -1, _( "3D First-Person Controls" ), {}, chapter_view::first_person },
        { -1, _( "3D Overhead Controls" ), {}, chapter_view::overhead }
    } );

    fp3d_input::world_gestures().cancel();
    fp3d_compositor::set_input_context( "DISPLAY_HELP" );
    ImGuiIO &io = ImGui::GetIO();
    const bool no_mouse = io.ConfigFlags & ImGuiConfigFlags_NoMouse;
    io.ConfigFlags &= ~ImGuiConfigFlags_NoMouse;
    const on_out_of_scope restore_mouse( [&]() {
        if( no_mouse ) {
            io.ConfigFlags |= ImGuiConfigFlags_NoMouse;
        }
    } );

    guide_window guide( chapters );
    input_context context( "DISPLAY_HELP", keyboard_mode::keycode );
    context.register_cardinal();
    for( const char *action : { "QUIT", "PAGE_UP", "PAGE_DOWN", "SELECT", "MOUSE_MOVE",
                               "SCROLL_UP", "SCROLL_DOWN", "PREV_TAB", "NEXT_TAB", "ANY_INPUT" } ) {
        context.register_action( action );
    }

    while( guide.get_is_open() ) {
        ui_manager::redraw();
        refresh_display();
        if( first_visit && guide.displayed ) {
            get_options().get_option( "SURVIVAL_GUIDE_SEEN" ).setValue( "true" );
            get_options().save();
            first_visit = false;
        }
        if( !guide.get_is_open() ) {
            break;
        }
        const std::string &action = context.handle_input( 40 );
        if( action == "QUIT" ) {
            break;
        }
        guide.mouse_select = action == "SELECT";
        if( action == "LEFT" || action == "UP" ) {
            guide.turn_page( -1 );
        } else if( action == "RIGHT" || action == "DOWN" ) {
            guide.turn_page( 1 );
        } else if( action == "PAGE_UP" || action == "PAGE_DOWN" ) {
            guide.scroll_article( action == "PAGE_UP" ? -1 : 1 );
        } else if( action == "PREV_TAB" || action == "NEXT_TAB" ) {
            guide.change_panel( action == "PREV_TAB" ? -1 : 1 );
        }
    }
}
} // namespace survival_guide
#endif
