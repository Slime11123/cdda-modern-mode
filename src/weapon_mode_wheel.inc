// Drawn in the same pixel space as the hotbar, including the remote HUD callback.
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
    static constexpr float tau = 6.28318530718f;

    int sector( float x, float y ) const {
        SDL_RenderCoordinatesFromWindow( renderer.get(), x, y, &x, &y );
        x -= cx;
        y -= cy;
        const float distance = std::hypot( x, y );
        if( distance < radius * .29f || distance > radius * 1.12f || choices.empty() ) {
            return -1;
        }
        const int n = static_cast<int>( choices.size() );
        return ( static_cast<int>( std::round( std::atan2( x, -y ) * n / tau ) ) + n ) % n;
    }

    void finish( int index ) {
        if( index >= 0 && index < static_cast<int>( choices.size() ) ) {
            const auto &id = choices[index].id;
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
            ( remote && !fp3d_multiplayer::peer_view::presented ) ||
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
                finish( sector( e.button.x, e.button.y ) );
            } else if( up ) {
                finish( -1 );
            }
            return true;
        }
        if( e.type == SDL_EVENT_MOUSE_WHEEL ) {
            const int n = static_cast<int>( choices.size() );
            hover = ( ( hover < 0 ? current : hover ) + ( e.wheel.y > 0 ? -1 : 1 ) + n ) % n;
            return true;
        }
        if( e.type == SDL_EVENT_KEY_DOWN ) {
            if( !e.key.repeat ) {
                if( e.key.key == SDLK_ESCAPE ) {
                    finish( -1 );
                } else if( e.key.key == SDLK_RETURN ) {
                    finish( hover );
                } else if( e.key.key >= SDLK_1 && e.key.key <= SDLK_9 &&
                           e.key.key - SDLK_1 < choices.size() ) {
                    finish( e.key.key - SDLK_1 );
                }
            }
            return true;
        }
        return false;
    }

    void draw( const SDL_Rect &view, const SDL_Rect &anchor, const std::string &held,
               const std::string &mode, const fp3d_multiplayer::peer_view *source, bool realtime ) {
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
            if( weapon_mode::wheel_open ) {
                finish( -1 );
            }
            pressed = false;
            weapon = held;
            remote = peer;
            seconds = realtime;
            chinese = fp3d_ui::uses_chinese();
        }
        choices = std::move( next );
        if( choices.empty() || !weapon_mode::input_allowed() ) {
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
            draw_string( *font, renderer, geometry, line,
                         point( x - utf8_width( line ) * fw / 2, y - fh / 2 ), color );
        };
        const auto strip = [&]( const std::string &s, int x, int y ) {
            const int w = std::min( view.w, ( utf8_width( s ) + 4 ) * fw );
            const SDL_Rect rect{ std::clamp( x - w / 2, view.x, view.x + view.w - w ),
                                 y, w, fh + 10 };
            SDL_SetRenderDrawColor( renderer.get(), 12, 20, 26, 240 );
            RenderFillRectPixels( renderer.get(), &rect );
            SDL_SetRenderDrawColor( renderer.get(), 211, 168, 77, 230 );
            RenderRectPixels( renderer.get(), &rect );
            label( s, rect.x + rect.w / 2, rect.y + rect.h / 2, rect.w - fw, 11 );
        };
        const std::string hint = choices.size() > 1 ? text( "  [MMB]", "  [中键]" ) : "";
        const bool defense = weapon_mode::defensive( choices[current].id );
        const bool held_down = defense && !weapon_mode::wheel_open &&
                               ( remote ? ( SDL_GetMouseState( nullptr, nullptr ) & SDL_BUTTON_LMASK ) != 0 :
                                 g && weapon_mode::guarding( get_avatar() ) );
        const std::string prefix = defense ? ( held_down ? text( "Guarding · ", "防御中 · " ) :
                                   text( "Hold LMB · ", "按住左键 · " ) ) : text( "Attack · ", "攻击模式 · " );
        strip( prefix + choices[current].label + hint + ( choices.size() == 1 ? "  " + passive : "" ),
               anchor.x + anchor.w / 2, std::max( view.y, anchor.y - fh - 15 ) );
        if( !weapon_mode::wheel_open ) {
            return;
        }
        cx = view.x + view.w / 2;
        cy = view.y + view.h / 2;
        radius = std::max( 1, std::min( { view.w / 2 - 8, view.h / 2 - fh * 2 - 22, fh * 12 } ) );
        SDL_SetRenderDrawColor( renderer.get(), 3, 7, 12, 130 );
        RenderFillRectPixels( renderer.get(), &view );
        const int n = static_cast<int>( choices.size() );
        const float sweep = tau / n;
        const int active = hover < 0 ? current : hover;
        for( int i = 0; i < n; ++i ) {
            const float mid = i * sweep;
            const SDL_FColor fill = i == active ? SDL_FColor{ .53f, .35f, .09f, .98f } :
                                    i == current ? SDL_FColor{ .10f, .31f, .31f, .98f } :
                                    SDL_FColor{ .06f, .11f, .15f, .96f };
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
            label( std::to_string( i + 1 ) + " " + choices[i].label,
                   cx + std::lround( std::sin( mid ) * radius * .65f ),
                   cy - std::lround( std::cos( mid ) * radius * .65f ),
                   std::min( std::abs( std::sin( mid ) ) > .6f ? radius * 2 / 3 : radius,
                             static_cast<int>( radius * .63f * sweep ) ), i == active ? 11 : 15 );
        }
        label( text( "Attack", "攻击模式" ), cx, cy - fh / 2, radius / 2, 11 );
        label( "Esc", cx, cy + fh / 2, radius / 2, 15 );
        strip( passive.empty() ? text( "Click to select  ·  Esc to cancel", "左键选择  ·  Esc 取消" ) : passive,
               cx, cy - radius - fh - 17 );
        strip( choices[active].label + " · " + choices[active].detail, cx, cy + radius + 7 );
    }
};
weapon_wheel_state weapon_wheel;
} // namespace
