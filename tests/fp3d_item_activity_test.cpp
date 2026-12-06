#include <array>
#include <cstdlib>
#include <memory>
#include <string>
#include <string_view>

#include "activity_actor_definitions.h"
#include "avatar.h"
#include "cata_catch.h"
#include "cata_scope_helpers.h"
#include "fp3d_compositor.h"
#include "fp3d_melee_activity.h"
#include "fp3d_player_actions.h"
#include "item.h"
#include "item_location.h"
#include "map.h"
#include "map_helpers.h"
#include "map_selector.h"
#include "player_activity.h"
#include "player_helpers.h"
#include "projectile.h"
#include "type_id.h"
#include "vehicle.h"

#if defined(TILES) && defined(ENABLE_FP3D) && defined(_WIN32)
#include <SDL3/SDL.h>

TEST_CASE( "Native item actions emit only their committed 3D player poses",
           "[.][fp3d][vrm][item_activity]" )
{
    using action = fp3d_player_model::activity_action;
    REQUIRE( std::getenv( "CDDA_FP3D_VRM_QA_STATE" ) );
    REQUIRE( SDL_InitSubSystem( SDL_INIT_VIDEO ) );
    on_out_of_scope quit_video( []() { SDL_QuitSubSystem( SDL_INIT_VIDEO ); } );
    const std::unique_ptr<SDL_Window, decltype( &SDL_DestroyWindow )> window(
        SDL_CreateWindow( "Item activity regression", 192, 128, SDL_WINDOW_HIDDEN ), SDL_DestroyWindow );
    REQUIRE( window );
    const std::unique_ptr<SDL_GPUDevice, decltype( &SDL_DestroyGPUDevice )> device(
        SDL_CreateGPUDevice( SDL_GPU_SHADERFORMAT_DXBC | SDL_GPU_SHADERFORMAT_DXIL,
                             false, "direct3d12" ), SDL_DestroyGPUDevice );
    REQUIRE( device );
    const std::unique_ptr<SDL_Renderer, decltype( &SDL_DestroyRenderer )> renderer(
        SDL_CreateGPURenderer( device.get(), window.get() ), SDL_DestroyRenderer );
    REQUIRE( renderer );
    on_out_of_scope release_compositor( []() { fp3d_compositor::release(); } );
    fp3d_compositor::attach( renderer.get(), window.get() );
    fp3d_compositor::apply_modes( true, true );
    fp3d_compositor::set_input_context( "DEFAULTMODE" );
    REQUIRE( fp3d_compositor::view_3d() );

    struct record {
        SDL_LogOutputFunction old = nullptr;
        void *old_data = nullptr;
        const SDL_LogPriority priority = SDL_GetLogPriority( SDL_LOG_CATEGORY_RENDER );
        static constexpr unsigned index( action a ) {
            return static_cast<unsigned>( a );
        }
        std::array<unsigned, static_cast<unsigned>( action::count )> events{};
        record() {
            SDL_GetLogOutputFunction( &old, &old_data );
            SDL_SetLogPriority( SDL_LOG_CATEGORY_RENDER, SDL_LOG_PRIORITY_INFO );
            SDL_SetLogOutputFunction( callback, this );
        }
        ~record() {
            SDL_SetLogOutputFunction( old, old_data );
            SDL_SetLogPriority( SDL_LOG_CATEGORY_RENDER, priority );
        }
        unsigned operator[]( action a ) const {
            return events[index( a )];
        }
        static void SDLCALL callback( void *user, int category, SDL_LogPriority level,
                                      const char *message ) {
            auto &self = *static_cast<record *>( user );
            std::string_view line( message );
            constexpr std::string_view prefix = "fp3d: queued player activity ";
            if( category == SDL_LOG_CATEGORY_RENDER && line.substr( 0, prefix.size() ) == prefix ) {
                line.remove_prefix( prefix.size() );
                const auto name = line.substr( 0, line.find( " (" ) );
                const auto &clips = fp3d_player_model::activity_clips;
                for( unsigned i = 0; i < clips.size(); ++i ) {
                    if( name == clips[i].name ) {
                        ++self.events[i];
                    }
                }
            }
            if( self.old ) {
                self.old( self.old_data, category, level, message );
            }
        }
    } logs;

    clear_map();
    clear_avatar();
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms origin( 59, 59, 0 );
    const tripoint_bub_ms east = origin + tripoint_rel_ms::east;
    you.setpos( here, origin );
    logs.events.fill( 0 );

    const auto worn = you.wear_item( item( itype_id( "hoodie" ) ) );
    REQUIRE( worn );
    CHECK( logs[action::equip] == 1 );
    REQUIRE( you.takeoff( item_location( you, &**worn ) ) );
    CHECK( logs[action::unequip] == 1 );
    CHECK_FALSE( you.wear_item( item( itype_id( "rock" ) ) ) );
    CHECK( logs[action::equip] == 1 );

    // Taking off the hoodie can auto-wield it when the avatar has no storage.
    you.remove_weapon();
    logs.events[record::index( action::wield )] = 0;

    item held( itype_id( "rock" ) );
    REQUIRE( you.wield( held ) );
    CHECK( logs[action::wield] == 1 );
    you.set_moves( 1000 );
    auto wielded = you.get_wielded_item();
    REQUIRE( wielded );
    drop_activity_actor drop( { drop_or_stash_item_info( wielded, 1 ) }, tripoint_rel_ms::east, true );
    player_activity drop_state( drop );
    drop.do_turn( drop_state, you );
    CHECK( logs[action::put_down_low] == 1 );
    CHECK( logs[action::put_down_high] == 0 );

    item &to_move = here.add_item_or_charges( origin, item( itype_id( "2x4" ) ) );
    REQUIRE_FALSE( to_move.is_null() );
    const auto map_loc = item_location( map_cursor( &here, origin ), &to_move );
    move_items_activity_actor transfer( { map_loc }, { 0 }, false, tripoint_rel_ms::east );
    player_activity move_state( transfer );
    you.set_moves( 1000 );
    transfer.do_turn( move_state, you );
    CHECK( logs[action::put_down_low] == 2 );

    move_items_activity_actor empty_transfer( {}, {}, false, tripoint_rel_ms::east );
    player_activity empty_state( empty_transfer );
    empty_transfer.do_turn( empty_state, you );
    CHECK( logs[action::put_down_low] == 2 );
    CHECK( logs[action::put_down_high] == 0 );

    here.ter_set( east, ter_str_id( "t_pavement" ).id() );
    vehicle *car = here.add_vehicle( vproto_id( "none" ), east, 0_degrees, 0, 0, false );
    REQUIRE( car );
    on_out_of_scope remove_car( [&]() { here.destroy_vehicle( car ); } );
    REQUIRE( car->install_part( here, point_rel_ms::zero, vpart_id( "frame" ) ) >= 0 );
    REQUIRE( car->install_part( here, point_rel_ms::zero, vpart_id( "trunk" ) ) >= 0 );
    car->set_owner( you );
    here.add_vehicle_to_cache( car );
    REQUIRE( here.veh_at( east ).cargo() );
    item &cargo_item = here.add_item_or_charges( origin, item( itype_id( "rock" ) ) );
    REQUIRE_FALSE( cargo_item.is_null() );
    const auto cargo_loc = item_location( map_cursor( &here, origin ), &cargo_item );
    move_items_activity_actor cargo_transfer( { cargo_loc }, { 0 }, true, tripoint_rel_ms::east );
    player_activity cargo_state( cargo_transfer );
    you.set_moves( 1000 );
    cargo_transfer.do_turn( cargo_state, you );
    CHECK( logs[action::put_down_high] == 1 );

    you.throw_item( east, item( itype_id( "rock" ) ), std::nullopt );
    CHECK( logs[action::throw_item] == 1 );
}
#endif



TEST_CASE( "3D visual melee motion follows the weapon family and special item identity",
           "[fp3d][melee_motion]" )
{
    using fp3d_player_model::melee_activity;
    using act = fp3d_player_model::activity_action;
    CHECK( melee_activity( item() ) == act::unarmed_punch );
    for( const auto &[id, expected] : std::array{
         std::pair{ "knife_hunting", act::melee_stab },
         std::pair{ "katana", act::melee_stab },
         std::pair{ "bat", act::melee_blunt },
         std::pair{ "hammer_sledge", act::melee_blunt },
         std::pair{ "mc_battleaxe", act::melee_blunt },
         std::pair{ "warhammer", act::melee_blunt },
         std::pair{ "spear_wood", act::melee_thrust },
         std::pair{ "halberd", act::melee_thrust },
         std::pair{ "bio_claws_weapon", act::melee_stab },
         std::pair{ "bio_blade_weapon", act::melee_stab },
         std::pair{ "bagh_nakha", act::melee_stab },
         std::pair{ "bullwhip", act::melee_blunt },
         std::pair{ "bullwhip_razor", act::melee_blunt },
         std::pair{ "dressage_whip", act::melee_blunt },
         std::pair{ "longbow", act::unarmed_punch }
    } ) {
        CAPTURE( id );
        REQUIRE( itype_id( id ).is_valid() );
        CHECK( melee_activity( item( itype_id( id ) ) ) == expected );
    }
}
