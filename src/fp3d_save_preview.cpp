#include "fp3d_ui_language.h"
#include "fp3d_save_preview.h"
#if defined(TILES) && defined(ENABLE_FP3D)
#include <algorithm>
#include <array>
#include <chrono>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <SDL3_image/SDL_image.h>
#include "avatar.h"
#include "calendar.h"
#include "cata_imgui.h"
#include "world_panel_style.h"
#include "cata_path.h"
#include "cata_scope_helpers.h"
#include "cata_utility.h"
#include "catacharset.h"
#include "color.h"
#include "debug.h"
#include "filesystem.h"
#include "fp3d_compositor.h"
#include "imgui/imgui.h"
#include "imgui/imgui_stdlib.h"
#include "input_context.h"
#include "json.h"
#include "json_loader.h"
#include "mapsharing.h"
#include "mod_manager.h"
#include "path_info.h"
#include "sdltiles.h"
#include "string_formatter.h"
#include "ui_manager.h"
#include "uilist.h"
#include "zzip.h"

extern std::unique_ptr<cataimgui::client> imclient;

namespace fp3d_save_preview
{
namespace
{
std::array<std::pair<std::string, std::string>, 4> difficulty_options()
{
    return { {
    { "MONSTER_SPEED", fp3d_ui::text( "Monster Speed", "怪物速度" ) }, { "MONSTER_RESILIENCE", fp3d_ui::text( "Monster Resilience", "怪物韧性" ) },
    { "SPAWN_DENSITY", fp3d_ui::text( "Monster Spawn Density", "怪物生成密度" ) }, { "ITEM_SPAWNRATE", fp3d_ui::text( "Item Spawn Rate", "物品生成倍率" ) }
    } };
}

SDL_Surface_Ptr opaque_preview( SDL_Surface *source )
{
    // The renderer's scene alpha is not a coverage mask. Older PNGs can
    // contain a complete screenshot in RGB even when alpha is zero.
    return SDL_Surface_Ptr( source ? SDL_ConvertSurface( source, SDL_PIXELFORMAT_RGB24 ) :
                            nullptr );
}

bool has_visible_pixels( const SDL_Surface &image )
{
    const auto *pixels = static_cast<const Uint8 *>( image.pixels );
    for( int y = 0; y < image.h; ++y ) {
        const auto *row = pixels + y * image.pitch;
        if( std::any_of( row, row + image.w * 3, []( Uint8 value ) { return value != 0; } ) ) {
            return true;
        }
    }
    return false;
}

bool screenshot( const cata_path &path )
{
    if( !imclient || is_native_menu_demo_worker() ) { return false; }
    auto *renderer = imclient->sdl_renderer.get();
    const bool three_d = fp3d_compositor::view_3d();
    auto image = three_d ? fp3d_compositor::copy_view() : copy_2d_display_buffer();
    int width = 0, height = 0;
    if( !image || QueryTexturePixels( image.get(), nullptr, nullptr, &width, &height ) != 0 ||
        width <= 0 || height <= 0 ) { return false; }
    const float scale = std::min( 1.f, 640.f / width );
    width = std::max( 1, static_cast<int>( width * scale ) );
    height = std::max( 1, static_cast<int>( height * scale ) );
    SDL_Texture_Ptr target( SDL_CreateTexture( renderer, SDL_PIXELFORMAT_RGBA32,
                           SDL_TEXTUREACCESS_TARGET, width, height ) );
    if( !target || !SDL_SetTextureBlendMode( image.get(), SDL_BLENDMODE_NONE ) ) { return false; }
    auto *previous = SDL_GetRenderTarget( renderer );
    SDL_Rect viewport, clip;
    const bool viewport_set = SDL_RenderViewportSet( renderer );
    SDL_GetRenderViewport( renderer, &viewport );
    SDL_GetRenderClipRect( renderer, &clip );
    const bool clipped = SDL_RenderClipEnabled( renderer );
    float sx = 1, sy = 1;
    SDL_GetRenderScale( renderer, &sx, &sy );
    on_out_of_scope restore( [&]() {
        SDL_SetRenderTarget( renderer, previous );
        SDL_SetRenderScale( renderer, sx, sy );
        SDL_SetRenderViewport( renderer, viewport_set ? &viewport : nullptr );
        SDL_SetRenderClipRect( renderer, clipped ? &clip : nullptr );
    } );
    if( !SDL_SetRenderTarget( renderer, target.get() ) ) { return false; }
    if( !SDL_SetRenderScale( renderer, 1, 1 ) ||
        !SDL_SetRenderViewport( renderer, nullptr ) ||
        !SDL_SetRenderClipRect( renderer, nullptr ) ||
        !SDL_RenderTextureRotated( renderer, image.get(), nullptr, nullptr, 0, nullptr,
                                   three_d ? SDL_FLIP_VERTICAL : SDL_FLIP_NONE ) ) {
        return false;
    }
    const SDL_Surface_Ptr readback( SDL_RenderReadPixels( renderer, nullptr ) );
    const auto surface = opaque_preview( readback.get() );
    // Don't overwrite a working thumbnail when the world texture isn't ready.
    if( !surface || surface->w != width || surface->h != height ||
        !has_visible_pixels( *surface ) ) {
        return false;
    }
    const cata_path temporary = path + ".tmp";
    if( IMG_SavePNG( surface.get(), temporary.generic_u8string().c_str() ) &&
        rename_file( temporary, path ) ) {
        return true;
    }
    remove_file( temporary );
    return false;
}

std::time_t modified( const cata_path &path )
{
    std::error_code error;
    const auto stamp = std::filesystem::last_write_time( path.get_unrelative_path(), error );
    if( error ) { return 0; }
    return std::chrono::system_clock::to_time_t(
               std::chrono::time_point_cast<std::chrono::system_clock::duration>(
                   stamp - decltype( stamp )::clock::now() + std::chrono::system_clock::now() ) );
}

std::string time_text( std::time_t stamp )
{
    if( !stamp ) { return fp3d_ui::text( "Unknown", "未知" ); }
    const auto *local = std::localtime( &stamp );
    char buffer[64] = {};
    if( !local || !std::strftime( buffer, sizeof( buffer ), "%Y-%m-%d %H:%M", local ) ) {
        return fp3d_ui::text( "Unknown", "未知" );
    }
    return buffer;
}

constexpr int room_width = 480;
constexpr int room_height = 270;
constexpr size_t max_header = 64 * 1024;

room_preview read_details( const WORLD &world, const std::optional<save_t> &save, std::time_t stamp )
{
    room_preview result;
    result.world = world.world_name;
    for( const auto &id : world.active_mod_order ) {
        result.mods.push_back( id.str() );
    }
    const auto options = difficulty_options();
    for( size_t i = 0; i < options.size(); ++i ) {
        auto option = world.WORLD_OPTIONS.find( options[i].first );
        if( option != world.WORLD_OPTIONS.end() ) {
            result.difficulty[i] = option->second.getValueName();
        }
    }
    if( !save ) {
        return result;
    }
    result.character = save->decoded_name();
    result.last_played = time_text( stamp );
    const auto base = world.folder_path() / save->base_path();
    try {
        if( auto value = json_loader::from_path_opt( base + ".preview.json" ) ) {
            JsonObject data = *value;
            data.allow_omitted_members();
            result.days = data.get_int( "days", -1 );
            data.read( "mods", result.mods );
            // Difficulty labels are resolved from world options in the current language.
        } else {
            // Inspect old saves without loading their world or changing the avatar.
            std::string text;
            if( file_exist( base + ".sav" ) ) {
                std::ifstream stream( ( base + ".sav" ).get_unrelative_path() );
                if( stream.peek() == '#' ) { std::getline( stream, text ); }
                text.assign( std::istreambuf_iterator<char>( stream ), {} );
            } else if( file_exist( base + ".sav.zzip" ) ) {
                auto archive = zzip::load( ( base + ".sav.zzip" ).get_unrelative_path() );
                if( archive ) {
                    auto bytes = archive->get_file( std::filesystem::u8path( save->base_path() + ".sav" ) );
                    text.assign( reinterpret_cast<const char *>( bytes.data() ), bytes.size() );
                }
            }
            if( !text.empty() ) {
                JsonObject data = json_loader::from_string( std::move( text ) );
                data.allow_omitted_members();
                result.days = std::max( 0, ( data.get_int( "turn", 0 ) -
                                     data.get_int( "game_start", data.get_int( "calendar_start", 0 ) ) ) / 86400 ) + 1;
            }
        }
    } catch( const std::exception &error ) {
        DebugLog( D_WARNING, D_MAIN ) << "save preview unavailable: " << error.what();
    }
    return result;
}

struct entry {
    WORLD *world;
    std::optional<save_t> save;
    std::time_t last_played;
};

const char *realtime_save_label()
{
    return fp3d_ui::text( "Modern Realtime", "现代实时" );
}

void draw_realtime_save_badge( ImVec2 top_left )
{
    const char *label = realtime_save_label();
    const ImVec2 text_size = ImGui::CalcTextSize( label );
    const ImVec2 padding{ 6.f, 2.f };
    const ImVec2 end{ top_left.x + text_size.x + 2 * padding.x,
                      top_left.y + text_size.y + 2 * padding.y };
    ImDrawList *draw = ImGui::GetWindowDrawList();
    draw->AddRectFilled( top_left, end, IM_COL32( 69, 49, 14, 255 ), 3.f );
    draw->AddRect( top_left, end, IM_COL32( 223, 172, 59, 255 ), 3.f );
    draw->AddText( ImVec2( top_left.x + padding.x, top_left.y + padding.y ),
                   IM_COL32( 255, 220, 120, 255 ), label );
}

ImVec4 panel_color( world_panel_style::rgb c )
{
    return { c.r / 255.f, c.g / 255.f, c.b / 255.f, 1.f };
}

class browser : public cataimgui::window
{
    public:
        std::vector<entry> entries;
        std::vector<int> filtered;
        int selected = -1;
        std::optional<world_action> action;
        bool choose_character = false;

        bool can_load() const {
            return selected >= 0 && entries[selected].save.has_value();
        }

        bool can_create() const {
            return manage && selected >= 0 && entries[selected].world->world_saves.empty();
        }

        void confirm() {
            if( can_create() ) {
                choose_character = true;
            } else if( can_load() ) {
                action = world_action::load;
            }
        }

        browser( const std::string &world, bool manage, const std::string &preferred_world ) :
            cataimgui::window( fp3d_ui::text( "Load World", "读取世界" ) ), manage( manage ) {
            for( const auto &[name, w] : world_generator->get_all_worlds() ) {
                if( !world.empty() && world != name ) { continue; }
                const size_t before = entries.size();
                for( const auto &s : w->world_saves ) {
                    if( MAP_SHARING::isSharing() && s.decoded_name() != MAP_SHARING::getUsername() ) {
                        continue;
                    }
                    const auto base = w->folder_path() / s.base_path();
                    auto stamp = modified( base + ".sav" );
                    if( !stamp ) { stamp = modified( base + ".sav.zzip" ); }
                    entries.push_back( { w.get(), s, stamp } );
                }
                if( manage && before == entries.size() ) {
                    entries.push_back( { w.get(), std::nullopt, 0 } );
                }
            }
            std::stable_sort( entries.begin(), entries.end(), []( const entry &a, const entry &b ) {
                if( a.save.has_value() != b.save.has_value() ) {
                    return a.save.has_value();
                }
                return a.last_played > b.last_played;
            } );
            if( !preferred_world.empty() ) {
                const auto it = std::find_if( entries.begin(), entries.end(), [&]( const entry &e ) {
                    return e.world->world_name == preferred_world;
                } );
                if( it != entries.end() ) {
                    select( std::distance( entries.begin(), it ) );
                    follow_selection = true;
                }
            }
            refilter();
        }

        void move( int delta ) {
            if( filtered.empty() ) { return; }
            auto it = std::find( filtered.begin(), filtered.end(), selected );
            int index = it == filtered.end() ? 0 : std::distance( filtered.begin(), it );
            index = std::clamp( index + delta, 0, static_cast<int>( filtered.size() ) - 1 );
            select( filtered[index] );
            follow_selection = true;
        }

        void draw() override {
            using namespace world_panel_style;
            ImGui::PushStyleColor( ImGuiCol_WindowBg, panel_color( surface ) );
            ImGui::PushStyleColor( ImGuiCol_ChildBg, panel_color( surface ) );
            ImGui::PushStyleColor( ImGuiCol_TitleBg, panel_color( surface ) );
            ImGui::PushStyleColor( ImGuiCol_TitleBgActive, panel_color( surface ) );
            ImGui::PushStyleColor( ImGuiCol_Text, ImVec4( .92f, .91f, .88f, 1.f ) );
            ImGui::PushStyleColor( ImGuiCol_TextDisabled, ImVec4( .70f, .69f, .66f, 1.f ) );
            ImGui::PushStyleColor( ImGuiCol_Separator, panel_color( divider ) );
            ImGui::PushStyleColor( ImGuiCol_FrameBg, panel_color( inset ) );
            ImGui::PushStyleColor( ImGuiCol_FrameBgHovered, panel_color( world_panel_style::selected ) );
            ImGui::PushStyleColor( ImGuiCol_FrameBgActive, panel_color( world_panel_style::selected ) );
            ImGui::PushStyleVar( ImGuiStyleVar_WindowPadding, ImVec2( 16, 12 ) );
            ImGui::PushStyleVar( ImGuiStyleVar_FramePadding, ImVec2( 9, 5 ) );
            ImGui::PushStyleVar( ImGuiStyleVar_ItemSpacing, ImVec2( 10, 7 ) );
            cataimgui::window::draw();
            ImGui::PopStyleVar( 3 );
            ImGui::PopStyleColor( 10 );
        }

    private:
        const bool manage;
        std::optional<world_simulation_mode> world_filter;
        std::string search;
        SDL_Texture_Ptr preview;
        int preview_width = 0, preview_height = 0;
        room_preview details;
        bool follow_selection = false;

        cataimgui::bounds get_bounds() override {
            const auto *viewport = ImGui::GetMainViewport();
            const auto size = viewport->Size;
            const float width = std::min( 1260.f, size.x * .80f );
            return { viewport->Pos.x + ( size.x - width ) * .5f + size.x * .05f, -1,
                     width, std::min( 840.f, size.y * .84f ) };
        }

        void refilter() {
            filtered.clear();
            for( size_t i = 0; i < entries.size(); ++i ) {
                const auto &e = entries[i];
                if( !matches_save_mode( world_filter, *e.world ) ) {
                    continue;
                }
                const std::string name = e.save ? e.save->decoded_name() : std::string();
                if( search.empty() || lcmatch( name + " " + e.world->world_name, search ) ) {
                    filtered.push_back( i );
                }
            }
            if( std::find( filtered.begin(), filtered.end(), selected ) == filtered.end() ) {
                select( filtered.empty() ? -1 : filtered.front() );
            }
        }

        void select( int index ) {
            selected = index;
            preview.reset();
            details = {};
            if( index < 0 || !entries[index].save ) { return; }
            const auto &e = entries[index];
            const auto base = e.world->folder_path() / e.save->base_path();
            details = read_details( *e.world, e.save, e.last_played );
            const SDL_Surface_Ptr stored( IMG_Load( ( base + ".preview.png" ).generic_u8string().c_str() ) );
            const auto surface = opaque_preview( stored.get() );
            if( surface && imclient && has_visible_pixels( *surface ) ) {
                preview.reset( SDL_CreateTextureFromSurface( imclient->sdl_renderer.get(), surface.get() ) );
                preview_width = surface->w;
                preview_height = surface->h;
            }
        }

        void draw_controls() override {
            using namespace world_panel_style;
            if( manage ) {
                const std::array<std::pair<const char *, std::optional<world_simulation_mode>>, 3> filters{ {
                    { fp3d_ui::text( "All", "全部" ), std::nullopt },
                    { fp3d_ui::text( "Turn-based", "回合制" ), world_simulation_mode::classic },
                    { fp3d_ui::text( "Modern Real-Time", "现代实时" ), world_simulation_mode::modern_realtime }
                } };
                float filters_width = 0.f;
                const ImGuiStyle &style = ImGui::GetStyle();
                for( const auto &[label, mode] : filters ) {
                    filters_width += ImGui::CalcTextSize( label ).x + style.FramePadding.x * 2.f +
                                     style.ItemSpacing.x;
                }
                const float available = ImGui::GetContentRegionAvail().x;
                // On a very narrow window give each filter its own line instead of clipping.
                for( size_t index = 0; index < filters.size(); ++index ) {
                    const auto &[label, mode] = filters[index];
                    if( index > 0 && available >= filters_width ) { ImGui::SameLine(); }
                    const bool current = world_filter == mode;
                    if( current ) {
                        ImGui::PushStyleColor( ImGuiCol_Button, panel_color( world_panel_style::selected ) );
                        ImGui::PushStyleColor( ImGuiCol_Border, panel_color( accent ) );
                    }
                    if( ImGui::Button( label ) && !current ) {
                        world_filter = mode;
                        refilter();
                        follow_selection = true;
                    }
                    if( current ) { ImGui::PopStyleColor( 2 ); }
                }
                if( available - filters_width >= 180.f ) { ImGui::SameLine(); }
            }
            ImGui::SetNextItemWidth( -1 );
            if( ImGui::InputTextWithHint( "##save-search", fp3d_ui::text( "Search saves or worlds", "搜索存档名 / 世界名" ), &search ) ) { refilter(); }
            ImGui::Spacing();
            const char *back_label = fp3d_ui::text( "Back [Esc]", "返回 [Esc]" );
            const char *manage_label = fp3d_ui::text( "Manage World...", "管理世界…" );
            const char *enter_label = fp3d_ui::text( "Enter Game [Enter]", "进入游戏 [Enter]" );
            const char *create_label = fp3d_ui::text( "Create Character", "创建角色" );
            const int save_count = std::count_if( filtered.begin(), filtered.end(), [&]( int i ) {
                return entries[i].save.has_value();
            } );
            const std::string count_label = string_format( fp3d_ui::text( "%d saves", "%d 个存档" ),
                                            save_count );
            const ImGuiStyle &footer_style = ImGui::GetStyle();
            const auto button_width = [&]( const char *label ) {
                return ImGui::CalcTextSize( label ).x + footer_style.FramePadding.x * 2.f;
            };
            const float manage_width = button_width( manage_label );
            const float button_gap = footer_style.ItemSpacing.x;
            const bool show_manage = manage && selected >= 0;
            // Leave room for either primary label if the selection changes this frame.
            const float action_pair_width = manage_width + button_gap +
                                           std::max( button_width( enter_label ), button_width( create_label ) );
            const float footer_width = button_width( back_label ) + ImGui::CalcTextSize( count_label.c_str() ).x +
                                       action_pair_width + button_gap * 2.f;
            const float available_width = ImGui::GetContentRegionAvail().x;
            const bool wrap_footer = show_manage && available_width < footer_width;
            const bool stack_actions = show_manage && available_width < action_pair_width;
            const float footer_rows = 1.f + ( wrap_footer ? 1.f : 0.f ) + ( stack_actions ? 1.f : 0.f );
            const float footer = ImGui::GetFrameHeightWithSpacing() * footer_rows + 8.f;
            const float height = std::max( 1.f, ImGui::GetContentRegionAvail().y - footer );
            const float left = ImGui::GetContentRegionAvail().x * .38f;
            const ImVec2 top = ImGui::GetCursorScreenPos();
            const float divider_x = top.x + left + 5.f;
            ImGui::GetWindowDrawList()->AddLine( { divider_x, top.y }, { divider_x, top.y + height },
                                                 ImGui::GetColorU32( panel_color( divider ) ) );
            ImGui::BeginChild( "save-list", ImVec2( left, height ) );
            for( int index : filtered ) {
                const auto &e = entries[index];
                ImGui::PushID( index );
                const char *no_characters = MAP_SHARING::isSharing() ?
                                            fp3d_ui::text( "No available characters", "暂无可用角色" ) :
                                            fp3d_ui::text( "No characters", "无角色" );
                const std::string label = "  " + ( e.save ? e.save->decoded_name() : no_characters ) +
                                          "\n  " + e.world->world_name;
                const bool realtime = is_realtime_world( *e.world );
                const ImVec2 row = ImGui::GetCursorScreenPos();
                const float lines = 2 * ImGui::GetTextLineHeightWithSpacing();
                const float badge_height = realtime ? ImGui::GetTextLineHeight() + 6.f : 0.f;
                ImGui::PushStyleColor( ImGuiCol_Header, panel_color( selected_row ) );
                ImGui::PushStyleColor( ImGuiCol_HeaderHovered, panel_color( world_panel_style::selected ) );
                ImGui::PushStyleColor( ImGuiCol_HeaderActive, panel_color( selected_row ) );
                const bool clicked = ImGui::Selectable( label.c_str(), index == selected,
                                     ImGuiSelectableFlags_AllowDoubleClick,
                                     ImVec2( 0, lines + 12.f + badge_height ) );
                ImGui::PopStyleColor( 3 );
                if( clicked ) {
                    select( index );
                    if( ImGui::IsMouseDoubleClicked( 0 ) && can_load() ) {
                        action = world_action::load;
                    }
                }
                if( ImGui::IsItemVisible() ) {
                    if( index == selected ) {
                        const auto min = ImGui::GetItemRectMin();
                        const auto max = ImGui::GetItemRectMax();
                        ImGui::GetWindowDrawList()->AddRectFilled( { row.x, min.y + 2.f },
                                { row.x + 2.f, max.y - 2.f }, ImGui::GetColorU32( panel_color( accent ) ) );
                    }
                    if( realtime ) {
                        draw_realtime_save_badge( ImVec2( row.x + 9.f, row.y + lines + 2.f ) );
                    }
                }
                if( follow_selection && index == selected ) { ImGui::SetScrollHereY(); }
                ImGui::PopID();
            }
            follow_selection = false;
            if( filtered.empty() ) { ImGui::TextWrapped( "%s", entries.empty() ? fp3d_ui::text( "No saved games available", "暂无可读取的存档" ) : fp3d_ui::text( "No matching saves", "没有匹配的存档" ) ); }
            ImGui::EndChild();
            ImGui::SameLine();
            ImGui::BeginChild( "save-details", ImVec2( 0, height ) );
            const auto draw_world = [&]() {
                if( selected < 0 ) { return; }
                const auto &e = entries[selected];
                if( is_realtime_world( *e.world ) ) {
                    ImGui::TextColored( panel_color( accent ), "%s", realtime_save_label() );
                }
                ImGui::TextWrapped( fp3d_ui::text( "World: %s", "世界：%s" ),
                                    e.world->world_name.c_str() );
            };
            if( !can_load() && selected >= 0 ) {
                draw_world();
                ImGui::TextDisabled( "%s", fp3d_ui::text( "No characters available in this world.",
                                     "这个世界暂无可读取的角色。" ) );
            }
            if( can_load() ) {
                const auto &e = entries[selected];
                const float width = ImGui::GetContentRegionAvail().x;
                if( preview && preview_width > 0 && preview_height > 0 ) {
                    const float scale = std::min( width / preview_width, height * .43f / preview_height );
                    ImGui::SetCursorPosX( ImGui::GetCursorPosX() + ( width - preview_width * scale ) * .5f );
                    ImGui::Image( reinterpret_cast<ImTextureID>( preview.get() ),
                                  ImVec2( preview_width * scale, preview_height * scale ) );
                } else {
                    ImGui::BeginChild( "no-preview",
                                       ImVec2( width, std::min( width * 9.f / 16.f, height * .43f ) ),
                                       ImGuiChildFlags_None );
                    ImGui::Dummy( ImVec2( 0, 8 ) );
                    ImGui::TextWrapped( fp3d_ui::text( "No preview yet.\nOne will be captured the next time you save.", "暂无存档截图\n下次保存时自动生成。" ) );
                    ImGui::EndChild();
                }
                ImGui::Spacing();
                ImGui::TextColored( panel_color( accent ), "%s", e.save->decoded_name().c_str() );
                draw_world();
                details.draw_details();
            }
            ImGui::EndChild();
            ImGui::Separator();
            if( ImGui::Button( back_label ) ) { is_open = false; }
            ImGui::SameLine();
            ImGui::TextUnformatted( count_label.c_str() );
            if( !wrap_footer ) {
                ImGui::SameLine();
            }
            const char *button = can_create() ? create_label :
                                 manage ? enter_label :
                                 fp3d_ui::text( "Load Save [Enter]", "读取存档 [Enter]" );
            const auto align_right = []( float width ) {
                ImGui::SetCursorPosX( std::max( ImGui::GetCursorPosX(),
                                               ImGui::GetWindowContentRegionMax().x - width ) );
            };
            const float primary_width = button_width( button );
            if( show_manage ) {
                align_right( manage_width + ( stack_actions ? 0.f : button_gap + primary_width ) );
                if( ImGui::Button( manage_label ) ) {
                    action = world_action::manage_world;
                }
                if( !stack_actions ) {
                    ImGui::SameLine();
                }
            }
            align_right( primary_width );
            ImGui::BeginDisabled( !can_create() && !can_load() );
            ImGui::PushStyleColor( ImGuiCol_Button, panel_color( primary ) );
            ImGui::PushStyleColor( ImGuiCol_ButtonHovered, panel_color( primary_hover ) );
            ImGui::PushStyleColor( ImGuiCol_ButtonActive, panel_color( primary ) );
            ImGui::PushStyleColor( ImGuiCol_Border, panel_color( accent ) );
            if( ImGui::Button( button ) ) {
                confirm();
            }
            ImGui::PopStyleColor( 4 );
            ImGui::EndDisabled();
        }
};
}

void room_preview::draw_details() const
{
    if( !last_played.empty() ) {
        ImGui::TextWrapped( fp3d_ui::text( "Last played: %s", "最后游玩：%s" ), last_played.c_str() );
    }
    if( days >= 0 ) { ImGui::Text( fp3d_ui::text( "Save age: day %d", "存档天数：第 %d 天" ), days ); }
    else { ImGui::TextUnformatted( fp3d_ui::text( "Save age: unknown", "存档天数：未知" ) ); }
    ImGui::Spacing();
    cataimgui::draw_colored_text( fp3d_ui::text( "Difficulty (World Settings)", "存档难度（世界设置）" ), c_white );
    const auto options = difficulty_options();
    for( size_t i = 0; i < difficulty.size(); ++i ) {
        if( !difficulty[i].empty() ) {
            ImGui::TextWrapped( "%s：%s", options[i].second.c_str(), difficulty[i].c_str() );
        }
    }
    ImGui::Spacing();
    cataimgui::draw_colored_text( string_format( fp3d_ui::text( "Loaded Mods (%d)", "加载的模组（%d）" ), mods.size() ), c_white );
    for( const auto &id : mods ) {
        const mod_id mod( id );
        const auto label = mod.is_valid() ? mod->name() : id + fp3d_ui::text( " (Missing)", "（缺失）" );
        cataimgui::draw_colored_text( label, mod.is_valid() ? c_light_gray : c_light_red, ImGui::GetContentRegionAvail().x );
    }
}

room_preview for_room( const WORLD &world, const std::optional<save_t> &save )
{
    if( !save ) {
        return read_details( world, save, 0 );
    }
    const auto base = world.folder_path() / save->base_path();
    auto stamp = modified( base + ".sav" );
    auto result = read_details( world, save, stamp ? stamp : modified( base + ".sav.zzip" ) );
    const SDL_Surface_Ptr image( IMG_Load( ( base + ".preview.png" ).generic_u8string().c_str() ) );
    const auto source = opaque_preview( image.get() );
    if( !source || !has_visible_pixels( *source ) ) {
        return result;
    }
    const float scale = std::min( { 1.f, float( room_width ) / source->w, float( room_height ) / source->h } );
    const int w = std::max( 1, static_cast<int>( source->w * scale ) );
    const int h = std::max( 1, static_cast<int>( source->h * scale ) );
    // Only send packed RGB, so no file decoder or filesystem access is needed on a guest.
    std::string bytes( w * h * 3, '\0' );
    SDL_Surface_Ptr resized( SDL_CreateSurfaceFrom( w, h, SDL_PIXELFORMAT_RGB24, bytes.data(), w * 3 ) );
    if( resized && SDL_BlitSurfaceScaled( source.get(), nullptr, resized.get(), nullptr,
                                        SDL_SCALEMODE_LINEAR ) ) {
        result.width = w;
        result.height = h;
        result.pixels = std::move( bytes );
    }
    return result;
}

std::string room_preview::encode() const
{
    std::ostringstream buffer;
    JsonOut out( buffer );
    out.start_object();
    out.member( "world", world );
    out.member( "character", character );
    out.member( "last", last_played );
    out.member( "days", days );
    out.member( "difficulty", difficulty );
    out.member( "mods", mods );
    out.member( "w", width );
    out.member( "h", height );
    out.end_object();
    const auto header = buffer.str();
    return header.size() <= max_header ? header + '\n' + pixels : std::string();
}

std::optional<room_preview> room_preview::decode( const std::string &data )
{
    const auto end = data.find( '\n' );
    if( end > max_header ) {
        return std::nullopt;
    }
    room_preview result;
    try {
        const JsonObject obj = json_loader::from_string( data.substr( 0, end ) ).get_object();
        obj.allow_omitted_members();
        const int w = obj.get_int( "w" );
        const int h = obj.get_int( "h" );
        if( w < 0 || w > room_width || h < 0 || h > room_height || ( w == 0 ) != ( h == 0 ) ||
            data.size() - end - 1 != static_cast<size_t>( w * h * 3 ) ) {
            return std::nullopt;
        }
        result.world = obj.get_string( "world" );
        result.character = obj.get_string( "character" );
        result.last_played = obj.get_string( "last" );
        result.days = obj.get_int( "days" );
        if( result.world.empty() || result.world.size() > 512 || result.character.size() > 512 ||
            result.last_played.size() > 64 || result.days < -1 ||
            !obj.read( "difficulty", result.difficulty ) || !obj.read( "mods", result.mods ) ||
            result.mods.size() > 1024 ) {
            return std::nullopt;
        }
        result.width = w;
        result.height = h;
        result.pixels = data.substr( end + 1 );
    } catch( const std::exception & ) {
        return std::nullopt;
    }
    return result;
}

SDL_Texture_Ptr room_preview::texture() const
{
    if( !imclient || width <= 0 || width > room_width || height <= 0 || height > room_height ||
        pixels.size() != static_cast<size_t>( width * height * 3 ) ) {
        return {};
    }
    SDL_Texture_Ptr result( SDL_CreateTexture( imclient->sdl_renderer.get(), SDL_PIXELFORMAT_RGB24,
                            SDL_TEXTUREACCESS_STATIC, width, height ) );
    if( result && !SDL_UpdateTexture( result.get(), nullptr, pixels.data(), width * 3 ) ) {
        result.reset();
    }
    return result;
}

void record()
{
    if( !world_generator->active_world || is_native_menu_demo_worker() ) { return; }
    try {
        const auto base = PATH_INFO::player_base_save_path();
        const auto &world = *world_generator->active_world;
        std::vector<std::string> mods, difficulty;
        for( const auto &id : world.active_mod_order ) { mods.push_back( id.str() ); }
        for( const auto &[key, label] : difficulty_options() ) {
            auto option = world.WORLD_OPTIONS.find( key );
            if( option != world.WORLD_OPTIONS.end() ) {
                difficulty.push_back( label + "：" + option->second.getValueName() );
            }
        }
        write_to_file( base + ".preview.json", [&]( std::ostream &stream ) {
            JsonOut out( stream );
            out.start_object();
            out.member( "version", 1 );
            out.member( "world", world.world_name );
            out.member( "character", get_avatar().name );
            out.member( "days", std::max( 0, to_days<int>( calendar::turn - calendar::start_of_game ) ) + 1 );
            out.member( "difficulty", difficulty );
            out.member( "mods", mods );
            out.end_object();
        } );
        if( !screenshot( base + ".preview.png" ) ) {
            DebugLog( D_WARNING, D_MAIN ) << "Could not capture save preview";
        }
    } catch( const std::exception &error ) {
        DebugLog( D_WARNING, D_MAIN ) << "Could not write save preview: " << error.what();
    }
}

static std::optional<world_action> character_menu()
{
    uilist menu;
    menu.title = fp3d_ui::text( "Create Character", "创建角色" );
    menu.entries.emplace_back( 0, true, MENU_AUTOASSIGN, fp3d_ui::text( "New character", "新建角色" ) );
    menu.entries.emplace_back( 1, true, MENU_AUTOASSIGN,
                               fp3d_ui::text( "Load saved character", "读取保存角色" ) );
    menu.entries.emplace_back( 2, true, MENU_AUTOASSIGN,
                               fp3d_ui::text( "Random character", "随机角色" ) );
    menu.entries.emplace_back( 3, true, 'q', fp3d_ui::text( "Back", "返回" ), c_yellow, c_yellow );
    menu.query();
    switch( menu.ret ) {
        case 0:
            return world_action::create_character;
        case 1:
            return world_action::load_template;
        case 2:
            return world_action::random_character;
        default:
            return std::nullopt;
    }
}

static std::optional<world_selection> browse_impl( const std::string &world, bool manage,
        const std::string &preferred_world )
{
    browser panel( world, manage, preferred_world );
    input_context input( "SAVE_BROWSER", keyboard_mode::keycode );
    for( const auto *action : { "QUIT", "CONFIRM", "UP", "DOWN", "PAGE_UP", "PAGE_DOWN",
                               "SELECT", "MOUSE_MOVE", "ANY_INPUT" } ) { input.register_action( action ); }
    while( panel.get_is_open() && !panel.action ) {
        ui_manager::redraw();
        if( panel.action || !panel.get_is_open() ) { break; }
        if( panel.choose_character ) {
            panel.choose_character = false;
            panel.action = character_menu();
            continue;
        }
        const auto action = input.handle_input( 33 );
        if( action == "QUIT" ) { break; }
        if( !ImGui::GetIO().WantTextInput ) {
            if( action == "CONFIRM" ) { panel.confirm(); }
            if( action == "UP" || action == "DOWN" ) { panel.move( action == "UP" ? -1 : 1 ); }
            if( action == "PAGE_UP" || action == "PAGE_DOWN" ) { panel.move( action == "PAGE_UP" ? -8 : 8 ); }
        }
    }
    if( !panel.action ) {
        return std::nullopt;
    }
    if( panel.selected < 0 ) {
        return std::nullopt;
    }
    const auto &e = panel.entries[panel.selected];
    return world_selection{ *panel.action, e.world->world_name, e.save };
}

std::optional<world_selection> browse_worlds( const std::string &preferred_world )
{
    return browse_impl( {}, true, preferred_world );
}

std::optional<std::pair<std::string, save_t>> browse( const std::string &world )
{
    if( auto selection = browse_impl( world, false, {} ); selection && selection->save ) {
        return std::make_pair( selection->world, *selection->save );
    }
    return std::nullopt;
}
}
#endif
