#include "modern_throw.h"
#include "fp3d_ui_language.h"
#include "fp3d_color_settings.h"
#include "cata_path.h"
#include "json.h"
#include "filesystem.h"
#include "path_info.h"
#include "realtime_work_display.h"
#include "realtime_item_work.h"
#include "fp3d_drink.h"
#include "fp3d_modern_ui.h"
#include "realtime_achievements.h"
#include "fp3d_use_menu.h"
#include "fp3d_gun_bench.h"
#include "fp3d_gun_slots.h"
#include "fp3d_peer_inventory.h"
#include "fp3d_guest_diary.h"
#include "fp3d_peer_scene.h"
#include "fp3d_placement.h"
#include "auto_pickup.h"
#include "iuse_software.h"
#include "fp3d_room_chat.h"
#include "fp3d_multiplayer.h"
#include "realtime_modal_input.h"
#include "fp3d_survival_style.h"
#include "fp3d_pickup_preferences.h"
#include "fp3d_survival_transparency.h"
#include "fp3d_survival_zoom.h"
#include "scoped_rng.h"
#if defined(TILES) && defined(ENABLE_FP3D)
#include "fp3d_room_ui.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <set>
#include <tuple>
#include <utility>
#include <variant>
#include "activity_actor_definitions.h"
#include "avatar.h"
#include "bionics.h"
#include "cata_imgui.h"
#include "cata_tiles.h"
#include "cata_scope_helpers.h"
#include "character_martial_arts.h"
#include "fp3d_compositor.h"
#include "realtime_vehicle.h"
#include "realtime_craft_output.h"
#include "recipe.h"
#include "fp3d_inventory_menu.h"
#include "recipe_dictionary.h"
#include "vehicle.h"
#include "vehicle_selector.h"
#include "fp3d_crafting.h"
#include "fp3d_bestiary.h"
#include "faction_reports.h"
#include "text_snippets.h"
#include "fp3d_abilities.h"
#include "fp3d_construction.h"
#include "fp3d_journal.h"
#include "fp3d_input.h"
#include "fp3d_materials.h"
#include "game.h"
#include "kill_tracker.h"
#include "fp3d_map.h"
#include "fp3d_map_zoom.h"
#include "fp3d_body_figure.h"
#include "fp3d_hud.h"
#include "catacharset.h"
#include "cata_utility.h"
#include "cursesport.h"
#include "sdltiles.h"
#include "options.h"
#include "sdl_utils.h"
#include "fp3d_snapshot.h"
#include "imgui/imgui.h"
#include "imgui/imgui_internal.h"
#include "imgui/imgui_stdlib.h"
#include "input_context.h"
#include "flag.h"
#include "item.h"
#include "water_tablet_dose.h"
#include "item_contents.h"
#include "item_tname.h"
#include "profession.h"
#include "itype.h"
#include "iuse.h"
#include "output.h"
#include "overmap_ui.h"
#include "overmap_sight.h"
#include "map_extras.h"
#include "clzones.h"
#include "item_group.h"
#include "magic.h"
#include "magic_mana.h"
#include "creature_tracker.h"
#include "fp3d_spell_mode.h"
#include "realtime_mana.h"
#include "realtime_spell_choice.h"
#include "realtime_spell_cast.h"
#include "panels.h"
#include "widget.h"
#include "worldfactory.h"
#include "mod_manager.h"
#include "bodypart.h"
#include "display.h"
#include "effect.h"
#include "butchery.h"
#include "realtime_corpse_work.h"
#include "uilist.h"
#include "proficiency.h"
#include "skill.h"
#include "map.h"
#include "martialarts.h"
#include "messages.h"
#include "mutation.h"
#include "ui_manager.h"
#include "uistate.h"
#include "units.h"
#include "mission_player.h"
#include "monster.h"
#include "mtype.h"
#include "npc.h"
#include "realtime_sight.h"

namespace
{
namespace status_widgets
{
static constexpr const char *condition[] = {
    "sound_num", "mood_desc_label", "focus_num", "stamina_graph_classic",
    "speed_num", "move_count_mode_desc", "str_num", "dex_num", "power_short_desc",
    "int_num", "per_num", "safe_mode_desc"
};
static constexpr const char *needs_ids[] = {
    "weariness_desc", "activity_desc", "weariness_transition_graph", "weary_malus_desc",
    "pain_desc_label", "thirst_desc_label", "sleepiness_desc_label", "hunger_desc_label",
    "body_temp_desc_label", "weight_desc_label", "ll_weight_carried_value", "style_desc"
};
static constexpr const char *environment[] = {
    "territory_desc_label", "place_desc", "lighting_desc", "weather_desc",
    "moon_phase_desc", "wind_desc", "env_temp_desc"
};
static constexpr const char *directions[] = {
    "compass_NW_danger_layout", "compass_N_danger_layout", "compass_NE_danger_layout",
    "compass_W_danger_layout", "compass_E_danger_layout", "compass_SW_danger_layout",
    "compass_S_danger_layout", "compass_SE_danger_layout"
};
} // namespace status_widgets
} // namespace

void fp3d_multiplayer::character_profile::capture_sidebar( avatar &viewer )
{
    sidebar_name.clear();
    sidebar_rows.clear();
    sidebar_map = false;
    panel_manager &manager = panel_manager::get_manager();
    const scoped_mission_player actor( viewer );
    const scoped_rng_restore preserve;
    // The turn loop refreshes only the local compass. Keep borrowed NPC pointers
    // and the remote observer's counts scoped to this particular render.
    auto &seen = viewer.get_mon_visible();
    std::optional<restore_on_out_of_scope<monster_visible_info>> restore;
    if( &viewer != &get_avatar() ) {
        restore.emplace( std::move( seen ) );
        seen = {};
        const auto &here = get_map();
        for( Creature &candidate : g->all_creatures() ) {
            Creature *critter = &candidate;
            if( !critter->realtime_entity_id() || critter->is_hallucination() ||
                critter->pos_abs() == viewer.pos_abs() ||
                rl_dist( viewer.pos_abs(), critter->pos_abs() ) > MAPSIZE_X ||
                !realtime::sees_creature_sprite( viewer, here, *critter ) ) {
                continue;
            }
            const auto delta = critter->pos_abs() - viewer.pos_abs();
            const int x = std::abs( delta.x() ) < std::abs( delta.y() ) * 0.4142 ? 0 :
                          ( delta.x() > 0 ) - ( delta.x() < 0 );
            const int y = std::abs( delta.y() ) < std::abs( delta.x() ) * 0.4142 ? 0 :
                          ( delta.y() > 0 ) - ( delta.y() < 0 );
            constexpr int directions[] = { 7, 0, 1, 6, 8, 2, 5, 4, 3 };
            const int dir = directions[( y + 1 ) * 3 + x + 1];
            if( auto *person = dynamic_cast<npc *>( critter ) ) {
                seen.unique_types[dir].push_back( person );
            } else if( const auto *mon = dynamic_cast<const monster *>( critter ) ) {
                if( mon->has_flag( mon_flag_COPY_AVATAR_LOOK ) || mon->has_flag( mon_flag_COPY_SUMMONER_LOOK ) ) {
                    continue;
                }
                auto &types = seen.unique_mons[dir];
                const auto found = std::find_if( types.begin(), types.end(), [&]( const auto &row ) {
                    return row.first == mon->type;
                } );
                if( found == types.end() ) {
                    types.emplace_back( mon->type, 1 );
                } else {
                    ++found->second;
                }
            } else {
                continue;
            }
            if( dir < 8 && critter->attitude_to( viewer ) == Creature::Attitude::HOSTILE ) {
                seen.dangerous[dir] = true;
            }
        }
        // Render the status page while the observer's own compass is installed.
        const auto capture_group = [&]( const auto &keys ) {
            for( const char *key : keys ) {
                const widget_id id( key );
                if( id.is_valid() ) {
                    widget entry = id.obj();
                    widgets[key] = entry.layout( viewer, 48, 0, true );
                }
            }
        };
        capture_group( status_widgets::condition );
        capture_group( status_widgets::needs_ids );
        capture_group( status_widgets::environment );
        capture_group( status_widgets::directions );
    }
    if( manager.get_width_left() + manager.get_width_right() <= 0 ) {
        return;
    }
    const panel_layout &layout = manager.get_current_layout();
    sidebar_name = layout.name();
    size_t remaining = 256 * 1024;
    for( const window_panel &panel : layout.panels() ) {
        if( !panel.toggle || !panel.render() ) {
            continue;
        }
        if( panel.get_id() == "Map" ) {
            sidebar_map = panel.get_height() > 0;
        } else if( panel.get_widget().is_valid() ) {
            widget row = panel.get_widget().obj();
            auto value = row.layout( viewer, std::max( 1, panel.get_width() - 2 ), row._label_width );
            if( !value.empty() && value.size() <= remaining && sidebar_rows.size() < 4096 ) {
                remaining -= value.size();
                sidebar_rows.push_back( std::move( value ) );
            }
        }
    }
}

void fp3d_multiplayer::character_profile::capture( avatar &you, bool health_only )
{
    const scoped_mission_player actor( you );
    const scoped_rng_restore preserve;
    const auto add_need = [&]( const char *label, const std::pair<std::string, nc_color> &value ) {
        needs.emplace_back( label, value.first.empty() ? "—" : remove_color_tags( value.first ) );
    };
    const auto hunger = display::hunger_text_color( you );
    if( hunger.first == _( "ERROR!" ) ) {
        needs.emplace_back( fp3d_ui::text( "Hunger", "饥饿" ), std::to_string( you.get_hunger() ) );
    } else {
        add_need( fp3d_ui::text( "Hunger", "饥饿" ), hunger );
    }
    add_need( fp3d_ui::text( "Thirst", "口渴" ), display::thirst_text_color( you ) );
    add_need( fp3d_ui::text( "Sleepiness", "困倦" ), display::sleepiness_text_color( you ) );
    add_need( fp3d_ui::text( "Pain", "疼痛" ), display::pain_text_color( you ) );
    pain = you.get_perceived_pain();
    oxygen = you.oxygen;
    oxygen_max = you.get_oxygen_max();
    if( oxygen_max > 0 && ( !you.can_recover_oxygen() || oxygen < oxygen_max ) ) {
        needs.emplace_back( fp3d_ui::text( "Oxygen", "氧气" ),
                            std::to_string( oxygen ) + " / " + std::to_string( oxygen_max ) );
    }
    const bool magiclysm = fp3d_modern_ui::magiclysm_enabled();
    if( magiclysm ) {
        const int maximum = you.magic->max_mana( you );
        // update_body rounds down each three-minute tick separately.
        const bool live = get_creature_tracker().continuous_projection();
        needs.emplace_back( fp3d_ui::text( "Mana", "法力" ),
                            std::to_string( you.magic->available_mana() ) + " / " + std::to_string( maximum ) );
        needs.emplace_back( fp3d_ui::text( "Mana recovery", "法力恢复速度" ),
                            live ? string_format( fp3d_ui::text( "%.2f / s (%.1f / real hour)", "%.2f 点/秒（%.1f 点/现实小时）" ),
                                    realtime::mana_per_second( you ), 3600 * realtime::mana_per_second( you ) ) :
                            std::to_string( 20LL * mana_recovery( you, maximum, to_turns<float>( 3_minutes ) ) ) +
                            fp3d_ui::text( " / hour", " 点/小时" ) );
    }
    for( const auto &reference : you.get_effects() ) {
        const effect &status = reference.get();
        auto name = remove_color_tags( status.disp_name() );
        if( magiclysm && status.get_id().str() == "mana_fatigue" ) {
            name = fp3d_ui::text( "Mana fatigue", "魔力疲劳" );
            if( !status.is_permanent() ) {
                name += "  " + to_string_clipped( status.get_duration() );
            }
        }
        if( name.empty() ) {
            continue;
        }
        effect_parts.push_back( !status.get_bp().is_valid() ? "" : status.get_bp().id().str() );
        effects.emplace_back( std::move( name ), remove_color_tags( status.disp_desc() ) );
    }
    if( !health_only ) {
        const auto levels = you.get_all_skills();
        for( const Skill &skill : Skill::skills ) {
            if( skill.is_contextual_skill() ) {
                continue;
            }
            const auto &level = levels.get_skill_level_object( skill.ident() );
            skills.push_back( { skill.name(), skill.description(), level.level(), level.knowledgeLevel(), level.exercise() } );
        }
        std::sort( skills.begin(), skills.end(), []( const auto & a, const auto & b ) {
            return a.name < b.name;
        } );
    }
    if( &you == &get_avatar() ) {
        return;
    }
    name = you.get_name();
    if( const profession *job_type = you.get_profession() ) {
        job = job_type->gender_appropriate_name( you.male );
    }
    current = { you.get_str(), you.get_dex(), you.get_int(), you.get_per() };
    base = { you.get_str_base(), you.get_dex_base(), you.get_int_base(), you.get_per_base() };
    stamina = you.get_stamina();
    maximum = you.get_stamina_max();
    parts = you.get_all_body_parts();
    for( const auto &part : parts ) {
        body[part] = { you.get_part_hp_cur( part ), you.get_part_hp_max( part ), you.encumb( part ),
                       you.get_effect_int( efftype_id( "bleed" ), part ) };
    }
    if( !health_only ) {
        traits = you.get_mutations( false );
        starting = you.get_base_traits();
        for( const auto &id : traits ) {
            active[id] = you.has_active_mutation( id );
            mutations[id] = { you.mutation_name( id ), you.mutation_desc( id ) };
        }
    }
    capture_sidebar( you );
}

namespace fp3d_pickup_preferences
{
bool expanded( bool nearby, const item &container )
{
    const bool fallback = nearby && get_option<bool>( option );
    return container.get_var( tree_key, std::string( fallback ? "1" : "0" ) ) == "1";
}

bool expanded( bool nearby, const fp3d_multiplayer::inventory_snapshot &peer, std::uint64_t id )
{
    return peer.expanded( id, -1, nearby && get_option<bool>( option ) );
}
}

namespace fp3d_spell_mode
{
void sample_layer( bool aiming, int z )
{
    if( !selected ) {
        return;
    }
    auto &key = *selected;
    key.layer_aim = aiming && !key.automatic && key.wand.empty() &&
                    realtime::free_ground_target( spell( spell_id( key.id ) ) );
    if( !key.layer_aim ) {
        key.layer = 0;
        return;
    }
    if( !ImGui::IsMouseDown( ImGuiMouseButton_Left ) ) {
        const int step = int( ImGui::IsKeyPressed( ImGuiKey_PageUp, false ) ) -
                         int( ImGui::IsKeyPressed( ImGuiKey_PageDown, false ) );
        const int limit = std::max( 0, key.range );
        key.layer = std::clamp( key.layer + step, std::max( -limit, -OVERMAP_DEPTH - z ),
                                std::min( limit, OVERMAP_HEIGHT - z ) );
    }
}

static std::string shortcut_owner;

static cata_path shortcut_file()
{
    // Keep save names and network identifiers out of filesystem paths.
    uint64_t key = 14695981039346656037ULL;
    for( unsigned char c : shortcut_owner ) {
        key = ( key ^ c ) * 1099511628211ULL;
    }
    return PATH_INFO::config_dir_path() / ( "spell_keys_" + std::to_string( key ) + ".json" );
}

void load_shortcuts( const std::string &owner )
{
    shortcuts = {};
    shortcut_owner = owner;
    if( owner.empty() ) {
        return;
    }
    decltype( shortcuts ) restored;
    if( read_from_file_optional_json( shortcut_file(), [&]( const JsonValue &value ) {
        const auto data = value.get_object();
        data.allow_omitted_members();
        if( data.get_string( "owner" ) != owner ) {
            return;
        }
        for( const JsonObject row : data.get_array( "keys" ) ) {
            row.allow_omitted_members();
            const int slot = row.get_int( "slot" );
            const spell_id id( row.get_string( "spell" ) );
            if( slot < 0 || slot >= static_cast<int>( restored.size() ) || !id.is_valid() || id.is_null() ) {
                continue;
            }
            selection key;
            key.id = id.str();
            key.wand = row.get_string( "source", "" );
            key.name = spell( id ).name();
            key.level = row.get_int( "level" );
            key.moves = row.get_int( "moves" );
            key.cost = row.get_int( "cost" );
            key.range = std::clamp( row.get_int( "range" ), 0, 1000 );
            key.failure = row.get_int( "failure" );
            key.automatic = row.get_bool( "auto" );
            key.price = row.get_string( "price" );
            restored[slot] = std::move( key );
        }
    } ) ) {
        shortcuts = std::move( restored );
    }
}

bool save_shortcuts()
{
    if( shortcut_owner.empty() ) {
        return false;
    }
    return write_to_file( shortcut_file(), [&]( std::ostream &stream ) {
        JsonOut out( stream );
        out.start_object();
        out.member( "owner", shortcut_owner );
        out.member( "keys" );
        out.start_array();
        for( size_t i = 0; i < shortcuts.size(); ++i ) {
            const auto &key = shortcuts[i];
            if( !key ) {
                continue;
            }
            out.start_object();
            out.member( "slot", i );
            out.member( "spell", key->id );
            out.member( "source", key->wand );
            out.member( "level", key->level );
            out.member( "moves", key->moves );
            out.member( "cost", key->cost );
            out.member( "range", key->range );
            out.member( "failure", key->failure );
            out.member( "auto", key->automatic );
            out.member( "price", key->price );
            out.end_object();
        }
        out.end_array();
        out.end_object();
    }, nullptr );
}
} // namespace fp3d_spell_mode

fp3d_spell_mode::book fp3d_spell_mode::capture( avatar &who )
{
    const scoped_rng_restore preserve;
    if( get_creature_tracker().continuous_projection() && !who.activity ) {
        realtime::prepare_peer_spellbook( who );
    }
    book result;
    result.mana = who.magic->available_mana();
    result.maximum = who.magic->max_mana( who );
    if( get_creature_tracker().continuous_projection() && fp3d_modern_ui::magiclysm_enabled() ) {
        for( const auto &type : realtime::equipped_spell_sources( who ) ) {
            if( const auto wand = realtime::wand_spell( who, type ) ) {
                const auto source = realtime::equipped_cast_source( who, type );
                const int cost = realtime::aimed_consumable( type ) ? 1 : source->type->charges_to_use();
                result.spells.push_back( { wand->id().str(), wand->get_level(), cost,
                                           spell( wand->id() ).casting_time( who ), wand->range( who ),
                                           0, false, false, true, type } );
            }
        }
    }
    for( const spell_id &id : who.magic->spells() ) {
        const spell &sp = who.magic->get_spell( id );
        const int range = realtime::ui_spell_range( who, sp );
        result.spells.push_back( { id.str(), sp.get_level(), sp.energy_cost( who ),
                                   sp.casting_time( who ), range,
                                   static_cast<int>( std::round( 100 * sp.spell_fail( who ) ) ),
                                   who.magic->is_favorite( id ), realtime::script_aim( id.str() ) || range <= 0 ||
                                   sp.is_valid_target( spell_target::none ) || sp.has_flag( spell_flag::RANDOM_TARGET ) } );
    }
    return result;
}

namespace fp3d_modern_ui
{
namespace
{
namespace palette = fp3d_survival_style;
bool resume_after_activity = false;

const char *install_gunmod_label()
{
    return fp3d_ui::text( "Gun modification", "枪械改造" );
}

const char *stow_held_item_label()
{
    return fp3d_ui::text( "Stow in a suitable pocket", "放到背包合适位置" );
}

// Fade UI surfaces independently from foreground labels, icons and outlines.
class scoped_surface_opacity
{
    public:
        scoped_surface_opacity( float surface, float popup ) {
            for( ImGuiCol slot : slots ) {
                ImVec4 tint = ImGui::GetStyleColorVec4( slot );
                const bool floating = slot == ImGuiCol_PopupBg || slot == ImGuiCol_TitleBg ||
                                      slot == ImGuiCol_TitleBgActive || slot == ImGuiCol_TitleBgCollapsed;
                tint.w *= floating ? popup : surface;
                if( slot == ImGuiCol_ScrollbarBg ) {
                    tint = ImVec4( .045f, .06f, .085f, .9f );
                } else if( slot == ImGuiCol_ScrollbarGrab ) {
                    tint = ImVec4( .88f, .70f, .31f, 1.f );
                } else if( slot == ImGuiCol_ScrollbarGrabHovered || slot == ImGuiCol_ScrollbarGrabActive ) {
                    tint = ImVec4( 1.f, .9f, slot == ImGuiCol_ScrollbarGrabActive ? .8f : .45f, 1.f );
                }
                ImGui::PushStyleColor( slot, tint );
            }
        }

        ~scoped_surface_opacity() {
            ImGui::PopStyleColor( sizeof( slots ) / sizeof( slots[0] ) );
        }

        scoped_surface_opacity( const scoped_surface_opacity & ) = delete;
        scoped_surface_opacity &operator=( const scoped_surface_opacity & ) = delete;

    private:
        static constexpr ImGuiCol slots[] = {
            ImGuiCol_PopupBg, ImGuiCol_Button, ImGuiCol_ButtonHovered, ImGuiCol_ButtonActive,
            ImGuiCol_FrameBg, ImGuiCol_FrameBgHovered, ImGuiCol_FrameBgActive,
            ImGuiCol_Header, ImGuiCol_HeaderHovered, ImGuiCol_HeaderActive,
            ImGuiCol_TitleBg, ImGuiCol_TitleBgActive, ImGuiCol_TitleBgCollapsed,
            ImGuiCol_ScrollbarBg, ImGuiCol_ScrollbarGrab, ImGuiCol_ScrollbarGrabHovered,
            ImGuiCol_ScrollbarGrabActive, ImGuiCol_TextSelectedBg, ImGuiCol_Tab,
            ImGuiCol_TabHovered, ImGuiCol_TabSelected, ImGuiCol_TabDimmed,
            ImGuiCol_TabDimmedSelected, ImGuiCol_TableHeaderBg, ImGuiCol_TableRowBg,
            ImGuiCol_TableRowBgAlt
        };
};

ImU32 health_tint( float remaining )
{
    return remaining <= .25f ? palette::danger : remaining <= .60f ? palette::warning : palette::normal;
}

void ratio_bar( float ratio, ImU32 tint )
{
    ImGui::PushStyleColor( ImGuiCol_PlotHistogram, palette::color( tint ) );
    ImGui::ProgressBar( std::clamp( ratio, 0.f, 1.f ), ImVec2( -1, 6 ), "" );
    ImGui::PopStyleColor();
}

bool detail_row( const char *label, bool chosen, float height = 0.f )
{
    ImGui::PushStyleColor( ImGuiCol_Header, ImGui::GetStyleColorVec4( ImGuiCol_HeaderActive ) );
    const bool pressed = ImGui::Selectable( label, chosen, 0, ImVec2( 0, height ) );
    ImGui::PopStyleColor();
    if( ImGui::CalcTextSize( label ).x > ImGui::GetItemRectSize().x ) {
        ImGui::SetItemTooltip( "%s", label );
    }
    return pressed;
}

std::string equipment_name( const item &object )
{
    auto segments = tname::default_tname;
    segments.reset( tname::segments::DURABILITY );
    return remove_color_tags( object.tname( 1, segments ) );
}

int remembered_page = 0;
constexpr int mutations_page = 9;
constexpr int bionics_page = 10;
constexpr int styles_page = 11;
constexpr int bestiary_page_index = 12;
constexpr int magiclysm_page_index = 13;
constexpr int bestiary_kills_category = -1;

bool yellow_button( const char *label, const ImVec2 &size = ImVec2( 0, 0 ) )
{
    ImGui::PushStyleColor( ImGuiCol_Text, palette::color( palette::accent ) );
    const bool pressed = ImGui::Button( label, size );
    ImGui::PopStyleColor();
    return pressed;
}

bool outlined_yellow_button( const char *label, float scale )
{
    ImVec4 gold = palette::color( palette::accent );
    gold.w = .85f;
    ImGui::PushStyleColor( ImGuiCol_Border, gold );
    ImGui::PushStyleVar( ImGuiStyleVar_FrameBorderSize, std::max( 1.f, scale ) );
    const bool pressed = yellow_button( label );
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
    return pressed;
}

bool yellow_small_button( const char *label )
{
    ImGui::PushStyleColor( ImGuiCol_Text, palette::color( palette::accent ) );
    const bool pressed = ImGui::SmallButton( label );
    ImGui::PopStyleColor();
    return pressed;
}

using fp3d_abilities::ability_request;
using fp3d_abilities::bionic_control;
using fp3d_abilities::bionic_request;

class panel : public cataimgui::window
{
        avatar &you;
        map &here;
        std::shared_ptr<fp3d_multiplayer::inventory_snapshot> peer;
        fp3d_inventory::model view;
        std::optional<tripoint_abs_ms> pickup_target;
        bool pickup_mode;
        bool cabin_cargo;
        bool thinking_pose = false;
        bool showing_panel = false;
        bool live_world = false;
        std::optional<tripoint_abs_ms> crafting_position;
        std::map<std::string, SDL_Texture_Ptr> icons;
        unsigned icon_revision = fp3d_materials::revision();
        SDL_Texture_Ptr background;
        std::set<size_t> selected;
        struct placement_request {
            std::vector<size_t> rows;
            int quantity = 0;
            std::string label;
            tripoint_abs_ms origin;
            std::map<tripoint_abs_ms, fp3d_inventory::pickup_site> sites;
        };
        std::optional<placement_request> placing;
        std::uint64_t seen_health = 0;
        struct pickup_source {
            std::string name;
            std::string sprite;
            std::optional<size_t> group;
            std::optional<tripoint_abs_ms> tile;
            std::optional<fp3d_inventory::pickup_site> site;
        };
        std::vector<pickup_source> pickup_sources;
        struct search_results {
            std::string query;
            int category = -1;
            int order = -1;
            std::vector<size_t> rows;
        };
        std::map<size_t, search_results> filtered_groups;
        size_t pickup_source_index = 0;
        bool pickup_source_changed = false;
        bool reveal_pickup_source = false;
        std::optional<size_t> reveal_pickup_row;
        bool collect_pickup_rows = false;
        std::vector<size_t> pickup_rows;
        std::shared_ptr<fp3d_inventory::placement_receipt> pickup_focus;
        std::map<std::string, SDL_Texture_Ptr> pickup_icons;
        std::optional<ImVec2> marquee_origin;
        ImGuiID marquee_window = 0;
        std::optional<ImRect> marquee;
        std::optional<size_t> double_click_row;
        bool drawing_inventory_rows = false;
        bool selecting_nearby_rows = false;
        std::set<size_t> marquee_selection;
        std::set<size_t> marquee_base;
        bool quick_hand = false;
        bool choose_container = false;
        bool choose_weapon = false;
        std::string wield_search;
        bool reorder_pending = false;
        std::string mine_search;
        std::string near_search;
        std::string skill_search;
        bool bestiary_loaded = false;
        std::vector<fp3d_bestiary::record> bestiary;
        int bestiary_category = 0;
        std::string local_spell_search;
        bool local_favorite_spells_only = false;
        std::string bestiary_search;
        std::string bestiary_selected_id;
        SDL_Texture_Ptr bestiary_icon;
        std::string bestiary_icon_id;
        std::vector<std::pair<std::string, std::string>> needs;
        std::vector<std::pair<std::string, std::string>> effects;
        using skill_row = fp3d_multiplayer::character_profile::skill_row;
        struct skill_line {
            std::string name;
            std::string label;
            std::string description;
            int exercise;
        };
        std::vector<skill_line> skills;
        bool character_dirty = true;
        bool recipes_loaded = false;
        std::map<crafting_category_id, std::string> recipe_categories;
        std::set<std::string> recipe_skills;
        using filter_key = std::tuple<std::string, std::string, std::optional<crafting_category_id>, bool, int>;
        std::optional<filter_key> filtered_by;
        std::vector<size_t> filtered_recipes;
        std::vector<fp3d_crafting::entry> recipes;
        std::string recipe_search;
        std::string recipe_skill;
        std::vector<fp3d_crafting::detail_row> recipe_details;
        size_t selected_recipe = 0;
        int crafting_batch = 1;
        bool favorite_recipes_only = false;
        bool craftable_only = false;
        int checked_batch = 0;
        std::set<recipe_id> ready_recipes;
        std::optional<crafting_category_id> recipe_category;
        std::optional<std::pair<recipe_id, bool>> pending_recipe_favorite;
        bool journal_loaded = false;
        fp3d_journal::model journal;
        int mission_state = 0;
        int selected_mission = -1;
        int selected_person = -1;
        std::set<int> lesson_students;
        std::string people_search;
        std::string mission_search;
        std::uint64_t shown_build_offer = 0;
        int selected_build_site = -1;
        fp3d_construction::peer_decision build_decision;
        bool projects_loaded = false;
        std::vector<fp3d_construction::project> projects;
        std::string project_search;
        std::string project_category;
        std::vector<fp3d_crafting::detail_row> project_details;
        size_t selected_project = 0;
        bool peer_build_jump = false; // Opened via the guest's burrowing mutation.
        int mine_category = 0;
        int near_category = 0;
        int sort_order = 0;
        int small_tab = 1;
        int side_page = 0;
        int serving_category = 0;
        std::string gear_part;
        int character_page = 0;
        int inspected_stat = 0;
        bodypart_id inspected_part;
        trait_id inspected_trait;
        item_location inspected_gear;
        SDL_Texture_Ptr character_portrait;
        unsigned portrait_revision = 0;
        bool portrait_checked = false;
        bool map_loaded = false;
        fp3d_map::model map_view;
        fp3d_map::sightings local_sightings;
        double next_observation = 0;
        SDL_Texture_Ptr overmap_image;
        SDL_Texture_Ptr sidebar_minimap;
        const SDL_Renderer_Ptr *panel_renderer = nullptr;
        GeometryRenderer_Ptr sidebar_geometry;
        std::unique_ptr<pixel_minimap> observed_map;
        std::chrono::steady_clock::time_point redraw_minimap{};
        unsigned overmap_icons_revision = 0;
        tripoint_abs_omt map_center;
        std::optional<tripoint_abs_omt> map_selection;
        int map_radius = 32;
        fp3d_map::free_view map_camera;
        bool show_map_route = true;
        std::optional<map_travel> pending_travel;
        std::optional<tripoint_abs_omt> note_edit_position;
        std::string note_draft;
        int note_color_choice = 0;
        std::optional<tripoint_abs_omt> map_context_position;
        tripoint_abs_omt map_drag_anchor;
        ImVec2 map_drag_start = ImVec2( 0, 0 );
        std::string note_status;
        bool confirm_note_delete = false;
        std::optional<std::pair<tripoint_abs_omt, std::string>> pending_note;
        int more_section = 0;
        std::uint64_t local_survey = 0;
        std::vector<fp3d_construction::project> zone_projects;
        bool zone_second_corner = false;
        bool confirm_zone_remove = false;
        std::optional<fp3d_ui::color_overrides> color_edits;
        std::string color_source = "c_white";
        std::string color_status;
        std::vector<cata_path> palette_templates;
        std::vector<cata_path> palette_themes;
        std::optional<cata_path> selected_theme;
        std::optional<std::string> diary_draft;
        bool diary_append = false;
        bool diary_confirm = false;
        std::uint64_t diary_seen = 0;
        std::chrono::steady_clock::time_point diary_wait{};
        fp3d_multiplayer::guest_diary_export diary_export;
        std::optional<ability_request> pending_ability;
        std::optional<self_treatment> pending_treatment;
        std::optional<gunmod_install> pending_gunmod;
        fp3d_gun_bench bench;
        std::optional<study_book> pending_study;
        std::optional<browse_device> pending_browse;
        std::optional<realtime::device_job> pending_files;
        struct file_row {
            std::string name;
            std::string size;
            item_location file;
            bool available;
            bool checked = false;
        };
        std::vector<file_row> file_rows;
        std::optional<realtime::device_job> file_batch;
        std::vector<file_row> device_queue_rows;
        item_location queue_reader;
        efile_action queue_operation = EF_INVALID;
        std::optional<realtime::container_unload> pending_unload;
        std::optional<realtime::liquid_pour> pending_pour;
        struct peer_pour_drop {
            size_t row;
            size_t offer;
            std::uint64_t revision;
            std::uint64_t item_revision;
            int limit;
            int quantity;
        };
        std::optional<peer_pour_drop> peer_pour_confirmation;
        bool open_peer_pour_confirmation = false;
        std::optional<realtime::open_seal> pending_seal;
        bool ability_in_progress = false;
        bool messages_loaded = false;
        std::vector<Messages::recent_message_info> messages;
        std::vector<std::string> message_previews;
        std::string message_search;
        std::string action_message;
        bool direct_action_completed = false;
        bool activity_pending = false;
        bool native_prompt_open = false;
        size_t selected_message = 0;
        int popup_quantity = 1;
        int popup_unload_quantity = 1;
        std::optional<size_t> popup_unload_row;
        int popup_pour_quantity = 0;
        int popup_heat_quantity = 0;
        int popup_ground_quantity = 0;
        std::vector<std::pair<std::string, realtime::liquid_pour>> popup_ground;
        std::optional<realtime::container_unload> popup_unload;
        realtime::seal_choices popup_seals;
        std::vector<realtime::craft_tank_choice> popup_craft_tanks;
        std::set<size_t> popup_documents;
        std::optional<size_t> document_reader;
        std::optional<size_t> robot_controller;
        std::uint64_t document_revision = 0;
        item_location popup_owner;
        std::vector<std::pair<std::string, realtime::liquid_pour>> popup_pours;
        bool details_open = false;
        bool open_use = false;
        item_location use_item;
        int deployment_heading = 0;
        std::vector<fp3d_inventory::use_option> item_uses;
        bool open_details = false;
        bool scroll_details_to_top = false;
        std::string details_text;
        float scale = 1;
        float font_multiplier = 1;
        std::optional<int> preview_scale;
        float surface_opacity = 1.f;

        ImU32 surface_color( ImU32 tint ) const {
            return ImGui::GetColorU32( tint, surface_opacity );
        }
        std::optional<fp3d_inventory::operation> result;
        use_browser local_use;
        use_browser &browser() {
            return peer ? peer->use_menu : local_use;
        }
        std::function<bool( const item_location & )> native_drop;
        use_denial native_denial;
        item_location native_choice;
        std::map<const item *, std::string> use_denials;
        bool purification_choices( const item_location &tablet, size_t index ) {
            if( peer ? index >= peer->details.size() || peer->details[index].sprite != "pur_tablets" :
                !tablet || tablet->typeId() != itype_id( "pur_tablets" ) ) {
                return false;
            }
            bool found = false;
            for( size_t i = 0; i < view.entries.size(); ++i ) {
                const auto &entry = view.entries[i];
                const int amount = peer ? peer->details[i].untreated_water :
                                   fp3d_inventory::untreated_water( entry.location, you, here );
                if( amount <= 0 ) {
                    continue;
                }
                found = true;
                const int needed = water_tablet_dose::required( amount,
                                   water_tablet_dose::capacity( peer ? nullptr : tablet.get_item() ) );
                const auto label = string_format( fp3d_ui::text( "Purify %s (%d water, %d tablets) · %s",
                                                  "净化 %s（%d 份水，需 %d 片） · %s" ),
                                                  remove_color_tags( entry.name ), amount, needed,
                                                  remove_color_tags( entry.group ) );
                ImGui::PushID( static_cast<int>( i ) );
                if( ImGui::MenuItem( label.c_str(), nullptr, false, !activity_pending ) ) {
                    if( peer ) {
                        peer->request( index, "purify", static_cast<int>( i ) );
                    } else {
                        fp3d_inventory::operation action;
                        action.kind = fp3d_inventory::operation_kind::use;
                        action.items.emplace_back( tablet, 1 );
                        action.destination = entry.location;
                        action.use_method = fp3d_inventory::purify_selected;
                        result = std::move( action );
                        if( !live_world ) {
                            is_open = false;
                        }
                    }
                    ImGui::CloseCurrentPopup();
                }
                ImGui::PopID();
            }
            if( !found ) {
                ImGui::TextDisabled( "%s", fp3d_ui::text( "No open container of untreated water nearby.",
                                     "随身或附近没有装生水的未密封容器。" ) );
            }
            return true;
        }

        void open_item_uses( size_t index ) {
            if( peer ) {
                peer->request( index, "use_options" );
            } else {
                use_item = view.entries[index].location;
                item_uses = menu_use_options( use_item );
                open_use = true;
            }
        }
        void submit( fp3d_inventory::operation_kind kind, size_t index, item_location destination = {},
                     int quantity = 0, std::optional<tripoint_abs_ms> tile = std::nullopt, bool vehicle = false,
                     int pocket_index = -1, bool strict_destination = false,
                     bool container_icon = false ) {
            const bool focus_source = container_icon && tile && !view.entries[index].nearby &&
                                      !view.entries[index].equipped;
            if( peer ) {
                using op = fp3d_inventory::operation_kind;
                switch( kind ) {
                    case op::disassemble: peer->request( index, "disassemble", quantity ); break;
                    case op::wield: peer->request( index, "wield" ); break;
                    case op::stow: peer->request( index, "stow" ); break;
                    case op::wear: peer->request( index, "wear" ); break;
                    case op::takeoff: peer->request( index, "takeoff" ); break;
                    case op::pickup:
                        if( quantity > 0 ) {
                            peer->request( index, "pickup", quantity );
                        } else {
                            peer->pickup_selection( view, index, selected );
                        }
                        break;
                    case op::drop: peer->request( index, "drop", quantity ); break;
                    case op::place: {
                        if( !tile || index >= view.entries.size() ) {
                            break;
                        }
                        const auto target = std::find_if( peer->placements.begin(), peer->placements.end(),
                        [&]( const auto &placement ) {
                            return placement.position == *tile && placement.cargo == vehicle;
                        } );
                        if( target == peer->placements.end() ) {
                            action_message = _( "The destination container is no longer available." );
                            break;
                        }
                        std::vector<size_t> rows;
                        if( selected.count( index ) && selected.size() > 1 ) {
                            rows.assign( selected.begin(), selected.end() );
                            quantity = 0;
                        } else if( quantity <= 0 ) {
                            quantity = ImGui::GetIO().KeyShift ? peer->details[index].count : 1;
                        }
                        peer->request( index, "place", static_cast<int>( target - peer->placements.begin() ),
                                       quantity, rows, -1, 0, focus_source );
                        break;
                    }
                    default: break;
                }
                return;
            }
            if( activity_pending ) {
                action_message = live_world ?
                                 fp3d_ui::text( "Finish or cancel the current action first.", "请先完成或取消当前动作。" ) :
                                 fp3d_ui::text( "Transferring items. Please wait.", "正在转移物品，请稍候。" );
                return;
            }
            fp3d_inventory::operation action;
            action.kind = kind;
            action.destination = destination;
            action.destination_tile = tile;
            action.to_vehicle = vehicle;
            action.destination_pocket = pocket_index;
            action.strict_destination = strict_destination;
            if( focus_source ) {
                const auto group = fp3d_inventory::pickup_source_group( view, { *tile, vehicle } );
                const auto source = std::find_if( pickup_sources.begin(), pickup_sources.end(),
                [&]( const auto &entry ) { return entry.group == group; } );
                if( !group || source == pickup_sources.end() || !source->site ) {
                    action_message = _( "The destination container is no longer available." );
                    return;
                }
                action.pickup_focus = std::make_shared<fp3d_inventory::placement_receipt>(
                                            fp3d_inventory::placement_receipt{ { *tile, vehicle }, *source->site } );
            }
            if( selected.count( index ) && !( ( placing || focus_source ) && selected.size() == 1 ) &&
                ( kind != fp3d_inventory::operation_kind::insert || selected.size() > 1 ) &&
                ( kind == fp3d_inventory::operation_kind::pickup ||
                                             kind == fp3d_inventory::operation_kind::drop || kind == fp3d_inventory::operation_kind::insert ||
                                             kind == fp3d_inventory::operation_kind::place ) ) {
                for( size_t id : selected ) {
                    if( view.entries[id].corpse_busy ||
                        ( kind == fp3d_inventory::operation_kind::pickup && !view.entries[id].nearby ) ||
                        ( kind == fp3d_inventory::operation_kind::drop && view.entries[id].nearby ) ) {
                        continue;
                    }
                    auto loc = view.entries[id].location;
                    if( loc ) {
                        const auto amount = browser().quantities.find( id );
                        action.items.emplace_back( loc, browser().dropping && amount != browser().quantities.end() ?
                                                   amount->second : loc->count() );
                    }
                }
            } else {
                auto loc = view.entries[index].location;
                if( loc ) {
                    action.items.emplace_back( loc,
                                               quantity > 0 ? quantity : ImGui::GetIO().KeyShift ? loc->count() : 1 );
                }
            }
            if( kind != fp3d_inventory::operation_kind::insert && action.items.size() > 1 ) {
                const drop_locations dragged = action.items;
                action.items.remove_if( [&]( const drop_location &part ) {
                    auto ancestor = part.first;
                    while( ancestor.has_parent() ) {
                        ancestor = ancestor.parent_item();
                        if( std::any_of( dragged.begin(), dragged.end(), [&]( const drop_location &other ) {
                            return ancestor == other.first;
                        } ) ) {
                            return true;
                        }
                    }
                    return false;
                } );
            }
            action.best_effort = action.items.size() > 1;
            // A liquid row represents the fluid, not its bottle. Never send it
            // through the solid-item path or silently pour into another pocket.
            using op = fp3d_inventory::operation_kind;
            if( live_world && ( kind == op::insert || kind == op::pickup || kind == op::place ||
                                kind == op::drop || kind == op::wield || kind == op::wear ) &&
                std::any_of( action.items.begin(), action.items.end(), []( const auto &part ) {
                    return part.first && part.first->made_of( phase_id::LIQUID );
                } ) ) {
                if( kind == op::insert && !action.best_effort && destination ) {
                    if( auto plan = realtime::plan_liquid_pour( you, action.items.front().first,
                                    destination, pocket_index ) ) {
                        pending_pour = std::move( plan );
                        return;
                    }
                }
                action_message = fp3d_ui::text( "Drag one liquid to a compatible container or a specific pocket.",
                                                 "请将单种液体拖到可盛装它的容器或指定口袋中。" );
                return;
            }
            if( kind == fp3d_inventory::operation_kind::insert && !action.best_effort ) {
                std::string error;
                if( !fp3d_inventory::can_insert( action, you, here, error ) ) {
                    action_message = std::move( error );
                    return;
                }
            }
            const bool held_items = !action.items.empty() &&
                                    std::all_of( action.items.begin(), action.items.end(), [&]( const auto &part ) {
                return part.first.held_by( you );
            } );
            if( kind == fp3d_inventory::operation_kind::drop && !held_items ) {
                action_message = fp3d_ui::text( "Use Move to nearby source for items you aren't carrying.", "附近物品不能直接放下，请使用移动到附近来源。" );
                return;
            }
            const bool immediate = ( kind == fp3d_inventory::operation_kind::drop && held_items ) ||
                                   kind == fp3d_inventory::operation_kind::insert ||
                                   kind == fp3d_inventory::operation_kind::place ||
                                   kind == fp3d_inventory::operation_kind::pickup ||
                                   kind == fp3d_inventory::operation_kind::wield ||
                                   kind == fp3d_inventory::operation_kind::stow ||
                                   kind == fp3d_inventory::operation_kind::wear ||
                                   kind == fp3d_inventory::operation_kind::takeoff;
            result = std::move( action );
            if( !immediate ) {
                is_open = false;
            }
        }
        void peer_drop_into_item( size_t index, int owner, int pocket ) {
            if( !peer->pending.empty() || owner < 0 || static_cast<size_t>( owner ) >= peer->details.size() ||
                index >= peer->details.size() || index == static_cast<size_t>( owner ) ) {
                return;
            }
            std::vector<size_t> rows{ index };
            if( selected.count( index ) && selected.size() > 1 ) {
                rows.assign( selected.begin(), selected.end() );
            }
            rows.erase( std::remove_if( rows.begin(), rows.end(), [&]( size_t row ) {
                return row >= peer->details.size() || view.entries[row].corpse_busy;
            } ), rows.end() );
            if( rows.empty() ) {
                return;
            }
            const bool liquid = std::any_of( rows.begin(), rows.end(), [&]( size_t row ) {
                return ( peer->details[row].actions & fp3d_multiplayer::inventory_snapshot::detail::liquid ) != 0;
            } );
            if( liquid ) {
                const auto offer = rows.size() == 1 ? peer->pour_offer( index, owner, pocket ) : std::nullopt;
                if( !offer ) {
                    action_message = fp3d_ui::text( "Drag one liquid to a compatible container or a specific pocket.",
                                                      "请将一种液体拖到兼容的容器或指定口袋。" );
                    return;
                }
                const int limit = peer->details[index].fill_targets[*offer].second.amount;
                peer_pour_confirmation = peer_pour_drop{ index, *offer, peer->revision,
                                          peer->item_revision, limit, limit };
                open_peer_pour_confirmation = true;
                return;
            }
            const int quantity = rows.size() > 1 ? 0 : ImGui::GetIO().KeyShift ?
                                 peer->details[index].count : 1;
            peer->request( index, "insert", owner, pocket, rows, -1, quantity );
        }
        void draw_peer_pour_confirmation() {
            const char *title = fp3d_ui::text( "Pour into this pocket", "倒入指定口袋" );
            if( std::exchange( open_peer_pour_confirmation, false ) ) {
                ImGui::OpenPopup( title );
            }
            if( !ImGui::BeginPopupModal( title, nullptr, ImGuiWindowFlags_AlwaysAutoResize |
                                         ImGuiWindowFlags_NoSavedSettings ) ) {
                return;
            }
            auto &drop = peer_pour_confirmation;
            if( !drop ) {
                ImGui::CloseCurrentPopup();
                ImGui::EndPopup();
                return;
            }
            if( !peer || drop->revision != peer->revision ||
                drop->item_revision != peer->item_revision ) {
                action_message = fp3d_ui::text( "Items changed. Drag the liquid again.",
                                                  "物品已变化，请重新拖放液体。" );
                drop.reset();
                ImGui::CloseCurrentPopup();
                ImGui::EndPopup();
                return;
            }
            ImGui::TextWrapped( "%s", peer->details[drop->row].fill_targets[drop->offer].first.c_str() );
            ImGui::SetNextItemWidth( 145.f * scale );
            ImGui::InputInt( fp3d_ui::text( "Amount", "数量" ), &drop->quantity );
            drop->quantity = std::clamp( drop->quantity, 1, drop->limit );
            if( yellow_button( fp3d_ui::text( "Pour", "倒入" ) ) ) {
                peer->request( drop->row, "pour", static_cast<int>( drop->offer ), drop->quantity );
                drop.reset();
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            if( yellow_button( fp3d_ui::text( "Cancel", "取消" ) ) ||
                ImGui::IsKeyPressed( ImGuiKey_Escape, false ) ) {
                drop.reset();
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
        void accept_drop( fp3d_inventory::operation_kind kind, item_location destination,
                          std::optional<tripoint_abs_ms> tile, bool vehicle, int pocket_index,
                          bool strict_destination, int peer_owner = -1, bool container_icon = false ) {
            if( const auto *payload = ImGui::AcceptDragDropPayload( "FP3D_ITEM" ) ) {
                if( payload->IsDelivery() && payload->DataSize == static_cast<int>( sizeof( size_t ) ) ) {
                    const size_t index = *static_cast<const size_t *>( payload->Data );
                    if( index < view.entries.size() &&
                        ( kind != fp3d_inventory::operation_kind::pickup || view.entries[index].nearby ) ) {
                        if( peer && peer_owner >= 0 ) {
                            peer_drop_into_item( index, peer_owner, pocket_index );
                        } else {
                            submit( kind, index, destination, 0, tile, vehicle, pocket_index,
                                    strict_destination, container_icon );
                        }
                    }
                }
            }
            ImGui::EndDragDropTarget();
        }
        void target( fp3d_inventory::operation_kind kind, item_location destination = {},
                     std::optional<tripoint_abs_ms> tile = std::nullopt, bool vehicle = false,
                     int pocket_index = -1, bool strict_destination = false,
                     int peer_owner = -1, bool container_icon = false ) {
            if( ImGui::BeginDragDropTarget() ) {
                accept_drop( kind, destination, tile, vehicle, pocket_index, strict_destination, peer_owner,
                             container_icon );
            }
        }
        void item_background( const ImVec2 &min, const ImVec2 &max, bool parent,
                              bool hovered, bool chosen ) const {
            ImDrawList *draw = ImGui::GetWindowDrawList();
            const float rounding = 3 * scale;
            const ImU32 fill = chosen ? palette::selected : hovered ? palette::hover :
                               parent ? palette::container : palette::item;
            draw->AddRectFilled( min, max, surface_color( fill ), rounding );
            if( chosen ) {
                draw->AddRect( min, max, palette::accent, rounding );
            }
            if( parent ) {
                draw->AddRectFilled( ImVec2( min.x + 2 * scale, min.y + 3 * scale ),
                                     ImVec2( min.x + 4 * scale, max.y - 3 * scale ),
                                     palette::accent, scale );
            }
        }


        SDL_Texture *inventory_icon( const item &object ) {
            return inventory_icon( object.typeId().str(), object.has_itype_variant() ? object.itype_variant().id : "" );
        }
        SDL_Texture *inventory_icon( const std::string &id, const std::string &variant ) {
            const auto revision = fp3d_materials::revision();
            if( icon_revision != revision ) {
                icons.clear();
                icon_revision = revision;
            }
            const std::string key = id + variant;
            const auto [entry, added] = icons.try_emplace( key );
            if( added ) {
                fp3d_snapshot::sprite image;
                image.kind = fp3d_snapshot::sprite_kind::held_item;
                image.id = id;
                image.variant = variant;
                entry->second = fp3d_materials::item_icon( image );
            }
            return entry->second.get();
        }

        float indent_tree_row( int depth ) const {
            const float step = std::min( 20.f * scale, ImGui::GetContentRegionAvail().x / 21.f );
            ImGui::SetCursorPosX( ImGui::GetCursorPosX() + depth * step );
            return step;
        }

        void tree_guides( const ImVec2 &min, const ImVec2 &max, float step, bool has_next,
                          const std::vector<bool> &tracks, bool has_open_children ) const {
            ImDrawList *draw = ImGui::GetWindowDrawList();
            const float mid = ( min.y + max.y ) / 2;
            const float gap = ImGui::GetStyle().ItemSpacing.y / 2;
            const float root = min.x - tracks.size() * step;
            const auto branch = [&]( size_t level ) {
                return root + ( level - .55f ) * step;
            };
            const auto line = [&]( float x1, float y1, float x2, float y2 ) {
                draw->AddLine( ImVec2( x1, y1 ), ImVec2( x2, y2 ), palette::selected, 1.1f * scale );
            };
            for( size_t level = 1; level < tracks.size(); ++level ) {
                if( tracks[level] ) {
                    line( branch( level ), min.y - gap, branch( level ), max.y + gap );
                }
            }
            if( !tracks.empty() ) {
                const float x = branch( tracks.size() );
                line( x, min.y - gap, x, has_next ? max.y + gap : mid );
                line( x, mid, min.x, mid );
            }
            if( has_open_children ) {
                const float x = branch( tracks.size() + 1 );
                line( x, max.y, x, max.y + gap );
            }
        }

        void row_arrow( const ImVec2 &min, float center_y, bool expanded ) const {
            const float x = min.x + 12 * scale;
            const float r = 3.4f * scale;
            ImDrawList *draw = ImGui::GetWindowDrawList();
            if( expanded ) {
                draw->PathLineTo( ImVec2( x - r, center_y - r * .55f ) );
                draw->PathLineTo( ImVec2( x, center_y + r * .55f ) );
                draw->PathLineTo( ImVec2( x + r, center_y - r * .55f ) );
            } else {
                draw->PathLineTo( ImVec2( x - r * .55f, center_y - r ) );
                draw->PathLineTo( ImVec2( x + r * .55f, center_y ) );
                draw->PathLineTo( ImVec2( x - r * .55f, center_y + r ) );
            }
            draw->PathStroke( palette::accent, ImDrawFlags_None, 1.25f * scale );
        }

        void tree_row_label( const ImVec2 &min, const ImVec2 &max, float x, float center_y,
                             const std::string &name, const std::string &suffix,
                             const std::string &right, ImU32 tint,
                             const std::string &durability = {} ) const {
            ImDrawList *draw = ImGui::GetWindowDrawList();
            const float text_y = center_y - ImGui::GetFontSize() / 2;
            const float right_x = max.x - 8 * scale - ImGui::CalcTextSize( right.c_str() ).x;
            const bool show_right = !right.empty() && right_x >= x + 32 * scale;
            const float limit = show_right ? right_x - 8 * scale : max.x - 8 * scale;
            const auto damage = split_by_color( durability );
            float damage_width = 0.f;
            for( const auto &segment : damage ) {
                damage_width += ImGui::CalcTextSize( remove_color_tags( segment ).c_str() ).x;
            }
            const float width = limit - x - ImGui::CalcTextSize( suffix.c_str() ).x - damage_width;
            if( width > 1.f ) {
                const char *end = name.c_str();
                ImGui::GetFont()->CalcTextSizeA( ImGui::GetFontSize(), width, 0, name.c_str(), nullptr, &end );
                const std::string label = std::string( name.c_str(), end ) + suffix;
                const ImVec4 clip( min.x, min.y, max.x, max.y );
                draw->AddText( ImGui::GetFont(), ImGui::GetFontSize(), ImVec2( x, text_y ), tint,
                               label.c_str(), nullptr, 0, &clip );
                float damage_x = x + ImGui::CalcTextSize( label.c_str() ).x;
                for( const auto &segment : damage ) {
                    const auto tag = get_color_from_tag( segment, report_color_error::no );
                    const SDL_Color color = curses_color_to_SDL(
                                                tag.type == color_tag_parse_result::open_color_tag ? tag.color : c_light_gray );
                    const std::string glyphs = remove_color_tags( segment );
                    draw->AddText( ImGui::GetFont(), ImGui::GetFontSize(), ImVec2( damage_x, text_y ),
                                   IM_COL32( color.r, color.g, color.b, color.a ), glyphs.c_str(), nullptr, 0, &clip );
                    damage_x += ImGui::CalcTextSize( glyphs.c_str() ).x;
                }
            }
            if( show_right ) {
                draw->AddText( ImVec2( right_x, text_y ), palette::text, right.c_str() );
            }
        }

        size_t container_pocket_count( const item_location &owner ) const {
            return std::count_if( view.groups.begin(), view.groups.end(), [&]( const auto &group ) {
                return group.container == owner && group.pocket_index >= 0;
            } );
        }
        void draw_craft_tanks( size_t index, const item_location &loc, bool enabled ) {
            if( !ImGui::BeginMenu( fp3d_ui::text( "Collect into vehicle tank", "收取到车辆储罐" ), enabled ) ) {
                return;
            }
            using kind = fp3d_inventory::operation_kind;
            if( popup_craft_tanks.empty() ) {
                ImGui::TextDisabled( "%s", fp3d_ui::text( "No compatible tank in reach.",
                                     "附近没有可用的兼容储罐。" ) );
            } else {
                ImGui::TextDisabled( "%s", fp3d_ui::text( "Split by charges. Other containers must fit the rest.",
                                     "按份分配，剩余液体需另备容器。" ) );
            }
            bool selected_tank = false;
            for( auto &choice : popup_craft_tanks ) {
                ImGui::PushID( choice.key.c_str() );
                const int limit = choice.limit( popup_craft_tanks );
                ImGui::BeginDisabled( limit == 0 );
                ImGui::TextUnformatted( choice.label.c_str() );
                ImGui::SetNextItemWidth( 140 * scale );
                ImGui::InputInt( "##quantity", &choice.quantity, 1, 10 );
                choice.quantity = std::clamp( choice.quantity, 0, limit );
                ImGui::SameLine();
                if( ImGui::SmallButton( fp3d_ui::text( "Max", "最大" ) ) ) {
                    choice.quantity = limit;
                }
                ImGui::SameLine();
                if( ImGui::SmallButton( fp3d_ui::text( "Clear", "清零" ) ) ) {
                    choice.quantity = 0;
                }
                ImGui::SameLine();
                ImGui::TextDisabled( fp3d_ui::text( "Limit %d", "上限 %d" ), limit );
                ImGui::EndDisabled();
                selected_tank |= choice.quantity > 0;
                ImGui::PopID();
            }
            if( !popup_craft_tanks.empty() ) {
                ImGui::Separator();
                if( ImGui::MenuItem( fp3d_ui::text( "Collect batch", "收取整批" ), nullptr, false,
                                     selected_tank ) ) {
                    if( peer ) {
                        peer->collect_batch( index, popup_craft_tanks );
                    } else {
                        fp3d_inventory::operation action;
                        action.kind = kind::use;
                        action.items.emplace_back( loc, 1 );
                        action.use_method = realtime::craft_tank_request( popup_craft_tanks );
                        if( !action.use_method.empty() ) {
                            result = std::move( action );
                        }
                    }
                }
            }
            ImGui::EndMenu();
        }

        void peer_container_actions( size_t index, const fp3d_multiplayer::inventory_snapshot::detail &data ) {
            const char *open = fp3d_ui::text( "Open seal", "拆封" );
            if( data.seal_pockets == 1 && !data.seals.empty() ) {
                if( ImGui::MenuItem( open ) ) {
                    peer->request( index, "unseal", data.seals.front() );
                }
            } else if( !data.seals.empty() && ImGui::BeginMenu( open ) ) {
                for( int number : data.seals ) {
                    const auto label = string_format( fp3d_ui::text( "Pocket %d", "口袋 %d" ), number );
                    if( ImGui::MenuItem( label.c_str() ) ) {
                        peer->request( index, "unseal", number );
                    }
                }
                ImGui::EndMenu();
            }
            if( data.needs_upright ) {
                ImGui::TextDisabled( "%s", fp3d_ui::text( "Wield or set down before opening to avoid spills.",
                                     "请先手持或放到地上再拆封，以免洒出。" ) );
            }
            const auto &rows = data.solids;
            if( rows.empty() ) {
                return;
            }
            if( ( rows.size() > 1 || rows.front().count > 1 ) &&
                ImGui::BeginMenu( fp3d_ui::text( "Take individual items", "按物品取出" ) ) ) {
                for( size_t row = 0; row < rows.size(); ++row ) {
                    const auto &stack = rows[row];
                    const int slot = static_cast<int>( row );
                    ImGui::PushID( slot );
                    const auto title = string_format( fp3d_ui::text( "Pocket %d · %s", "口袋 %d · %s" ),
                                                      stack.pocket, stack.name );
                    if( stack.split && stack.count > 1 ) {
                        if( ImGui::BeginMenu( title.c_str() ) ) {
                            if( popup_unload_row != row ) {
                                popup_unload_row = row;
                                popup_unload_quantity = 1;
                            }
                            ImGui::SetNextItemWidth( 140 * scale );
                            ImGui::InputInt( fp3d_ui::text( "Quantity", "数量" ), &popup_unload_quantity );
                            popup_unload_quantity = std::clamp( popup_unload_quantity, 1, stack.count );
                            if( ImGui::MenuItem( fp3d_ui::text( "Take selected quantity", "取出所选数量" ) ) ) {
                                peer->request( index, "unload_solids", slot, popup_unload_quantity );
                            }
                            const auto all = string_format( fp3d_ui::text( "Take all %d", "全部取出（%d）" ), stack.count );
                            if( ImGui::MenuItem( all.c_str() ) ) {
                                peer->request( index, "unload_solids", slot, stack.count );
                            }
                            ImGui::EndMenu();
                        }
                    } else if( ImGui::MenuItem( title.c_str() ) ) {
                        peer->request( index, "unload_solids", slot, stack.count );
                    }
                    ImGui::PopID();
                }
                ImGui::EndMenu();
            }
            const char *label = fp3d_ui::text( "Unload contents", "取出容器内物品" );
            if( rows.front().pocket == rows.back().pocket ) {
                if( ImGui::MenuItem( label ) ) {
                    peer->request( index, "unload_solids", -1, rows.front().pocket );
                }
            } else if( ImGui::BeginMenu( label ) ) {
                if( ImGui::MenuItem( fp3d_ui::text( "All available solids", "全部可取的固体物品" ) ) ) {
                    peer->request( index, "unload_solids", -1, 0 );
                }
                int previous = 0;
                for( const auto &stack : rows ) {
                    if( previous != stack.pocket ) {
                        previous = stack.pocket;
                        const auto title = string_format( fp3d_ui::text( "Pocket %d", "口袋 %d" ), previous );
                        if( ImGui::MenuItem( title.c_str() ) ) {
                            peer->request( index, "unload_solids", -1, previous );
                        }
                    }
                }
                ImGui::EndMenu();
            }
        }

        void robot_options( size_t index ) {
            if( peer->robot_page || peer->more_robots ) {
                if( ImGui::MenuItem( fp3d_ui::text( "Previous page", "上一页" ), nullptr, false,
                                     peer->robot_page > 0 ) ) {
                    peer->request( index, "robot_page", -1 );
                }
                if( ImGui::MenuItem( fp3d_ui::text( "Next page", "下一页" ), nullptr, false,
                                     peer->more_robots ) ) {
                    peer->request( index, "robot_page", 1 );
                }
                ImGui::Separator();
            }
            for( int mode = 0; mode < 2; ++mode ) {
                if( peer->robot_groups[mode] > 0 ) {
                    const char *title = mode == 0 ? fp3d_ui::text( "Passive mode", "友方被动模式" ) :
                                        fp3d_ui::text( "Combat mode", "友方战斗模式" );
                    const auto label = std::string( title ) + " (" +
                                       std::to_string( peer->robot_groups[mode] ) + ")";
                    if( ImGui::MenuItem( label.c_str() ) ) {
                        peer->request( index, "robot_mode", mode );
                    }
                }
            }
            if( peer->robots.empty() && !peer->robot_groups[0] && !peer->robot_groups[1] ) {
                ImGui::TextDisabled( "%s", fp3d_ui::text( "No robots in range.", "范围内没有可用目标。" ) );
            }
            for( size_t i = 0; i < peer->robots.size(); ++i ) {
                const auto label = std::to_string( peer->robot_page * 64 + i + 1 ) + ". " + peer->robots[i];
                if( ImGui::MenuItem( label.c_str() ) ) {
                    peer->request( index, "robot", static_cast<int>( i ) );
                }
            }
        }

        void document_options( size_t index ) {
            const auto *remote = &peer->details[index];
            if( remote->document_page > 0 || remote->more_documents ) {
                ImGui::TextDisabled( fp3d_ui::text( "Page %d", "第 %d 页" ), remote->document_page + 1 );
                if( ImGui::MenuItem( fp3d_ui::text( "Previous page", "上一页" ), nullptr, false,
                                     remote->document_page > 0 ) ) {
                    peer->request( index, "document_page", -1 );
                }
                if( ImGui::MenuItem( fp3d_ui::text( "Next page", "下一页" ), nullptr, false,
                                     remote->more_documents ) ) {
                    peer->request( index, "document_page", 1 );
                }
                ImGui::Separator();
            }
            if( remote->documents.empty() && remote->erase_files.empty() && remote->ebooks.empty() ) {
                ImGui::TextDisabled( "%s", fp3d_ui::text( "No available files.", "当前没有可操作的文件。" ) );
            }
            const auto &groups = remote->document_groups;
            if( document_revision != peer->item_revision ) {
                popup_documents.clear();
                document_revision = peer->item_revision;
            }
            if( !groups.empty() && ImGui::BeginMenu( fp3d_ui::text( "Select multiple files", "多选文件" ) ) ) {
                const size_t first_erase = remote->documents.size();
                for( size_t i = 0; i < first_erase + remote->erase_files.size(); ++i ) {
                    if( !groups[i] || ( !popup_documents.empty() &&
                                        groups[i] != groups[*popup_documents.begin()] ) ) {
                        continue;
                    }
                    const auto &label = i < first_erase ? remote->documents[i] :
                                        remote->erase_files[i - first_erase];
                    ImGui::PushID( static_cast<int>( i ) );
                    bool checked = popup_documents.count( i );
                    if( ImGui::Checkbox( ( i < first_erase ? label :
                                          fp3d_ui::text( "Erase ", "擦除 " ) + label ).c_str(), &checked ) ) {
                        if( checked ) {
                            popup_documents.insert( i );
                        } else {
                            popup_documents.erase( i );
                        }
                    }
                    ImGui::PopID();
                }
                if( !popup_documents.empty() ) {
                    const int first = static_cast<int>( *popup_documents.begin() );
                    const bool erase = *popup_documents.begin() >= first_erase;
                    ImGui::Separator();
                    if( ImGui::MenuItem( erase ? fp3d_ui::text( "Confirm permanent deletion", "确认永久擦除所选文件" ) :
                                         fp3d_ui::text( "Run selected", "执行所选操作" ) ) ) {
                        peer->request( index, erase ? "erase_file" : "document", first, -1,
                                       std::vector<size_t>( popup_documents.begin(), popup_documents.end() ) );
                    }
                }
                ImGui::EndMenu();
            }
            const bool group_books = remote->ebooks.size() > 8;
            if( !group_books || ImGui::BeginMenu( fp3d_ui::text( "Read books", "阅读书籍" ) ) ) {
                for( size_t i = 0; i < remote->ebooks.size(); ++i ) {
                    const int slot = remote->ebook_slot( i );
                    ImGui::PushID( slot );
                    if( ImGui::MenuItem( remote->ebooks[i].c_str() ) ) {
                        peer->request( index, "document", slot );
                    }
                    ImGui::PopID();
                }
                if( group_books ) {
                    ImGui::EndMenu();
                }
            }
            for( size_t i = 0; i < remote->documents.size(); ++i ) {
                ImGui::PushID( static_cast<int>( i ) );
                if( ImGui::MenuItem( remote->documents[i].c_str() ) ) {
                    peer->request( index, "document", static_cast<int>( i ) );
                }
                ImGui::PopID();
            }
            if( !remote->erase_files.empty() &&
                ImGui::BeginMenu( fp3d_ui::text( "Erase file", "擦除文件" ) ) ) {
                for( size_t i = 0; i < remote->erase_files.size(); ++i ) {
                    ImGui::PushID( static_cast<int>( i ) );
                    if( ImGui::BeginMenu( remote->erase_files[i].c_str() ) ) {
                        if( ImGui::MenuItem( fp3d_ui::text( "Confirm permanent deletion", "确认永久擦除" ) ) ) {
                            peer->request( index, "erase_file", static_cast<int>( remote->documents.size() + i ) );
                        }
                        ImGui::EndMenu();
                    }
                    ImGui::PopID();
                }
                ImGui::EndMenu();
            }
        }

        void item_card( size_t index, int depth = 0, bool show_contents = false,
                        bool has_next = false,
                        const std::vector<bool> &tracks = {} ) {
            const auto &entry = view.entries[index];
            auto loc = entry.location;
            const auto *remote = peer ? &peer->details[index] : nullptr;
            if( !loc && !remote ) {
                return;
            }
            const int count = remote ? remote->count : loc->count();
            const auto inspect = [&] {
                if( peer ) {
                    peer->request( index, "inspect" );
                } else {
                    const scoped_rng_restore preserve;
                    details_text = remove_color_tags( loc->info( true ) );
                    open_details = true;
                }
            };
            if( remote && remote->id ) {
                ImGui::PushID( std::to_string( remote->id ).c_str() );
            } else if( remote ) {
                ImGui::PushID( static_cast<int>( index ) );
            } else {
                ImGui::PushID( static_cast<const void *>( &*loc ) );
            }
            std::vector<const fp3d_inventory::group *> pockets;
            float capacity = 0.f;
            float used = 0.f;
            if( show_contents && remote ) {
                for( size_t id : remote->pockets ) {
                    pockets.push_back( &view.groups[id] );
                }
            } else if( show_contents && loc && loc->is_container() ) {
                for( const auto &group : view.groups ) {
                    if( group.container == loc && group.pocket_index >= 0 ) {
                        pockets.push_back( &group );
                    }
                }
            }
            for( const auto *group : pockets ) {
                if( group->capacity_l > 0.f ) {
                    capacity += group->capacity_l;
                    used += group->used_l;
                }
            }
            const bool parent = !pockets.empty();
            bool expanded = parent && ( remote ?
                            fp3d_pickup_preferences::expanded( entry.nearby, *peer, remote->id ) :
                            fp3d_pickup_preferences::expanded( entry.nearby, *loc ) );
            const bool inline_pocket = pockets.size() == 1 && !pockets.front()->sealed &&
                                       ( remote || !live_world || !entry.nearby || !loc->any_pockets_sealed() ) &&
                                       ( remote ? peer->expanded( remote->id, pockets.front()->pocket_index, true ) :
                                         loc->get_var( "fp3d_inventory_pocket_open_" +
                                                     std::to_string( pockets.front()->pocket_index ),
                                                     std::string( "1" ) ) != "0" );
            const float line_height = std::max( ImGui::GetTextLineHeight() + 10 * scale, 30 * scale );
            const float height = show_contents ? line_height :
                                 48 * scale;
            const float step = show_contents ? indent_tree_row( depth ) : 0.f;
            bool clicked = ImGui::Selectable( "##item", selected.count( index ),
                                              ImGuiSelectableFlags_NoPadWithHalfSpacing,
                                              ImVec2( 0, height ) );
            const ImVec2 min = ImGui::GetItemRectMin();
            const ImVec2 max = ImGui::GetItemRectMax();
            const bool hovered = ImGui::IsItemHovered();
            if( parent && ImGui::IsItemClicked() && ImGui::GetMousePos().x <= min.x + 23 * scale ) {
                expanded = !expanded;
                if( peer ) {
                    peer->expand( remote->id, -1, expanded );
                } else {
                    loc->set_var( fp3d_pickup_preferences::tree_key, std::string( expanded ? "1" : "0" ) );
                }
                clicked = false;
            }
            if( collect_pickup_rows && !entry.corpse_busy ) {
                pickup_rows.push_back( index );
            }
            if( entry.nearby && reveal_pickup_row == index && !ImGui::IsItemVisible() ) {
                ImGui::SetScrollHereY();
            }
            const bool open_corpse = remote && remote->id && peer->corpse_menu_item == remote->id &&
                                     entry.nearby && remote->sprite == "corpse";
            if( open_corpse ) {
                peer->corpse_menu_item = 0;
                ImGui::SetScrollHereY();
            }
            const bool reopen = remote && remote->id && remote->id == peer->reopen_actions;
            if( reopen ) {
                peer->reopen_actions = 0;
                ImGui::SetScrollHereY();
            }
            if( open_corpse || reopen || ImGui::IsItemClicked( ImGuiMouseButton_Right ) ) {
                ImGui::OpenPopup( fp3d_ui::text( "Actions", "操作" ) );
            }
            const bool arrow = parent && ImGui::GetMousePos().x <= min.x + 23 * scale;
            if( ImGui::IsItemClicked() ) {
                double_click_row = ImGui::IsMouseDoubleClicked( ImGuiMouseButton_Left ) && !arrow ?
                                   std::optional<size_t>( index ) : std::nullopt;
            }
            // A vertical drag in the nearby gutter selects by row, including
            // indented contents. Keep the actual item hit box out of the gutter.
            const bool boxed = drawing_inventory_rows && marquee && ImGui::IsItemVisible() &&
                               ( selecting_nearby_rows ? marquee->Min.y < max.y && marquee->Max.y > min.y :
                                 marquee->Overlaps( ImRect( min, max ) ) );
            if( boxed ) {
                marquee_selection.insert( index );
            }
            if( clicked && !marquee && !arrow ) {
                if( !ImGui::GetIO().KeyShift ) {
                    selected.clear();
                }
                if( !selected.erase( index ) ) {
                    selected.insert( index );
                }
                if( double_click_row == index && !ImGui::IsMouseDragPastThreshold( ImGuiMouseButton_Left ) ) {
                    inspect();
                }
            }
            const bool has_children = expanded &&
                                      ( !inline_pocket || !pockets.front()->entries.empty() );
            if( ImGui::IsItemVisible() ) {
                item_background( min, max, parent, hovered,
                                 drawing_inventory_rows && marquee ?
                                 boxed || marquee_base.count( index ) != 0 : selected.count( index ) != 0 );
                if( show_contents ) {
                    tree_guides( min, max, step, has_next, tracks, has_children );
                }
                const float middle = min.y + ( show_contents ? line_height : height ) / 2;
                if( parent ) {
                    row_arrow( min, middle, expanded );
                }
                const float icon_size = ( show_contents ? 22 : 36 ) * scale;
                const float icon_x = min.x + ( parent ? 23 : 7 ) * scale;
                if( SDL_Texture *icon = remote ? inventory_icon( remote->sprite, remote->variant ) : inventory_icon( *loc ) ) {
                    const float icon_y = middle - icon_size / 2;
                    ImGui::GetWindowDrawList()->AddImage( reinterpret_cast<ImTextureID>( icon ),
                            ImVec2( icon_x, icon_y ), ImVec2( icon_x + icon_size, icon_y + icon_size ) );
                }
                std::string suffix;
                if( entry.corpse_busy ) {
                    suffix = fp3d_ui::text( " (In progress)", "（处理中）" );
                } else if( count > 1 ) {
                    suffix = " × " + std::to_string( count );
                }
                tree_row_label( min, max, icon_x + icon_size + 5 * scale, middle, remote ? ( remote->label.empty() ? entry.name : remote->label ) : equipment_name( *loc ),
                                suffix, capacity > 0 ? string_format( "%.1f / %.1f L", used, capacity ) : "",
                                parent ? palette::heading : palette::text,
                                remote ? " " + remote->condition : " " + loc->damage_indicator() + loc->degradation_symbol() );

            }
            if( hovered && !marquee ) {
                ImGui::BeginTooltip();
                ImGui::TextWrapped( "%s", entry.name.c_str() );
                ImGui::Text( "%.2f kg / %.2f L", entry.weight_kg, entry.volume_l );
                ImGui::TextWrapped( fp3d_ui::text( "Location: %s", "位置：%s" ), entry.group.c_str() );
                ImGui::Text( fp3d_ui::text( "Quantity %d / Damage level %d", "数量 %d / 损坏等级 %d" ), count, remote ? remote->damage : loc->damage_level() );
                ImGui::EndTooltip();
            }
            if( !entry.corpse_busy && !( drawing_inventory_rows && marquee_origin ) &&
                ImGui::BeginDragDropSource() ) {
                ImGui::SetDragDropPayload( "FP3D_ITEM", &index, sizeof( index ) );
                if( selected.count( index ) && selected.size() > 1 ) {
                    ImGui::Text( fp3d_ui::text( "%zu items selected", "已选 %zu 件物品" ), selected.size() );
                } else {
                    ImGui::TextWrapped( "%s", entry.name.c_str() );
                }
                ImGui::EndDragDropSource();
            }
            if( !drawing_inventory_rows && !show_contents && entry.equipped && !activity_pending &&
                ( remote ? remote->worn : loc && you.is_worn( *loc ) ) && ImGui::BeginDragDropTarget() ) {
                if( const auto *payload = ImGui::AcceptDragDropPayload( "FP3D_ITEM" ) ) {
                    const auto source = *static_cast<const size_t *>( payload->Data );
                    if( source < view.entries.size() && source != index ) {
                        if( peer ) {
                            peer->request( source, "layer_to", static_cast<int>( index ) );
                        } else if( const auto &from = view.entries[source].location ) {
                            reorder_pending = you.worn.move_layer_to( you, *from, *loc );
                        }
                    }
                }
                ImGui::EndDragDropTarget();
            }
            if( parent ) {
                // The container header is a drop target even with several pockets
                // or when collapsed. Individual pocket rows still target that pocket.
                target( fp3d_inventory::operation_kind::insert, loc, std::nullopt, false,
                        inline_pocket ? pockets.front()->pocket_index : -1, false, static_cast<int>( index ) );
            }
            if( ImGui::BeginPopup( fp3d_ui::text( "Actions", "操作" ) ) ) {
                using kind = fp3d_inventory::operation_kind;
                ImGui::TextWrapped( "%s", entry.name.c_str() );
                ImGui::Separator();
                if( ImGui::MenuItem( fp3d_ui::text( "View full details", "查看完整详情" ) ) ) {
                    inspect();
                }
                if( entry.corpse_busy ) {
                    ImGui::TextDisabled( "%s", fp3d_ui::text( "Someone is working on this corpse.",
                                         "这具尸体正在处理中。" ) );
                    ImGui::EndPopup();
                    ImGui::PopID();
                    return;
                }
                if( ImGui::IsWindowAppearing() ) {
                    popup_quantity = 1;
                    popup_unload_row.reset();
                    // Bind once, before an inventory refresh can reuse this row for
                    // another bag. The simulation rechecks the stacks on submission.
                    popup_unload = live_world && !remote ?
                                   realtime::plan_container_unload( you, loc ) : std::nullopt;
                    popup_seals = live_world && !remote ? realtime::plan_open_seals( you, loc ) :
                                  realtime::seal_choices{};
                    popup_pours.clear();
                    popup_ground.clear();
                    popup_pour_quantity = 0;
                    popup_heat_quantity = 0;
                    popup_ground_quantity = 0;
                    popup_owner = live_world && !remote ? loc : item_location();
                    popup_craft_tanks.clear();
                    popup_documents.clear();
                    if( remote ) {
                        popup_craft_tanks = remote->craft_tanks;
                    }
                    if( popup_owner ) {
                        if( popup_owner->is_craft() && popup_owner->item_counter == 10000000 ) {
                            popup_craft_tanks = realtime::craft_tank_choices( you, *popup_owner );
                        }
                        popup_pours = fp3d_inventory::pour_options( you, here, view, popup_owner );
                        fp3d_inventory::append_map_pours( you, here, view, popup_owner, popup_pours, popup_ground );
                    }
                }
                const auto draw_pours = [&]( const auto &options, auto choose, bool ground = false,
                                              bool supply = false ) {
                    const char *label = supply && remote && remote->tank_supply ?
                                        fp3d_ui::text( "Fill from vehicle", "从车辆装取" ) :
                                        supply && peer && peer->pump_charges > 0 ?
                                        fp3d_ui::text( "Use Fuel Pump", "从加油机取油" ) :
                                        supply && peer && !peer->keg_contents.empty() ?
                                        fp3d_ui::text( "Fill from vessel", "从设备装取液体" ) :
                                        supply ? fp3d_ui::text( "Fill from source", "从水源装取" ) :
                                        ground ? fp3d_ui::text( "Pour on the ground", "倒在地上" ) :
                                        fp3d_ui::text( "Pour into", "倒入容器" );
                    if( options.empty() || !ImGui::BeginMenu( label ) ) {
                        return;
                    }
                    int &quantity = ground ? popup_ground_quantity : popup_pour_quantity;
                    int available = options.front().second.available;
                    if( supply ) {
                        for( const auto &option : options ) {
                            available = std::max( available, option.second.available );
                        }
                    }
                    if( available > 1 ) {
                        ImGui::SetNextItemWidth( 140 * scale );
                        ImGui::InputInt( ground ? fp3d_ui::text( "Quantity (0 = maximum)", "数量（0 为最大可倒量）" ) :
                                         fp3d_ui::text( "Quantity (0 = fill)", "数量（0 为尽量装满）" ), &quantity );
                    }
                    quantity = std::clamp( quantity, 0, available );
                    for( size_t row = 0; row < options.size(); ++row ) {
                        const auto &option = options[row];
                        const int limit = option.second.amount;
                        const auto capacity = string_format( fp3d_ui::text( "Up to %d", "最多 %d" ), limit );
                        if( ImGui::MenuItem( option.first.c_str(), capacity.c_str(), false,
                                             quantity <= limit ) ) {
                            choose( row );
                        }
                    }
                    ImGui::EndMenu();
                };
                using detail = fp3d_multiplayer::inventory_snapshot::detail;
                const bool liquid = remote ? ( remote->actions & detail::liquid ) != 0 :
                                    live_world && loc->made_of( phase_id::LIQUID );
                if( !liquid && count > 1 ) {
                    ImGui::SetNextItemWidth( 120 * scale );
                    ImGui::InputInt( fp3d_ui::text( "Quantity", "数量" ), &popup_quantity );
                    popup_quantity = std::clamp( popup_quantity, 1, count );
                }
                const bool wielded = remote ? entry.equipped && !remote->worn :
                                     loc == you.get_wielded_item();
                const bool resume = remote ? remote->sprite == "disassembly" :
                                    loc->typeId() == itype_id( "disassembly" );
                const auto local_use = [&]( const char *method, const item_location &source ) {
                    fp3d_inventory::operation action;
                    action.kind = kind::use;
                    action.items.emplace_back( source, 1 );
                    action.use_method = method;
                    if( action.use_method == fp3d_inventory::reload_from_inventory ) {
                        action.destination = loc;
                    }
                    result = std::move( action );
                    if( !live_world ) {
                        is_open = false;
                    }
                };
                const itype_id device( remote ? remote->sprite : loc->typeId().str() );
                const bool wand = device.is_valid() && realtime::mana_wand( *device );
                if( wand || ( device.is_valid() && realtime::mana_crystal( *device ) ) ) {
                    const auto title = wand ? fp3d_ui::text( "Load wand", "装填法杖" ) :
                                       fp3d_ui::text( "Charge mana crystal", "装填魔力结晶" );
                    if( ImGui::BeginMenu( title, !activity_pending ) ) {
                        std::vector<item::reload_option> options;
                        if( !remote && loc.held_by( you ) && loc->is_owned_by( you, true ) ) {
                            you.list_ammo( loc, options, true );
                        }
                        bool found = false;
                        for( size_t i = 0; i < view.entries.size(); ++i ) {
                            const auto &source = view.entries[i];
                            if( remote ) {
                                const auto &targets = peer->details[i].reload_targets;
                                if( std::find( targets.begin(), targets.end(), static_cast<int>( index ) ) == targets.end() ) {
                                    continue;
                                }
                            } else if( !source.location || source.location == loc ||
                                       !( source.location->is_ammo() || source.location->is_magazine() ) ||
                                       !fp3d_inventory::accessible( source.location, you, here ) ||
                                       !source.location->is_owned_by( you, true ) ||
                                       std::none_of( options.begin(), options.end(), [&]( const auto &opt ) {
                                return opt && opt.ammo == source.location &&
                                       fp3d_inventory::accessible( opt.target, you, here );
                            } ) ) {
                                continue;
                            }
                            found = true;
                            ImGui::PushID( static_cast<int>( i ) );
                            if( ImGui::MenuItem( source.name.c_str() ) ) {
                                if( remote ) {
                                    peer->request( i, "load_into", static_cast<int>( index ) );
                                } else {
                                    local_use( fp3d_inventory::reload_from_inventory, source.location );
                                }
                            }
                            ImGui::PopID();
                        }
                        if( !found ) {
                            ImGui::TextDisabled( "%s", wand ?
                                                 fp3d_ui::text( "Carry the wand and a charged crystal.", "请随身携带法杖和有充能的魔力结晶。" ) :
                                                 fp3d_ui::text( "Requires crystallized mana and free capacity.", "需要结晶魔力和剩余装填空间。" ) );
                        }
                        ImGui::EndMenu();
                    }
                }
                if( remote ? remote->removable_cell : fp3d_inventory::removable_cell( loc, you, here ) ) {
                    const bool gas = device.is_valid() && device->tool &&
                         device->tool->ammo_id.count( ammotype( "weldgas" ) );
        if( ImGui::MenuItem( gas ? fp3d_ui::text( "Remove gas cylinder", "取出气罐" ) :
                             wand ? fp3d_ui::text( "Remove mana crystal", "取出魔力结晶" ) :
                                        fp3d_ui::text( "Remove battery", "取出电池" ), nullptr, false, !activity_pending ) ) {
                        if( remote ) {
                            peer->request( index, "eject_cell" );
                        } else {
                            local_use( fp3d_inventory::eject_cell, loc );
                        }
                    }
                } else if( remote || ( loc->is_tool() && !loc->magazine_current() ) ) {
                    std::vector<size_t> batteries;
                    for( size_t i = 0; i < view.entries.size(); ++i ) {
                        if( remote ) {
                            const auto &targets = peer->details[i].cell_targets;
                            if( std::find( targets.begin(), targets.end(), static_cast<int>( index ) ) != targets.end() ) {
                                batteries.push_back( i );
                            }
                        } else {
                            const auto &cell = view.entries[i].location;
                            if( cell && cell->is_battery() && cell.held_by( you ) && !cell->is_broken() &&
                                loc->can_reload_with( *cell, true ) && fp3d_inventory::accessible( cell, you, here ) ) {
                                batteries.push_back( i );
                            }
                        }
                    }
                    const itype_id device_id( remote ? remote->sprite : loc->typeId().str() );
                    if( batteries.empty() && device_id.is_valid() && device_id->tool &&
                        device_id->tool->ammo_id.count( ammotype( "battery" ) ) &&
                        !device_id->pockets.empty() &&
                        std::any_of( device_id->pockets.begin(), device_id->pockets.end(), []( const auto &pocket ) {
                            return pocket.type == pocket_type::MAGAZINE_WELL;
                        } ) ) {
                        ImGui::MenuItem( fp3d_ui::text( "Install battery (no compatible cell)",
                                         "安装电池（无可用兼容电池）" ), nullptr, false, false );
                    }
                    if( !batteries.empty() && ImGui::BeginMenu( fp3d_ui::text( "Install battery", "安装电池" ), !activity_pending ) ) {
                        for( const auto i : batteries ) {
                            ImGui::PushID( static_cast<int>( i ) );
                            if( ImGui::MenuItem( view.entries[i].name.c_str() ) ) {
                                if( remote ) {
                                    peer->request( i, "insert_cell", index );
                                } else {
                                    local_use( fp3d_inventory::reload_from_inventory, view.entries[i].location );
                                }
                            }
                            ImGui::PopID();
                        }
                        ImGui::EndMenu();
                    }
                }
                if( remote ? remote->dirty && remote->wash_tool < 0 :
                    loc->is_filthy() && !loc->has_flag( flag_id( "NO_CLEAN" ) ) ) {
                    if( ImGui::MenuItem( fp3d_ui::text( "Wash", "洗涤" ), nullptr, false, !remote && !activity_pending ) ) {
                        local_use( fp3d_inventory::wash_selected, loc );
                    }
                    if( ImGui::IsItemHovered( ImGuiHoveredFlags_AllowWhenDisabled ) ) {
                        ImGui::SetTooltip( "%s", fp3d_ui::text( "Requires light, washing tool, water and soap.",
                                           "需要足够光照、合适的洗涤工具、水和清洁剂。" ) );
                    }
                }
                // The main-hand card has the same context actions as a carried item.
                // Guests ask the host for the selected item's current use methods.
                const auto use_label = fp3d_ui::text( "Use", "使用" );
                const bool tablets = remote ? remote->sprite == "pur_tablets" :
                                     loc->typeId() == itype_id( "pur_tablets" );
                if( tablets ) {
                    if( ImGui::BeginMenu( fp3d_ui::text( "Purify water", "净化水" ), !activity_pending ) ) {
                        purification_choices( loc, index );
                        ImGui::EndMenu();
                    }
                } else if( remote ) {
                    if( ImGui::MenuItem( use_label, nullptr, false, !activity_pending && remote->id ) ) {
                        open_item_uses( index );
                    }
                } else if( !resume && !( live_world && loc->is_craft() ) &&
                           ImGui::BeginMenu( use_label, !activity_pending ) ) {
                    const auto options = menu_use_options( loc );
                    const auto reload_targets = fp3d_inventory::realtime_reload_targets( loc, you, here );
                    for( size_t i = 0; i < options.size(); ++i ) {
                        const auto &option = options[i];
                        ImGui::PushID( static_cast<int>( i ) );
                        if( ImGui::MenuItem( option.name.c_str(), nullptr, false,
                                             option.enabled ) ) {
                            if( live_world && ( option.method == "heal" || option.method == "E_FILE_DEVICE" ) ) {
                                use_item = loc;
                                item_uses = { option };
                                open_use = true;
                            } else {
                                fp3d_inventory::operation action;
                                action.kind = kind::use;
                                action.items.emplace_back( loc, 1 );
                                action.use_method = option.method;
                                action.activate_relic = option.relic;
                                result = std::move( action );
                                if( !live_world ) {
                                    is_open = false;
                                }
                            }
                        }
                        if( ImGui::IsItemHovered( ImGuiHoveredFlags_AllowWhenDisabled ) ) {
                            const std::string description = remove_color_tags( option.description );
                            if( !description.empty() ) {
                                ImGui::SetTooltip( "%s", description.c_str() );
                            }
                        }
                        ImGui::PopID();
                    }
                    for( size_t i = 0; i < reload_targets.size(); ++i ) {
                        const auto &destination = reload_targets[i];
                        const std::string label = string_format(
                            fp3d_ui::text( "Load into %s", "装入%s" ), remove_color_tags( destination->tname() ) );
                        ImGui::PushID( static_cast<int>( options.size() + i ) );
                        if( ImGui::MenuItem( label.c_str() ) ) {
                            fp3d_inventory::operation action;
                            action.kind = kind::use;
                            action.items.emplace_back( loc, 1 );
                            action.destination = destination;
                            action.use_method = fp3d_inventory::reload_from_inventory;
                            result = std::move( action );
                            if( !live_world ) {
                                is_open = false;
                            }
                        }
                        ImGui::PopID();
                    }
                    if( options.empty() && reload_targets.empty() ) {
                        ImGui::TextDisabled( "%s", loc->is_ammo() || loc->is_magazine() ?
                                             fp3d_ui::text( "No compatible carried item can be loaded.",
                                                            "身上没有可装填的兼容物品。" ) :
                                             fp3d_ui::text( "No available uses.", "没有可用用途。" ) );
                    }
                    ImGui::EndMenu();
                }
                const auto menu = remote ? std::make_optional( fp3d_multiplayer::inventory_menu( *remote ) ) :
                                  std::nullopt;
                const auto command = []( const char *label, bool enabled, const char *reason ) {
                    const bool chosen = ImGui::MenuItem( label, nullptr, false, enabled );
                    if( !enabled && ImGui::IsItemHovered( ImGuiHoveredFlags_AllowWhenDisabled ) ) {
                        ImGui::SetTooltip( "%s", reason );
                    }
                    return chosen;
                };
                const bool offered = remote && ( remote->actions & detail::disassemble ) != 0;
                const bool cut = remote ? offered && !resume &&
                                 !recipe_dictionary::get_uncraft( itype_id( remote->sprite ) ) :
                                 !loc->is_disassemblable() && loc->is_armor() && loc->is_salvageable();
                if( remote ? ( menu->visible & detail::disassemble ) != 0 : loc->is_disassemblable() || cut ) {
                    const char *label = cut ? fp3d_ui::text( "Disassemble by cutting", "拆解（剪裁回收）" ) :
                                        resume ? fp3d_ui::text( "Resume disassembly", "继续拆解" ) :
                                        fp3d_ui::text( "Disassemble", "拆解" );
                    if( !remote && !live_world ) {
                        if( ImGui::MenuItem( label ) ) {
                            submit( kind::disassemble, index, {}, count );
                        }
                    } else if( ImGui::BeginMenu( label, !activity_pending ) ) {
                        const bool ready = remote ? offered : ( fp3d_inventory::can_start_disassembly( *loc ) &&
                                           !you.is_worn( *loc ) && loc->is_owned_by( you, true ) );
                        if( cut ) {
                            ImGui::TextDisabled( "%s", fp3d_ui::text( "Requires a cutting tool. Only this garment will be cut.",
                                                 "需要剪刀等可剪裁工具。仅剪裁选中的这件衣物。" ) );
                        }
                        if( !ready ) {
                            ImGui::TextDisabled( "%s", fp3d_ui::text( "Check ownership, contents, worn, active or favorite status.",
                                                 "请检查归属、内容物、穿戴、启用和收藏状态。" ) );
                        }
                        if( ready && count > 1 && !liquid && popup_quantity < count ) {
                            const int step = remote ? remote->disassembly_step : realtime::disassembly_step( *loc );
                            const auto amount_label = string_format( fp3d_ui::text( "Disassemble %d", "拆解 %d 份" ),
                                                             popup_quantity );
                            if( popup_quantity % step != 0 ) {
                                const auto hint = step == count ?
                                                  std::string( fp3d_ui::text( "Whole stack only", "材料只能整组拆出" ) ) :
                                                  string_format( fp3d_ui::text( "Choose a multiple of %d", "请选择 %d 的倍数" ),
                                                                 step );
                                ImGui::TextDisabled( "%s", hint.c_str() );
                            } else if( ImGui::MenuItem( amount_label.c_str() ) ) {
                                submit( kind::disassemble, index, {}, popup_quantity );
                            }
                        }
                        const char *confirm = resume ?
                                              fp3d_ui::text( "Resume disassembly", "继续拆解" ) :
                                              count > 1 ? fp3d_ui::text( "Disassemble this stack", "确认拆解整组" ) :
                                              fp3d_ui::text( "Confirm disassembly", "确认拆解" );
                        if( ImGui::MenuItem( confirm, nullptr, false, ready ) ) {
                            submit( kind::disassemble, index, {}, remote ? 0 : count );
                        }
                        ImGui::EndMenu();
                    }
                }
                if( remote && !liquid && ImGui::BeginMenu( fp3d_ui::text( "Auto pickup", "自动拾取" ) ) ) {
                    using rules = auto_pickup::guest_rules;
                    const auto toggle = [&]( const char *label, int bit ) {
                        const bool checked = bit ? ( peer->pickup_flags & bit ) != 0 : remote->automatic;
                        if( ImGui::MenuItem( label, nullptr, checked ) ) {
                            peer->request( index, "pickup_rule", bit );
                        }
                    };
                    toggle( fp3d_ui::text( "Pick up this item type", "自动拾取此类物品" ), 0 );
                    ImGui::Separator();
                    toggle( fp3d_ui::text( "Enable for this character", "为本角色启用" ), rules::enabled );
                    toggle( fp3d_ui::text( "Include adjacent tiles", "包括相邻地块" ), rules::adjacent );
                    toggle( fp3d_ui::text( "Include owned items", "包括己方物品" ), rules::owned );
                    toggle( fp3d_ui::text( "Stop near hostiles", "附近有敌人时停用" ), rules::safe );
                    if( ImGui::BeginMenu( fp3d_ui::text( "Pickup rules", "自动拾取规则" ) ) ) {
                        ImGui::SetNextItemWidth( 280 * scale );
                        ImGui::InputTextWithHint( "##pickup_pattern", fp3d_ui::text(
                                                     "Name, item ID or m:material", "名称、物品 ID 或 m:材质" ),
                                                 &peer->pickup_draft );
                        const bool add = !peer->pickup_draft.empty() && peer->pickup_draft.size() <= 120;
                        if( ImGui::MenuItem( fp3d_ui::text( "Include", "加入白名单" ), nullptr, false, add ) ) {
                            peer->request( index, "pickup_rule", 16 );
                        }
                        if( ImGui::MenuItem( fp3d_ui::text( "Exclude", "加入黑名单" ), nullptr, false, add ) ) {
                            peer->request( index, "pickup_rule", 17 );
                        }
                        ImGui::TextDisabled( "%s", fp3d_ui::text( "* matches any text. Select a rule to remove it.",
                                             "* 匹配任意文字，点击规则可删除。" ) );
                        if( peer->pickup_page && ImGui::MenuItem( fp3d_ui::text( "Previous", "上一页" ) ) ) {
                            peer->pickup_setting( 18 );
                        }
                        if( peer->more_pickup_rules && ImGui::MenuItem( fp3d_ui::text( "Next", "下一页" ) ) ) {
                            peer->pickup_setting( 19 );
                        }
                        for( size_t n = 0; n < peer->pickup_patterns.size(); ++n ) {
                            ImGui::PushID( static_cast<int>( n ) );
                            if( ImGui::MenuItem( peer->pickup_patterns[n].c_str() ) ) {
                                peer->request( index, "pickup_rule", 32 + static_cast<int>( n ) );
                            }
                            ImGui::PopID();
                        }
                        ImGui::EndMenu();
                    }
                    ImGui::EndMenu();
                }
                if( !liquid && entry.nearby && ImGui::MenuItem( fp3d_ui::text( "Pick up", "拿取" ) ) ) {
                    submit( kind::pickup, index, {}, popup_quantity );
                }
                const bool worn = remote ? remote->worn : you.is_worn( *loc );
                const bool removable = !worn || ( remote ? ( remote->permissions & 4 ) != 0 :
                                       you.can_takeoff( *loc ).success() );
                const char *remove_hint = fp3d_ui::text( "This equipment cannot currently be removed.",
                                          "当前无法脱下这件装备，请先检查依赖它的其他装备。" );
                if( wielded && ImGui::MenuItem( stow_held_item_label() ) ) {
                    submit( kind::stow, index, {}, count );
                }
                if( !liquid && ( remote ? !entry.nearby : loc.held_by( you ) ) &&
                    command( fp3d_ui::text( "Drop at your feet", "放到脚下" ), removable, remove_hint ) ) {
                    submit( kind::drop, index, {}, popup_quantity );
                }
                if( !liquid && !entry.nearby && !cabin_cargo && uses_survival_layout() &&
                    command( fp3d_ui::text( "Place nearby...", "放到周围…" ), removable, remove_hint ) ) {
                    begin_placement( index, popup_quantity );
                }
                if( !wielded && !liquid &&
                    command( fp3d_ui::text( "Wield", "持握" ),
                             remote ? ( remote->permissions & 1 ) != 0 : you.can_wield( *loc ).success(),
                             fp3d_ui::text( "Check hand availability and wielding requirements.",
                                            "当前无法持握，请检查双手状态和物品的持握要求。" ) ) ) {
                    submit( kind::wield, index );
                }
                if( !worn && ( remote ? remote->armor : loc->is_armor() ) &&
                    command( fp3d_ui::text( "Wear", "穿戴" ),
                             remote ? ( remote->permissions & 2 ) != 0 : you.can_wear( *loc ).success(),
                             fp3d_ui::text( "Check fit and conflicts with worn equipment.",
                                            "当前无法穿戴，请检查尺寸和已穿装备的冲突。" ) ) ) {
                    submit( kind::wear, index );
                }
                if( worn && command( fp3d_ui::text( "Take off", "脱下" ), removable, remove_hint ) ) {
                    submit( kind::takeoff, index );
                }
                if( !liquid && ( remote ? !entry.nearby : loc.held_by( you ) ) && ImGui::BeginMenu( fp3d_ui::text( "Add to hotbar (number keys quick-wield)", "加入快捷栏（数字键切换手持）" ) ) ) {
                    for( int slot = 0; slot < 8; ++slot ) {
                        if( ImGui::MenuItem( std::to_string( slot + 1 ).c_str() ) ) {
                            if( remote ) {
                                peer->request( index, "bind", slot );
                            } else {
                                fp3d_inventory::assign_slot( slot, loc );
                            }
                        }
                    }
                    ImGui::EndMenu();
                }
                const auto contents = !remote && fp3d_inventory::accessible( loc, you, here ) ?
                                      fp3d_inventory::contained_serving( loc, you ) : item_location();
                if( contents || ( remote && ( remote->actions & ( detail::drink | detail::food ) ) ) ) {
                    const bool eat = remote ? ( remote->actions & detail::food ) != 0 :
                                     contents->made_of( phase_id::SOLID ) || contents->has_flag( flag_USE_EAT_VERB );
                    const std::string label = string_format( eat ?
                                              fp3d_ui::text( "Eat one serving of %s", "直接食用一份%s" ) :
                                              fp3d_ui::text( "Drink one serving of %s", "直接饮用一份%s" ),
                                              remote ? entry.name : remove_color_tags( contents->tname() ) );
                    if( ImGui::MenuItem( label.c_str(), nullptr, false, !activity_pending ) ) {
                        if( remote ) {
                            peer->request( index, "consume" );
                        } else {
                            fp3d_inventory::operation action;
                            action.kind = kind::use;
                            action.items.emplace_back( loc, 1 );
                            action.use_method = fp3d_inventory::drink_contents;
                            result = std::move( action );
                            is_open = live_world;
                        }
                    }
                } else if( remote || live_world ) {
                    // Use only visible contents. Never guess which stack in a bag to consume.
                    size_t serving = index;
                    if( remote && remote->pockets.size() == 1 ) {
                        const auto &contents = view.groups[remote->pockets.front()].entries;
                        if( contents.size() == 1 ) {
                            serving = contents.front();
                        }
                    } else if( pockets.size() == 1 && pockets.front()->entries.size() == 1 ) {
                        serving = pockets.front()->entries.front();
                    }
                    if( remote && peer->details[serving].needs_thaw ) {
                        ImGui::TextDisabled( "%s", fp3d_ui::text( "Frozen. Thaw before consuming.",
                                             "已冻结，请先解冻再食用或饮用。" ) );
                    }
                    const auto &food = view.entries[serving].location;
                    const int options = remote ? peer->details[serving].actions : 0;
                    const int consumable = detail::food | detail::drink | detail::dose;
                    const int visible = remote ? ( serving == index ? menu->visible :
                                        fp3d_multiplayer::inventory_menu( peer->details[serving] ).visible ) : 0;
                    if( remote ? ( visible & consumable ) != 0 :
                        food && consume_activity_actor::supports_realtime_consumption( *food ) ) {
                        const std::string label = string_format(
                            ( remote ? ( visible & detail::dose ) != 0 : food->is_medication() ) ? fp3d_ui::text( "Use one dose of %s", "使用一份%s" ) :
                            fp3d_ui::text( "Eat / Drink one serving of %s", "食用 / 饮用一份%s" ),
                            remove_color_tags( remote ? view.entries[serving].name : food->tname() ) );
                        if( command( label.c_str(), !remote || ( options & consumable ),
                                     remote && peer->details[serving].needs_thaw ?
                                     fp3d_ui::text( "Thaw first.", "请先解冻。" ) :
                                     fp3d_ui::text( "Check access, required tools and use methods.",
                                                    "请检查能否取用、所需工具和使用方式。" ) ) ) {
                            if( remote ) {
                                peer->request( serving, "consume" );
                            } else {
                                submit( kind::use, serving, {}, 1 );
                            }
                        }
                    }
                }
                if( remote ) {
                    peer_container_actions( index, *remote );
                    if( !popup_craft_tanks.empty() ) {
                        draw_craft_tanks( index, {}, !activity_pending );
                    }
                    if( !liquid && !remote->worn && ImGui::BeginMenu( fp3d_ui::text( "Move to nearby source", "移动到附近来源" ) ) ) {
                        for( size_t i = 0; i < view.groups.size(); ++i ) {
                            const auto &group = view.groups[i];
                            if( !group.nearby || !group.tile ) {
                                continue;
                            }
                            ImGui::PushID( static_cast<int>( i ) );
                            if( ImGui::MenuItem( group.name.c_str() ) ) {
                                submit( kind::place, index, {}, popup_quantity, group.tile, group.vehicle );
                            }
                            ImGui::PopID();
                        }
                        ImGui::EndMenu();
                    }
                    if( menu->healing && remote->treatment.empty() ) {
                        command( fp3d_ui::text( "Treat body part", "选择治疗部位" ), false,
                                 fp3d_ui::text( "No eligible body part or treatment available.", "当前没有可治疗的部位或可用疗程。" ) );
                    }
                    if( !remote->treatment.empty() &&
                        ImGui::BeginMenu( fp3d_ui::text( "Treat body part", "选择治疗部位" ) ) ) {
                        peer_treat_choices( index );
                        ImGui::EndMenu();
                    }
                    const auto tool_hint = fp3d_ui::text( "Check possession, condition, power and surroundings.",
                                           "请检查是否随身携带、物品状态、电量和使用环境。" );
                    const auto corpse_hint = fp3d_ui::text( "Check corpse condition, reach and tools.",
                                             "请检查尸体状态、操作距离和所需工具。" );
                    const auto battery_hint = fp3d_ui::text( "Carry the charger with a rechargeable cell below full charge.",
                                              "请随身携带充电器并装入未充满的可充电电池。" );
                    const auto vehicle_hint = fp3d_ui::text( "Check ownership and leave the vehicle or water.",
                                              "请检查归属，并在车外、非水下停止拖拽后展开。" );
                    const auto meditation_hint = fp3d_ui::text( "Check the Spiritual trait and item charges.",
                                                 "请检查精神信仰特性和剩余使用次数。" );
                    const auto option = [&]( int flag, const char *label, const char *hint ) {
                        return ( menu->visible & flag ) && command( label, menu->enabled & flag, hint );
                    };
                    if( option( detail::read | detail::skim, ( remote->actions & detail::skim ) ?
                                fp3d_ui::text( "Skim book", "浏览书籍" ) : fp3d_ui::text( "Read once", "阅读一次" ),
                                fp3d_ui::text( "Check access to this book.", "请检查书籍归属和能否取到这本书。" ) ) ) {
                        peer->request( index, "read" );
                    }
                    for( const auto goal : realtime::study_goals ) {
                        if( option( detail::study, realtime::study_label( goal ),
                                    fp3d_ui::text( "Check skill requirements and the training limit.", "请检查技能要求及本书的教学上限。" ) ) ) {
                            peer->request( index, goal == realtime::reading_goal::book_limit ? "study_limit" : "study" );
                        }
                    }
                    if( remote->deferred_actions &&
                        ImGui::MenuItem( fp3d_ui::text( "Show more options for this item", "显示此物品的更多选项" ) ) ) {
                        peer->request( index, "action_page", 0 );
                    }
                    draw_pours( remote->supplies, [&]( size_t row ) {
                        peer->request( index, remote->tank_supply ? "draw_tank" : "draw_supply",
                                       static_cast<int>( row ), popup_pour_quantity );
                    }, false, true );
                    if( remote->pour_page || remote->more_pours ) {
                        ImGui::TextDisabled( fp3d_ui::text( "Pour destinations, page %d", "倾倒目标，第 %d 页" ),
                                             remote->pour_page + 1 );
                        if( ImGui::MenuItem( fp3d_ui::text( "Previous destinations", "上一页倾倒目标" ), nullptr,
                                             false, remote->pour_page > 0 ) ) {
                            peer->request( index, "pour_page", -1 );
                        }
                        if( ImGui::MenuItem( fp3d_ui::text( "More destinations", "下一页倾倒目标" ), nullptr,
                                             false, remote->more_pours ) ) {
                            peer->request( index, "pour_page", 1 );
                        }
                    }
                    draw_pours( remote->ground_targets, [&]( size_t row ) {
                        peer->request( index, "pour_ground", static_cast<int>( row ), popup_ground_quantity );
                    }, true );
                    draw_pours( remote->fill_targets, [&]( size_t row ) {
                        peer->request( index, "pour", static_cast<int>( row ), popup_pour_quantity );
                    } );
                    if( menu->loading && remote->reload_targets.empty() && remote->cell_targets.empty() ) {
                        command( fp3d_ui::text( "Load into", "装入" ), false,
                                 fp3d_ui::text( "No compatible target in reach.", "附近没有可装入的兼容目标。" ) );
                    }
                    if( !remote->reload_targets.empty() && ImGui::BeginMenu( fp3d_ui::text( "Load into", "装入" ) ) ) {
                        for( const int device : remote->reload_targets ) {
                            const auto label = string_format( fp3d_ui::text( "Load into %s", "装入%s" ),
                                                              view.entries[device].name );
                            ImGui::PushID( device );
                            if( ImGui::MenuItem( label.c_str() ) ) {
                                peer->request( index, "load_into", device );
                            }
                            ImGui::PopID();
                        }
                        ImGui::EndMenu();
                    }
                    for( const int device : remote->cell_targets ) {
                        const auto label = string_format( fp3d_ui::text( "Load into %s", "装入%s" ),
                                                         view.entries[device].name );
                        ImGui::PushID( device );
                        if( ImGui::MenuItem( label.c_str() ) ) {
                            peer->request( index, "insert_cell", device );
                        }
                        ImGui::PopID();
                    }
                    if( remote->implant_risk >= 0 &&
                        ImGui::BeginMenu( fp3d_ui::text( "Install with Autodoc", "使用自动手术台安装" ) ) ) {
                        ImGui::PushTextWrapPos( ImGui::GetFontSize() * 24 );
                        ImGui::Text( fp3d_ui::text( "Failure risk %d%%", "失败风险 %d%%" ), remote->implant_risk );
                        ImGui::TextUnformatted( fp3d_ui::text( "Failure can cause injury or a faulty implant. The operation cannot be cancelled.",
                                                "失败可能导致受伤或植入故障。开始后无法取消手术。" ) );
                        if( remote->implant_cost ) {
                            ImGui::Text( fp3d_ui::text( "Anesthetic charges %d", "消耗麻醉剂 %d" ), remote->implant_cost );
                        }
                        if( remote->implant_program ) {
                            ImGui::TextUnformatted( fp3d_ui::text( "Consumes the installation program.", "会消耗安装程序。" ) );
                        }
                        for( const auto &trait : remote->implant_losses ) {
                            ImGui::Text( fp3d_ui::text( "Removes %s", "移除特性 %s" ), trait.c_str() );
                        }
                        ImGui::PopTextWrapPos();
                        if( ImGui::MenuItem( fp3d_ui::text( "Confirm operation", "确认手术" ) ) ) {
                            peer->request( index, "confirm_implant" );
                        }
                        ImGui::MenuItem( fp3d_ui::text( "Cancel", "取消" ) );
                        ImGui::EndMenu();
                    }
                    if( ( !remote->spells.empty() || remote->study_page ) &&
                        ImGui::BeginMenu( fp3d_ui::text( "Study a spell", "研习法术" ) ) ) {
                        peer_spell_choices( index );
                        ImGui::EndMenu();
                    }
                    draw_peer_gunmod_options( index );
                    if( !remote->compatible_tools.empty() &&
                        ImGui::BeginMenu( fp3d_ui::text( "Install on tool", "安装到工具" ) ) ) {
                        for( const auto &[tool, permanent] : remote->compatible_tools ) {
                            if( static_cast<size_t>( tool ) >= view.entries.size() ) {
                                continue;
                            }
                            ImGui::PushID( tool );
                            const char *label = view.entries[tool].name.c_str();
                            if( permanent ) {
                                if( ImGui::BeginMenu( label ) ) {
                                    if( ImGui::MenuItem( fp3d_ui::text( "Confirm permanent installation",
                                                                      "确认永久安装（无法拆除）" ) ) ) {
                                        peer->request( index, "permanent_toolmod", tool );
                                    }
                                    ImGui::EndMenu();
                                }
                            } else if( ImGui::MenuItem( label ) ) {
                                peer->request( index, "toolmod", tool );
                            }
                            ImGui::PopID();
                        }
                        ImGui::EndMenu();
                    }
                    const auto work_selection = [&]() {
                        return selected.count( index ) ? std::vector<size_t>( selected.begin(), selected.end() ) :
                               std::vector<size_t>{ index };
                    };
                    if( ( remote->heat_pack >= 0 || remote->heat_kind ) &&
                        ImGui::BeginMenu( fp3d_ui::text( "Heat food", "加热食物" ) ) ) {
                        const auto batch = work_selection();
                        if( remote->heat_pack >= 0 && batch.size() == 1 &&
                            ImGui::MenuItem( fp3d_ui::text( "Use a heat pack", "消耗一个加热包" ) ) ) {
                            peer->request( index, "heat_pack", remote->heat_pack );
                        }
                        const bool single = batch.size() == 1 && remote->heat_kind;
                        if( single && count > 1 && !peer->heaters.empty() ) {
                            ImGui::SetNextItemWidth( 140 * scale );
                            ImGui::InputInt( fp3d_ui::text( "Portions (0 = all)", "加热份数（0 为全部）" ),
                                             &popup_heat_quantity );
                            popup_heat_quantity = std::clamp( popup_heat_quantity, 0, count );
                        }
                        const int quantity = single && count > 1 ? popup_heat_quantity : 0;
                        const bool split_liquid = quantity && quantity < count && remote->heat_kind == 2;
                        if( peer->heater_page || peer->more_heaters ) {
                            ImGui::BeginDisabled( !peer->pending.empty() );
                            if( peer->heater_page && ImGui::Button( fp3d_ui::text( "Previous", "上一页" ) ) ) {
                                peer->turn_heaters( -1 );
                            }
                            if( peer->heater_page ) {
                                ImGui::SameLine();
                            }
                            ImGui::Text( fp3d_ui::text( "Page %d", "第 %d 页" ), peer->heater_page + 1 );
                            if( peer->more_heaters ) {
                                ImGui::SameLine();
                                if( ImGui::Button( fp3d_ui::text( "Next", "下一页" ) ) ) {
                                    peer->turn_heaters( 1 );
                                }
                            }
                            ImGui::EndDisabled();
                        }
                        for( size_t i = 0; i < peer->heaters.size(); ++i ) {
                            const auto &source = peer->heaters[i];
                            const int cost = peer->heat_cost( i, batch, quantity );
                            if( !( source.kinds & remote->heat_kind ) ) {
                                continue;
                            }
                            ImGui::PushID( source.key.c_str() );
                            if( ImGui::BeginMenu( source.label.c_str(), cost >= 0 ) ) {
                                if( cost > 0 ) {
                                    ImGui::Text( fp3d_ui::text( "Energy: %d / %d", "耗能 %d / 可用 %d" ),
                                                 cost, source.remaining );
                                }
                                if( !split_liquid ) {
                                    const auto label = quantity ? string_format(
                                                           fp3d_ui::text( "Heat %d portions", "加热 %d 份" ), quantity ) :
                                                       string_format( fp3d_ui::text( "Heat %zu stacks", "加热 %zu 组" ),
                                                                      batch.size() );
                                    if( ImGui::MenuItem( label.c_str() ) ) {
                                        peer->request( index, "batch_heat", static_cast<int>( i ), quantity, batch );
                                    }
                                }
                                if( single && remote->heat_kind == 2 ) {
                                    ImGui::TextDisabled( "%s", fp3d_ui::text( "Pour hot liquid into an empty container",
                                                         "加热后装入空容器" ) );
                                    for( const auto &[dest, limit] : remote->heat_outputs ) {
                                        const auto &container = view.entries[dest];
                                        const auto name = string_format( "%d. %s (%s)", dest + 1,
                                                                        remove_color_tags( container.name ),
                                                                        remove_color_tags( container.group ) );
                                        const auto capacity = string_format( fp3d_ui::text( "Up to %d", "最多 %d" ), limit );
                                        if( ImGui::MenuItem( name.c_str(), capacity.c_str(), false,
                                                             ( quantity ? quantity : count ) <= limit ) ) {
                                            peer->request( index, "batch_heat", static_cast<int>( i ), quantity, batch, dest );
                                        }
                                    }
                                    if( remote->heat_outputs.empty() ) {
                                        ImGui::TextDisabled( "%s", fp3d_ui::text( "No suitable container.", "没有合适的空容器。" ) );
                                    }
                                }
                                ImGui::EndMenu();
                            }
                            ImGui::PopID();
                        }
                        ImGui::EndMenu();
                    }
                    if( remote->wash_tool >= 0 &&
                        ImGui::BeginMenu( fp3d_ui::text( "Wash", "洗涤" ) ) ) {
                        for( int choice = 0; choice < 6; ++choice ) {
                            if( remote->wash_options & ( 1 << choice ) ) {
                                const auto label = peer->wash_label( choice );
                                const auto batch = work_selection();
                                const bool compatible = std::all_of( batch.begin(), batch.end(), [&]( size_t id ) {
                                    return id < peer->details.size() &&
                                           ( peer->details[id].wash_options & ( 1 << choice ) );
                                } );
                                const auto action = batch.size() > 1 ?
                                                    string_format( fp3d_ui::text( "Wash %zu stacks", "洗涤 %zu 组" ),
                                                            batch.size() ) : std::string();
                                if( ImGui::MenuItem( label.c_str(), action.c_str(), false, compatible ) ) {
                                    peer->request( index, "wash", remote->wash_tool, choice, batch );
                                }
                            }
                        }
                        ImGui::EndMenu();
                    }
                    if( remote->durability_damage > 0 && remote->id && !view.entries[index].nearby &&
                        ImGui::MenuItem( fp3d_ui::text( "Choose repair tool...", "选择修理工具…" ) ) ) {
                        peer->request( index, "repair_tools" );
                    }
                    if( remote->repair_tool >= 0 && static_cast<size_t>( remote->repair_tool ) < view.entries.size() &&
                        ImGui::BeginMenu( fp3d_ui::text( "Repair once", "修理一次" ) ) ) {
                        const int kit = remote->repair_tool;
                        if( ImGui::MenuItem( view.entries[kit].name.c_str() ) ) {
                            peer->request( index, "repair", kit );
                        }
                        ImGui::EndMenu();
                    }
                    if( remote->repeat_mending &&
                        ImGui::BeginMenu( fp3d_ui::text( "Keep mending", "连续修补衣物" ) ) ) {
                        ImGui::TextUnformatted( view.entries[remote->repair_tool].name.c_str() );
                        ImGui::TextWrapped( "%s", fp3d_ui::text(
                            "Each attempt can use materials or damage the clothing. Stop when mended or after damage.",
                            "每次尝试都可能消耗材料或损坏衣物。修好或进一步损坏时停止。" ) );
                        if( ImGui::MenuItem( fp3d_ui::text( "Confirm", "确认" ) ) ) {
                            peer->request( index, "confirm_mending", remote->repair_tool );
                        }
                        ImGui::MenuItem( fp3d_ui::text( "Cancel", "取消" ) );
                        ImGui::EndMenu();
                    }
                    if( option( detail::fertilize_zone, fp3d_ui::text( "Fertilize plots with this type", "用此种肥料给农田施肥" ), tool_hint ) ) {
                        peer->request( index, "fertilize_zone" );
                    }
                    if( option( detail::mine_zone, fp3d_ui::text( "Mine in mining zones", "前往采矿区采矿" ), tool_hint ) ) {
                        peer->request( index, "mine_zone" );
                    }
                    if( option( detail::trees_zone, fp3d_ui::text( "Chop trees in logging zones", "前往伐木区伐木" ), tool_hint ) ) {
                        peer->request( index, "trees_zone" );
                    }
                    if( option( detail::planks_zone, fp3d_ui::text( "Cut planks in wood zones", "前往木材区制板" ), tool_hint ) ) {
                        peer->request( index, "planks_zone" );
                    }
                    if( option( detail::fish_zone, fp3d_ui::text( "Fish at a fishing zone", "前往钓鱼区垂钓" ), tool_hint ) ) {
                        peer->request( index, "fish_zone" );
                    }
                    if( option( detail::mop_zone, fp3d_ui::text( "Mop cleaning zones", "清扫清洁区" ), tool_hint ) ) {
                        peer->request( index, "mop_zone" );
                    }
                    if( remote->infusion && ImGui::MenuItem( fp3d_ui::text( "Infuse saline", "输注生理盐水" ) ) ) {
                        peer->request( index, "infuse" );
                    }
                    if( remote->phone_count && ImGui::BeginMenu( fp3d_ui::text( "Recover phones", "恢复手机" ) ) ) {
                        ImGui::TextDisabled( "%s%d", fp3d_ui::text( "All carried locked phones: ", "全部随身锁定手机数量 " ),
                                             remote->phone_count );
                        if( ImGui::MenuItem( fp3d_ui::text( "Simple recovery (erase all data)", "简单恢复（清除全部数据）" ) ) ) {
                            peer->request( index, "recover", 0 );
                        }
                        if( ImGui::MenuItem( fp3d_ui::text( "Advanced recovery (keep data)", "高级恢复（保留数据）" ),
                                             nullptr, false, remote->advanced_recovery ) ) {
                            peer->request( index, "recover", 1 );
                        }
                        ImGui::EndMenu();
                    }
                    if( remote->controller && ImGui::BeginMenu( fp3d_ui::text( "Robot control", "控制机器人" ) ) ) {
                        robot_options( index );
                        ImGui::EndMenu();
                    }
                    if( remote->portable && ImGui::BeginMenu( fp3d_ui::text( "Choose game", "选择游戏" ) ) ) {
                        for( int game = 1; game <= portable_program_count; ++game ) {
                            if( ImGui::MenuItem( portable_program_name( game ).c_str() ) ) {
                                peer->request( index, "program", game );
                            }
                        }
                        ImGui::EndMenu();
                    }
                    if( !remote->play_with.empty() &&
                        ImGui::BeginMenu( fp3d_ui::text( "Play with friends", "邀请同伴游玩" ) ) ) {
                        ImGui::TextUnformatted( remote->play_with.c_str() );
                        if( ImGui::MenuItem( fp3d_ui::text( "Invite and play", "邀请并开始" ) ) ) {
                            peer->request( index, "play_together" );
                        }
                        ImGui::EndMenu();
                    }
                    if( option( detail::play, fp3d_ui::text( "Play alone", "独自游玩" ), tool_hint ) ) {
                        peer->request( index, "play" );
                    }
                    if( option( detail::relax, fp3d_ui::text( "Relax", "放松" ), tool_hint ) ) {
                        peer->request( index, "relax" );
                    }
                    if( remote->connect && ImGui::MenuItem( ( remote->actions & detail::reel ) ?
                            fp3d_ui::text( "Reel in and connect", "收线后连接" ) :
                            remote->disconnect ? fp3d_ui::text( "Connect loose end", "连接另一端" ) :
                            fp3d_ui::text( "Connect cable", "连接线缆" ) ) ) {
                        peer->request( index, "link" );
                    }
                    if( remote->disconnect && ImGui::MenuItem(
                            fp3d_ui::text( "Disconnect cable", "断开线缆" ) ) ) {
                        peer->request( index, "unlink" );
                    }
                    if( ( remote->actions & detail::reel ) &&
                        ImGui::MenuItem( fp3d_ui::text( "Reel in cable", "收起线缆" ) ) ) {
                        peer->request( index, "reel" );
                    }
                    if( ( remote->layer_options & detail::sortable ) &&
                        ImGui::BeginMenu( fp3d_ui::text( "Armor layers", "穿戴层次" ) ) ) {
                        if( ImGui::MenuItem( fp3d_ui::text( "Move inward", "向内移一层" ), nullptr,
                                             false, remote->layer_options & detail::inner ) ) {
                            peer->request( index, "layer_inner" );
                        }
                        if( ImGui::MenuItem( fp3d_ui::text( "Move outward", "向外移一层" ), nullptr,
                                             false, remote->layer_options & detail::outer ) ) {
                            peer->request( index, "layer_outer" );
                        }
                        if( ( remote->layer_options & detail::sided ) &&
                            ImGui::MenuItem( fp3d_ui::text( "Swap side", "切换穿戴侧" ) ) ) {
                            peer->request( index, "layer_side" );
                        }
                        const bool hidden = remote->layer_options & detail::hidden;
                        if( ImGui::MenuItem( hidden ? fp3d_ui::text( "Show on character", "在人物上显示" ) :
                                             fp3d_ui::text( "Hide on character", "在人物上隐藏" ) ) ) {
                            peer->request( index, hidden ? "layer_show" : "layer_hide" );
                        }
                        if( ImGui::MenuItem( fp3d_ui::text( "Sort by layer", "按穿戴层次排序" ) ) ) {
                            peer->request( index, "layer_sort" );
                        }
                        ImGui::EndMenu();
                    }
                    if( !remote->tent_directions.empty() &&
                        ImGui::BeginMenu( fp3d_ui::text( "Pitch tent", "搭建帐篷" ) ) ) {
                        peer_pitch_choices( index );
                        ImGui::EndMenu();
                    }
                    if( ( remote->actions & detail::outfit ) &&
                        ImGui::MenuItem( fp3d_ui::text( "Change outfit", "整套换装" ) ) ) {
                        peer->request( index, "outfit" );
                    }
                    if( option( detail::salvage, fp3d_ui::text( "Cut up all eligible items underfoot",
                                                      "剪碎脚下所有可回收物品" ), tool_hint ) ) {
                        peer->request( index, "salvage" );
                    }
                    if( remote->switch_light &&
                        ImGui::MenuItem( remote->active ? fp3d_ui::text( "Turn light off", "关灯" ) :
                                         fp3d_ui::text( "Turn light on", "开灯" ) ) ) {
                        peer->request( index, "switch_light" );
                    }
                    if( option( detail::hand_crank, fp3d_ui::text( "Hand-crank charger", "手摇充电" ), battery_hint ) ) {
                        peer->request( index, "hand_crank" );
                    }
                    if( option( detail::meditate, fp3d_ui::text( "Meditate", "冥想" ), meditation_hint ) ) {
                        peer->request( index, "meditate" );
                    }
                    if( remote->document_page < 0 ) {
                        if( ImGui::MenuItem( fp3d_ui::text( "Load documents...", "加载文档…" ) ) ) {
                            peer->request( index, "document_page", 0 );
                        }
                    } else if( ( !remote->documents.empty() || !remote->erase_files.empty() ||
                                 !remote->ebooks.empty() || remote->document_page > 0 ) &&
                               ImGui::BeginMenu( fp3d_ui::text( "Documents", "文档管理" ) ) ) {
                        document_options( index );
                        ImGui::EndMenu();
                    }
                    if( !remote->fixes.empty() && ImGui::BeginMenu( fp3d_ui::text( "Mend fault", "排除故障" ) ) ) {
                        peer_mend_choices( index );
                        ImGui::EndMenu();
                    }
                    if( !remote->styles.empty() && ImGui::BeginMenu( remote->beard ?
                            fp3d_ui::text( "Trim beard", "修面" ) : fp3d_ui::text( "Cut hair", "理发" ) ) ) {
                        for( size_t i = 0; i < remote->styles.size(); ++i ) {
                            ImGui::PushID( static_cast<int>( i ) );
                            if( ImGui::MenuItem( remote->styles[i].c_str() ) ) {
                                peer->request( index, "groom", static_cast<int>( i ) );
                            }
                            ImGui::PopID();
                        }
                        ImGui::EndMenu();
                    }
                    if( option( detail::pulp, fp3d_ui::text( "Pulp corpse", "砸碎尸体" ), corpse_hint ) ) {
                        peer->request( index, "pulp" );
                    }
                    if( ( menu->visible & detail::butcher_mask ) &&
                        ImGui::BeginMenu( fp3d_ui::text( "Butchery", "处理尸体" ) ) ) {
                        uilist list;
                        realtime::butchery_menu( list, ( remote->actions & detail::butcher_mask ) / detail::butcher,
                                                 remote->butcher_info );
                        for( const auto &entry : list.entries ) {
                            const int slot = entry.retval;
                            const std::string label = remove_color_tags( entry.txt + "   " + entry.ctxt );
                            const char *name = label.c_str();
                            if( !( remote->actions & ( detail::butcher << slot ) ) ) {
                                command( name, false, corpse_hint );
                                continue;
                            }
                            const int warning = ( remote->butcher_warnings >> ( 2 * slot ) ) & 3;
                            if( !warning ) {
                                if( ImGui::MenuItem( name ) ) {
                                    peer->request( index, "butcher", slot );
                                }
                            } else if( ImGui::BeginMenu( name ) ) {
                                ImGui::PushTextWrapPos( ImGui::GetFontSize() * 24 );
                                if( warning & 1 ) {
                                    ImGui::TextUnformatted( fp3d_ui::text( "This will hurt your morale.",
                                                            "这样做会降低你的士气。" ) );
                                }
                                if( warning & 2 ) {
                                    ImGui::TextUnformatted( fp3d_ui::text( "Nearby witnesses may turn against you.",
                                                            "附近的目击者可能会对你产生敌意。" ) );
                                }
                                ImGui::PopTextWrapPos();
                                if( ImGui::MenuItem( fp3d_ui::text( "Proceed", "确认继续" ) ) ) {
                                    peer->request( index, "butcher", slot, warning );
                                }
                                ImGui::MenuItem( fp3d_ui::text( "Cancel", "取消" ) );
                                ImGui::EndMenu();
                            }
                            if( ImGui::IsItemHovered( ImGuiHoveredFlags_DelayNormal ) ) {
                                ImGui::BeginTooltip();
                                ImGui::PushTextWrapPos( ImGui::GetFontSize() * 24 );
                                ImGui::TextUnformatted( remove_color_tags( entry.desc ).c_str() );
                                ImGui::PopTextWrapPos();
                                ImGui::EndTooltip();
                            }
                        }
                        ImGui::EndMenu();
                    }
                    if( option( detail::unfold, fp3d_ui::text( "Unfold vehicle", "展开载具" ), vehicle_hint ) ) {
                        peer->request( index, "unfold" );
                    }
                    if( remote->craft && remote->sprite != "disassembly" &&
                        ImGui::MenuItem( fp3d_ui::text( "Resume crafting", "继续制作" ) ) ) {
                        peer->request( index, "resume" );
                    }
                    ImGui::EndPopup();
                    ImGui::PopID();
                    return;
                }
                if( live_world && popup_owner == loc ) {
                    const char *open_label = fp3d_ui::text( "Open seal", "拆封" );
                    if( popup_seals.pocket_count == 1 && !popup_seals.options.empty() ) {
                        if( ImGui::MenuItem( open_label ) ) {
                            pending_seal = popup_seals.options.front();
                        }
                    } else if( !popup_seals.options.empty() && ImGui::BeginMenu( open_label ) ) {
                        for( const auto &seal : popup_seals.options ) {
                            // Avoid exposing the hidden contents of an opaque, sealed pocket.
                            const auto label = string_format( fp3d_ui::text( "Pocket %d", "口袋 %d" ), seal.number );
                            if( ImGui::MenuItem( label.c_str() ) ) {
                                pending_seal = seal;
                            }
                        }
                        ImGui::EndMenu();
                    }
                    if( popup_seals.needs_upright ) {
                        ImGui::TextDisabled( "%s", fp3d_ui::text( "Wield or set down before opening to avoid spills.",
                                             "请先手持或放到地上再拆封，以免洒出。" ) );
                    }
                }
                if( popup_owner == loc ) {
                    draw_pours( popup_pours, [&]( size_t row ) {
                        pending_pour = popup_pours[row].second;
                        pending_pour->requested = popup_pour_quantity;
                    } );
                    draw_pours( popup_ground, [&]( size_t row ) {
                        pending_pour = popup_ground[row].second;
                        pending_pour->requested = popup_ground_quantity;
                    }, true );
                }
                if( !liquid && ImGui::BeginMenu( fp3d_ui::text( "Move to nearby source", "移动到附近来源" ) ) ) {
                    for( size_t i = 0; i < view.groups.size(); ++i ) {
                        const auto &group = view.groups[i];
                        if( !group.tile ) {
                            continue;
                        }
                        ImGui::PushID( static_cast<int>( i ) );
                        if( ImGui::MenuItem( group.name.c_str() ) ) {
                            submit( kind::place, index, {}, popup_quantity, group.tile, group.vehicle );
                        }
                        ImGui::PopID();
                    }
                    ImGui::EndMenu();
                }
                if( popup_unload && popup_unload->targets.front() == loc ) {
                    const auto &numbers = popup_unload->pocket_numbers;
                    const auto &counts = popup_unload->counts;
                    if( ( counts.size() > 1 || counts.front() > 1 ) &&
                        ImGui::BeginMenu( fp3d_ui::text( "Take individual items", "按物品取出" ) ) ) {
                        for( size_t row = 0; row < counts.size(); ++row ) {
                            const item_location &stack = popup_unload->targets[row + 1];
                            const int available = counts[row];
                            if( !stack || available <= 0 || stack->count() != available ||
                                stack->typeId().str() != popup_unload->types[row + 1] ) {
                                ImGui::TextDisabled( "%s", fp3d_ui::text( "Contents changed. Reopen the menu.",
                                                     "内容已变化，请重新打开菜单。" ) );
                                continue;
                            }
                            ImGui::PushID( static_cast<int>( row ) );
                            const auto title = string_format( fp3d_ui::text( "Pocket %d · %s", "口袋 %d · %s" ),
                                                              numbers[row], remove_color_tags( stack->tname() ) );
                            if( available > 1 && stack->count_by_charges() && stack->empty() ) {
                                if( ImGui::BeginMenu( title.c_str() ) ) {
                                    if( popup_unload_row != row ) {
                                        popup_unload_row = row;
                                        popup_unload_quantity = 1;
                                    }
                                    ImGui::SetNextItemWidth( 140 * scale );
                                    ImGui::InputInt( fp3d_ui::text( "Quantity", "数量" ), &popup_unload_quantity );
                                    popup_unload_quantity = std::clamp( popup_unload_quantity, 1, available );
                                    if( ImGui::MenuItem( fp3d_ui::text( "Take selected quantity", "取出所选数量" ) ) ) {
                                        pending_unload = popup_unload->for_stack( row, popup_unload_quantity );
                                    }
                                    const auto all = string_format( fp3d_ui::text( "Take all %d", "全部取出（%d）" ), available );
                                    if( ImGui::MenuItem( all.c_str() ) ) {
                                        pending_unload = popup_unload->for_stack( row, available );
                                    }
                                    ImGui::EndMenu();
                                }
                            } else if( ImGui::MenuItem( title.c_str() ) ) {
                                pending_unload = popup_unload->for_stack( row, available );
                            }
                            ImGui::PopID();
                        }
                        ImGui::EndMenu();
                    }
                    const char *label = fp3d_ui::text( "Unload contents", "取出容器内物品" );
                    if( numbers.front() == numbers.back() ) {
                        const auto single = loc->get_all_contained_pockets().size() == 1 ?
                                            std::string( label ) : string_format( fp3d_ui::text(
                                                    "Take solids from pocket %d", "取出口袋 %d 中的固体物品" ), numbers.front() );
                        if( ImGui::MenuItem( single.c_str() ) ) {
                            pending_unload = popup_unload->for_pocket( numbers.front() );
                        }
                    } else if( ImGui::BeginMenu( label ) ) {
                        if( ImGui::MenuItem( fp3d_ui::text( "All available solids", "全部可取的固体物品" ) ) ) {
                            pending_unload = *popup_unload;
                        }
                        int previous = 0;
                        for( const int number : numbers ) {
                            if( number == previous ) {
                                continue;
                            }
                            previous = number;
                            const auto pocket = string_format( fp3d_ui::text( "Pocket %d", "口袋 %d" ), number );
                            if( ImGui::MenuItem( pocket.c_str() ) ) {
                                pending_unload = popup_unload->for_pocket( number );
                            }
                        }
                        ImGui::EndMenu();
                    }
                }
                if( live_world && loc->is_estorage() && !loc->is_browsed() &&
                    efile_activity_actor::edevice_has_use( loc.get_item() ) &&
                    ImGui::MenuItem( fp3d_ui::text( "Browse device files", "浏览设备文件" ), nullptr,
                                     false, !loc->is_broken_on_active() && loc->ammo_sufficient( &you ) ) ) {
                    pending_browse = browse_device{ loc };
                }
                if( live_world && loc->is_estorage() &&
                    efile_activity_actor::edevice_has_use( loc.get_item() ) &&
                    ImGui::BeginMenu( fp3d_ui::text( "Manage files", "管理文件" ) ) ) {
                    device_choices( loc );
                    ImGui::EndMenu();
                }
                if( live_world && loc->is_estorage() &&
                    ImGui::BeginMenu( fp3d_ui::text( "Read e-book", "阅读电子书" ) ) ) {
                    ebook_choices( loc );
                    ImGui::EndMenu();
                }
                if( live_world && loc->is_book() &&
                    ImGui::MenuItem( loc->type->can_use( "learn_spell" ) ?
                                     fp3d_ui::text( "Study a spell", "研习法术" ) :
                                     you.has_identified( loc->typeId() ) ?
                                     fp3d_ui::text( "Read once", "阅读一次" ) :
                                     fp3d_ui::text( "Skim book", "浏览书籍" ) ) ) {
                    submit( kind::use, index, {}, 1 );
                }
                if( live_world && you.can_study_until_level( *loc ) ) {
                    for( const auto goal : realtime::study_goals ) {
                        if( ImGui::MenuItem( realtime::study_label( goal ) ) ) {
                            pending_study = study_book{ loc, {}, goal };
                        }
                    }
                }
                draw_local_gunmod_options( loc );
                if( live_world && loc->is_craft() && !resume ) {
                    if( ImGui::MenuItem( fp3d_ui::text( "Resume crafting", "继续制作" ) ) ) {
                        submit( kind::use, index );
                    }
                    if( popup_owner == loc && loc->item_counter == 10000000 &&
                        loc->has_var( "realtime_craft_output" ) ) {
                        draw_craft_tanks( index, loc, !activity_pending );
                    }
                }
                ImGui::EndPopup();
            }
            if( expanded && depth < 15 ) {
                auto child_tracks = tracks;
                child_tracks.push_back( has_next );
                if( inline_pocket ) {
                    pocket_items( *pockets.front(), depth + 1, child_tracks );
                } else {
                    for( size_t i = 0; i < pockets.size(); ++i ) {
                        pocket_row( *pockets[i], index, depth + 1, i + 1 < pockets.size(), child_tracks );
                    }
                }
            }
            ImGui::PopID();
        }

        void pocket_items( const fp3d_inventory::group &pocket, int depth,
                           const std::vector<bool> &tracks ) {
            for( size_t i = 0; i < pocket.entries.size(); ++i ) {
                item_card( pocket.entries[i], depth, true, i + 1 < pocket.entries.size(), tracks );
            }
        }

        void pocket_row( const fp3d_inventory::group &group, size_t owner_index, int depth, bool has_next,
                         const std::vector<bool> &tracks ) {
            ImGui::PushID( group.pocket_index );
            const std::string key = "fp3d_inventory_pocket_open_" + std::to_string( group.pocket_index );
            item_location owner = group.container;
            const auto owner_id = peer ? peer->details[owner_index].id : 0;
            bool expanded = peer ? peer->expanded( owner_id, group.pocket_index, group.nearby ) :
                            owner->get_var( key, std::string( group.nearby ? "1" : "0" ) ) == "1";
            const ImVec2 group_min = ImGui::GetCursorScreenPos();
            const float group_width = ImGui::GetContentRegionAvail().x;
            ImGui::BeginGroup();
            const float step = indent_tree_row( depth );
            const float height = std::max( ImGui::GetTextLineHeight() + 10 * scale, 30 * scale );
            if( ImGui::Selectable( "##pocket", false, ImGuiSelectableFlags_NoPadWithHalfSpacing,
                                   ImVec2( 0, height ) ) && !marquee ) {
                expanded = !expanded;
                if( peer ) {
                    peer->expand( owner_id, group.pocket_index, expanded );
                } else {
                    owner->set_var( key, std::string( expanded ? "1" : "0" ) );
                }
            }
            const ImVec2 min = ImGui::GetItemRectMin();
            const ImVec2 max = ImGui::GetItemRectMax();
            const float middle = ( min.y + max.y ) / 2;
            item_background( min, max, true, ImGui::IsItemHovered(), false );
            tree_guides( min, max, step, has_next, tracks, expanded && !group.entries.empty() );
            row_arrow( min, middle, expanded );
            const size_t prefix = group.name.find( fp3d_ui::text( " / Pocket ", " / 口袋 " ) );
            const std::string label = prefix == std::string::npos ? group.name : group.name.substr( prefix + 3 );
            tree_row_label( min, max, min.x + 23 * scale, middle, label,
                            group.entries.empty() ? fp3d_ui::text( " · Empty", " · 空" ) : "",
                            group.capacity_l > 0 ? string_format( "%.1f / %.1f L", group.used_l,
                                    group.capacity_l ) : "", palette::heading );
            if( ImGui::IsItemHovered() ) {
                ImGui::BeginTooltip();
                ImGui::TextUnformatted( label.c_str() );
                ImGui::Text( fp3d_ui::text( "Weight %.2f / %.2f kg", "重量 %.2f / %.2f kg" ),
                             group.used_kg, group.capacity_kg );
                if( group.max_length_cm > 0 ) {
                    ImGui::Text( fp3d_ui::text( "Maximum length %.1f cm", "最大长度 %.1f 厘米" ), group.max_length_cm );
                }
                ImGui::TextUnformatted( fp3d_ui::text( "Drop items into this pocket.", "可拖入此口袋" ) );
                ImGui::EndTooltip();
            }
            target( fp3d_inventory::operation_kind::insert, group.container, std::nullopt, false,
                    group.pocket_index, false, static_cast<int>( owner_index ) );
            if( expanded ) {
                auto child_tracks = tracks;
                child_tracks.push_back( has_next );
                pocket_items( group, depth + 1, child_tracks );
            }
            ImGui::EndGroup();
            const ImVec2 group_max( group_min.x + group_width, ImGui::GetItemRectMax().y );
            if( ImGui::BeginDragDropTargetCustom( ImRect( group_min, group_max ),
                                                 ImGui::GetID( "pocket_drop" ) ) ) {
                accept_drop( fp3d_inventory::operation_kind::insert, group.container, std::nullopt,
                             false, group.pocket_index, false, static_cast<int>( owner_index ) );
            }
            ImGui::PopID();
        }

        void select_pickup_source( size_t index, bool reveal = false ) {
            pickup_source_index = index;
            pickup_source_changed = true;
            reveal_pickup_source = reveal;
            selected.clear();
            marquee_origin.reset();
            update_pickup_highlight();
        }

        void show_pickup_source( const fp3d_inventory::pickup_source_key &key, bool reveal ) {
            const auto group = fp3d_inventory::pickup_source_group( view, key );
            if( !group ) {
                return;
            }
            const auto source = std::find_if( pickup_sources.begin(), pickup_sources.end(),
            [&]( const auto &entry ) { return entry.group == group; } );
            if( source != pickup_sources.end() ) {
                select_pickup_source( source - pickup_sources.begin(), reveal );
                if( reveal ) {
                    small_tab = 2;
                }
            }
        }

        void finish_pickup_focus() {
            if( const auto receipt = std::exchange( pickup_focus, nullptr ) ) {
                if( const auto source = receipt->focus( here, view ) ) {
                    show_pickup_source( *source, true );
                }
            }
        }

        void refresh_pickup_sources() {
            // Rows belong to a single local capture or authoritative peer revision.
            filtered_groups.clear();
            if( cabin_cargo ) {
                // Keep exactly one source, even as the ground below the car changes.
                pickup_source_index = 0;
                pickup_sources.clear();
                for( size_t i = 0; i < view.groups.size(); ++i ) {
                    const auto &group = view.groups[i];
                    if( group.vehicle && group.tile == pickup_target ) {
                        pickup_sources.push_back( { group.name, group.source_sprite, i, group.tile,
                                                    fp3d_inventory::pickup_site( here, here.get_bub( *group.tile ), true ) } );
                        break;
                    }
                }
                if( pickup_sources.empty() ) {
                    pickup_sources.emplace_back();
                    is_open = false;
                }
                update_pickup_highlight();
                return;
            }
            const pickup_source old = pickup_sources.empty() ? pickup_source{} :
                                      pickup_sources[pickup_source_index];
            const auto ground = peer ? peer->ground_sprite :
                                here.ter( pickup_target ? here.get_bub( *pickup_target ) :
                                          you.pos_bub( here ) ).id().str();
            pickup_sources = { { fp3d_ui::text( "Ground", "地面" ), ground, std::nullopt, std::nullopt, std::nullopt } };
            for( size_t i = 0; i < view.groups.size(); ++i ) {
                const auto &group = view.groups[i];
                if( ( peer ? !group.nearby : !group.tile ) || ( pickup_target && group.tile != pickup_target ) ) {
                    continue;
                }
                if( group.source_sprite.empty() ) {
                    if( pickup_target ) {
                        pickup_sources.front().group = i;
                    }
                } else {
                    std::optional<fp3d_inventory::pickup_site> site;
                    if( !peer && group.tile ) {
                        site.emplace( here, here.get_bub( *group.tile ), group.vehicle );
                    }
                    pickup_sources.push_back( { group.name, group.source_sprite, i, group.tile, std::move( site ) } );
                }
            }
            const auto found = std::find_if( std::next( pickup_sources.begin() ), pickup_sources.end(),
            [&]( const auto &source ) {
                return !old.sprite.empty() && source.sprite == old.sprite && source.tile == old.tile &&
                       source.name == old.name;
            } );
            pickup_source_index = found == pickup_sources.end() ? 0 :
                                  static_cast<size_t>( found - pickup_sources.begin() );
            update_pickup_highlight();
        }

        void update_pickup_highlight() const {
            if( !peer ) {
                update_player_pose();
            }
            using highlight = fp3d_compositor::pickup_highlight;
            if( pickup_source_index >= pickup_sources.size() || !pickup_sources[pickup_source_index].tile ||
                ( pickup_source_index == 0 && !cabin_cargo ) || !pickup_sources[pickup_source_index].group ||
                !fp3d_compositor::view_3d() ) {
                fp3d_compositor::set_pickup_highlight( std::nullopt );
                return;
            }
            const auto &source = pickup_sources[pickup_source_index];
            fp3d_compositor::set_pickup_highlight( highlight{
                view.groups[*source.group].vehicle ? highlight::kind::vehicle : highlight::kind::furniture,
                *source.tile, source.sprite, {} } );
        }

        void update_player_pose() const {
            if( !showing_panel ) {
                return;
            }
            if( pickup_mode ) {
                const auto &source = pickup_sources[pickup_source_index];
                const bool cargo = source.group && view.groups[*source.group].vehicle;
                fp3d_compositor::set_player_panel_pose( false,
                        source.tile.value_or( pickup_target.value_or( you.pos_abs() ) ), cargo );
            } else {
                fp3d_compositor::set_player_panel_pose( thinking_pose );
            }
        }

        void set_inventory_font_scale() const {
            const auto *parent = ImGui::GetCurrentWindow()->ParentWindow;
            ImGui::SetWindowFontScale( font_multiplier / ( parent ? parent->FontWindowScale : 1.f ) );
        }

        ImVec2 inventory_popup_size( const std::vector<std::string> &text,
                                    const std::vector<std::string> &buttons,
                                    float min_width, float max_width,
                                    float body_extra, float max_button_height ) const {
            const ImGuiStyle &style = ImGui::GetStyle();
            const ImVec2 screen = ImGui::GetMainViewport()->WorkSize;
            const float width_limit = std::max( 1.f, std::min( max_width * scale, screen.x * .85f ) );
            const float height_limit = std::max( 1.f, screen.y * .85f );
            float natural_width = std::min( min_width * scale, width_limit );
            const float padding = 2 * style.WindowPadding.x + style.ScrollbarSize + 2;
            for( const std::string &line : text ) {
                natural_width = std::max( natural_width, ImGui::CalcTextSize( line.c_str() ).x + padding );
            }
            for( const std::string &label : buttons ) {
                natural_width = std::max( natural_width, ImGui::CalcTextSize( label.c_str() ).x +
                                          2 * style.FramePadding.x + padding );
            }
            const float width = std::min( width_limit, natural_width );
            const float wrap = std::max( 1.f, width - padding );
            float height = ImGui::GetFrameHeight() + 2 * style.WindowPadding.y + body_extra;
            for( const std::string &line : text ) {
                height += ImGui::CalcTextSize( line.c_str(), nullptr, false, wrap ).y +
                          style.ItemSpacing.y;
            }
            for( size_t i = 0; i < buttons.size(); ++i ) {
                height += std::max( ImGui::GetFrameHeight(), max_button_height ) + style.ItemSpacing.y;
            }
            return ImVec2( std::ceil( width ), std::ceil( std::min( height, height_limit ) ) );
        }

        void file_choices( const item_location &reader, const item_location &device,
                           efile_action operation, const char *label ) {
            const bool from = efile_activity_actor::efile_action_is_from( operation );
            auto source = from ? reader : device;
            const auto &destination = from ? device : reader;
            if( !ImGui::BeginMenu( label ) ) {
                return;
            }
            if( operation != EF_WIPE ) {
                ImGui::TextDisabled( fp3d_ui::text( "Free space: %s", "剩余空间 %s" ),
                                     units::display( destination->remaining_ememory() ).c_str() );
            }
            // Freeze the list while choosing. A refresh must not move the
            // confirmation onto another file, or rescan storage every frame.
            if( ImGui::IsWindowAppearing() || !file_batch || file_batch->reader != reader ||
                file_batch->devices.front() != device || file_batch->action != operation ) {
                file_rows.clear();
                file_batch = realtime::device_job{ reader, { device }, operation, {} };
                for( item *file : source->efiles() ) {
                    item_location loc( source, file );
                    const bool available = realtime::device_job_available( you, { reader, { device }, operation, { loc } } );
                    file_rows.push_back( { remove_color_tags( file->display_name() ),
                                           units::display( file->ememory_size() ), loc, available } );
                }
            }
            if( file_rows.empty() ) {
                ImGui::TextDisabled( "%s", fp3d_ui::text( "No files.", "没有文件。" ) );
            }
            const bool multi = operation != EF_WIPE && file_rows.size() > 1;
            if( multi ) {
                bool all = std::all_of( file_rows.begin(), file_rows.end(), []( const auto &row ) {
                    return !row.available || row.checked;
                } );
                if( ImGui::Checkbox( fp3d_ui::text( "Select all eligible files", "全选可转移文件" ), &all ) ) {
                    for( auto &row : file_rows ) {
                        row.checked = all && row.available && row.file;
                    }
                }
                file_batch->files.clear();
            }
            units::ememory selected_size = 0_KB;
            for( auto &row : file_rows ) {
                const bool available = row.available && row.file;
                ImGui::PushID( &row );
                if( operation == EF_WIPE ) {
                    if( ImGui::BeginMenu( row.name.c_str(), available ) ) {
                        if( ImGui::MenuItem( fp3d_ui::text( "Delete this file permanently", "确认永久删除此文件" ) ) ) {
                            pending_files = realtime::device_job{ reader, { device }, operation, { row.file } };
                        }
                        ImGui::EndMenu();
                    }
                } else if( multi ) {
                    ImGui::BeginDisabled( !available );
                    ImGui::Checkbox( row.name.c_str(), &row.checked );
                    ImGui::SameLine();
                    ImGui::TextDisabled( "%s", row.size.c_str() );
                    ImGui::EndDisabled();
                    if( row.checked ) {
                        file_batch->files.push_back( row.file );
                        if( row.file ) {
                            selected_size += row.file->ememory_size();
                        }
                    }
                } else if( ImGui::MenuItem( row.name.c_str(), row.size.c_str(), false, available ) ) {
                    pending_files = realtime::device_job{ reader, { device }, operation, { row.file } };
                }
                ImGui::PopID();
            }
            if( multi ) {
                ImGui::Separator();
                const auto title = string_format( fp3d_ui::text( "Transfer selected (%zu)", "转移选中文件（%zu）" ),
                                                  file_batch->files.size() );
                const bool fits = selected_size <= destination->remaining_ememory();
                if( !fits ) {
                    ImGui::TextDisabled( "%s", fp3d_ui::text( "Not enough storage space.", "存储空间不足。" ) );
                }
                if( ImGui::MenuItem( title.c_str(), units::display( selected_size ).c_str(), false,
                                     fits && !file_batch->files.empty() ) ) {
                    pending_files = *file_batch;
                }
            }
            ImGui::EndMenu();
        }

        void device_queue_choices( const item_location &reader, efile_action operation, const char *label ) {
            if( !ImGui::BeginMenu( label ) ) {
                return;
            }
            const bool scan = operation == EF_BROWSE;
            if( ImGui::IsWindowAppearing() || queue_reader != reader || queue_operation != operation ) {
                queue_reader = reader;
                queue_operation = operation;
                device_queue_rows.clear();
                size_t number = 0;
                for( const auto &entry : view.entries ) {
                    auto device = entry.location;
                    if( !device || device == reader || !device->is_estorage() ||
                        device->is_browsed() == scan ||
                        efile_activity_actor::edevices_compatible( reader, device ) == efile_activity_actor::ECOMPAT_NONE ) {
                        continue;
                    }
                    const auto title = string_format( "%zu. %s (%s)", ++number, entry.name, entry.group );
                    if( scan ) {
                        const bool available = realtime::device_job_available( you, { reader, { device }, operation, {} } );
                        device_queue_rows.push_back( { title, {}, device, available } );
                    } else {
                        for( item *file : device->efiles() ) {
                            const item_location loc( device, file );
                            const bool available = realtime::device_job_available( you,
                                                   { reader, { device }, operation, { loc } } );
                            device_queue_rows.push_back( { title + " / " + remove_color_tags( file->display_name() ),
                                                         units::display( file->ememory_size() ), loc, available } );
                        }
                    }
                }
            }
            if( device_queue_rows.empty() ) {
                ImGui::TextDisabled( "%s", scan ? fp3d_ui::text( "No unbrowsed devices.", "没有未浏览的设备。" ) :
                                     fp3d_ui::text( "No files.", "没有文件。" ) );
                ImGui::EndMenu();
                return;
            }
            const auto unique_file = [&]( const file_row &row ) {
                return !scan && row.file->is_ecopiable() && !row.file->has_flag( flag_E_FILE_COLLECTION );
            };
            std::set<itype_id> selected_types;
            for( const auto &row : device_queue_rows ) {
                if( row.checked && row.file && unique_file( row ) ) {
                    selected_types.insert( row.file->typeId() );
                }
            }
            bool all = std::all_of( device_queue_rows.begin(), device_queue_rows.end(), [&]( const auto &row ) {
                return !row.available || !row.file || row.checked ||
                       ( unique_file( row ) && selected_types.count( row.file->typeId() ) );
            } );
            if( ImGui::Checkbox( fp3d_ui::text( "Select all", "全选" ), &all ) ) {
                selected_types.clear();
                for( auto &row : device_queue_rows ) {
                    row.checked = all && row.available && row.file &&
                                  ( !unique_file( row ) || selected_types.insert( row.file->typeId() ).second );
                }
            }
            std::set<itype_id> chosen_types;
            bool duplicate = false;
            realtime::device_job job{ reader, {}, operation, {} };
            units::ememory selected_size = 0_KB;
            bool valid = true;
            for( auto &row : device_queue_rows ) {
                ImGui::PushID( &row );
                ImGui::BeginDisabled( !row.available || !row.file );
                ImGui::Checkbox( row.name.c_str(), &row.checked );
                if( !scan ) {
                    ImGui::SameLine();
                    ImGui::TextDisabled( "%s", row.size.c_str() );
                }
                ImGui::EndDisabled();
                ImGui::PopID();
                if( !row.checked ) {
                    continue;
                }
                if( !row.file || ( !scan && !row.file.has_parent() ) ) {
                    valid = false;
                    continue;
                }
                const auto device = scan ? row.file : row.file.parent_item();
                if( job.devices.empty() || job.devices.back() != device ) {
                    job.devices.push_back( device );
                }
                if( !scan ) {
                    if( unique_file( row ) && !chosen_types.insert( row.file->typeId() ).second ) {
                        duplicate = true;
                    }
                    selected_size += row.file->ememory_size();
                    job.files.push_back( row.file );
                }
            }
            ImGui::Separator();
            if( !scan ) {
                ImGui::Text( fp3d_ui::text( "Selected %s / free %s", "已选 %s / 可用 %s" ),
                             units::display( selected_size ).c_str(), units::display( reader->remaining_ememory() ).c_str() );
            }
            if( duplicate ) {
                ImGui::TextDisabled( "%s", fp3d_ui::text( "Select only one copy of each file.", "同一文件请只选一份。" ) );
            } else if( !valid ) {
                ImGui::TextDisabled( "%s", fp3d_ui::text( "Selection changed. Reopen this menu.", "选择已失效，请重新打开菜单。" ) );
            } else if( !scan && selected_size > reader->remaining_ememory() ) {
                ImGui::TextDisabled( "%s", fp3d_ui::text( "Not enough storage space.", "存储空间不足。" ) );
            }
            const bool enabled = valid && !duplicate && !job.devices.empty() &&
                                 ( scan || selected_size <= reader->remaining_ememory() );
            if( ImGui::MenuItem( scan ? fp3d_ui::text( "Browse selected devices", "浏览选中设备" ) :
                                 fp3d_ui::text( "Transfer selected files", "转移选中文件" ), nullptr, false, enabled ) ) {
                pending_files = job;
            }
            if( scan ) {
                if( !reader->is_browsed() ) {
                    ImGui::TextDisabled( "%s", fp3d_ui::text( "Import also browses this reader.", "导入时会先浏览本机。" ) );
                }
                if( ImGui::MenuItem( fp3d_ui::text( "Browse, then move new files to reader", "浏览后将新文件移到本机" ),
                                     nullptr, false, enabled ) ) {
                    if( !reader->is_browsed() ) {
                        job.devices.insert( job.devices.begin(), reader );
                    }
                    job.move_after_browse = true;
                    pending_files = std::move( job );
                }
            }
            ImGui::EndMenu();
        }

        void device_choices( const item_location &reader ) {
            if( reader->is_broken_on_active() || !reader->ammo_sufficient( &you ) ) {
                ImGui::TextDisabled( "%s", fp3d_ui::text( "Requires a working, powered reader.", "需要可用且有电的读取设备。" ) );
                return;
            }
            if( reader->is_browsed() ) {
                file_choices( reader, reader, EF_WIPE, fp3d_ui::text( "Delete local file", "删除本机文件" ) );
            } else if( ImGui::MenuItem( fp3d_ui::text( "Browse device files", "浏览设备文件" ) ) ) {
                pending_browse = browse_device{ reader };
            }
            device_queue_choices( reader, EF_BROWSE, fp3d_ui::text( "Browse multiple devices", "批量浏览设备" ) );
            if( reader->is_browsed() ) {
                device_queue_choices( reader, EF_COPY_ONTO_THIS, fp3d_ui::text( "Copy from devices", "从多台设备复制" ) );
                device_queue_choices( reader, EF_MOVE_ONTO_THIS, fp3d_ui::text( "Move from devices", "从多台设备移动" ) );
            }
            bool found = false;
            for( const auto &row : view.entries ) {
                const auto &device = row.location;
                if( !device || device == reader || !device->is_estorage() ||
                    efile_activity_actor::edevices_compatible( reader, device ) == efile_activity_actor::ECOMPAT_NONE ) {
                    continue;
                }
                found = true;
                ImGui::PushID( device.get_item() );
                const auto title = string_format( "%s (%s)", row.name, row.group );
                if( ImGui::BeginMenu( title.c_str() ) ) {
                    if( !device->is_browsed() ) {
                        realtime::device_job job{ reader, { device }, EF_BROWSE, {} };
                        const bool available = realtime::device_job_available( you, job );
                        if( ImGui::MenuItem( fp3d_ui::text( "Browse device files", "浏览设备文件" ), nullptr,
                                             false, available ) ) {
                            pending_files = job;
                        }
                        if( ImGui::MenuItem( fp3d_ui::text( "Browse, then move new files to reader", "浏览后将新文件移到本机" ),
                                             nullptr, false, available ) ) {
                            if( !reader->is_browsed() ) {
                                job.devices.insert( job.devices.begin(), reader );
                            }
                            job.move_after_browse = true;
                            pending_files = std::move( job );
                        }
                    } else {
                        if( reader->is_browsed() ) {
                            if( realtime::can_read_external_storage( you, reader, device ) &&
                                !device->get_contents().ebooks().empty() &&
                                ImGui::BeginMenu( fp3d_ui::text( "Read e-book", "阅读电子书" ) ) ) {
                                ebook_list( reader, device );
                                ImGui::EndMenu();
                            }
                            file_choices( reader, device, EF_COPY_ONTO_THIS, fp3d_ui::text( "Copy to reader", "复制到本机" ) );
                            file_choices( reader, device, EF_MOVE_ONTO_THIS, fp3d_ui::text( "Move to reader", "移动到本机" ) );
                            file_choices( reader, device, EF_COPY_FROM_THIS, fp3d_ui::text( "Copy from reader", "从本机复制" ) );
                            file_choices( reader, device, EF_MOVE_FROM_THIS, fp3d_ui::text( "Move from reader", "从本机移动" ) );
                        } else {
                            ImGui::TextDisabled( "%s", fp3d_ui::text( "Browse the reader first.", "请先浏览本机文件。" ) );
                        }
                        file_choices( reader, device, EF_WIPE, fp3d_ui::text( "Delete file", "删除文件" ) );
                    }
                    ImGui::EndMenu();
                }
                ImGui::PopID();
            }
            if( !found ) {
                ImGui::TextDisabled( "%s", fp3d_ui::text( "No compatible storage nearby.", "附近没有兼容的存储设备。" ) );
            }
        }

        void ebook_list( const item_location &reader, item_location storage ) {
            for( item *book : storage->get_contents().ebooks() ) {
                ImGui::PushID( book );
                if( ImGui::BeginMenu( remove_color_tags( book->tname() ).c_str(), book->is_owned_by( you, true ) ) ) {
                    // Only resolve the open book's pocket, even in a large library.
                    const item_location source( storage, book );
                    ImGui::BeginDisabled( !read_activity_actor::valid_realtime_source( you, source, reader ) );
                    if( ImGui::MenuItem( book->type->can_use( "learn_spell" ) ?
                                         fp3d_ui::text( "Study a spell", "研习法术" ) :
                                         you.has_identified( book->typeId() ) ?
                                         fp3d_ui::text( "Read once", "阅读一次" ) :
                                         fp3d_ui::text( "Skim book", "浏览书籍" ) ) ) {
                        pending_study = study_book{ source, reader };
                    }
                    if( you.can_study_until_level( *book ) ) {
                        for( const auto goal : realtime::study_goals ) {
                            if( ImGui::MenuItem( realtime::study_label( goal ) ) ) {
                                pending_study = study_book{ source, reader, goal };
                            }
                        }
                    }
                    ImGui::EndDisabled();
                    ImGui::EndMenu();
                }
                ImGui::PopID();
            }
        }

        void ebook_choices( const item_location &loc ) {
            const bool is_reader = efile_activity_actor::edevice_has_use( loc.get_item() );
            if( !loc->is_browsed() || loc->is_broken_on_active() ||
                ( is_reader && ( !loc->is_estorage_usable( you ) || !loc->ammo_sufficient( &you, "EBOOKREAD" ) ) ) ) {
                ImGui::TextDisabled( "%s", fp3d_ui::text( "Requires a working, powered reader with browsed files.",
                                     "需要设备可用、有电且已浏览文件。" ) );
                return;
            }
            bool found = false;
            if( is_reader && !loc->get_contents().ebooks().empty() ) {
                ebook_list( loc, loc );
                found = true;
            }
            // A card's context menu selects a reader, and vice versa. Keep
            // the file on its original storage throughout the activity.
            for( const auto &row : view.entries ) {
                if( !row.location || row.location == loc || !row.location->is_estorage() ) {
                    continue;
                }
                const auto &reader = is_reader ? loc : row.location;
                const auto &storage = is_reader ? row.location : loc;
                if( !realtime::can_read_external_storage( you, reader, storage ) ||
                    storage->get_contents().ebooks().empty() ) {
                    continue;
                }
                found = true;
                ImGui::PushID( row.location.get_item() );
                const auto title = string_format( is_reader ?
                                                  fp3d_ui::text( "Read from %s (%s)", "从%s阅读（%s）" ) :
                                                  fp3d_ui::text( "Read with %s (%s)", "用%s阅读（%s）" ),
                                                  row.name, row.group );
                if( ImGui::BeginMenu( title.c_str() ) ) {
                    ebook_list( reader, storage );
                    ImGui::EndMenu();
                }
                ImGui::PopID();
            }
            if( !found ) {
                ImGui::TextDisabled( "%s", !is_reader && !loc->get_contents().ebooks().empty() ?
                                     fp3d_ui::text( "No compatible reader nearby.", "附近没有可用的兼容阅读器。" ) :
                                     fp3d_ui::text( "No e-books.", "没有电子书。" ) );
            }
        }

        void place_inventory_popup( const ImVec2 &dimensions ) const {
            ImGui::SetNextWindowSize( dimensions, ImGuiCond_Always );
            ImGui::SetNextWindowPos( ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing,
                                     ImVec2( .5f, .5f ) );
        }

        void pickup_source_buttons() {
            const float edge = 44.f * scale;
            const float ground_width = cabin_cargo || pickup_sources.empty() ? edge :
                                       std::max( edge, ImGui::CalcTextSize( pickup_sources.front().name.c_str() ).x +
                                                 2 * ImGui::GetStyle().FramePadding.x );
            const float stride = edge + ImGui::GetStyle().ItemSpacing.x;
            const bool overflows = pickup_sources.size() * stride - ImGui::GetStyle().ItemSpacing.x +
                                   ground_width - edge > ImGui::GetContentRegionAvail().x;
            ImGui::BeginChild( "##拾取来源", ImVec2( 0, edge + 4 +
                               ( overflows ? ImGui::GetStyle().ScrollbarSize : 0.f ) ),
                               false, ImGuiWindowFlags_HorizontalScrollbar );
            set_inventory_font_scale();
            for( size_t i = 0; i < pickup_sources.size(); ++i ) {
                if( i > 0 ) {
                    ImGui::SameLine();
                }
                ImGui::PushID( static_cast<int>( i ) );
                const auto &source = pickup_sources[i];
                const float width = i == 0 ? ground_width : edge;
                const bool pressed = ImGui::InvisibleButton( "##来源", ImVec2( width, edge ) );
                if( pressed && !ImGui::IsDragDropActive() && i != pickup_source_index ) {
                    select_pickup_source( i );
                    pickup_focus.reset();
                    if( peer ) {
                        peer->requested_source.reset();
                        if( source.tile && source.group ) {
                            peer->selected_source = fp3d_inventory::pickup_source_key{
                                *source.tile, view.groups[*source.group].vehicle };
                        } else {
                            peer->selected_source.reset();
                        }
                    }
                }
                const ImVec2 min = ImGui::GetItemRectMin();
                const ImVec2 max = ImGui::GetItemRectMax();
                item_background( min, max, false, ImGui::IsItemHovered(), i == pickup_source_index );
                auto [it, inserted] = pickup_icons.try_emplace( source.sprite );
                if( inserted ) {
                    it->second = fp3d_materials::tileset_icon( source.sprite );
                }
                SDL_Texture *icon = it->second.get();
                if( icon ) {
                    const float inset = ( width - edge ) / 2 + 4;
                    ImGui::GetWindowDrawList()->AddImage( reinterpret_cast<ImTextureID>( icon ),
                            ImVec2( min.x + inset, min.y + 4 ), ImVec2( max.x - inset, max.y - 4 ) );
                } else {
                    const std::string label = i == 0 && !cabin_cargo ? source.name :
                                              utf8_wrapper( source.name ).substr( 0, 2 ).str();
                    const ImVec2 text_size = ImGui::CalcTextSize( label.c_str() );
                    ImGui::GetWindowDrawList()->AddText( ImVec2( min.x + ( width - text_size.x ) / 2,
                            min.y + ( edge - text_size.y ) / 2 ), palette::text, label.c_str() );
                }
                if( i == pickup_source_index && !fp3d_compositor::view_3d() ) {
                    ImGui::GetWindowDrawList()->AddRect( min, max, IM_COL32_WHITE, 2.f, 0,
                                                         std::max( 2.f, 2.f * scale ) );
                }
                const auto *group = source.group ? &view.groups[*source.group] : nullptr;
                // The Ground tab aggregates nearby ground piles. Even when it
                // has no specific group, dropping on it targets the player's tile.
                const bool container = group && !group->source_sprite.empty() && group->tile;
                const auto destination = group && group->tile ? group->tile :
                                         peer ? peer->feet : std::make_optional( you.pos_abs() );
                if( destination ) {
                    ImGui::PushStyleColor( ImGuiCol_DragDropTarget, palette::color( palette::accent ) );
                    target( fp3d_inventory::operation_kind::place, {}, destination,
                            group && group->vehicle, -1, true, -1, container );
                    ImGui::PopStyleColor();
                    ImGui::SetItemTooltip( fp3d_ui::text( "%s\nDrop items to transfer them here.",
                                                        "%s\n拖入物品以转移到这里。" ), source.name.c_str() );
                } else {
                    ImGui::SetItemTooltip( "%s", source.name.c_str() );
                }
                ImGui::PopID();
            }
            ImGui::EndChild();
            if( !fp3d_compositor::view_3d() && pickup_source_index < pickup_sources.size() ) {
                const auto &selected_source = pickup_sources[pickup_source_index];
                if( selected_source.group && selected_source.tile ) {
                    if( const auto quad = placement_quad( *selected_source.tile ) ) {
                        // Draw through the translucent inventory without capturing mouse input.
                        auto *draw = ImGui::GetForegroundDrawList();
                        const float stroke = std::max( 2.f, 2.f * scale );
                        draw->AddPolyline( quad->data(), 4, IM_COL32( 0, 0, 0, 180 ), ImDrawFlags_Closed, stroke + 2 );
                        draw->AddPolyline( quad->data(), 4, IM_COL32_WHITE, ImDrawFlags_Closed, stroke );
                    }
                }
            }
        }

        void begin_inventory_selection() {
            drawing_inventory_rows = true;
            marquee.reset();
            marquee_selection.clear();
            if( marquee_origin && marquee_window == ImGui::GetCurrentWindow()->ID &&
                ( ImGui::IsMouseDragging( ImGuiMouseButton_Left ) ||
                                    ImGui::IsMouseReleased( ImGuiMouseButton_Left ) ) ) {
                const ImVec2 cursor = ImGui::GetMousePos();
                if( std::hypot( cursor.x - marquee_origin->x, cursor.y - marquee_origin->y ) >=
                    ImGui::GetIO().MouseDragThreshold ) {
                    const ImVec2 low = ImMin( *marquee_origin, cursor );
                    ImVec2 high = ImMax( *marquee_origin, cursor );
                    high.x = std::max( high.x, low.x + 1 );
                    high.y = std::max( high.y, low.y + 1 );
                    marquee.emplace( low, high );
                    marquee->ClipWith( ImGui::GetCurrentWindow()->ClipRect );
                }
            }
        }

        void end_inventory_selection( const ImVec2 &list_top ) {
            ImGuiWindow *window = ImGui::GetCurrentWindow();
            if( !marquee_origin && ImGui::IsMouseClicked( ImGuiMouseButton_Left ) &&
                ImGui::IsWindowHovered() && GImGui->HoveredId == 0 &&
                window->ClipRect.Contains( ImGui::GetMousePos() ) && ImGui::GetMousePos().y >= list_top.y ) {
                marquee_origin = ImGui::GetMousePos();
                marquee_window = window->ID;
                marquee_base = ImGui::GetIO().KeyShift ? selected : std::set<size_t>{};
            }
            if( marquee ) {
                window->DrawList->AddRectFilled( marquee->Min, marquee->Max,
                                                ( palette::accent & 0x00ffffff ) | 0x28000000 );
                window->DrawList->AddRect( marquee->Min, marquee->Max, palette::accent );
                selected = marquee_base;
                selected.insert( marquee_selection.begin(), marquee_selection.end() );
            }
            marquee.reset();
            drawing_inventory_rows = false;
            selecting_nearby_rows = false;
        }

        // Traverse model links independently of the tree's expansion state.
        // The remote model references pockets by group id, never by local items.
        std::vector<size_t> inventory_tree( const std::vector<size_t> &roots ) const {
            std::vector<size_t> result;
            std::vector<bool> visited( view.entries.size() );
            result.reserve( roots.size() );
            const auto append = [&]( const std::vector<size_t> &entries ) {
                for( size_t index : entries ) {
                    if( index < visited.size() && !visited[index] ) {
                        visited[index] = true;
                        result.push_back( index );
                    }
                }
            };
            append( roots );
            for( size_t n = 0; n < result.size(); ++n ) {
                const size_t index = result[n];
                if( peer ) {
                    for( size_t id : peer->details[index].pockets ) {
                        append( view.groups[id].entries );
                    }
                } else {
                    const auto &loc = view.entries[index].location;
                    if( loc && loc->is_container() ) {
                        for( const auto &pocket : view.groups ) {
                            if( pocket.pocket_index >= 0 && pocket.container == loc ) {
                                append( pocket.entries );
                            }
                        }
                    }
                }
            }
            return result;
        }

        void groups( bool nearby ) {
            auto &search = peer ? ( nearby ? peer->near_search : peer->mine_search ) :
                           ( nearby ? near_search : mine_search );
            auto &category = peer ? ( nearby ? peer->near_category : peer->mine_category ) :
                             ( nearby ? near_category : mine_category );
            ImGui::PushID( nearby ? "near" : "mine" );
            if( nearby && peer && !peer->terminal_name.empty() ) {
                ImGui::TextWrapped( "%s", peer->terminal_name.c_str() );
                if( peer->terminal_options.empty() ) {
                    ImGui::TextWrapped( "%s", fp3d_ui::text( "Terminal locked or requires a local interaction.",
                                        "终端暂时锁定、无法读取或需要本地交互。" ) );
                }
                for( size_t i = 0; i < peer->terminal_options.size(); ++i ) {
                    ImGui::PushID( static_cast<int>( i ) );
                    const auto &label = peer->terminal_options[i];
                    if( label.empty() || label.front() == '\t' ) {
                        ImGui::TextDisabled( "%s (%s)", label.empty() ? "" : label.c_str() + 1,
                                             fp3d_ui::text( "Unavailable", "暂不可用" ) );
                    } else if( ImGui::Button( label.c_str() ) ) {
                        peer->terminal_request( i );
                    }
                    ImGui::PopID();
                }
            }
            if( nearby && peer && ( peer->water_source || peer->pump_charges >= 0 ) ) {
                if( peer->pump_charges == 0 ) {
                    ImGui::TextWrapped( "%s", fp3d_ui::text( "Pump empty. Buy fuel at the terminal first.",
                                        "加油机内没有燃料，请先在终端购油。" ) );
                } else if( peer->pump_charges > 0 ) {
                    ImGui::TextWrapped( "%s", fp3d_ui::text( "Select a container to fill or right-click it for an amount.",
                                        "选择随身容器取油，或右键容器指定数量。" ) );
                } else {
                    ImGui::TextWrapped( "%s", fp3d_ui::text( "Fill a carried container or right-click a dirty item to wash.",
                                    "选择随身容器装水，或右键脏物品洗涤。" ) );
                }
                bool found = false;
                for( size_t i = 0; i < peer->details.size(); ++i ) {
                    const auto &row = peer->details[i];
                    if( !row.supplies.empty() && !row.tank_supply ) {
                        found = true;
                        ImGui::PushID( static_cast<int>( i ) );
                        if( ImGui::Button( view.entries[i].name.c_str() ) ) {
                            peer->request( i, "draw_supply", 0, 0 );
                        }
                        ImGui::PopID();
                    }
                }
                if( !found && peer->pump_charges != 0 ) {
                    ImGui::TextDisabled( "%s", fp3d_ui::text( "No suitable container.", "没有可用的防水容器。" ) );
                }
                if( peer->water_source && ImGui::BeginCombo( "##water_wash", fp3d_ui::text( "Wash dirty items", "洗涤肮脏物品" ) ) ) {
                    bool dirty = false;
                    for( size_t i = 0; i < peer->details.size(); ++i ) {
                        const auto &row = peer->details[i];
                        if( !row.dirty ) {
                            continue;
                        }
                        dirty = true;
                        ImGui::PushID( static_cast<int>( i ) );
                        ImGui::TextWrapped( "%s", view.entries[i].name.c_str() );
                        if( row.wash_tool < 0 || !row.wash_options ) {
                            ImGui::TextDisabled( "%s", fp3d_ui::text( "Check tool, water, soap and light.",
                                                 "请检查洗涤工具、水、清洁剂和光照。" ) );
                        }
                        for( int choice = 0; choice < 6; ++choice ) {
                            if( row.wash_tool >= 0 && ( row.wash_options & ( 1 << choice ) ) &&
                                ImGui::Selectable( peer->wash_label( choice ).c_str() ) ) {
                                peer->request( i, "wash", row.wash_tool, choice );
                            }
                        }
                        ImGui::PopID();
                    }
                    if( !dirty ) {
                        ImGui::TextDisabled( "%s", fp3d_ui::text( "No dirty items.", "没有可洗涤的脏物品。" ) );
                    }
                    ImGui::EndCombo();
                }
            }
            if( nearby && peer && peer->keg_empty ) {
                ImGui::TextWrapped( "%s", fp3d_ui::text( "Empty keg. Right-click a liquid and choose Pour into.",
                                    "储液桶是空的。右键液体，选择「倒入容器」。" ) );
            } else if( nearby && peer && !peer->keg_contents.empty() ) {
                ImGui::TextWrapped( "%s", peer->keg_contents.c_str() );
                if( peer->keg_drinkable && ImGui::Button( fp3d_ui::text( "Drink one serving", "喝一份" ) ) ) {
                    peer->drink_from_keg();
                }
                ImGui::TextWrapped( "%s", fp3d_ui::text( "Right-click a carried container to fill it.",
                                    "右键随身容器可装取液体。" ) );
            }
            if( !nearby ) {
                const double carried = peer ? peer->weight : units::to_gram( you.weight_carried() ) / 1000.0;
                const double capacity = peer ? peer->capacity : units::to_gram( you.weight_capacity() ) / 1000.0;
                const auto progress = palette::carried_weight( carried, capacity );
                const std::string weight = string_format( "%.1f / %.1f kg", carried, capacity );
                const ImVec2 min = ImGui::GetCursorScreenPos();
                const float width = std::max( 1.f, ImGui::GetContentRegionAvail().x );
                const float text_height = ImGui::GetFrameHeight() + 3 * scale;
                const float bar_height = std::max( 4.f, 5 * scale );
                const ImVec2 max( min.x + width, min.y + text_height + bar_height + 6 * scale );
                auto *draw = ImGui::GetWindowDrawList();
                draw->AddRectFilled( min, max, surface_color( palette::item ), 4 * scale );
                tree_row_label( min, max, min.x + 9 * scale, min.y + text_height / 2,
                                fp3d_ui::text( "Carried Items / Inventory", "携带物品 / 背包" ), "", weight, palette::heading );
                const float inset = std::min( 8 * scale, ( width - 1 ) / 2 );
                const ImVec2 bar_min( min.x + inset, min.y + text_height );
                const ImVec2 bar_max( max.x - inset, bar_min.y + bar_height );
                draw->AddRectFilled( bar_min, bar_max, surface_color( palette::background ), bar_height / 2 );
                const float fill_width = ( bar_max.x - bar_min.x ) * progress.fill;
                if( fill_width >= 1.f ) {
                    draw->AddRectFilled( bar_min, ImVec2( bar_min.x + fill_width, bar_max.y ),
                                         progress.tint, std::min( bar_height, fill_width ) / 2 );
                }
                ImGui::Dummy( ImVec2( width, max.y - min.y ) );
                if( live_world ) {
                    target( fp3d_inventory::operation_kind::pickup );
                }
            }
            const bool pickup = nearby;
            // A guest uses this same list even with classic UI. Leave text
            // editors, context menus and mouse selection in control of their keys.
            const bool keyboard_pickup = pickup && live_world &&
                                         ( pickup_mode || ( peer && ( peer->nearby_pickup || peer->focused ) ) ) &&
                                         fp3d_compositor::controls() == fp3d_input::mode::original_2d &&
                                         !activity_pending && !native_prompt_open && !( peer && !peer->pending.empty() ) &&
                                         !ImGui::GetIO().WantTextInput && !ImGui::IsAnyItemActive() &&
                                         !ImGui::IsMouseDown( ImGuiMouseButton_Left ) && !ImGui::IsDragDropActive() &&
                                         !ImGui::IsPopupOpen( nullptr, ImGuiPopupFlags_AnyPopup );
            const auto pressed = [&]( const char *action ) {
                return keyboard_pickup && fp3d_input::peer_shortcut_pressed( "INVENTORY", action ).has_value();
            };
            const int step = pressed( "DOWN" ) - pressed( "UP" );
            if( pickup ) {
                const int source_step = pressed( "RIGHT" ) - pressed( "LEFT" );
                if( source_step && pickup_sources.size() > 1 ) {
                    const size_t count = pickup_sources.size();
                    select_pickup_source( ( pickup_source_index + ( source_step > 0 ? 1 : count - 1 ) ) % count, true );
                }
                update_pickup_highlight();
                pickup_source_buttons();
            }
            const float filter_width = ImGui::GetContentRegionAvail().x;
            const bool inline_filters = pickup && filter_width >= 245 * scale;
            if( inline_filters ) {
                ImGui::SetNextItemWidth( filter_width * .54f );
                ImGui::InputTextWithHint( "##搜索", fp3d_ui::text( "Search", "搜索" ), &search );
                ImGui::SameLine();
                ImGui::SetNextItemWidth( -1 );
            } else {
                ImGui::InputText( fp3d_ui::text( "Search", "搜索" ), &search );
            }
            ImGui::Combo( inline_filters ? "##分类" : fp3d_ui::text( "Category", "分类" ), &category,
                          fp3d_ui::text( "All\0Weapons\0Ammo\0Food\0Medical\0Clothing\0Bags & Containers\0Tools\0Other\0", "全部\0武器\0弹药\0食品\0医疗\0衣物\0背包/容器\0工具\0其它\0" ) );
            if( pickup ) {
                if( pickup_source_changed ) {
                    ImGui::SetNextWindowScroll( ImVec2( 0, 0 ) );
                    pickup_source_changed = false;
                }
                pickup_rows.clear();
                collect_pickup_rows = step && search.empty() && category == 0;
                ImGui::BeginChild( "##拾取列表", ImVec2( 0, 0 ) );
                set_inventory_font_scale();
            }
            const ImVec2 list_top = ImGui::GetCursorScreenPos();
            const float gutter = nearby ? std::min( 26.f * scale,
                                 ImGui::GetContentRegionAvail().x * .12f ) : 0.f;
            begin_inventory_selection();
            selecting_nearby_rows = nearby && marquee && marquee_origin->x < list_top.x + gutter;
            if( pickup ) {
                const auto &source = pickup_sources[pickup_source_index];
                if( pickup_target && !source.group ) {
                    ImGui::TextDisabled( fp3d_ui::text( "There is no separate pile on the ground.", "地面没有独立的物品堆。" ) );
                }
            }
            for( size_t group_index = 0; group_index < view.groups.size(); ++group_index ) {
                const auto &group = view.groups[group_index];
                const bool show_source = !pickup ||
                                         ( ( pickup_source_index == 0 && !pickup_target ) ?
                                             group.source_sprite.empty() && ( !group.entries.empty() ||
                                                     ImGui::IsDragDropActive() ) :
                                             pickup_sources[pickup_source_index].group == group_index );
                if( group.nearby != nearby || group.pocket_index >= 0 ||
                    !show_source ) {
                    continue;
                }
                ImGui::PushID( static_cast<int>( group_index ) );
                const ImVec2 group_min = ImGui::GetCursorScreenPos();
                const float group_width = ImGui::GetContentRegionAvail().x;
                // The inventory's top-level section should stay visible on a
                // fresh character; a manual collapse is saved with the avatar.
                if( !nearby && peer ) {
                    ImGui::SetNextItemOpen( peer->expanded( 0, -1, true ), ImGuiCond_Always );
                } else if( !nearby ) {
                    const diag_value *saved = you.maybe_get_value( "fp3d_inventory_group_open" );
                    const bool open = !saved || saved->str() != "0";
                    ImGui::SetNextItemOpen( open, ImGuiCond_Always );
                }
                if( pickup && reveal_pickup_source && pickup_sources[pickup_source_index].group == group_index ) {
                    ImGui::SetNextItemOpen( true, ImGuiCond_Always );
                    reveal_pickup_source = false;
                }
                const bool filtering = !search.empty() || category != 0;
                if( filtering ) {
                    ImGui::SetNextItemOpen( true, ImGuiCond_Always );
                }
                const bool expanded = ImGui::CollapsingHeader( nearby ? group.name.c_str() : fp3d_ui::text( "Carried Containers", "随身容器" ),
                                      nearby || peer ? ImGuiTreeNodeFlags_DefaultOpen : ImGuiTreeNodeFlags_None );
                if( !filtering && !nearby && ImGui::IsItemToggledOpen() ) {
                    if( peer ) {
                        peer->expand( 0, -1, expanded );
                    } else {
                        you.set_value( "fp3d_inventory_group_open", std::string( expanded ? "1" : "0" ) );
                    }
                }
                if( group.container ) {
                    target( fp3d_inventory::operation_kind::insert, group.container, std::nullopt, false,
                            group.pocket_index );
                }
                if( group.container && ImGui::IsItemHovered() ) {
                    ImGui::SetTooltip( fp3d_ui::text( "%s\nItems dropped here only go into this pocket. Overflow will not move to another pocket.", "%s\n拖入此分组时只使用这个口袋；空间不足不会改放其他口袋。" ),
                                       group.name.c_str() );
                }
                if( group.tile ) {
                    target( fp3d_inventory::operation_kind::place, {}, group.tile, group.vehicle, -1, true );
                }
                if( !expanded ) {
                    ImGui::PopID();
                    continue;
                }
                if( group.capacity_l > 0 ) {
                    ImGui::Text( "%.2f / %.2f L", group.used_l, group.capacity_l );
                }
                if( group.container ) {
                    ImGui::Text( fp3d_ui::text( "Weight %.2f / %.2f kg", "重量 %.2f / %.2f kg" ), group.used_kg, group.capacity_kg );
                    if( group.max_length_cm > 0 ) {
                        ImGui::Text( fp3d_ui::text( "Maximum length %.0f cm", "最长 %.0f cm" ), group.max_length_cm );
                    }
                    if( group.sealed ) {
                        ImGui::TextDisabled( fp3d_ui::text( "Sealed", "已密封" ) );
                    }
                }
                std::vector<size_t> indices;
                auto *cached = filtering ? &filtered_groups[group_index] : nullptr;
                if( cached && cached->query == search && cached->category == category &&
                    cached->order == sort_order ) {
                    indices = cached->rows;
                } else {
                    const auto matches = filtering ? inventory_tree( group.entries ) : std::vector<size_t>{};
                    for( const size_t index : filtering ? matches : group.entries ) {
                        const auto &entry = view.entries[index];
                        if( !filtering && !nearby && entry.equipped && ( peer ? peer->details[index].pockets.empty() :
                                container_pocket_count( entry.location ) == 0 ) ) {
                            continue;
                        }
                        if( ( category == 0 || entry.category == category ) &&
                            lcmatch( entry.name, search ) ) {
                            indices.push_back( index );
                        }
                    }
                    std::stable_sort( indices.begin(), indices.end(), [&]( size_t a, size_t b ) {
                        if( sort_order == 1 ) {
                            return view.entries[a].weight_kg > view.entries[b].weight_kg;
                        }
                        if( sort_order == 2 ) {
                            return view.entries[a].volume_l > view.entries[b].volume_l;
                        }
                        return view.entries[a].name < view.entries[b].name;
                    } );
                    if( cached ) {
                        *cached = { search, category, sort_order, indices };
                    }
                }
                // A single vertical list keeps container, pocket and leaf branches aligned.
                if( gutter > 0 ) {
                    ImGui::Indent( gutter );
                }
                // Search results are flat and fixed-height. Keep popup owners
                // and restored remote actions alive even when scrolled away.
                if( filtering && indices.size() > 24 && !ImGui::IsDragDropActive() &&
                    !( peer && ( peer->reopen_actions || peer->corpse_menu_item ) ) &&
                    !ImGui::IsPopupOpen( nullptr, ImGuiPopupFlags_AnyPopup ) ) {
                    ImGuiListClipper clipper;
                    clipper.Begin( static_cast<int>( indices.size() ) );
                    if( reveal_pickup_row ) {
                        const auto row = std::find( indices.begin(), indices.end(), *reveal_pickup_row );
                        if( row != indices.end() ) {
                            clipper.IncludeItemByIndex( static_cast<int>( row - indices.begin() ) );
                        }
                    }
                    while( clipper.Step() ) {
                        for( int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i ) {
                            item_card( indices[i] );
                        }
                    }
                } else {
                    for( size_t i = 0; i < indices.size(); ++i ) {
                        item_card( indices[i], 0, !filtering, i + 1 < indices.size() );
                    }
                }
                if( gutter > 0 ) {
                    ImGui::Unindent( gutter );
                }
                if( indices.empty() ) {
                    ImGui::TextDisabled( fp3d_ui::text( "No matching items", "没有匹配物品" ) );
                }
                indices.erase( std::remove_if( indices.begin(), indices.end(), [&]( size_t i ) {
                    return view.entries[i].corpse_busy;
                } ), indices.end() );
                if( step && filtering ) {
                    // Include filtered rows outside the clipper's visible range.
                    pickup_rows.insert( pickup_rows.end(), indices.begin(), indices.end() );
                }
                if( nearby && !indices.empty() && yellow_small_button( fp3d_ui::text( "Pick up all items in this group", "拿取本组全部物品" ) ) ) {
                    if( peer ) {
                        peer->pickup_many( indices );
                    } else {
                        fp3d_inventory::operation action;
                        action.kind = fp3d_inventory::operation_kind::pickup;
                        for( size_t id : indices ) {
                            const auto loc = view.entries[id].location;
                            if( loc ) {
                                action.items.emplace_back( loc, loc->count() );
                            }
                        }
                        result = std::move( action );
                    }
                }
                // Include the header, item grid and remaining space in its last row.
                const ImVec2 group_max( group_min.x + group_width,
                                        std::max( ImGui::GetCursorScreenPos().y, ImGui::GetItemRectMax().y ) );
                if( group.tile && ImGui::BeginDragDropTargetCustom( ImRect( group_min, group_max ),
                        ImGui::GetID( "source_drop" ) ) ) {
                    accept_drop( fp3d_inventory::operation_kind::place, {}, group.tile, group.vehicle, -1, true );
                }
                ImGui::PopID();
            }
            end_inventory_selection( list_top );
            // The empty space in the carried list accepts nearby items too.
            // Smaller container and pocket targets retain priority in ImGui.
            if( !pickup && live_world ) {
                ImRect area = ImGui::GetCurrentWindow()->ClipRect;
                area.Min.y = std::max( list_top.y, area.Min.y );
                if( !area.IsInverted() && ImGui::BeginDragDropTargetCustom(
                        area, ImGui::GetID( "carried_pickup" ) ) ) {
                    accept_drop( fp3d_inventory::operation_kind::pickup, {}, std::nullopt, false, -1, false );
                }
            }
            if( pickup ) {
                collect_pickup_rows = false;
                reveal_pickup_row.reset();
                if( step && !pickup_rows.empty() ) {
                    const auto current = std::find_if( pickup_rows.begin(), pickup_rows.end(), [&]( size_t id ) {
                        return selected.count( id );
                    } );
                    const auto end = pickup_rows.end();
                    const auto begin = pickup_rows.begin();
                    const auto next = step > 0 ?
                                      ( current == end || std::next( current ) == end ? begin : std::next( current ) ) :
                                      ( current == begin ? std::prev( end ) : std::prev( current ) );
                    selected = { *next };
                    reveal_pickup_row = *next;
                }
                const auto chosen = std::find_if( selected.begin(), selected.end(), [&]( size_t index ) {
                    return view.entries[index].nearby && !view.entries[index].corpse_busy;
                } );
                std::vector<size_t> indices;
                if( peer ) {
                    for( const auto id : selected ) {
                        if( view.entries[id].nearby && !view.entries[id].corpse_busy ) {
                            indices.push_back( id );
                        }
                    }
                }
                if( chosen != selected.end() &&
                    ( yellow_small_button( fp3d_ui::text( "Pick up selected items", "拿取选中的物品" ) ) ||
                      pressed( "CONFIRM" ) ) ) {
                    if( peer ) {
                        peer->pickup_selection( view, *chosen, selected );
                    } else {
                        submit( fp3d_inventory::operation_kind::pickup, *chosen );
                    }
                }
                if( peer && !indices.empty() && std::all_of( indices.begin(), indices.end(), [&]( size_t index ) {
                return peer->details[index].haulable;
                } ) ) {
                    if( yellow_small_button( fp3d_ui::text( "Haul selected items", "拖运选中的物品" ) ) ) {
                        peer->pickup_many( indices, true );
                    }
                }
                ImGui::EndChild();
            }
            ImGui::PopID();
        }
        bool uses_survival_layout() const {
            // Targeted 3D pickup uses the same compact panel as the turn-based
            // camera. Tab and the general realtime inventory keep all pages.
            return !crafting_position && ( !pickup_mode ||
                                          ( live_world && !( pickup_target && fp3d_compositor::view_3d() ) ) );
        }

        void peer_consume_menu() {
            using detail = fp3d_multiplayer::inventory_snapshot::detail;
            constexpr int filters[] = { detail::food | detail::drink | detail::dose,
                                        detail::food, detail::drink, detail::dose };
            palette::title( fp3d_ui::text( "Consume by Category", "分类食用" ) );
            ImGui::SetNextItemWidth( -1 );
            ImGui::Combo( "##servings", &serving_category, fp3d_ui::text(
                              "All\0Food\0Drinks\0Medication\0", "全部\0食物\0饮品\0药品\0" ) );
            ImGui::TextDisabled( "%s", fp3d_ui::text( "Click to consume one serving.", "点击使用一份。" ) );
            bool any = false;
            for( size_t i = 0; i < peer->details.size(); ++i ) {
                const auto &data = peer->details[i];
                if( !( data.actions & filters[serving_category] ) ) {
                    continue;
                }
                any = true;
                const auto &row = view.entries[i];
                ImGui::PushID( std::to_string( data.id ).c_str() );
                if( detail_row( row.name.c_str(), false ) ) {
                    peer->request( i, "consume" );
                }
                ImGui::TextDisabled( "%s", row.group.c_str() );
                ImGui::PopID();
            }
            if( !any ) {
                ImGui::TextDisabled( "%s", fp3d_ui::text( "Nothing available", "暂无可用物品" ) );
            }
        }

        void cancel_placement() {
            if( placing ) {
                placing.reset();
                fp3d_compositor::set_placement_picker( false );
            }
        }

        void begin_placement( size_t index, int quantity = 0 ) {
            using detail = fp3d_multiplayer::inventory_snapshot::detail;
            placement_request request;
            if( selected.count( index ) && selected.size() > 1 ) {
                request.rows.assign( selected.begin(), selected.end() );
            } else {
                request.rows.push_back( index );
                request.quantity = quantity;
            }
            for( const size_t row : request.rows ) {
                const auto &entry = view.entries[row];
                const auto &loc = entry.location;
                if( entry.nearby || ( peer ? ( peer->details[row].actions & detail::liquid ) != 0 :
                                      !loc || !loc.held_by( you ) || loc->made_of( phase_id::LIQUID ) ) ) {
                    action_message = fp3d_ui::text( "Select solid items you are carrying.", "请选择随身携带的固体物品。" );
                    return;
                }
                if( live_world && ( peer ? peer->details[row].worn : you.is_worn( *loc ) ) ) {
                    action_message = fp3d_ui::text( "Take off worn items before placing them.", "请先脱下穿戴中的物品。" );
                    return;
                }
            }
            const auto targets = peer ? peer->placements : fp3d_inventory::placement_tiles( you, here );
            if( std::none_of( targets.begin(), targets.end(), [&]( const auto &tile ) {
                return !peer || tile.position != peer->feet;
            } ) ) {
                action_message = fp3d_ui::text( "No adjacent tile is available.", "周围没有可放置的地块。" );
                return;
            }
            if( !peer ) {
                request.origin = you.pos_abs();
                for( const auto &tile : targets ) {
                    request.sites.try_emplace( tile.position, here, here.get_bub( tile.position ) );
                }
            }
            if( request.rows.size() == 1 ) {
                const int count = quantity ? quantity : peer ? peer->details[index].count :
                                  view.entries[index].location->count();
                request.quantity = count;
                request.label = remove_color_tags( view.entries[index].name ) + " × " + std::to_string( count );
            } else {
                request.label = string_format( fp3d_ui::text( "%zu selected items", "已选 %zu 项" ), request.rows.size() );
            }
            placing = std::move( request );
            action_message.clear();
            fp3d_compositor::set_placement_picker( true );
        }

        bool placement_picker_tile( const std::vector<fp3d_inventory::placement_tile> &tiles,
                                    size_t index ) const {
            if( !peer ) {
                return true;
            }
            const auto &tile = tiles[index];
            if( tile.position == peer->feet ) {
                return false;
            }
            // Icon targets can include both a fixture and cargo on one tile.
            // The map picker keeps one target per tile, preferring cargo.
            return std::none_of( tiles.begin(), tiles.begin() + index, [&]( const auto &other ) {
                return other.position == tile.position;
            } );
        }

        // Draw and hit-test the same four corners, including rotated and isometric views.
        using tile_quad = std::array<ImVec2, 4>;
        std::optional<tile_quad> placement_quad( const tripoint_abs_ms &p ) const {
            if( fp3d_compositor::view_3d() ) {
                if( !fp3d_compositor::placement_view_ready() ) {
                    return std::nullopt;
                }
                tile_quad corners;
                for( int i = 0; i < 4; ++i ) {
                    const auto xy = fp3d_compositor::project_world( p.x() + ( i == 1 || i == 2 ),
                                    p.y() + ( i >= 2 ), p.z(), .04f );
                    if( !xy ) {
                        return std::nullopt;
                    }
                    corners[i] = ImVec2( xy->first, xy->second );
                }
                return corners;
            }
            float x, y, w, h;
            if( peer ) {
                const auto center = ImGui::GetMainViewport()->GetCenter();
                w = h = peer->map_tile_size;
                x = center.x + static_cast<float>( p.x() - peer->map_eye_x ) * w;
                y = center.y + static_cast<float>( p.y() - peer->map_eye_y ) * h;
            } else if( tilecontext && tilecontext->is_valid() ) {
                const point top = tilecontext->player_to_screen( here.get_bub( p ).xy() );
                x = top.x;
                y = top.y;
                w = tilecontext->get_tile_width();
                h = tilecontext->get_tile_height();
                if( tilecontext->is_isometric() ) {
                    return tile_quad{ ImVec2( x + w / 2, y + h - w / 2 ), ImVec2( x + w, y + h - w / 4 ),
                                      ImVec2( x + w / 2, y + h ), ImVec2( x, y + h - w / 4 ) };
                }
            } else {
                return std::nullopt;
            }
            if( w <= 0 || h <= 0 ) {
                return std::nullopt;
            }
            return tile_quad{ ImVec2( x, y ), ImVec2( x + w, y ), ImVec2( x + w, y + h ), ImVec2( x, y + h ) };
        }

        void draw_placement() {
            if( ImGui::IsMouseClicked( ImGuiMouseButton_Right ) ||
                ImGui::IsKeyPressed( ImGuiKey_Escape, false ) ||
                ImGui::IsKeyPressed( ImGuiKey_Tab, false ) ) {
                cancel_placement();
                return;
            }
            const auto targets = peer ? peer->placements : fp3d_inventory::placement_tiles( you, here );
            if( targets.empty() || ( !peer && placing->origin != you.pos_abs() ) || activity_pending ) {
                cancel_placement();
                action_message = fp3d_ui::text( "Position changed. Choose again.", "位置已变化，请重新选择。" );
                return;
            }
            const auto mouse = ImGui::GetMousePos();
            auto *draw = ImGui::GetForegroundDrawList();
            std::optional<size_t> hovered;
            for( size_t i = 0; i < targets.size(); ++i ) {
                if( !placement_picker_tile( targets, i ) ) {
                    continue;
                }
                const auto &tile = targets[i];
                if( !peer ) {
                    const auto site = placing->sites.find( tile.position );
                    if( site == placing->sites.end() || !site->second.matches( here ) ) {
                        continue;
                    }
                }
                const auto quad = placement_quad( tile.position );
                if( !quad ) {
                    continue;
                }
                const auto &q = *quad;
                const bool hit = ImTriangleContainsPoint( q[0], q[1], q[2], mouse ) ||
                                 ImTriangleContainsPoint( q[0], q[2], q[3], mouse );
                const ImU32 color = hit ? IM_COL32( 255, 211, 68, 255 ) :
                                    tile.cargo ? IM_COL32( 76, 187, 255, 255 ) : IM_COL32( 68, 239, 127, 255 );
                draw->AddConvexPolyFilled( q.data(), 4, ( color & 0xffffff ) | ( hit ? 0x91000000 : 0x58000000 ) );
                draw->AddPolyline( q.data(), 4, IM_COL32( 0, 0, 0, 185 ), ImDrawFlags_Closed, 4.f );
                draw->AddPolyline( q.data(), 4, color, ImDrawFlags_Closed, hit ? 3.f : 1.6f );
                if( hit ) {
                    hovered = i;
                }
            }
            const std::string hint = fp3d_ui::text( "Left click to place   /   Right click or Esc to cancel",
                                     "左键放置   /   右键或 Esc 取消" );
            std::string title = placing->label;
            if( hovered ) {
                const auto &tile = targets[*hovered];
                title += "   ·   " + tile.name + string_format( fp3d_ui::text( " (%d stacks)", "（已有 %d 堆）" ), tile.stacks );
            }
            const auto *vp = ImGui::GetMainViewport();
            const float pad = 10.f;
            const float line = ImGui::GetTextLineHeightWithSpacing();
            const float width = std::min( vp->Size.x - 4 * pad, std::max( ImGui::CalcTextSize( title.c_str() ).x,
                                         ImGui::CalcTextSize( hint.c_str() ).x ) );
            const ImVec2 at( vp->GetCenter().x - width / 2, vp->Pos.y + 2 * pad );
            draw->AddRectFilled( ImVec2( at.x - pad, at.y - pad ), ImVec2( at.x + width + pad,
                                 at.y + line * 2 + pad ), IM_COL32( 13, 20, 24, 235 ), 5 );
            draw->PushClipRect( at, ImVec2( at.x + width + 1, at.y + line * 2 ) );
            draw->AddText( at, IM_COL32( 255, 218, 112, 255 ), title.c_str() );
            draw->AddText( ImVec2( at.x, at.y + line ), IM_COL32_WHITE, hint.c_str() );
            draw->PopClipRect();
            if( hovered && ImGui::IsMouseClicked( ImGuiMouseButton_Left ) ) {
                const auto &tile = targets[*hovered];
                if( peer ) {
                    peer->request( placing->rows.front(), "place", static_cast<int>( *hovered ),
                                   placing->quantity, placing->rows );
                } else {
                    submit( fp3d_inventory::operation_kind::place, placing->rows.front(), {},
                            placing->quantity, tile.position, tile.cargo, -1, true );
                }
                cancel_placement();
            }
        }

        void item_page_buttons( bool search ) {
            if( peer && ( peer->item_page > 0 || peer->more_items ) ) {
                ImGui::BeginDisabled( peer->item_page == 0 || !peer->pending.empty() );
                if( ImGui::Button( fp3d_ui::text( "Previous page", "上一页" ) ) ) {
                    peer->turn_page( false, selected );
                }
                ImGui::EndDisabled();
                ImGui::SameLine();
                ImGui::Text( fp3d_ui::text( "Items · Page %d", "物品 · 第 %d 页" ), peer->item_page + 1 );
                ImGui::SameLine();
                ImGui::BeginDisabled( !peer->more_items || !peer->pending.empty() );
                if( ImGui::Button( fp3d_ui::text( "Next page", "下一页" ) ) ) {
                    peer->turn_page( true, selected );
                }
                ImGui::EndDisabled();
                if( !selected.empty() ) {
                    ImGui::SameLine();
                    ImGui::Text( fp3d_ui::text( "%zu selected", "已选 %zu 项" ), selected.size() );
                    ImGui::SameLine();
                    if( ImGui::SmallButton( fp3d_ui::text( "Clear selection", "清空选择" ) ) ) {
                        selected.clear();
                    }
                } else if( search ) {
                    ImGui::SameLine();
                    ImGui::TextDisabled( "%s", fp3d_ui::text( "Search applies to this page.", "搜索范围为当前页。" ) );
                }
            }
        }

        struct use_row {
            std::string action;
            std::string denial;
            std::vector<const fp3d_inventory::group *> pockets;
            bool visible() const {
                return !action.empty() || !pockets.empty();
            }
        };

        void use_rows( const std::vector<size_t> &indices, const std::vector<use_row> &rows,
                       const std::vector<bool> &tracks = {} ) {
            for( size_t pos = 0; pos < indices.size(); ++pos ) {
                const size_t i = indices[pos];
                const auto &row = rows[i];
                if( !row.visible() ) {
                    continue;
                }
                const auto &entry = view.entries[i];
                const auto *remote = peer ? &peer->details[i] : nullptr;
                const auto &loc = entry.location;
                if( remote ) {
                    ImGui::PushID( std::to_string( remote->id ).c_str() );
                } else {
                    ImGui::PushID( static_cast<const void *>( &*loc ) );
                }
                const bool parent = !row.pockets.empty();
                const bool next = pos + 1 < indices.size();
                const bool usable = !row.action.empty() && row.denial.empty();
                const ImGuiID key = ImGui::GetID( "expanded" );
                auto *storage = ImGui::GetStateStorage();
                bool expanded = parent && ( !browser().search.empty() || storage->GetBool( key, true ) );
                const float step = indent_tree_row( tracks.size() );
                const float height = std::max( ImGui::GetTextLineHeight() + 10 * scale, 32 * scale );
                const bool dropping = browser().dropping && usable;
                if( dropping ) {
                    bool checked = selected.count( i );
                    if( ImGui::Checkbox( "##drop", &checked ) ) {
                        if( checked ) {
                            selected.insert( i );
                        } else {
                            selected.erase( i );
                        }
                    }
                    ImGui::SameLine();
                }
                const int available = remote ? remote->count : loc->count();
                if( dropping && selected.count( i ) && available > 1 ) {
                    int &amount = browser().quantities.try_emplace( i, available ).first->second;
                    ImGui::SetNextItemWidth( 90 * scale );
                    ImGui::InputInt( "##amount", &amount, 1, 10 );
                    amount = std::clamp( amount, 1, available );
                    ImGui::SameLine();
                }
                const bool clicked = ImGui::Selectable( "##activate", dropping && selected.count( i ),
                                     ImGuiSelectableFlags_NoPadWithHalfSpacing, ImVec2( 0, height ) );
                const ImVec2 min = ImGui::GetItemRectMin();
                const ImVec2 max = ImGui::GetItemRectMax();
                const float mid = ( min.y + max.y ) * .5f;
                const bool hovered = ImGui::IsItemHovered();
                if( clicked ) {
                    if( parent && ( !usable || ( hovered && ImGui::GetMousePos().x < min.x + 24 * scale ) ) ) {
                        expanded = !expanded;
                        storage->SetBool( key, expanded );
                    } else if( usable ) {
                        if( dropping ) {
                            if( !selected.erase( i ) ) {
                                selected.insert( i );
                            }
                        } else if( native_denial ) {
                            native_choice = loc;
                            is_open = false;
                        } else {
                            open_item_uses( i );
                        }
                    }
                }
                if( ImGui::IsItemVisible() ) {
                    item_background( min, max, parent, hovered, ImGui::IsItemFocused() ||
                                     ( dropping && selected.count( i ) ) );
                    tree_guides( min, max, step, next, tracks, expanded );
                    if( parent ) {
                        row_arrow( min, mid, expanded );
                    }
                    const float x = min.x + ( parent ? 24 : 7 ) * scale;
                    const float icon = 22 * scale;
                    if( SDL_Texture *image = remote ? inventory_icon( remote->sprite, remote->variant ) :
                        inventory_icon( *loc ) ) {
                        ImGui::GetWindowDrawList()->AddImage( reinterpret_cast<ImTextureID>( image ),
                                ImVec2( x, mid - icon / 2 ), ImVec2( x + icon, mid + icon / 2 ) );
                    }
                    const int count = remote ? remote->count : loc->count();
                    const std::string action = !row.denial.empty() ? fp3d_ui::text( "Unavailable", "不可用" ) :
                                               !row.action.empty() ? row.action :
                                               expanded ? fp3d_ui::text( "Collapse", "收起" ) : fp3d_ui::text( "Expand", "展开" );
                    tree_row_label( min, max, x + icon + 5 * scale, mid,
                                    remote ? ( remote->label.empty() ? entry.name : remote->label ) : equipment_name( *loc ),
                                    count > 1 ? " × " + std::to_string( count ) : "", action,
                                    parent ? palette::heading : palette::text,
                                    remote ? " " + remote->condition : " " + loc->damage_indicator() + loc->degradation_symbol() );
                }
                if( hovered ) {
                    ImGui::BeginTooltip();
                    ImGui::PushTextWrapPos( 360 * scale );
                    ImGui::TextUnformatted( entry.name.c_str() );
                    ImGui::TextUnformatted( entry.group.c_str() );
                    ImGui::Text( "%.2f kg / %.2f L", entry.weight_kg, entry.volume_l );
                    ImGui::TextUnformatted( row.action.c_str() );
                    if( !row.denial.empty() ) {
                        ImGui::TextColored( palette::color( palette::accent ), "%s", row.denial.c_str() );
                    }
                    ImGui::PopTextWrapPos();
                    ImGui::EndTooltip();
                }
                if( expanded ) {
                    auto branch = tracks;
                    branch.push_back( next );
                    for( const auto *pocket : row.pockets ) {
                        ImGui::PushID( pocket->pocket_index );
                        bool open = true;
                        if( row.pockets.size() > 1 ) {
                            indent_tree_row( branch.size() );
                            if( !browser().search.empty() ) {
                                ImGui::SetNextItemOpen( true );
                            }
                            open = ImGui::TreeNodeEx( "##pocket", ImGuiTreeNodeFlags_DefaultOpen |
                                                     ImGuiTreeNodeFlags_NoTreePushOnOpen | ImGuiTreeNodeFlags_SpanAvailWidth,
                                                     "%s   %.1f / %.1f L", pocket->name.c_str(), pocket->used_l, pocket->capacity_l );
                        }
                        if( open ) {
                            use_rows( pocket->entries, rows, branch );
                        }
                        ImGui::PopID();
                    }
                }
                ImGui::PopID();
            }
        }

        void use_item_list() {
            auto &state = browser();
            palette::title( state.dropping ? fp3d_ui::text( "Drop Items", "放下物品" ) :
                            fp3d_ui::text( "Use Item", "使用物品" ) );
            if( state.dropping ) {
                ImGui::SameLine();
                ImGui::Text( fp3d_ui::text( "%zu selected", "已选 %zu 项" ), selected.size() );
                ImGui::SameLine();
                ImGui::BeginDisabled( selected.empty() || ( peer && !peer->pending.empty() ) );
                if( yellow_button( fp3d_ui::text( "Confirm drop", "确认放下" ) ) && !selected.empty() ) {
                    if( peer ) {
                        peer->request( *selected.begin(), "drop_many", -1, -1,
                                       std::vector<size_t>( selected.begin(), selected.end() ) );
                    } else {
                        submit( fp3d_inventory::operation_kind::drop, *selected.begin() );
                    }
                }
                ImGui::EndDisabled();
                ImGui::SameLine();
                if( ImGui::SmallButton( fp3d_ui::text( "Clear", "清空" ) ) ) {
                    state.quantities.clear();
                    selected.clear();
                }
            }
            const auto toggle = [&]( const char *label, bool containers ) {
                const bool active = state.containers == containers;
                ImGui::PushStyleColor( ImGuiCol_Button, palette::color( active ? palette::selected : palette::item ) );
                if( ImGui::SmallButton( label ) ) {
                    state.containers = containers;
                }
                ImGui::PopStyleColor();
            };
            toggle( fp3d_ui::text( "Category", "类别" ), false );
            ImGui::SameLine();
            toggle( fp3d_ui::text( "Container", "容器" ), true );
            if( !native_denial && !native_drop ) {
                ImGui::SameLine();
                if( yellow_small_button( fp3d_ui::text( "Back to inventory", "返回背包" ) ) ) {
                    state.active = false;
                    state.dropping = false;
                    state.quantities.clear();
                    state.search.clear();
                    selected.clear();
                    return;
                }
            }
            if( ImGui::GetContentRegionAvail().x > 520 * scale ) {
                ImGui::SameLine();
            }
            ImGui::SetNextItemWidth( -1 );
            ImGui::InputTextWithHint( "##use_search", state.dropping ? fp3d_ui::text( "Search items", "搜索物品" ) : fp3d_ui::text( "Search items or actions", "搜索物品或操作" ),
                                      &state.search );
            item_page_buttons( true );
            ImGui::BeginChild( state.containers ? "##use_tree" : "##use_categories", ImVec2( 0, 0 ), true );
            set_inventory_font_scale();
            const scoped_rng_restore preserve;
            std::vector<use_row> rows( view.entries.size() );
            std::map<const item *, size_t> owners;
            std::map<int, std::vector<size_t>> categories;
            for( size_t i = 0; i < rows.size(); ++i ) {
                const auto &entry = view.entries[i];
                const auto &loc = entry.location;
                if( !peer && !loc ) {
                    continue;
                }
                if( !peer && state.containers && loc->is_container() ) {
                    owners.emplace( &*loc, i );
                }
                if( state.dropping ) {
                    const bool allowed = peer ? !peer->details[i].worn || ( peer->details[i].permissions & 4 ) :
                                         native_drop ? native_drop( loc ) : you.can_drop( *loc ).success();
                    if( !entry.nearby && !entry.corpse_busy && allowed && lcmatch( entry.name, state.search ) ) {
                        rows[i].action = string_format( "%.2f kg", entry.weight_kg );
                        categories[entry.category].push_back( i );
                    }
                    continue;
                }
                if( peer ? !peer->details[i].activatable :
                    !( loc->type->has_use() || loc->has_relic_activation() ) ) {
                    continue;
                }
                const itype_id type = peer ? itype_id( peer->details[i].sprite ) : loc->typeId();
                std::string label;
                if( type.is_valid() ) {
                    for( const auto &method : type->use_methods ) {
                        if( !label.empty() ) {
                            label += " / ";
                        }
                        label += method.second.get_name();
                    }
                }
                if( label.empty() ) {
                    label = fp3d_ui::text( "Activate", "激活" );
                }
                if( !lcmatch( entry.name, state.search ) && !lcmatch( label, state.search ) ) {
                    continue;
                }
                rows[i].action = std::move( label );
                if( native_denial ) {
                    auto cached = use_denials.try_emplace( &*loc );
                    if( cached.second ) {
                        cached.first->second = remove_color_tags( native_denial( loc ) );
                    }
                    rows[i].denial = cached.first->second;
                }
                categories[entry.category].push_back( i );
            }
            if( categories.empty() ) {
                ImGui::TextDisabled( "%s", state.dropping ? fp3d_ui::text( "No matching items", "没有匹配物品" ) :
                                     fp3d_ui::text( "No matching usable items", "没有匹配的可用物品" ) );
            }
            if( state.containers ) {
                // Both inventory capture and the validated guest snapshot put owners before children.
                for( auto it = view.groups.rbegin(); it != view.groups.rend(); ++it ) {
                    if( it->pocket_index < 0 || std::none_of( it->entries.begin(), it->entries.end(),
                    [&]( size_t i ) { return rows[i].visible(); } ) ) {
                        continue;
                    }
                    if( !peer && it->container ) {
                        const auto owner = owners.find( &*it->container );
                        if( owner != owners.end() ) {
                            rows[owner->second].pockets.push_back( &*it );
                        }
                    }
                }
                for( size_t i = rows.size(); i-- > 0; ) {
                    if( peer ) {
                        for( size_t id : peer->details[i].pockets ) {
                            const auto &pocket = view.groups[id];
                            if( std::any_of( pocket.entries.begin(), pocket.entries.end(),
                            [&]( size_t child ) { return rows[child].visible(); } ) ) {
                                rows[i].pockets.push_back( &pocket );
                            }
                        }
                    } else {
                        std::reverse( rows[i].pockets.begin(), rows[i].pockets.end() );
                    }
                }
                for( const auto &group : view.groups ) {
                    if( group.pocket_index < 0 && std::any_of( group.entries.begin(), group.entries.end(),
                    [&]( size_t i ) { return rows[i].visible(); } ) ) {
                        ImGui::PushID( &group );
                        if( ImGui::CollapsingHeader( group.name.c_str(), ImGuiTreeNodeFlags_DefaultOpen ) ) {
                            use_rows( group.entries, rows );
                        }
                        ImGui::PopID();
                    }
                }
            } else {
                const char *names[] = { fp3d_ui::text( "Other", "其他" ), fp3d_ui::text( "Weapons", "武器" ),
                                        fp3d_ui::text( "Ammo", "弹药" ), fp3d_ui::text( "Food", "食物" ),
                                        fp3d_ui::text( "Medical", "医疗" ), fp3d_ui::text( "Clothing", "衣物" ),
                                        fp3d_ui::text( "Containers", "容器" ), fp3d_ui::text( "Tools", "工具" ) };
                for( const auto &[category, indices] : categories ) {
                    const char *name = names[category > 0 && category < IM_ARRAYSIZE( names ) ? category : 0];
                    if( ImGui::CollapsingHeader( name, ImGuiTreeNodeFlags_DefaultOpen ) ) {
                        use_rows( indices, rows );
                    }
                }
            }
            ImGui::EndChild();
        }

        void inventory_page() {
            item_page_buttons( true );
            const bool survival_layout = uses_survival_layout();
            const char *nearby_title = survival_layout ? fp3d_ui::text( "Nearby Items", "附近物品" ) :
                                       fp3d_ui::text( "Pickup Target", "拾取目标" );
            const float height = std::max( 80.f, ImGui::GetContentRegionAvail().y -
                                            ( survival_layout || !pickup_mode ? ImGui::GetFrameHeightWithSpacing() :
                                              0.f ) -
                                            2 * ImGui::GetTextLineHeightWithSpacing() );
            const float width = ImGui::GetContentRegionAvail().x;
            const bool narrow = width < 850 * scale;
            ImGui::BeginChild( fp3d_ui::text( "Equipment", "装备" ), ImVec2( width * ( narrow ? .36f : .27f ), height ), true );
            set_inventory_font_scale();
            palette::title( fp3d_ui::text( "Character Equipment", "人物装备" ) );
            ImGui::SetNextItemWidth( -1 );
            ImGui::Combo( "##装备分类", &side_page, fp3d_ui::text( "Equipment\0Clothing\0Body\0More\0", "装备\0衣物\0身体\0更多\0" ) );
            if( peer && side_page == 3 ) {
                compatible( ACTION_DEBUG, fp3d_ui::text( "Debug menu", "调试菜单" ) );
                peer_consume_menu();
            } else if( peer && side_page == 2 ) {
                body_page( false );
            } else if( side_page == 2 ) {
                for( const auto &part : you.get_all_body_parts() ) {
                    ImGui::TextWrapped( "%s %s", body_part_name( part ).c_str(),
                                        fp3d_hud::health_text( you, part ).c_str() );
                }
            } else if( side_page == 3 ) {
                compatible( ACTION_ADVANCEDINV, fp3d_ui::text( "Advanced Inventory", "高级物品管理" ) );
                compatible( ACTION_INVENTORY, fp3d_ui::text( "Classic Inventory", "原版背包" ) );
                if( live_world ) {
                    compatible( ACTION_SORT_ARMOR, fp3d_ui::text( "Sort Armor Layers", "调整穿戴层次" ) );
                    compatible( ACTION_EAT, fp3d_ui::text( "Consume Item", "食用物品" ) );
                    compatible( ACTION_OPEN_CONSUME, fp3d_ui::text( "Consume by Category", "分类食用" ) );
                }
                compatible( ACTION_KEYBINDINGS, fp3d_ui::text( "Controls", "操作设置" ) );
                compatible( ACTION_DEBUG, fp3d_ui::text( "Debug menu", "调试菜单" ) );
            } else {
                gear();
            }
            ImGui::EndChild();
            ImGui::SameLine();
            const float rest = ImGui::GetContentRegionAvail().x;
            const float gap = ImGui::GetStyle().ItemSpacing.x;
            ImGui::BeginChild( fp3d_ui::text( "My Items", "我的物品" ), ImVec2( narrow ? rest : ( rest - gap ) / 2, height ), true );
            set_inventory_font_scale();
            if( narrow ) {
                if( ImGui::BeginTabBar( "##物品来源" ) ) {
                    if( ImGui::BeginTabItem( fp3d_ui::text( "My Items", "我的物品" ), nullptr,
                                             small_tab == 1 ? ImGuiTabItemFlags_SetSelected : 0 ) ) {
                        groups( false );
                        ImGui::EndTabItem();
                    }
                    if( ImGui::BeginTabItem( nearby_title, nullptr,
                                             small_tab == 2 ? ImGuiTabItemFlags_SetSelected : 0 ) ) {
                        groups( true );
                        ImGui::EndTabItem();
                    }
                    small_tab = 0;
                    ImGui::EndTabBar();
                }
            } else {
                groups( false );
            }
            ImGui::EndChild();
            if( !narrow ) {
                ImGui::SameLine();
                ImGui::BeginChild( fp3d_ui::text( "Nearby Items", "附近物品" ), ImVec2( 0, height ), true );
                set_inventory_font_scale();
                palette::title( nearby_title );
                groups( true );
                ImGui::EndChild();
            }
            if( !ImGui::IsMouseDown( ImGuiMouseButton_Left ) ) {
                marquee_origin.reset();
            }
            if( survival_layout || !pickup_target ) {
                yellow_button( fp3d_ui::text( "Drag here to drop at your feet", "拖到这里放到脚下" ) );
                target( fp3d_inventory::operation_kind::drop );
                if( survival_layout && !cabin_cargo ) {
                    ImGui::SameLine();
                    ImGui::BeginDisabled( selected.empty() );
                    if( yellow_button( fp3d_ui::text( "Place nearby", "放到周围" ) ) && !selected.empty() ) {
                        begin_placement( *selected.begin() );
                    }
                    ImGui::EndDisabled();
                    if( ImGui::IsItemHovered( ImGuiHoveredFlags_AllowWhenDisabled ) ) {
                        ImGui::SetTooltip( "%s", fp3d_ui::text( "Select carried items, then click an adjacent tile.",
                                           "选择随身物品后，点击周围八格中的一个落点。" ) );
                    }
                }
            }
        }

        fp3d_multiplayer::character_profile::body_row part_values( bodypart_id part ) const {
            if( peer ) {
                return peer->profile.body.at( part );
            }
            return { you.get_part_hp_cur( part ), you.get_part_hp_max( part ), you.encumb( part ) };
        }

        void body_equipment() {
            using namespace fp3d_body_figure;
            const float available = ImGui::GetContentRegionAvail().x;
            if( available > 0 ) {
                const float icon_scale = std::min( .8f * scale, available / width );
                const ImVec2 start = ImGui::GetCursorScreenPos();
                const float left = start.x + ( available - width * icon_scale ) * .5f;
                const auto screen_pos = [&]( const point &p ) {
                    return ImVec2( left + p.x * icon_scale, start.y + p.y * icon_scale );
                };
                ImDrawList *draw = ImGui::GetWindowDrawList();
                ImGui::BeginGroup();
                for( const auto &region : regions ) {
                    const bodypart_str_id part( region.id );
                    const bool present = peer ? peer->profile.body.count( part.id() ) != 0 :
                                         you.get_body().count( part ) != 0;
                    const auto values = present ? part_values( part.id() ) :
                                        fp3d_multiplayer::character_profile::body_row{};
                    bool hovered = false;
                    if( present ) {
                        const ImVec2 min = screen_pos( region.hit_min );
                        const ImVec2 max = screen_pos( region.hit_max );
                        ImGui::SetCursorScreenPos( min );
                        if( ImGui::InvisibleButton( region.id, ImVec2( max.x - min.x, max.y - min.y ),
                                                    ImGuiButtonFlags_EnableNav ) ) {
                            gear_part = region.id;
                        }
                        target( fp3d_inventory::operation_kind::wear );
                        hovered = ImGui::IsItemHovered() || ImGui::IsItemFocused();
                        if( ImGui::IsItemHovered() ) {
                            ImGui::SetTooltip( fp3d_ui::text( "%s  %d/%d\nClick to filter · Drag to wear", "%s  %d/%d\n点击筛选 · 拖放穿戴" ), body_part_name( part.id() ).c_str(),
                                               values.current, values.maximum );
                        }
                    }
                    const ImU32 tint = present && values.maximum > 0 ?
                                       health_tint( static_cast<float>( values.current ) /
                                                    values.maximum ) : palette::item;
                    const bool selected = present && gear_part == region.id;
                    std::vector<ImVec2> polygon;
                    polygon.reserve( region.outline.size() );
                    for( const point &p : region.outline ) {
                        polygon.push_back( screen_pos( p ) );
                    }
                    const int vertices = static_cast<int>( polygon.size() );
                    draw->AddConcavePolyFilled( polygon.data(), vertices,
                                                hovered || selected ? palette::hover : palette::container );
                    draw->AddPolyline( polygon.data(), vertices,
                                       selected ? palette::accent : tint,
                                       ImDrawFlags_Closed, selected ? 2.0f : 1.0f );
                }
                ImGui::SetCursorScreenPos( start );
                ImGui::Dummy( ImVec2( available, height * icon_scale ) );
                ImGui::EndGroup();
            }
            coverage_filter();
        }

        void coverage_filter() {
            const auto selected = gear_part.empty() ? fp3d_ui::text( "Whole Body", "全身" ) : body_part_name( bodypart_str_id(
                                      gear_part ).id() );
            ImGui::TextUnformatted( fp3d_ui::text( "Coverage", "覆盖部位" ) );
            ImGui::SetNextItemWidth( -1 );
            if( ImGui::BeginCombo( "##coverage", selected.c_str() ) ) {
                if( ImGui::Selectable( fp3d_ui::text( "Whole Body", "全身" ), gear_part.empty() ) ) {
                    gear_part.clear();
                }
                for( const auto &part : peer ? peer->profile.parts : you.get_all_body_parts() ) {
                    if( ImGui::Selectable( body_part_name( part ).c_str(), gear_part == part.id().str() ) ) {
                        gear_part = part.id().str();
                    }
                }
                ImGui::EndCombo();
            }
        }
        void gear() {
            if( side_page != 1 ) {
                ImGui::TextUnformatted( fp3d_ui::text( "Main Hand / Both Hands", "主手 / 双手" ) );
                yellow_button( fp3d_ui::text( "Drag here to wield", "拖到这里持握" ), ImVec2( -1, 38 * scale ) );
                target( fp3d_inventory::operation_kind::wield );
                for( size_t i = 0; i < view.entries.size(); ++i ) {
                    const auto &entry = view.entries[i];
                    if( entry.equipped && ( peer ? !peer->details[i].worn : entry.location && !you.is_worn( *entry.location ) ) ) {
                        item_card( i );
                        ImGui::BeginDisabled( activity_pending || ( peer && !peer->details[i].id ) );
                        if( yellow_button( fp3d_ui::text( "Use wielded item", "使用手上物品" ) ) ) {
                            open_item_uses( i );
                        }
                        ImGui::EndDisabled();
                    }
                }
            }
            ImGui::TextUnformatted( fp3d_ui::text( "Clothing and Layers", "衣物与穿戴层" ) );
            body_equipment();
            yellow_button( fp3d_ui::text( "Drag here to wear", "拖到这里穿戴" ), ImVec2( -1, 38 * scale ) );
            target( fp3d_inventory::operation_kind::wear );
            bool any = false;
            for( size_t i = 0; i < view.entries.size(); ++i ) {
                const auto &entry = view.entries[i];
                if( !entry.equipped || ( peer ? !peer->details[i].worn : !entry.location || !you.is_worn( *entry.location ) ) ||
                    ( !gear_part.empty() && ( peer ? !peer->details[i].coverage.count( gear_part ) :
                        !entry.location->covers( bodypart_str_id( gear_part ).id() ) ) ) ) {
                    continue;
                }
                any = true;
                item_card( i );
                ImGui::PushID( static_cast<int>( i ) );
                ImGui::BeginDisabled( activity_pending || ( peer && !peer->pending.empty() ) );
                for( bool outward : { false, true } ) {
                    if( ImGui::SmallButton( outward ? fp3d_ui::text( "Out", "外移一层" ) :
                                            fp3d_ui::text( "In", "内移一层" ) ) ) {
                        if( peer ) {
                            peer->request( i, outward ? "layer_outer" : "layer_inner" );
                        } else {
                            reorder_pending = you.worn.shift_layer( you, *entry.location, outward );
                        }
                    }
                    ImGui::SameLine();
                }
                if( ImGui::SmallButton( fp3d_ui::text( "Use", "使用" ) ) ) {
                    open_item_uses( i );
                }
                ImGui::EndDisabled();
                ImGui::PopID();
            }
            if( !any ) {
                ImGui::TextDisabled( fp3d_ui::text( "Nothing worn on this body part", "此部位没有穿戴物品" ) );
            }
            ImGui::Separator();
            ImGui::Text( fp3d_ui::text( "Carry weight %.1f / %.1f kg", "携带 %.1f / %.1f kg" ), peer ? peer->weight : units::to_gram( you.weight_carried() ) / 1000.0,
                         peer ? peer->capacity : units::to_gram( you.weight_capacity() ) / 1000.0 );
            ImGui::Text( fp3d_ui::text( "Stamina %s", "耐力 %s" ), peer ? peer->stamina.c_str() : fp3d_hud::stamina_text( you ).c_str() );
        }
        std::uint64_t live_driver_id() const {
            if( !fp3d_compositor::view_3d() && ( !tilecontext || !tilecontext->is_valid() ||
                                                  tilecontext->is_isometric() ) ) {
                return 0;
            }
            if( peer ) {
                return peer->driver_vehicle;
            }
            if( !live_world || !you.controlling_vehicle ) {
                return 0;
            }
            const vehicle *const driven = realtime::driven_vehicle( here, you );
            return driven ? driven->realtime_entity_id : 0;
        }

        void map_driving_speed( std::uint64_t chassis ) {
            const int current = peer ? peer->autodrive_kmh : realtime::autodrive_kmh( you );
            ImGui::TextWrapped( "%s", fp3d_ui::text( "Autodrive speed limit", "自动驾驶限速" ) );
            const auto label = []( int kmh ) {
                return std::to_string( kmh ) + fp3d_ui::text( " km/h", " 公里/小时" );
            };
            ImGui::SetNextItemWidth( -1 );
            if( ImGui::BeginCombo( "##autodrive_kmh", label( current ).c_str() ) ) {
                for( int kmh = realtime::autodrive_min_kmh; kmh <= realtime::autodrive_max_kmh;
                     kmh += realtime::autodrive_step_kmh ) {
                    if( ImGui::Selectable( label( kmh ).c_str(), kmh == current ) && kmh != current ) {
                        if( peer ) {
                            peer->autodrive_kmh = kmh;
                            peer->pending_speed_vehicle = chassis;
                        } else {
                            realtime::set_autodrive_kmh( here, you, chassis, kmh );
                        }
                    }
                    if( kmh == current ) {
                        ImGui::SetItemDefaultFocus();
                    }
                }
                ImGui::EndCombo();
            }
            if( ImGui::IsItemHovered() ) {
                ImGui::SetTooltip( "%s", fp3d_ui::text(
                    "Saved per driver. You can change it en route. The vehicle slows for turns and obstacles.",
                    "按角色保存，途中可调。转弯和遇到障碍时会自动减速。" ) );
            }
        }
        void map_details() {
            ImGui::TextUnformatted( fp3d_ui::text( "Selected Location", "选中位置" ) );
            const auto selected = std::find_if( map_view.cells.begin(), map_view.cells.end(),
            [&]( const auto & row ) {
                return map_selection && row.position == *map_selection;
            } );
            if( selected != map_view.cells.end() ) {
                ImGui::TextWrapped( "%s", selected->name.c_str() );
                ImGui::TextWrapped( fp3d_ui::text( "%d, %d / Level %d", "%d, %d / 层 %d" ), selected->position.x(), selected->position.y(),
                                    selected->position.z() );
                if( !selected->note.empty() ) {
                    ImGui::TextWrapped( fp3d_ui::text( "Marker: %s", "标记：%s" ), selected->note.c_str() );
                }
                if( !selected->vehicles.empty() ) {
                    ImGui::TextWrapped( fp3d_ui::text( "Vehicles: %s", "标记载具：%s" ), selected->vehicles.c_str() );
                }
                if( selected->route ) {
                    ImGui::TextUnformatted( fp3d_ui::text( "The travel route passes here.", "原版旅行路线经过此处" ) );
                }
                if( note_edit_position != map_selection ) {
                    note_edit_position = map_selection;
                    note_draft = selected->note;
                    note_color_choice = fp3d_map::marker_color_index( selected->note_text );
                    note_status.clear();
                    confirm_note_delete = false;
                }
                ImGui::Separator();
                ImGui::TextUnformatted( fp3d_ui::text( "Location Marker", "地点标记" ) );
                ImGui::BeginDisabled( !selected->editable );
                ImGui::InputTextMultiline( "##标记内容", &note_draft,
                                           ImVec2( -1, 90 * scale ) );
                if( ImGui::BeginCombo( fp3d_ui::text( "X Marker Color", "X 标记颜色" ), fp3d_map::marker_color_name( note_color_choice ) ) ) {
                    for( int color = 0; color < fp3d_map::marker_palette_size; ++color ) {
                        if( ImGui::Selectable( fp3d_map::marker_color_name( color ),
                                               note_color_choice == color ) ) {
                            note_color_choice = color;
                        }
                    }
                    ImGui::EndCombo();
                }
                const auto tint = fp3d_map::marker_color( fp3d_map::format_marker( "x", note_color_choice ) );
                ImGui::TextColored( ImVec4( tint.red / 255.0f, tint.green / 255.0f,
                                            tint.blue / 255.0f, 1.0f ), "X" );
                ImGui::SameLine();
                ImGui::TextUnformatted( fp3d_ui::text( "Markers appear on the map and compass.", "标记会显示在地图和罗盘上" ) );
                ImGui::BeginDisabled( note_draft.empty() );
                if( yellow_button( fp3d_ui::text( "Save Marker", "保存标记" ) ) ) {
                    pending_note = std::make_pair( selected->position,
                                                   fp3d_map::format_marker( note_draft, note_color_choice ) );
                    confirm_note_delete = false;
                }
                ImGui::EndDisabled();
                ImGui::BeginDisabled( selected->note_text.empty() );
                if( yellow_button( fp3d_ui::text( "Delete Marker", "删除标记" ) ) ) {
                    confirm_note_delete = true;
                }
                ImGui::EndDisabled();
                if( confirm_note_delete ) {
                    ImGui::TextWrapped( fp3d_ui::text( "Delete the marker at this location?", "删除此位置的标记？" ) );
                    if( yellow_button( fp3d_ui::text( "Confirm Deletion", "确认删除" ) ) ) {
                        pending_note = std::make_pair( selected->position, std::string() );
                        confirm_note_delete = false;
                    }
                    if( yellow_button( fp3d_ui::text( "Keep Marker", "保留标记" ) ) ) { confirm_note_delete = false; }
                }
                ImGui::EndDisabled();
                if( !selected->editable ) {
                    ImGui::TextWrapped( fp3d_ui::text( "This area hasn't loaded yet. Markers can't be added here.", "此区域尚未载入，暂不能添加标记。" ) );
                }
                if( !note_status.empty() ) { ImGui::TextWrapped( "%s", note_status.c_str() ); }
                ImGui::TextWrapped( fp3d_ui::text( "Save your edits before selecting a different location.", "编辑后点击保存；切换位置会放弃未保存的修改。" ) );
                ImGui::Separator();
                const bool can_travel = selected->known && selected->position.z() == map_view.player.z() &&
                                        selected->position != map_view.player;
                const auto chassis_id = live_driver_id();
                ImGui::BeginDisabled( !can_travel || ( ( peer ? peer->aboard : live_world && you.in_vehicle ) && !chassis_id ) );
                if( yellow_button( chassis_id ? fp3d_ui::text( "Drive Here", "驾车前往此处" ) :
                                   live_world && you.is_mounted() ? fp3d_ui::text( "Ride Here", "骑乘前往此处" ) :
                                   live_world ? fp3d_ui::text( "Walk Here", "步行前往此处" ) :
                                   fp3d_input::vehicle_controls() ? fp3d_ui::text( "Drive Here…", "驾车前往此处…" ) :
                                   fp3d_ui::text( "Walk Here…", "步行前往此处…" ) ) ) {
                    pending_travel = map_travel{ selected->position, chassis_id };
                }
                ImGui::EndDisabled();
                ImGui::TextWrapped( chassis_id ?
                                    fp3d_ui::text( "Start the engine first. Steer or brake to take over. X cancels navigation.",
                                                   "请先启动发动机。转向或刹车可接管，X 取消导航。" ) :
                                    live_world ? fp3d_ui::text( "Select a known location on this level. Move manually or press X to stop traveling.", "选择同层已知地点。手动移动或按 X 停止自动行进。" ) :
                                    fp3d_ui::text( "Choose a known tile on the same level, then confirm to start traveling.", "选择同层已知地点后，按原版确认并开始旅行。" ) );
            }
            ImGui::Separator();
            ImGui::TextUnformatted( fp3d_ui::text( "Current Destination", "当前目的地" ) );
            if( map_view.objective ) {
                const auto &p = *map_view.objective;
                ImGui::TextWrapped( fp3d_ui::text( "%d, %d / Level %d", "%d, %d / 层 %d" ), p.x(), p.y(), p.z() );
                if( yellow_button( fp3d_ui::text( "Center on Destination", "定位目的地" ) ) ) {
                    map_center = p;
                    map_camera.x = map_camera.y = 0;
                    map_selection = p;
                    map_loaded = false;
                }
            } else {
                ImGui::TextDisabled( fp3d_ui::text( "No travel destination or mission target", "无旅行终点或任务目标" ) );
            }
            bool navigation = fp3d_hud::navigation_enabled();
            if( ImGui::Checkbox( fp3d_ui::text( "Show Destination Direction", "显示目的地方向" ), &navigation ) ) {
                fp3d_hud::set_navigation_enabled( navigation );
            }
            if( peer ) {
                return;
            }
            ImGui::TextWrapped( fp3d_ui::text( "Shows explored terrain and markers. Yellow: markers; blue: route; orange outline: destination; teal outline: player.", "只展示原版已知地形与标记；黄色为标记，蓝色为路线，橙框为目的地，青框为玩家。" ) );
            compatible( ACTION_MAP, fp3d_ui::text( "Travel / Full Map (Classic)", "旅行 / 完整地图（原版）" ) );
        }
        void map_page() {
            const scoped_rng_restore preserve;
            palette::title( fp3d_ui::text( "Map", "地图" ) );
            if( !peer && local_survey != overmap_sight_revision() ) {
                local_survey = overmap_sight_revision();
                map_loaded = false;
            }
            if( peer && peer->atlas_dirty ) {
                peer->atlas_dirty = false;
                map_loaded = false;
            }
            if( overmap_icons_revision != fp3d_materials::revision() ) {
                overmap_image.reset();
                map_loaded = false;
                overmap_icons_revision = fp3d_materials::revision();
            }
            if( !peer && ( !map_loaded || ImGui::GetTime() >= next_observation ) ) {
                local_sightings = fp3d_map::observe( you );
                next_observation = ImGui::GetTime() + 1.0;
            }
            const auto &sightings = peer ? peer->sightings : local_sightings;
            const auto refresh_map = [&] {
                if( !map_selection ) {
                    map_center = peer ? peer->player : you.pos_abs_omt();
                    map_selection = map_center;
                }
                map_view = peer ? peer->map_window( map_center, map_radius ) :
                           fp3d_map::capture( you, map_center, map_radius );
                overmap_image = peer ? peer->map_texture( map_view.center, map_view.radius ) :
                                overmap_tilecontext ?
                                overmap_tilecontext->overmap_texture( map_view.center, map_view.radius ) :
                                SDL_Texture_Ptr();
                map_center = map_view.center;
                map_loaded = true;
            };
            if( !map_loaded ) {
                refresh_map();
            }
            const float width = ImGui::GetContentRegionAvail().x;
            const float height = std::max( 100.0f, ImGui::GetContentRegionAvail().y - 85 * scale );
            const bool compact = width < 1100 * scale;
            const float side = width * ( compact ? .27f : .21f );
            ImGui::BeginChild( fp3d_ui::text( "Map Markers", "地图标记" ), ImVec2( side, height ), true );
            ImGui::TextUnformatted( fp3d_ui::text( "Map Range", "地图范围" ) );
            ImGui::SetNextItemWidth( -1 );
            const char *ranges[] = {
                fp3d_ui::text( "Nearby 17×17", "附近 17×17" ),
                fp3d_ui::text( "Local 25×25", "周边 25×25" ),
                fp3d_ui::text( "Distant 37×37", "远处 37×37" ),
                fp3d_ui::text( "Wide 65×65", "全景 65×65" ),
                fp3d_ui::text( "Free pan", "自由拖拽" )
            };
            constexpr int free_zoom = fp3d_map::radii.size();
            int zoom = map_camera.enabled ? free_zoom : fp3d_map::range_index( map_radius );
            const auto camera_offset = tripoint_rel_omt( static_cast<int>( std::round( map_camera.x ) ),
                                       static_cast<int>( std::round( map_camera.y ) ), 0 );
            if( ImGui::Combo( "##地图范围", &zoom, ranges, IM_ARRAYSIZE( ranges ) ) ) {
                map_center += camera_offset;
                map_camera = {};
                map_camera.enabled = zoom == free_zoom;
                if( !map_camera.enabled ) {
                    map_radius = fp3d_map::radii[zoom];
                }
                map_loaded = false;
            }
            if( const auto chassis = live_driver_id() ) {
                map_driving_speed( chassis );
            }
            if( yellow_button( fp3d_ui::text( "Center on Player", "回到玩家" ) ) ) {
                map_center = peer ? peer->player : you.pos_abs_omt();
                map_camera.x = map_camera.y = 0;
                map_selection = map_center;
                map_loaded = false;
            }
            const auto pan = [&]( int x, int y, int z ) {
                map_center += camera_offset + tripoint_rel_omt( x, y, z );
                map_camera.x = map_camera.y = 0;
                map_selection = map_center;
                map_loaded = false;
            };
            if( yellow_small_button( fp3d_ui::text( "North", "北" ) ) ) {
                pan( 0, -map_radius, 0 );
            }
            if( yellow_small_button( fp3d_ui::text( "West", "西" ) ) ) {
                pan( -map_radius, 0, 0 );
            }
            ImGui::SameLine();
            if( yellow_small_button( fp3d_ui::text( "East", "东" ) ) ) {
                pan( map_radius, 0, 0 );
            }
            if( yellow_small_button( fp3d_ui::text( "South", "南" ) ) ) {
                pan( 0, map_radius, 0 );
            }
            if( yellow_small_button( fp3d_ui::text( "Up a Level", "上层" ) ) ) {
                pan( 0, 0, 1 );
            }
            ImGui::SameLine();
            if( yellow_small_button( fp3d_ui::text( "Down a Level", "下层" ) ) ) {
                pan( 0, 0, -1 );
            }
            ImGui::Checkbox( fp3d_ui::text( "Show Route", "显示路线" ), &show_map_route );
            ImGui::Separator();
            ImGui::TextUnformatted( fp3d_ui::text( "Markers in Range", "此范围的标记" ) );
            int notes = 0;
            for( size_t i = 0; i < map_view.cells.size(); ++i ) {
                const auto &row = map_view.cells[i];
                if( row.note.empty() ) {
                    continue;
                }
                ++notes;
                ImGui::PushID( static_cast<int>( i ) );
                if( ImGui::Selectable( "##note", map_selection && row.position == *map_selection ) ) {
                    map_selection = row.position;
                }
                const ImVec2 note_min = ImGui::GetItemRectMin();
                const ImVec2 note_max = ImGui::GetItemRectMax();
                const ImVec4 note_clip( note_min.x, note_min.y, note_max.x, note_max.y );
                const auto marker_tint = fp3d_map::marker_color( row.note_text );
                ImGui::GetWindowDrawList()->AddText( note_min,
                        IM_COL32( marker_tint.red, marker_tint.green, marker_tint.blue, 255 ),
                        fp3d_map::marker_symbol( row.note_text ).c_str() );
                ImGui::GetWindowDrawList()->AddText( ImGui::GetFont(), ImGui::GetFontSize(),
                        ImVec2( note_min.x + 19 * scale, note_min.y ),
                        ImGui::GetColorU32( ImGuiCol_Text ), row.note.c_str(), nullptr, 0, &note_clip );
                if( ImGui::IsItemHovered() ) {
                    ImGui::BeginTooltip();
                    ImGui::PushTextWrapPos( 300 * scale );
                    ImGui::TextUnformatted( row.note.c_str() );
                    ImGui::PopTextWrapPos();
                    ImGui::EndTooltip();
                }
                ImGui::PopID();
            }
            if( notes == 0 ) {
                ImGui::TextDisabled( fp3d_ui::text( "No markers", "没有标记" ) );
            }
            if( compact ) {
                ImGui::Separator();
                map_details();
            }
            ImGui::EndChild();
            ImGui::SameLine();
            const float canvas_width = compact ? 0 : ImGui::GetContentRegionAvail().x - side - 8;
            ImGui::BeginChild( fp3d_ui::text( "Map View", "地图画布" ), ImVec2( canvas_width, height ), true,
                               ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse );
            const bool free_pan = map_camera.enabled;
            ImGui::Text( free_pan ?
                         fp3d_ui::text( "Level %d  ·  Drag to pan  ·  Scroll to zoom", "层 %d  ·  左键拖拽  ·  滚轮缩放" ) :
                         fp3d_ui::text( "North Up / Level %d  ·  Scroll to zoom", "北在上方 / 层 %d  ·  滚轮缩放" ),
                         map_view.center.z() );
            const auto available = ImGui::GetContentRegionAvail();
            const float edge = std::max( 1.f, std::min( available.x, available.y ) );
            const ImVec2 canvas( free_pan ? std::max( 1.f, available.x ) : edge,
                                 free_pan ? std::max( 1.f, available.y ) : edge );
            ImVec2 top = ImGui::GetCursorScreenPos();
            top.x += std::max( 0.f, ( available.x - canvas.x ) * .5f );
            ImGui::SetCursorScreenPos( top );
            const bool clicked = ImGui::InvisibleButton( "##map_cells", canvas );
            if( free_pan ) {
                if( fp3d_map::drag_canvas( map_camera, map_center, map_radius, canvas, 4 * scale ) ||
                    !map_loaded ) {
                    refresh_map();
                }
            } else if( fp3d_map::zoom_canvas( map_radius ) ) {
                map_loaded = false;
            }
            const int diameter = map_view.radius * 2 + 1;
            const float tile = free_pan ? map_camera.tile : edge / diameter;
            const float extent = tile * diameter;
            const ImVec2 origin = free_pan ? fp3d_map::image_origin( map_camera, top, canvas,
                                  map_view.radius ) : top;
            if( !free_pan && ImGui::IsItemActivated() ) {
                map_drag_start = ImGui::GetIO().MousePos;
                map_drag_anchor = map_center;
            }
            if( !free_pan && ImGui::IsItemActive() && ImGui::IsMouseDragging( ImGuiMouseButton_Left, 4 * scale ) ) {
                const ImVec2 mouse = ImGui::GetIO().MousePos;
                const int dx = static_cast<int>( std::lround( ( mouse.x - map_drag_start.x ) / tile ) );
                const int dy = static_cast<int>( std::lround( ( mouse.y - map_drag_start.y ) / tile ) );
                const tripoint_abs_omt shifted = map_drag_anchor + tripoint_rel_omt( -dx, -dy, 0 );
                if( shifted != map_center ) {
                    map_center = shifted;
                    map_loaded = false;
                }
            }
            if( ImGui::IsItemHovered() ) {
                const auto mouse = ImGui::GetIO().MousePos;
                const int x = std::clamp( static_cast<int>( ( mouse.x - origin.x ) / tile ), 0, diameter - 1 );
                const int y = std::clamp( static_cast<int>( ( mouse.y - origin.y ) / tile ), 0, diameter - 1 );
                const auto &row = map_view.cells[y * diameter + x];
                if( free_pan ? clicked && ImGui::GetIO().MouseDragMaxDistanceSqr[0] < 16 * scale * scale :
                    ImGui::IsItemClicked( ImGuiMouseButton_Left ) ) {
                    map_selection = row.position;
                }
                if( ImGui::IsItemClicked( ImGuiMouseButton_Right ) ) {
                    map_selection = row.position;
                    map_context_position = row.position;
                    ImGui::OpenPopup( fp3d_ui::text( "Map Tile Actions", "地图单格操作" ) );
                }
                if( !ImGui::IsMouseDragging( ImGuiMouseButton_Left, 4 * scale ) ) {
                    ImGui::BeginTooltip();
                    ImGui::PushTextWrapPos( 300 * scale );
                    ImGui::TextUnformatted( row.name.c_str() );
                    ImGui::Text( fp3d_ui::text( "%d, %d / Level %d", "%d, %d / 层 %d" ), row.position.x(), row.position.y(), row.position.z() );
                    if( !row.vehicles.empty() ) {
                        ImGui::TextWrapped( fp3d_ui::text( "Vehicles: %s", "标记载具：%s" ), row.vehicles.c_str() );
                    }
                    if( !row.note.empty() ) {
                        ImGui::TextWrapped( "%s", row.note.c_str() );
                    }
                    ImGui::PopTextWrapPos();
                    ImGui::EndTooltip();
                }
            }
            bool open_marker_popup = false;
            if( ImGui::BeginPopup( fp3d_ui::text( "Map Tile Actions", "地图单格操作" ) ) ) {
                if( map_context_position ) {
                    const auto found = std::find_if( map_view.cells.begin(), map_view.cells.end(),
                    [&]( const fp3d_map::cell &entry ) {
                        return entry.position == *map_context_position;
                    } );
                    if( found != map_view.cells.end() ) {
                        ImGui::Text( fp3d_ui::text( "%d, %d / Level %d", "%d, %d / 层 %d" ), found->position.x(), found->position.y(),
                                     found->position.z() );
                        ImGui::Separator();
                        const auto chassis_id = live_driver_id();
                        const bool can_travel = found->known &&
                            found->position.z() == map_view.player.z() &&
                            found->position != map_view.player &&
                            !( ( peer ? peer->aboard : live_world && you.in_vehicle ) && !chassis_id );
                        if( ImGui::MenuItem( chassis_id ? fp3d_ui::text( "Drive Here", "驾车前往此处" ) :
                                            fp3d_ui::text( "Move Here…", "移动到此处…" ), nullptr, false, can_travel ) ) {
                            pending_travel = map_travel{ found->position, chassis_id };
                        }
                        if( ImGui::MenuItem( found->note_text.empty() ? fp3d_ui::text( "Add X Marker…", "添加 X 标记…" ) :
                                             fp3d_ui::text( "Edit X Marker…", "编辑 X 标记…" ), nullptr, false, found->editable ) ) {
                            map_selection = found->position;
                            note_edit_position = found->position;
                            note_draft = found->note;
                            note_color_choice = fp3d_map::marker_color_index( found->note_text );
                            note_status.clear();
                            open_marker_popup = true;
                        }
                    }
                }
                ImGui::EndPopup();
            }
            if( open_marker_popup ) {
                ImGui::OpenPopup( fp3d_ui::text( "Edit X Map Marker", "编辑 X 地图标记" ) );
            }
            if( ImGui::BeginPopupModal( fp3d_ui::text( "Edit X Map Marker", "编辑 X 地图标记" ), nullptr, ImGuiWindowFlags_AlwaysAutoResize ) ) {
                ImGui::TextUnformatted( fp3d_ui::text( "Marker Note", "标记说明" ) );
                ImGui::SetNextItemWidth( 290 * scale );
                ImGui::InputText( "##弹窗标记内容", &note_draft );
                if( ImGui::BeginCombo( fp3d_ui::text( "Marker Color", "标记颜色" ), fp3d_map::marker_color_name( note_color_choice ) ) ) {
                    for( int i = 0; i < fp3d_map::marker_palette_size; ++i ) {
                        if( ImGui::Selectable( fp3d_map::marker_color_name( i ), note_color_choice == i ) ) {
                            note_color_choice = i;
                        }
                    }
                    ImGui::EndCombo();
                }
                ImGui::BeginDisabled( note_draft.empty() || !map_context_position );
                if( yellow_button( fp3d_ui::text( "Save X Marker", "保存 X 标记" ) ) && map_context_position ) {
                    pending_note = std::make_pair( *map_context_position,
                                      fp3d_map::format_marker( note_draft, note_color_choice ) );
                    ImGui::CloseCurrentPopup();
                }
                ImGui::EndDisabled();
                ImGui::SameLine();
                if( yellow_button( fp3d_ui::text( "Cancel", "取消" ) ) ) {
                    ImGui::CloseCurrentPopup();
                }
                ImGui::EndPopup();
            }
            auto *draw = ImGui::GetWindowDrawList();
            draw->PushClipRect( top, ImVec2( top.x + canvas.x, top.y + canvas.y ), true );
            if( overmap_image ) {
                draw->AddImage( ( ImTextureID )( intptr_t )overmap_image.get(), origin,
                                ImVec2( origin.x + extent, origin.y + extent ) );
            }
            for( size_t i = 0; i < map_view.cells.size(); ++i ) {
                const auto &row = map_view.cells[i];
                const ImVec2 start( origin.x + ( i % diameter ) * tile, origin.y + ( i / diameter ) * tile );
                const ImVec2 end( start.x + tile, start.y + tile );
                const ImVec2 middle( start.x + tile * .5f, start.y + tile * .5f );
                const auto &pair = cata_cursesport::colorpairs[row.color.to_color_pair_index()];
                const auto &rgb = windowsPalette[static_cast<int>( pair.FG ) + ( row.color.is_bold() ? 8 : 0 )];
                const ImVec4 foreground( rgb.r / 255.0f, rgb.g / 255.0f, rgb.b / 255.0f, 1 );
                if( !overmap_image ) {
                    draw->AddRectFilled( start, end, row.known ? ImGui::ColorConvertFloat4ToU32(
                                         ImVec4( foreground.x * .3f, foreground.y * .3f, foreground.z * .3f, 1 ) ) :
                                     palette::panel );
                    if( !row.symbol.empty() && tile >= ImGui::GetFontSize() * .8f &&
                        ImGui::GetFont()->FindGlyphNoFallback( static_cast<ImWchar>( UTF8_getch( row.symbol ) ) ) ) {
                        const auto size = ImGui::CalcTextSize( row.symbol.c_str() );
                        draw->AddText( ImVec2( middle.x - size.x * .5f, middle.y - size.y * .5f ),
                                       ImGui::ColorConvertFloat4ToU32( foreground ), row.symbol.c_str() );
                    }
                }
                const auto sight = sightings.find( row.position );
                if( row.known && sight != sightings.end() && row.note_text.empty() ) {
                    // Native overmap symbols, drawn over either tiles or text.
                    const bool npc_here = sight->second & fp3d_map::person;
                    if( npc_here || uistate.overmap_show_hordes ) {
                        const char *symbol = npc_here ? "@" : ( sight->second & fp3d_map::large_horde ) ? "Z" : "z";
                        const float font = std::min( ImGui::GetFontSize(), tile );
                        const auto size = ImGui::GetFont()->CalcTextSizeA( font, tile * 2.0f, 0.0f, symbol );
                        const ImVec2 pos( middle.x - size.x * .5f, middle.y - size.y * .5f );
                        draw->AddRectFilled( pos, ImVec2( pos.x + size.x, pos.y + size.y ), palette::background );
                        draw->AddText( ImGui::GetFont(), font, pos, npc_here ? palette::text :
                                       IM_COL32( 120, 220, 126, 255 ), symbol );
                    }
                }
                if( show_map_route && row.route ) {
                    draw->AddRectFilled( ImVec2( middle.x - 2, middle.y - 2 ),
                                         ImVec2( middle.x + 2, middle.y + 2 ), palette::accent );
                }
                if( !row.note_text.empty() ) {
                    const auto tint = fp3d_map::marker_color( row.note_text );
                    const ImU32 color = IM_COL32( tint.red, tint.green, tint.blue, 255 );
                    const float arm = std::max( 2.0f, std::min( 10.0f * scale, tile * .31f ) );
                    const auto glyph = fp3d_map::marker_symbol( row.note_text );
                    if( glyph == "X" || tile < 8 * scale ) {
                        const ImVec2 a( middle.x - arm, middle.y - arm );
                        const ImVec2 b( middle.x + arm, middle.y + arm );
                        const ImVec2 c( middle.x - arm, middle.y + arm );
                        const ImVec2 d( middle.x + arm, middle.y - arm );
                        draw->AddLine( a, b, palette::background, 4.0f * scale );
                        draw->AddLine( c, d, palette::background, 4.0f * scale );
                        draw->AddLine( a, b, color, 2.4f * scale );
                        draw->AddLine( c, d, color, 2.4f * scale );
                    } else {
                        const float size = std::min( tile, ImGui::GetFontSize() );
                        const float width = ImGui::CalcTextSize( glyph.c_str() ).x * size / ImGui::GetFontSize();
                        const ImVec2 at( middle.x - width * .5f, middle.y - size * .5f );
                        draw->AddRectFilled( at, ImVec2( at.x + width, at.y + size ), palette::background );
                        draw->AddText( ImGui::GetFont(), size, at, color, glyph.c_str() );
                    }
                }
                if( !row.vehicles.empty() ) {
                    const float h = std::min( 19.f * scale, tile * ( row.note_text.empty() ? .85f : .5f ) );
                    const ImVec2 pos( end.x - h * .78f, start.y + 1 );
                    draw->AddRectFilled( pos, ImVec2( end.x, pos.y + h ), palette::background );
                    draw->AddText( ImGui::GetFont(), h, pos, IM_COL32( 85, 235, 255, 255 ), "V" );
                }
                if( row.objective || row.position == map_view.player ||
                    ( map_selection && row.position == *map_selection ) ) {
                    draw->AddRect( start, end, row.objective ? palette::warning :
                                   row.position == map_view.player ? palette::accent :
                                   palette::text, 0, 0, 2 );
                }
            }
            for( const auto &city : map_view.cities ) {
                const auto size = ImGui::CalcTextSize( city.name.c_str() );
                const ImVec2 pos( origin.x + ( city.position.x() - map_view.center.x() +
                                              map_view.radius + .5f ) * tile - size.x * .5f,
                                  origin.y + ( city.position.y() - map_view.center.y() +
                                              map_view.radius + .5f ) * tile - size.y * .5f );
                draw->AddRectFilled( pos, ImVec2( pos.x + size.x, pos.y + size.y ),
                                     surface_color( palette::background ) );
                draw->AddText( pos, palette::heading, city.name.c_str() );
            }
            draw->PopClipRect();
            ImGui::EndChild();
            if( !compact ) {
                ImGui::SameLine();
                ImGui::BeginChild( fp3d_ui::text( "Map Objectives", "地图目标" ), ImVec2( 0, height ), true );
                map_details();
                ImGui::EndChild();
            }
            if( peer ) {
                if( pending_travel ) {
                    peer->destination = pending_travel->destination;
                    pending_travel.reset();
                }
                peer->map_center = map_center;
                peer->map_selection = map_selection;
                peer->map_radius = map_radius;
                peer->map_camera = map_camera;
                if( pending_note ) {
                    peer->note( pending_note->first, pending_note->second );
                    pending_note.reset();
                }
            }
        }
        void peer_construction_details( int project ) {
            if( peer->build_project != project ) {
                peer->build_request( project );
                ImGui::TextUnformatted( fp3d_ui::text( "Checking build sites...", "正在核对建造位置…" ) );
                return;
            }
            if( shown_build_offer != peer->build_offer ) {
                shown_build_offer = peer->build_offer;
                selected_build_site = -1;
                build_decision = {};
            }
            if( outlined_yellow_button( fp3d_ui::text( "Refresh build sites", "刷新建造位置" ), scale ) ) {
                peer->build_project = -1;
                peer->build_request( project );
                return;
            }
            if( peer->build_sites.empty() ) {
                ImGui::TextWrapped( "%s", fp3d_ui::text( "No eligible adjacent site. Check location, light, skills, and supplies.",
                                    "相邻位置均不可建造，请检查地形、光照、技能及材料。" ) );
            }
            for( size_t i = 0; i < peer->build_sites.size(); ++i ) {
                const auto &site = peer->build_sites[i];
                const std::string label = site.label + ( site.progress >= 0 ?
                        " (" + std::to_string( site.progress / 100000 ) + "%)" : "" );
                ImGui::PushID( static_cast<int>( i ) );
                if( ImGui::Selectable( label.c_str(), selected_build_site == static_cast<int>( i ) ) ) {
                    selected_build_site = static_cast<int>( i );
                    build_decision = {};
                    build_decision.choices.resize( site.labels.size(), 0 );
                }
                ImGui::PopID();
            }
            if( selected_build_site >= 0 && static_cast<size_t>( selected_build_site ) < peer->build_sites.size() ) {
                const auto &site = peer->build_sites[selected_build_site];
                for( size_t j = 0; j < site.labels.size(); ++j ) {
                    const auto &choices = site.labels[j];
                    int &choice = build_decision.choices[j];
                    ImGui::PushID( static_cast<int>( j ) );
                    if( choices.size() == 1 ) {
                        ImGui::TextWrapped( "%s", choices.front().c_str() );
                    } else if( ImGui::BeginCombo( "##construction_supply", choices[choice].c_str() ) ) {
                        for( size_t k = 0; k < choices.size(); ++k ) {
                            ImGui::PushID( static_cast<int>( k ) );
                            if( ImGui::Selectable( choices[k].c_str(), choice == static_cast<int>( k ) ) ) {
                                choice = static_cast<int>( k );
                            }
                            ImGui::PopID();
                        }
                        ImGui::EndCombo();
                    }
                    ImGui::PopID();
                }
                if( site.name_vehicle ) {
                    ImGui::InputText( fp3d_ui::text( "New vehicle name", "新载具名称" ), &build_decision.vehicle_name );
                }
                if( site.facing ) {
                    ImGui::SliderInt( fp3d_ui::text( "Light angle clockwise from east", "灯光角度（自东顺时针）" ),
                                      &build_decision.degrees, 0, 359 );
                }
                if( site.rotate ) {
                    ImGui::SliderInt( fp3d_ui::text( "Furniture rotation (quarter turns)", "家具旋转（四分之一圈）" ),
                                      &build_decision.quarter_turns, 0, 3 );
                }
                if( site.wiring ) {
                    ImGui::Checkbox( fp3d_ui::text( "Include nearby wiring", "同时显示附近线路" ), &build_decision.include_wiring );
                }
                if( !site.warning.empty() ) {
                    ImGui::TextWrapped( "%s", site.warning.c_str() );
                    ImGui::Checkbox( fp3d_ui::text( "Accept these consequences", "确认并接受后果" ), &build_decision.confirmed );
                }
                ImGui::BeginDisabled( !site.warning.empty() && !build_decision.confirmed );
                if( yellow_button( site.progress >= 0 ? fp3d_ui::text( "Resume at this site", "在此续建" ) :
                                   fp3d_ui::text( "Build at this site", "在此建造" ) ) ) {
                    peer->build_request( project, selected_build_site, build_decision );
                }
                ImGui::EndDisabled();
            }
            ImGui::Separator();
            if( peer->build_requirements.empty() ) {
                draw_requirement_rows( { { peer->build_details, {} } } );
            } else {
                draw_requirement_rows( peer->build_requirements );
            }
        }
        void construction() {
            palette::title( fp3d_ui::text( "Construction", "建造" ) );
            if( peer_build_jump && outlined_yellow_button( fp3d_ui::text( "Show all projects", "显示全部工程" ), scale ) ) {
                peer_build_jump = false;
            }
            if( peer && !peer->build_catalogue_ready ) {
                peer->build_request( -1 );
                ImGui::TextUnformatted( fp3d_ui::text( "Loading construction projects...", "正在加载建造项目…" ) );
                return;
            }
            if( !projects_loaded ) {
                const auto previous = selected_project < projects.size() ? projects[selected_project].id :
                                      construction_group_str_id();
                projects = peer ? peer->build_catalogue : fp3d_construction::catalogue();
                const auto found = std::find_if( projects.begin(), projects.end(), [&]( const auto &entry ) {
                    return entry.id == previous;
                } );
                selected_project = found != projects.end() ? static_cast<size_t>( found - projects.begin() ) : 0;
                project_details = peer || projects.empty() ? std::vector<fp3d_crafting::detail_row>() :
                                  fp3d_construction::details_with_icons( projects[selected_project].id, you );
                projects_loaded = true;
            }
            const float height = std::max( 100.0f, ImGui::GetContentRegionAvail().y - 85 * scale );
            const float width = ImGui::GetContentRegionAvail().x;
            const bool category_sidebar = width >= 1100 * scale;
            const float category_width = category_sidebar ? std::clamp( width * .16f, 130 * scale,
                                         190 * scale ) : 0;
            const float remaining = width - ( category_sidebar ? category_width +
                                             ImGui::GetStyle().ItemSpacing.x : 0 );
            const auto category_options = [&]() {
                if( ImGui::Selectable( fp3d_ui::text( "All", "全部" ), project_category.empty() ) ) {
                    project_category.clear();
                }
                std::set<std::string> categories;
                for( const auto &entry : projects ) {
                    categories.insert( entry.category );
                }
                for( const auto &category : categories ) {
                    if( ImGui::Selectable( category.c_str(), project_category == category ) ) {
                        project_category = category;
                    }
                    if( ImGui::IsItemHovered() ) {
                        ImGui::SetTooltip( "%s", category.c_str() );
                    }
                }
            };
            if( category_sidebar ) {
                ImGui::BeginChild( fp3d_ui::text( "Construction Categories", "建造分类" ), ImVec2( category_width, height ), true );
                ImGui::TextUnformatted( fp3d_ui::text( "Construction Categories", "建造分类" ) );
                ImGui::Separator();
                category_options();
                ImGui::EndChild();
                ImGui::SameLine();
            }
            ImGui::BeginChild( fp3d_ui::text( "Construction Projects", "建造项目" ), ImVec2( remaining * .46f, height ), true );
            ImGui::SetNextItemWidth( -1 );
            ImGui::InputTextWithHint( "##建造搜索", fp3d_ui::text( "Search construction projects", "搜索建造项目" ), &project_search );
            if( !category_sidebar ) {
                ImGui::SetNextItemWidth( -1 );
                if( ImGui::BeginCombo( "##建造分类",
                                      project_category.empty() ? fp3d_ui::text( "All", "全部" ) : project_category.c_str() ) ) {
                    category_options();
                    ImGui::EndCombo();
                }
                if( ImGui::IsItemHovered() ) {
                    ImGui::SetTooltip( fp3d_ui::text( "Construction Categories", "建造分类" ) );
                }
            }
            bool selected_visible = false;
            std::optional<size_t> first;
            for( size_t i = 0; i < projects.size(); ++i ) {
                const auto &entry = projects[i];
                const bool matches = peer_build_jump ?
                                     entry.id.str() == "dig_a_pit" || entry.id.str() == "dig_a_shallow_pit" :
                                     lcmatch( entry.name, project_search ) &&
                                     ( project_category.empty() || entry.category == project_category );
                if( !matches ) {
                    continue;
                }
                if( !first ) {
                    first = i;
                }
                ImGui::PushID( static_cast<int>( i ) );
                const float icon_size = detail_icon_size();
                const float row_height = std::max( icon_size, ImGui::GetTextLineHeight() );
                if( ImGui::Selectable( "##construction_project", selected_project == i, 0,
                                       ImVec2( 0, row_height ) ) ) {
                    selected_project = i;
                    if( !peer ) {
                        project_details = fp3d_construction::details_with_icons( entry.id, you );
                    }
                }
                if( ImGui::IsItemVisible() ) {
                    const ImVec2 start = ImGui::GetItemRectMin();
                    const ImVec2 end = ImGui::GetItemRectMax();
                    auto *draw = ImGui::GetWindowDrawList();
                    const float spacing_y = ImGui::GetStyle().ItemSpacing.y;
                    const float y = start.y + static_cast<int>( spacing_y * .5f );
                    const float x = ImGui::GetCursorScreenPos().x;
                    draw->PushClipRect( start, end, true );
                    if( SDL_Texture *icon = construction_icon( entry ) ) {
                        draw->AddImage( reinterpret_cast<ImTextureID>( icon ), ImVec2( x, y ),
                                        ImVec2( x + icon_size, y + icon_size ) );
                    }
                    draw->AddText( ImVec2( x + icon_size + 5.f * scale,
                                           y + ( row_height - ImGui::GetTextLineHeight() ) * .5f ),
                                   ImGui::GetColorU32( ImGuiCol_Text ), entry.name.c_str() );
                    draw->PopClipRect();
                }
                selected_visible = selected_visible || selected_project == i;
                if( ImGui::IsItemHovered() ) {
                    ImGui::SetTooltip( "%s", entry.name.c_str() );
                }
                ImGui::PopID();
            }
            if( !selected_visible && first ) {
                selected_project = *first;
                if( !peer ) {
                    project_details = fp3d_construction::details_with_icons( projects[*first].id, you );
                }
            }
            if( !first ) {
                ImGui::TextUnformatted( fp3d_ui::text( "No matching construction projects.", "没有匹配的建造项目。" ) );
            }
            ImGui::EndChild();
            ImGui::SameLine();
            ImGui::BeginChild( fp3d_ui::text( "Construction Details", "建造说明" ), ImVec2( 0, height ), true );
            if( first ) {
                const auto &entry = projects[selected_project];
                draw_title_with_icon( entry.name + " / " + entry.category, construction_icon( entry ) );
                ImGui::TextWrapped( fp3d_ui::text( "Uses the base game's location, material, skill, lighting, and faction checks.", "位置、材料、技能、光照及所属势力沿用原版检查。" ) );
                if( peer ) {
                    peer_construction_details( static_cast<int>( selected_project ) );
                } else {
                if( yellow_button( live_world ?
                                   fp3d_ui::text( "Choose a Site to Build or Resume", "选择位置建造或续建" ) :
                                   fp3d_ui::text( "Choose a Location and Preview", "选择位置并预览" ) ) ) {
                    fp3d_inventory::operation request;
                    request.kind = fp3d_inventory::operation_kind::native;
                    request.native_action = ACTION_CONSTRUCT;
                    request.construction_group = entry.id;
                    result = std::move( request );
                    is_open = false;
                }
                ImGui::Separator();
                draw_requirement_rows( project_details );
                }
            }
            ImGui::EndChild();
            if( !live_world ) {
                compatible( ACTION_CONSTRUCT, fp3d_ui::text( "Full Construction Menu (Classic)", "完整建造菜单（原版兼容）" ) );
            }
        }
        void journal_page( bool people ) {
            palette::title( people ? fp3d_ui::text( "Companions", "队友" ) : fp3d_ui::text( "Missions", "任务" ) );
            if( !journal_loaded ) {
                journal = peer ? peer->journal : fp3d_journal::capture( you, get_map() );
                if( peer ) {
                    selected_person = peer->selected_person;
                }
                journal_loaded = true;
            }
            const float height = ImGui::GetContentRegionAvail().y - 85 * scale;
            if( people ) {
                const float width = ImGui::GetContentRegionAvail().x;
                const bool compact = width < 1250 * scale;
                ImGui::BeginChild( fp3d_ui::text( "Visible Characters", "可见人物" ), ImVec2( width * .29f, height ), true );
                ImGui::SetNextItemWidth( -1 );
                ImGui::InputTextWithHint( "##人物搜索", fp3d_ui::text( "Search visible characters", "搜索可见人物" ), &people_search );
                if( yellow_button( fp3d_ui::text( "Refresh Character List", "刷新人物列表" ) ) ) {
                    if( peer ) {
                        peer->pending = "open";
                    } else {
                        journal_loaded = false;
                    }
                }
                std::vector<const fp3d_journal::person_entry *> filtered;
                const fp3d_journal::person_entry *person = nullptr;
                const auto &companions = peer ? peer->journal.people : journal.people;
                for( const auto &entry : companions ) {
                    if( !lcmatch( entry.name, people_search ) ) {
                        continue;
                    }
                    filtered.push_back( &entry );
                    if( entry.id == selected_person ) {
                        person = &entry;
                    }
                }
                if( !person && !filtered.empty() ) {
                    person = filtered.front();
                    selected_person = person->id;
                }
                for( const auto *entry : filtered ) {
                    ImGui::PushID( entry->id );
                    if( ImGui::Selectable( entry->name.c_str(), selected_person == entry->id ) ) {
                        selected_person = entry->id;
                        person = entry;
                    }
                    if( ImGui::IsItemHovered() ) {
                        ImGui::SetTooltip( "%s", entry->name.c_str() );
                    }
                    ImGui::TextDisabled( fp3d_ui::text( "%d tiles / %s", "%d 格 / %s" ), entry->distance,
                                         entry->following ? fp3d_ui::text( "Following", "正在跟随" ) : entry->ally ? fp3d_ui::text( "Companions", "队友" ) : fp3d_ui::text( "Not in Party", "尚未入队" ) );
                    ImGui::PopID();
                }
                if( peer ) {
                    peer->selected_person = selected_person;
                }
                if( filtered.empty() ) {
                    ImGui::TextWrapped( fp3d_ui::text( "No matching visible characters on this level.", "没有匹配的当前同层可见人物。" ) );
                }
                ImGui::EndChild();
                const auto send_order = [&]( const fp3d_journal::person_entry *target, npc_orders::kind order ) {
                    if( peer ) {
                        peer->order( target ? target->id : 0, order );
                        return;
                    }
                    fp3d_inventory::operation request;
                    request.kind = target ? fp3d_inventory::operation_kind::follower_order :
                                   fp3d_inventory::operation_kind::squad_order;
                    if( target ) {
                        request.talking_npc_id = target->id;
                        request.destination_tile = target->position;
                    }
                    request.follower_command = order;
                    result = std::move( request );
                };
                const auto actions = [&]() {
                    if( live_world || peer ) {
                        for( const auto order : { npc_orders::kind::guard, npc_orders::kind::follow } ) {
                            const bool guard = order == npc_orders::kind::guard;
                            const bool eligible = std::any_of( companions.begin(), companions.end(),
                            [guard]( const auto & entry ) {
                                return entry.ally && ( guard ? entry.can_guard : entry.can_follow );
                            } );
                            ImGui::BeginDisabled( !eligible );
                            if( yellow_button( guard ? fp3d_ui::text( "Squad: Guard Here", "队伍原地守卫" ) :
                                               fp3d_ui::text( "Squad: Follow Me", "队伍继续跟随" ) ) ) {
                                send_order( nullptr, order );
                            }
                            ImGui::EndDisabled();
                        }
                        ImGui::Separator();
                    }
                    ImGui::TextUnformatted( fp3d_ui::text( "Character Actions", "人物操作" ) );
                    if( !person ) {
                        ImGui::TextDisabled( fp3d_ui::text( "Select a character on the left.", "先从左侧选择人物" ) );
                        return;
                    }
                    const bool talk_in_reach = peer ? person->can_talk : live_world ?
                                               fp3d_journal::realtime_dialogue_target( you, here, person->id ) != nullptr :
                                               fp3d_journal::dialogue_target( you, here, person->id, person->position ).has_value();
                    ImGui::BeginDisabled( person->speaking || !talk_in_reach );
                    if( yellow_button( fp3d_ui::text( "Talk to This Character…", "与此人物交谈…" ) ) ) {
                        if( peer ) {
                            peer->pending = fp3d_multiplayer::dialogue_request( peer->revision, 0, "start", -1,
                                            person->id );
                        } else if( live_world || fp3d_journal::dialogue_target( you, here, person->id, person->position ) ) {
                            fp3d_inventory::operation request;
                            request.kind = fp3d_inventory::operation_kind::native;
                            request.native_action = ACTION_CHAT;
                            request.talking_npc_id = person->id;
                            request.destination_tile = person->position;
                            result = std::move( request );
                            is_open = live_world;
                        } else {
                            action_message = fp3d_ui::text( "This character moved or can't talk right now. Refresh the Companions tab.", "此人物已移动或当前无法交谈，请刷新队友页。" );
                            journal_loaded = false;
                        }
                    }
                    ImGui::EndDisabled();
                    if( peer && talk_in_reach && !person->speaking && peer->lessons.count( person->id ) ) {
                        const auto &subjects = peer->lessons.at( person->id );
                        for( const bool teach : { false, true } ) {
                            if( std::none_of( subjects.begin(), subjects.end(), [teach]( const auto &offer ) {
                                return offer.second == teach;
                            } ) ) {
                                continue;
                            }
                            const char *label = teach ? fp3d_ui::text( "Teach teammate", "教给队友" ) :
                                                fp3d_ui::text( "Learn from teammate", "向队友学习" );
                            ImGui::PushID( label );
                            if( ImGui::BeginCombo( "##skill", label ) ) {
                                if( ImGui::IsWindowAppearing() ) {
                                    lesson_students.clear();
                                }
                                if( teach ) {
                                    bool header = false;
                                    for( const auto &other : companions ) {
                                        const auto offered = peer->lessons.find( other.id );
                                        if( other.id == person->id || other.speaking ||
                                            offered == peer->lessons.end() ||
                                            std::none_of( subjects.begin(), subjects.end(), [&]( const auto &entry ) {
                                            return entry.second && offered->second.count( entry.first ) &&
                                                   offered->second.at( entry.first );
                                        } ) ) {
                                            continue;
                                        }
                                        if( !header ) {
                                            ImGui::TextDisabled( "%s", fp3d_ui::text( "Additional students", "一同听课" ) );
                                            header = true;
                                        }
                                        bool joined = lesson_students.count( other.id ) != 0;
                                        ImGui::PushID( other.id );
                                        if( ImGui::Checkbox( other.name.c_str(), &joined ) ) {
                                            if( joined ) {
                                                lesson_students.insert( other.id );
                                            } else {
                                                lesson_students.erase( other.id );
                                            }
                                        }
                                        ImGui::PopID();
                                    }
                                    if( header ) {
                                        ImGui::Separator();
                                    }
                                }
                                for( const auto &[code, teaching] : subjects ) {
                                    if( teaching != teach ) {
                                        continue;
                                    }
                                    const skill_id skill( code );
                                    const std::string name = skill.is_valid() ? skill->name() :
                                                             proficiency_id( code )->name();
                                    ImGui::PushID( code.c_str() );
                                    const bool eligible = !teach || std::all_of( lesson_students.begin(),
                                    lesson_students.end(), [&]( int id ) {
                                        const auto offer = peer->lessons.find( id );
                                        return offer != peer->lessons.end() && offer->second.count( code ) &&
                                               offer->second.at( code );
                                    } );
                                    ImGui::BeginDisabled( !eligible );
                                    if( ImGui::Selectable( name.c_str() ) ) {
                                        const std::vector<int> others( lesson_students.begin(), lesson_students.end() );
                                        peer->lesson( person->id, code, teach, teach ? others : std::vector<int>{} );
                                    }
                                    ImGui::EndDisabled();
                                    ImGui::PopID();
                                }
                                ImGui::EndCombo();
                            }
                            ImGui::PopID();
                        }
                    }
                    if( !talk_in_reach && !person->speaking ) {
                        ImGui::TextWrapped( fp3d_ui::text( "Move within sight and speaking distance.", "在同层靠近并看清对方后即可交谈。" ) );
                    }
                    for( const auto order : {
                             npc_orders::kind::guard, npc_orders::kind::follow
                         } ) {
                        ImGui::BeginDisabled( order == npc_orders::kind::guard ? !person->can_guard : !person->can_follow );
                        if( yellow_button( order == npc_orders::kind::guard ? fp3d_ui::text( "Guard Here", "原地守卫" ) : fp3d_ui::text( "Resume Following", "继续跟随" ) ) ) {
                            send_order( person, order );
                        }
                        ImGui::EndDisabled();
                    }
                    ImGui::TextWrapped( fp3d_ui::text( "Guard and follow commands use the base game's hearing, shouting, and action costs. Trade and recruitment are confirmed through dialogue.", "守卫/跟随沿用原版听力、喊话与行动消耗。交易和招募仍由原版对话确认。" ) );
                };
                ImGui::SameLine();
                ImGui::BeginChild( fp3d_ui::text( "Character Details", "人物详情" ), ImVec2( compact ? 0 : width * .43f, height ), true );
                if( person ) {
                    ImGui::TextWrapped( "%s", person->name.c_str() );
                    ImGui::Separator();
                    ImGui::TextWrapped( fp3d_ui::text( "Attitude: %s", "态度：%s" ), person->attitude.c_str() );
                    ImGui::TextWrapped( fp3d_ui::text( "Distance: %d tiles / Level: %d", "距离：%d 格 / 楼层：%d" ), person->distance, person->position.z() );
                    ImGui::TextWrapped( fp3d_ui::text( "Relationship: %s", "关系：%s" ), person->ally ? fp3d_ui::text( "Companions", "队友" ) : fp3d_ui::text( "Not in Party", "尚未入队" ) );
                    ImGui::TextWrapped( fp3d_ui::text( "Follow Status: %s", "跟随状态：%s" ), person->following ? fp3d_ui::text( "Following", "正在跟随" ) : fp3d_ui::text( "Not Following", "当前没有跟随" ) );
                    if( person->speaking ) {
                        ImGui::TextWrapped( "%s", fp3d_ui::text( "In conversation", "正在交谈" ) );
                    }
                    if( !person->work.empty() ) {
                        ImGui::TextWrapped( fp3d_ui::text( "Activity: %s", "当前活动：%s" ), person->work.c_str() );
                    }
                    if( person->at_camp ) {
                        ImGui::TextWrapped( "%s", fp3d_ui::text( "Assigned to camp", "已分配到营地" ) );
                    }
                    if( person->on_assignment ) {
                        ImGui::TextWrapped( "%s", fp3d_ui::text( "On a mission", "执行任务中" ) );
                    }
                    if( person->passenger || person->driving ) {
                        ImGui::TextWrapped( "%s", person->driving ? fp3d_ui::text( "Driving", "正在驾驶" ) :
                                            fp3d_ui::text( "Passenger", "乘车中" ) );
                    }
                    if( person->opinion ) {
                        ImGui::TextWrapped( "%s", npc_orders::opinion_text( *person->opinion ).c_str() );
                    }
                    if( !person->following_name.empty() ) {
                        ImGui::TextWrapped( fp3d_ui::text( "Following: %s", "跟随对象：%s" ), person->following_name.c_str() );
                    }
                } else {
                    ImGui::TextWrapped( fp3d_ui::text( "Only characters visible on the same level appear here.", "这里只列出角色当前可以看见的同层人物。" ) );
                }
                if( compact ) {
                    ImGui::Separator();
                    actions();
                }
                ImGui::EndChild();
                if( !compact ) {
                    ImGui::SameLine();
                    ImGui::BeginChild( fp3d_ui::text( "Companion Actions", "队友操作" ), ImVec2( 0, height ), true );
                    actions();
                    ImGui::EndChild();
                }
                compatible( ACTION_CHAT, fp3d_ui::text( "Dialogue and Companion Commands (Classic)", "对话与队友指令（原版确认）" ) );
                return;
            }
            const float width = ImGui::GetContentRegionAvail().x;
            const bool compact = width < 1250 * scale;
            ImGui::BeginChild( fp3d_ui::text( "Mission List", "任务列表" ), ImVec2( width * .29f, height ), true );
            ImGui::TextUnformatted( fp3d_ui::text( "Mission Status", "任务状态" ) );
            ImGui::SetNextItemWidth( -1 );
            ImGui::Combo( "##任务状态", &mission_state, fp3d_ui::text( "Active\0Completed\0Failed\0", "进行中\0已完成\0失败\0" ) );
            ImGui::SetNextItemWidth( -1 );
            ImGui::InputTextWithHint( "##任务搜索", fp3d_ui::text( "Search missions", "搜索任务" ), &mission_search );
            if( yellow_button( fp3d_ui::text( "Refresh Mission List", "刷新任务列表" ) ) ) {
                if( peer ) {
                    peer->pending = "open";
                } else {
                    journal_loaded = false;
                }
            }
            std::vector<const fp3d_journal::mission_entry *> filtered;
            const fp3d_journal::mission_entry *mission = nullptr;
            const auto &missions = peer ? peer->journal.missions : journal.missions;
            for( const auto &entry : missions ) {
                if( entry.state != mission_state || !lcmatch( entry.name, mission_search ) ) {
                    continue;
                }
                filtered.push_back( &entry );
                if( entry.id == selected_mission ) {
                    mission = &entry;
                }
            }
            if( !mission && !filtered.empty() ) {
                mission = filtered.front();
                selected_mission = mission->id;
            }
            for( const auto *entry : filtered ) {
                ImGui::PushID( entry->id );
                if( ImGui::Selectable( ( ( entry->tracked ? fp3d_ui::text( "[Tracked] ", "[追踪] " ) : "" ) + entry->name ).c_str(),
                                       selected_mission == entry->id ) ) {
                    selected_mission = entry->id;
                    mission = entry;
                }
                if( ImGui::IsItemHovered() ) {
                    ImGui::SetTooltip( "%s", entry->name.c_str() );
                }
                ImGui::PopID();
            }
            if( filtered.empty() ) {
                ImGui::TextUnformatted( fp3d_ui::text( "No matching missions.", "没有匹配的任务。" ) );
            }
            ImGui::EndChild();
            const auto actions = [&]() {
                palette::title( fp3d_ui::text( "Mission Actions", "任务操作" ) );
                if( !mission ) {
                    ImGui::TextWrapped( fp3d_ui::text( "Select a mission on the left.", "先从左侧选择任务。" ) );
                    return;
                }
                if( mission->tracked ) {
                    ImGui::TextWrapped( fp3d_ui::text( "This mission is tracked.", "正在追踪此任务。" ) );
                } else if( mission->state != 0 ) {
                    ImGui::TextWrapped( fp3d_ui::text( "Only active missions can be tracked.", "仅进行中的任务可以设为追踪目标。" ) );
                } else if( yellow_button( fp3d_ui::text( "Track This Mission", "追踪此任务" ) ) ) {
                    if( peer ) {
                        peer->track( mission->id );
                        return;
                    }
                    fp3d_inventory::operation request;
                    request.kind = fp3d_inventory::operation_kind::native;
                    request.native_action = ACTION_MISSIONS;
                    request.tracking_mission = mission->id;
                    result = std::move( request );
                    is_open = false;
                }
            };
            ImGui::SameLine();
            ImGui::BeginChild( fp3d_ui::text( "Mission Details", "任务详情" ), ImVec2( compact ? 0 : width * .43f, height ), true );
            if( mission ) {
                ImGui::TextWrapped( "%s", mission->name.c_str() );
                ImGui::TextWrapped( "%s", mission->destination.c_str() );
                if( !mission->deadline.empty() ) {
                    ImGui::TextWrapped( "%s", mission->deadline.c_str() );
                }
                ImGui::Separator();
                ImGui::TextWrapped( "%s", mission->description.c_str() );
            } else {
                ImGui::TextWrapped( fp3d_ui::text( "Select a mission to see its objectives, deadline, and description.", "从左侧选择任务后查看目标、期限与说明。" ) );
            }
            if( compact ) {
                ImGui::Separator();
                actions();
            }
            ImGui::EndChild();
            if( !compact ) {
                ImGui::SameLine();
                ImGui::BeginChild( fp3d_ui::text( "Mission Actions", "任务操作" ), ImVec2( 0, height ), true );
                actions();
                ImGui::EndChild();
            }
            compatible( ACTION_MISSIONS, fp3d_ui::text( "Full Mission Manager (Classic)", "完整任务管理（原版兼容）" ) );
        }
        void draw_guest_craft_choice() {
            ImGui::TextWrapped( "%s", peer->craft_prompt_title.c_str() );
            const bool waiting = !peer->pending.empty() ||
                                 std::chrono::steady_clock::now() < peer->next_craft_request;
            if( waiting ) {
                ImGui::TextDisabled( "%s", fp3d_ui::text( "Checking your selection…", "正在核对你的选择…" ) );
            }
            ImGui::BeginDisabled( waiting );
            if( outlined_yellow_button( fp3d_ui::text( "Cancel Crafting", "取消制作" ), scale ) ) {
                peer->answer_craft( -1 );
            }
            ImGui::Separator();
            ImGui::BeginChild( "craft_choice_rows", ImVec2( 0, 0 ), true );
            for( size_t i = 0; i < peer->craft_prompt_rows.size(); ++i ) {
                const auto &row = peer->craft_prompt_rows[i];
                ImGui::PushID( static_cast<int>( i ) );
                const std::string label = row.first.empty() ?
                    fp3d_ui::text( "Use these components", "使用这组材料" ) : remove_color_tags( row.first );
                if( ImGui::Selectable( label.c_str() ) ) {
                    peer->answer_craft( static_cast<int>( i ) );
                }
                if( !row.second.empty() ) {
                    draw_requirement_rows( { { row.second, {} } } );
                }
                ImGui::Separator();
                ImGui::PopID();
            }
            ImGui::EndChild();
            ImGui::EndDisabled();
        }
        void guest_workbench() {
            const auto &bench = *peer->bench;
            if( yellow_button( fp3d_ui::text( "Workbench actions", "工作台操作" ) ) ) {
                ImGui::OpenPopup( "##bench_actions" );
            }
            ImGui::SameLine();
            ImGui::TextWrapped( "%s", bench.name.c_str() );
            if( !ImGui::BeginPopup( "##bench_actions" ) ) {
                return;
            }
            ImGui::BeginDisabled( !peer->pending.empty() );
            if( ImGui::MenuItem( fp3d_ui::text( "Recraft last recipe", "重做上次配方" ),
                                 nullptr, false, bench.batch > 0 ) ) {
                peer->bench_request( false );
            }
            if( bench.batch > 0 && ImGui::IsItemHovered() ) {
                ImGui::SetTooltip( "%s × %d", bench.last->result_name().c_str(), bench.batch );
            }
            if( ImGui::BeginMenu( fp3d_ui::text( "Resume crafting or disassembly", "继续制作或拆解" ),
                                  !bench.projects.empty() ) ) {
                for( const size_t i : bench.projects ) {
                    ImGui::PushID( static_cast<int>( i ) );
                    if( ImGui::MenuItem( view.entries[i].name.c_str() ) ) {
                        peer->request( i, "bench_resume" );
                    }
                    ImGui::PopID();
                }
                ImGui::EndMenu();
            }
            if( ImGui::MenuItem( fp3d_ui::text( "Get items", "拿取物品" ) ) ) {
                remembered_page = 0;
            }
            if( bench.portable && ImGui::BeginMenu( fp3d_ui::text( "Take down", "收起工作台" ) ) ) {
                if( ImGui::MenuItem( fp3d_ui::text( "Confirm take down", "确认收起" ) ) ) {
                    peer->bench_request( true );
                }
                ImGui::EndMenu();
            }
            ImGui::EndDisabled();
            ImGui::EndPopup();
        }
        void crafting() {
            palette::title( fp3d_ui::text( "Crafting", "制作" ) );
            if( peer && peer->craft_prompt_id ) {
                draw_guest_craft_choice();
                return;
            }
            if( crafting_position ) {
                ImGui::TextWrapped( fp3d_ui::text( "Quick Crafting · %s", "简易制作 · %s" ), here.name( here.get_bub( *crafting_position ) ).c_str() );
            }
            if( peer && peer->bench ) {
                guest_workbench();
            }
            if( peer && !peer->catalogue_loaded ) {
                peer->recipe_request( recipe_id( "" ), peer->filters.batch );
                ImGui::TextDisabled( "%s", fp3d_ui::text( "Loading recipes…", "正在读取配方…" ) );
                return;
            }
            const auto is_favorite = [&]( const recipe_id &id ) {
                return peer ? peer->favorites.count( id ) != 0 : fp3d_crafting::is_favorite( id );
            };
            if( !recipes_loaded ) {
                const recipe_id previous = peer ? peer->filters.selected :
                                           selected_recipe < recipes.size() ? recipes[selected_recipe].id : recipe_id();
                if( peer ) {
                    recipe_search = peer->filters.search;
                    recipe_skill = peer->filters.skill;
                    recipe_category = peer->filters.category;
                    favorite_recipes_only = peer->filters.favorites_only;
                    craftable_only = peer->filters.craftable_only;
                    crafting_batch = peer->filters.batch;
                }
                recipes = peer ? peer->recipes : fp3d_crafting::capture( you );
                checked_batch = 0;
                filtered_by.reset();
                recipe_categories.clear();
                recipe_skills.clear();
                for( const auto &row : recipes ) {
                    recipe_categories.try_emplace( row.category, row.category_name );
                    recipe_skills.insert( row.skill );
                }
                const auto found = std::find_if( recipes.begin(), recipes.end(), [&]( const auto &entry ) {
                    return entry.id == previous;
                } );
                selected_recipe = found != recipes.end() ? static_cast<size_t>( found - recipes.begin() ) : 0;
                recipe_details = peer || recipes.empty() ? std::vector<fp3d_crafting::detail_row>() :
                                 fp3d_crafting::details_with_icons( recipes[selected_recipe].id, you, crafting_batch );
                recipes_loaded = true;
            }
            const float height = std::max( 100.0f, ImGui::GetContentRegionAvail().y - 85 * scale );
            const float width = ImGui::GetContentRegionAvail().x;
            const bool category_sidebar = width >= 1100 * scale;
            const float category_width = category_sidebar ? std::clamp( width * .16f, 130 * scale,
                                         190 * scale ) : 0;
            const float remaining = width - ( category_sidebar ? category_width +
                                             ImGui::GetStyle().ItemSpacing.x : 0 );
            const auto &categories = recipe_categories;
            const auto category_options = [&]() {
                if( ImGui::Selectable( fp3d_ui::text( "All", "全部" ), !recipe_category ) ) {
                    recipe_category.reset();
                }
                for( const auto &[id, name] : categories ) {
                    ImGui::PushID( id.str().c_str() );
                    if( ImGui::Selectable( name.c_str(), recipe_category && *recipe_category == id ) ) {
                        recipe_category = id;
                    }
                    if( ImGui::IsItemHovered() ) {
                        ImGui::SetTooltip( "%s", name.c_str() );
                    }
                    ImGui::PopID();
                }
            };
            if( category_sidebar ) {
                ImGui::BeginChild( fp3d_ui::text( "Recipe Categories", "配方分类" ), ImVec2( category_width, height ), true );
                ImGui::TextUnformatted( fp3d_ui::text( "Recipe Categories", "配方分类" ) );
                ImGui::Separator();
                category_options();
                ImGui::EndChild();
                ImGui::SameLine();
            }
            ImGui::BeginChild( fp3d_ui::text( "Recipes", "配方" ), ImVec2( remaining * .53f, height ), true );
            if( !category_sidebar ) {
                const auto category = recipe_category ? categories.find( *recipe_category ) : categories.end();
                const char *name = !recipe_category ? fp3d_ui::text( "All", "全部" ) :
                                   category != categories.end() ? category->second.c_str() : fp3d_ui::text( "No matching categories", "无匹配分类" );
                ImGui::SetNextItemWidth( -1 );
                if( ImGui::BeginCombo( "##配方分类", name ) ) {
                    category_options();
                    ImGui::EndCombo();
                }
                if( ImGui::IsItemHovered() ) {
                    ImGui::SetTooltip( fp3d_ui::text( "Recipe Categories", "配方分类" ) );
                }
            }
            ImGui::TextWrapped( fp3d_ui::text( "Recipes available from memory, books, and companions: %zu", "已知、书籍与队友可用配方：%zu" ), recipes.size() );
            ImGui::SetNextItemWidth( -1 );
            ImGui::InputTextWithHint( "##配方搜索", fp3d_ui::text( "Search recipes", "搜索配方" ), &recipe_search );
            ImGui::Checkbox( fp3d_ui::text( "Favorites Only", "仅显示收藏" ), &favorite_recipes_only );
            const char *ready_label = fp3d_ui::text( "Craftable Only", "仅显示可制作" );
            if( ImGui::GetContentRegionAvail().x > ImGui::CalcTextSize( ready_label ).x +
                ImGui::GetFrameHeight() + ImGui::GetItemRectSize().x + 24 * scale ) {
                ImGui::SameLine();
            }
            if( ImGui::Checkbox( ready_label, &craftable_only ) && craftable_only ) {
                if( peer ) {
                    peer->craftable_batch = 0;
                } else {
                    you.invalidate_crafting_inventory();
                    checked_batch = 0;
                    filtered_by.reset();
                }
            }
            if( craftable_only ) {
                ImGui::SetNextItemWidth( 100 * scale );
                if( ImGui::InputInt( fp3d_ui::text( "Batch Size (1–50)", "批量（1-50）" ), &crafting_batch ) ) {
                    crafting_batch = std::clamp( crafting_batch, 1, 50 );
                    if( !peer && selected_recipe < recipes.size() ) {
                        recipe_details = fp3d_crafting::details_with_icons( recipes[selected_recipe].id, you, crafting_batch );
                    }
                }
                if( peer && peer->craftable_batch != crafting_batch ) {
                    peer->recipe_request( recipe_id( "" ), crafting_batch );
                } else if( !peer && checked_batch != crafting_batch ) {
                    ready_recipes = fp3d_crafting::craftable( you, recipes, crafting_batch );
                    checked_batch = crafting_batch;
                }
            }
            if( ImGui::BeginCombo( fp3d_ui::text( "Primary Skill", "主技能" ), recipe_skill.empty() ? fp3d_ui::text( "All", "全部" ) : recipe_skill.c_str() ) ) {
                if( ImGui::Selectable( fp3d_ui::text( "All", "全部" ), recipe_skill.empty() ) ) {
                    recipe_skill.clear();
                }
                for( const auto &choice : recipe_skills ) {
                    if( ImGui::Selectable( choice.c_str(), recipe_skill == choice ) ) {
                        recipe_skill = choice;
                    }
                }
                ImGui::EndCombo();
            }
            // The local catalogue is immutable until reload. Peer favorites can
            // change independently and must still be read each frame.
            const int filter_batch = craftable_only ? crafting_batch : 0;
            const auto filters = std::tie( recipe_search, recipe_skill, recipe_category, favorite_recipes_only, filter_batch );
            const bool checking = peer && craftable_only && peer->craftable_batch != crafting_batch;
            if( peer ) {
                peer->filters = { recipe_search, recipe_skill, recipe_category, favorite_recipes_only,
                                  selected_recipe < recipes.size() ? recipes[selected_recipe].id : recipe_id(),
                                  crafting_batch, craftable_only };
            }
            if( !live_world || peer || !filtered_by || *filtered_by != filters ) {
                filtered_recipes.clear();
                for( size_t i = 0; i < recipes.size(); ++i ) {
                    if( ( !recipe_category || recipes[i].category == *recipe_category ) &&
                        ( recipe_skill.empty() || recipes[i].skill == recipe_skill ) &&
                        ( !favorite_recipes_only || is_favorite( recipes[i].id ) ) &&
                        ( !craftable_only || ( !checking && ( peer ? peer->craftable : ready_recipes ).count( recipes[i].id ) ) ) &&
                        lcmatch( recipes[i].name, recipe_search ) ) {
                        filtered_recipes.push_back( i );
                    }
                }
                if( live_world && !peer ) {
                    filtered_by = filters;
                }
            }
            const auto &filtered = filtered_recipes;
            if( !filtered.empty() && !std::binary_search( filtered.begin(), filtered.end(), selected_recipe ) ) {
                selected_recipe = filtered.front();
                if( !peer ) {
                    recipe_details = fp3d_crafting::details_with_icons( recipes[selected_recipe].id, you, crafting_batch );
                }
            }
            if( checking ) {
                ImGui::TextDisabled( "%s", fp3d_ui::text( "Checking requirements…", "正在检查制作条件…" ) );
            } else if( filtered.empty() ) {
                ImGui::TextWrapped( "%s", fp3d_ui::text( "No matching recipes. Try changing filters or batch size.", "没有匹配的配方，请调整筛选条件或批量。" ) );
            }
            const float area = ImGui::GetContentRegionAvail().x;
            const int columns = std::max( 1, static_cast<int>( area / ( 175 * scale ) ) );
            const float cell = ( area - ( columns - 1 ) * ImGui::GetStyle().ItemSpacing.x ) / columns;
            const float card_height = 100 * scale;
            ImGuiListClipper clipper;
            clipper.Begin( ( filtered.size() + columns - 1 ) / columns,
                           card_height + ImGui::GetStyle().ItemSpacing.y );
            while( clipper.Step() ) {
                for( int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row ) {
                    for( int column = 0; column < columns; ++column ) {
                        const size_t offset = row * columns + column;
                        if( offset >= filtered.size() ) {
                            break;
                        }
                        if( column ) {
                            ImGui::SameLine();
                        }
                        const size_t index = filtered[offset];
                        const auto &entry = recipes[index];
                        ImGui::PushID( static_cast<int>( index ) );
                        if( ImGui::Selectable( "##配方", selected_recipe == index, 0, ImVec2( cell, card_height ) ) ) {
                            selected_recipe = index;
                            if( !peer ) {
                                recipe_details = fp3d_crafting::details_with_icons( entry.id, you, crafting_batch );
                            }
                        }
                        const auto start = ImGui::GetItemRectMin();
                        const auto end = ImGui::GetItemRectMax();
                        auto *draw = ImGui::GetWindowDrawList();
                        draw->PushClipRect( start, end, true );
                        if( SDL_Texture *icon = recipe_result_icon( entry ) ) {
                            draw->AddImage( reinterpret_cast<ImTextureID>( icon ),
                                            ImVec2( start.x + 4 * scale, start.y + 4 * scale ),
                                            ImVec2( start.x + 52 * scale, start.y + 52 * scale ) );
                        }
                        const std::string name = ( is_favorite( entry.id ) ? "★ " : "" ) + entry.name;
                        draw->AddText( nullptr, ImGui::GetFontSize(), ImVec2( start.x + 58 * scale, start.y + 4 * scale ),
                                       palette::text, name.c_str(), nullptr, cell - 64 * scale );
                        draw->PopClipRect();
                        if( ImGui::IsItemHovered() ) {
                            ImGui::SetTooltip( "%s", entry.name.c_str() );
                        }
                        ImGui::PopID();
                    }
                }
            }
            ImGui::EndChild();
            ImGui::SameLine();
            ImGui::BeginChild( fp3d_ui::text( "Recipe Details", "配方详情" ), ImVec2( 0, height ), true );
            if( !filtered.empty() ) {
                const auto &entry = recipes[selected_recipe];
                draw_title_with_icon( entry.name, recipe_result_icon( entry ) );
                const bool favorite = is_favorite( entry.id );
                if( yellow_button( favorite ? fp3d_ui::text( "Remove from Favorites", "取消配方收藏" ) : fp3d_ui::text( "Add Recipe to Favorites", "收藏配方" ) ) ) {
                    if( !peer ) {
                        filtered_by.reset();
                        pending_recipe_favorite = std::pair{ entry.id, !favorite };
                    } else {
                        peer->recipe_request( entry.id, crafting_batch, false, false, !favorite );
                    }
                }
                ImGui::TextWrapped( fp3d_ui::text( "Primary skill: %s / Difficulty %d", "主技能：%s / 难度 %d" ), entry.skill.c_str(), entry.difficulty );
                ImGui::TextWrapped( fp3d_ui::text( "Crafted by the player. Uses the base game's material, tool, skill, container, lighting, and morale checks.", "由玩家制作；材料、工具、技能、容器、光照和士气按原版检查。" ) );
                if( !craftable_only ) {
                    ImGui::SetNextItemWidth( 100 * scale );
                }
                if( !craftable_only && ImGui::InputInt( fp3d_ui::text( "Batch Size (1–50)", "批量（1-50）" ), &crafting_batch ) ) {
                    crafting_batch = std::clamp( crafting_batch, 1, 50 );
                    if( !peer ) {
                        recipe_details = fp3d_crafting::details_with_icons( entry.id, you, crafting_batch );
                    }
                }
                if( peer ) {
                    peer->filters.selected = entry.id;
                    peer->filters.batch = crafting_batch;
                }
                const bool preview_ready = !peer || ( peer->preview == entry.id && peer->batch == crafting_batch );
                if( !preview_ready ) {
                    peer->recipe_request( entry.id, crafting_batch );
                }
                ImGui::BeginDisabled( !preview_ready || ( peer && peer->requirements.empty() ) );
                const bool single = outlined_yellow_button(
                                        fp3d_ui::text( "Craft Selected Batch", "制作所选批量" ), scale );
                bool repeat = false;
                if( live_world ) {
                    repeat = outlined_yellow_button(
                                 fp3d_ui::text( "Repeat Selected Batch", "连续制作所选批量" ), scale );
                    if( ImGui::IsItemHovered() ) {
                        ImGui::SetTooltip( "%s", fp3d_ui::text(
                                               "Repeat this batch while requirements are met. Cancel the activity to stop.",
                                               "条件满足时重复制作这一批。取消活动即可停止。" ) );
                    }
                }
                if( single || repeat ) {
                    if( peer ) {
                        peer->recipe_request( entry.id, crafting_batch, true, repeat );
                    } else {
                        fp3d_inventory::operation request;
                        request.kind = fp3d_inventory::operation_kind::craft;
                        request.crafting_recipe = entry.id;
                        request.crafting_batch = crafting_batch;
                        request.crafting_position = crafting_position;
                        request.repeat_crafting = repeat;
                        result = std::move( request );
                    }
                }
                ImGui::EndDisabled();
                if( !peer && !live_world && !crafting_position ) {
                    ImGui::TextWrapped( fp3d_ui::text( "The classic menu handles substitutions and extra confirmations. Use it below to choose another crafter.", "材料替代与特殊确认仍由原版处理；选择其他制作人请用下方完整菜单。" ) );
                    if( outlined_yellow_button( fp3d_ui::text( "Confirm Crafting in Classic Menu", "在原版确认制作" ), scale ) ) {
                        fp3d_inventory::operation request;
                        request.kind = fp3d_inventory::operation_kind::native;
                        request.native_action = ACTION_CRAFT;
                        request.crafting_recipe = entry.id;
                        result = std::move( request );
                        is_open = false;
                    }
                }
                ImGui::Separator();
                if( !preview_ready ) {
                    ImGui::TextDisabled( "%s", fp3d_ui::text( "Checking requirements…", "正在检查制作条件…" ) );
                } else {
                    draw_requirement_rows( peer ? peer->requirements : recipe_details );
                }
            } else {
                ImGui::TextWrapped( recipes.empty() ? fp3d_ui::text( "No recipes available.", "当前没有可用配方。" ) : fp3d_ui::text( "No matching recipes.", "没有匹配的配方。" ) );
            }
            ImGui::EndChild();
            if( !peer && !live_world && !crafting_position ) {
                compatible( ACTION_CRAFT, fp3d_ui::text( "Full Crafting Menu (Classic)", "完整制作菜单（原版兼容）" ) );
            }
        }
        SDL_Texture *recipe_result_icon( const fp3d_crafting::entry &entry ) {
            if( entry.result.is_null() ) {
                return nullptr;
            }
            const std::string key = "recipe:" + entry.id.str();
            auto icon = icons.find( key );
            if( icon == icons.end() ) {
                fp3d_snapshot::sprite sprite;
                sprite.kind = fp3d_snapshot::sprite_kind::held_item;
                sprite.id = entry.result.str();
                sprite.variant = entry.variant;
                icon = icons.emplace( key, fp3d_materials::item_icon( sprite ) ).first;
            }
            return icon->second.get();
        }

        SDL_Texture *construction_icon( const fp3d_construction::project &entry ) {
            if( entry.tile.empty() ) {
                return nullptr;
            }
            const std::string key = "construction:" + entry.tile;
            auto icon = icons.find( key );
            if( icon == icons.end() ) {
                icon = icons.emplace( key, fp3d_materials::tileset_icon( entry.tile ) ).first;
            }
            return icon->second.get();
        }

        // Tileset textures include transparent padding around the item art.
        // Give the artwork a larger box so it reads at about the text height.
        static float detail_icon_size() {
            return std::ceil( ImGui::GetTextLineHeight() * 1.4f );
        }

        void draw_title_with_icon( const std::string &title, SDL_Texture *icon ) {
            if( !icon ) {
                ImGui::TextWrapped( "%s", title.c_str() );
                return;
            }
            const float size = detail_icon_size();
            const float gap = 5.f * scale;
            const float text_width = ImGui::GetContentRegionAvail().x - size - gap;
            ImGui::BeginGroup();
            if( text_width >= ImGui::CalcTextSize( "  " ).x ) {
                if( ImGui::CalcTextSize( title.c_str() ).x <= text_width ) {
                    ImGui::TextUnformatted( title.c_str() );
                } else {
                    // Keep the icon alongside the last visual line even when a
                    // long result title wraps in the right-hand column.
                    const auto columns = static_cast<size_t>( text_width /
                                         std::max( 1.f, ImGui::CalcTextSize( " " ).x ) );
                    for( const std::string &line : foldstring( title, columns ) ) {
                        ImGui::TextUnformatted( line.c_str() );
                    }
                }
                ImGui::SameLine( 0, gap );
            } else {
                ImGui::TextWrapped( "%s", title.c_str() );
            }
            ImGui::Image( reinterpret_cast<ImTextureID>( icon ), ImVec2( size, size ) );
            ImGui::EndGroup();
        }

        void draw_requirement_rows( const std::vector<fp3d_crafting::detail_row> &rows ) {
            const float width = ImGui::GetContentRegionAvail().x;
            const float icon_size = detail_icon_size();
            constexpr float gap = 4.f;
            for( const auto &row : rows ) {
                if( row.alternatives.empty() ) {
                    cataimgui::draw_colored_text( row.text, width );
                    continue;
                }
                const float left = ImGui::GetCursorScreenPos().x;
                const float right = left + width;
                bool previous = !row.text.empty();
                if( previous ) {
                    ImGui::TextUnformatted( row.text.c_str() );
                }
                for( size_t i = 0; i < row.alternatives.size(); ++i ) {
                    const auto &piece = row.alternatives[i];
                    const std::string text = ( i == 0 ? "" : colorize( _( " OR " ), c_white ) ) +
                                             piece.text;
                    SDL_Texture *texture = nullptr;
                    if( !piece.icon.is_null() ) {
                        const std::string key = "requirement:" + piece.icon.str();
                        auto it = icons.find( key );
                        if( it == icons.end() ) {
                            fp3d_snapshot::sprite sprite;
                            sprite.kind = fp3d_snapshot::sprite_kind::held_item;
                            sprite.id = piece.icon.str();
                            it = icons.emplace( key, fp3d_materials::item_icon( sprite ) ).first;
                        }
                        texture = it->second.get();
                    }
                    const float inset = texture ? icon_size + gap : 0.f;
                    const float option_width = ImGui::CalcTextSize( remove_color_tags( text ).c_str() ).x +
                                               inset;
                    if( previous && ImGui::GetItemRectMax().x + gap + option_width <= right ) {
                        ImGui::SameLine( 0, gap );
                    }
                    ImGui::BeginGroup();
                    cataimgui::draw_colored_text( text,
                                                 std::max( ImGui::CalcTextSize( "  " ).x,
                                                           ImGui::GetContentRegionAvail().x - inset ) );
                    if( texture ) {
                        ImGui::SameLine( 0, gap );
                        ImGui::Image( reinterpret_cast<ImTextureID>( texture ), ImVec2( icon_size, icon_size ) );
                    }
                    ImGui::EndGroup();
                    previous = true;
                }
            }
        }
        std::vector<std::string> displayed_portrait;
        void portrait() {
            const unsigned revision = fp3d_materials::revision();
            if( !portrait_checked || revision != portrait_revision ||
                ( peer && displayed_portrait != peer->portrait_layers ) ) {
                if( peer ) {
                    displayed_portrait = peer->portrait_layers;
                }
                const scoped_rng_restore preserve;
                character_portrait = peer ? peer->portrait_texture( you ) :
                                     fp3d_materials::character_icon( you );
                portrait_revision = revision;
                portrait_checked = true;
            }
            const float side = std::max( 1.f, std::min( 172.f * scale, ImGui::GetContentRegionAvail().x ) );
            const float inset = ( ImGui::GetContentRegionAvail().x - side ) / 2;
            ImGui::SetCursorPosX( ImGui::GetCursorPosX() + inset );
            if( character_portrait ) {
                ImGui::Image( reinterpret_cast<ImTextureID>( character_portrait.get() ), ImVec2( side, side ) );
                return;
            }
            using namespace fp3d_body_figure;
            const ImVec2 origin = ImGui::GetCursorScreenPos();
            const float factor = side / height;
            for( const auto &region : regions ) {
                std::vector<ImVec2> shape;
                for( const point &p : region.outline ) {
                    shape.emplace_back( origin.x + ( side - width * factor ) / 2 + p.x * factor,
                                        origin.y + p.y * factor );
                }
                ImGui::GetWindowDrawList()->AddConcavePolyFilled( shape.data(), shape.size(), palette::container );
                ImGui::GetWindowDrawList()->AddPolyline( shape.data(), shape.size(), palette::accent,
                                                        ImDrawFlags_Closed, 1.f );
            }
            ImGui::Dummy( ImVec2( side, side ) );
        }

        // Keep the searchable name separate. Build the display text only when
        // the local or remote profile changes, outside ImGui's printf path.
        void set_skills( std::vector<skill_row> rows ) {
            skills.clear();
            skills.reserve( rows.size() );
            for( auto &row : rows ) {
                std::string label = row.name + "  " + std::to_string( row.practical ) +
                                    " / " + std::to_string( row.theory );
                skills.push_back( { std::move( row.name ), std::move( label ),
                                    std::move( row.description ), row.exercise } );
            }
        }

        void character_profile() {
            palette::title( fp3d_ui::text( "Character Profile", "人物档案" ) );
            portrait();
            palette::title( peer ? peer->profile.name.c_str() : you.get_name().c_str() );
            if( peer ) {
                ImGui::TextWrapped( "%s", peer->profile.job.c_str() );
            } else if( const profession *job = you.get_profession() ) {
                ImGui::TextWrapped( "%s", job->gender_appropriate_name( you.male ).c_str() );
            }
            const double carried = peer ? peer->weight : units::to_gram( you.weight_carried() ) / 1000.0;
            const double capacity = peer ? peer->capacity : units::to_gram( you.weight_capacity() ) / 1000.0;
            ImGui::TextWrapped( fp3d_ui::text( "Carry Weight %.1f / %.1f kg", "负重 %.1f / %.1f kg" ), carried, capacity );
            const auto load = palette::carried_weight( carried, capacity );
            ratio_bar( load.fill, load.tint );
            ImGui::TextWrapped( fp3d_ui::text( "Stamina %d / %d", "耐力 %d / %d" ), ( peer ? peer->profile.stamina : you.get_stamina() ), ( peer ? peer->profile.maximum : you.get_stamina_max() ) );
            if( ( peer ? peer->profile.maximum : you.get_stamina_max() ) > 0 ) {
                const float ratio = static_cast<float>( ( peer ? peer->profile.stamina : you.get_stamina() ) ) / ( peer ? peer->profile.maximum : you.get_stamina_max() );
                ratio_bar( ratio, health_tint( ratio ) );
            }
            for( const auto &need : needs ) {
                ImGui::TextWrapped( "%s：%s", need.first.c_str(), need.second.c_str() );
            }

            palette::title( fp3d_ui::text( "Status Effects", "状态效果" ) );
            if( effects.empty() ) {
                ImGui::TextDisabled( fp3d_ui::text( "No status effects", "暂无状态效果" ) );
            }
            for( size_t i = 0; i < effects.size(); ++i ) {
                ImGui::PushID( static_cast<int>( i ) );
                if( ImGui::TreeNode( "##effect", "%s", effects[i].first.c_str() ) ) {
                    ImGui::TextWrapped( "%s", effects[i].second.c_str() );
                    ImGui::TreePop();
                }
                ImGui::PopID();
            }
            palette::title( fp3d_ui::text( "Skills", "技能" ) );
            ImGui::SetNextItemWidth( -1 );
            ImGui::InputTextWithHint( "##技能搜索", fp3d_ui::text( "Search skills", "搜索技能" ), &skill_search );
            for( const auto &row : skills ) {
                if( lcmatch( row.name, skill_search ) ) {
                    ImGui::PushTextWrapPos( 0.0f );
                    ImGui::TextUnformatted( row.label.data(), row.label.data() + row.label.size() );
                    ImGui::PopTextWrapPos();
                    if( ImGui::BeginItemTooltip() ) {
                        ImGui::TextUnformatted( row.description.data(), row.description.data() + row.description.size() );
                        ImGui::EndTooltip();
                    }
                    ratio_bar( row.exercise / 100.f, palette::accent );
                }
            }
        }

        void body_summary( const bodypart_id &part ) const {
            const auto values = part_values( part );
            const int hp = values.current;
            const int maximum = values.maximum;
            if( maximum > 0 ) {
                ImGui::TextWrapped( fp3d_ui::text( "HP %d / %d · Encumbrance %d", "HP %d / %d · 累赘 %d" ), hp, maximum, values.encumbrance );
                const float ratio = static_cast<float>( hp ) / maximum;
                ratio_bar( ratio, health_tint( ratio ) );
            } else {
                ImGui::TextWrapped( fp3d_ui::text( "Encumbrance %d", "累赘 %d" ), values.encumbrance );
            }
        }

        void body_page( bool details ) {
            const auto parts = peer ? peer->profile.parts : you.get_all_body_parts();
            if( parts.empty() ) {
                ImGui::TextDisabled( fp3d_ui::text( "No body parts to show", "暂无身体部位" ) );
                return;
            }
            if( std::find( parts.begin(), parts.end(), inspected_part ) == parts.end() ) {
                inspected_part = parts.front();
            }
            if( details ) {
                palette::title( body_part_name( inspected_part ).c_str() );
                body_summary( inspected_part );
                bool has_effect = false;
                if( peer ) {
                    for( size_t i = 0; i < effects.size(); ++i ) {
                        if( peer->profile.effect_parts[i] == inspected_part.id().str() ) {
                            has_effect = true;
                            ImGui::TextWrapped( "%s", effects[i].first.c_str() );
                            ImGui::TextWrapped( "%s", effects[i].second.c_str() );
                        }
                    }
                } else for( const auto &reference : you.get_effects() ) {
                    const effect &status = reference.get();
                    if( status.get_bp() == inspected_part && !status.disp_name().empty() ) {
                        has_effect = true;
                        ImGui::TextWrapped( "%s", remove_color_tags( status.disp_name() ).c_str() );
                        ImGui::TextWrapped( "%s", remove_color_tags( status.disp_desc() ).c_str() );
                    }
                }
                if( !has_effect ) {
                    ImGui::TextWrapped( fp3d_ui::text( "No status effects specific to this body part", "此部位暂无专属状态效果" ) );
                }
                if( live_world || peer ) {
                    draw_realtime_medication_options( inspected_part );
                } else {
                    compatible( ACTION_USE, fp3d_ui::text( "Use Medication…", "使用药品…" ) );
                }
                return;
            }

            for( const bodypart_id &part : parts ) {
                ImGui::PushID( part.id().str().c_str() );
                if( detail_row( body_part_name( part ).c_str(), part == inspected_part ) ) {
                    inspected_part = part;
                }
                body_summary( part );
                if( peer ) {
                    for( size_t i = 0; i < effects.size(); ++i ) {
                        if( peer->profile.effect_parts[i] == part.id().str() ) {
                            ImGui::TextWrapped( "%s", effects[i].first.c_str() );
                        }
                    }
                } else for( const auto &status : you.get_effects() ) {
                    if( status.get().get_bp() == part && !status.get().disp_name().empty() ) {
                        ImGui::TextWrapped( "%s", remove_color_tags( status.get().disp_name() ).c_str() );
                    }
                }
                ImGui::Spacing();
                ImGui::PopID();
            }
        }

        void character_gear( bool details ) {
            if( peer ) {
                if( details ) {
                    for( size_t i : selected ) {
                        if( i < view.entries.size() && view.entries[i].equipped ) {
                            const auto &entry = view.entries[i];
                            const auto &info = peer->details[i];
                            if( SDL_Texture *icon = inventory_icon( info.sprite, info.variant ) ) {
                                ImGui::Image( reinterpret_cast<ImTextureID>( icon ), ImVec2( 72 * scale, 72 * scale ) );
                            }
                            cataimgui::draw_colored_text( ( info.label.empty() ? entry.name : info.label ) + " " + info.condition, c_light_gray,
                                                         ImGui::GetContentRegionAvail().x );
                            ImGui::Text( fp3d_ui::text( "Weight %.2f kg · Volume %.2f L", "重量 %.2f kg · 体积 %.2f L" ),
                                         entry.weight_kg, entry.volume_l );
                            if( info.worn ) {
                                palette::title( fp3d_ui::text( "Coverage and Encumbrance", "覆盖部位与累赘" ) );
                            }
                            for( const auto &[id, value] : info.coverage ) {
                                ImGui::TextWrapped( "%s · %d", body_part_name( bodypart_str_id( id ).id() ).c_str(), value );
                            }
                            if( info.worn && ( info.permissions & 4 ) ) {
                                ImGui::PushID( static_cast<int>( i ) );
                                if( yellow_button( fp3d_ui::text( "Remove", "卸下" ) ) ) {
                                    peer->request( i, "takeoff" );
                                }
                                ImGui::PopID();
                            }
                        }
                    }
                } else {
                    gear();
                }
                return;
            }
            if( !details ) {
                coverage_filter();
                compatible( ACTION_WEAR, fp3d_ui::text( "Wear an Item…", "穿戴物品…" ) );
            }
            const auto matches = [&]( const fp3d_inventory::entry &entry ) {
                return entry.equipped && entry.location && ( gear_part.empty() ||
                       entry.location->covers( bodypart_str_id( gear_part ).id() ) );
            };
            const auto found = std::find_if( view.entries.begin(), view.entries.end(), [&]( const auto &entry ) {
                return matches( entry ) && entry.location == inspected_gear;
            } );
            if( details ) {
                if( found == view.entries.end() ) {
                    ImGui::TextWrapped( fp3d_ui::text( "Select equipment to see its details.", "选择一件装备查看详情" ) );
                    return;
                }
                const item &object = *found->location;
                if( SDL_Texture *icon = inventory_icon( object ) ) {
                    ImGui::Image( reinterpret_cast<ImTextureID>( icon ), ImVec2( 72 * scale, 72 * scale ) );
                }
                cataimgui::draw_colored_text( equipment_name( object ) + " " + object.damage_indicator() +
                                             object.degradation_symbol(), c_light_gray,
                                             ImGui::GetContentRegionAvail().x );
                ImGui::TextWrapped( fp3d_ui::text( "Weight %.2f kg · Volume %.2f L", "重量 %.2f kg · 体积 %.2f L" ), found->weight_kg, found->volume_l );
                if( you.is_worn( object ) ) {
                    palette::title( fp3d_ui::text( "Coverage and Encumbrance", "覆盖部位与累赘" ) );
                    for( const auto &part : you.get_all_body_parts() ) {
                        if( object.covers( part ) ) {
                            ImGui::TextWrapped( "%s · %d", body_part_name( part ).c_str(),
                                                object.get_encumber( you, part ) );
                        }
                    }
                    if( yellow_button( fp3d_ui::text( "Remove", "卸下" ) ) ) {
                        selected.clear();
                        submit( fp3d_inventory::operation_kind::takeoff,
                                std::distance( view.entries.begin(), found ), {}, 1 );
                    }
                }
                return;
            }
            bool any = false;
            for( const auto &entry : view.entries ) {
                if( matches( entry ) ) {
                    any = true;
                    ImGui::PushID( static_cast<const void *>( &*entry.location ) );
                    if( detail_row( "##gear", inspected_gear == entry.location ) ) {
                        inspected_gear = entry.location;
                    }
                    const ImVec2 min = ImGui::GetItemRectMin();
                    const ImVec2 max = ImGui::GetItemRectMax();
                    tree_row_label( min, max, min.x + 4 * scale, ( min.y + max.y ) / 2,
                                    equipment_name( *entry.location ), "", "", palette::text,
                                    " " + entry.location->damage_indicator() + entry.location->degradation_symbol() );
                    if( ImGui::IsItemHovered() ) {
                        ImGui::SetTooltip( "%s", entry.name.c_str() );
                    }
                    ImGui::PopID();
                }
            }
            if( !any ) {
                ImGui::TextWrapped( fp3d_ui::text( "No equipment in this section", "此范围没有装备" ) );
            }
        }

        void attributes_page( bool details ) {
            const char *names[] = { fp3d_ui::text( "Strength", "力量" ), fp3d_ui::text( "Dexterity", "敏捷" ), fp3d_ui::text( "Intelligence", "智力" ), fp3d_ui::text( "Perception", "感知" ) };
            const auto current = peer ? peer->profile.current : std::array<int, 4>{ you.get_str(), you.get_dex(), you.get_int(), you.get_per() };
            const auto base = peer ? peer->profile.base : std::array<int, 4>{ you.get_str_base(), you.get_dex_base(), you.get_int_base(), you.get_per_base() };
            if( details ) {
                const char *descriptions[] = {
                    fp3d_ui::text( "Affects melee damage, carry capacity, base HP, and actions that require strength.", "影响近战伤害、负重、基础生命值和需要蛮力的行动。" ),
                    fp3d_ui::text( "Affects melee accuracy, ranged aiming, and tasks that require precision.", "影响近战命中、远程瞄准和需要精细操作的行动。" ),
                    fp3d_ui::text( "Affects complex crafting and how efficiently you learn from reading.", "影响复杂制作以及从阅读中学习的效率。" ),
                    fp3d_ui::text( "Affects ranged attacks and your ability to spot things such as traps.", "影响远程射击与发现陷阱等事物的能力。" )
                };
                palette::title( names[inspected_stat] );
                ImGui::Text( fp3d_ui::text( "Current %d · Base %d", "当前 %d · 基础 %d" ), current[inspected_stat], base[inspected_stat] );
                ImGui::TextWrapped( "%s", descriptions[inspected_stat] );
                return;
            }
            for( int i = 0; i < 4; ++i ) {
                if( detail_row( string_format( "%s  %d", names[i], current[i] ).c_str(),
                                inspected_stat == i, 32 * scale ) ) {
                    inspected_stat = i;
                }
            }
        }

        void character_traits( bool details ) {
            const auto traits = peer ? peer->profile.traits : you.get_mutations( false );
            const auto base = peer ? peer->profile.starting : you.get_base_traits();
            if( std::find( traits.begin(), traits.end(), inspected_trait ) == traits.end() ) {
                inspected_trait = traits.empty() ? trait_id() : traits.front();
            }
            if( details ) {
                if( inspected_trait.is_null() ) {
                    ImGui::TextWrapped( fp3d_ui::text( "No traits to show", "暂无可查看的特质" ) );
                    return;
                }
                palette::title( ( peer ? peer->profile.mutations.at( inspected_trait ).first : you.mutation_name( inspected_trait ) ).c_str() );
                ImGui::TextUnformatted( !inspected_trait->activated ? fp3d_ui::text( "Passive", "被动" ) :
                                        ( peer ? peer->profile.active.at( inspected_trait ) : you.has_active_mutation( inspected_trait ) ) ? fp3d_ui::text( "Active", "已启用" ) : fp3d_ui::text( "Inactive", "未启用" ) );
                cataimgui::draw_colored_text( peer ? peer->profile.mutations.at( inspected_trait ).second : you.mutation_desc( inspected_trait ), c_light_gray,
                                             ImGui::GetContentRegionAvail().x );
                if( inspected_trait->activated &&
                    yellow_button( fp3d_ui::text( "Open Mutation Actions", "打开变异操作" ) ) ) {
                    remembered_page = mutations_page;
                }
                return;
            }
            for( const auto &id : traits ) {
                const bool starting = std::find( base.begin(), base.end(), id ) != base.end();
                ImGui::PushID( id.str().c_str() );
                const std::string label = ( starting ? fp3d_ui::text( "Trait · ", "特质 · " ) : fp3d_ui::text( "Mutation · ", "变异 · " ) ) + ( peer ? peer->profile.mutations.at( id ).first : you.mutation_name( id ) );
                if( detail_row( label.c_str(), inspected_trait == id ) ) {
                    inspected_trait = id;
                }
                ImGui::PopID();
            }
            if( traits.empty() ) {
                ImGui::TextDisabled( fp3d_ui::text( "No character traits", "暂无人物特质" ) );
            }
        }

        void character_status_group( const char *title, const char *const *ids, size_t count ) {
            palette::title( title );
            const int columns = ImGui::GetContentRegionAvail().x >= ImGui::GetFontSize() * 34 ? 2 : 1;
            if( ImGui::BeginTable( title, columns, ImGuiTableFlags_SizingStretchSame ) ) {
                for( size_t i = 0; i < count; ++i ) {
                    const widget_id id( ids[i] );
                    if( !id.is_valid() ) {
                        continue;
                    }
                    widget entry = id.obj();
                    if( peer && !peer->profile.widgets.count( ids[i] ) ) {
                        continue;
                    }
                    const std::string value = peer ? peer->profile.widgets.at( ids[i] ) :
                                              entry.layout( you, 48, 0, true );
                    ImGui::TableNextColumn();
                    if( !value.empty() ) {
                        cataimgui::draw_colored_text( value, ImGui::GetContentRegionAvail().x );
                    }
                }
                ImGui::EndTable();
            }
        }

        void character_status_overview() {
            character_status_group( fp3d_ui::text( "Current Condition", "当前状态" ), status_widgets::condition,
                                    std::size( status_widgets::condition ) );
            character_status_group( fp3d_ui::text( "Physical Needs", "身体需求" ), status_widgets::needs_ids,
                                    std::size( status_widgets::needs_ids ) );
            character_status_group( fp3d_ui::text( "Surroundings", "周围环境" ), status_widgets::environment,
                                    std::size( status_widgets::environment ) );
            character_status_group( fp3d_ui::text( "Compass", "方位" ), status_widgets::directions,
                                    std::size( status_widgets::directions ) );
        }

        void character_section( int page, bool details ) {
            switch( page ) {
                case 0:
                    body_page( details );
                    break;
                case 1:
                    character_gear( details );
                    break;
                case 2:
                    attributes_page( details );
                    break;
                case 3:
                    character_traits( details );
                    break;
            }
        }

        void health() {
            if( character_dirty && !peer ) {
                refresh_character();
            }
            const auto size = ImGui::GetContentRegionAvail();
            const float gap = ImGui::GetStyle().ItemSpacing.x;
            const float columns = size.x - gap * 2;
            const float height = std::max( 80.f, size.y - ImGui::GetFrameHeightWithSpacing() );
            if( ImGui::BeginChild( fp3d_ui::text( "Character Profile", "人物档案" ), ImVec2( columns * .25f, height ), true ) ) {
                character_profile();
            }
            ImGui::EndChild();
            ImGui::SameLine();
            if( ImGui::BeginChild( fp3d_ui::text( "Character Categories", "人物分类" ), ImVec2( columns * .42f, height ), true ) ) {
                const char *tabs[] = { fp3d_ui::text( "Body Condition", "身体状况" ), fp3d_ui::text( "Worn Equipment", "穿戴装备" ), fp3d_ui::text( "Core Stats", "基础属性" ), fp3d_ui::text( "Character Traits", "人物特质" ) };
                if( ImGui::GetContentRegionAvail().x < 330 * scale ) {
                    ImGui::SetNextItemWidth( -1 );
                    ImGui::Combo( "##人物分类", &character_page, tabs, static_cast<int>( std::size( tabs ) ) );
                    character_section( character_page, false );
                } else if( ImGui::BeginTabBar( fp3d_ui::text( "Character Categories", "人物分类" ) ) ) {
                    for( int i = 0; i < static_cast<int>( std::size( tabs ) ); ++i ) {
                        if( ImGui::BeginTabItem( tabs[i] ) ) {
                            character_page = i;
                            character_section( i, false );
                            ImGui::EndTabItem();
                        }
                    }
                    ImGui::EndTabBar();
                }
            }
            ImGui::EndChild();
            ImGui::SameLine();
            if( ImGui::BeginChild( fp3d_ui::text( "Character Details", "人物详情" ), ImVec2( 0, height ), true ) ) {
                const float details_height = ImGui::GetContentRegionAvail().y * .32f;
                if( ImGui::BeginChild( "##character_selection_details", ImVec2( 0, details_height ) ) ) {
                    palette::title( fp3d_ui::text( "Details", "详情" ) );
                    character_section( character_page, true );
                }
                ImGui::EndChild();
                ImGui::Separator();
                character_status_overview();
            }
            ImGui::EndChild();
            compatible( ACTION_PL_INFO, fp3d_ui::text( "Full Character Info (Classic)", "完整人物信息（原版）" ) );
        }
        void ability_pages() {
            palette::title( remembered_page == mutations_page ? fp3d_ui::text( "Mutations", "变异" ) :
                            remembered_page == bionics_page ? fp3d_ui::text( "Bionics", "仿生插件" ) : fp3d_ui::text( "Martial Arts", "武术" ) );
            const float height = std::max( 80.f, ImGui::GetContentRegionAvail().y - 55 * scale );
            ImGui::PushID( remembered_page );
            ImGui::BeginChild( fp3d_ui::text( "Ability Actions", "能力操作" ), ImVec2( 0, height ), true );
            if( remembered_page == mutations_page ) {
                const auto traits = peer ? peer->functioning : you.get_functioning_mutations( false, true );
                if( traits.empty() ) {
                    ImGui::TextDisabled( fp3d_ui::text( "No mutations to show.", "没有可显示的变异。" ) );
                }
                for( const trait_id &id : traits ) {
                    ImGui::PushID( id.str().c_str() );
                    const bool active = peer ? peer->profile.active.at( id ) : you.has_active_mutation( id );
                    ImGui::TextWrapped( "%s · %s", peer ? peer->profile.mutations.at( id ).first.c_str() : you.mutation_name( id ).c_str(),
                                        active ? fp3d_ui::text( "Active", "已启用" ) : id->activated ? fp3d_ui::text( "Inactive", "未启用" ) : fp3d_ui::text( "Passive", "被动" ) );
                    if( id->activated ) {
                        const bool ready = peer ? peer->ready.count( id ) != 0 : fp3d_abilities::mutation_ready( you, id );
                        const bool dig = peer && !active && ( id.str() == "BURROW" || id.str() == "BURROWLARGE" );
                        const bool aim = ( live_world || peer ) && !active && fp3d_abilities::targeted_mutation( id );
                        const auto label = aim ? fp3d_ui::text( "Activate · Aim", "启用 · 瞄准" ) :
                                           dig ? fp3d_ui::text( "Activate · Choose a digging site", "启用 · 选择挖掘地点" ) :
                                           active ? fp3d_ui::text( "Deactivate", "停用" ) :
                                           fp3d_ui::text( "Activate", "启用" );
                        ImGui::BeginDisabled( !ready );
                        if( yellow_button( label ) ) {
                            if( aim ) {
                                const auto name = peer ? peer->profile.mutations.at( id ).first : you.mutation_name( id );
                                if( fp3d_abilities::select_targeted_mutation( id, name ) ) {
                                    is_open = false;
                                }
                            } else if( dig ) {
                                peer_build_jump = true;
                                remembered_page = 3;
                                peer->build_project = -1;
                                peer->build_sites.clear();
                                selected_build_site = -1;
                            } else if( peer ) {
                                peer->ability( "mutation", id.str(), 0, !active );
                            } else {
                                pending_ability = id;
                            }
                        }
                        ImGui::EndDisabled();
                        if( !active && id.str().find( "DRUID_SHIFTER_" ) == 0 &&
                            fp3d_abilities::verified_form( id ) ) {
                            ImGui::TextWrapped( "%s", fp3d_ui::text(
                                "Requires 50 mana. Return to human form before changing forms.",
                                "化形需要 50 点法力。切换形态前，请先停用当前形态，恢复人形。" ) );
                        } else if( !ready ) {
                            ImGui::TextDisabled( "%s", peer && !dig && !aim && peer->needs_local_target.count( id ) ?
                                fp3d_ui::text( "This effect requires a local target or script interface.",
                                               "此能力需要尚未同步的目标或脚本界面。" ) :
                                fp3d_ui::text( "Activation requires more resources or a different condition.", "当前资源或状态不足以启用。" ) );
                        }
                    }
                    if( ImGui::TreeNode( fp3d_ui::text( "Mutation Details", "变异说明" ) ) ) {
                        cataimgui::draw_colored_text( peer ? peer->profile.mutations.at( id ).second : you.mutation_desc( id ), c_white,
                                                     ImGui::GetContentRegionAvail().x );
                        ImGui::TreePop();
                    }
                    ImGui::Separator();
                    ImGui::PopID();
                }
            } else if( remembered_page == bionics_page ) {
                ImGui::Text( fp3d_ui::text( "Power %s / %s", "电量 %s / %s" ), peer ? peer->power.c_str() : units::display( you.get_power_level() ).c_str(),
                             peer ? peer->max_power.c_str() : units::display( you.get_max_power_level() ).c_str() );
                const int count = peer ? static_cast<int>( peer->implants.size() ) : you.num_bionics();
                if( count == 0 ) {
                    ImGui::TextDisabled( fp3d_ui::text( "No bionics installed.", "未安装仿生插件。" ) );
                }
                for( int i = 0; i < count; ++i ) {
                    const auto bio = peer ? peer->implants[i] :
                                     fp3d_multiplayer::inventory_snapshot::implant::capture( you, i );
                    const bionic_data &info = *bio.id;
                    ImGui::PushID( static_cast<int>( bio.uid ) );
                    ImGui::TextWrapped( "%s · %s", info.name.translated().c_str(),
                                        bio.powered ? fp3d_ui::text( "Active", "已启用" ) : info.activated ? fp3d_ui::text( "Inactive", "未启用" ) : fp3d_ui::text( "Passive", "被动" ) );
                    if( peer && bio.targeted && !bio.powered ) {
                        if( bio.spell_cost_kj > 0 ) {
                            ImGui::Text( fp3d_ui::text( "Discharge cost: %d kJ", "放电消耗 %d kJ" ), bio.spell_cost_kj );
                        } else {
                            ImGui::Text( fp3d_ui::text( "Activation cost: %s", "启动消耗 %s" ),
                                         units::display( info.power_activate ).c_str() );
                        }
                        ImGui::BeginDisabled( !bio.enough );
                        const bool water = bio.id.str() == "bio_water_extractor";
                        if( yellow_button( water ? fp3d_ui::text( "Choose corpse...", "选择遗体…" ) :
                                           fp3d_ui::text( "Choose nearby target...", "选择附近目标…" ) ) ) {
                            peer->ability( "bionic_targets", bio.id.str(), bio.uid, 0 );
                        }
                        ImGui::EndDisabled();
                        if( !bio.enough ) {
                            ImGui::TextDisabled( "%s", fp3d_ui::text( "Not enough power.", "电量不足。" ) );
                        }
                        if( peer->target_implant == bio.uid ) {
                            if( peer->extraction ) {
                                const auto &picker = *peer->extraction;
                                if( picker.available ) {
                                    ImGui::TextWrapped( fp3d_ui::text( "Source: %s", "来源：%s" ), picker.source.c_str() );
                                    ImGui::TextWrapped( fp3d_ui::text( "Select destinations in order. Amounts in charges. Selected: %d",
                                                                     "按顺序勾选取水去向，数量以份计。已选 %d 项" ), picker.selected );
                                    ImGui::BeginDisabled( !picker.selected || !bio.enough );
                                    if( yellow_button( fp3d_ui::text( "Extract water", "提取净水" ) ) ) {
                                        peer->ability( "bionic_fill", bio.id.str(), bio.uid, 0 );
                                    }
                                    ImGui::EndDisabled();
                                } else {
                                    ImGui::TextWrapped( "%s", fp3d_ui::text( "Choose a corpse here. Water in charges.",
                                                        "选择脚下的遗体，余水以份计。" ) );
                                }
                                if( picker.page > 0 && ImGui::Button( fp3d_ui::text( "Previous page", "上一页" ) ) ) {
                                    peer->ability( "bionic_water_page", bio.id.str(), bio.uid, -1 );
                                }
                                if( picker.more && ImGui::Button( fp3d_ui::text( "Next page", "下一页" ) ) ) {
                                    peer->ability( "bionic_water_page", bio.id.str(), bio.uid, 1 );
                                }
                                if( peer->target_sites.empty() ) {
                                    ImGui::TextDisabled( "%s", picker.available ?
                                        fp3d_ui::text( "No suitable destinations on this page.", "本页没有可用的去向。" ) :
                                        fp3d_ui::text( "No suitable corpses on this page.", "本页没有可取水的遗体。" ) );
                                }
                            } else if( peer->target_sites.empty() ) {
                                ImGui::TextDisabled( "%s", fp3d_ui::text( "No valid nearby targets.", "附近没有可用目标。" ) );
                            }
                            for( size_t j = 0; j < peer->target_sites.size(); ++j ) {
                                ImGui::PushID( static_cast<int>( j ) );
                                if( ImGui::Selectable( peer->target_sites[j].c_str() ) ) {
                                    peer->ability( "bionic_target", bio.id.str(), bio.uid, static_cast<int>( j ) );
                                }
                                ImGui::PopID();
                            }
                            if( yellow_button( fp3d_ui::text( "Cancel target selection", "取消选择目标" ) ) ) {
                                peer->ability( "bionic_target", bio.id.str(), bio.uid, -1 );
                            }
                        }
                    } else if( info.activated ) {
                        ImGui::Text( fp3d_ui::text( "Activation cost: %s", "启用消耗 %s" ), units::display( info.power_activate ).c_str() );
                        const char *blocked = nullptr;
                        if( !bio.powered && bio.socket && !bio.has_weapon ) {
                            blocked = fp3d_ui::text( "Install the bionic weapon first.", "请先安装仿生武器。" );
                        } else if( peer && !bio.direct ) {
                            blocked = fp3d_ui::text( "Requires a local target or script interface.", "需要尚未同步的目标或脚本界面。" );
                        } else if( peer && bio.needs_free_hand ) {
                            blocked = fp3d_ui::text( "Stow your wielded item first.", "请先收起手持物品。" );
                        } else if( !bio.powered ) {
                            if( !bio.enough ) {
                                blocked = fp3d_ui::text( "Not enough power.", "电量不足。" );
                            }
                        }
                        ImGui::BeginDisabled( blocked != nullptr );
                        if( yellow_button( bio.powered ? fp3d_ui::text( "Deactivate", "停用" ) : fp3d_ui::text( "Activate", "启用" ) ) ) {
                            if( peer ) {
                                peer->ability( "power", bio.id.str(), bio.uid, !bio.powered );
                            } else {
                                pending_ability = bionic_request{ bio.uid, bionic_control::power };
                            }
                        }
                        ImGui::EndDisabled();
                        if( blocked ) {
                            ImGui::SameLine();
                            ImGui::TextDisabled( "%s", blocked );
                        }
                    }
                    if( bio.socket && !bio.powered ) {
                        if( peer && !bio.has_weapon ) {
                            if( bio.paged_weapons && bio.weapon_page < 0 ) {
                                if( yellow_button( fp3d_ui::text( "Equip Weapon", "安装武器" ) ) ) {
                                    peer->ability( "bionic_weapons", bio.id.str(), bio.uid, 0 );
                                }
                            } else {
                                if( bio.paged_weapons ) {
                                    const auto request_page = [&]( int page ) {
                                        peer->ability( "bionic_weapons", bio.id.str(), bio.uid, page );
                                    };
                                    if( bio.weapon_page > 0 ) {
                                        if( ImGui::Button( fp3d_ui::text( "Previous page", "上一页" ) ) ) {
                                            request_page( bio.weapon_page - 1 );
                                        }
                                        ImGui::SameLine();
                                    }
                                    ImGui::Text( fp3d_ui::text( "Page %d", "第 %d 页" ), bio.weapon_page + 1 );
                                    if( bio.more_weapons ) {
                                        ImGui::SameLine();
                                        if( ImGui::Button( fp3d_ui::text( "Next page", "下一页" ) ) ) {
                                            request_page( bio.weapon_page + 1 );
                                        }
                                    }
                                    ImGui::SameLine();
                                    if( ImGui::Button( fp3d_ui::text( "Cancel", "取消" ) ) ) {
                                        request_page( -1 );
                                    }
                                }
                                if( bio.candidates.empty() ) {
                                    ImGui::TextDisabled( "%s", bio.weapon_page > 0 ?
                                                         fp3d_ui::text( "Page empty.", "本页已空。" ) :
                                                         fp3d_ui::text( "No compatible weapon carried.", "未携带兼容武器。" ) );
                                } else if( ImGui::BeginCombo( "##implant_weapon", fp3d_ui::text( "Equip Weapon", "安装武器" ) ) ) {
                                    for( size_t j = 0; j < bio.candidates.size(); ++j ) {
                                        // A refresh between mouse down and release must not select a replacement.
                                        ImGui::PushID( std::to_string( bio.paged_weapons ? bio.weapon_ids[j] : j ).c_str() );
                                        if( ImGui::Selectable( bio.candidates[j].c_str() ) ) {
                                            peer->ability( "bionic_weapon", bio.id.str(), bio.uid, static_cast<int>( j ) );
                                        }
                                        ImGui::PopID();
                                    }
                                    ImGui::EndCombo();
                                }
                            }
                        } else if( yellow_button( bio.has_weapon ? fp3d_ui::text( "Unequip Weapon", "卸下武器" ) :
                                                  fp3d_ui::text( "Equip Weapon", "安装武器" ) ) ) {
                            if( peer ) {
                                peer->ability( "bionic_weapon", bio.id.str(), bio.uid, -1 );
                            } else {
                                pending_ability = bionic_request{ bio.uid, bionic_control::weapon };
                            }
                        }
                    }
                    if( peer && bio.id.str() == "bio_cqb" && bio.powered ) {
                        ImGui::TextDisabled( "%s", fp3d_ui::text( "Select your style in Martial Arts.", "请在武术页选择流派。" ) );
                    }
                    if( !info.fuel_opts.empty() || info.is_remote_fueled ) {
                        if( bio.fuel >= 0 ) {
                            ImGui::Text( fp3d_ui::text( "Power Saving: %.0f%%", "节能模式：%.0f%%" ), static_cast<double>( bio.fuel ) );
                        } else {
                            ImGui::TextUnformatted( fp3d_ui::text( "Power Saving: Off", "节能模式：关闭" ) );
                        }
                        if( peer || live_world ) {
                            if( ImGui::BeginCombo( "##fuel_limit", fp3d_ui::text( "Stop power generation at", "停止发电的电量" ) ) ) {
                                for( const int percent : fp3d_abilities::fuel_limits ) {
                                    const std::string label = percent < 0 ? fp3d_ui::text( "Off", "关闭" ) :
                                                              std::to_string( percent ) + "%";
                                    if( ImGui::Selectable( label.c_str() ) ) {
                                        if( peer ) {
                                            peer->ability( "fuel", bio.id.str(), bio.uid, percent );
                                        } else {
                                            pending_ability = bionic_request{ bio.uid, bionic_control::fuel, percent };
                                        }
                                    }
                                }
                                ImGui::EndCombo();
                            }
                        } else if( yellow_button( fp3d_ui::text( "Toggle Power Saving", "切换节能模式" ) ) ) {
                            pending_ability = bionic_request{ bio.uid, bionic_control::fuel };
                        }
                    }
                    if( ImGui::TreeNode( fp3d_ui::text( "Bionic Details", "插件说明" ) ) ) {
                        cataimgui::draw_colored_text( info.description.translated(), c_white,
                                                     ImGui::GetContentRegionAvail().x );
                        ImGui::TreePop();
                    }
                    ImGui::Separator();
                    ImGui::PopID();
                }
            } else {
                const auto &style = peer ? peer->style : you.martial_arts_data->selected_style();
                ImGui::TextWrapped( fp3d_ui::text( "Current Fighting Style: %s", "当前战斗方式：%s" ), style->name.translated().c_str() );
                bool hands_free = peer ? peer->hands_free : you.martial_arts_data->keep_hands_free;
                if( ImGui::Checkbox( fp3d_ui::text( "Keep Hands Free", "保持双手空闲" ), &hands_free ) ) {
                    if( peer ) {
                        peer->set_hands_free( hands_free );
                    } else {
                        pending_ability = hands_free;
                    }
                }
                ImGui::Separator();
                for( const matype_id &id : peer ? peer->styles : fp3d_abilities::available_styles( you ) ) {
                    ImGui::PushID( id.str().c_str() );
                    ImGui::TextWrapped( "%s", id->name.translated().c_str() );
                    const bool current = id == style;
                    ImGui::BeginDisabled( current );
                    if( yellow_button( current ? fp3d_ui::text( "In Use", "当前使用" ) : fp3d_ui::text( "Use This Style", "切换到此武术" ) ) ) {
                        if( peer ) {
                            peer->choose_style( id );
                        } else {
                            pending_ability = id;
                        }
                    }
                    ImGui::EndDisabled();
                    if( ImGui::TreeNode( fp3d_ui::text( "Martial Art Details", "武术说明" ) ) ) {
                        cataimgui::draw_colored_text( id->description.translated(), c_white,
                                                     ImGui::GetContentRegionAvail().x );
                        ImGui::TreePop();
                    }
                    ImGui::Separator();
                    ImGui::PopID();
                }
            }
            ImGui::EndChild();
            ImGui::PopID();
        }

        void execute_ability( const ability_request &request ) {
            const int moves = you.get_moves();
            const tripoint_abs_ms position = you.pos_abs();
            const auto turn = calendar::turn;
            bool close = false;
            ability_in_progress = true;
            const bool success = fp3d_abilities::execute( you, request, close );
            ability_in_progress = false;
            fp3d_compositor::set_input_context( "FP3D_PANEL" );
            const bool acted_in_world = you.get_moves() != moves || you.pos_abs() != position ||
                                        calendar::turn != turn || static_cast<bool>( you.activity );
            direct_action_completed |= acted_in_world;
            if( close || acted_in_world || you.is_dead_state() ) {
                is_open = false;
            }
            action_message = success ? "" : fp3d_ui::text( "Action not taken. Check the bionic or ability requirements and the game log.", "操作未执行，请查看插件或能力条件及游戏消息。" );
            if( is_open ) {
                refresh_items();
            }
        }

        void guest_pickup_rules() {
            using rules = auto_pickup::guest_rules;
            if( !ImGui::CollapsingHeader( fp3d_ui::text( "Auto Pickup Rules", "自动拾取规则" ) ) ) {
                return;
            }
            ImGui::PushID( "pickup_settings" );
            ImGui::BeginDisabled( !peer->pending.empty() );
            const auto toggle = [&]( const char *label, int flag ) {
                bool value = peer->pickup_flags & flag;
                if( ImGui::Checkbox( label, &value ) ) {
                    peer->pickup_setting( flag );
                }
            };
            toggle( fp3d_ui::text( "Enable for this character", "为本角色启用" ), rules::enabled );
            toggle( fp3d_ui::text( "Include adjacent tiles", "包括相邻地块" ), rules::adjacent );
            toggle( fp3d_ui::text( "Include owned items", "包括己方物品" ), rules::owned );
            toggle( fp3d_ui::text( "Stop near hostiles", "附近有敌人时停用" ), rules::safe );
            ImGui::TextWrapped( "%s", fp3d_ui::text( "Zero means unlimited. Each step adds 50 g or 50 ml.",
                                "0 表示不限，每档增加 50 克或 50 毫升。" ) );
            ImGui::SliderInt( fp3d_ui::text( "Weight", "重量" ), &peer->pickup_weight, 0, 100 );
            ImGui::SliderInt( fp3d_ui::text( "Volume", "体积" ), &peer->pickup_volume, 0, 100 );
            if( yellow_button( fp3d_ui::text( "Save limits", "保存限制" ) ) ) {
                peer->pickup_setting( 20 );
            }
            ImGui::InputTextWithHint( "##pattern", fp3d_ui::text(
                                       "Name, item ID or m:material", "名称、物品 ID 或 m:材质" ), &peer->pickup_draft );
            ImGui::BeginDisabled( peer->pickup_draft.empty() || peer->pickup_draft.size() > 120 );
            if( yellow_button( fp3d_ui::text( "Include", "加入白名单" ) ) ) {
                peer->pickup_setting( 16 );
            }
            ImGui::SameLine();
            if( yellow_button( fp3d_ui::text( "Exclude", "加入黑名单" ) ) ) {
                peer->pickup_setting( 17 );
            }
            ImGui::EndDisabled();
            ImGui::TextWrapped( "%s", fp3d_ui::text( "Use * as a wildcard. The last matching pattern wins.",
                                "* 匹配任意文字。多条规则匹配时，以最后一条为准。" ) );
            if( peer->pickup_page > 0 ) {
                if( yellow_button( fp3d_ui::text( "Previous", "上一页" ) ) ) {
                    peer->pickup_setting( 18 );
                }
                ImGui::SameLine();
            }
            ImGui::Text( fp3d_ui::text( "Page %d", "第 %d 页" ), peer->pickup_page + 1 );
            if( peer->more_pickup_rules ) {
                ImGui::SameLine();
                if( yellow_button( fp3d_ui::text( "Next", "下一页" ) ) ) {
                    peer->pickup_setting( 19 );
                }
            }
            for( size_t n = 0; n < peer->pickup_patterns.size(); ++n ) {
                const int slot = 32 + static_cast<int>( n );
                ImGui::PushID( slot );
                ImGui::BeginDisabled( n == 0 && peer->pickup_page == 0 );
                if( ImGui::ArrowButton( "up", ImGuiDir_Up ) ) {
                    peer->pickup_setting( slot, -1 );
                }
                ImGui::EndDisabled();
                ImGui::SameLine();
                ImGui::BeginDisabled( n + 1 == peer->pickup_patterns.size() && !peer->more_pickup_rules );
                if( ImGui::ArrowButton( "down", ImGuiDir_Down ) ) {
                    peer->pickup_setting( slot, 1 );
                }
                ImGui::EndDisabled();
                ImGui::SameLine();
                if( ImGui::SmallButton( fp3d_ui::text( "Remove", "删除" ) ) ) {
                    peer->pickup_setting( slot );
                }
                ImGui::SameLine();
                ImGui::TextWrapped( "%s", peer->pickup_patterns[n].c_str() );
                ImGui::PopID();
            }
            ImGui::EndDisabled();
            ImGui::PopID();
        }
        void guest_note_rules() {
            palette::title( fp3d_ui::text( "Auto Note Rules", "自动标记规则" ) );
            bool stairs = peer->stair_notes;
            if( ImGui::Checkbox( fp3d_ui::text( "Mark known stair connections", "自动标记已知楼梯连接" ), &stairs ) ) {
                peer->set_note_rule( "@stairs", stairs ? 1 : 0 );
            }
            bool enabled = peer->auto_notes;
            if( ImGui::Checkbox( fp3d_ui::text( "Mark discovered map extras", "自动标记亲眼发现的特殊地点" ), &enabled ) ) {
                peer->set_note_rule( "", enabled ? 1 : 0 );
            }
            if( peer->note_rules.empty() ) {
                ImGui::TextDisabled( "%s", fp3d_ui::text( "No map extras discovered yet.", "尚未发现特殊地点。" ) );
            }
            const char *off = fp3d_ui::text( "Off", "关闭" );
            for( const auto &[id, color] : peer->note_rules ) {
                ImGui::PushID( id.c_str() );
                ImGui::SetNextItemWidth( 140 * scale );
                if( ImGui::BeginCombo( "##tint", color < 0 ? off : fp3d_map::marker_color_name( color ) ) ) {
                    for( int i = -1; i < fp3d_map::marker_palette_size; ++i ) {
                        if( ImGui::Selectable( i < 0 ? off : fp3d_map::marker_color_name( i ), color == i ) ) {
                            peer->set_note_rule( id, i );
                        }
                    }
                    ImGui::EndCombo();
                }
                ImGui::SameLine();
                auto &glyph = peer->symbol_edits[id];
                ImGui::SetNextItemWidth( 56 * scale );
                ImGui::InputTextWithHint( "##symbol", fp3d_ui::text( "Symbol", "符号" ), &glyph );
                ImGui::SameLine();
                ImGui::BeginDisabled( glyph == peer->note_symbols[id] ||
                                      ( !glyph.empty() && !fp3d_map::valid_marker_symbol( glyph ) ) );
                if( ImGui::SmallButton( fp3d_ui::text( "Save symbol", "保存符号" ) ) ) {
                    peer->set_note_rule( id, color, glyph );
                }
                ImGui::EndDisabled();
                ImGui::SameLine();
                ImGui::TextWrapped( "%s", map_extra_id( id )->name().c_str() );
                ImGui::PopID();
            }
        }

        bool guest_zone_settings( fp3d_multiplayer::zone_editor &zone ) {
            const zone_type_id type( zone.type );
            if( !type.is_valid() ) {
                return false;
            }
            const auto description = remove_color_tags( type->desc() );
            ImGui::TextWrapped( "%s", description.c_str() );
            auto &settings = zone.options;
            auto &value = settings.selection;
            if( zone.type == "FARM_PLOT" ) {
                const auto found = zone.seeds.find( value );
                const char *none = fp3d_ui::text( "No seed", "不指定种子" );
                const auto label = value.empty() ? none : found != zone.seeds.end() ?
                                   found->second.c_str() : value.c_str();
                if( ImGui::BeginCombo( fp3d_ui::text( "Seed", "种子" ), label ) ) {
                    if( ImGui::Selectable( none, value.empty() ) ) {
                        value.clear();
                    }
                    for( const auto &[id, name] : zone.seeds ) {
                        ImGui::PushID( id.c_str() );
                        if( ImGui::Selectable( name.c_str(), value == id ) ) {
                            value = id;
                        }
                        ImGui::PopID();
                    }
                    ImGui::EndCombo();
                }
                return value.empty() || zone.seeds.count( value );
            }
            if( zone.type == "CONSTRUCTION_BLUEPRINT" ) {
                if( zone_projects.empty() ) {
                    zone_projects = fp3d_construction::catalogue();
                }
                const auto it = std::find_if( zone_projects.begin(), zone_projects.end(), [&]( const auto &entry ) {
                    return entry.id.str() == value;
                } );
                const char *label = it == zone_projects.end() ? fp3d_ui::text( "Select a project", "选择工程" ) :
                                    it->name.c_str();
                if( ImGui::BeginCombo( fp3d_ui::text( "Blueprint", "施工蓝图" ), label ) ) {
                    ImGui::InputTextWithHint( "##zone_search", fp3d_ui::text( "Search projects", "搜索工程" ), &zone.search );
                    for( const auto &entry : zone_projects ) {
                        if( !lcmatch( entry.name, zone.search ) && !lcmatch( entry.category, zone.search ) ) {
                            continue;
                        }
                        ImGui::PushID( entry.id.str().c_str() );
                        if( ImGui::Selectable( ( entry.category + " · " + entry.name ).c_str(), value == entry.id.str() ) ) {
                            value = entry.id.str();
                        }
                        ImGui::PopID();
                    }
                    ImGui::EndCombo();
                }
                return it != zone_projects.end();
            }
            if( zone.type == "LOOT_CUSTOM" || zone.type == "LOOT_ITEM_GROUP" ) {
                const bool group = zone.type == "LOOT_ITEM_GROUP";
                ImGui::InputText( group ? fp3d_ui::text( "Item group ID", "物品组 ID" ) :
                                  fp3d_ui::text( "Filter", "筛选条件" ), &value );
                if( utf8_wrapper( value ).length() > 256 ) {
                    ImGui::TextDisabled( "%s", fp3d_ui::text( "Maximum 256 characters", "最多 256 个字符" ) );
                    return false;
                }
                if( group && !item_group::group_is_defined( item_group_id( value ) ) ) {
                    ImGui::TextDisabled( "%s", fp3d_ui::text( "Enter a valid item group ID.", "请输入有效的物品组 ID。" ) );
                    return false;
                }
                if( !group && ImGui::TreeNode( fp3d_ui::text( "Filter help", "筛选说明" ) ) ) {
                    const auto help = remove_color_tags( item_filter_rule_string( item_filter_type::FILTER ) );
                    ImGui::TextWrapped( "%s", help.c_str() );
                    ImGui::TreePop();
                }
            } else if( zone.type == "UNLOAD_ALL" ) {
                ImGui::Checkbox( fp3d_ui::text( "Detach MOLLE pouches", "拆下 MOLLE 附包" ), &settings.molle );
                ImGui::Checkbox( fp3d_ui::text( "Detach weapon mods", "拆下武器配件" ), &settings.mods );
                if( settings.mods ) {
                    ImGui::TextWrapped( "%s", fp3d_ui::text( "Reinstalling may require higher skills.",
                                        "重新安装配件可能需要更高技能。" ) );
                }
                ImGui::Checkbox( fp3d_ui::text( "Limit stack size", "限制物品堆大小" ), &settings.sparse );
                if( settings.sparse ) {
                    ImGui::InputInt( fp3d_ui::text( "Maximum stack size", "最大物品堆数量" ), &settings.threshold );
                    settings.threshold = std::max( 1, settings.threshold );
                }
                ImGui::Checkbox( fp3d_ui::text( "Unload even if sorted", "即使有分类位置也卸载" ), &settings.always );
            } else if( std::find( ignorable_zone_types.begin(), ignorable_zone_types.end(), type ) !=
                       ignorable_zone_types.end() ) {
                ImGui::Checkbox( fp3d_ui::text( "Ignore contents when sorting", "分拣时忽略此区域内物品" ),
                                 &settings.ignore );
            }
            return true;
        }

        void guest_zone_editor() {
            using editor = fp3d_multiplayer::zone_editor;
            auto &zone = *peer->editing_zone;
            const bool adding = zone.index < 0;
            {
                const zone_type_id type( zone.type );
                const auto label = type.is_valid() ? type->name() :
                                   std::string( fp3d_ui::text( "Choose a type", "选择类型" ) );
                if( ImGui::BeginCombo( fp3d_ui::text( "Zone type", "区域类型" ), label.c_str() ) ) {
                    for( const auto &[id, candidate] : zone_manager::get_manager().get_types() ) {
                        if( !id.is_valid() || candidate.hidden || ( zone.personal && !candidate.can_be_personal ) ) {
                            continue;
                        }
                        ImGui::PushID( id.str().c_str() );
                        if( ImGui::Selectable( candidate.name().c_str(), zone.type == id.str() ) ) {
                            if( zone.name.empty() || ( type.is_valid() && zone.name == type->name() ) ) {
                                zone.name = candidate.name();
                            }
                            if( zone.type != id.str() ) {
                                zone.type = id.str();
                                zone.options = {};
                                zone.search.clear();
                                confirm_zone_remove = false;
                            }
                        }
                        ImGui::PopID();
                    }
                    ImGui::EndCombo();
                }
            }
            ImGui::InputText( fp3d_ui::text( "Zone name", "区域名称" ), &zone.name );
            ImGui::TextWrapped( "%s", zone.personal ?
                                fp3d_ui::text( "Personal zone. Choose two corners relative to @. Sorting uses your starting position.",
                                               "个人区域随你移动。以 @ 为中心选两个角，整理物品时按开始位置计算。" ) :
                                fp3d_ui::text( "North is up. @ is you. Choose two corners, or select V to bind one cargo space.",
                                               "上北下南，@ 是你。点击两个角选地面区域，或点击 V 绑定一个货舱。" ) );
            auto &b = zone.bounds;
            bool blocked = !guest_zone_settings( zone );
            const float cell = std::max( 14.f, std::min( 26 * scale,
                               ( ImGui::GetContentRegionAvail().x - 26 ) / editor::width ) );
            ImGui::PushStyleVar( ImGuiStyleVar_ItemSpacing, ImVec2( 2, 2 ) );
            ImGui::PushStyleVar( ImGuiStyleVar_FramePadding, ImVec2( 0, 0 ) );
            for( int y = -editor::radius; y <= editor::radius; ++y ) {
                for( int x = -editor::radius; x <= editor::radius; ++x ) {
                    if( x != -editor::radius ) {
                        ImGui::SameLine();
                    }
                    const int key = ( y + editor::radius ) * editor::width + x + editor::radius;
                    const bool cargo = zone.mask[key] == 'V';
                    const bool available = adding ? ( cargo || zone.mask[key] == '.' ) :
                                           zone.vehicle_bound ? cargo && x == b[0] && y == b[1] :
                                           zone.mask[key] == '.';
                    const bool selected = x >= b[0] && y >= b[1] && x <= b[2] && y <= b[3];
                    blocked |= selected && !available;
                    ImGui::PushID( key );
                    ImGui::BeginDisabled( !available );
                    ImGui::PushStyleColor( ImGuiCol_Button, !available ? IM_COL32( 72, 72, 72, 255 ) :
                                           selected ? IM_COL32( 167, 115, 34, 255 ) : IM_COL32( 48, 91, 97, 255 ) );
                    if( ImGui::Button( cargo ? "V" : !x && !y ? "@" : "##tile", ImVec2( cell, cell ) ) ) {
                        zone.vehicle_bound = cargo;
                        if( cargo || !zone_second_corner ) {
                            b = { x, y, x, y };
                        } else {
                            b = { std::min( b[0], x ), std::min( b[1], y ), std::max( b[0], x ), std::max( b[1], y ) };
                        }
                        zone_second_corner = !cargo && !zone_second_corner;
                        confirm_zone_remove = false;
                    }
                    ImGui::PopStyleColor();
                    ImGui::EndDisabled();
                    ImGui::PopID();
                }
            }
            ImGui::PopStyleVar( 2 );
            ImGui::Text( "%d × %d  (%+d, %+d) — (%+d, %+d)", b[2] - b[0] + 1, b[3] - b[1] + 1,
                         b[0], b[1], b[2], b[3] );
            if( zone.vehicle_bound ) {
                if( zone.type == "FARM_PLOT" || zone.type == "CONSTRUCTION_BLUEPRINT" ) {
                    blocked = true;
                    ImGui::TextWrapped( "%s", fp3d_ui::text( "Farm plots and blueprints need ground.",
                                        "农田和施工蓝图只能设在地面。" ) );
                } else {
                    palette::title( fp3d_ui::text( "The zone will move with the cargo space.", "区域将跟随此货舱移动。" ) );
                }
            }
            if( confirm_zone_remove ) {
                ImGui::TextWrapped( "%s", zone.personal ?
                                    fp3d_ui::text( "Remove this personal zone?", "确定删除这个个人区域？" ) :
                                    fp3d_ui::text( "Remove this shared zone for everyone?", "确定为全部玩家删除这个共享区域？" ) );
                if( yellow_button( fp3d_ui::text( "Confirm removal", "确认删除" ) ) ) {
                    peer->save_zone( true );
                }
            } else {
                ImGui::BeginDisabled( blocked || zone.type.empty() || zone.name.empty() || zone.name.size() > 96 );
                if( yellow_button( zone.vehicle_bound ? fp3d_ui::text( "Save vehicle zone", "保存车载区域" ) :
                                   fp3d_ui::text( "Save zone", "保存区域" ) ) ) {
                    peer->save_zone();
                }
                ImGui::EndDisabled();
                if( !adding ) {
                    ImGui::SameLine();
                    if( yellow_button( fp3d_ui::text( "Remove zone", "删除区域" ) ) ) {
                        confirm_zone_remove = true;
                    }
                }
            }
            ImGui::SameLine();
            if( yellow_button( fp3d_ui::text( "Cancel", "取消" ) ) ) {
                confirm_zone_remove = false;
                zone_second_corner = false;
                peer->editing_zone.reset();
            }
        }

        void guest_colors() {
            if( !ImGui::CollapsingHeader( fp3d_ui::text( "Color Settings", "颜色设置" ) ) ) {
                return;
            }
            auto &colors = get_all_colors();
            if( !color_edits ) {
                color_edits = fp3d_ui::read_colors( colors );
            }
            ImGui::TextWrapped( "%s", fp3d_ui::text( "Applies to this device, including offline play.",
                                "配色保存在本机，单机游戏也会使用。" ) );
            const auto presets = [&]( bool theme, std::vector<cata_path> &files ) {
                const char *label = theme ? fp3d_ui::text( "Base color theme", "基础颜色主题" ) :
                                    fp3d_ui::text( "Color template", "配色模板" );
                const std::string preview = theme && selected_theme ?
                    selected_theme->get_relative_path().filename().generic_u8string() :
                    fp3d_ui::text( "Select", "选择" );
                ImGui::SetNextItemWidth( ImGui::GetContentRegionAvail().x * .62f );
                if( ImGui::BeginCombo( label, preview.c_str() ) ) {
                    if( ImGui::IsWindowAppearing() || files.empty() ) {
                        files = get_files_from_path( ".json", theme ? PATH_INFO::color_themes() :
                                                    PATH_INFO::color_templates(), false, true );
                    }
                    for( const auto &path : files ) {
                        if( ImGui::Selectable( path.get_relative_path().filename().generic_u8string().c_str() ) ) {
                            if( theme ) {
                                selected_theme = path;
                                color_status.clear();
                            } else {
                                const bool ok = fp3d_ui::load_color_template( colors, path, *color_edits );
                                color_status = ok ? fp3d_ui::text( "Template loaded. Save to apply.", "已载入模板，保存后生效。" ) :
                                               fp3d_ui::text( "Invalid color template.", "无法载入配色模板。" );
                            }
                        }
                    }
                    ImGui::EndCombo();
                }
            };
            presets( true, palette_themes );
            if( selected_theme && yellow_button( fp3d_ui::text( "Save theme for next launch", "保存主题，下次启动生效" ) ) ) {
                color_status = copy_file( *selected_theme, PATH_INFO::base_colors() ) ?
                               fp3d_ui::text( "Theme saved.", "主题已保存。" ) :
                               fp3d_ui::text( "Could not save theme.", "主题保存失败。" );
                selected_theme.reset();
            }
            presets( false, palette_templates );
            const auto choose = [&]( const char *label, std::string &name, bool allow_default ) {
                ImGui::SetNextItemWidth( ImGui::GetContentRegionAvail().x * .62f );
                const char *original = fp3d_ui::text( "Default", "默认" );
                if( ImGui::BeginCombo( label, name.empty() ? original : name.c_str() ) ) {
                    if( allow_default && ImGui::Selectable( original, name.empty() ) ) {
                        name.clear();
                        color_status.clear();
                    }
                    for( int i = 0; i < num_colors; ++i ) {
                        const auto id = static_cast<color_id>( i );
                        const auto candidate = colors.id_to_name( id );
                        if( candidate.empty() ) {
                            continue;
                        }
                        auto tint = colors.get( id );
                        ImGui::ColorButton( candidate.c_str(), tint, ImGuiColorEditFlags_NoTooltip |
                                            ImGuiColorEditFlags_NoDragDrop );
                        ImGui::SameLine();
                        if( ImGui::Selectable( ( candidate + "##choice" ).c_str(), name == candidate ) ) {
                            name = candidate;
                            color_status.clear();
                        }
                        if( name == candidate ) {
                            ImGui::SetItemDefaultFocus();
                        }
                    }
                    ImGui::EndCombo();
                }
            };
            choose( fp3d_ui::text( "Source color", "原颜色" ), color_source, false );
            auto &entry = ( *color_edits )[color_source];
            choose( fp3d_ui::text( "Normal", "普通颜色" ), entry.first, true );
            choose( fp3d_ui::text( "Inverted", "反色" ), entry.second, true );
            if( yellow_button( fp3d_ui::text( "Save colors", "保存配色" ) ) ) {
                const bool saved = fp3d_ui::save_colors( colors, PATH_INFO::custom_colors(), *color_edits );
                color_status = saved ? fp3d_ui::text( "Colors saved.", "配色已保存。" ) :
                               fp3d_ui::text( "Could not save colors.", "未能保存配色。" );
            }
            ImGui::SameLine();
            if( yellow_button( fp3d_ui::text( "Discard changes", "撤销未保存修改" ) ) ) {
                color_edits.reset();
                selected_theme.reset();
                color_status.clear();
            }
            if( !color_status.empty() ) {
                ImGui::TextWrapped( "%s", color_status.c_str() );
            }
        }

        void guest_diary() {
            palette::title( fp3d_ui::text( "Personal diary", "个人日记" ) );
            const auto now = std::chrono::steady_clock::now();
            if( diary_seen != peer->diary_received ) {
                diary_seen = peer->diary_received;
                diary_wait = {};
                if( peer->diary_error.empty() ) {
                    diary_draft.reset();
                    diary_confirm = false;
                }
            }
            const auto request = [&]( const std::string &op, int index ) {
                peer->request_diary( op, index, diary_draft.value_or( "" ) );
                if( !peer->pending.empty() ) {
                    diary_wait = now + std::chrono::seconds( 2 );
                }
            };
            if( !peer->diary_error.empty() ) {
                ImGui::TextWrapped( "%s", peer->diary_error.c_str() );
            }
            diary_export.update( *peer, now );
            if( diary_export.active() ) {
                ImGui::Text( fp3d_ui::text( "Exporting diary %d / %d", "正在导出日记 %d / %d" ),
                             diary_export.page + 1, diary_export.count );
                if( yellow_button( fp3d_ui::text( "Cancel export", "取消导出" ) ) ) {
                    diary_export = {};
                }
                return;
            }
            if( !diary_export.status.empty() ) {
                ImGui::TextWrapped( "%s", diary_export.status.c_str() );
            }
            const auto &entry = peer->diary_entry;
            const bool waiting = now < diary_wait || !peer->pending.empty();
            ImGui::BeginDisabled( waiting );
            if( !entry ) {
                if( yellow_button( fp3d_ui::text( "Load diary", "读取日记" ) ) ) {
                    request( "read", -1 );
                }
                ImGui::EndDisabled();
                return;
            }
            if( diary_draft ) {
                ImGui::TextUnformatted( diary_append ? fp3d_ui::text( "New entry", "新建日记" ) :
                                        entry->heading.c_str() );
                ImGui::InputTextMultiline( "##diary", &*diary_draft, ImVec2( -1, 190 * scale ) );
                if( yellow_button( fp3d_ui::text( "Save", "保存" ) ) ) {
                    request( diary_append ? "new" : "edit", diary_append ? -1 : entry->index );
                }
                ImGui::SameLine();
                if( yellow_button( fp3d_ui::text( "Cancel", "取消" ) ) ) {
                    diary_draft.reset();
                }
            } else if( diary_confirm ) {
                ImGui::TextWrapped( "%s", fp3d_ui::text( "Delete this entry permanently?", "确定永久删除这篇日记？" ) );
                if( yellow_button( fp3d_ui::text( "Delete entry", "确认删除" ) ) ) {
                    request( "delete", entry->index );
                }
                ImGui::SameLine();
                if( yellow_button( fp3d_ui::text( "Cancel", "取消" ) ) ) {
                    diary_confirm = false;
                }
            } else {
                if( yellow_button( fp3d_ui::text( "New entry", "新建日记" ) ) ) {
                    diary_append = true;
                    diary_draft.emplace();
                }
                ImGui::SameLine();
                if( yellow_button( fp3d_ui::text( "Reload", "重新读取" ) ) ) {
                    request( "read", -1 );
                }
                if( entry->count ) {
                    ImGui::SameLine();
                    if( yellow_button( fp3d_ui::text( "Edit", "编辑" ) ) ) {
                        diary_append = false;
                        diary_draft = entry->text;
                    }
                    ImGui::SameLine();
                    if( yellow_button( fp3d_ui::text( "Delete", "删除" ) ) ) {
                        diary_confirm = true;
                    }
                    if( yellow_button( fp3d_ui::text( "Export all entries to this computer", "导出全部日记到本机" ) ) ) {
                        diary_export.start( *peer, now );
                    }
                    if( entry->count > 1 ) {
                        if( yellow_button( fp3d_ui::text( "Previous", "上一篇" ) ) ) {
                            request( "read", ( entry->index + entry->count - 1 ) % entry->count );
                        }
                        ImGui::SameLine();
                        if( yellow_button( fp3d_ui::text( "Next", "下一篇" ) ) ) {
                            request( "read", ( entry->index + 1 ) % entry->count );
                        }
                    }
                }
            }
            ImGui::EndDisabled();
            if( !diary_draft && entry->count ) {
                ImGui::Separator();
                ImGui::TextWrapped( "%s", entry->heading.c_str() );
                ImGui::TextWrapped( "%s", entry->text.c_str() );
                ImGui::Separator();
                for( const auto &line : entry->changes ) {
                    ImGui::TextWrapped( "%s", remove_color_tags( line ).c_str() );
                }
            }
        }

        void guest_activities() {
            using fp3d_multiplayer::panel_action;
            using detail = fp3d_multiplayer::inventory_snapshot::detail;
            palette::title( fp3d_ui::text( "Vehicles and Activities", "车辆与活动" ) );
            if( !peer->activity_error.empty() ) {
                ImGui::TextWrapped( "%s", peer->activity_error.c_str() );
            }
            ImGui::BeginDisabled( !peer->pending.empty() || peer->activity_choice.has_value() );
            const auto action = [&]( const char *label, panel_action value ) {
                if( yellow_button( label ) ) {
                    peer->activity_error.clear();
                    peer->activity_choice = value;
                }
            };
            action( fp3d_ui::text( "Vehicle Controls", "车辆控制" ), panel_action::controls );
            action( fp3d_ui::text( "Wait", "等待" ), panel_action::wait );
            action( fp3d_ui::text( "Sleep", "睡眠" ), panel_action::sleep );
            if( ImGui::CollapsingHeader( fp3d_ui::text( "Read", "阅读" ) ) ) {
                bool any = false;
                for( size_t i = 0; i < peer->details.size() && i < view.entries.size(); ++i ) {
                    const auto flags = peer->details[i].actions;
                    if( !( flags & ( detail::skim | detail::read | detail::study ) ) ) {
                        continue;
                    }
                    any = true;
                    ImGui::PushID( static_cast<int>( i ) );
                    ImGui::TextWrapped( "%s", remove_color_tags( view.entries[i].name ).c_str() );
                    if( ( flags & ( detail::skim | detail::read ) ) &&
                        yellow_button( flags & detail::read ? fp3d_ui::text( "Read once", "阅读一次" ) :
                                       fp3d_ui::text( "Skim book", "浏览书籍" ) ) ) {
                        peer->request( i, "read" );
                    }
                    if( flags & detail::study ) {
                        for( const auto goal : realtime::study_goals ) {
                            if( yellow_button( realtime::study_label( goal ) ) ) {
                                peer->request( i, goal == realtime::reading_goal::book_limit ? "study_limit" : "study" );
                            }
                        }
                    }
                    ImGui::PopID();
                }
                if( !any ) {
                    ImGui::TextUnformatted( fp3d_ui::text( "No readable books on this page.", "本页没有可阅读的书籍。" ) );
                }
                ImGui::PushID( "reading" );
                item_page_buttons( false );
                ImGui::PopID();
            }
            action( fp3d_ui::text( "Cast on self / random target", "对自己或随机目标施法" ), panel_action::self_spell );
            action( fp3d_ui::text( "Cast on target", "对目标施法" ), panel_action::aim_spell );
            action( fp3d_ui::text( "Recast Last Spell", "再次施放上个法术" ), panel_action::recast );
            if( yellow_button( fp3d_ui::text( "Personal diary", "个人日记" ) ) ) {
                more_section = peer->more_section = 5;
                if( !peer->diary_entry ) {
                    peer->request_diary( "read", -1 );
                    diary_wait = std::chrono::steady_clock::now() + std::chrono::seconds( 2 );
                }
            }
            action( fp3d_ui::text( "Quick Actions", "快捷行动" ), panel_action::quick );
            if( more_section == 2 ) {
                if( yellow_button( fp3d_ui::text( "Action List", "行动列表" ) ) ) {
                    more_section = peer->more_section = 6;
                }
            } else {
                palette::title( fp3d_ui::text( "Movement and work", "移动与作业" ) );
                action( fp3d_ui::text( "Toggle running", "切换奔跑" ), panel_action::run );
                action( fp3d_ui::text( "Grab and drag", "抓取与拖拽" ), panel_action::grab );
                action( fp3d_ui::text( "At your feet · Stairs, hauling, zone work, workout",
                                       "脚下操作 · 楼梯、拖运、区域作业、健身" ), panel_action::feet );
                action( fp3d_ui::text( "Reload", "装填" ), panel_action::reload );
                action( fp3d_ui::text( "Nearby items", "附近物品" ), panel_action::pickup );
                if( ImGui::CollapsingHeader( fp3d_ui::text( "Food, drinks and medication", "食物、饮品和药物" ) ) ) {
                    ImGui::PushID( "consumables" );
                    peer_consume_menu();
                    item_page_buttons( false );
                    ImGui::PopID();
                }
                if( ImGui::CollapsingHeader( fp3d_ui::text( "Armor layers, mending and disassembly",
                                             "穿戴层次、修补与拆解" ) ) ) {
                    ImGui::PushID( "equipment" );
                    ImGui::TextDisabled( "%s", fp3d_ui::text( "Right-click an item for actions.", "右键物品查看可用操作。" ) );
                    for( size_t i = 0; i < peer->details.size() && i < view.entries.size(); ++i ) {
                        const auto &row = peer->details[i];
                        if( row.layer_options || !row.fixes.empty() || row.repeat_mending ||
                            ( row.actions & detail::disassemble ) ) {
                            item_card( i );
                        }
                    }
                    item_page_buttons( false );
                    ImGui::PopID();
                }
                const auto go = [&]( const char *label, int page, int section = 0 ) {
                    if( yellow_button( label ) ) {
                        remembered_page = page;
                        if( page == 7 ) {
                            more_section = peer->more_section = section;
                        }
                    }
                };
                palette::title( fp3d_ui::text( "Character and world", "人物与世界" ) );
                go( fp3d_ui::text( "Inventory", "背包" ), 0 );
                if( yellow_button( fp3d_ui::text( "Use Item", "使用物品" ) ) ) {
                    remembered_page = 0;
                    browser().active = true;
                }
                go( fp3d_ui::text( "Health, body and skills", "健康、身体与技能" ), 1 );
                go( fp3d_ui::text( "Mutations", "变异" ), mutations_page );
                go( fp3d_ui::text( "Bionics", "仿生插件" ), bionics_page );
                go( fp3d_ui::text( "Martial arts", "武术" ), styles_page );
                go( fp3d_ui::text( "Crafting", "制作" ), 2 );
                go( fp3d_ui::text( "Construction", "建造" ), 3 );
                go( fp3d_ui::text( "Map", "地图" ), 4 );
                go( fp3d_ui::text( "Missions", "任务" ), 5 );
                go( fp3d_ui::text( "Companions", "队友" ), 6 );
                go( fp3d_ui::text( "Bestiary", "图鉴" ), bestiary_page_index );
                go( fp3d_ui::text( "Messages", "消息" ), 7, 0 );
                go( fp3d_ui::text( "Morale, zones and factions", "士气、区域与阵营" ), 7, 1 );
                go( fp3d_ui::text( "Settings, rules and active mods", "设置、规则与当前模组" ), 7, 3 );
            }
            ImGui::EndDisabled();
        }

        void faction_records() {
            const auto &records = peer->records;
            if( ImGui::CollapsingHeader( fp3d_ui::text( "My camps", "我的营地" ) ) ) {
                if( records.camps.empty() ) {
                    ImGui::TextDisabled( "%s", _( "You have no camps" ) );
                }
                for( size_t i = 0; i < records.camps.size(); ++i ) {
                    const auto &[site, name, report] = records.camps[i];
                    const std::string key = site + "/" + name;
                    if( ImGui::TreeNode( key.c_str(), "%s  %s", name.c_str(), site.c_str() ) ) {
                        ImGui::TextWrapped( "%s", report.c_str() );
                        auto &draft = peer->camp_drafts.try_emplace( key, name ).first->second;
                        ImGui::InputText( fp3d_ui::text( "Camp name", "营地名称" ), &draft );
                        const bool valid = faction_reports::valid_camp_name( draft );
                        if( !valid ) {
                            ImGui::TextWrapped( "%s", _( "Enter a camp name (1 to 25 characters)." ) );
                        }
                        ImGui::BeginDisabled( !valid || draft == name || !peer->pending.empty() );
                        if( ImGui::Button( fp3d_ui::text( "Rename camp", "修改营地名称" ) ) ) {
                            peer->rename_camp( static_cast<int>( i ), draft );
                        }
                        ImGui::EndDisabled();
                        ImGui::TreePop();
                    }
                }
            }
            if( ImGui::CollapsingHeader( fp3d_ui::text( "Followers", "随从" ) ) ) {
                if( records.followers.empty() ) {
                    ImGui::TextDisabled( "%s", _( "You have no followers" ) );
                }
                for( const auto &[id, entry] : records.followers ) {
                    ImGui::PushID( id );
                    if( ImGui::TreeNode( "##follower", "%s", entry[0].c_str() ) ) {
                        ImGui::TextWrapped( "%s", entry[1].c_str() );
                        ImGui::BeginDisabled( !records.contacts.count( id ) || !peer->pending.empty() );
                        if( yellow_button( fp3d_ui::text( "Contact follower", "联络随从" ) ) ) {
                            peer->pending = fp3d_multiplayer::dialogue_request( peer->revision,
                                            peer->zone_revision, "contact", -1, id );
                        }
                        ImGui::EndDisabled();
                        ImGui::TreePop();
                    }
                    ImGui::PopID();
                }
            }
            if( ImGui::CollapsingHeader( fp3d_ui::text( "World lore", "世界传闻" ) ) ) {
                if( records.lore.empty() ) {
                    ImGui::TextWrapped( "%s", _( "You haven't learned anything about the world." ) );
                }
                for( const auto &key : records.lore ) {
                    const snippet_id id( key );
                    const auto title = SNIPPET.get_name_by_id( id );
                    if( title && ImGui::TreeNode( key.c_str(), "%s", title->translated().c_str() ) ) {
                        if( const auto body = SNIPPET.get_snippet_by_id( id ) ) {
                            cataimgui::draw_colored_text( body->translated(), c_light_gray,
                                                         ImGui::GetContentRegionAvail().x );
                        }
                        ImGui::TreePop();
                    }
                }
            }
            if( ImGui::CollapsingHeader( fp3d_ui::text( "Recorded sightings", "生物目击记录" ) ) ) {
                if( records.sightings.empty() ) {
                    ImGui::TextWrapped( "%s", _( "You haven't recorded sightings of any creatures.  Taking photos can be a good way to keep track of them." ) );
                }
                for( const auto &key : records.sightings ) {
                    const mtype_id id( key );
                    if( id.is_valid() && ImGui::TreeNode( key.c_str(), "%s  %s", id->sym.c_str(),
                                                         id->nname().c_str() ) ) {
                        const float width = ImGui::GetContentRegionAvail().x;
                        for( const auto &line : faction_reports::creature( *id ) ) {
                            cataimgui::draw_colored_text( line, c_light_gray, width );
                        }
                        ImGui::Spacing();
                        cataimgui::draw_colored_text( id->get_description(), c_light_gray, width );
                        ImGui::TreePop();
                    }
                }
            }
        }

        void more() {
            palette::title( fp3d_ui::text( "More Features", "更多功能" ) );
            const float width = ImGui::GetContentRegionAvail().x;
            const float height = std::max( 100.0f, ImGui::GetContentRegionAvail().y - 85 * scale );
            ImGui::BeginChild( fp3d_ui::text( "More Categories", "更多分类" ), ImVec2( width * .23f, height ), true );
            const char *sections[] = { fp3d_ui::text( "Message Log", "消息日志" ), fp3d_ui::text( "Zones and Factions", "区域与阵营" ), fp3d_ui::text( "Vehicles and Activities", "车辆与活动" ), fp3d_ui::text( "Settings and Rules", "设置与规则" ), fp3d_ui::text( "Sidebar Information", "侧栏信息" ) };
            for( int i = 0; i < ( peer ? 7 : 5 ); ++i ) {
                const char *name = i == 6 ? fp3d_ui::text( "Action List", "行动列表" ) :
                                   i == 5 ? fp3d_ui::text( "Diary", "个人日记" ) : sections[i];
                if( ImGui::Selectable( name, more_section == i ) ) {
                    more_section = i;
                    if( peer ) {
                        peer->more_section = i;
                        if( i == 5 && !peer->diary_entry ) {
                            peer->request_diary( "read", -1 );
                            diary_wait = std::chrono::steady_clock::now() + std::chrono::seconds( 2 );
                        }
                    }
                }
            }
            if( ImGui::Selectable( fp3d_ui::text( "My achievements", "我的成就" ), more_section == 7 ) ) {
                more_section = 7;
                if( peer ) {
                    peer->more_section = 7;
                }
            }
            ImGui::Separator();
            if( yellow_button( fp3d_ui::text( "Character and Skills", "人物与技能" ) ) ) {
                remembered_page = 1;
            }
            if( yellow_button( fp3d_ui::text( "Missions and Tracking", "任务与追踪" ) ) ) {
                remembered_page = 5;
            }
            ImGui::EndChild();
            ImGui::SameLine();
            ImGui::BeginChild( fp3d_ui::text( "More Content", "更多内容" ), ImVec2( 0, height ), true );
            if( more_section == 7 ) {
                const auto earned = peer ? peer->earned_achievements : realtime::earned_achievements( you );
                palette::title( fp3d_ui::text( "My achievements", "我的成就" ) );
                if( earned.empty() ) {
                    ImGui::TextDisabled( "%s", fp3d_ui::text( "No achievements yet.", "尚未解锁成就。" ) );
                }
                for( const auto &name : earned ) {
                    ImGui::BulletText( "%s", name.c_str() );
                }
            } else if( peer && ( more_section == 2 || more_section == 6 ) ) {
                guest_activities();
            } else if( peer && more_section == 5 ) {
                guest_diary();
            } else if( more_section == 0 ) {
                if( !messages_loaded || ( peer && ( messages.size() != peer->history.size() ||
                    ( !messages.empty() && ( messages.front().timestamp != peer->history.back().timestamp ||
                      messages.front().text != peer->history.back().text ||
                      messages.front().color != peer->history.back().color ) ) ) ) ) {
                    message_previews.clear();
                    messages = peer ? peer->history : Messages::recent_messages_with_color( 1000 );
                    std::reverse( messages.begin(), messages.end() );
                    for( auto &row : messages ) {
                        row.text = remove_color_tags( row.text );
                        auto preview = row.timestamp + "  " + row.text;
                        std::replace( preview.begin(), preview.end(), '\n', ' ' );
                        std::replace( preview.begin(), preview.end(), '\r', ' ' );
                        message_previews.push_back( utf8_truncate( preview, 180 ) );
                    }
                    messages_loaded = true;
                }
                ImGui::Text( fp3d_ui::text( "Last %d messages / Newest first", "最近 %d 条 / 最新在前" ), static_cast<int>( messages.size() ) );
                ImGui::SetNextItemWidth( -1 );
                ImGui::InputTextWithHint( "##消息搜索", fp3d_ui::text( "Search messages", "搜索消息" ), &message_search );
                std::vector<size_t> filtered;
                for( size_t i = 0; i < messages.size(); ++i ) {
                    if( lcmatch( messages[i].text, message_search ) ) {
                        filtered.push_back( i );
                    }
                }
                if( std::find( filtered.begin(), filtered.end(), selected_message ) == filtered.end() ) {
                    selected_message = filtered.empty() ? messages.size() : filtered.front();
                }
                ImGui::BeginChild( fp3d_ui::text( "Message List", "消息列表" ), ImVec2( 0, height * .4f ), true );
                set_inventory_font_scale();
                ImGuiListClipper clipper;
                clipper.Begin( static_cast<int>( filtered.size() ), ImGui::GetTextLineHeightWithSpacing() );
                while( clipper.Step() ) {
                    for( int n = clipper.DisplayStart; n < clipper.DisplayEnd; ++n ) {
                        const size_t index = filtered[n];
                        ImGui::PushID( static_cast<int>( index ) );
                        const auto position = ImGui::GetCursorScreenPos();
                        if( ImGui::Selectable( "##message", selected_message == index, 0,
                                               ImVec2( 0, ImGui::GetTextLineHeight() ) ) ) {
                            selected_message = index;
                        }
                        const auto color = cataimgui::imvec4_from_color( messages[index].color );
                        ImGui::GetWindowDrawList()->AddText( position, ImGui::GetColorU32( color ),
                                                             message_previews[index].c_str() );
                        ImGui::PopID();
                    }
                }
                ImGui::EndChild();
                ImGui::BeginChild( fp3d_ui::text( "Message Details", "消息详情" ), ImVec2( 0, -45 * scale ), true );
                set_inventory_font_scale();
                if( selected_message < messages.size() ) {
                    const auto &message = messages[selected_message];
                    ImGui::TextUnformatted( message.timestamp.c_str() );
                    ImGui::Separator();
                    cataimgui::draw_colored_text( message.text, message.color, ImGui::GetContentRegionAvail().x );
                } else {
                    ImGui::TextDisabled( fp3d_ui::text( "No matching messages", "没有匹配的消息" ) );
                }
                ImGui::EndChild();
                compatible( ACTION_MESSAGES, fp3d_ui::text( "Full Message History (Classic)", "完整消息记录（原版兼容）" ) );
            } else if( more_section == 4 ) {
                const auto &hud = peer ? peer->sidebar : fp3d_compositor::hud_data();
                ImGui::TextUnformatted( fp3d_ui::text( "Classic Sidebar Information", "原版右侧栏信息" ) );
                ImGui::Separator();
                ImGui::Text( fp3d_ui::text( "Status: %s", "状态：%s" ), hud.status.c_str() );
                ImGui::Text( fp3d_ui::text( "Time: %s", "时间：%s" ), hud.day_time.c_str() );
                ImGui::Text( fp3d_ui::text( "Temperature: %s", "温度：%s" ), hud.temperature.c_str() );
                ImGui::Text( fp3d_ui::text( "Mission: %s", "任务：%s" ), hud.mission.c_str() );
                ImGui::Separator();
                palette::title( fp3d_ui::text( "Hotbar", "快捷栏" ) );
                for( size_t i = 0; i < hud.slots.size(); ++i ) {
                    ImGui::Text( "%d  %s", static_cast<int>( i + 1 ), hud.slots[i].c_str() );
                }
                ImGui::Separator();
                palette::title( fp3d_ui::text( "Recent Messages", "最近消息" ) );
                for( const auto &message : hud.messages ) {
                    cataimgui::draw_colored_text( message.text, message.color, ImGui::GetContentRegionAvail().x );
                }
            } else if( peer && more_section == 1 && peer->editing_zone ) {
                guest_zone_editor();
            } else if( peer && more_section == 1 ) {
                palette::title( fp3d_ui::text( "Shared and personal zones", "共享区域与个人区域" ) );
                if( yellow_button( fp3d_ui::text( "Create shared zone", "新建共享区域" ) ) ) {
                    confirm_zone_remove = zone_second_corner = false;
                    peer->edit_zone( -1 );
                }
                ImGui::SameLine();
                if( yellow_button( fp3d_ui::text( "Create personal zone", "新建个人区域" ) ) ) {
                    confirm_zone_remove = zone_second_corner = false;
                    peer->edit_zone( -1, true );
                }
                // A mouse release must not commit a press on a replaced zone.
                ImGui::PushID( std::to_string( peer->zone_revision ).c_str() );
                for( size_t i = 0; i < peer->zone_names.size(); ++i ) {
                    const auto &zone = peer->zone_names[i];
                    if( peer->editable_zones.count( i ) && zone.size() >= 4 ) {
                        ImGui::PushID( static_cast<int>( i ) );
                        bool enabled = zone.compare( 0, 4, "[+] " ) == 0;
                        if( ImGui::Checkbox( "##zone", &enabled ) ) {
                            peer->toggle_zone( static_cast<int>( i ) );
                        }
                        ImGui::SameLine();
                        if( ImGui::SmallButton( fp3d_ui::text( "Edit", "编辑" ) ) ) {
                            confirm_zone_remove = zone_second_corner = false;
                            peer->edit_zone( static_cast<int>( i ) );
                        }
                        ImGui::PopID();
                        ImGui::SameLine();
                        ImGui::TextWrapped( "%s", zone.substr( 4 ).c_str() );
                    } else {
                        ImGui::TextWrapped( "%s", zone.c_str() );
                    }
                }
                ImGui::PopID();
                faction_records();
                palette::title( fp3d_ui::text( "Known factions", "已知阵营" ) );
                for( const auto &report : peer->faction_names ) {
                    ImGui::Separator();
                    ImGui::TextWrapped( "%s", report.c_str() );
                }
                palette::title( fp3d_ui::text( "Morale Details", "士气详情" ) );
                ImGui::Text( fp3d_ui::text( "Total morale %d", "总士气 %d" ), peer->morale_level );
                for( const auto &row : peer->morale_rows ) {
                    ImGui::TextWrapped( "%+d  %s", row.second, row.first.c_str() );
                }
            } else {
                if( !peer ) {
                    ImGui::TextUnformatted( fp3d_ui::text( "These features open their classic menus.", "本组功能使用原版兼容界面" ) );
                }
                ImGui::Separator();
                if( more_section == 1 ) {
                    compatible( ACTION_MORALE, fp3d_ui::text( "Morale Details", "士气详情" ) );
                    compatible( ACTION_ZONES, fp3d_ui::text( "Zone Manager", "区域管理" ) );
                    compatible( ACTION_FACTIONS, fp3d_ui::text( "Faction Information", "阵营信息" ) );
                } else if( more_section == 2 ) {
                    compatible( ACTION_CONTROL_VEHICLE, fp3d_ui::text( "Vehicle Controls", "车辆控制" ) );
                    compatible( ACTION_WAIT, fp3d_ui::text( "Wait", "等待" ) );
                    compatible( ACTION_SLEEP, fp3d_ui::text( "Sleep", "睡眠" ) );
                    compatible( ACTION_READ, fp3d_ui::text( "Read", "阅读" ) );
                    if( live_world ) {
                        compatible( ACTION_CAST_SPELL, fp3d_ui::text( "Cast a Spell", "施放法术" ) );
                        compatible( ACTION_RECAST_SPELL, fp3d_ui::text( "Recast Last Spell", "再次施放上个法术" ) );
                    }
                    compatible( ACTION_DIARY, fp3d_ui::text( "Diary", "日记" ) );
                    compatible( ACTION_ACTIONMENU, fp3d_ui::text( "Full Action List", "完整行动列表" ) );
                } else {
                    compatible( ACTION_KEYBINDINGS, fp3d_ui::text( "2D / 3D Keybindings", "2D / 3D 按键设置" ) );
                    ImGui::Separator();
                    ImGui::TextUnformatted( fp3d_ui::text( "Interact / Pickup / Reload Hold Time", "互动 / 拾取 / 换弹长按时间" ) );
                    auto &gestures = fp3d_input::world_gestures();
                    int hold_delay = static_cast<int>( gestures.hold_delay() );
                    ImGui::SetNextItemWidth( -1 );
                    if( ImGui::SliderInt( "##3D长按时间", &hold_delay, 100, 1000, fp3d_ui::text( "%d ms", "%d 毫秒" ) ) ) {
                        gestures.set_hold_delay( hold_delay );
                    }
                    if( yellow_button( fp3d_ui::text( "Reset to 250 ms", "恢复250毫秒" ) ) ) {
                        gestures.set_hold_delay( 250 );
                    }
                    ImGui::TextWrapped( fp3d_ui::text( "This setting applies until you exit the game.", "此设置在本次启动期间有效。" ) );
                    ImGui::Separator();
                    compatible( ACTION_OPTIONS, fp3d_ui::text( "Game Settings", "游戏设置" ) );
                    if( peer ) {
                        const auto focus = std::exchange( peer->focus_setting, ACTION_NULL );
                        if( focus == ACTION_AUTOPICKUP ) {
                            ImGui::SetScrollHereY( 0.f );
                            ImGui::SetNextItemOpen( true );
                        }
                        guest_pickup_rules();
                        if( focus == ACTION_AUTONOTES ) {
                            ImGui::SetScrollHereY( 0.f );
                        }
                        guest_note_rules();
                        if( focus == ACTION_COLOR ) {
                            ImGui::SetScrollHereY( 0.f );
                            ImGui::SetNextItemOpen( true );
                        }
                    } else {
                        compatible( ACTION_AUTOPICKUP, fp3d_ui::text( "Auto Pickup Rules", "自动拾取规则" ) );
                        compatible( ACTION_AUTONOTES, fp3d_ui::text( "Auto Note Rules", "自动标记规则" ) );
                    }
                    if( !live_world ) {
                        compatible( ACTION_SAFEMODE, fp3d_ui::text( "Safe Mode Rules", "安全模式规则" ) );
                    }
                    if( peer ) {
                        guest_colors();
                    } else {
                        compatible( ACTION_COLOR, fp3d_ui::text( "Color Settings", "颜色设置" ) );
                    }
                    if( peer && !peer->room_mods.empty() ) {
                        palette::title( fp3d_ui::text( "Active World Mods", "当前世界模组" ) );
                        for( const auto &id : peer->room_mods ) {
                            ImGui::TextWrapped( "%s", id.is_valid() ? id->name().c_str() : id.str().c_str() );
                        }
                    }
                    compatible( ACTION_WORLD_MODS, peer ? fp3d_ui::text( "Browse active mods", "浏览当前模组" ) :
                                fp3d_ui::text( "Active World Mods", "当前世界模组" ) );
                    compatible( ACTION_HELP, fp3d_ui::text( "Help", "帮助" ) );
                }
            }
            ImGui::EndChild();
        }
        void magiclysm_page() {
            palette::title( fp3d_ui::text( "Magiclysm", "大魔法" ) );
            const bool enabled = peer ? std::any_of( peer->room_mods.begin(), peer->room_mods.end(),
            []( const mod_id &id ) { return id.str() == "magiclysm"; } ) : magiclysm_enabled();
            if( !enabled ) {
                ImGui::TextDisabled( "%s", fp3d_ui::text( "Magiclysm is not enabled in this world.",
                                                            "当前世界未启用大魔法模组。" ) );
                return;
            }
            const auto local = peer ? fp3d_spell_mode::book{} : fp3d_spell_mode::capture( you );
            const auto &book = peer ? peer->spell_book : local;
            ImGui::Text( "%s %d / %d", fp3d_ui::text( "Mana", "法力" ), book.mana, book.maximum );
            ratio_bar( book.maximum > 0 ? static_cast<float>( book.mana ) / book.maximum : 0.f,
                       book.mana > 0 ? palette::normal : palette::danger );
            if( live_world ) {
                if( ImGui::Button( fp3d_ui::text( "Return to weapon", "切回武器" ) ) ) {
                    fp3d_spell_mode::selected.reset();
                    is_open = false;
                }
                ImGui::SameLine();
                ImGui::TextWrapped( "%s", fp3d_ui::text( "Hold RMB and click LMB to lock a monster, then hold LMB to cast. For ground or self, hold LMB directly. Release LMB early to cancel.",
                                    "按住右键，单击左键锁定怪物，再长按左键施法。对地或自身直接长按。读条后可松开右键，提前松开左键取消。" ) );
            }
            if( !peer ) {
                compatible( ACTION_CAST_SPELL, live_world ? fp3d_ui::text( "Original spell menu", "原版施法菜单" ) :
                            fp3d_ui::text( "Cast a Spell", "施放法术" ) );
                ImGui::SameLine();
                compatible( ACTION_RECAST_SPELL, fp3d_ui::text( "Recast Last Spell", "再次施放上个法术" ) );
            }
            ImGui::Separator();
            palette::title( live_world ? fp3d_ui::text( "Spells and equipment", "已学法术与装备" ) :
                            fp3d_ui::text( "Known Spells", "已学法术" ) );
            if( live_world ) {
                ImGui::TextWrapped( "%s", fp3d_ui::text(
                                        "Wield a wand, magic weapon, targeted flask or doll, or wear a spellcasting bracelet or bracer.",
                                        "手持法杖、魔法武器、指向性药瓶或召唤人偶，或戴上可施法的手镯、护臂，即可选择对应法术。" ) );
            }
            if( book.spells.empty() ) {
                ImGui::TextWrapped( "%s", fp3d_ui::text( "No known spells. Use a spellbook from your inventory to study.",
                                    "尚未学会法术。可在背包中使用法术书进行研习。" ) );
                return;
            }
            auto &spell_search = peer ? peer->spell_search : local_spell_search;
            auto &favorite_spells_only = peer ? peer->favorite_spells_only : local_favorite_spells_only;
            ImGui::SetNextItemWidth( std::min( 450 * scale, ImGui::GetContentRegionAvail().x * 0.6f ) );
            ImGui::InputTextWithHint( "##spell_search", fp3d_ui::text( "Search spell, class or ID",
                                      "搜索法术、流派或 ID" ), &spell_search );
            ImGui::SameLine();
            ImGui::Checkbox( fp3d_ui::text( "Favorites only", "只看收藏" ), &favorite_spells_only );
            ImGui::BeginChild( "##magiclysm_spells", ImVec2( 0, 0 ), true );
            const scoped_rng_restore preserve;
            bool found = false;
            for( const auto &row : book.spells ) {
                if( favorite_spells_only && !row.favorite ) {
                    continue;
                }
                const spell_id id( row.id );
                const spell sp( id );
                const bool wand = !row.wand.empty();
                const bool dose = wand && realtime::aimed_consumable( row.wand );
                const bool doll = dose && row.wand.compare( 0, 13, "animist_doll_" ) == 0;
                const std::string name = !wand ? sp.name() :
                                         ( doll ? fp3d_ui::text( "Doll · ", "人偶 · " ) :
                                           dose ? fp3d_ui::text( "Flask · ", "药瓶 · " ) :
                                           realtime::aimed_wearable( row.wand ) ? fp3d_ui::text( "Worn · ", "穿戴 · " ) :
                                           realtime::aimed_weapon( row.wand ) ? fp3d_ui::text( "Weapon · ", "武器 · " ) :
                                           fp3d_ui::text( "Wand · ", "法杖 · " ) ) + sp.name();
                const trait_id school = sp.spell_class();
                const std::string group = school.str() != "NONE" && school.is_valid() ? school->name() :
                                          fp3d_ui::text( "Classless", "无流派" );
                if( !spell_search.empty() && !lcmatch( name, spell_search ) && !lcmatch( group, spell_search ) &&
                    !lcmatch( row.id, spell_search ) ) {
                    continue;
                }
                found = true;
                const std::string price = std::to_string( row.cost ) + " " +
                                          ( dose ? fp3d_ui::text( "unit", "份" ) :
                                            wand ? fp3d_ui::text( "charge", "充能" ) : sp.energy_string() );
                const std::string label = name + " · " + ( wand ? item::nname( itype_id( row.wand ) ) : group );
                ImGui::PushID( wand ? row.wand.c_str() : row.id.c_str() );
                if( !wand && ImGui::SmallButton( row.favorite ? "★##favorite" : "☆##favorite" ) ) {
                    if( peer ) {
                        peer->ability( "spell_favorite", row.id, 0, !row.favorite );
                    } else {
                        you.magic->toggle_favorite( id );
                    }
                }
                if( !wand && ImGui::IsItemHovered() ) {
                    ImGui::SetTooltip( "%s", row.favorite ? fp3d_ui::text( "Remove favorite", "取消收藏" ) :
                                       fp3d_ui::text( "Add favorite", "收藏法术" ) );
                }
                if( !wand ) {
                    ImGui::SameLine();
                }
                if( live_world && row.available ) {
                    auto &keys = fp3d_spell_mode::shortcuts;
                    const auto bound = std::find_if( keys.begin(), keys.end(), [&]( const auto &key ) {
                        return key && key->id == row.id && key->wand == row.wand;
                    } );
                    const auto shortcut = bound == keys.end() ?
                                          std::string( fp3d_ui::text( "Bind", "快捷键" ) ) :
                                          "[" + std::to_string( 1 + ( bound - keys.begin() ) ) + "]";
                    if( ImGui::SmallButton( shortcut.c_str() ) ) {
                        ImGui::OpenPopup( "SpellShortcut" );
                    }
                    if( ImGui::BeginPopup( "SpellShortcut" ) ) {
                        ImGui::TextDisabled( "%s", fp3d_ui::text( "Saved for this character, overrides item keys",
                                             "为此角色保存，优先于同号物品键" ) );
                        for( int k = 0; k < 8; ++k ) {
                            const std::string key = std::to_string( k + 1 ) + "  " +
                                                    ( keys[k] ? keys[k]->name : "-" );
                            if( ImGui::MenuItem( key.c_str() ) ) {
                                if( bound != keys.end() ) {
                                    bound->reset();
                                }
                                keys[k] = fp3d_spell_mode::selection{ row, name, price };
                                if( !fp3d_spell_mode::save_shortcuts() ) {
                                    action_message = fp3d_ui::text( "Cannot save spell keys.", "法术快捷键保存失败。" );
                                }
                            }
                        }
                        if( bound != keys.end() && ImGui::MenuItem( fp3d_ui::text( "Unbind", "解除绑定" ) ) ) {
                            bound->reset();
                            if( !fp3d_spell_mode::save_shortcuts() ) {
                                action_message = fp3d_ui::text( "Cannot save spell keys.", "法术快捷键保存失败。" );
                            }
                        }
                        ImGui::EndPopup();
                    }
                    ImGui::SameLine();
                    if( ImGui::Selectable( label.c_str(), fp3d_spell_mode::selected &&
                                           fp3d_spell_mode::selected->id == row.id && fp3d_spell_mode::selected->wand == row.wand ) ) {
                        fp3d_abilities::aimed_mutation.reset();
                        fp3d_spell_mode::selected = fp3d_spell_mode::selection{ row, name, price };
                        is_open = false;
                    }
                } else {
                    ImGui::Text( "%s%s", label.c_str(), row.available ? "" :
                                 fp3d_ui::text( "  (Unavailable in multiplayer)", "  （当前联机不可用）" ) );
                }
                if( ImGui::IsItemHovered() ) {
                    ImGui::SetTooltip( "%s", sp.description().c_str() );
                }
                ImGui::TextDisabled( fp3d_ui::text( "Lv.%d · %s · %d moves · Range %d · Failure %d%%",
                                     "等级 %d · %s · %d 行动点 · 射程 %d · 失败率 %d%%" ),
                                     row.level, price.c_str(), row.moves, row.range, row.failure );
                ImGui::Separator();
                ImGui::PopID();
            }
            if( !found ) {
                ImGui::TextDisabled( "%s", fp3d_ui::text( "No matching spells.", "没有符合条件的法术。" ) );
            }
            ImGui::EndChild();
        }
        void bestiary_page() {
            if( !bestiary_loaded ) {
                bestiary = fp3d_bestiary::load_catalog();
                bestiary_loaded = true;
            }
            palette::title( fp3d_ui::text( "Bestiary / Creatures Loaded in This World", "怪物图鉴 / 当前世界已加载的怪物" ) );
            ImGui::SameLine();
            ImGui::TextDisabled( fp3d_ui::text( "(%d types, including animals, machines, and mod creatures)", "(%d 种，包含动物、机械与模组生物)" ), static_cast<int>( bestiary.size() ) );
            ImGui::SetNextItemWidth( std::min( 450 * scale, ImGui::GetContentRegionAvail().x ) );
            ImGui::InputTextWithHint( "##图鉴搜索", fp3d_ui::text( "Search localized names or monster IDs", "搜索当前语言的怪物名称或 monster ID" ), &bestiary_search );

            // The save's tracker already includes kills credited to the player and followers.
            const auto kills_for = [&]( const mtype_id &id ) {
                if( !peer ) {
                    return g->get_kill_tracker().kill_count( id );
                }
                const auto found = peer->kills.find( id.str() );
                return found == peer->kills.end() ? 0 : found->second;
            };
            std::array<int, 12> counts{};
            counts[0] = static_cast<int>( bestiary.size() );
            for( const auto &entry : bestiary ) {
                ++counts[entry.category];
            }
            const char *kills_label = fp3d_ui::text( "Recent Kills", "最近击杀" );
            const auto draw_categories = [&]() {
                if( ImGui::Selectable( kills_label, bestiary_category == bestiary_kills_category ) ) {
                    bestiary_category = bestiary_kills_category;
                }
                ImGui::Separator();
                for( int category = 0; category < static_cast<int>( counts.size() ); ++category ) {
                    const std::string label = std::string( fp3d_bestiary::category_name( category ) ) +
                                              " (" + std::to_string( counts[category] ) + ")";
                    if( ImGui::Selectable( label.c_str(), bestiary_category == category ) ) {
                        bestiary_category = category;
                    }
                }
            };

            const ImVec2 area = ImGui::GetContentRegionAvail();
            const bool narrow = area.x < 800 * scale;
            if( narrow ) {
                ImGui::SetNextItemWidth( -1 );
                const char *category_label = bestiary_category == bestiary_kills_category ? kills_label :
                                             fp3d_bestiary::category_name( bestiary_category );
                if( ImGui::BeginCombo( "##图鉴分类", category_label ) ) {
                    draw_categories();
                    ImGui::EndCombo();
                }
            } else {
                ImGui::BeginChild( fp3d_ui::text( "Bestiary Categories", "图鉴分类" ), ImVec2( 155 * scale, area.y ), true );
                draw_categories();
                ImGui::EndChild();
                ImGui::SameLine();
            }

            const bool show_kills = bestiary_category == bestiary_kills_category;
            int killed_types = 0;
            int total_kills = 0;
            std::vector<size_t> filtered;
            filtered.reserve( bestiary.size() );
            for( size_t i = 0; i < bestiary.size(); ++i ) {
                const auto &entry = bestiary[i];
                if( show_kills ) {
                    const int kills = kills_for( entry.type->id );
                    if( kills <= 0 ) {
                        continue;
                    }
                    ++killed_types;
                    total_kills += kills;
                } else if( bestiary_category != 0 && entry.category != bestiary_category ) {
                    continue;
                }
                if( bestiary_search.empty() || lcmatch( entry.name, bestiary_search ) ||
                    lcmatch( entry.id, bestiary_search ) ) {
                    filtered.push_back( i );
                }
            }

            if( !filtered.empty() && std::none_of( filtered.begin(), filtered.end(), [&]( size_t index ) {
            return bestiary[index].id == bestiary_selected_id;
            } ) ) {
                bestiary_selected_id = bestiary[filtered.front()].id;
            }

            const ImVec2 content = ImGui::GetContentRegionAvail();
            const bool vertical = content.x < 640 * scale;
            const float list_height = vertical ? std::max( 95.f, content.y * .38f ) : content.y;
            ImGui::BeginChild( fp3d_ui::text( "Creature List", "怪物目录" ), ImVec2( vertical ? 0 : content.x * .39f, list_height ), true );
            if( show_kills ) {
                ImGui::TextWrapped( fp3d_ui::text( "This save: %d creature types, %d total kills",
                                                  "本存档：%d 种怪物，累计击杀 %d 只" ),
                                    killed_types, total_kills );
            }
            ImGui::Text( fp3d_ui::text( "%d results", "筛选结果 %d" ), static_cast<int>( filtered.size() ) );
            ImGui::Separator();
            if( filtered.empty() ) {
                ImGui::TextDisabled( show_kills && killed_types == 0 ?
                                     fp3d_ui::text( "No creature kills recorded in this save.",
                                                    "本存档还没有怪物击杀记录。" ) :
                                     fp3d_ui::text( "No matching creatures", "没有匹配的怪物" ) );
            }
            const float line_height = ImGui::GetTextLineHeightWithSpacing();
            const float row_height = line_height * 2 + 6 * scale;
            ImGuiListClipper clipper;
            clipper.Begin( static_cast<int>( filtered.size() ), row_height + ImGui::GetStyle().ItemSpacing.y );
            while( clipper.Step() ) {
                for( int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row ) {
                    const auto &entry = bestiary[filtered[row]];
                    ImGui::PushID( entry.id.c_str() );
                    if( ImGui::Selectable( "##怪物", bestiary_selected_id == entry.id, 0,
                                           ImVec2( 0, row_height ) ) ) {
                        bestiary_selected_id = entry.id;
                    }
                    const ImVec2 item_min = ImGui::GetItemRectMin();
                    ImDrawList *draw = ImGui::GetWindowDrawList();
                    draw->AddText( ImVec2( item_min.x + 6 * scale, item_min.y + 2 * scale ),
                                   ImGui::GetColorU32( ImGuiCol_Text ), entry.name.c_str() );
                    const std::string count_text = fp3d_ui::text( "Kills: ", "击杀数：" ) +
                                                   std::to_string( kills_for( entry.type->id ) );
                    draw->AddText( ImVec2( item_min.x + 6 * scale,
                                            item_min.y + 2 * scale + line_height ),
                                   palette::danger, count_text.c_str() );
                    if( ImGui::IsItemHovered() ) {
                        ImGui::SetTooltip( "%s", entry.id.c_str() );
                    }
                    ImGui::PopID();
                }
            }
            ImGui::EndChild();

            if( !vertical ) {
                ImGui::SameLine();
            }
            ImGui::BeginChild( fp3d_ui::text( "Creature Profile", "怪物档案" ), ImVec2( 0, 0 ), true );
            const auto selected = std::find_if( bestiary.begin(), bestiary.end(), [&]( const auto &entry ) {
                return entry.id == bestiary_selected_id;
            } );
            if( selected != bestiary.end() &&
                std::find( filtered.begin(), filtered.end(), static_cast<size_t>( selected - bestiary.begin() ) ) != filtered.end() ) {
                const mtype &mon = *selected->type;
                if( bestiary_icon_id != selected->id ) {
                    fp3d_snapshot::sprite sprite;
                    sprite.kind = fp3d_snapshot::sprite_kind::monster;
                    sprite.id = selected->id;
                    bestiary_icon = fp3d_materials::item_icon( sprite );
                    bestiary_icon_id = selected->id;
                }
                if( bestiary_icon ) {
                    ImGui::Image( reinterpret_cast<ImTextureID>( bestiary_icon.get() ),
                                  ImVec2( 110 * scale, 110 * scale ) );
                    ImGui::SameLine();
                }
                ImGui::BeginGroup();
                ImGui::TextWrapped( "%s", selected->name.c_str() );
                ImGui::TextColored( palette::color( palette::danger ),
                                    fp3d_ui::text( "Kills: %d", "击杀数：%d" ), kills_for( mon.id ) );
                ImGui::TextDisabled( "%s", selected->id.c_str() );
                ImGui::Text( fp3d_ui::text( "Category: %s", "分类：%s" ), fp3d_bestiary::category_name( selected->category ) );
                ImGui::EndGroup();
                ImGui::Separator();
                const std::string description = remove_color_tags( mon.get_description() );
                ImGui::TextWrapped( "%s", description.empty() ? fp3d_ui::text( "This creature has no description.", "此怪物没有说明文本。" ) : description.c_str() );
                ImGui::Separator();
                ImGui::Text( fp3d_ui::text( "HP %d     Speed %d", "生命值 %d     速度 %d" ), mon.hp, mon.speed );
                ImGui::Text( fp3d_ui::text( "Difficulty %d     Aggression %d", "内部难度 %d     攻击倾向 %d" ), mon.difficulty, mon.agro );
                ImGui::Text( fp3d_ui::text( "Melee Skill %d     Dodge %d", "近战技能 %d     闪避 %d" ), mon.melee_skill, mon.sk_dodge );
                ImGui::Text( fp3d_ui::text( "Day Vision %d     Night Vision %d", "日间视觉 %d     夜间视觉 %d" ), mon.vision_day, mon.vision_night );
                ImGui::TextWrapped( fp3d_ui::text( "Default Faction: %s", "默认阵营：%s" ), mon.default_faction.str().c_str() );
                if( !mon.special_attacks_names.empty() ) {
                    ImGui::Separator();
                    ImGui::TextUnformatted( fp3d_ui::text( "Special Attacks / Behavior IDs", "特殊攻击 / 行为标识" ) );
                    for( const std::string &ability : mon.special_attacks_names ) {
                        ImGui::BulletText( "%s", ability.c_str() );
                    }
                }
                ImGui::Separator();
                ImGui::TextDisabled( fp3d_ui::text( "Stats come from this world's loaded creature definitions, including mod overrides and inherited data.", "数值来自当前世界加载完成后的怪物定义；包含模组覆盖、JSON 继承。" ) );
                ImGui::TextDisabled( fp3d_ui::text( "Browsing costs no turns. Listed HP is a base stat, not the health of an individual creature.", "此页仅供查询，不消耗回合；不代表当前目标的实时生命值。" ) );
            } else {
                ImGui::TextDisabled( fp3d_ui::text( "Select a creature on the left to see its profile.", "从左侧列表选择一个怪物以查看资料。" ) );
            }
            ImGui::EndChild();
        }

        void sidebar_page() {
            const auto &hud = peer ? peer->sidebar : fp3d_compositor::hud_data();
            ImGui::BeginChild( fp3d_ui::text( "Sidebar Information Contents", "侧栏信息内容" ), ImVec2( 0, 0 ), true );
            palette::title( fp3d_ui::text( "Classic Sidebar Information", "原版右侧栏信息" ) );
            fp3d_multiplayer::character_profile local;
            if( !peer ) {
                local.capture_sidebar( you );
            }
            const auto &layout = peer ? peer->profile : local;
            const bool show_minimap = layout.sidebar_map;
            if( !layout.sidebar_name.empty() ) {
                ImGui::TextDisabled( "%s", layout.sidebar_name.c_str() );
                for( const auto &value : layout.sidebar_rows ) {
                    cataimgui::draw_colored_text( value, c_light_gray );
                }
            } else if( peer ) {
                character_status_overview();
            } else {
                ImGui::TextDisabled( fp3d_ui::text( "The classic sidebar hasn't loaded yet.", "原版侧栏尚未加载。" ) );
            }
            if( !hud.mission.empty() ) {
                ImGui::Separator();
                ImGui::TextWrapped( fp3d_ui::text( "Mission Target: %s", "任务目标：%s" ), hud.mission.c_str() );
            }
            ImGui::Separator();
            palette::title( fp3d_ui::text( "Hotbar", "快捷栏" ) );
            for( size_t i = 0; i < hud.slots.size(); ++i ) {
                ImGui::TextWrapped( "%d  %s", static_cast<int>( i + 1 ), hud.slots[i].c_str() );
            }
            const bool show_map = peer ? ( show_minimap || layout.sidebar_name.empty() ) &&
                                  !peer->minimap.actors.empty() : show_minimap && tilecontext;
            const auto &renderer = panel_renderer ? *panel_renderer : get_sdl_renderer();
            if( show_map && renderer ) {
                constexpr int map_width = 320;
                constexpr int map_height = 192;
                if( !sidebar_minimap ) {
                    sidebar_minimap = CreateTexture( renderer, SDL_PIXELFORMAT_ARGB8888,
                                                     SDL_TEXTUREACCESS_TARGET, map_width, map_height );
                }
                if( sidebar_minimap ) {
                    // Redraw for both live motion and the native hostile beacon pulse.
                    const auto now = std::chrono::steady_clock::now();
                    if( now >= redraw_minimap ) {
                        redraw_minimap = now + std::chrono::milliseconds( 80 );
                        if( peer ) {
                            if( !observed_map ) {
                                sidebar_geometry = std::make_unique<DefaultGeometryRenderer>();
                                observed_map = std::make_unique<pixel_minimap>( renderer, sidebar_geometry );
                                observed_map->set_settings( pixel_minimap_settings::from_options() );
                            }
                            observed_map->set_type( tilecontext && tilecontext->is_valid() &&
                                                    tilecontext->is_isometric() ?
                                                    pixel_minimap_type::iso : pixel_minimap_type::ortho );
                            observed_map->draw_observed( { 0, 0, map_width, map_height }, peer->minimap,
                                                         sidebar_minimap.get() );
                        } else {
                            tilecontext->draw_minimap( point::zero, you.pos_bub( here ),
                                                       map_width, map_height, sidebar_minimap.get() );
                        }
                    }
                    ImGui::Separator();
                    palette::title( fp3d_ui::text( "Pixel Minimap", "像素小地图" ) );
                    const float width = std::min( map_width * scale, ImGui::GetContentRegionAvail().x );
                    ImGui::Image( reinterpret_cast<ImTextureID>( sidebar_minimap.get() ),
                                  ImVec2( width, width * map_height / map_width ) );
                }
            }
            ImGui::Separator();
            palette::title( fp3d_ui::text( "Recent Messages", "最近消息" ) );
            if( peer ) {
                for( const auto &message : hud.messages ) {
                    cataimgui::draw_colored_text( message.text, message.color, ImGui::GetContentRegionAvail().x );
                }
            } else {
                for( const auto &message : Messages::recent_messages_with_color( 100 ) ) {
                    cataimgui::draw_colored_text( message.timestamp + "  " + message.text,
                                                 message.color, ImGui::GetContentRegionAvail().x );
                }
            }
            ImGui::EndChild();
        }
        void draw_realtime_medication_options( const bodypart_id &part ) {
            if( !ImGui::BeginMenu( fp3d_ui::text( "Use Medication…", "使用药品…" ), !activity_pending ) ) {
                return;
            }
            const auto supplies = peer ? std::vector<item_location>{} :
                                  firstaid_activity_actor::realtime_supplies( you );
            bool offered = false;
            for( size_t i = 0; i < view.entries.size(); ++i ) {
                const auto &row = view.entries[i];
                ImGui::PushID( static_cast<int>( i ) );
                if( peer && i < peer->details.size() ) {
                    const auto &detail = peer->details[i];
                    const auto &parts = peer->profile.parts;
                    const auto target = std::find( parts.begin(), parts.end(), part );
                    const bool treat = target != parts.end() &&
                                       std::find( detail.treatment.begin(), detail.treatment.end(), part ) !=
                                       detail.treatment.end();
                    const bool dose = detail.actions & fp3d_multiplayer::inventory_snapshot::detail::dose;
                    offered |= treat || dose;
                    if( ( treat || dose ) && ImGui::MenuItem( row.name.c_str() ) ) {
                        if( treat ) {
                            peer->request( i, "treat", static_cast<int>( target - parts.begin() ) );
                        } else {
                            peer->request( i, "consume" );
                        }
                    }
                } else if( !peer && row.location && row.location.held_by( you ) &&
                           std::find( supplies.begin(), supplies.end(), row.location ) != supplies.end() ) {
                    const auto &loc = row.location;
                    const auto parts = loc->type->can_use( "heal" ) ?
                                       firstaid_activity_actor::realtime_parts( you, loc ) :
                                       std::vector<bodypart_id>{};
                    const bool treat = std::find( parts.begin(), parts.end(), part ) != parts.end();
                    const bool dose = loc->is_medication() &&
                                      consume_activity_actor::supports_realtime_consumption( *loc );
                    offered |= treat || dose;
                    if( ( treat || dose ) && ImGui::MenuItem( row.name.c_str() ) ) {
                        if( treat ) {
                            pending_treatment = self_treatment{ loc, part.id() };
                        } else {
                            submit( fp3d_inventory::operation_kind::use, i, {}, 1 );
                        }
                    }
                }
                ImGui::PopID();
            }
            if( !offered ) {
                ImGui::TextDisabled( "%s", fp3d_ui::text( "No suitable medicine in your inventory.",
                                     "随身没有适用的药品。" ) );
            }
            ImGui::EndMenu();
        }

        void compatible( action_id action, const char *label ) {
            if( peer ) {
                if( ( action == ACTION_DEBUG || action == ACTION_KEYBINDINGS ||
                      action == ACTION_OPTIONS || action == ACTION_HELP ||
                      ( action == ACTION_WORLD_MODS && !peer->room_mods.empty() ) ) &&
                    yellow_button( label ) ) {
                    peer->local_menu = action;
                }
                return;
            }
            if( live_world && action != ACTION_ACTIONMENU && !realtime::native_menu_action( action ) &&
                !realtime::settings_menu_action( action ) ) {
                return;
            }
            if( yellow_button( label ) ) {
                if( direct_action_completed ) {
                    action_message = fp3d_ui::text( "Close the panel first to finish pending placement actions.", "请先关闭面板并结算已完成的放置操作。" );
                    return;
                }
                fp3d_inventory::operation request;
                request.kind = fp3d_inventory::operation_kind::native;
                request.native_action = action;
                result = std::move( request );
                is_open = false;
            }
        }
    protected:
        cataimgui::bounds get_bounds() override {
            const auto size = ImGui::GetIO().DisplaySize;
            if( quick_hand && !placing ) {
                const float w = std::min( size.x * .92f, 460.f * scale );
                const float h = std::min( size.y * .88f, ( choose_container || choose_weapon ? 500.f : 450.f ) * scale );
                return { ( size.x - w ) / 2, ( size.y - h ) / 2, w, h };
            }
            return { size.x * .025f, size.y * .035f, size.x * .95f, size.y * .93f };
        }
        void draw_players() const {
            const auto &room = fp3d_multiplayer::view();
            fp3d_multiplayer::draw_room_code( fp3d_multiplayer::selected_method(), room );
            const char *states[] = {
                fp3d_ui::text( "In lobby", "大厅等待" ), fp3d_ui::text( "Creating character", "创建角色" ),
                fp3d_ui::text( "Loading", "加载中" ), fp3d_ui::text( "Online", "在线" ),
                fp3d_ui::text( "Sleeping", "睡眠" ), fp3d_ui::text( "Awaiting respawn", "等待重生" ),
                fp3d_ui::text( "Reconnecting", "重新连接中" )
            };
            for( const auto &row : fp3d_multiplayer::chat::players() ) {
                std::string label = row.name;
                if( row.host ) {
                    label += fp3d_ui::text( " (Host)", "（房主）" );
                }
                if( row.self ) {
                    label += fp3d_ui::text( " (Me)", "（我）" );
                }
                ImGui::Separator();
                if( row.color ) {
                    const auto p = ImGui::GetCursorScreenPos();
                    const float radius = ImGui::GetFontSize() * 0.29f;
                    ImGui::GetWindowDrawList()->AddCircleFilled(
                        ImVec2( p.x + radius, p.y + ImGui::GetTextLineHeight() * 0.5f ), radius,
                        IM_COL32( row.color >> 16, ( row.color >> 8 ) & 255, row.color & 255, 255 ) );
                    ImGui::Dummy( ImVec2( 2.f * radius, ImGui::GetTextLineHeight() ) );
                    ImGui::SameLine();
                }
                ImGui::PushStyleColor( ImGuiCol_Text, row.self ? palette::accent : palette::text );
                ImGui::TextWrapped( "%s", label.c_str() );
                ImGui::PopStyleColor();
                const auto ping = row.ping >= 0 ? std::to_string( row.ping ) + " ms" : "—";
                ImGui::TextWrapped( "%s  %s", states[static_cast<int>( row.status )], ping.c_str() );
            }
            for( const auto &peer : room.members ) {
                if( peer.self || peer.connection_id.empty() || ( !room.host && !peer.host ) ) {
                    continue;
                }
                const auto data = fp3d_multiplayer::traffic_stats( peer.connection_id );
                ImGui::Separator();
                ImGui::TextWrapped( fp3d_ui::text( "%s  Up %.1f KiB/s  Down %.1f KiB/s",
                                    "%s  上传 %.1f KiB/s  下载 %.1f KiB/s" ), peer.name.c_str(),
                                    data.up_bps / 1024.0, data.down_bps / 1024.0 );
                const bool direct = fp3d_multiplayer::is_direct();
                const int ms = fp3d_multiplayer::latency_ms( peer.connection_id );
                const char *mode = direct ? ( data.hybrid ? "TCP+UDP" : "TCP" ) :
                                   ( data.hybrid ? "EOS P2P+" : "EOS P2P" );
                ImGui::TextWrapped( "%s   Ping %s   %d Hz", mode,
                                    ms < 0 ? "—" : ( std::to_string( ms ) + " ms" ).c_str(), data.sync_hz );
                ImGui::TextWrapped( fp3d_ui::text( "Reliable queue %.1f KiB", "可靠发送队列 %.1f KiB" ),
                                    data.tcp_pending / 1024.0 );
                if( data.hybrid ) {
                    if( data.reliable_rtt >= 0 && ( data.prefer_reliable || data.udp_rtt >= 250 ||
                                                   data.reliable_rtt >= 250 ) ) {
                        ImGui::TextWrapped( fp3d_ui::text( "Motion %d ms, reliable %d ms",
                                            "实时 %d ms，可靠 %d ms" ), data.udp_rtt, data.reliable_rtt );
                    }
                    if( data.prefer_reliable ) {
                        ImGui::TextWrapped( "%s", fp3d_ui::text( "Sending movement over reliable channel",
                                            "移动暂用可靠通道发送" ) );
                    }
                    ImGui::TextWrapped( fp3d_ui::text( "Motion loss %.1f%%   Jitter %.1f ms",
                                        "实时丢包 %.1f%%   抖动 %.1f ms" ), data.loss, data.jitter );
                } else {
                    using fallback = fp3d_net::traffic::fallback;
                    const char *reason = data.reason == fallback::disabled ?
                                         fp3d_ui::text( "UDP disabled", "已关闭 UDP" ) :
                                         data.reason == fallback::unavailable ?
                                         fp3d_ui::text( "UDP socket unavailable", "UDP 端口不可用" ) :
                                         data.reason == fallback::dns ?
                                         fp3d_ui::text( "UDP DNS failed", "UDP 地址解析失败" ) :
                                         data.reason == fallback::probing ?
                                         fp3d_ui::text( "Testing motion channel…", "正在检测实时通道…" ) :
                                         fp3d_ui::text( "No motion response, retrying", "实时通道未收到回应，正在重试" );
                    ImGui::TextWrapped( "%s", reason );
                }
                if( data.eos_relayed ) {
                    ImGui::TextWrapped( "%s", *data.eos_relayed ?
                                        fp3d_ui::text( "EOS relay", "EOS 中继" ) :
                                        fp3d_ui::text( "EOS direct", "EOS 直连" ) );
                }
                if( data.tcp_rtt >= 0 ) {
                    ImGui::TextWrapped( fp3d_ui::text( "TCP RTT %d ms", "TCP 往返 %d ms" ), data.tcp_rtt );
                }
                if( data.pump_gap_ms >= 120 ) {
                    ImGui::TextWrapped( fp3d_ui::text( "Local network update gap %d ms",
                                        "本机网络更新间隔峰值 %d ms" ), data.pump_gap_ms );
                }
                if( data.datagrams ) {
                    ImGui::TextWrapped( fp3d_ui::text( "Incoming probe loss %.1f%% (%d/%d)",
                                        "下行探测丢包 %.1f%%（%d/%d）" ),
                                        100.0 * data.missing / data.datagrams, data.missing, data.datagrams );
                }
                if( data.tcp_retransmitted ) {
                    ImGui::TextWrapped( fp3d_ui::text( "TCP retransmitted %.1f KiB, %u timeouts",
                                        "TCP 累计重传 %.1f KiB，超时 %u 次" ),
                                        *data.tcp_retransmitted / 1024.0, static_cast<unsigned>( data.tcp_timeouts ) );
                }
                if( data.probes ) {
                    ImGui::TextWrapped( fp3d_ui::text( "Late heartbeats (2 s) %d/%d",
                                        "心跳超时（2 秒） %d/%d" ), data.late, data.probes );
                }
            }
        }
        bool classic_peer() const {
            return peer && !fp3d_compositor::uses_hud();
        }

        void draw_hand_menu() {
            set_inventory_font_scale();
            palette::title( fp3d_ui::text( "Held item", "手上物品" ) );
            ImGui::SameLine();
            if( yellow_button( choose_container || choose_weapon ? fp3d_ui::text( "Back", "返回" ) :
                               fp3d_ui::text( "Close", "关闭" ) ) ) {
                if( choose_container || choose_weapon ) {
                    choose_container = choose_weapon = false;
                } else {
                    is_open = false;
                }
            }
            ImGui::Separator();
            if( !action_message.empty() ) {
                ImGui::TextWrapped( "%s", action_message.c_str() );
            }
            const bool busy = activity_pending || ( peer && !peer->pending.empty() );
            if( choose_weapon ) {
                ImGui::SetNextItemWidth( -1 );
                ImGui::InputTextWithHint( "##wield_search", fp3d_ui::text( "Search carried items", "搜索随身物品" ),
                                          &wield_search );
                ImGui::BeginChild( "##wield_list" );
                for( size_t i = 0; i < view.entries.size(); ++i ) {
                    const auto &entry = view.entries[i];
                    if( entry.nearby || entry.corpse_busy || !lcmatch( entry.name, wield_search ) ||
                        ( peer ? ( entry.equipped && !peer->details[i].worn ) ||
                          !( peer->details[i].permissions & 1 ) :
                          !entry.location || you.is_wielding( *entry.location ) ||
                          entry.location->made_of( phase_id::LIQUID ) || !you.can_wield( *entry.location ).success() ) ) {
                        continue;
                    }
                    ImGui::PushID( static_cast<int>( i ) );
                    ImGui::BeginDisabled( busy );
                    if( ImGui::Selectable( entry.name.c_str() ) ) {
                        submit( fp3d_inventory::operation_kind::wield, i );
                        choose_weapon = false;
                    }
                    if( ImGui::IsItemHovered() ) {
                        ImGui::SetTooltip( "%s", entry.group.c_str() );
                    }
                    ImGui::EndDisabled();
                    ImGui::PopID();
                }
                ImGui::EndChild();
                return;
            }
            if( !choose_container && yellow_button( fp3d_ui::text( "Quick wield", "快速持握" ),
                                                   ImVec2( -1, 40 * scale ) ) ) {
                choose_weapon = true;
            }
            for( size_t hand = 0; hand < view.entries.size(); ++hand ) {
                const auto &held = view.entries[hand];
                if( !held.equipped || ( peer ? peer->details[hand].worn :
                                        !held.location || !you.is_wielding( *held.location ) ) ) {
                    continue;
                }
                const int count = peer ? peer->details[hand].count : held.location->count();
                ImGui::TextWrapped( "%s", held.name.c_str() );
                ImGui::BeginDisabled( busy );
                using op = fp3d_inventory::operation_kind;
                if( !choose_container ) {
                    if( yellow_button( fp3d_ui::text( "Use", "使用" ), ImVec2( -1, 40 * scale ) ) ) {
                        open_item_uses( hand );
                    }
                    if( yellow_button( fp3d_ui::text( "Place nearby", "放到周围" ), ImVec2( -1, 40 * scale ) ) ) {
                        begin_placement( hand, count );
                    }
                    if( yellow_button( fp3d_ui::text( "Drop here", "放到脚下" ), ImVec2( -1, 40 * scale ) ) ) {
                        submit( op::drop, hand, {}, count );
                    }
                    if( yellow_button( stow_held_item_label(), ImVec2( -1, 40 * scale ) ) ) {
                        submit( op::stow, hand, {}, count );
                    }
                    if( yellow_button( fp3d_ui::text( "Choose carried container", "选择背包内容器" ),
                                       ImVec2( -1, 40 * scale ) ) ) {
                        choose_container = true;
                    }
                } else {
                    palette::title( fp3d_ui::text( "Choose carried container", "选择背包内容器" ) );
                    bool any = false;
                    const auto excluded = inventory_tree( { hand } );
                    for( size_t i = 0; i < view.entries.size(); ++i ) {
                        const auto &dest = view.entries[i];
                        if( dest.nearby || std::find( excluded.begin(), excluded.end(), i ) != excluded.end() ||
                            ( peer ? peer->details[i].pockets.empty() :
                            !dest.location || !container_pocket_count( dest.location ) ) ) {
                            continue;
                        }
                        any = true;
                        ImGui::PushID( static_cast<int>( i ) );
                        if( yellow_button( dest.name.c_str(), ImVec2( -1, 38 * scale ) ) ) {
                            if( peer ) {
                                peer->request( hand, "insert", static_cast<int>( i ), -1, { hand }, -1, count );
                            } else {
                                submit( op::insert, hand, dest.location, count, std::nullopt, false, -1, true );
                            }
                        }
                        ImGui::PopID();
                    }
                    if( !any ) {
                        ImGui::TextDisabled( "%s", fp3d_ui::text( "No carried containers.", "没有随身容器。" ) );
                    }
                }
                ImGui::EndDisabled();
                return;
            }
            ImGui::TextDisabled( "%s", fp3d_ui::text( "Empty hands", "手上没有物品" ) );
        }
        void draw_controls() override {
            if( std::exchange( reorder_pending, false ) ) {
                selected.clear();
                refresh_items();
            }
            if( quick_hand ) {
                draw_hand_menu();
                draw_item_popups();
                return;
            }
            if( bench.active ) {
                set_inventory_font_scale();
                if( bench.draw( activity_pending || ( peer && !peer->pending.empty() ) ) ) {
                    const auto &part = bench.choices[bench.selected];
                    if( peer ) {
                        peer->request( part.row, part.offer.permanent ? "permanent_gunmod" : "gunmod",
                                       static_cast<int>( bench.row ), bench.method );
                    } else {
                        pending_gunmod = gunmod_install{ part.location, bench.gun, bench.method, part.offer };
                    }
                }
                return;
            }
            if( classic_peer() || browser().backpack_only || browser().dropping || !live_world ||
                !uses_survival_layout() || fp3d_multiplayer::chat::players().empty() ) {
                draw_pages();
                return;
            }
            const char *title = fp3d_ui::text( "Players", "联机玩家" );
            if( ImGui::GetContentRegionAvail().x < 1060 * scale ) {
                if( ImGui::CollapsingHeader( title ) ) {
                    ImGui::BeginChild( "##players", ImVec2( 0, ImGui::GetTextLineHeightWithSpacing() * 4 ) );
                    draw_players();
                    ImGui::EndChild();
                }
                draw_pages();
                return;
            }
            const float column = std::clamp( 11 * ImGui::GetFontSize() * font_multiplier,
                                             270 * scale, 330 * scale );
            ImGui::BeginChild( "##players", ImVec2( column, 0 ), true );
            ImGui::SetWindowFontScale( font_multiplier );
            palette::title( title );
            draw_players();
            ImGui::EndChild();
            ImGui::SameLine();
            // The multiplayer layout adds a grouping child around every page.
            // Painting it would apply the panel opacity twice.
            ImGui::BeginChild( "##survival_content", ImVec2( 0, 0 ), false, ImGuiWindowFlags_NoBackground );
            draw_pages();
            ImGui::EndChild();
        }
        void draw_pages() {
            const auto size = ImGui::GetContentRegionAvail();
            ImGui::SetWindowFontScale( font_multiplier );
            if( !action_message.empty() ) {
                ImGui::TextColored( palette::color( palette::accent ), "%s", action_message.c_str() );
            }
            if( live_world && activity_pending ) {
                if( const auto status = fp3d_hud::activity_status( you, here ) ) {
                    ImGui::TextUnformatted( status->title.c_str() );
                    if( status->progress ) {
                        ImGui::ProgressBar( *status->progress, ImVec2( 180 * scale, 0 ), status->remaining.c_str() );
                    }
                }
            }
            const bool busy = activity_pending || native_prompt_open;
            const bool show_pages = !classic_peer() && uses_survival_layout() &&
                                    !browser().active && !browser().backpack_only;
            const bool pickup_layout = pickup_mode && !show_pages;
            ImGui::BeginDisabled( busy );
            const char *pages[] = { fp3d_ui::text( "Inventory", "背包" ), fp3d_ui::text( "Character", "人物" ), fp3d_ui::text( "Crafting", "制作" ), fp3d_ui::text( "Construction", "建造" ), fp3d_ui::text( "Map", "地图" ), fp3d_ui::text( "Missions", "任务" ), fp3d_ui::text( "Companions", "队友" ), fp3d_ui::text( "More", "更多" ), fp3d_ui::text( "Sidebar", "侧栏" ), fp3d_ui::text( "Mutations", "变异" ), fp3d_ui::text( "Bionics", "仿生插件" ), fp3d_ui::text( "Martial Arts", "武术" ), fp3d_ui::text( "Bestiary", "图鉴" ), fp3d_ui::text( "Magiclysm", "大魔法" ) };
            if( classic_peer() ) {
                ImGui::TextUnformatted( pickup_layout ? fp3d_ui::text( "Pick up items", "拾取物品" ) :
                                        browser().dropping ? fp3d_ui::text( "Drop items", "放下物品" ) :
                                        browser().active ? fp3d_ui::text( "Use item", "使用物品" ) :
                                        pages[std::clamp( remembered_page, 0, magiclysm_page_index )] );
            } else {
                ImGui::SetNextItemWidth( 105 * scale );
                int scale_choice = fp3d_survival_zoom::index( static_cast<int>( scale * 100 ) );
                if( ImGui::Combo( fp3d_ui::text( "UI Scale", "界面缩放" ), &scale_choice,
                                 "100%\0" "125%\0" "150%\0" ) ) {
                    const int percent = fp3d_survival_zoom::percents[scale_choice];
                    get_options().get_option( fp3d_survival_zoom::option ).setValue( std::to_string( percent ) );
                    preview_scale.reset();
                    if( !get_options().save() ) {
                        action_message = fp3d_ui::text( "Could not save the menu zoom.",
                                                       "界面缩放保存失败。" );
                    }
                }
            }
            if( !browser().active && ( pickup_layout || ( !crafting_position && remembered_page == 0 ) ) ) {
                ImGui::SameLine();
                ImGui::SetNextItemWidth( 95 * scale );
                ImGui::Combo( fp3d_ui::text( "Sort", "排序" ), &sort_order, fp3d_ui::text( "Name\0Weight\0Volume\0", "名称\0重量\0体积\0" ) );
            }
            if( ( show_pages || browser().backpack_only ) && !browser().active && remembered_page == 0 && !pickup_mode ) {
                if( size.x >= 540 * scale ) {
                    ImGui::SameLine();
                }
                if( yellow_small_button( fp3d_ui::text( "Use Item", "使用物品" ) ) ) {
                    browser().active = true;
                    selected.clear();
                }
            }
            const bool inline_pickup_title = pickup_layout && size.x >= 560 * scale;
            if( inline_pickup_title ) {
                ImGui::SameLine();
                ImGui::AlignTextToFramePadding();
                ImGui::TextColored( palette::color( palette::heading ), fp3d_ui::text( "Pick Up Items", "拾取物品" ) );
            }
            ImGui::EndDisabled();
            ImGui::SameLine( ImGui::GetWindowWidth() - 43 * scale );
            ImGui::BeginDisabled( busy && !live_world );
            const bool close_pressed = yellow_button( "X", ImVec2( 28 * scale, 0 ) );
            ImGui::EndDisabled();
            const auto control_mode = fp3d_compositor::controls();
            const bool camera_relative = control_mode == fp3d_input::mode::first_person_3d ||
                                         ( fp3d_compositor::view_3d() && !fp3d_compositor::overhead() );
            const bool panel_key = peer && !ImGui::GetIO().WantTextInput &&
                                   !fp3d_multiplayer::chat::typing() &&
                                   !ImGui::IsPopupOpen( nullptr, ImGuiPopupFlags_AnyPopupId ) &&
                                   control_mode != fp3d_input::mode::original_2d &&
                                   fp3d_input::peer_shortcut_pressed( camera_relative ? "FP3D" : "MODERN_2D",
                                           "FP3D_PANEL" ).has_value();
            if( close_pressed || ( panel_key && !close_live_popup() ) ) {
                is_open = false;
                return;
            }
            ImGui::BeginDisabled( busy );
            on_out_of_scope enable_controls( [] {
                ImGui::EndDisabled();
            } );
            ImGui::Separator();
            if( pickup_layout && !inline_pickup_title ) {
                palette::title( fp3d_ui::text( "Pick Up Items", "拾取物品" ) );
            }
            if( crafting_position ) {
                palette::title( fp3d_ui::text( "Quick Crafting", "简易制作" ) );
            }
            const bool magic_enabled = peer ? std::any_of( peer->room_mods.begin(), peer->room_mods.end(),
            []( const mod_id &id ) { return id.str() == "magiclysm"; } ) : magiclysm_enabled();
            const auto available_page = [&]( int page ) {
                if( peer && ( peer->craft_prompt_id || std::chrono::steady_clock::now() < peer->next_craft_request ) ) {
                    return page == 2;
                }
                if( page == magiclysm_page_index ) {
                    return magic_enabled;
                }
                return !peer || page == 0 || page == 1 || page == 2 || page == 3 || page == 4 || page == 5 || page == 6 || page == 7 || page == 8 ||
                       page == mutations_page || page == bionics_page || page == styles_page ||
                       page == bestiary_page_index;
            };
            if( !available_page( remembered_page ) ) {
                remembered_page = 0;
            }
            // Preserve page IDs used by shortcuts and the network.
            constexpr int page_order[] = { 0, 1, 2, 3, 4, 5, 6, 7, mutations_page, bionics_page,
                                           styles_page, bestiary_page_index, 8, magiclysm_page_index };
            const bool compact_navigation = size.x < 800 * scale;
            if( show_pages && compact_navigation ) {
                ImGui::SetNextItemWidth( -1 );
                if( ImGui::BeginCombo( "##生存栏目", pages[remembered_page] ) ) {
                    for( int i : page_order ) {
                        if( !available_page( i ) ) {
                            continue;
                        }
                        if( ImGui::Selectable( pages[i], remembered_page == i ) ) {
                            remembered_page = i;
                        }
                        if( remembered_page == i ) {
                            ImGui::SetItemDefaultFocus();
                        }
                    }
                    ImGui::EndCombo();
                }
            }
            for( int i : page_order ) {
                if( !show_pages || compact_navigation || !available_page( i ) ) {
                    continue;
                }
                const float icon_size = ImGui::GetFontSize() * .65f;
                const std::string label = "   " + std::string( pages[i] );
                const float tab_width = ImGui::CalcTextSize( label.c_str() ).x + 13 * scale;
                if( i && ImGui::GetItemRectMax().x + tab_width + ImGui::GetStyle().ItemSpacing.x <
                    ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x ) {
                    ImGui::SameLine();
                }
                if( ImGui::Selectable( label.c_str(), remembered_page == i, 0,
                                       ImVec2( tab_width, ImGui::GetFrameHeight() ) ) ) {
                    remembered_page = i;
                }
                const ImVec2 min = ImGui::GetItemRectMin();
                const ImVec2 max = ImGui::GetItemRectMax();
                const ImVec2 center( min.x + icon_size * .74f, ( min.y + max.y ) / 2 );
                const bool active = remembered_page == i;
                ImDrawList *draw = ImGui::GetWindowDrawList();
                draw->AddNgon( center, icon_size * .48f, active ? palette::accent : palette::text,
                               4 + i % 4 );
                if( active ) {
                    draw->AddLine( ImVec2( min.x, max.y - 1 ), ImVec2( max.x, max.y - 1 ),
                                   palette::accent, 2 * scale );
                }
            }
            if( !inline_pickup_title ) {
                ImGui::Separator();
            }
            if( peer ) {
                peer->page = remembered_page;
            }
            if( browser().active ) {
                use_item_list();
            } else if( pickup_layout || ( !crafting_position && remembered_page == 0 ) ) {
                inventory_page();
            } else if( crafting_position ) {
                crafting();
            } else if( remembered_page == 1 ) {
                health();
            } else if( remembered_page == 3 ) {
                construction();
            } else if( remembered_page == 5 || remembered_page == 6 ) {
                journal_page( remembered_page == 6 );
            } else if( remembered_page == 2 ) {
                crafting();
            } else if( remembered_page == 4 ) {
                map_page();
            } else if( remembered_page == 7 ) {
                more();
            } else if( remembered_page == bestiary_page_index ) {
                bestiary_page();
            } else if( remembered_page == magiclysm_page_index ) {
                magiclysm_page();
            } else if( remembered_page >= mutations_page ) {
                ability_pages();
            } else {
                sidebar_page();
            }
            draw_item_popups();
            draw_inventory_help( pickup_layout );
        }
        void draw_item_popups() {
            if( peer ) {
                draw_peer_pour_confirmation();
            }
            if( peer && peer->open_controller ) {
                robot_controller = std::exchange( peer->open_controller, std::nullopt );
                ImGui::OpenPopup( "##peer_robots" );
            }
            if( peer && robot_controller && ImGui::BeginPopup( "##peer_robots" ) ) {
                if( *robot_controller < peer->details.size() && peer->details[*robot_controller].controller ) {
                    robot_options( *robot_controller );
                }
                if( ImGui::MenuItem( fp3d_ui::text( "Back", "返回" ) ) ) {
                    ImGui::CloseCurrentPopup();
                }
                ImGui::EndPopup();
            }
            if( peer && peer->open_documents ) {
                document_reader = std::exchange( peer->open_documents, std::nullopt );
                popup_documents.clear();
                ImGui::OpenPopup( "##peer_documents" );
            }
            if( peer && document_reader && ImGui::BeginPopup( "##peer_documents" ) ) {
                if( *document_reader < peer->details.size() && *document_reader < view.entries.size() ) {
                    ImGui::TextUnformatted( view.entries[*document_reader].name.c_str() );
                    ImGui::Separator();
                    document_options( *document_reader );
                }
                if( ImGui::MenuItem( fp3d_ui::text( "Back", "返回" ) ) ) {
                    ImGui::CloseCurrentPopup();
                }
                ImGui::EndPopup();
            }
            const bool peer_use = peer && peer->use_index && *peer->use_index < view.entries.size();
            if( open_use ) {
                ImGui::OpenPopup( fp3d_ui::text( "Use Item", "使用物品" ) );
                open_use = false;
            }
            if( ImGui::IsPopupOpen( fp3d_ui::text( "Use Item", "使用物品" ) ) ) {
                std::vector<std::string> text;
                std::vector<std::string> buttons;
                if( peer_use || use_item ) {
                    text.emplace_back( remove_color_tags( peer_use ? view.entries[*peer->use_index].name :
                                                          use_item->tname() ) );
                    if( item_uses.empty() ) {
                        text.emplace_back( fp3d_ui::text( "This item has no directly available actions.", "此物品没有可直接调用的用途。" ) );
                    }
                    for( const auto &option : item_uses ) {
                        buttons.emplace_back( option.name );
                        if( !option.description.empty() ) {
                            text.emplace_back( remove_color_tags( option.description ) );
                        }
                    }
                } else {
                    text.emplace_back( fp3d_ui::text( "This item is no longer available.", "物品已失效或已移走。" ) );
                }
                const float extra = ImGui::GetFrameHeight() + 4 * ImGui::GetStyle().ItemSpacing.y + 4;
                place_inventory_popup( inventory_popup_size( text, buttons, 220, 620, extra,
                                       38 * scale ) );
            }
            if( ImGui::BeginPopupModal( fp3d_ui::text( "Use Item", "使用物品" ), nullptr,
                                        ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings ) ) {
                set_inventory_font_scale();
                if( peer_use || use_item ) {
                    ImGui::TextWrapped( "%s", remove_color_tags( peer_use ? view.entries[*peer->use_index].name :
                                        use_item->tname() ).c_str() );
                    ImGui::Separator();
                    const bool tablets = purification_choices( use_item, peer_use ? *peer->use_index : 0 );
                    const bool has_install = peer_use ? draw_peer_gunmod_options( *peer->use_index ) :
                                             draw_local_gunmod_options( use_item );
                    bool has_load = false;
                    if( peer_use && *peer->use_index < peer->details.size() ) {
                        const auto source = *peer->use_index;
                        for( const int target : peer->details[source].reload_targets ) {
                            if( target < 0 || static_cast<size_t>( target ) >= view.entries.size() ) {
                                continue;
                            }
                            has_load = true;
                            ImGui::PushID( target );
                            const auto label = string_format( fp3d_ui::text( "Load into %s",
                                               "\u88c5\u5165%s" ), view.entries[target].name );
                            if( ImGui::MenuItem( label.c_str() ) ) {
                                peer->request( source, "load_into", target );
                            }
                            ImGui::PopID();
                        }
                    } else if( live_world && use_item ) {
                        const auto targets = fp3d_inventory::realtime_reload_targets( use_item, you, here );
                        for( size_t i = 0; i < targets.size(); ++i ) {
                            has_load = true;
                            ImGui::PushID( static_cast<int>( i ) );
                            const auto label = string_format( fp3d_ui::text( "Load into %s",
                                               "\u88c5\u5165%s" ), remove_color_tags( targets[i]->tname() ) );
                            if( ImGui::MenuItem( label.c_str() ) ) {
                                fp3d_inventory::operation action;
                                action.kind = fp3d_inventory::operation_kind::use;
                                action.items.emplace_back( use_item, 1 );
                                action.destination = targets[i];
                                action.use_method = fp3d_inventory::reload_from_inventory;
                                result = std::move( action );
                                ImGui::CloseCurrentPopup();
                            }
                            ImGui::PopID();
                        }
                    }
                    if( bench.active || pending_gunmod || ( peer_use && !peer->pending.empty() ) ) {
                        ImGui::CloseCurrentPopup();
                    }
                    if( !tablets && item_uses.empty() && !has_install && !has_load ) {
                        ImGui::TextDisabled( "%s", fp3d_ui::text( "No direct uses.",
                                             "\u6ca1\u6709\u53ef\u76f4\u63a5\u4f7f\u7528\u7684\u64cd\u4f5c\u3002" ) );
                    }
                    for( size_t i = 0; !tablets && i < item_uses.size(); ++i ) {
                        const auto &option = item_uses[i];
                        ImGui::PushID( static_cast<int>( i ) );
                        ImGui::BeginDisabled( !option.enabled );
                        if( peer_use ) {
                            const auto index = *peer->use_index;
                            if( option.method == "treat" || option.method == "pitch" ||
                                option.method == "spell" || option.method == "mend" ||
                                option.method == "repair" ) {
                                ImGui::SetNextItemWidth( -1 );
                                if( ImGui::BeginCombo( "##use_choices", option.name.c_str() ) ) {
                                    if( option.method == "treat" ) {
                                        peer_treat_choices( index );
                                    } else if( option.method == "pitch" ) {
                                        peer_pitch_choices( index );
                                    } else if( option.method == "spell" ) {
                                        peer_spell_choices( index );
                                    } else if( option.method == "repair" && peer->repair_picker ) {
                                        peer_repair_choices( index );
                                    } else if( option.method == "repair" ) {
                                        for( size_t n = 0; n < peer->details.size(); ++n ) {
                                            if( peer->details[n].repair_tool == static_cast<int>( index ) ) {
                                                ImGui::PushID( static_cast<int>( n ) );
                                                if( ImGui::Selectable( view.entries[n].name.c_str() ) ) {
                                                    peer->request( n, "repair", static_cast<int>( index ) );
                                                }
                                                ImGui::PopID();
                                            }
                                        }
                                    } else {
                                        peer_mend_choices( index );
                                    }
                                    ImGui::EndCombo();
                                }
                                if( !peer->pending.empty() ) {
                                    ImGui::CloseCurrentPopup();
                                }
                            } else if( const auto it = peer->deployments.find( option.method ); it != peer->deployments.end() ) {
                                ImGui::SetNextItemWidth( -1 );
                                if( ImGui::BeginCombo( "##deploy", option.name.c_str() ) ) {
                                    const auto &menu = it->second;
                                    if( menu.heading ) {
                                        ImGui::TextUnformatted( fp3d_ui::text( "Light angle clockwise from east",
                                                                                 "灯光角度（自东顺时针）" ) );
                                        ImGui::SetNextItemWidth( -1 );
                                        ImGui::SliderInt( "##heading", &deployment_heading, 0, 359 );
                                    }
                                    for( size_t n = 0; n < menu.sites.size(); ++n ) {
                                        const auto &[label, fall] = menu.sites[n];
                                        ImGui::PushID( static_cast<int>( n ) );
                                        bool selected_site = false;
                                        if( fall > 0 ) {
                                            if( ImGui::BeginMenu( label.c_str() ) ) {
                                                ImGui::Text( fp3d_ui::text( "It will fall %d storeys.", "物品将坠落 %d 层。" ), fall );
                                                selected_site = ImGui::MenuItem( fp3d_ui::text( "Deploy anyway", "确认部署" ) );
                                                ImGui::EndMenu();
                                            }
                                        } else {
                                            selected_site = ImGui::Selectable( label.c_str() );
                                        }
                                        if( selected_site ) {
                                            peer->request( *peer->use_index, option.method, static_cast<int>( n ),
                                                           menu.heading ? deployment_heading : -1 );
                                        }
                                        ImGui::PopID();
                                    }
                                    ImGui::EndCombo();
                                }
                                if( !peer->pending.empty() ) {
                                    ImGui::CloseCurrentPopup();
                                }
                            } else if( yellow_button( option.name.c_str(), ImVec2( -1, 38 * scale ) ) ) {
                                const bool browse = option.method == "document_page" || option.method == "robot_page";
                                peer->request( *peer->use_index, option.method, browse ? 0 : -1 );
                                ImGui::CloseCurrentPopup();
                            }
                        } else if( live_world && option.method == "E_FILE_DEVICE" && use_item->is_estorage() ) {
                            if( !use_item->is_browsed() ) {
                                if( yellow_button( fp3d_ui::text( "Browse device files", "浏览设备文件" ),
                                                   ImVec2( -1, 38 * scale ) ) ) {
                                    pending_browse = browse_device{ use_item };
                                }
                            } else {
                                ImGui::SetNextItemWidth( -1 );
                                if( ImGui::BeginCombo( "##ebooks", fp3d_ui::text( "Read e-book", "阅读电子书" ) ) ) {
                                    ebook_choices( use_item );
                                    ImGui::EndCombo();
                                }
                            }
                            ImGui::SetNextItemWidth( -1 );
                            if( ImGui::BeginCombo( "##device_files", fp3d_ui::text( "Manage files", "管理文件" ) ) ) {
                                device_choices( use_item );
                                ImGui::EndCombo();
                            }
                            if( pending_browse || pending_study || pending_files ) {
                                ImGui::CloseCurrentPopup();
                            }
                        } else if( live_world && option.method == "heal" ) {
                            ImGui::SetNextItemWidth( -1 );
                            if( ImGui::BeginCombo( "##treatment", fp3d_ui::text( "Treat body part", "选择治疗部位" ) ) ) {
                                const auto parts = firstaid_activity_actor::realtime_parts( you, use_item );
                                if( parts.empty() ) {
                                    ImGui::TextDisabled( "%s", fp3d_ui::text( "No eligible body part.", "没有可治疗的部位。" ) );
                                }
                                for( const auto &part : parts ) {
                                    ImGui::PushID( part.id().str().c_str() );
                                    if( ImGui::Selectable( body_part_name( part ).c_str() ) ) {
                                        pending_treatment = self_treatment{ use_item, part.id() };
                                    }
                                    ImGui::PopID();
                                }
                                ImGui::EndCombo();
                            }
                            if( pending_treatment ) {
                                ImGui::CloseCurrentPopup();
                            }
                        } else if( yellow_button( option.name.c_str(), ImVec2( -1, 38 * scale ) ) ) {
                            fp3d_inventory::operation action;
                            action.kind = fp3d_inventory::operation_kind::use;
                            action.items.emplace_back( use_item, 1 );
                            action.use_method = option.method;
                            action.activate_relic = option.relic;
                            result = std::move( action );
                            is_open = false;
                            ImGui::CloseCurrentPopup();
                        }
                        ImGui::EndDisabled();
                        if( !option.description.empty() ) { ImGui::TextWrapped( "%s", remove_color_tags( option.description ).c_str() ); }
                        ImGui::PopID();
                    }
                } else { ImGui::TextWrapped( fp3d_ui::text( "This item is no longer available.", "物品已失效或已移走。" ) ); }
                ImGui::Separator();
                if( yellow_button( fp3d_ui::text( "Back", "返回" ) ) || ImGui::IsKeyPressed( ImGuiKey_Escape ) ) { ImGui::CloseCurrentPopup(); }
                ImGui::EndPopup();
            }
            if( open_details ) {
                scroll_details_to_top = true;
                ImGui::OpenPopup( fp3d_ui::text( "Item Details", "物品详情" ) );
                details_open = true;
                open_details = false;
            }
            if( ImGui::IsPopupOpen( fp3d_ui::text( "Item Details", "物品详情" ) ) ) {
                const float extra = ImGui::GetFrameHeight() + 3 * ImGui::GetStyle().ItemSpacing.y + 4;
                place_inventory_popup( inventory_popup_size( { details_text }, {}, 300, 700,
                                       extra, 0 ) );
            }
            if( ImGui::BeginPopupModal( fp3d_ui::text( "Item Details", "物品详情" ), &details_open,
                                        ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings ) ) {
                set_inventory_font_scale();
                ImGui::BeginChild( fp3d_ui::text( "Properties", "属性" ), ImVec2( 0, -ImGui::GetFrameHeight() -
                                  ImGui::GetStyle().ItemSpacing.y ) );
                set_inventory_font_scale();
                if( scroll_details_to_top ) {
                    ImGui::SetScrollY( 0 );
                    scroll_details_to_top = false;
                }
                ImGui::TextWrapped( "%s", details_text.c_str() );
                ImGui::EndChild();
                if( peer && peer->description_pages > 1 ) {
                    ImGui::BeginDisabled( !peer->pending.empty() || peer->description_page == 0 );
                    if( yellow_button( fp3d_ui::text( "Previous", "上一页" ) ) ) {
                        peer->turn_description( false );
                    }
                    ImGui::EndDisabled();
                    ImGui::SameLine();
                    ImGui::Text( "%d / %d", peer->description_page + 1, peer->description_pages );
                    ImGui::SameLine();
                    ImGui::BeginDisabled( !peer->pending.empty() ||
                                          peer->description_page + 1 >= peer->description_pages );
                    if( yellow_button( fp3d_ui::text( "Next", "下一页" ) ) ) {
                        peer->turn_description( true );
                    }
                    ImGui::EndDisabled();
                    ImGui::SameLine();
                }
                if( yellow_button( fp3d_ui::text( "Back", "返回" ) ) || !details_open ) {
                    details_open = false;
                    ImGui::CloseCurrentPopup();
                }
                ImGui::EndPopup();
            }
        }
        void draw_inventory_help( bool pickup_layout ) {
            if( !browser().active && ( pickup_layout || ( !crafting_position && remembered_page == 0 ) ) ) {
                ImGui::TextWrapped( "%s", pickup_layout ?
                                    fp3d_ui::text( "Left-drag to box-select · Drag selected items · Shift to multi-select · Right-click for actions · Esc or Tab to close", "左键按住框选 · 从已选物品拖放 · Shift 多选 · 右键操作 · Esc 或 Tab 返回" ) :
                                    fp3d_ui::text( "Left-drag to box-select · Drag selected items · Double-click for details · Shift to multi-select · Right-click for actions · Esc or Tab to close", "左键按住框选 · 从已选物品拖放 · 双击详情 · Shift 多选 · 右键操作 · Esc 或 Tab 返回" ) );
            }
        }
    public:
        void draw() override {
            if( ability_in_progress ) {
                return;
            }
            ImGui::GetIO().ConfigFlags &= ~ImGuiConfigFlags_NoMouse;
            if( peer && peer->health_revision != seen_health ) {
                seen_health = peer->health_revision;
                set_skills( peer->profile.skills );
                effects = peer->profile.effects;
                needs = peer->profile.needs;
            }
            if( placing && peer && peer->refreshed ) {
                const auto &next = *peer->refreshed;
                const bool changed = std::any_of( placing->rows.begin(), placing->rows.end(), [&]( size_t i ) {
                    return i >= next.details.size() || peer->details[i].id != next.details[i].id ||
                           peer->details[i].count != next.details[i].count || next.view.entries[i].nearby;
                } );
                if( changed ) {
                    cancel_placement();
                    action_message = fp3d_ui::text( "Items changed. Choose again.", "物品已变化，请重新选择。" );
                }
            }
            // Keep the displayed rows AND their revision until a drop can be
            // delivered or canceled. The host rejects stale placements; it
            // never sees an old drag index paired with a new snapshot revision.
            // Keep both server row indices paired with the revision that offered them.
            if( peer && !bench.active && !ImGui::IsMouseDown( ImGuiMouseButton_Left ) &&
                !ImGui::IsPopupOpen( nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel ) &&
                !ImGui::IsDragDropActive() && peer->apply_items( view, selected ) ) {
                if( !peer->feedback.empty() ) {
                    action_message = peer->feedback;
                }
                double_click_row.reset();
                marquee.reset();
                marquee_origin.reset();
                marquee_base.clear();
                marquee_selection.clear();
                refresh_pickup_sources();
            }
            if( placing ) {
                draw_placement();
                return;
            }
            const bool live_pickup_background = pickup_mode ||
                                                ( !crafting_position && remembered_page == 0 && pickup_source_index != 0 );
            if( background && !live_world && !live_pickup_background &&
                !fp3d_compositor::player_panel_view() &&
                fp3d_compositor::controls() == fp3d_input::mode::first_person_3d ) {
                ImGui::GetBackgroundDrawList()->AddImage( ( ImTextureID )( intptr_t )background.get(),
                        ImVec2( 0, 0 ), ImGui::GetIO().DisplaySize, ImVec2( 0, 1 ), ImVec2( 1, 0 ) );
            }
            // Keep the server-backed item operations, but use the default UI
            // font and style and open only the requested page for classic guests.
            if( classic_peer() ) {
                scale = font_multiplier = surface_opacity = 1.f;
                const int transparency = get_option<int>( fp3d_survival_transparency::option );
                surface_opacity = fp3d_survival_transparency::child_opacity( transparency );
                ImGui::PushStyleColor( ImGuiCol_WindowBg, ImVec4( 0, 0, 0,
                                       fp3d_survival_transparency::window_opacity( transparency ) ) );
                ImGui::PushStyleColor( ImGuiCol_ChildBg, ImVec4( 0, 0, 0, surface_opacity ) );
                cataimgui::window::draw();
                ImGui::PopStyleColor( 2 );
                return;
            }
            const bool survival_menu = uses_survival_layout();
            const bool shared_transparency = !crafting_position;
            const bool view_3d = fp3d_compositor::view_3d();
            const int transparency = shared_transparency ?
                                     get_option<int>( fp3d_survival_transparency::option ) : 0;
            const float opacity = shared_transparency ?
                                  fp3d_survival_transparency::window_opacity( transparency ) :
                                  ( view_3d ? .78f : 1.f );
            const palette::scoped_theme theme( opacity );
            auto child_background = palette::color( palette::panel );
            child_background.w = shared_transparency ?
                                 fp3d_survival_transparency::child_opacity( transparency ) :
                                 ( view_3d ? .60f : 1.f );
            surface_opacity = shared_transparency ? child_background.w : 1.f;
            const scoped_surface_opacity translucent_surfaces( surface_opacity,
                    shared_transparency ? fp3d_survival_transparency::popup_opacity( transparency ) : 1.f );
            ImGui::PushStyleColor( ImGuiCol_ChildBg, child_background );
            const int percent = preview_scale.value_or( scale_percent() );
            scale = percent / 100.f;
            ImFont *baked_font = cataimgui::survival_font( percent );
            font_multiplier = baked_font ? 1.f : scale;
            const float ui_scale = scale;
            ImGui::PushStyleVar( ImGuiStyleVar_DisabledAlpha, .75f );
            ImGui::PushStyleVar( ImGuiStyleVar_WindowPadding, ImVec2( 14 * ui_scale, 12 * ui_scale ) );
            ImGui::PushStyleVar( ImGuiStyleVar_FramePadding, ImVec2( 7 * ui_scale, 5 * ui_scale ) );
            ImGui::PushStyleVar( ImGuiStyleVar_ItemSpacing, ImVec2( 8 * ui_scale, 6 * ui_scale ) );
            ImGui::PushStyleVar( ImGuiStyleVar_FrameRounding, 3.f );
            ImGui::PushStyleVar( ImGuiStyleVar_ChildRounding, 4.f );
            ImGui::PushStyleVar( ImGuiStyleVar_ScrollbarRounding, 3.f );
            if( survival_menu ) {
                auto outline = palette::color( palette::accent );
                outline.w = .72f;
                ImGui::PushStyleColor( ImGuiCol_Border, outline );
                ImGui::PushStyleVar( ImGuiStyleVar_WindowBorderSize, 1.5f * ui_scale );
                ImGui::PushStyleVar( ImGuiStyleVar_ChildBorderSize, 1.f * ui_scale );
                ImGui::PushStyleVar( ImGuiStyleVar_PopupBorderSize, 1.f * ui_scale );
            }
            if( baked_font ) {
                ImGui::PushFont( baked_font );
            }
            cataimgui::window::draw();
            if( baked_font ) {
                ImGui::PopFont();
            }
            if( survival_menu ) {
                ImGui::PopStyleVar( 3 );
                ImGui::PopStyleColor();
            }
            ImGui::PopStyleVar( 7 );
            ImGui::PopStyleColor();
        }
        void refresh_character() {
            character_dirty = false;
            const scoped_rng_restore preserve;
            portrait_checked = false;
            needs.clear();
            effects.clear();
            fp3d_multiplayer::character_profile info;
            info.capture( you );
            needs = std::move( info.needs );
            effects = std::move( info.effects );
            set_skills( std::move( info.skills ) );
        }
        void refresh_items() {
            if( live_world ) {
                character_dirty = true;
            } else {
                refresh_character();
            }
            journal_loaded = false;
            map_loaded = false;
            you.invalidate_crafting_inventory();
            recipes_loaded = false;
            projects_loaded = false;
            local_use.quantities.clear();
            view = fp3d_inventory::capture( you, here, pickup_target, true, cabin_cargo );
            refresh_pickup_sources();
        }
        panel( avatar &player, map &current_map, bool nearby,
               int initial_page, item_location initial_use = {},
               std::optional<tripoint_abs_ms> pickup_position = std::nullopt,
               std::shared_ptr<fp3d_multiplayer::inventory_snapshot> remote = {},
               bool cargo_only = false, bool realtime_panel = false,
               const SDL_Renderer_Ptr *renderer = nullptr ) :
            cataimgui::window( fp3d_ui::text( "Survival Menu", "生存面板" ),
                           ImGuiWindowFlags_NoTitleBar ),
            you( player ), here( current_map ),
            peer( std::move( remote ) ),
            view( peer ? std::move( peer->view ) :
                  fp3d_inventory::capture( player, current_map, pickup_position, true, cargo_only ) ),
            pickup_target( pickup_position ), pickup_mode( nearby || pickup_position.has_value() ),
            cabin_cargo( cargo_only ),
            live_world( realtime_panel ),
            background( peer || live_world ? nullptr : fp3d_compositor::copy_view() ) {
            panel_renderer = renderer;
            quick_hand = ( peer ? peer->page : initial_page ) == held_item_page;
            // Keep ImGui popup windows above their parent panel.
            force_to_back = true;
            use_default_theme = false;
            window_flags &= ~ImGuiWindowFlags_NoBringToFrontOnFocus;
            if( peer ) {
                refresh_pickup_sources();
                if( peer->nearby_pickup ) {
                    small_tab = 2;
                }
                if( peer->focused && pickup_sources.size() > 1 &&
                    std::none_of( view.groups.begin(), view.groups.end(), []( const auto &group ) {
                        return group.nearby && group.pocket_index < 0 && group.source_sprite.empty();
                    } ) ) {
                    pickup_source_index = 1;
                    update_pickup_highlight();
                }
                if( peer->selected_source ) {
                    show_pickup_source( *peer->selected_source, peer->completed_source.has_value() );
                }
                // Source changes normally clear selection. Page turns restore it afterwards.
                selected = std::move( peer->page_selection );
                action_message = peer->feedback;
                details_text = std::move( peer->description );
                open_details = !details_text.empty();
                if( peer->use_index ) {
                    item_uses = std::move( peer->use_choices );
                    open_use = true;
                }
                set_skills( peer->profile.skills );
                effects = peer->profile.effects;
                needs = peer->profile.needs;
                remembered_page = quick_hand ? 0 : peer->page;
                more_section = peer->more_section;
                map_radius = peer->map_radius;
                map_camera = peer->map_camera;
                if( peer->map_center ) {
                    map_center = *peer->map_center;
                    map_selection = peer->map_selection;
                }
                return;
            }
            if( initial_use ) {
                use_item = initial_use;
                item_uses = menu_use_options( use_item );
                open_use = true;
            }
            if( quick_hand ) {
                remembered_page = 0;
            } else if( initial_page == use_item_page ) {
                local_use.active = true;
                remembered_page = 0;
            } else if( initial_page == drop_item_page ) {
                local_use.active = true;
                local_use.dropping = true;
                local_use.backpack_only = true;
                remembered_page = 0;
            } else if( initial_page == backpack_page ) {
                local_use.backpack_only = true;
                remembered_page = 0;
            } else if( initial_page >= 0 ) {
                remembered_page = std::clamp( initial_page, 0, magiclysm_page_index );
            }
            if( !live_world ) {
                refresh_character();
            }
            refresh_pickup_sources();
            if( nearby ) {
                remembered_page = 0;
            }
            if( nearby || pickup_target ) {
                small_tab = 2;
            }
        }
        drop_locations choose_drop( const std::function<bool( const item_location & )> &allowed ) {
            native_drop = allowed;
            auto request = run();
            return request ? std::move( request->items ) : drop_locations{};
        }
        item_location choose_use( const use_denial &denial ) {
            native_denial = denial;
            run();
            return native_choice;
        }
        void set_preview_scale( int percent ) {
            preview_scale = fp3d_survival_zoom::percents[fp3d_survival_zoom::index( percent )];
        }
        bool waiting() const { return activity_pending; }
        ~panel() override {
            cancel_placement();
            fp3d_compositor::set_pickup_highlight( std::nullopt );
        }
        void set_crafting_position( std::optional<tripoint_abs_ms> position ) {
            crafting_position = position;
        }
        void show_thinking() {
            thinking_pose = true;
        }
        void open_live_world() {
            live_world = true;
            if( use_item ) {
                item_uses = menu_use_options( use_item );
            }
            background.reset();
            if( pickup_mode ) {
                remembered_page = 0;
            }
            if( pickup_target && pickup_sources.size() > 1 ) {
                if( !pickup_sources.front().group ) {
                    pickup_source_index = 1;
                }
                // A cargo bay also has a ground group. Start on the bay, even
                // if the ground is empty, and respect manual switches afterwards.
                if( fp3d_compositor::view_3d() ) {
                    const auto cargo = std::find_if( pickup_sources.begin(), pickup_sources.end(),
                    [&]( const pickup_source &source ) {
                        return source.group && view.groups[*source.group].vehicle;
                    } );
                    if( cargo != pickup_sources.end() ) {
                        pickup_source_index = static_cast<size_t>( cargo - pickup_sources.begin() );
                    }
                }
                update_pickup_highlight();
            }
        }
        bool close_live_popup() {
            if( bench.active ) {
                bench.active = false;
                return true;
            }
            if( peer_pour_confirmation ) {
                peer_pour_confirmation.reset();
                open_peer_pour_confirmation = false;
                return true;
            }
            if( placing ) {
                cancel_placement();
                return true;
            }
            if( details_open ) {
                details_open = false;
                return true;
            }
            return false;
        }
        void open_peer_bench( size_t gun ) {
            const auto &base = peer->details[gun];
            bench = fp3d_gun_bench{};
            bench.row = gun;
            bench.type = base.sprite;
            bench.variant = base.variant;
            bench.name = remove_color_tags( view.entries[gun].name );
            bench.slots = base.gun_slots;
            bench.stats = base.gun_stats;
            for( size_t i = 0; i < peer->details.size() && i < view.entries.size(); ++i ) {
                const auto &part = peer->details[i];
                for( const auto &[target, offer] : part.compatible_guns ) {
                    const itype_id id( part.sprite );
                    if( static_cast<size_t>( target ) == gun && id.is_valid() && id->gunmod ) {
                        const auto key = id->gunmod->location.str();
                        bench.choices.push_back( { key, remove_color_tags( view.entries[i].name ),
                                                  part.sprite, part.variant, offer, {}, i } );
                        // Older hosts only advertise compatible pairs.
                        if( base.gun_slots.empty() && std::none_of( bench.slots.begin(), bench.slots.end(),
                        [&]( const auto &slot ) { return slot.first == key; } ) ) {
                            bench.slots.emplace_back( key, "" );
                        }
                    }
                }
            }
            bench.open();
        }

        void peer_treat_choices( size_t index ) {
            const auto *remote = &peer->details[index];
            const auto &parts = peer->profile.parts;
            for( const auto &part : remote->treatment ) {
                const auto found = std::find( parts.begin(), parts.end(), part );
                if( found != parts.end() && ImGui::MenuItem( body_part_name( part ).c_str() ) ) {
                    peer->request( index, "treat", static_cast<int>( found - parts.begin() ) );
                }
            }
        }

        void peer_pitch_choices( size_t index ) {
            const auto *remote = &peer->details[index];
            for( size_t i = 0; i < remote->tent_directions.size(); ++i ) {
                if( ImGui::MenuItem( remote->tent_directions[i].c_str() ) ) {
                    peer->request( index, "pitch", static_cast<int>( i ) );
                }
            }
        }

        void peer_spell_choices( size_t index ) {
            const auto *remote = &peer->details[index];
            if( remote->study_page || remote->more_study ) {
                ImGui::TextDisabled( fp3d_ui::text( "Page %d", "第 %d 页" ), remote->study_page + 1 );
                if( ImGui::MenuItem( fp3d_ui::text( "Previous", "上一页" ), nullptr, false,
                                     remote->study_page > 0 ) ) {
                    peer->request( index, "action_page", -1 );
                }
                if( ImGui::MenuItem( fp3d_ui::text( "Next", "下一页" ), nullptr, false,
                                     remote->more_study ) ) {
                    peer->request( index, "action_page", 1 );
                }
            }
            for( size_t i = 0; i < remote->spells.size(); ++i ) {
                const int row = static_cast<int>( i );
                const auto &spell = remote->spells[i];
                ImGui::PushID( row );
                if( spell.known || !spell.consent.empty() ) {
                    if( ImGui::BeginMenu( spell.title.c_str() ) ) {
                        if( spell.known ) {
                            for( const int duration : { 30, 60, 120, 240, 480, 0 } ) {
                                const std::string label = duration ?
                                                          realtime::work_time_text( duration * 6000LL ) :
                                                          fp3d_ui::text( "Until next level", "直到法术升级" );
                                if( ImGui::MenuItem( label.c_str() ) ) {
                                    peer->request( index, "spell", row, duration );
                                }
                            }
                        } else {
                            ImGui::PushTextWrapPos( ImGui::GetFontSize() * 24 );
                            ImGui::TextUnformatted( spell.consent.c_str() );
                            ImGui::PopTextWrapPos();
                            if( ImGui::MenuItem( fp3d_ui::text( "Accept class and learn", "接受职业变更并学习" ) ) ) {
                                peer->request( index, "accept_spell_class", row, 0 );
                            }
                        }
                        ImGui::EndMenu();
                    }
                } else if( ImGui::MenuItem( spell.title.c_str() ) ) {
                    peer->request( index, "spell", row, 0 );
                }
                ImGui::PopID();
            }
        }

        void peer_repair_choices( size_t index ) {
            const auto &menu = *peer->repair_picker;
            ImGui::TextDisabled( fp3d_ui::text( "Page %d", "第 %d 页" ), menu.page + 1 );
            if( menu.page && ImGui::Selectable( fp3d_ui::text( "Previous page", "上一页" ) ) ) {
                peer->request( index, "repair_page", -1 );
            }
            if( menu.more && ImGui::Selectable( fp3d_ui::text( "Next page", "下一页" ) ) ) {
                peer->request( index, "repair_page", 1 );
            }
            for( size_t n = 0; n < menu.rows.size(); ++n ) {
                const auto &row = menu.rows[n];
                ImGui::PushID( static_cast<int>( n ) );
                if( !row.materials ) {
                    ImGui::TextDisabled( fp3d_ui::text( "%s (missing materials)", "%s（材料不足）" ), row.name.c_str() );
                } else if( row.repeat ) {
                    if( ImGui::BeginMenu( row.name.c_str() ) ) {
                        if( ImGui::MenuItem( fp3d_ui::text( "Repair once", "修理一次" ) ) ) {
                            peer->request( index, "repair_once", static_cast<int>( n ) );
                        }
                        ImGui::Separator();
                        ImGui::TextWrapped( "%s", fp3d_ui::text(
                            "Each attempt can use materials or damage the clothing. Stop when mended or after damage.",
                            "每次尝试都可能消耗材料或损坏衣物。修好或进一步损坏时停止。" ) );
                        if( ImGui::MenuItem( fp3d_ui::text( "Confirm repeated mending", "确认连续修补" ) ) ) {
                            peer->request( index, "repair_repeat", static_cast<int>( n ) );
                        }
                        ImGui::EndMenu();
                    }
                } else if( ImGui::Selectable( row.name.c_str() ) ) {
                    peer->request( index, "repair_once", static_cast<int>( n ) );
                }
                ImGui::PopID();
            }
        }

        void peer_mend_choices( size_t index ) {
            const auto *remote = &peer->details[index];
            for( size_t i = 0; i < remote->fixes.size(); ++i ) {
                ImGui::PushID( static_cast<int>( i ) );
                if( ImGui::MenuItem( remote->fixes[i].c_str() ) ) {
                    peer->request( index, "mend", static_cast<int>( i ) );
                }
                ImGui::PopID();
            }
        }

        bool draw_peer_gunmod_options( size_t index ) {
            if( !peer || index >= peer->details.size() || index >= view.entries.size() ) {
                return false;
            }
            const auto &remote = peer->details[index];
            const bool base = !remote.gun_slots.empty() || std::any_of( peer->details.begin(),
            peer->details.end(), [&]( const auto &candidate ) {
                return std::any_of( candidate.compatible_guns.begin(), candidate.compatible_guns.end(),
                [&]( const auto &pair ) { return static_cast<size_t>( pair.first ) == index; } );
            } );
            if( base ) {
                if( ImGui::MenuItem( install_gunmod_label(), nullptr, false, !activity_pending ) ) {
                    open_peer_bench( index );
                }
            } else if( !remote.compatible_guns.empty() &&
                       ImGui::BeginMenu( install_gunmod_label(), !activity_pending ) ) {
                for( const auto &pair : remote.compatible_guns ) {
                    const size_t gun = pair.first;
                    if( gun < view.entries.size() && gun < peer->details.size() ) {
                        ImGui::PushID( pair.first );
                        if( ImGui::MenuItem( view.entries[gun].name.c_str() ) ) {
                            open_peer_bench( gun );
                        }
                        ImGui::PopID();
                    }
                }
                ImGui::EndMenu();
            }
            return base || !remote.compatible_guns.empty();
        }

        void open_local_bench( const item_location &gun ) {
            bench = fp3d_gun_bench{};
            bench.gun = gun;
            bench.type = gun->typeId().str();
            bench.variant = gun->has_itype_variant() ? gun->itype_variant().id : "";
            bench.name = remove_color_tags( gun->tname() );
            bench.slots = fp3d_gun_slots( *gun );
            bench.stats = fp3d_gun_stats::capture( *gun, you );
            for( const auto &entry : view.entries ) {
                const auto &loc = entry.location;
                if( !loc || !loc->is_gunmod() || !fp3d_inventory::accessible( loc, you, here ) ) {
                    continue;
                }
                if( const auto offer = realtime::offer_gunmod( you, gun, loc ) ) {
                    bench.choices.push_back( { loc->type->gunmod->location.str(), remove_color_tags( loc->tname() ),
                                              loc->typeId().str(), loc->has_itype_variant() ? loc->itype_variant().id : "",
                                              *offer, loc } );
                }
            }
            bench.open();
        }

        bool draw_local_gunmod_options( const item_location &loc ) {
            if( !loc || !loc.held_by( you ) || ( !loc->is_gunmod() && !loc->is_gun() ) ) {
                return false;
            }
            if( !loc->is_gunmod() ) {
                if( ImGui::MenuItem( install_gunmod_label(), nullptr, false, !activity_pending ) ) {
                    open_local_bench( loc );
                }
            } else if( ImGui::BeginMenu( install_gunmod_label(), !activity_pending ) ) {
                bool offered = false;
                for( size_t i = 0; i < view.entries.size(); ++i ) {
                    const auto &gun = view.entries[i].location;
                    if( !gun || !gun->is_gun() || !fp3d_inventory::accessible( gun, you, here ) ||
                        !realtime::offer_gunmod( you, gun, loc ) ) {
                        continue;
                    }
                    offered = true;
                    ImGui::PushID( static_cast<int>( i ) );
                    if( ImGui::MenuItem( remove_color_tags( gun->tname() ).c_str() ) ) {
                        open_local_bench( gun );
                    }
                    ImGui::PopID();
                }
                if( !offered ) {
                    ImGui::TextDisabled( "%s", fp3d_ui::text( "No compatible firearm.", "没有适用的枪械。" ) );
                }
                ImGui::EndMenu();
            }
            return true;
        }

        std::vector<fp3d_inventory::use_option> menu_use_options( const item_location &loc ) const {
            auto options = fp3d_inventory::use_options( loc, you, here, live_world );
            if( !live_world && loc && loc.held_by( you ) && loc->is_gunmod() ) {
                options.erase( std::remove_if( options.begin(), options.end(), []( const auto &opt ) {
                    return opt.method == "GUNMOD_ATTACH";
                } ), options.end() );
            }
            if( !live_world || !loc ) {
                return options;
            }
            options.erase( std::remove_if( options.begin(), options.end(), [&]( const auto &option ) {
                if( loc == you.get_wielded_item() || ( option.method == "transform" &&
                    loc.held_by( you ) && ( modern_throw::ready( loc ) || you.is_worn( *loc ) ) ) ) {
                    // The authority executes native use methods inside run_live_menu.
                    return false;
                }
                if( option.relic ) {
                    return true;
                }
                if( option.method == fp3d_inventory::drink_contents ||
                    option.method == "heal" || option.method == "E_FILE_DEVICE" ||
                    option.method == "learn_spell" || option.method == "MEDITATE" ||
                    option.method == "CHANGE_OUTFIT" ) {
                    return false;
                }
                if( option.method.empty() && ( loc->is_book() || loc->is_craft() ) ) {
                    return false;
                }
                fp3d_inventory::operation action;
                action.kind = fp3d_inventory::operation_kind::use;
                action.items.emplace_back( loc, 1 );
                action.use_method = option.method;
                return !fp3d_inventory::is_deployment( action ) && !fp3d_inventory::is_single_repair( action ) &&
                       !consume_activity_actor::supports_realtime_consumption( *loc, option.method );
            } ), options.end() );
            return options;
        }

        std::optional<realtime_operation> take_live_operation() {
            const auto unavailable = [&]() {
                action_message = fp3d_ui::text( "This action is unavailable in the realtime preview.",
                                                "实时预览暂不支持此操作。" );
                is_open = true;
            };
            if( auto seal = std::exchange( pending_seal, std::nullopt ) ) {
                return std::move( *seal );
            }
            if( auto pour = std::exchange( pending_pour, std::nullopt ) ) {
                return std::move( *pour );
            }
            if( auto unload = std::exchange( pending_unload, std::nullopt ) ) {
                return std::move( *unload );
            }
            if( auto files = std::exchange( pending_files, std::nullopt ) ) {
                return std::move( *files );
            }
            if( auto browse = std::exchange( pending_browse, std::nullopt ) ) {
                return std::move( *browse );
            }
            if( auto study = std::exchange( pending_study, std::nullopt ) ) {
                return std::move( *study );
            }
            if( auto install = std::exchange( pending_gunmod, std::nullopt ) ) {
                return std::move( *install );
            }
            if( auto treatment = std::exchange( pending_treatment, std::nullopt ) ) {
                return std::move( *treatment );
            }
            if( auto destination = std::exchange( pending_travel, std::nullopt ) ) {
                return *destination;
            }
            if( auto change = std::exchange( pending_recipe_favorite, std::nullopt ) ) {
                return recipe_favorite{ change->first, change->second };
            }
            if( auto ability = std::exchange( pending_ability, std::nullopt ) ) {
                return realtime_operation{ std::move( *ability ) };
            }
            if( auto note = std::exchange( pending_note, std::nullopt ) ) {
                return map_note_edit{ note->first, std::move( note->second ) };
            }
            auto request = std::exchange( result, std::nullopt );
            if( request && request->kind == fp3d_inventory::operation_kind::use &&
                !request->activate_relic && request->items.size() == 1 &&
                ( request->use_method.empty() || request->use_method == "learn_spell" ) ) {
                const auto &source = request->items.front().first;
                if( source && source->type->can_use( "learn_spell" ) ) {
                    is_open = true;
                    return study_book{ source, {} };
                }
            }
            if( request && ( fp3d_inventory::is_deployment( *request ) ||
                              fp3d_inventory::is_single_repair( *request ) ||
                              ( fp3d_inventory::is_realtime_native_use( *request ) &&
                                ( request->use_method == "CHANGE_OUTFIT" ||
                                  ( request->use_method == "transform" && you.is_worn( *request->items.front().first ) ) ||
                                  modern_throw::ready( request->items.front().first ) ||
                                  request->items.front().first == you.get_wielded_item() ) ) ) ) {
                is_open = true;
                return realtime_operation{ std::move( *request ) };
            }
            const bool live_use = request && request->kind == fp3d_inventory::operation_kind::use &&
                                  request->items.size() == 1 && request->items.front().first &&
                                  !request->activate_relic &&
                                  ( ( request->use_method.empty() && ( request->items.front().first->is_craft() ||
                                      request->items.front().first->is_book() ) ) ||
                                    request->use_method == fp3d_inventory::drink_contents ||
                                    request->use_method == "MEDITATE" ||
                                    request->use_method == fp3d_inventory::eject_cell ||
                                    request->use_method == fp3d_inventory::wash_selected ||
                                    request->use_method == fp3d_inventory::purify_selected ||
                                    request->use_method == fp3d_inventory::reload_from_inventory ||
                                    ( request->items.front().first->is_craft() &&
                                      request->use_method.rfind( realtime::craft_tank_prefix, 0 ) == 0 ) ||
                                    consume_activity_actor::supports_realtime_consumption(
                                        *request->items.front().first, request->use_method ) );
            if( live_use || ( request && request->kind == fp3d_inventory::operation_kind::disassemble ) ) {
                is_open = true;
            }
            if( request && request->kind == fp3d_inventory::operation_kind::native &&
                request->native_action == ACTION_CONSTRUCT && request->construction_group ) {
                return realtime_operation{ std::move( *request ) };
            }
            if( request && request->kind == fp3d_inventory::operation_kind::native &&
                request->native_action == ACTION_CHAT && request->talking_npc_id && request->destination_tile ) {
                return realtime_operation{ std::move( *request ) };
            }
            if( request && request->kind == fp3d_inventory::operation_kind::native &&
                !request->destination_tile && ( realtime::native_menu_action( request->native_action ) ||
                                                 realtime::settings_menu_action( request->native_action ) ||
                                                 request->native_action == ACTION_ACTIONMENU ) ) {
                is_open = true;
                return realtime_operation{ std::move( *request ) };
            }
            if( request && request->kind != fp3d_inventory::operation_kind::disassemble &&
                request->kind != fp3d_inventory::operation_kind::pickup &&
                request->kind != fp3d_inventory::operation_kind::drop &&
                request->kind != fp3d_inventory::operation_kind::insert &&
                request->kind != fp3d_inventory::operation_kind::place &&
                request->kind != fp3d_inventory::operation_kind::wield &&
                request->kind != fp3d_inventory::operation_kind::stow &&
                request->kind != fp3d_inventory::operation_kind::wear &&
                request->kind != fp3d_inventory::operation_kind::takeoff &&
                request->kind != fp3d_inventory::operation_kind::follower_order &&
                request->kind != fp3d_inventory::operation_kind::squad_order &&
                request->kind != fp3d_inventory::operation_kind::craft && !live_use ) {
                if( request->kind != fp3d_inventory::operation_kind::use ) {
                    unavailable();
                }
                return std::nullopt;
            }
            if( request && request->pickup_focus ) {
                pickup_focus = request->pickup_focus;
            }
            return request ? std::optional<realtime_operation>( std::move( *request ) ) : std::nullopt;
        }
        void update_live_world( bool busy, bool refresh, std::optional<std::string> feedback,
                                std::optional<tripoint_abs_ms> cargo_position ) {
            if( cabin_cargo && cargo_position != pickup_target ) {
                if( !cargo_position || !pickup_sources.front().group ) {
                    is_open = false;
                    return;
                }
                // Item locations follow the vehicle. Updating only the displayed
                // destination preserves selection and active drag payload indices.
                pickup_target = cargo_position;
                auto &source = pickup_sources.front();
                source.tile = cargo_position;
                source.site.emplace( here, here.get_bub( *cargo_position ), true );
                view.groups[*source.group].tile = cargo_position;
                update_pickup_highlight();
            }
            const bool finished = activity_pending && !busy;
            activity_pending = busy;
            const bool stale = remembered_page == 0 &&
                               std::any_of( view.entries.begin(), view.entries.end(),
            []( const auto &entry ) { return !entry.location; } );
            const bool settle_focus = pickup_focus && !busy &&
                                      ( feedback || finished || pickup_focus->completed );
            if( feedback || finished || stale || settle_focus ) {
                cancel_placement();
                if( feedback ) {
                    action_message = std::move( *feedback );
                    journal_loaded = false;
                    recipes_loaded = false;
                    map_loaded = false;
                }
                if( const ImGuiPayload *payload = ImGui::GetDragDropPayload();
                    payload && payload->IsDataType( "FP3D_ITEM" ) ) {
                    ImGui::ClearDragDrop();
                }
                selected.clear();
                marquee.reset();
                marquee_origin.reset();
                marquee_base.clear();
                marquee_selection.clear();
                refresh_items();
                if( settle_focus ) {
                    finish_pickup_focus();
                }
            } else if( refresh ) {
                if( remembered_page == 0 && !busy && !placing && selected.empty() &&
                    !ImGui::GetDragDropPayload() && !ImGui::IsMouseDown( ImGuiMouseButton_Left ) &&
                    !ImGui::IsPopupOpen( nullptr, ImGuiPopupFlags_AnyPopupId ) ) {
                    refresh_items();
                } else {
                    if( remembered_page == 6 && journal_loaded && !peer ) {
                        journal.people = fp3d_journal::capture_people( you, here );
                    }
                    character_dirty = true;
                }
            }
        }
        void resume() {
            activity_pending = false;
            direct_action_completed = false;
            result.reset();
            selected.clear();
            refresh_items();
            finish_pickup_focus();
        }
        std::optional<fp3d_inventory::operation> run() {
            showing_panel = true;
            update_player_pose();
            on_out_of_scope restore_pose( [&]() {
                showing_panel = false;
                fp3d_compositor::set_player_panel_pose( false );
            } );
            input_context context( "FP3D_PANEL", keyboard_mode::keycode );
            context.register_action( "QUIT" );
            context.register_action( "ANY_INPUT" );
            context.register_action( "SELECT" );
            context.register_action( "MOUSE_MOVE" );
            context.register_action( "HELP_KEYBINDINGS" );
            const auto profile = fp3d_compositor::controls() == fp3d_input::mode::modern_2d ?
                                 fp3d_input::modern_2d_context() : fp3d_input::context();
            while( is_open ) {
                ui_manager::redraw();
                if( !is_open && !result ) {
                    break;
                }
                if( auto install = std::exchange( pending_gunmod, std::nullopt ) ) {
                    if( fp3d_inventory::accessible( install->gun, you, here ) &&
                        fp3d_inventory::accessible( install->mod, you, here ) &&
                        realtime::start_gunmod( you, install->gun, install->mod, install->method, install->shown ) ) {
                        direct_action_completed = true;
                        break;
                    }
                    action_message = fp3d_ui::text( "Installation unavailable. Check your inventory.",
                                                   "无法安装，请重新检查背包和枪械。" );
                    refresh_items();
                    continue;
                }
                if( pending_ability ) {
                    const ability_request request = std::move( *pending_ability );
                    pending_ability.reset();
                    execute_ability( request );
                    continue;
                }
                if( pending_recipe_favorite ) {
                    const auto request = *pending_recipe_favorite;
                    pending_recipe_favorite.reset();
                    action_message = fp3d_crafting::set_favorite( you, request.first, request.second ) ?
                                     std::string() : fp3d_ui::text( "This recipe is no longer available. Refresh the Crafting tab.", "配方已不在可用列表中，请刷新制作页。" );
                    recipes_loaded = false;
                    continue;
                }
                if( pending_travel ) {
                    const auto target = pending_travel->destination;
                    pending_travel.reset();
                    native_prompt_open = true;
                    const bool started = overmap_ui::try_travel_to_destination( you, target, target,
                                         fp3d_input::vehicle_controls() );
                    native_prompt_open = false;
                    if( started ) {
                        direct_action_completed = true;
                        is_open = false;
                        break;
                    }
                    // Cancelled/failed native confirmation leaves this same map panel open.
                    map_loaded = false;
                    continue;
                }
                if( pending_note ) {
                    std::string error;
                    if( fp3d_map::write_note( pending_note->first, pending_note->second, error ) ) {
                        note_status = pending_note->second.empty() ? fp3d_ui::text( "Marker deleted.", "标记已删除。" ) : fp3d_ui::text( "Marker saved.", "标记已保存。" );
                        note_draft = fp3d_map::marker_label( pending_note->second );
                        map_loaded = false;
                    } else {
                        note_status = std::move( error );
                    }
                    pending_note.reset();
                    continue;
                }
                if( native_drop && result && result->kind == fp3d_inventory::operation_kind::drop ) {
                    break;
                }
                if( result && ( result->kind == fp3d_inventory::operation_kind::place ||
                                result->kind == fp3d_inventory::operation_kind::drop ||
                                result->kind == fp3d_inventory::operation_kind::insert ||
                                result->kind == fp3d_inventory::operation_kind::pickup ||
                                result->kind == fp3d_inventory::operation_kind::wield ||
                                result->kind == fp3d_inventory::operation_kind::stow ||
                                result->kind == fp3d_inventory::operation_kind::wear ||
                                result->kind == fp3d_inventory::operation_kind::takeoff ||
                                result->kind == fp3d_inventory::operation_kind::follower_order ||
                                result->kind == fp3d_inventory::operation_kind::craft ) ) {
                    std::string error;
                    if( fp3d_inventory::execute( *result, you, here, &error ) ) {
                        direct_action_completed = true;
                        if( result->kind == fp3d_inventory::operation_kind::wield &&
                            modern_throw::ready( you.get_wielded_item() ) ) {
                            result.reset();
                            break;
                        }
                        if( result->kind == fp3d_inventory::operation_kind::craft ) {
                            recipes_loaded = false;
                        }
                        if( result->kind == fp3d_inventory::operation_kind::follower_order ) {
                            journal_loaded = false;
                        }
                        action_message = std::move( error );
                        selected.clear();
                        activity_pending = static_cast<bool>( you.activity ) || you.get_moves() <= 0;
                        if( browser().dropping ) {
                            result.reset();
                            activity_pending = false;
                            break;
                        }
                        if( activity_pending ) {
                            resume_after_activity = true;
                        }
                        pickup_focus = result->pickup_focus;
                        refresh_items();
                        if( !activity_pending ) {
                            finish_pickup_focus();
                        }
                    } else {
                        action_message = std::move( error );
                        if( result->kind == fp3d_inventory::operation_kind::craft ) {
                            recipes_loaded = false;
                        }
                        if( result->kind == fp3d_inventory::operation_kind::follower_order ) {
                            journal_loaded = false;
                        }
                    }
                    result.reset();
                    if( activity_pending ) { break; }
                    continue;
                }
                const auto &action = context.handle_input( 16 );
                if( realtime::modal_input_interrupted() ) {
                    result.reset();
                    is_open = false;
                    break;
                }
                const auto &raw = context.get_raw_input();
                const bool original_tab = fp3d_compositor::controls() == fp3d_input::mode::original_2d &&
                                          raw.type == input_event_t::keyboard_code && raw.modifiers.empty() &&
                                          raw.get_first_input() == SDLK_TAB;
                if( action == "QUIT" || ( !ImGui::GetIO().WantTextInput &&
                    ( original_tab || profile.input_to_action( raw ) == "FP3D_PANEL" ) ) ) {
                    if( !close_live_popup() && !ImGui::IsPopupOpen( nullptr, ImGuiPopupFlags_AnyPopupId ) ) {
                        is_open = false;
                    }
                }
            }
            if( direct_action_completed ) {
                fp3d_inventory::operation completed;
                completed.kind = fp3d_inventory::operation_kind::completed;
                return completed;
            }
            return std::move( result );
        }
};
std::unique_ptr<panel> retained_panel;
}
bool magiclysm_enabled()
{
    if( !world_generator || !world_generator->active_world ) {
        return false;
    }
    return std::any_of( world_generator->active_world->active_mod_order.begin(),
                        world_generator->active_world->active_mod_order.end(),
    []( const mod_id &id ) { return id.str() == "magiclysm"; } );
}
template<typename Choose>
static auto run_picker( int page, const Choose &choose )
{
    fp3d_input::world_gestures().cancel();
    fp3d_compositor::set_input_context( "FP3D_PANEL" );
    restore_on_out_of_scope restore_page( remembered_page );
    restore_on_out_of_scope restore_mouse( ImGui::GetIO().ConfigFlags );
    on_out_of_scope restore_context( [] {
        fp3d_compositor::set_input_context( "DEFAULTMODE" );
    } );
    ImGui::GetIO().ConfigFlags &= ~ImGuiConfigFlags_NoMouse;
    auto menu = std::make_unique<panel>( get_avatar(), get_map(), false, page );
    return choose( *menu );
}
item_location choose_use_item( const use_denial &denial )
{
    return run_picker( use_item_page, [&]( panel &menu ) { return menu.choose_use( denial ); } );
}
drop_locations choose_drop_items( const std::function<bool( const item_location & )> &allowed )
{
    return run_picker( drop_item_page, [&]( panel &menu ) { return menu.choose_drop( allowed ); } );
}
void clear_resume()
{
    resume_after_activity = false;
    retained_panel.reset();
}
int scale_percent()
{
    return fp3d_survival_zoom::percents[fp3d_survival_zoom::index(
               get_option<int>( fp3d_survival_zoom::option ) )];
}
bool transfer_pending()
{
    return retained_panel != nullptr;
}
bool take_resume()
{
    const bool resume = resume_after_activity;
    resume_after_activity = false;
    return resume;
}
std::unique_ptr<cataimgui::window> create( avatar &you, map &here, int scale_percent, bool nearby,
        int initial_page, item_location initial_use, std::optional<tripoint_abs_ms> pickup_target,
        std::optional<tripoint_abs_ms> crafting_position )
{
    auto menu = std::make_unique<panel>( you, here, nearby, initial_page, initial_use, pickup_target );
    if( scale_percent > 0 ) {
        menu->set_preview_scale( scale_percent );
    }
    menu->set_crafting_position( crafting_position );
    return menu;
}

std::unique_ptr<cataimgui::window> open_peer_inventory(
    const std::shared_ptr<fp3d_multiplayer::inventory_snapshot> &snapshot, const SDL_Renderer_Ptr *renderer )
{
    auto menu = std::make_unique<panel>( get_avatar(), get_map(), false, 0, item_location(),
                                        std::nullopt, snapshot, false, false, renderer );
    menu->open_live_world();
    return menu;
}

std::unique_ptr<cataimgui::window> open_realtime( avatar &you, map &here, int page,
        std::optional<tripoint_abs_ms> pickup_target, bool nearby, bool cargo_only )
{
    auto menu = std::make_unique<panel>( you, here, nearby, page, item_location(), pickup_target,
                                        nullptr, cargo_only, true );
    menu->open_live_world();
    return menu;
}

bool close_realtime_popup( cataimgui::window &menu )
{
    auto *inventory = dynamic_cast<panel *>( &menu );
    return inventory && inventory->close_live_popup();
}

std::optional<realtime_operation> take_realtime_operation( cataimgui::window &menu )
{
    return static_cast<panel &>( menu ).take_live_operation();
}

void update_realtime( cataimgui::window &menu, bool busy, bool refresh,
                      std::optional<std::string> feedback, std::optional<tripoint_abs_ms> cargo_position )
{
    static_cast<panel &>( menu ).update_live_world( busy, refresh, std::move( feedback ), cargo_position );
}
std::optional<fp3d_inventory::operation> show( avatar &you, map &here, bool nearby,
        int initial_page, std::optional<tripoint_abs_ms> pickup_target,
        std::optional<tripoint_abs_ms> crafting_position, bool thinking )
{
    fp3d_input::world_gestures().cancel();
    fp3d_compositor::set_input_context( "FP3D_PANEL" );
    ImGuiIO &imgui_io = ImGui::GetIO();
    const bool no_mouse = imgui_io.ConfigFlags & ImGuiConfigFlags_NoMouse;
    imgui_io.ConfigFlags &= ~ImGuiConfigFlags_NoMouse;
    auto menu = retained_panel && !realtime::live_menu_active() ? std::move( retained_panel ) :
                std::make_unique<panel>( you, here, nearby, initial_page,
                item_location(), pickup_target );
    if( crafting_position ) {
        menu->set_crafting_position( crafting_position );
    }
    if( thinking ) {
        menu->show_thinking();
    }
    menu->resume();
    auto result = menu->run();
    // A live workbench belongs to the current interaction. Do not resurrect it
    // in the next menu after the project or the vehicle has changed.
    const bool waiting = menu->waiting() && !realtime::live_menu_active();
    if( realtime::live_menu_active() ) {
        resume_after_activity = false;
    }
    if( waiting ) { retained_panel = std::move( menu ); }
    if( no_mouse ) {
        imgui_io.ConfigFlags |= ImGuiConfigFlags_NoMouse;
    }
    if( !waiting ) { fp3d_compositor::set_input_context( "DEFAULTMODE" ); }
    return result;
}
}
#endif
