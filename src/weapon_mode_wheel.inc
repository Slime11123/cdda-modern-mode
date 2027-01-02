// Drawn in the same pixel space as the hotbar, including the remote HUD callback.
#include "weapon_mode_wheel_layout.h"
namespace
{
struct weapon_wheel_state {
    std::string weapon;
    std::vector<weapon_mode::option> choices;
    std::string passive;
    bool remote = false;
    bool seconds = false;
    bool chinese = false;
    bool pressed = false;
    float travel = 0;
    int cx = 0;
    int cy = 0;
    int radius = 0;
    int hover = -1;
    int current = 0;
    weapon_mode::wheel_pages pages;
    static constexpr int center_button = weapon_mode::wheel_pages::center_button;

    void turn_page( int delta ) {
        pages.turn( delta );
        hover = -1;
    }
    static constexpr float tau = weapon_mode::wheel_pages::tau;

    int sector( float x, float y ) const {
        SDL_RenderCoordinatesFromWindow( renderer.get(), x, y, &x, &y );
        return pages.hit( x - cx, y - cy, radius );
    }

    void finish( int index ) {
        if( index >= 0 && index < static_cast<int>( choices.size() ) ) {
            if( choices[index].locked ) {
                hover = index;
                return;
            }
            const auto &id = choices[index].id;
            fp3d_spell_mode::selected.reset();
            if( remote ) {
                weapon_mode::peer_request = "mode:" + weapon + ":" + id;
            } else if( g && weapon_mode::select( get_avatar(), weapon, id ) ) {
                current = index;
                g->invalidate_main_ui_adaptor();
            }
        }
        weapon_mode::show( false );
        hover = -1;
    }

    bool handle( const SDL_Event &e ) {
        const bool down = e.type == SDL_EVENT_MOUSE_BUTTON_DOWN;
        const bool up = e.type == SDL_EVENT_MOUSE_BUTTON_UP;
        if( !remote && !seconds && g && !choices.empty() ) {
            if( e.type == SDL_EVENT_WINDOW_FOCUS_LOST || ( up && e.button.button == SDL_BUTTON_LEFT ) ||
                ( down && e.button.button == SDL_BUTTON_MIDDLE ) ) {
                const bool was_guarding = weapon_mode::guarding( get_avatar() );
                weapon_mode::hold( get_avatar(), false );
                if( was_guarding && up ) {
                    return true;
                }
            }
            if( !weapon_mode::wheel_open && down && e.button.button == SDL_BUTTON_LEFT &&
                weapon_mode::input_allowed() && weapon_mode::defense_selected( get_avatar() ) ) {
                if( !handle_fp3d_hud_mouse( e ) ) {
                    weapon_mode::hold( get_avatar(), true );
                }
                return true;
            }
        }
        if( !weapon_mode::wheel_open && !pressed && !( down && e.button.button == SDL_BUTTON_MIDDLE ) ) {
            return false;
        }
        if( e.type == SDL_EVENT_WINDOW_FOCUS_LOST || !weapon_mode::input_allowed() ||
            // The 2D renderer releases its transient peer pointer after every present.
            // input_allowed checks the session and modal state between frames.
            ( remote && !fp3d_multiplayer::chat::active() ) ||
            ( fp3d_compositor::uses_hud() && !get_option<bool>( "FP3D_HUD_HOTBAR_VISIBLE" ) ) ||
            fp3d_multiplayer::chat::typing() || choices.size() < 2 ) {
            pressed = false;
            if( weapon_mode::wheel_open ) {
                finish( -1 );
            }
            return false;
        }
        if( !weapon_mode::wheel_open ) {
            if( pressed && e.type == SDL_EVENT_MOUSE_MOTION ) {
                travel += std::hypot( e.motion.xrel, e.motion.yrel );
            }
            if( !( down || up ) || e.button.button != SDL_BUTTON_MIDDLE ||
                e.button.windowID != SDL_GetWindowID( window.get() ) ) {
                return false;
            }
            // Let the camera see both edges of a drag. A click opens on release.
            if( down ) {
                pressed = true;
                travel = 0;
                // Only the orbit camera needs the press. Do not forward a middle
                // button event to the default action map in turn-based play.
                fp3d_compositor::process_event( e );
                return true;
            }
            if( !std::exchange( pressed, false ) ) {
                return false;
            }
            fp3d_compositor::process_event( e );
            if( travel > 7 ) {
                return true;
            }
            pages.open( current );
            weapon_mode::show( true );
            SDL_ShowCursor();
            hover = -1;
            return true;
        }
        if( e.type == SDL_EVENT_MOUSE_MOTION ) {
            hover = sector( e.motion.x, e.motion.y );
            return true;
        }
        if( down || up ) {
            if( up && e.button.button == SDL_BUTTON_LEFT ) {
                const int hit = sector( e.button.x, e.button.y );
                if( hit == center_button ) {
                    turn_page( 1 );
                } else {
                    finish( hit );
                }
            } else if( up ) {
                finish( -1 );
            }
            return true;
        }
        if( e.type == SDL_EVENT_MOUSE_WHEEL ) {
            const int delta = e.wheel.y > 0 ? -1 : 1;
            if( pages.count() > 1 ) {
                turn_page( delta );
            } else {
                const int n = pages.slots();
                hover = ( ( hover < 0 ? current : hover ) + delta + n ) % n;
            }
            return true;
        }
        if( e.type == SDL_EVENT_KEY_DOWN ) {
            if( !e.key.repeat ) {
                if( e.key.key == SDLK_ESCAPE ) {
                    finish( -1 );
                } else if( e.key.key == SDLK_RETURN ) {
                    if( hover == center_button ) {
                        turn_page( 1 );
                    } else {
                        finish( hover < 0 ? pages.preview( current ) : hover );
                    }
                } else if( e.key.key >= SDLK_1 && e.key.key <= SDLK_4 ) {
                    const int index = pages.index( e.key.key - SDLK_1 );
                    if( index >= 0 ) {
                        finish( index );
                    }
                }
            }
            return true;
        }
        return false;
    }

    void draw( const SDL_Rect &view, const SDL_Rect &anchor, const std::string &held,
               const std::string &mode, const fp3d_multiplayer::peer_view *source, bool realtime ) {
        draw( view, anchor, held, mode, source, realtime, false, false,
        []( const SDL_Rect & ) {}, []() {}, false );
    }

    template<typename BeginBadge, typename EndBadge>
    void draw( const SDL_Rect &view, const SDL_Rect &anchor, const std::string &held,
               const std::string &mode, const fp3d_multiplayer::peer_view *source, bool realtime,
               bool preview, bool positioned, BeginBadge begin_badge, EndBadge end_badge,
               bool modern = true ) {
        const bool peer = source != nullptr;
        using fp3d_ui::text;
        // Style buffs, skill thresholds and peer snapshots can change without an item swap.
        const auto local = peer || !g ? std::vector<weapon_mode::option>() :
                           weapon_mode::options( get_avatar(), realtime );
        const auto &available = peer ? source->weapon_choices : local;
        std::vector<weapon_mode::option> next;
        passive.clear();
        for( const auto &entry : available ) {
            if( entry.passive ) {
                passive += ( passive.empty() ? text( "Auto · ", "自动触发 · " ) : " / " ) + entry.label;
            } else {
                next.push_back( entry );
            }
        }
        if( weapon != held || remote != peer || seconds != realtime || chinese != fp3d_ui::uses_chinese() ||
            !std::equal( next.begin(), next.end(), choices.begin(), choices.end(),
        []( const auto &a, const auto &b ) {
            return a.id == b.id;
        } ) ) {
            if( !preview && weapon_mode::wheel_open ) {
                finish( -1 );
            }
            pressed = false;
            weapon = held;
            remote = peer;
            seconds = realtime;
            chinese = fp3d_ui::uses_chinese();
        }
        const auto *magic = realtime && !preview && fp3d_spell_mode::selected &&
                            !fp3d_spell_mode::buttons.weapon ? &*fp3d_spell_mode::selected : nullptr;
        // The turn-based HUD can describe an existing cast, but never arms a
        // gesture or changes the native target picker.
        fp3d_spell_mode::selection turn_cast;
        if( !realtime && !peer && !preview && g && fp3d_compositor::uses_hud() &&
            get_avatar().activity.id().str() == "ACT_SPELLCASTING" && fp3d_modern_ui::magiclysm_enabled() ) {
            const auto &job = get_avatar().activity;
            const spell_id id( job.name );
            if( id.is_valid() && !job.targets.empty() && job.targets.front() &&
                job.values.size() == 3 && job.values[0] >= 0 ) {
                const scoped_rng_restore preserve_preview_rng;
                spell sp( id );
                sp.set_exp( sp.exp_for_level( std::min( job.values[0], sp.get_max_level( get_avatar() ) ) ) );
                turn_cast.name = sp.name();
                turn_cast.level = sp.get_level();
                turn_cast.price = job.values[2] ?
                                  std::to_string( sp.energy_cost( get_avatar() ) ) + " " + sp.energy_string() :
                                  std::to_string( job.targets.front()->type->charges_to_use() ) + text( " charge", " 充能" );
                turn_cast.failure = job.values[1] ? 0 :
                                    static_cast<int>( std::round( 100 * sp.spell_fail( get_avatar() ) ) );
                magic = &turn_cast;
            } else if( id.is_valid() && get_avatar().magic->knows_spell( id ) ) {
                const spell &sp = get_avatar().magic->get_spell( id );
                const scoped_rng_restore preserve_preview_rng;
                turn_cast.name = sp.name();
                turn_cast.level = sp.get_level();
                turn_cast.price = std::to_string( sp.energy_cost( get_avatar() ) ) + " " + sp.energy_string();
                turn_cast.failure = static_cast<int>( std::round( 100 * sp.spell_fail( get_avatar() ) ) );
                magic = &turn_cast;
            }
        }
        if( next.empty() && magic ) {
            next.push_back( { "", "", "", false, true } );
        }
        choices = std::move( next );
        pages.total = static_cast<int>( choices.size() );
        if( pages.page >= pages.count() ) {
            pages.page = 0;
            hover = -1;
        }
        if( choices.empty() || ( !preview && !weapon_mode::input_allowed() ) ) {
            return;
        }
        current = 0;
        for( size_t i = 1; i < choices.size(); ++i ) {
            if( choices[i].id == mode ) {
                current = static_cast<int>( i );
            }
        }
        const int fw = font->width;
        const int fh = font->height;
        const auto label = [&]( const std::string &s, int x, int y, int width, int color ) {
            const auto line = utf8_truncate( s, std::max( 1, width / fw ) );
            hud_paint::label( line, point( x - utf8_width( line ) * fw / 2, y - fh / 2 ), color, modern );
        };
        const auto strip_frame = [&]( const SDL_Rect & rect ) {
            if( modern ) {
                hud_paint::surface( rect );
                return;
            }
            SDL_SetRenderDrawColor( renderer.get(), 12, 20, 26, 240 );
            RenderFillRectPixels( renderer.get(), &rect );
            SDL_SetRenderDrawColor( renderer.get(), 211, 168, 77, 230 );
            RenderRectPixels( renderer.get(), &rect );
        };
        const auto strip = [&]( const std::string &s, int x, int y ) {
            const int w = std::min( view.w, ( utf8_width( s ) + 4 ) * fw );
            const SDL_Rect rect{ std::clamp( x - w / 2, view.x, view.x + view.w - w ),
                                 y, w, fh + 10 };
            strip_frame( rect );
            label( s, rect.x + rect.w / 2, rect.y + rect.h / 2, rect.w - fw, 11 );
        };
        const auto *overlay = peer ? source->visible_spell_overlay() :
                              ( fp3d_spell_mode::overlay ? &*fp3d_spell_mode::overlay : nullptr );
        const auto *mutation = realtime && !preview && fp3d_abilities::aimed_mutation ?
                               &*fp3d_abilities::aimed_mutation : nullptr;
        const std::string hint = mutation ? fp3d_abilities::targeting_hint() :
                                 magic == &turn_cast ? "" :
                                 magic && magic->layer_aim ? std::string( text( "  PgUp/PgDn Z ", "  PgUp/PgDn 层差 " ) ) +
                                 ( magic->layer > 0 ? "+" : "" ) + std::to_string( magic->layer ) + text( "  [X] Cancel", "  [X] 取消" ) :
                                 magic && overlay && !overlay->valid ? text( " · Invalid target", " · 目标无效" ) :
                                 magic && overlay && overlay->variable && magic->id == "druid_summon_brambles" ?
                                 text( " · Arc / line", " · 弧形或直线" ) :
                                 magic && overlay && overlay->variable ? text( " · Variable area", " · 范围可变" ) :
                                 magic && magic->locked_monster ? text( "  Locked · Hold LMB", "  已锁定 · 长按左键" ) :
                                 magic ? text( "  [X] Cancel", "  [X] 取消" ) :
                                 choices.size() > 1 ? text( "  [MMB]", "  [中键]" ) : "";
        const bool defense = weapon_mode::defensive( choices[current].id );
        const bool held_down = defense && !weapon_mode::wheel_open &&
                               ( remote ? ( SDL_GetMouseState( nullptr, nullptr ) & SDL_BUTTON_LMASK ) != 0 :
                                 g && weapon_mode::guarding( get_avatar() ) );
        const std::string prefix = mutation ? mutation->name + text( " · Range ", " · 射程 " ) +
                                   std::to_string( mutation->range ) + " · " :
                                   magic ? magic->name + " Lv." + std::to_string( magic->level ) + " · " :
                                   defense ? ( held_down ? text( "Guarding · ", "防御中 · " ) :
                                   text( "Hold LMB · ", "按住左键 · " ) ) : text( "Attack · ", "攻击模式 · " );
        const auto progress = peer ? source->attack_progress : fp3d_attack_bar::progress;
        const bool casting = magic && fp3d_spell_mode::buttons.casting && progress;
        std::string active_mode = mutation ? "" : choices[current].label;
        if( magic ) {
            active_mode = magic->price + text( " · Fail ", " · 失败 " ) +
                          std::to_string( magic->failure ) + "%";
            if( magic == &turn_cast ) {
                active_mode += " · " + std::to_string( get_avatar().activity.moves_left ) +
                               text( " moves left", " 剩余行动点" );
            } else if( casting ) {
                const auto work = peer ? source->work : fp3d_hud::activity_status( get_avatar(), get_map() );
                const std::string remaining = work && !work->remaining.empty() ? work->remaining :
                                              std::to_string( static_cast<int>( *progress * 100 ) ) + "%";
                active_mode = text( "Casting ", "施法中 " ) + remaining + " · " + active_mode;
            } else if( realtime::script_aim( magic->id ) ) {
                active_mode += text( " · Aim", " · 指向" );
            } else {
                active_mode += magic->automatic ? text( " · Auto", " · 自动目标" ) :
                               text( " · Range ", " · 射程 " ) + std::to_string( magic->range );
            }
        }
        const std::string summary = prefix + active_mode + hint +
                                    ( !mutation && !magic && choices.size() == 1 ? "  " + passive : "" );
        constexpr int gap = 6;
        // A manually placed badge has the full canvas available, even when the
        // shortcut bar moves against the left edge.
        const SDL_Rect fallback = positioned ? SDL_Rect{} : anchor;
        const int side = weapon_mode::mode_strip_side_width( view, fallback, gap );
        const int min_side = 8 * fw;
        const int preferred = ( utf8_width( summary ) + 4 ) * fw;
        const bool compact = side >= min_side && side < preferred && view.h >= 2 * fh + 10;
        const SDL_Rect badge = weapon_mode::mode_strip_rect( view, fallback, preferred,
                               ( compact ? 2 : 1 ) * fh + 10, min_side, gap );
        if( badge.w > 0 ) {
            begin_badge( badge );
            strip_frame( badge );
            const int x = badge.x + badge.w / 2;
            if( compact ) {
                label( prefix.substr( 0, prefix.rfind( " · " ) ), x, badge.y + 5 + fh / 2,
                       badge.w - fw, 11 );
                label( active_mode + hint, x, badge.y + 5 + fh + fh / 2, badge.w - fw, 11 );
            } else {
                label( summary, x, badge.y + badge.h / 2, badge.w - fw, 11 );
            }
            end_badge();
        }
        if( preview || !weapon_mode::wheel_open ) {
            return;
        }
        cx = view.x + view.w / 2;
        cy = view.y + view.h / 2;
        radius = std::max( 1, std::min( { view.w / 2 - 8, view.h / 2 - fh * 2 - 22, fh * 12 } ) );
        if( modern ) {
            hud_paint::color( world_panel_style::inset, 130 );
        } else {
            SDL_SetRenderDrawColor( renderer.get(), 3, 7, 12, 130 );
        }
        RenderFillRectPixels( renderer.get(), &view );
        const int n = pages.slots();
        const float sweep = tau / n;
        const int active = hover < 0 ? pages.preview( current ) : hover;
        for( int slot = 0; slot < n; ++slot ) {
            const int i = pages.index( slot );
            const float mid = slot * sweep;
            SDL_FColor fill;
            if( modern ) {
                const auto tint = i == active ? world_panel_style::primary :
                                  i == current ? world_panel_style::selected_row : world_panel_style::surface;
                fill = { tint.r / 255.f, tint.g / 255.f, tint.b / 255.f, .98f };
            } else {
                fill = i == active ? SDL_FColor{ .53f, .35f, .09f, .98f } :
                       i == current ? SDL_FColor{ .10f, .31f, .31f, .98f } :
                       SDL_FColor{ .06f, .11f, .15f, .96f };
            }
            const auto vertex = [&]( float angle, float r ) {
                return SDL_Vertex{ { cx + std::sin( angle ) * r, cy - std::cos( angle ) * r },
                                   fill, { 0, 0 } };
            };
            std::array<SDL_Vertex, 32 * 6> mesh;
            const float start = mid - sweep / 2 + .012f;
            const float step = ( sweep - .024f ) / 32;
            for( int k = 0; k < 32; ++k ) {
                const float a = start + k * step;
                const float b = a + step;
                auto *v = mesh.data() + k * 6;
                v[0] = vertex( a, radius * .29f );
                v[1] = vertex( a, radius );
                v[2] = vertex( b, radius );
                v[3] = v[0];
                v[4] = v[2];
                v[5] = vertex( b, radius * .29f );
            }
            SDL_RenderGeometry( renderer.get(), nullptr, mesh.data(), static_cast<int>( mesh.size() ),
                                nullptr, 0 );
            label( std::to_string( slot + 1 ) + " " + choices[i].label,
                   cx + std::lround( std::sin( mid ) * radius * .65f ),
                   cy - std::lround( std::cos( mid ) * radius * .65f ),
                   std::min( std::abs( std::sin( mid ) ) > .6f ? radius * 2 / 3 : radius,
                             static_cast<int>( radius * .63f * sweep ) ), choices[i].locked ? 8 : i == active ? 11 : 15 );
        }
        if( pages.count() > 1 ) {
            const int r = static_cast<int>( radius * .28f );
            const bool over = hover == center_button;
            if( modern ) {
                hud_paint::color( over ? world_panel_style::primary : world_panel_style::inset );
            } else {
                SDL_SetRenderDrawColor( renderer.get(), over ? 123 : 23, over ? 83 : 44, 49, 255 );
            }
            for( int dy = -r; dy <= r; ++dy ) {
                const int dx = static_cast<int>( std::sqrt( r * r - dy * dy ) );
                const SDL_Rect line{ cx - dx, cy + dy, 2 * dx + 1, 1 };
                RenderFillRectPixels( renderer.get(), &line );
            }
            label( text( "Next", "翻页" ), cx, cy - fh / 2, radius / 2, 11 );
            label( std::to_string( pages.page + 1 ) + "/" + std::to_string( pages.count() ),
                   cx, cy + fh / 2, radius / 2, 15 );
        } else {
            label( text( "Attack", "攻击模式" ), cx, cy - fh / 2, radius / 2, 11 );
            label( "Esc", cx, cy + fh / 2, radius / 2, 15 );
        }
        strip( passive.empty() ? text( "Click to select  ·  Esc to cancel", "左键选择  ·  Esc 取消" ) : passive,
               cx, cy - radius - fh - 17 );
        strip( hover == center_button ? text( "Click or scroll to change pages", "点击圆心或滚动鼠标滚轮翻页" ) :
               choices[active].label + " · " + choices[active].detail, cx, cy + radius + 7 );
    }
};
weapon_wheel_state weapon_wheel;
} // namespace
