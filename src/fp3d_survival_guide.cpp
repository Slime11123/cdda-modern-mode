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
#include "game.h"
#include "imgui/imgui.h"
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
            const float scale = fp3d_modern_ui::scale_percent() / 100.f;
            const ImVec2 screen = ImGui::GetIO().DisplaySize;
            const float padding = std::clamp( 12.f * scale, 5.f, screen.x * .025f + 5.f );
            ImGui::PushStyleVar( ImGuiStyleVar_WindowPadding, ImVec2( padding, padding ) );
            ImGui::PushStyleVar( ImGuiStyleVar_FrameRounding, 3.f );
            ImGui::PushStyleVar( ImGuiStyleVar_ChildRounding, 4.f );
            ImGui::PushStyleVar( ImGuiStyleVar_ItemSpacing, ImVec2( padding * .65f, padding * .65f ) );
            cataimgui::window::draw();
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

        void binding( const input_context &context, const std::string &action ) {
            const std::string keys = context.press_x( action, "", "", _( "Unbound" ) );
            const std::string label = string_format( _( "%1$s: %2$s" ), context.get_action_name( action ),
                                      keys );
            ImGui::TextWrapped( "%s", label.c_str() );
        }

        void draw_bindings( int order ) {
            const input_context native = get_default_mode_input_context();
            const bool use_native = mode.classic();
            const input_context active = use_native ? native : mode.three_d ? fp3d_input::context() :
                                         fp3d_input::modern_2d_context();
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
                    binding( use_native ? native : active, use_native ? "examine" : "FP3D_INTERACT" );
                }
                if( order != 1 ) {
                    binding( use_native ? native : active, use_native ? "inventory" : "FP3D_PANEL" );
                    if( mode.three_d && !use_native ) {
                        binding( active, "FP3D_MAP" );
                    } else {
                        binding( native, "map" );
                    }
                    binding( native, "look" );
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
                    binding( active, "FP3D_RELOAD" );
                    if( !mode.overhead ) {
                        binding( active, "FP3D_AIM" );
                    }
                }
                if( order == 12 ) {
                    binding( input_context( "LIST_ITEMS", keyboard_mode::keycode ), "COMPARE" );
                } else if( order == 13 ) {
                    const input_context target( "TARGET", keyboard_mode::keycode );
                    for( const char *action : { "AIM", "FIRE", "AIMED_SHOT", "CAREFUL_SHOT", "PRECISE_SHOT" } ) {
                        binding( target, action );
                    }
                } else if( order == 14 ) {
                    binding( input_context( "MELEE_STYLE_PICKER", keyboard_mode::keycode ),
                             "SHOW_DESCRIPTION" );
                } else if( order == 16 ) {
                    const std::string keys = native.press_x( "smash", "", "", _( "Unbound" ) );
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

            const input_context modern = fp3d_input::context();
            for( const char *action : { "FP3D_FORWARD", "FP3D_BACKWARD", "FP3D_LEFT", "FP3D_RIGHT",
                                        "FP3D_RUN", "FP3D_CROUCH", "FP3D_WAIT" } ) {
                binding( modern, action );
            }

            ImGui::Spacing();
            palette::title( _( "Interaction and menus" ) );
            ImGui::TextWrapped( "%s", overhead ?
                                _( "Point at a nearby object and tap Interact for its default action. "
                                   "Hold Interact to see the available actions." ) :
                                _( "Tap Interact for the default action or hold it for more choices. "
                                   "Tap Pickup to collect items, or hold it to browse nearby items." ) );
            binding( modern, "FP3D_INTERACT" );
            if( overhead ) {
                binding( modern, "FP3D_HIGHLIGHT" );
                const input_context native = get_default_mode_input_context();
                binding( native, action_ident( ACTION_SEC_SELECT ) );
                binding( native, action_ident( ACTION_FIRE ) );
            } else {
                for( const char *action : { "FP3D_PICKUP", "FP3D_ATTACK", "FP3D_AIM", "FP3D_RELOAD" } ) {
                    binding( modern, action );
                }
            }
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
            const float scale = std::min( fp3d_modern_ui::scale_percent() / 100.f,
                                          std::max( .70f, available / 360.f ) );
            ImGui::SetWindowFontScale( scale );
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
            ImGui::Button( _( "Previous page" ) );
            if( clicked_item() ) {
                turn_page( -1 );
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            ImGui::Text( "%d / %d", current + 1, static_cast<int>( chapters.size() ) );
            ImGui::SameLine();
            ImGui::BeginDisabled( current + 1 == static_cast<int>( chapters.size() ) );
            ImGui::Button( _( "Next page" ) );
            if( clicked_item() ) {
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
