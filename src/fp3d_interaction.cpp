#include "fp3d_ui_language.h"
#include "fp3d_interaction.h"
#if defined(TILES) && defined(ENABLE_FP3D)
#include <algorithm>
#include <iterator>
#include <utility>
#include "activity_actor.h"
#include "activity_actor_definitions.h"
#include "avatar_action.h"
#include "avatar.h"
#include "character_id.h"
#include "cata_tiles.h"
#include "sdltiles.h"
#include "creature_tracker.h"
#include "fp3d_input.h"
#include "fp3d_reach.h"
#include "modern_reach.h"
#include "fp3d_panel_input.h"
#include "fp3d_inventory.h"
#include "fp3d_realtime_approach.h"
#include "fp3d_journal.h"
#include "fp3d_modern_ui.h"
#include "fp3d_use_menu.h"
#include "fp3d_compositor.h"
#include "fp3d_player_actions.h"
#include "fp3d_quick_menu.h"
#include "fp3d_window_actions.h"
#include "fp3d_realtime_2d_pose.h"
#include "fp3d_snapshot.h"
#include "game.h"
#include "enums.h"
#include "flag.h"
#include "magic_enchantment.h"
#include "gun_mode.h"
#include "iexamine.h"
#include "iuse.h"
#include "item.h"
#include "item_location.h"
#include "json.h"
#include "map.h"
#include "mapdata.h"
#include "submap.h"
#include "trap.h"
#include "messages.h"
#include "monster.h"
#include "mtype.h"
#include "npc.h"
#include "popup.h"
#include "ranged.h"
#include "realtime_bash.h"
#include "realtime_approach.h"
#include "realtime_collision.h"
#include "realtime_corpse_work.h"
#include "realtime_messages.h"
#include "realtime_climbing.h"
#include "realtime_robot.h"
#include "realtime_item_work.h"
#include "realtime_maple.h"
#include "realtime_sight.h"
#include "realtime_vehicle.h"
#include "realtime_modal_input.h"
#include "translations.h"
#include "vehicle.h"
#include "veh_type.h"
modern_reach::cue modern_reach::check_target( avatar &you, map &here, int range,
        const std::optional<fp3d_targeting::target> &hit )
{
    if( !hit || hit->origin != you.pos_abs() || hit->position == you.pos_abs() ||
        hit->position.z() != you.posz() ) {
        return cue::empty;
    }
    const auto p = here.get_bub( hit->position );
    if( !here.inbounds( p ) ) {
        return cue::empty;
    }
    const bool far = std::round( rl_dist_exact( you.pos_bub( here ), p ) ) > range;
    if( hit->type != fp3d_targeting::kind::creature ) {
        return !far && here.impassable( p ) ? cue::blocked : cue::empty;
    }
    const Creature *who = get_creature_tracker().creature_at( p );
    if( !who || who->is_dead_state() || !you.sees( here, *who ) ) {
        return cue::empty;
    }
    if( far ) {
        return cue::distant;
    }
    return you.is_targetable_creature( *who, range, true ) ? cue::ready : cue::blocked;
}

namespace fp3d_interaction
{
namespace
{
std::optional<request> arrived_2d_action;
std::optional<action_id> pending_direction_action;
bool matches_target( const fp3d_targeting::target &target, const avatar &you, const map &here );

enum class pipe_end { none, bottom, roof };

// Downspouts are native CLIMBABLE terrain, not stairs.  Keep the E-wheel
// separate so its requests still enter the original climb safety checks.
pipe_end downspout_end( const map &here, const tripoint_bub_ms &p )
{
    const int dir = realtime::pipe_direction( here.ter( p ).id().str() );
    if( dir ) {
        return dir > 0 ? pipe_end::bottom : pipe_end::roof;
    }
    return pipe_end::none;
}

class approach_activity : public realtime::approach_actor
{
    public:
        std::optional<tile_interaction> live;
        realtime::approach_state check( game &owner, const avatar &actor, const map &here ) const override;
        std::string action;
        std::string command;
        tripoint_abs_ms target;
        tripoint_abs_ms arrival;
        ter_str_id terrain;
        furn_str_id furniture;
        std::optional<character_id> person;
        std::string monster_type;
        weak_ptr_fast<monster> creature;
        int saved_monster = -1;
        std::optional<tripoint_abs_ms> vehicle_origin;
        int vehicle_part = -1;
        std::string vehicle_part_id;
        point vehicle_mount;

        approach_activity() = default;
        approach_activity( const fp3d_quick_menu::entry &choice, const tripoint_bub_ms &p,
                           const tripoint_bub_ms &destination, map &here,
                           const fp3d_targeting::target *picked ) :
            action( action_ident( choice.action ) ), command( choice.command ? choice.command : "" ),
            target( here.get_abs( p ) ), arrival( here.get_abs( destination ) ),
            terrain( here.ter( p ).id() ), furniture( here.furn( p ).id() ) {
            if( const auto *person_at_target = get_creature_tracker().creature_at<npc>( p ) ) {
                person = person_at_target->getID();
            }
            if( const auto *mon = get_creature_tracker().creature_at<monster>( p ) ) {
                creature = g->shared_from( *mon );
                monster_type = mon->type->id.str();
            }
            if( const auto vp = here.veh_at( p ) ) {
                vehicle_origin = vp->vehicle().pos_abs();
            }
            if( picked && picked->type == fp3d_targeting::kind::vehicle ) {
                vehicle_part = picked->vehicle_part;
                vehicle_part_id = picked->id;
                vehicle_mount = point( picked->vehicle_mount_x, picked->vehicle_mount_y );
            }
        }
        const activity_id &get_type() const override {
            static const activity_id id( "ACT_MODERN_2D_INTERACT" );
            return id;
        }
        std::unique_ptr<activity_actor> clone() const override {
            return std::make_unique<approach_activity>( *this );
        }
        void start( player_activity &act, Character &who ) override {
            act.set_to_null();
            if( live || get_creature_tracker().continuous_projection() ) {
                return;
            }
            arrived_2d_action.reset();
            if( !who.is_avatar() || who.pos_abs() != arrival ||
                ( fp3d_compositor::controls() != fp3d_input::mode::modern_2d &&
                  !fp3d_compositor::overhead() ) ) {
                return;
            }
            avatar &you = get_avatar();
            map &here = get_map();
            const auto p = here.get_bub( target );
            if( !here.inbounds( p ) || here.ter( p ).id() != terrain ||
                here.furn( p ).id() != furniture ) {
                return;
            }
            if( person ) {
                const auto *person_at_target = get_creature_tracker().creature_at<npc>( p );
                if( !person_at_target || person_at_target->getID() != *person ) { return; }
            }
            if( !monster_type.empty() ) {
                auto original = creature.lock();
                if( !original && saved_monster >= 0 ) {
                    original = get_creature_tracker().from_temporary_id( saved_monster );
                }
                if( !original || original.get() != get_creature_tracker().creature_at<monster>( p ) ||
                    original->type->id.str() != monster_type ) {
                    return;
                }
            }
            const auto vp = here.veh_at( p );
            if( vehicle_origin ? !vp || vp->vehicle().pos_abs() != *vehicle_origin : !!vp ) {
                return;
            }
            std::optional<fp3d_targeting::target> part;
            if( vehicle_part >= 0 ) {
                part = fp3d_targeting::target{ you.pos_abs(), target, fp3d_targeting::kind::vehicle,
                                              vehicle_part_id, std::nullopt, vehicle_part, vehicle_origin,
                                              vehicle_mount.x, vehicle_mount.y };
            }
            const fp3d_quick_menu::entry choice{ "", "", look_up_action( action ),
                                                command.empty() ? nullptr : command.c_str() };
            arrived_2d_action = resolve_2d_choice( choice, p, you, here, part ? &*part : nullptr );
        }
        void do_turn( player_activity &act, Character & ) override {
            act.set_to_null();
        }
        void finish( player_activity &act, Character & ) override {
            act.set_to_null();
        }
        void serialize( JsonOut &out ) const override {
            out.start_object();
            out.member( "action", action );
            out.member( "command", command );
            out.member( "target", target );
            out.member( "arrival", arrival );
            out.member( "terrain", terrain );
            out.member( "furniture", furniture );
            out.member( "person", person );
            out.member( "monster_type", monster_type );
            const auto mon = creature.lock();
            const int monster_id = mon && get_creature_tracker().creature_at<monster>( target ) == mon.get() ?
                                   get_creature_tracker().temporary_id( *mon ) : saved_monster;
            out.member( "monster_id", monster_id );
            out.member( "vehicle_origin", vehicle_origin );
            if( vehicle_part >= 0 ) {
                out.member( "vehicle_part", vehicle_part );
                out.member( "vehicle_part_id", vehicle_part_id );
                out.member( "vehicle_mount", vehicle_mount );
            }
            out.end_object();
        }
};
}

target_binding::target_binding( map &here, const fp3d_targeting::target &target )
{
    const auto tile = here.get_bub( target.position );
    if( !here.inbounds( tile ) ) {
        return;
    }
    terrain = here.ter( tile );
    furniture = here.furn( tile );
    if( const auto vp = here.veh_at( tile ) ) {
        vehicle_present = true;
        vehicle &veh = vp->vehicle();
        chassis = veh.get_safe_reference();
        part = target.vehicle_part;
        if( target.type == fp3d_targeting::kind::appliance ) {
            const auto appliance = vp.part_with_feature( VPFLAG_APPLIANCE, false );
            part = appliance ? appliance->part_index() : -1;
        }
        if( realtime::ensure_part_identity( veh, part ) ) {
            part_id = veh.part( part ).realtime_part_id;
        }
        if( const auto place = vp.part_with_feature( VPFLAG_BOARDABLE, true ) ) {
            seat = place->part_index();
            if( realtime::ensure_part_identity( veh, seat ) ) {
                seat_id = veh.part( seat ).realtime_part_id;
            }
        }
        if( const auto panel = vp.part_with_feature( VPFLAG_OPENABLE, false ) ) {
            door = panel->part_index();
            if( realtime::ensure_part_identity( veh, door ) ) {
                door_id = veh.part( door ).realtime_part_id;
            }
        }
    } else if( target.type == fp3d_targeting::kind::terrain ||
               target.type == fp3d_targeting::kind::furniture ) {
        fixture_revision = realtime::storage_revision( here, tile );
    }
    if( here.maptile_at( tile ).get_item_count() ) {
        auto stack = here.i_at( tile );
        object = std::prev( stack.end() )->get_safe_reference();
    }
}

bool target_binding::matches( const map &here, const fp3d_targeting::target &target,
                              const interaction_action &action ) const
{
    if( target.type == fp3d_targeting::kind::creature && creature_action( action ) ) {
        // The creature is bound by its entity ID, not by the ground under it.
        return true;
    }
    const auto tile = here.get_bub( target.position );
    if( !here.inbounds( tile ) || here.ter( tile ) != terrain || here.furn( tile ) != furniture ) {
        return false;
    }
    const auto vp = here.veh_at( tile );
    if( vehicle_present != !!vp ||
        ( fixture_revision && *fixture_revision != realtime::storage_revision( here, tile ) ) ) {
        return false;
    }
    if( vp ) {
        const vehicle &veh = vp->vehicle();
        const auto same_part = [&]( int index, std::uint64_t id ) {
            return id && index >= 0 && index < veh.part_count() && !veh.part( index ).removed &&
                   veh.part( index ).realtime_part_id == id;
        };
        if( !chassis || chassis.get() != &veh || ( part >= 0 && !same_part( part, part_id ) ) ) {
            return false;
        }
        if( action.command == "FP3D_BOARD_SEAT" ||
            ( seat >= 0 && ( action.command == "MODERN_2D_TRAVEL" || action.action == ACTION_CONTROL_VEHICLE ) ) ) {
            const auto place = vp.part_with_feature( VPFLAG_BOARDABLE, true );
            if( !place || !same_part( seat, seat_id ) || place->part_index() != static_cast<size_t>( seat ) ) {
                return false;
            }
            // Two rotated mounts may project into the same tile. A camera hit
            // must not authorize boarding the other mount selected by the tile cache.
            if( target.type == fp3d_targeting::kind::vehicle &&
                place->part().mount != point_rel_ms( target.vehicle_mount_x, target.vehicle_mount_y ) ) {
                return false;
            }
        }
        if( action.action == ACTION_OPEN || action.action == ACTION_CLOSE ) {
            const auto panel = vp.part_with_feature( VPFLAG_OPENABLE, false );
            if( !panel || !same_part( door, door_id ) ||
                ( vehicle_door_hit( target ) && target.vehicle_part != door ) ||
                panel->part_index() != static_cast<size_t>( door ) ) {
                return false;
            }
        }
    }
    if( target.type == fp3d_targeting::kind::item || action.action == ACTION_ITEMACTION ||
        action.command == "FP3D_PULP_NEARBY" ) {
        const auto stack = here.maptile_at( tile );
        return object && *object && stack.get_item_count() &&
               &stack.get_uppermost_item() == object->get();
    }
    return true;
}

std::optional<fp3d_targeting::target> realtime_camera_target( const map &here, const avatar &you,
        std::optional<fp3d_targeting::target> picked )
{
    if( !picked || !refresh_realtime_fixture( *picked, you, here ) ) {
        return std::nullopt;
    }
    // Keep the component hit by the camera. A tile lookup can substitute a
    // different vehicle part or a different occupant at the same position.
    const auto tile = here.get_bub( picked->position );
    // Bind the tree, including its terrain revision, when the ray hit its trunk.
    // The tap and receiver are map items and can change while E is held.
    if( picked->type == fp3d_targeting::kind::terrain && !here.has_furn( tile ) &&
        !here.veh_at( tile ) && ( realtime::fixed_pickup_storage( here, tile ) ||
                                  ( get_creature_tracker().continuous_projection() &&
                                    here.ter( tile )->has_examine( iexamine::tree_maple_tapped ) ) ) ) {
        return picked;
    }
    if( picked->type == fp3d_targeting::kind::item &&
        browse_pickup_target( here, tile ) ) {
        // Keep a directly hit bag even with a creature on the same tile.
        return picked;
    }
    if( picked->type != fp3d_targeting::kind::terrain && picked->type != fp3d_targeting::kind::item ) {
        return picked;
    }
    return tile_target( tile, you, here );
}

std::optional<realtime::cabin_destination> camera_cabin_destination( const map &here,
        const avatar &you, const fp3d_targeting::target &hit )
{
    if( !you.in_vehicle || you.controlling_vehicle || hit.type != fp3d_targeting::kind::vehicle ||
        !context_target_valid( hit, you, here ) ) {
        return std::nullopt;
    }
    vehicle *car = realtime::passenger_vehicle( here, you );
    const auto part = here.veh_at( here.get_bub( hit.position ) );
    if( !car || !part || &part->vehicle() != car || hit.vehicle_origin != car->pos_abs() ) {
        return std::nullopt;
    }
    const point_rel_ms mount( hit.vehicle_mount_x, hit.vehicle_mount_y );
    const int seat = car->part_with_feature( mount, VPFLAG_BOARDABLE, true );
    if( seat < 0 || seat == realtime::passenger_seat( *car, you ) ||
        car->abs_part_pos( seat ) != hit.position || !realtime::ensure_part_identity( *car, seat ) ) {
        return std::nullopt;
    }
    const realtime::cabin_destination goal{ car->get_safe_reference(), mount,
                                          car->part( seat ).realtime_part_id };
    if( goal.resolve( here, you ) != seat ) {
        return std::nullopt;
    }
    return goal;
}

void add_cabin_actions( std::vector<fp3d_quick_menu::entry> &choices, const map &here,
                        const avatar &you, const tripoint_abs_ms &tile,
                        const std::optional<realtime::cabin_destination> &walk,
                        const std::optional<realtime::cabin_cargo> &cargo )
{
    if( !walk && !cargo ) {
        return;
    }
    const int seat = walk ? walk->resolve( here, you ) : -1;
    const auto bay = cargo ? cargo->resolve( here, you ) : std::nullopt;
    // Do not transfer an invalid selection to the road underneath it.
    if( ( walk && seat < 0 ) || ( cargo && !bay ) ) {
        choices.clear();
        return;
    }
    // Only actions attached to the chassis can follow it through a turn.
    if( ( walk && ( realtime::vehicle_in_motion( *walk->chassis ) ||
                     walk->chassis->abs_part_pos( seat ) != tile ) ) ||
        ( cargo && ( realtime::vehicle_in_motion( *cargo->chassis ) || *bay != tile ) ) ) {
        choices.clear();
    }
    if( walk ) {
        choices.insert( choices.begin(), {
            fp3d_ui::text( "Walk Here Inside Vehicle", "在车内走到这里" ),
            fp3d_ui::text( "Follow the aisle to this position as the vehicle moves.",
                           "沿车内过道前往此处，目标随车辆移动。" ),
            ACTION_NULL, "REALTIME_CABIN_WALK"
        } );
    }
    if( cargo ) {
        choices.erase( std::remove_if( choices.begin(), choices.end(), []( const auto &entry ) {
            return entry.action == ACTION_PICKUP;
        } ), choices.end() );
        choices.insert( choices.begin(), {
            fp3d_ui::text( "Browse Vehicle Cargo", "查看车内货舱" ),
            fp3d_ui::text( "Browse this cargo bay as the vehicle moves.", "行驶中查看这个货舱的物品。" ),
            ACTION_NULL, "REALTIME_CABIN_CARGO"
        } );
    }
}

bool vehicle_door_hit( const fp3d_targeting::target &target )
{
    // Only a ray hit carries the panel outline. A 2D tile lookup may
    // happen to display a door over an item the player wants to pick up.
    if( target.type != fp3d_targeting::kind::vehicle || !target.outline || target.vehicle_part < 0 ) {
        return false;
    }
    const vpart_id id( target.id );
    return id.is_valid() && id->has_flag( VPFLAG_OPENABLE );
}

bool prefer_pickup_on_interact( const map &here, const fp3d_targeting::target &target )
{
    const auto tile = here.get_bub( target.position );
    if( target.type == fp3d_targeting::kind::creature || vehicle_door_hit( target ) ||
        !here.inbounds( tile ) || here.has_flag( ter_furn_flag::TFLAG_NO_PICKUP_ON_EXAMINE, tile ) ) {
        return false;
    }
    // A fitted spile is part of the tap, even when it is the only map item.
    if( get_creature_tracker().continuous_projection() &&
        here.ter( tile )->has_examine( iexamine::tree_maple_tapped ) ) {
        return false;
    }
    // Storage owns the tap even when empty. A single item in a sealed
    // machine must still go through the device rules below.
    if( !browse_pickup_target( here, tile ) ) {
        const auto contents = here.maptile_at( tile );
        if( contents.get_item_count() != 1 || !here.accessible_items( tile ) ) {
            return false;
        }
        const auto &top = contents.get_uppermost_item();
        return !top.is_container() && !top.is_corpse();
    }
    if( !get_creature_tracker().continuous_projection() ) {
        return true;
    }
    // Sealed processors have CONTAINER too. The wheel retains explicit pickup
    // wherever the map permits it. A finished kiln opens directly on its output.
    if( !here.accessible_items( tile ) || here.furn( tile )->has_examine( iexamine::stook_empty ) ) {
        return false;
    }
    if( here.furn( tile )->has_examine( iexamine::kiln_empty ) ) {
        const auto contents = here.maptile_at( tile );
        return contents.get_item_count() && contents.get_uppermost_item().typeId().str() == "charcoal";
    }
    return true;
}

bool can_browse_on_tap( const avatar &you, const map &here, fp3d_targeting::target target )
{
    if( you.is_mounted() || square_dist( you.pos_abs(), target.position ) > 1 ||
        !prefer_pickup_on_interact( here, target ) ) {
        return false;
    }
    // A ray through a gap can hit the floor. Resolve that hit exactly as key-down
    // does so the hint never advertises a locker when E would address an occupant.
    const auto picked = realtime_camera_target( here, you, std::move( target ) );
    if( !picked || picked->type == fp3d_targeting::kind::creature ) {
        return false;
    }
    const auto tile = here.get_bub( picked->position );
    // A closed door still needs opening first, even when cargo shares its tile.
    const auto door = here.veh_at( tile ).part_with_feature( VPFLAG_OPENABLE, false );
    return here.accessible_items( tile ) && here.could_see_items( tile, you ) &&
           !here.ter( tile )->open && !here.furn( tile )->open && ( !door || door->part().open );
}

bool creature_action( const interaction_action &entry )
{
    return entry.action == ACTION_CHAT ||
           ( entry.action == ACTION_EXAMINE && ( entry.command.empty() ||
                   entry.command == "REALTIME_ROBOT" ) ) ||
           entry.command == "FP3D_GUARD" || entry.command == "FP3D_FOLLOW";
}

// E can request a single step onto an adjacent stair or pipe. The actual
// vertical move still requires standing on the bound, revalidated tile.
bool vertical_approach( const avatar &actor, const fp3d_targeting::target &target,
                        const interaction_action &entry )
{
    return ( entry.action == ACTION_MOVE_UP || entry.action == ACTION_MOVE_DOWN ) &&
           target.type != fp3d_targeting::kind::creature && target.position.z() == actor.posz() &&
           square_dist( actor.pos_abs(), target.position ) == 1;
}

int tile_action_reach( const interaction_action &entry )
{
    return entry.action == ACTION_MOVE_UP || entry.action == ACTION_MOVE_DOWN ||
           entry.action == ACTION_SLEEP ? 0 : 1;
}

bool interaction_in_range( const avatar &actor, const map &here,
                           const fp3d_targeting::target &target, const interaction_action &entry )
{
    if( target.type == fp3d_targeting::kind::creature && creature_action( entry ) ) {
        const auto *who = fp3d_interaction::context_creature( target );
        if( entry.action == ACTION_CHAT ) {
            return who && who->as_npc() && realtime::can_speak_to_npc( actor, *who->as_npc(), here );
        }
        return who && realtime::within_interaction_reach( actor, *who, here );
    }
    return square_dist( actor.pos_abs(), target.position ) <= tile_action_reach( entry );
}

std::optional<character_id> tile_npc( const fp3d_targeting::target &target )
{
    if( const auto *who = fp3d_interaction::context_creature( target ) ) {
        if( const auto *person = who->as_npc() ) {
            return person->getID();
        }
    }
    return std::nullopt;
}

static const Creature *visible_occupant( const tripoint_bub_ms &p, const avatar &you,
                                        const map &here, const std::array<double, 2> &fraction );

std::optional<fp3d_targeting::target> current_target( const tile_interaction &interaction,
        game &owner, const avatar &u, const map &m )
{
    if( interaction.storage && !interaction.storage->matches( m ) ) {
        return std::nullopt;
    }
    const auto &original = interaction.target;
    if( interaction.binding && !interaction.binding->matches( m, original, interaction.action ) ) {
        return std::nullopt;
    }
    tripoint_abs_ms position = original.position;
    if( interaction.person && creature_action( interaction.action ) ) {
        const auto *person = owner.find_npc( *interaction.person );
        if( !person || person->is_dead_state() || !u.sees( m, *person ) ||
            ( interaction.action.action == ACTION_CHAT && !realtime::npc_available_for_dialogue( *person ) ) ) {
            return std::nullopt;
        }
        position = person->pos_abs();
    }
    auto current = original;
    current.origin = u.pos_abs();
    current.position = position;
    // The camera snapshot may be several ticks behind. Check live visibility
    // here, including during headless steps with no compositor.
    const auto tile = m.get_bub( position );
    if( u.is_dead_state() || u.is_blind() || tile.z() != u.posz() || !m.inbounds( tile ) ||
        !realtime::sees_interaction_tile( u, m, tile ) || !matches_target( current, u, m ) ||
        ( interaction.person && tile_npc( current ) != interaction.person ) ) {
        return std::nullopt;
    }
    // A creature arriving after an object menu opened must not inherit
    // its generic examine action, including during the approach.
    if( current.type != fp3d_targeting::kind::creature && creature_action( interaction.action ) &&
        visible_occupant( tile, u, m, { 0.5, 0.5 } ) ) {
        return std::nullopt;
    }
    return current;
}

realtime::approach_state approach_activity::check( game &owner, const avatar &actor,
        const map &here ) const
{
    if( !live || !live->binding || !get_creature_tracker().continuous_projection() ) {
        return realtime::approach_state::invalid;
    }
    const auto current = current_target( *live, owner, actor, here );
    if( !current ) {
        return realtime::approach_state::invalid;
    }
    return interaction_in_range( actor, here, *current, live->action ) ?
           realtime::approach_state::arrived : realtime::approach_state::walking;
}

player_activity make_approach( const tile_interaction &interaction )
{
    approach_activity goal;
    goal.live = interaction;
    goal.live->target.outline.reset();
    return player_activity( goal );
}

const tile_interaction *arrival_choice( const player_activity &job )
{
    const auto *goal = dynamic_cast<const approach_activity *>( job.get_actor() );
    return goal && goal->live ? &*goal->live : nullptr;
}

std::optional<request> take_2d_arrival()
{
    return std::exchange( arrived_2d_action, std::nullopt );
}

std::unique_ptr<activity_actor> deserialize_2d_interaction( JsonValue &data )
{
    auto result = std::make_unique<approach_activity>();
    const JsonObject object = data.get_object();
    object.read( "action", result->action );
    object.read( "command", result->command );
    object.read( "target", result->target );
    object.read( "arrival", result->arrival );
    object.read( "terrain", result->terrain );
    object.read( "furniture", result->furniture );
    object.read( "person", result->person );
    object.read( "monster_type", result->monster_type );
    object.read( "monster_id", result->saved_monster );
    object.read( "vehicle_origin", result->vehicle_origin );
    object.read( "vehicle_part", result->vehicle_part );
    object.read( "vehicle_part_id", result->vehicle_part_id );
    object.read( "vehicle_mount", result->vehicle_mount );
    return result;
}

bool can_quick_melee( const avatar &you, map &here, const tripoint_bub_ms &p )
{
    if( !here.inbounds( p ) || p.z() != you.posz() || you.is_dead_state() || you.is_blind() ||
        fp3d_input::vehicle_controls() || you.has_flag( json_character_flag( "CANNOT_ATTACK" ) ) ||
        you.has_active_mutation( trait_id( "SHELL2" ) ) ||
        you.has_active_mutation( trait_id( "SHELL3" ) ) || you.has_effect( efftype_id( "incorporeal" ) ) ) {
        return false;
    }
    const item_location weapon = you.get_wielded_item();
    const int reach = weapon ? weapon->reach_range( you ) : std::max( 1,
                      static_cast<int>( you.calculate_by_enchantment( 1, enchant_vals::mod::MELEE_RANGE_MODIFIER ) ) );
    // Reject distant cells before doing native visibility/path work.
    if( square_dist( you.pos_bub( here ), p ) > reach ) { return false; }
    const Creature *critter = get_creature_tracker().creature_at( p, true );
    return critter && critter->is_monster() && !critter->is_dead_state() &&
           you.sees( here, *critter ) && you.is_targetable_creature( *critter, reach, true ) &&
           ( reach != 1 || you.is_adjacent( critter, true ) );
}

bool melee( avatar &you, map &here, const tripoint_bub_ms &p )
{
    Creature *critter = get_creature_tracker().creature_at( p, true );
    if( you.is_dead_state() || you.is_blind() || fp3d_input::vehicle_controls() ||
        you.has_active_mutation( trait_id( "SHELL2" ) ) ||
        you.has_active_mutation( trait_id( "SHELL3" ) ) || you.has_effect( efftype_id( "incorporeal" ) ) ||
        !here.inbounds( p ) || p.z() != you.posz() ||
        ( square_dist( you.pos_bub( here ), p ) != 1 && !can_quick_melee( you, here, p ) ) ||
        !critter || critter->is_avatar() ||
        critter->is_dead_state() || !you.sees( here, *critter ) ) {
        fp3d_input::world_gestures().cancel();
        return false;
    }
    npc *person = critter->as_npc();
    const bool hostile = person ? person->is_enemy() :
                         critter->attitude_to( you ) == Creature::Attitude::HOSTILE;
    if( !hostile ) {
        // Disarm the held attack before opening a native, default-No dialog.
        // Closing it cannot turn the same physical press into another attack.
        fp3d_input::world_gestures().cancel();
        const auto origin = you.pos_abs();
        const auto identity = person ? person->getID() : character_id();
        const bool confirmed = query_popup().context( "YESNO" )
                               .message( fp3d_ui::text( "%s is not hostile. Attacking may provoke retaliation or harm your relationship. Attack anyway?", "%s 并非敌对目标。攻击可能导致其反击或失去友好关系。确定攻击？" ),
                                         critter->disp_name() )
                               .option( "YES" ).option( "NO" ).cursor( 1 ).allow_cancel( true )
                               .default_color( c_light_red ).query().action == "YES";
        fp3d_input::world_gestures().cancel();
        if( !confirmed || you.pos_abs() != origin ||
            get_creature_tracker().creature_at( p, true ) != critter ||
            ( person && person->getID() != identity ) || critter->is_dead_state() ||
            !you.sees( here, *critter ) ) {
            return false;
        }
    }
    if( !g->check_safe_mode_allowed() || !you.move_effects( true ) ||
        !you.try_break_relax_gas( _( "Your willpower asserts itself, and so do you!" ),
                                 _( "You're too pacified to strike anything…" ) ) ) {
        return false;
    }
    const int moves = you.get_moves();
    const int hp_before = critter->get_hp();
    const tripoint_abs_ms impact_position = critter->pos_abs();
    // Native combat directly: a stunned movement command could redirect to
    // another tile, displace a pet or walk after the selected creature dies.
    if( square_dist( you.pos_bub( here ), p ) > 1 ) {
        // Native reach combat retains stamina, intervening-creature checks and costs.
        you.reach_attack( p );
        return you.get_moves() < moves;
    }
    you.melee_attack( *critter, true );
    if( you.get_moves() >= moves ) {
        return false;
    }
    if( person ) {
        person->on_attacked( you );
    } else if( monster *mon = critter->as_monster() ) {
        if( critter->is_hallucination() ) {
            critter->die( &here, &you );
        }
        g->draw_hit_mon( p, *mon, mon->is_dead_state() );
    }
    const int damage = std::max( 0, hp_before - critter->get_hp() );
    if( critter->as_monster() && damage > 0 ) {
        fp3d_compositor::record_hit( impact_position, damage );
    }
    fp3d_compositor::melee_swing();
    return true;
}

bool begin_direction_selection( action_id action )
{
    switch( action ) {
        case ACTION_GRAB:
        case ACTION_OPEN:
        case ACTION_CLOSE:
        case ACTION_SMASH:
        case ACTION_DIR_DROP:
        case ACTION_EXAMINE:
        case ACTION_EXAMINE_AND_PICKUP:
        case ACTION_PICKUP:
        case ACTION_CHAT:
            pending_direction_action = action;
            add_msg( m_info, fp3d_compositor::overhead() ?
                     fp3d_ui::text( "Point at an adjacent target. Press E or left-click to confirm, Esc or right-click to cancel.", "将鼠标指向相邻目标，E/左键确认，Esc/右键取消。" ) :
                     fp3d_ui::text( "Aim at an adjacent target and press E to confirm. Switching modes cancels.", "将准星对准相邻目标并按 E 确认方向（切换模式可取消）。" ) );
            return true;
        default:
            return false;
    }
}

void cancel_direction_selection()
{
    pending_direction_action.reset();
}

bool direction_selection_pending()
{
    return pending_direction_action.has_value();
}

std::optional<action_id> direction_selection_action()
{
    return pending_direction_action;
}

std::string direction_selection_hint()
{
    if( !pending_direction_action ) {
        return {};
    }
    const char *name = *pending_direction_action == ACTION_GRAB ? fp3d_ui::text( "Grab and Drag", "拖拽" ) :
                       *pending_direction_action == ACTION_OPEN ? fp3d_ui::text( "Open", "打开" ) :
                       *pending_direction_action == ACTION_CLOSE ? fp3d_ui::text( "Close", "关闭" ) :
                       *pending_direction_action == ACTION_SMASH ? fp3d_ui::text( "Smash", "砸击" ) :
                       *pending_direction_action == ACTION_DIR_DROP ? fp3d_ui::text( "Drop in a Direction", "定向放下" ) :
                       *pending_direction_action == ACTION_PICKUP ? fp3d_ui::text( "Pick Up", "拾取" ) :
                       *pending_direction_action == ACTION_CHAT ? fp3d_ui::text( "Talk", "交谈" ) : fp3d_ui::text( "Examine", "查看" );
    return std::string( fp3d_ui::text( "Select target: ", "等待目标：" ) ) + name +
           ( fp3d_compositor::overhead() ? fp3d_ui::text( " · Point at an adjacent object. E/left-click confirms; Esc/right-click cancels.", " — 鼠标指向相邻物体，E/左键确认，Esc/右键取消" ) :
             fp3d_ui::text( " · Aim at an adjacent object and press E to confirm.", " — 准星对准相邻物体，按 E 确认" ) );
}

bool context_visible( const tripoint_bub_ms &p, const avatar &you, const map &here )
{
    return !you.is_dead_state() && !you.is_blind() && here.inbounds( p ) && p.z() == you.posz() &&
           ( fp3d_compositor::overhead() ? fp3d_compositor::overhead_tile_visible( here.get_abs( p ) ) :
             realtime::sees_interaction_tile( you, here, p ) );
}

Creature *context_creature( const fp3d_targeting::target &target )
{
    auto &tracker = get_creature_tracker();
    if( target.type != fp3d_targeting::kind::creature ) {
        return nullptr;
    }
    if( !target.creature_entity_id ) {
        return tracker.continuous_projection() ? nullptr : tracker.creature_at( target.position );
    }
    std::vector<Creature *> occupants;
    tracker.projected_occupants( target.position, occupants );
    for( Creature *who : occupants ) {
        if( !who->is_avatar() && !who->is_dead_state() &&
            who->realtime_entity_id() == target.creature_entity_id ) {
            return who;
        }
    }
    return nullptr;
}

static fp3d_targeting::target creature_target( const Creature &who, const avatar &you )
{
    fp3d_targeting::target result{ you.pos_abs(), who.pos_abs(), fp3d_targeting::kind::creature, "" };
    if( get_creature_tracker().continuous_projection() ) {
        result.creature_entity_id = who.realtime_entity_id();
        const auto offset = fp3d_realtime_2d_pose::offset( who );
        result.creature_offset = std::array<float, 2>{ static_cast<float>( offset[0] - .5 ),
                                 static_cast<float>( offset[1] - .5 ) };
    }
    if( const auto *mon = who.as_monster() ) {
        result.id = mon->type->id.str();
    } else if( const auto *person = who.as_character() ) {
        result.id = person->male ? "npc_male" : "npc_female";
    }
    return result;
}

std::vector<fp3d_targeting::target> visible_sprite_targets( const std::vector<sprite_pick> &hits,
        const avatar &you, const map &here )
{
    std::vector<fp3d_targeting::target> result;
    for( const auto &[position, id] : hits ) {
        if( !id || !here.inbounds( position ) || !context_visible( here.get_bub( position ), you, here ) ) {
            continue;
        }
        fp3d_targeting::target picked{ you.pos_abs(), position, fp3d_targeting::kind::creature, "" };
        picked.creature_entity_id = id;
        const Creature *who = context_creature( picked );
        if( who && you.sees( here, *who ) ) {
            result.push_back( creature_target( *who, you ) );
        }
    }
    return result;
}

std::vector<fp3d_targeting::target> pointer_targets( const avatar &you, const map &here,
        const point *click, bool *sprite_hit )
{
    if( sprite_hit ) {
        *sprite_hit = false;
    }
    point pixel;
    if( click ) {
        pixel = *click;
    } else {
        MousePositionPixels( &pixel.x, &pixel.y );
    }
    std::array<double, 2> fraction;
    const auto local = modern_2d_pointer_hit( fraction, &pixel );
    if( !local ) {
        return {};
    }
    if( tilecontext && get_creature_tracker().continuous_projection() && !fp3d_compositor::view_3d() ) {
        const auto hits = tilecontext->realtime_sprite_hits( pixel );
        if( !hits.empty() ) {
            if( sprite_hit ) {
                *sprite_hit = true;
            }
            // A stale sprite must not hand its click to an unrelated replacement.
            return visible_sprite_targets( hits, you, here );
        }
    }
    if( const auto target = tile_target( *local, you, here, fraction ) ) {
        return { *target };
    }
    return {};
}

static const Creature *visible_occupant( const tripoint_bub_ms &p, const avatar &you,
                                        const map &here, const std::array<double, 2> &fraction )
{
    auto &tracker = get_creature_tracker();
    if( !tracker.continuous_projection() ) {
        return tracker.creature_at( p );
    }
    std::vector<Creature *> occupants;
    tracker.projected_occupants( here.get_abs( p ), occupants );
    const Creature *best = nullptr;
    double distance = 0;
    for( const Creature *who : occupants ) {
        if( who->is_avatar() || !who->realtime_entity_id() || !you.sees( here, *who ) ) {
            continue;
        }
        const auto offset = fp3d_realtime_2d_pose::offset( *who );
        const double dx = offset[0] - fraction[0];
        const double dy = offset[1] - fraction[1];
        const double d = dx * dx + dy * dy;
        if( !best || d < distance ||
            ( d == distance && who->realtime_entity_id() < best->realtime_entity_id() ) ) {
            best = who;
            distance = d;
        }
    }
    return best;
}

std::optional<fp3d_targeting::target> tile_target( const tripoint_bub_ms &p, const avatar &you,
        const map &here, std::array<double, 2> fraction )
{
    if( !context_visible( p, you, here ) ) {
        return std::nullopt;
    }
    using fp3d_targeting::kind;
    fp3d_targeting::target result{ you.pos_abs(), here.get_abs( p ), kind::terrain, here.ter( p ).id().str() };
    if( const Creature *critter = visible_occupant( p, you, here, fraction );
        critter && !critter->is_avatar() && !critter->is_dead_state() && you.sees( here, *critter ) ) {
        return creature_target( *critter, you );
    } else if( const auto part = here.veh_at( p ).part_displayed();
               part && !part->part().removed && !part->part().is_fake && !part->part().hidden ) {
        result.type = kind::vehicle;
        result.id = part->info().id.str();
        result.vehicle_part = part->part_index();
        result.vehicle_origin = part->vehicle().pos_abs();
        result.vehicle_mount_x = part->part().mount.x();
        result.vehicle_mount_y = part->part().mount.y();
    } else if( here.has_furn( p ) ) {
        result.type = kind::furniture;
        result.id = here.furn( p ).id().str();
    } else if( here.could_see_items( p, you ) ) {
        const auto tile = here.maptile_at( p );
        if( tile.get_item_count() > 0 && tile.get_field().displayed_field_type()->display_items ) {
            result.type = kind::item;
            result.id = fp3d_snapshot::item_sprite_id( tile.get_uppermost_item() );
        }
    }
    return result;
}

namespace
{
bool matches_target( const fp3d_targeting::target &target, const avatar &you, const map &here )
{
    const auto p = here.get_bub( target.position );
    if( target.type == fp3d_targeting::kind::vehicle ) {
        // Pure snapshot selection is NOT authority to mutate a vehicle.
        // Resolve it to the SAME live vehicle and SAME mounted component
        // before returning any native action to handle_action.cpp.
        if( !target.vehicle_origin || target.vehicle_part < 0 ) {
            return false;
        }
        const auto vp = here.veh_at( p );
        if( !vp || vp->vehicle().pos_abs() != *target.vehicle_origin ) {
            return false;
        }
        const vehicle &car = vp->vehicle();
        if( target.vehicle_part >= car.part_count() ) {
            return false;
        }
        const vehicle_part &part = car.part( target.vehicle_part );
        return !part.removed && !part.is_fake && !part.hidden &&
               part.mount.x() == target.vehicle_mount_x &&
               part.mount.y() == target.vehicle_mount_y &&
               ( get_creature_tracker().continuous_projection() && ( car.realtime_pose || car.is_on_ramp ) ?
                 car.abs_part_pos( part ) : car.mount_to_tripoint_abs( part.mount ) ) == target.position &&
               part.info().id.str() == target.id;
    }
    if( target.type == fp3d_targeting::kind::creature ) {
        const auto *critter = context_creature( target );
        return critter && !critter->is_dead_state() && you.sees( here, *critter );
    }
    if( target.type == fp3d_targeting::kind::item ) {
        if( !here.could_see_items( p, you ) ) {
            return false;
        }
        const auto tile = here.maptile_at( p );
        return tile.get_item_count() > 0 && tile.get_field().displayed_field_type()->display_items &&
               fp3d_snapshot::item_sprite_id( tile.get_uppermost_item() ) == target.id;
    }
    if( target.type == fp3d_targeting::kind::furniture ) {
        return here.furn( p ).id().str() == target.id;
    }
    if( target.type == fp3d_targeting::kind::appliance ) {
        const auto part = here.veh_at( p ).part_with_feature( VPFLAG_APPLIANCE, false );
        return part && part->info().id.str() == target.id;
    }
    return here.ter( p ).id().str() == target.id;
}
}

bool context_target_valid( const fp3d_targeting::target &target, const avatar &you, const map &here )
{
    return target.origin == you.pos_abs() &&
           context_visible( here.get_bub( target.position ), you, here ) &&
           matches_target( target, you, here );
}

bool refresh_realtime_fixture( fp3d_targeting::target &target, const avatar &you, const map &here )
{
    const bool moved = target.origin != you.pos_abs();
    const bool contents = target.type == fp3d_targeting::kind::item;
    if( !moved && !contents ) {
        return context_target_valid( target, you, here );
    }
    const auto tile = here.get_bub( target.position );
    const bool terrain_storage = target.type == fp3d_targeting::kind::terrain &&
                                 realtime::fixed_pickup_storage( here, tile ) &&
                                 !here.has_furn( tile ) && !here.veh_at( tile );
    if( moved && ( ( !contents && !terrain_storage && target.type != fp3d_targeting::kind::furniture ) ||
                   target.origin.z() != you.posz() ||
                   square_dist( target.origin, you.pos_abs() ) > 1 ||
                   square_dist( target.position, target.origin ) > 1 ||
                   square_dist( target.position, you.pos_abs() ) > 1 ) ) {
        return false;
    }
    // A hit on the displayed contents belongs to the cabinet even when the
    // camera origin is current. A tile lookup could select a nearby occupant.
    auto current = target;
    current.origin = you.pos_abs();
    if( !context_target_valid( current, you, here ) ) {
        return false;
    }
    if( contents ) {
        const auto p = here.get_bub( current.position );
        if( here.veh_at( p ) || !here.accessible_items( p ) ||
            !realtime::fixed_pickup_storage( here, p ) ) {
            // Loose items cannot be rebound across a step.
            return !moved;
        }
        current.type = here.has_furn( p ) ? fp3d_targeting::kind::furniture : fp3d_targeting::kind::terrain;
        current.id = here.has_furn( p ) ? here.furn( p ).id().str() : here.ter( p ).id().str();
        current.outline.reset();
    }
    target = std::move( current );
    return true;
}

bool valid( const fp3d_targeting::target &target, const avatar &you, const map &here )
{
    const auto p = here.get_bub( target.position );
    return target.origin == you.pos_abs() && context_visible( p, you, here ) &&
           square_dist( you.pos_bub( here ), p ) <= 1 && matches_target( target, you, here );
}

static const char *direction_selection_error( const fp3d_targeting::target &target,
        const avatar &you, const map &here )
{
    if( *pending_direction_action == ACTION_CHAT && context_target_valid( target, you, here ) &&
        interaction_in_range( you, here, target, fp3d_quick_menu::entry{ "", "", ACTION_CHAT, nullptr } ) &&
        target.type == fp3d_targeting::kind::creature ) {
        return nullptr;
    }
    if( !valid( target, you, here ) ) {
        return fp3d_ui::text( "Aim at a reachable adjacent target and press E again.", "准星未对准可触及的相邻目标，请调整视角再按 E。" );
    }
    const auto selected = here.get_bub( target.position );
    switch( *pending_direction_action ) {
        case ACTION_GRAB:
            if( selected == you.pos_bub( here ) || target.type == fp3d_targeting::kind::creature ||
                ( !here.has_furn( selected ) && !here.veh_at( selected ) ) ) {
                return fp3d_ui::text( "Aim at adjacent furniture or a vehicle, then press E to grab it.", "拖拽需要对准相邻家具或车辆，请重新对准后按 E。" );
            }
            break;
        case ACTION_PICKUP:
            if( !here.could_see_items( selected, you ) || !here.has_items( selected ) ) {
                return fp3d_ui::text( "There is nothing to pick up here. Aim at an item and press E again.", "这个位置没有可拾取的物品，请对准物品后按 E。" );
            }
            break;
        case ACTION_CHAT:
            if( !get_creature_tracker().creature_at<npc>( selected ) ) {
                return fp3d_ui::text( "Aim at a visible person within 4 tiles and press E to talk.", "请对准 4 格内可见的人物，再按 E 交谈。" );
            }
            break;
        default:
            break;
    }
    return nullptr;
}

bool direction_selection_accepts( const fp3d_targeting::target &target, const avatar &you,
                                  const map &here )
{
    return pending_direction_action && !direction_selection_error( target, you, here );
}

std::optional<request> confirm_direction_selection(
    const std::optional<fp3d_targeting::target> &target, const avatar &you, const map &here,
    bool /*by_mouse*/ )
{
    if( !pending_direction_action ) {
        return std::nullopt;
    }
    const char *error = target ? direction_selection_error( *target, you, here ) :
                        fp3d_ui::text( "Aim at a reachable adjacent target and press E again.", "准星未对准可触及的相邻目标，请调整视角再按 E。" );
    if( error ) {
        add_msg( m_info, error );
        return std::nullopt;
    }
    const request selected{ *pending_direction_action, here.get_bub( target->position ) };
    pending_direction_action.reset();
    return selected;
}


std::array<fp3d_quick_menu::entry, 8> context_entries( const fp3d_targeting::target &target,
        const avatar &you, const map &here )
{
    if( target.type == fp3d_targeting::kind::creature &&
        square_dist( you.pos_abs(), target.position ) > 1 ) {
        std::array<fp3d_quick_menu::entry, 8> choices{};
        for( auto &choice : choices ) {
            choice.visible = false;
            choice.enabled = false;
        }
        choices[7] = { fp3d_ui::text( "Cancel", "取消" ), "", ACTION_NULL, nullptr };
        const auto *who = context_target_valid( target, you, here ) ? context_creature( target ) : nullptr;
        const npc *person = who ? who->as_npc() : nullptr;
        if( person && realtime::can_speak_to_npc( you, *person, here ) ) {
            choices[0] = { fp3d_ui::text( "Talk", "交谈" ), "", ACTION_CHAT, nullptr };
        }
        return choices;
    }
    const bool reachable = valid( target, you, here );
    const auto p = here.get_bub( target.position );
    const auto *critter = reachable ? get_creature_tracker().creature_at( p ) : nullptr;
    const bool creature = critter && !critter->is_dead_state() && p != you.pos_bub( here ) &&
                          you.sees( here, *critter );
    const auto *person = creature ? get_creature_tracker().creature_at<npc>( p ) : nullptr;
    const bool object = reachable && !creature;
    if( object && target.type == fp3d_targeting::kind::vehicle ) {
        const auto vp = here.veh_at( p );
        const vehicle_part &part = vp->vehicle().part( target.vehicle_part );
        const bool door = part.info().has_flag( VPFLAG_OPENABLE ) && !part.is_broken();
        const bool cargo = part.info().has_flag( VPFLAG_CARGO );
        const bool draggable = !fp3d_input::vehicle_controls() && p != you.pos_bub( here );
        return {{
                { fp3d_ui::text( "Inspect / Modify Vehicle", "查看车辆 / 改装" ), fp3d_ui::text( "Inspect the vehicle and check which modifications are available.", "由原版 CDDA 检查车辆及改装权限" ),
                  ACTION_EXAMINE, nullptr, true, true },
                { fp3d_ui::text( "Open Vehicle Door", "打开车门" ), fp3d_ui::text( "Checks the door state, lock, and action cost.", "由原版 CDDA 检查车门状态、上锁及行动消耗" ),
                  ACTION_OPEN, nullptr, door && !part.open, door && !part.open },
                { fp3d_ui::text( "Close Vehicle Door", "关闭车门" ), fp3d_ui::text( "Checks the door state and action cost.", "由原版 CDDA 检查车门状态与行动消耗" ),
                  ACTION_CLOSE, nullptr, door && part.open, door && part.open },
                { fp3d_ui::text( "Browse Cargo", "查看货舱" ), fp3d_ui::text( "Browse the vehicle cargo and items on this tile.", "由原版 CDDA 查看此格车辆货舱与物品" ),
                  ACTION_PICKUP, nullptr, cargo, cargo },
                { fp3d_ui::text( "Grab / Release", "拖拽 / 松开" ), fp3d_ui::text( "Grab or release the target. Unavailable while driving.", "执行原版拖拽操作；驾驶时不可用" ),
                  ACTION_GRAB, nullptr, draggable, draggable },
                { fp3d_ui::text( "Inspect Parts", "检查零件" ), fp3d_ui::text( "Open vehicle inspection. Repair requirements still apply.", "打开原版车辆检查，不绕过修理需求" ),
                  ACTION_EXAMINE, nullptr, true, true },
                { fp3d_ui::text( "Inspect This Tile", "查看当前位置" ), fp3d_ui::text( "Inspect items on the ground or inside the vehicle.", "沿用原版地图物品、车内物品检查" ),
                  ACTION_EXAMINE_AND_PICKUP, nullptr, true, true },
                { fp3d_ui::text( "Cancel", "取消" ), fp3d_ui::text( "Return to the 3D view.", "返回3D视角" ), ACTION_NULL, nullptr, true, true }
            }};
    }
    const bool stairs_target = object && target.type == fp3d_targeting::kind::terrain;
    const bool up = stairs_target && here.has_flag( ter_furn_flag::TFLAG_GOES_UP, p );
    const bool down = stairs_target && here.has_flag( ter_furn_flag::TFLAG_GOES_DOWN, p );
    if( up || down ) {
        const bool standing = p == you.pos_bub( here );
        std::array<fp3d_quick_menu::entry, 8> choices{};
        for( auto &choice : choices ) {
            choice.visible = false;
        }
        choices[0] = { fp3d_ui::text( "Go Upstairs", "上楼" ), standing ? fp3d_ui::text( "Go up the stairs.", "沿楼梯上楼。" ) : fp3d_ui::text( "Stand on the stairs first.", "请先走到楼梯上。" ),
                       ACTION_MOVE_UP, "FP3D_STAIRS_UP", standing && up, true };
        choices[1] = { fp3d_ui::text( "Go Downstairs", "下楼" ), standing ? fp3d_ui::text( "Go down the stairs.", "沿楼梯下楼。" ) : fp3d_ui::text( "Stand on the stairs first.", "请先走到楼梯上。" ),
                       ACTION_MOVE_DOWN, "FP3D_STAIRS_DOWN", standing && down, true };
        choices[2] = { fp3d_ui::text( "Walk to the Stairs", "走到楼梯上" ), fp3d_ui::text( "Walk to this stair tile, then press E to choose a direction.", "走到这格楼梯，再按 E 选择上下楼。" ),
                       standing ? ACTION_NULL : get_movement_action_from_delta( p - you.pos_bub( here ), iso_rotate::yes ),
                       nullptr, !standing && here.passable( p ), !standing };
        choices[7] = { fp3d_ui::text( "Cancel", "取消" ), fp3d_ui::text( "Return to the 3D view without taking an action.", "返回3D视角，不执行动作。" ), ACTION_NULL, nullptr, true, true };
        return choices;
    }
    const pipe_end pipe = stairs_target ? downspout_end( here, p ) : pipe_end::none;
    if( pipe != pipe_end::none ) {
        std::array<fp3d_quick_menu::entry, 8> choices{};
        for( auto &choice : choices ) {
            choice.visible = false;
        }
        choices[0] = { fp3d_ui::text( "Climb Up", "爬上" ), fp3d_ui::text( "Try to climb the pipe. Footing, stamina, climbing ability, and risk still apply.", "尝试沿水管向上攀爬；由原版检查落脚点、体力、攀爬能力与风险。" ),
                       ACTION_MOVE_UP, "FP3D_PIPE_UP", pipe == pipe_end::bottom, true };
        choices[1] = { fp3d_ui::text( "Climb Down", "爬下" ), fp3d_ui::text( "Try to climb down the drainpipe. Drop height and safety checks still apply.", "尝试从屋顶沿排水管向下攀爬；由原版检查落差及安全性。" ),
                       ACTION_MOVE_DOWN, "FP3D_PIPE_DOWN", pipe == pipe_end::roof, true };
        choices[7] = { fp3d_ui::text( "Cancel", "取消" ), fp3d_ui::text( "Return to the 3D view without taking an action.", "返回3D视角，不执行动作。" ), ACTION_NULL, nullptr, true, true };
        return choices;
    }
    const bool surface = object && target.type != fp3d_targeting::kind::item;
    const bool opens = surface && ( here.ter( p ).obj().open || here.furn( p ).obj().open );
    const bool closes = surface && ( here.ter( p ).obj().close || here.furn( p ).obj().close );
    const bool items_on_map = object && here.maptile_at( p ).get_item_count() > 0 &&
                       here.field_at( p ).displayed_field_type()->display_items &&
                       here.accessible_items( p ) && here.could_see_items( p, you );
    const bool items = items_on_map || ( object && has_pickup_storage( here, p ) &&
                                       here.accessible_items( p ) && here.could_see_items( p, you ) );
    const auto &objects = here.maptile_at( p ).get_items();
    const bool corpse = items_on_map && target.type != fp3d_targeting::kind::furniture &&
                        !here.has_flag( ter_furn_flag::TFLAG_SEALED, p ) &&
                        here.field_at( p ).displayed_field_type()->display_items &&
                        std::any_of( objects.begin(), objects.end(), []( const item &it ) {
        return it.is_corpse();
    } );
    const bool vault = surface && ( here.has_furn( p ) ?
                                  here.furn( p )->has_examine( iexamine::chainfence ) :
                                  here.ter( p )->has_examine( iexamine::chainfence ) );
    const bool examine = surface && ( target.type == fp3d_targeting::kind::appliance ||
                                     here.has_furn( p ) || opens || closes ||
                                     ( !here.ter( p ).obj().has_examine( iexamine::none ) &&
                                       !here.ter( p ).obj().has_examine( iexamine::invalid ) && here.ter( p ).obj().can_examine( p ) ) );
    const bool guard = person && npc_orders::can_issue( you, *person, npc_orders::kind::guard );
    const bool follow = person && npc_orders::can_issue( you, *person, npc_orders::kind::follow );
    const bool attack = creature && !person && !fp3d_input::vehicle_controls();
    const bool draggable = object && !fp3d_input::vehicle_controls() &&
                           ( ( here.has_furn( p ) && here.furn( p ).obj().is_movable() ) ||
                             static_cast<bool>( here.veh_at( p ) ) );
    std::array<fp3d_quick_menu::entry, 8> entries = {{
            { fp3d_ui::text( "Open", "打开" ), fp3d_ui::text( "Open the target door, window, or container.", "打开目标门窗或容器，沿用原版规则。" ), ACTION_OPEN, nullptr, opens, opens },
            { fp3d_ui::text( "Close", "关闭" ), fp3d_ui::text( "Close the target door, window, or container.", "关闭目标门窗或容器，沿用原版规则。" ), ACTION_CLOSE, nullptr, closes, closes },
            { fp3d_ui::text( "Talk", "交谈" ), fp3d_ui::text( "Talk to this person. Trading and recruitment keep their usual confirmation steps.", "与此人物交谈；交易和招募仍由原版确认。" ), ACTION_CHAT, nullptr, person != nullptr, person != nullptr },
            { vault ? fp3d_ui::text( "Climb over obstacle", "翻越障碍物" ) :
              fp3d_ui::text( "Examine / Search", "查看 / 搜索" ), fp3d_ui::text( "Examine the target or search the container.", "查看目标或搜索容器，沿用原版检查。" ), ACTION_EXAMINE_AND_PICKUP, nullptr, examine, examine },
            { fp3d_ui::text( "Pick Up Items", "拾取物品" ), fp3d_ui::text( "Use the ground and container icons to switch sources.", "通过地面及容器图标切换来源。" ), ACTION_PICKUP, nullptr, items, items },
            corpse ? fp3d_quick_menu::entry{ fp3d_ui::text( "Butcher", "屠宰" ), fp3d_ui::text( "Process one corpse, this tile or all in pickup range.", "处理单具、本格或拾取范围内的全部尸体。" ),
                                            ACTION_BUTCHER, nullptr } : fp3d_quick_menu::entry{
                fp3d_ui::text( "Guard Here", "原地守卫" ), fp3d_ui::text( "Order your companion to guard their current position. Voice and action costs still apply.", "让队友守卫当前位置，按原版喊话和行动消耗结算。" ), ACTION_NULL, "FP3D_GUARD",
                guard, guard
            },
            attack ? fp3d_quick_menu::entry{ fp3d_ui::text( "Melee Attack", "近战攻击" ), fp3d_ui::text( "Attack the creature under the crosshair. Non-hostile targets require confirmation.", "攻击准星对准的生物，非敌对目标仍需确认。" ),
                                            ACTION_NULL, "FP3D_ATTACK" } :
            draggable ? fp3d_quick_menu::entry{ fp3d_ui::text( "Grab / Release", "拖拽 / 放开" ), fp3d_ui::text( "Aim at furniture or a vehicle to grab it directly.", "用准星选中家具或车辆，无需再选方向。" ),
                                                ACTION_GRAB, nullptr, true, true } :
            fp3d_quick_menu::entry{
                fp3d_ui::text( "Resume Following", "继续跟随" ), fp3d_ui::text( "Ask a guarding companion who can hear you to follow again. Camp restrictions still apply.", "让可听见的守卫队友继续跟随，保留原版营地限制。" ), ACTION_NULL, "FP3D_FOLLOW",
                follow, follow
            },
            { fp3d_ui::text( "Cancel", "取消" ), fp3d_ui::text( "Return to the 3D view without taking an action.", "返回3D视角，不执行动作。" ), ACTION_NULL, nullptr, true, true }
        }};
    if( corpse && !entries[6].visible ) {
        entries[6] = pulp_nearby_entry();
    }
    if( surface && !here.has_furn( p ) ) {
        fp3d_window_actions::describe( entries[0], here.ter( p ).obj() );
        fp3d_window_actions::describe( entries[1], here.ter( p ).obj() );
        if( can_peek_window( you, here, p ) ) {
            entries[2] = fp3d_window_actions::peek_entry();
        }
    }
    return entries;
}

bool has_pickup_storage( const map &here, const tripoint_bub_ms &p )
{
    const auto cargo = here.veh_at( p ).cargo();
    return ( cargo && !cargo->part().is_cleaner_on() ) || realtime::fixed_pickup_storage( here, p );
}

// Keep the tap default and the panel's single-item fast path in agreement.
// A loose bag is a browse target, but does not turn the floor into furniture.
bool browse_pickup_target( const map &here, const tripoint_bub_ms &p )
{
    if( has_pickup_storage( here, p ) ) {
        return true;
    }
    const auto tile = here.maptile_at( p );
    // The 3D renderer shows the top item of a pile. An unrelated object
    // underneath a visible bag must not change the gesture to generic examine.
    const size_t count = tile.get_item_count();
    if( count == 0 ) {
        return false;
    }
    const item &object = tile.get_uppermost_item();
    if( !object.is_container() && !object.is_corpse() ) {
        return false;
    }
    return count == 1 || ( get_creature_tracker().continuous_projection() && !here.has_furn( p ) &&
                           !here.veh_at( p ) && tile.get_field().displayed_field_type()->display_items );
}

bool can_peek_window( const avatar &you, const map &here, const tripoint_bub_ms &p )
{
    return here.inbounds( p ) && p.z() == you.posz() && !here.is_outside( you.pos_bub( here ) ) &&
           fp3d_window_actions::closed_curtains( here.ter( p ).obj() );
}

bool quick_pickup( avatar &you, map &here, const tripoint_bub_ms &p, bool targeted )
{
    if( p.z() != you.posz() || !here.inbounds( p ) || square_dist( p, you.pos_bub( here ) ) > 1 ||
        !you.sees( here, p ) || !here.accessible_items( p ) || !here.could_see_items( p, you ) ) {
        return false;
    }
    auto objects = here.i_at( p );
    if( targeted && has_pickup_storage( here, p ) ) {
        auto action = fp3d_modern_ui::show( you, here, false, -1, here.get_abs( p ) );
        return action && fp3d_inventory::execute( *action, you, here );
    }
    if( objects.empty() ) {
        return false;
    }
    const item *top = &here.maptile_at( p ).get_uppermost_item();
    if( targeted && ( objects.size() > 1 || top->is_corpse() || top->is_container() ) ) {
        auto action = fp3d_modern_ui::show( you, here, false, -1, here.get_abs( p ) );
        return action && fp3d_inventory::execute( *action, you, here );
    }
    // Native pick_up schedules the standard activity, including capacity,
    // theft, pocket selection, time and interruption rules. No item copying.
    for( item &object : objects ) {
        if( &object == top ) {
            you.pick_up( { { item_location( map_cursor( p ), &object ), targeted ? object.count() : 1 } } );
            return true;
        }
    }
    return false;
}

static item_location context_single_ground_item( const tripoint_bub_ms &p,
        const avatar &you, map &here )
{
    if( you.is_blind() || !here.inbounds( p ) || p.z() != you.posz() ||
        square_dist( p, you.pos_bub( here ) ) > 1 || here.veh_at( p ) ||
        !here.accessible_items( p ) || !here.could_see_items( p, you ) ||
        !here.field_at( p ).displayed_field_type()->display_items ) {
        return {};
    }
    auto objects = here.i_at( p );
    if( objects.size() != 1 || objects.begin()->is_corpse() ||
        !objects.begin()->is_owned_by( you, true ) ) {
        return {};
    }
    return item_location( map_cursor( p ), &*objects.begin() );
}

fp3d_quick_menu::entry pulp_nearby_entry()
{
    return { fp3d_ui::text( "Pulp all nearby corpses", "砸碎附近全部尸体" ),
             fp3d_ui::text( "Approach and pulp reviving corpses on and around your tile.",
                            "走近后，砸碎脚下和相邻八格内可复活的尸体。" ),
             ACTION_NULL, "FP3D_PULP_NEARBY" };
}

bool pulp_nearby( avatar &who, map &here, const tripoint_bub_ms &p )
{
    if( !here.inbounds( p ) || who.activity || who.is_dead_state() ) {
        return false;
    }
    const auto pile = here.i_at( p );
    if( std::none_of( pile.begin(), pile.end(), []( const item &obj ) {
        return obj.is_corpse();
    } ) ) {
        return false;
    }
    const auto focus = here.get_abs( p );
    const auto batch = realtime::nearby_corpses( who, focus, true );
    if( batch.offers.empty() ) {
        const auto msg = fp3d_ui::text( "No corpses in pickup range can be pulped.",
                                       "拾取范围内没有可砸碎的尸体。" );
        if( &who == &get_avatar() ) {
            add_msg( m_info, msg );
        } else {
            realtime::queue_guest_notice( who, msg, m_info );
        }
        return true;
    }
    if( get_creature_tracker().continuous_projection() ) {
        return realtime::start_corpse_batch( who, batch, focus, true, realtime::pulp_slot );
    }
    std::vector<item_location> targets;
    for( auto it = batch.offers.rbegin(); it != batch.offers.rend(); ++it ) {
        targets.push_back( it->target );
    }
    who.assign_activity( pulp_activity_actor( targets ) );
    return true;
}

bool execute_context_command( std::string_view command, const tripoint_bub_ms &p,
                              avatar &you, map &here, bool realtime )
{
    if( command == "FP3D_WASH_ITEMS" ) {
        bool soft = false;
        bool hard = false;
        for( const auto &tool : you.all_items_loc() ) {
            if( tool && !tool->is_broken() && fp3d_inventory::accessible( tool, you, here ) ) {
                const bool all = tool->type->get_use( "WASH_ALL_ITEMS" ) != nullptr;
                soft |= all || tool->type->get_use( "WASH_SOFT_ITEMS" );
                hard |= all || tool->type->get_use( "WASH_HARD_ITEMS" );
            }
        }
        if( soft || hard ) {
            iuse::wash_items( &you, soft, hard );
        } else {
            add_msg( m_info, "%s", fp3d_ui::text( "Carry a washing tool first.", "请先携带洗涤工具。" ) );
        }
        return true;
    }
    if( command == "FP3D_WATER_SOURCE" ) {
        if( here.inbounds( p ) && square_dist( p, you.pos_bub( here ) ) <= 1 &&
            !here.ter( p )->liquid_source_item_id.is_null() ) {
            iexamine::water_source( you, p );
        }
        return true;
    }
    if( realtime && command == "FP3D_REPEAT_SMASH" ) {
        const auto site = here.get_abs( p );
        const auto origin = you.pos_abs();
        const auto terrain = here.ter( p );
        const auto furniture = here.furn( p );
        if( g->warn_player_maybe_anger_local_faction( true ) && !realtime::modal_input_interrupted() &&
            you.pos_abs() == origin && here.inbounds( site ) &&
            here.ter( here.get_bub( site ) ) == terrain && here.furn( here.get_bub( site ) ) == furniture ) {
            realtime::start_object_bash( you, here, get_creature_tracker(), here.get_bub( site ) );
        }
        return true;
    }
    if( command == "FP3D_OBJECT_SMASH" ) {
        if( !you.controlling_vehicle && here.is_bashable( p ) ) {
            smash_context_object( p );
        }
        return true;
    }
    if( command == "FP3D_PULP_NEARBY" ) {
        pulp_nearby( you, here, p );
        return true;
    }
    if( command == "FP3D_PULP" ) {
        you.assign_activity( pulp_activity_actor( here.get_abs( p ) ) );
        return true;
    }
    if( command == "FP3D_TRAP" ) {
        if( here.can_see_trap_at( p, you ) ) {
            here.tr_at( p ).examine( p );
        }
        return true;
    }
    if( command != "FP3D_ITEM_HOLD" && command != "FP3D_ITEM_WEAR" && command != "FP3D_ITEM_USE" ) {
        return false;
    }
    item_location target = context_single_ground_item( p, you, here );
    if( !target ) {
        return true;
    }
    if( command == "FP3D_ITEM_USE" ) {
        const auto options = fp3d_inventory::use_options( target, you, here );
        const auto ready = std::count_if( options.begin(), options.end(), []( const auto &e ) {
            return e.enabled;
        } );
        if( ready == 1 ) {
            const auto choice = std::find_if( options.begin(), options.end(), []( const auto &e ) {
                return e.enabled;
            } );
            avatar_action::use_item( you, target, choice->method, choice->relic );
        } else if( ready > 1 ) {
            avatar_action::use_item( you, target );
        }
    } else if( command == "FP3D_ITEM_WEAR" ) {
        if( you.can_wear( *target ).success() ) {
            you.wear( target, true );
        }
    } else if( realtime ) {
        fp3d_inventory::operation op;
        op.kind = fp3d_inventory::operation_kind::wield;
        op.items.emplace_back( target, 0 );
        const auto feedback = fp3d_inventory::wield_realtime( op, you, here );
        if( !feedback.empty() ) {
            add_msg( m_info, "%s", feedback );
        }
    } else if( you.can_wield( *target ).success() ) {
        you.wield( target );
    }
    return true;
}

std::vector<fp3d_quick_menu::entry> context_2d_entries( const tripoint_bub_ms &p,
        const avatar &you, const map &here, const fp3d_targeting::target *picked )
{
    if( !context_visible( p, you, here ) ||
        ( picked && ( picked->origin != you.pos_abs() || picked->position != here.get_abs( p ) ||
                      !matches_target( *picked, you, here ) ) ) ) {
        return {};
    }
    const bool self = p == you.pos_bub( here );
    const auto *critter = picked && picked->type == fp3d_targeting::kind::creature &&
                          get_creature_tracker().continuous_projection() ?
                          context_creature( *picked ) : get_creature_tracker().creature_at( p );
    const bool creature = critter && !critter->is_avatar() && !critter->is_dead_state() && you.sees( here, *critter );
    const auto *person = creature ? critter->as_npc() : nullptr;
    const auto &terrain = here.ter( p ).obj();
    const auto &furniture = here.furn( p ).obj();
    const auto vp = here.veh_at( p );
    const auto door = vp.part_with_feature( VPFLAG_OPENABLE, false );
    const bool opens = terrain.open || furniture.open || ( door && !door->part().open );
    const bool closes = terrain.close || furniture.close || ( door && door->part().open );
    const bool inside = !here.is_outside( you.pos_bub( here ) );
    const bool inside_only = here.has_flag( ter_furn_flag::TFLAG_OPENCLOSE_INSIDE, p );
    const auto underfoot = here.veh_at( you.pos_bub( here ) );
    // A rider may project onto a different tile from the physical seat.
    const vehicle *occupied_vehicle = you.in_vehicle && get_creature_tracker().continuous_projection() ?
                                      realtime::passenger_vehicle( here, you ) :
                                      underfoot ? &underfoot->vehicle() : nullptr;
    const bool outside_vehicle = !vp || &vp->vehicle() != occupied_vehicle;
    const auto tile = here.maptile_at( p );
    const bool only_tap = tile.get_item_count() == 1 &&
                          realtime::installed_maple_tap( here, p, tile.get_uppermost_item() );
    const bool items = !only_tap && here.could_see_items( p, you ) &&
                       ( ( tile.get_item_count() > 0 && tile.get_field().displayed_field_type()->display_items ) ||
                         has_pickup_storage( here, p ) );
    const bool ledge = get_creature_tracker().continuous_projection() && !vp &&
                       here.is_open_air( p ) && terrain.has_examine( iexamine::ledge );
    const bool can_travel = !self && !creature && !ledge && ( here.passable( p ) || opens );
    std::vector<fp3d_quick_menu::entry> result{
        { fp3d_ui::text( "Travel Here", "前往此处" ), can_travel ? fp3d_ui::text( "Follow a safe route to this tile.", "沿原版安全路线前往此格。" ) :
          ledge ? fp3d_ui::text( "Choose a ledge action instead.", "请从边缘互动中选择操作。" ) :
          self ? fp3d_ui::text( "You are already here.", "你已经在这里。" ) : creature ? fp3d_ui::text( "A creature occupies this tile.", "这个位置被生物占用。" ) : fp3d_ui::text( "This tile is impassable.", "这个地块无法通行。" ),
          ACTION_NULL, "MODERN_2D_TRAVEL", can_travel },
    };
    const auto seat = vp.avail_part_with_feature( "BOARDABLE" );
    if( seat && !you.in_vehicle && !you.is_mounted() && vp->vehicle().velocity == 0 &&
        can_travel && here.passable( p ) ) {
        result.push_back( { fp3d_ui::text( "Board / Move to Seat", "上车 / 走到座位" ), "", ACTION_NULL, "FP3D_BOARD_SEAT" } );
    } else if( you.in_vehicle && occupied_vehicle && occupied_vehicle->velocity == 0 &&
               !you.controlling_vehicle && can_travel && here.passable( p ) &&
               square_dist( p, you.pos_bub( here ) ) == 1 &&
               ( !vp || ( !outside_vehicle && door && door->part().open ) ) ) {
        result.push_back( { fp3d_ui::text( "Get Out Here", "下车到这里" ), "", ACTION_NULL, "FP3D_EXIT_SEAT" } );
    }
    if( !creature && !you.is_mounted() && here.can_see_trap_at( p, you ) ) {
        result.push_back( { fp3d_ui::text( "Inspect / Disarm Trap", "检查 / 解除陷阱" ),
                            fp3d_ui::text( "Use the original confirmation and skill checks.", "沿用原版确认和技能判定。" ),
                            ACTION_EXAMINE, "FP3D_TRAP" } );
    }

    const auto weapon = you.get_wielded_item();
    if( !self && modern_reach::range( you, weapon ) ) {
        result.push_back( { fp3d_ui::text( "Reach attack", "延伸攻击" ),
                            fp3d_ui::text( "Select a target in reach.", "在瞄准界面选择攻击范围内的目标。" ),
                            ACTION_FIRE, nullptr, true } );
    } else if( !self && weapon && weapon->is_gun() && !weapon->is_gunmod() ) {
        const gun_mode mode = weapon->gun_current_mode();
        if( mode && !mode.melee() ) {
            result.push_back( { fp3d_ui::text( "Aim", "瞄准" ), fp3d_ui::text( "Aim at this tile. Firing is confirmed in the aiming screen.", "朝此处进入瞄准，射击需要在瞄准界面确认。" ), ACTION_FIRE, nullptr, true } );
        }
    }
    if( opens && !creature ) {
        const bool can_open = ( !inside_only || inside ) &&
                              ( !door || vp->vehicle().next_part_to_open( vp->part_index(), outside_vehicle ) >= 0 );
        result.push_back( { door ? fp3d_ui::text( "Open Vehicle Door", "打开车门" ) : fp3d_ui::text( "Open", "打开" ), can_open ? fp3d_ui::text( "Approach and open the target.", "走近并打开目标。" ) :
                            fp3d_ui::text( "You cannot open this here. Check the door or try from inside.", "此处无法打开。请检查车门状态或从内侧操作。" ), ACTION_OPEN, nullptr, can_open } );
        if( !door && !here.has_furn( p ) ) {
            fp3d_window_actions::describe( result.back(), terrain );
        }
    }
    if( closes && !creature ) {
        const bool can_close = !self && ( !inside_only || inside ) &&
                               ( !door || vp->vehicle().next_part_to_close( vp->part_index(), outside_vehicle ) >= 0 );
        result.push_back( { door ? fp3d_ui::text( "Close Vehicle Door", "关闭车门" ) : fp3d_ui::text( "Close", "关闭" ), can_close ? fp3d_ui::text( "Approach and close the target.", "走近并关闭目标。" ) :
                            fp3d_ui::text( "The doorway is blocked, or it must be operated from inside.", "门口被占用，或需要从内侧操作。" ), ACTION_CLOSE, nullptr, can_close } );
        if( !door && !here.has_furn( p ) ) {
            fp3d_window_actions::describe( result.back(), terrain );
        }
    }
    if( can_peek_window( you, here, p ) ) {
        result.push_back( fp3d_window_actions::peek_entry() );
    }
    // A distant locker can be selected without seeing its contents. Only
    // offer to approach the fixture. Item-specific commands still require
    // the native contents visibility check, including on arrival.
    if( !items && !creature && get_creature_tracker().continuous_projection() &&
        square_dist( p, you.pos_bub( here ) ) > 1 && has_pickup_storage( here, p ) &&
        here.accessible_items( p ) && !here.has_flag_ter_or_furn( ter_furn_flag::TFLAG_SEALED, p ) ) {
        result.push_back( { fp3d_ui::text( "Approach and Browse", "走近并查看容器" ),
                            fp3d_ui::text( "Walk up to the container to see its contents.",
                                           "走近容器后查看里面的物品。" ), ACTION_PICKUP, nullptr } );
    }
    if( items ) {
        const bool accessible = here.accessible_items( p );
        const auto cargo = vp.cargo();
        result.push_back( { cargo && !cargo->part().is_cleaner_on() ?
                            fp3d_ui::text( "Browse Cargo / Pick Up", "查看货舱 / 拾取" ) :
                            fp3d_ui::text( "Pick Up Items", "拾取物品" ), accessible ? fp3d_ui::text( "Browse and pick up items on this tile.", "查看并拾取这格物品。" ) : fp3d_ui::text( "You cannot reach the items here.", "当前无法接触这里的物品。" ),
                            ACTION_PICKUP, nullptr, accessible } );
    }
    if( !creature && items && !vp ) {
        const item_location loc = context_single_ground_item( p, you, const_cast<map &>( here ) );
        if( loc ) {
            if( loc->is_filthy() && !loc->has_flag( flag_NO_CLEAN ) ) {
                result.push_back( { fp3d_ui::text( "Wash dirty items", "洗涤肮脏物品" ),
                                    fp3d_ui::text( "Choose items and supplies.", "选择脏物品和清洁材料。" ),
                                    ACTION_EXAMINE, "FP3D_WASH_ITEMS", !you.is_mounted() } );
            }
            if( you.can_wield( *loc ).success() ) {
                result.push_back( { fp3d_ui::text( "Wield Item", "拿在手上" ), "", ACTION_ITEMACTION, "FP3D_ITEM_HOLD" } );
            }
            if( loc->is_armor() && you.can_wear( *loc ).success() ) {
                result.push_back( { fp3d_ui::text( "Wear Item", "穿戴物品" ), "", ACTION_ITEMACTION, "FP3D_ITEM_WEAR" } );
            }
            const auto uses = fp3d_inventory::use_options( loc, you, here );
            if( std::any_of( uses.begin(), uses.end(), []( const auto &use ) { return use.enabled; } ) ) {
                result.push_back( { fp3d_ui::text( "Use Item", "使用物品" ), "", ACTION_ITEMACTION, "FP3D_ITEM_USE" } );
            }
        }
    }
    bool pulpable = false;
    if( !creature && items && !here.has_flag( ter_furn_flag::TFLAG_SEALED, p ) &&
        here.field_at( p ).displayed_field_type()->display_items ) {
        bool corpse = false;
        for( const item &object : here.maptile_at( p ).get_items() ) {
            if( object.is_corpse() ) {
                corpse = true;
                pulpable |= object.can_revive();
            }
        }
        if( corpse ) {
            result.push_back( pulp_nearby_entry() );
            result.push_back( { fp3d_ui::text( "Butcher", "屠宰" ), fp3d_ui::text( "Approach and process one corpse, this tile or all in pickup range.", "走近后处理单具、本格或拾取范围内的全部尸体。" ), ACTION_BUTCHER, nullptr } );
        }
    }
    // A storage hit must not offer the actions of an occupant that the
    // player did not select. Keep occupancy checks for doors and movement.
    const bool picked_storage = creature && picked && get_creature_tracker().continuous_projection() &&
                                ( picked->type == fp3d_targeting::kind::furniture ||
                                  picked->type == fp3d_targeting::kind::vehicle ||
                                  picked->type == fp3d_targeting::kind::item ||
                                  ( picked->type == fp3d_targeting::kind::terrain &&
                                    !here.has_furn( p ) && realtime::fixed_pickup_storage( here, p ) ) ) &&
                                browse_pickup_target( here, p );
    if( person && !picked_storage ) {
        result.push_back( { fp3d_ui::text( "Talk", "交谈" ), fp3d_ui::text( "Talk within sight, including through glass.", "可与视野内的附近人物隔着玻璃交谈。" ), ACTION_CHAT, nullptr } );
        result.push_back( { person->is_player_ally() ? fp3d_ui::text( "Companion Actions: Heal / Trade", "人物操作：治疗 / 交易" ) : fp3d_ui::text( "Character Actions: Inspect / Heal", "人物操作：检查 / 治疗" ),
                            you.is_mounted() ? fp3d_ui::text( "Dismount first.", "请先下坐骑。" ) : fp3d_ui::text( "Open the standard interaction menu for this person.", "打开这个人物的原版操作菜单。" ),
                            ACTION_EXAMINE, nullptr, !you.is_mounted() } );
        if( npc_orders::can_issue( you, *person, npc_orders::kind::guard ) ) {
            result.push_back( { fp3d_ui::text( "Guard Here", "原地守卫" ), fp3d_ui::text( "Order this companion to guard their current position.", "让这个队友守卫当前位置。" ), ACTION_NULL, "FP3D_GUARD" } );
        }
        if( npc_orders::can_issue( you, *person, npc_orders::kind::follow ) ) {
            result.push_back( { fp3d_ui::text( "Resume Following", "继续跟随" ), fp3d_ui::text( "Ask this companion to follow you again.", "让这个队友继续跟随。" ), ACTION_NULL, "FP3D_FOLLOW" } );
        }
    }
    if( creature && !picked_storage ) {
        const monster *animal = critter->as_monster();
        if( animal && get_creature_tracker().continuous_projection() &&
            realtime::can_service_robot( you, *animal ) ) {
            result.push_back( { fp3d_ui::text( "Robot Controls", "机器人操作" ),
                                fp3d_ui::text( "Choose an action for this robot.", "选择对这个机器人的操作。" ),
                                ACTION_EXAMINE, "REALTIME_ROBOT" } );
        }
        if( animal && animal->has_effect( efftype_id( "pet" ) ) && !you.is_mounted() ) {
            result.push_back( { you.can_mount( *animal ) ?
                                fp3d_ui::text( "Ride / Pet Actions", "骑乘 / 宠物操作" ) :
                                fp3d_ui::text( "Pet Actions", "宠物操作" ),
                                fp3d_ui::text( "Open eligible native pet actions.", "打开原版宠物菜单，按当前条件显示操作。" ),
                                ACTION_EXAMINE, nullptr } );
        }
        result.push_back( { fp3d_ui::text( "Melee Attack", "近战攻击" ), fp3d_ui::text( "Approach and attack the selected target. Non-hostile targets require confirmation.", "走近并攻击点中的目标；非敌对目标仍需确认。" ), ACTION_NULL, "FP3D_ATTACK" } );
    } else if( !creature ) {
        const map_data_common_t &surface = here.has_furn( p ) ?
                                           static_cast<const map_data_common_t &>( furniture ) : terrain;
        const bool examines = surface.has_examine( "appliance_convert" ) ||
                              surface.has_examine( iexamine::water_source ) ||
                              surface.has_examine( "cardreader" ) || ( !surface.has_examine( iexamine::none ) &&
                              !surface.has_examine( iexamine::invalid ) && surface.can_examine( p ) );
        if( vp ) {
            const bool appliance = vp->vehicle().is_appliance();
            const bool controls = vp.avail_part_with_feature( "CONTROLS" ) ||
                                  vp.avail_part_with_feature( "CONTROL_ANIMAL" );
            if( controls ) {
                const bool can_board = self ? you.in_vehicle : here.passable( p );
                result.push_back( { fp3d_ui::text( "Drive", "驾驶" ), you.is_mounted() ? fp3d_ui::text( "Dismount first.", "请先下坐骑。" ) :
                                    can_board ? fp3d_ui::text( "Walk to the controls and take control of the vehicle.", "走到控制器位置，通过原版流程接管车辆。" ) :
                                    fp3d_ui::text( "You must be able to stand at the controls.", "需要能进入并站在控制器位置。" ), ACTION_CONTROL_VEHICLE, nullptr,
                                    can_board && !you.is_mounted() } );
            }
            result.push_back( { appliance ? fp3d_ui::text( "Electrical Controls / Connections", "电器控制 / 接线" ) :
                                controls && self ? fp3d_ui::text( "Vehicle Systems / Controls", "车辆系统 / 电器开关" ) :
                                fp3d_ui::text( "Vehicle Actions: Inspect / Repair / Remove / Refuel", "车辆操作：检查 / 维修 / 拆卸 / 加油" ),
                                you.is_mounted() ? fp3d_ui::text( "Dismount first.", "请先下坐骑。" ) : fp3d_ui::text( "Open the standard device or vehicle menu to see available actions.", "打开原版设备或载具菜单，选择可用操作。" ),
                                ACTION_EXAMINE, nullptr, !you.is_mounted() } );
        } else if( examines || here.has_flag( ter_furn_flag::TFLAG_CONSOLE, p ) ) {
            const auto label = [&]() -> const char * {
                if( surface.has_examine( "appliance_convert" ) ) {
                    return fp3d_ui::text( "Connect to power grid", "连接电网" );
                }
                if( surface.has_examine( iexamine::chainfence ) ) {
                    return fp3d_ui::text( "Climb over obstacle", "翻越障碍物" );
                }
                if( here.has_flag( ter_furn_flag::TFLAG_CONSOLE, p ) ) {
                    return fp3d_ui::text( "Use Terminal", "操作终端" );
                }
                if( surface.has_examine( iexamine::water_source ) ||
                    surface.has_examine( iexamine::finite_water_source ) ) {
                    return fp3d_ui::text( "Collect water / Drink", "收集水 / 饮用" );
                }
                if( surface.has_examine( iexamine::keg ) ) {
                    return fp3d_ui::text( "Check Keg / Dispense Liquid", "查看桶内储量 / 取用液体" );
                }
                if( surface.has_examine( iexamine::dirtmound ) ) {
                    return fp3d_ui::text( "Plant Seeds", "播种" );
                }
                if( surface.has_examine( iexamine::harvest_plant_ex ) ) {
                    return fp3d_ui::text( "Harvest Crops", "收割作物" );
                }
                if( surface.has_examine( iexamine::aggie_plant ) ) {
                    return fp3d_ui::text( "Tend Crop", "照料作物" );
                }
                if( surface.has_examine( iexamine::harvest_ter ) ||
                    surface.has_examine( iexamine::harvest_furn ) ||
                    surface.has_examine( iexamine::harvest_ter_nectar ) ||
                    surface.has_examine( iexamine::harvest_furn_nectar ) ) {
                    return fp3d_ui::text( "Gather Plant", "采摘植物" );
                }
                if( surface.has_examine( iexamine::safe ) ||
                    surface.has_examine( iexamine::gunsafe_el ) ) {
                    return fp3d_ui::text( "Open Safe", "打开保险柜" );
                }
                if( surface.has_examine( "cardreader" ) ||
                    surface.has_examine( iexamine::cardreader_robofac ) ||
                    surface.has_examine( iexamine::cardreader_foodplace ) ) {
                    return fp3d_ui::text( "Use Card Reader", "使用读卡器" );
                }
                if( surface.has_examine( iexamine::ledge ) && get_creature_tracker().continuous_projection() ) {
                    return fp3d_ui::text( "Ledge Actions", "边缘互动" );
                }
                if( surface.has_examine( iexamine::atm ) && get_creature_tracker().continuous_projection() ) {
                    return fp3d_ui::text( "Use ATM", "使用自动取款机" );
                }
                if( surface.has_examine( iexamine::vending ) ) {
                    return fp3d_ui::text( "Buy from Vending Machine", "使用售货机购物" );
                }
                if( surface.has_examine( iexamine::elevator ) ) {
                    return fp3d_ui::text( "Operate Elevator", "操作电梯" );
                }
                if( surface.has_examine( iexamine::workbench ) ) {
                    return fp3d_ui::text( "Use Workbench", "在工作台制作" );
                }
                if( surface.has_examine( iexamine::quern_examine ) &&
                    get_creature_tracker().continuous_projection() ) {
                    return fp3d_ui::text( "Load / Operate Mill", "装料 / 操作磨坊" );
                }
                if( surface.has_examine( iexamine::smoker_options ) ) {
                    return fp3d_ui::text( "Load / Operate Smoker", "装料 / 操作熏肉架" );
                }
                if( surface.has_examine( iexamine::kiln_empty ) ) {
                    return fp3d_ui::text( "Load / Fire Kiln", "装料 / 点燃窑炉" );
                }
                if( surface.has_examine( iexamine::kiln_full ) ) {
                    return fp3d_ui::text( "Check Kiln / Collect Output", "检查窑炉 / 取出成品" );
                }
                if( get_creature_tracker().continuous_projection() ) {
                    if( surface.has_examine( iexamine::stook_empty ) ) {
                        return fp3d_ui::text( "Load / Dry Grain", "装入 / 晾晒谷物" );
                    }
                    if( surface.has_examine( iexamine::stook_full ) ) {
                        return fp3d_ui::text( "Check / Collect Grain", "查看 / 收取谷物" );
                    }
                    if( surface.has_examine( iexamine::arcfurnace_full ) ) {
                        return fp3d_ui::text( "Check Arc Furnace", "检查电弧炉" );
                    }
                    if( surface.has_examine( iexamine::tree_maple ) ) {
                        return fp3d_ui::text( "Tap Maple Tree", "安装枫树采汁嘴" );
                    }
                    if( surface.has_examine( iexamine::tree_maple_tapped ) ) {
                        return fp3d_ui::text( "Collect Sap / Manage Tap", "收取树汁 / 管理采汁嘴" );
                    }
                }
                if( surface.has_examine( iexamine::compost_empty ) ) {
                    return fp3d_ui::text( "Fill Digester", "向堆肥罐投料" );
                }
                if( surface.has_examine( iexamine::compost_full ) ) {
                    return fp3d_ui::text( "Check Digester / Collect Products", "查看堆肥罐 / 收取产物" );
                }
                if( surface.has_examine( iexamine::fvat_empty ) ) {
                    return fp3d_ui::text( "Fill Fermentation Vat", "向发酵桶投料" );
                }
                if( surface.has_examine( iexamine::fvat_full ) ) {
                    return fp3d_ui::text( "Check Fermentation / Draw Off", "查看发酵 / 取出成品" );
                }
                if( surface.has_examine( iexamine::pay_gas ) ) {
                    return fp3d_ui::text( "Pay for Fuel", "付款加油" );
                }
                if( surface.has_examine( iexamine::gaspump ) ) {
                    return fp3d_ui::text( "Use Fuel Pump", "从加油机取油" );
                }
                if( surface.has_examine( iexamine::autodoc ) ) {
                    return fp3d_ui::text( "Operate Autodoc", "操作自动医生" );
                }
                return fp3d_ui::text( "Use", "使用" );
            };
            result.push_back( { label(), you.is_mounted() ? fp3d_ui::text( "Dismount first.", "请先下坐骑。" ) :
                                fp3d_ui::text( "Use the original device and its requirements.", "沿用原版设备操作和条件检查。" ),
                                ACTION_EXAMINE, surface.has_examine( iexamine::water_source ) ?
                                "FP3D_WATER_SOURCE" : "FP3D_OBJECT_USE", !you.is_mounted() } );
            if( surface.has_examine( iexamine::water_source ) || surface.has_examine( iexamine::finite_water_source ) ) {
                result.push_back( { fp3d_ui::text( "Wash dirty items", "洗涤肮脏物品" ),
                                    fp3d_ui::text( "Requires washing tools and soap.", "需要洗涤工具和清洁剂。" ),
                                    ACTION_EXAMINE, "FP3D_WASH_ITEMS", !you.is_mounted() } );
            }
        }
        if( !vp && ( self || ( furniture.comfort > 0 && here.passable( p ) ) ) ) {
            result.push_back( { fp3d_ui::text( "Sleep", "睡眠" ), fp3d_ui::text( "Open the standard sleep confirmation on this tile.", "在这格进入原版睡眠确认。" ), ACTION_SLEEP, nullptr } );
        }
        if( !vp && ( surface.has_examine( iexamine::fireplace ) || here.has_nearby_fire( p, 0 ) ) ) {
            result.push_back( { fp3d_ui::text( "Cook / Craft", "烹饪 / 制作" ), fp3d_ui::text( "Open the crafting menu. Recipes check for heat, tools, and materials.", "打开制作界面，由配方检查热源、工具和材料。" ),
                                ACTION_CRAFT, nullptr } );
        }
        if( !self && ( vp || furniture.is_movable() ) ) {
            const bool can_grab = !you.controlling_vehicle && !you.is_mounted();
            result.push_back( { fp3d_ui::text( "Grab / Release", "拖拽 / 放开" ), can_grab ? fp3d_ui::text( "Grab or release the target.", "执行原版拖拽操作。" ) : fp3d_ui::text( "Stop driving or dismount first.", "请先退出驾驶或下坐骑。" ),
                                ACTION_GRAB, nullptr, can_grab } );
        }
        if( !vp && !examines && !here.has_flag( ter_furn_flag::TFLAG_CONSOLE, p ) &&
            ( here.has_furn( p ) || items || opens || closes ) ) {
            result.push_back( { fp3d_ui::text( "Inspect Object", "检查物体" ), fp3d_ui::text( "Examine without picking items up.", "只检查，不拾取物品。" ),
                                ACTION_EXAMINE, "FP3D_OBJECT_INSPECT" } );
        }
        if( pulpable ) {
            result.push_back( { fp3d_ui::text( "Pulp Corpse", "砸碎尸体" ), fp3d_ui::text( "Approach and pulp the corpse to prevent it from reviving.", "走近并按原版规则砸碎可复活的尸体。" ), ACTION_SMASH, "FP3D_PULP" } );
        }
        if( here.is_bashable( p ) ) {
            result.push_back( { fp3d_ui::text( "Smash Object", "砸毁物体" ), fp3d_ui::text( "Smash the terrain, furniture, or vehicle part.", "砸击地形、家具或车体。" ),
                                ACTION_SMASH, "FP3D_OBJECT_SMASH", !self && !you.controlling_vehicle } );
            if( get_creature_tracker().continuous_projection() && !vp && !self && !you.is_mounted() &&
                !you.in_vehicle && !you.controlling_vehicle && here.is_bashable_ter_furn( p ) ) {
                result.push_back( { fp3d_ui::text( "Keep Smashing", "连续砸击" ),
                                    fp3d_ui::text( "Stop when the obstacle breaks, or move to cancel.",
                                            "持续砸击直到障碍物损坏，移动可取消。" ),
                                    ACTION_SMASH, "FP3D_REPEAT_SMASH" } );
            }
        }
    }
    // The dropdown uses the native tile, not the picked mesh kind: a
    // stair or downspout may be under an item or the avatar's sprite.
    const pipe_end pipe = downspout_end( here, p );
    const bool vertical_available = !creature && !you.controlling_vehicle &&
                                    !you.in_vehicle && !you.is_mounted() &&
                                    ( self || here.passable( p ) );
    if( self && vertical_available && realtime::broken_stair_landing( here, p ) ) {
        result.insert( result.begin() + 1,
        { fp3d_ui::text( "Climb back up", "爬回上层" ),
          fp3d_ui::text( "Climb back to the broken staircase above.", "沿断梯爬回上一层。" ),
          ACTION_MOVE_UP, "FP3D_CLIMB_BACK" } );
    }
    if( here.has_flag( ter_furn_flag::TFLAG_GOES_UP, p ) || pipe == pipe_end::bottom ) {
        result.insert( result.begin() + 1,
        { fp3d_ui::text( "Climb Up", "爬上" ), fp3d_ui::text( "Walk to the stairs or pipe, then move up.", "走到楼梯或管道，再按原版规则向上移动。" ), ACTION_MOVE_UP,
          pipe == pipe_end::bottom ? "FP3D_PIPE_UP" : "FP3D_STAIRS_UP", vertical_available } );
    }
    if( here.has_flag( ter_furn_flag::TFLAG_GOES_DOWN, p ) || pipe == pipe_end::roof ) {
        result.insert( result.begin() + 1,
        { fp3d_ui::text( "Climb Down", "爬下" ), fp3d_ui::text( "Walk to the stairs or pipe, then move down.", "走到楼梯或管道，再按原版规则向下移动。" ), ACTION_MOVE_DOWN,
          pipe == pipe_end::roof ? "FP3D_PIPE_DOWN" : "FP3D_STAIRS_DOWN", vertical_available } );
    }
    return result;
}

std::optional<tile_interaction> climb_back_on_tap( const avatar &you, map &here )
{
    const auto feet = you.pos_bub( here );
    if( !realtime::broken_stair_landing( here, feet ) ) {
        return std::nullopt;
    }
    const auto target = tile_target( feet, you, here );
    if( target ) {
        for( const auto &entry : context_2d_entries( feet, you, here, &*target ) ) {
            if( entry.enabled && entry.command && std::string_view( entry.command ) == "FP3D_CLIMB_BACK" ) {
                return tile_interaction{ *target, entry, std::nullopt, true, std::nullopt,
                                         target_binding( here, *target ) };
            }
        }
    }
    return std::nullopt;
}

const fp3d_quick_menu::entry *default_context_entry( const std::vector<fp3d_quick_menu::entry> &choices,
        bool prefer_storage )
{
    for( const action_id action : { ACTION_CHAT, ACTION_OPEN,
                                   prefer_storage ? ACTION_PICKUP : ACTION_CLOSE,
                                   prefer_storage ? ACTION_CLOSE : ACTION_EXAMINE,
                                   prefer_storage ? ACTION_EXAMINE : ACTION_PICKUP,
                                   ACTION_EXAMINE_AND_PICKUP, ACTION_MOVE_UP, ACTION_MOVE_DOWN } ) {
        const auto found = std::find_if( choices.begin(), choices.end(), [&]( const auto &entry ) {
            return entry.action == action && entry.enabled &&
                   ( !entry.command || std::string_view( entry.command ) != "FP3D_TRAP" );
        } );
        if( found != choices.end() ) {
            return &*found;
        }
    }
    return nullptr;
}

std::optional<request> resolve_2d_choice( const fp3d_quick_menu::entry &choice,
        const tripoint_bub_ms &p, avatar &you, map &here, const fp3d_targeting::target *picked )
{
    const auto current = context_2d_entries( p, you, here, picked );
    const auto matching = std::find_if( current.begin(), current.end(), [&]( const auto &entry ) {
        return entry.enabled && entry.action == choice.action &&
               std::string( entry.command ? entry.command : "" ) == ( choice.command ? choice.command : "" );
    } );
    if( matching == current.end() ) { return std::nullopt; }
    const std::string command = choice.command ? choice.command : "";
    if( command == "MODERN_2D_TRAVEL" || command == "FP3D_BOARD_SEAT" || command == "FP3D_EXIT_SEAT" ) {
        if( !g || fp3d_input::vehicle_controls() ) { return std::nullopt; }
        const auto route = g->safe_route_to( you, p, 0, []( const std::string &message ) { add_msg( message ); } );
        if( !route || route->empty() ) { return std::nullopt; }
        you.set_destination( *route );
        const auto action = you.get_next_auto_move_direction();
        if( action == ACTION_NULL ) { you.clear_destination(); return std::nullopt; }
        return request{ action, std::nullopt, false };
    }
    const int reach = choice.action == ACTION_MOVE_UP || choice.action == ACTION_MOVE_DOWN ||
                      choice.action == ACTION_CONTROL_VEHICLE || choice.action == ACTION_SLEEP ? 0 : 1;
    if( choice.action == ACTION_CHAT ) {
        const npc *person = get_creature_tracker().creature_at<npc>( p );
        if( person && realtime::can_speak_to_npc( you, *person, here ) ) {
            fp3d_inventory::operation operation;
            operation.kind = fp3d_inventory::operation_kind::native;
            operation.native_action = ACTION_CHAT;
            operation.talking_npc_id = person->getID().get_value();
            operation.destination_tile = person->pos_abs();
            fp3d_inventory::stage( std::move( operation ) );
            return request{ ACTION_CHAT, p, false };
        }
    }
    if( choice.action != ACTION_FIRE && square_dist( you.pos_bub( here ), p ) > reach ) {
        if( !g || fp3d_input::vehicle_controls() ) { return std::nullopt; }
        const auto route = g->safe_route_to( you, p, reach, []( const std::string &message ) { add_msg( message ); } );
        if( !route || route->empty() ) { return std::nullopt; }
        you.set_destination( *route, player_activity( approach_activity( choice, p, route->back(), here,
                             picked ) ) );
        const auto step = you.get_next_auto_move_direction();
        if( step == ACTION_NULL ) { you.clear_destination(); return std::nullopt; }
        return request{ step, std::nullopt, false };
    }
    if( command == "FP3D_CLIMB_BACK" || command == "FP3D_STAIRS_UP" ||
        command == "FP3D_STAIRS_DOWN" || command == "FP3D_PIPE_UP" || command == "FP3D_PIPE_DOWN" ) {
        // Arrival is revalidated above, including the current terrain and
        // direction. Vertical movement itself remains entirely native.
        return request{ choice.action, std::nullopt, false };
    }
    if( choice.action == ACTION_CRAFT ) {
        if( fp3d_compositor::uses_hud() ) {
            return resolve( "FP3D_COOK", std::nullopt, you, here );
        }
        return request{ ACTION_CRAFT, std::nullopt, false };
    }
    if( execute_context_command( command, p, you, here, false ) ) {
        return std::nullopt;
    }
    if( command == "FP3D_ATTACK" ) {
        return resolve( command, fp3d_targeting::target{ you.pos_abs(), here.get_abs( p ),
                        fp3d_targeting::kind::creature, "" }, you, here );
    }
    if( command == "FP3D_GUARD" || command == "FP3D_FOLLOW" ) {
        const auto *person = get_creature_tracker().creature_at<npc>( p );
        if( !person ) { return std::nullopt; }
        fp3d_inventory::operation operation;
        operation.kind = fp3d_inventory::operation_kind::follower_order;
        operation.talking_npc_id = person->getID().get_value();
        operation.destination_tile = here.get_abs( p );
        operation.follower_command = command == "FP3D_GUARD" ? npc_orders::kind::guard : npc_orders::kind::follow;
        fp3d_inventory::stage( std::move( operation ) );
        return request{ ACTION_ITEMACTION, std::nullopt, false };
    }
    return request{ choice.action, p, choice.action == ACTION_PICKUP, choice.action == ACTION_PICKUP };
}

bool fire( avatar &you, map &here )
{
    const item_location weapon = you.get_wielded_item();
    if( !weapon || !weapon->is_gun() || weapon->is_gunmod() ) {
        add_msg( m_info, fp3d_ui::text( "Wield a firearm to shoot using the 3D crosshair.", "需要手持枪械才能使用 3D 准星射击。" ) );
        return false;
    }

    gun_mode mode = weapon->gun_current_mode();
    if( !mode || mode.melee() ) {
        add_msg( m_info, fp3d_ui::text( "The weapon cannot fire in its current mode. Switch firing modes.", "当前武器模式无法射击，请切换射击模式。" ) );
        return false;
    }

    if( mode->has_ammo_data() &&
        !mode->ammo_types().count( mode->loaded_ammo().ammo_type() ) ) {
        add_msg( m_info, fp3d_ui::text( "The loaded ammunition is incompatible with this firearm.", "当前弹药与枪械不兼容。" ) );
        return false;
    }

    std::vector<std::string> warnings;
    const bool common_ok = gunmode_checks_common( you, here, warnings, mode );
    const bool weapon_ok = gunmode_checks_weapon( you, here, warnings, mode );
    if( !common_ok || !weapon_ok ) {
        for( const auto &warning : warnings ) {
            add_msg( m_info, warning );
        }
        return false;
    }
    // Native RELOAD_AND_SHOOT uses a separate ammunition-selection activity;
    // an instant shot never creates that activity or fires unloaded ammunition.
    if( !mode->ammo_sufficient( &you ) ) {
        add_msg( m_info, fp3d_ui::text( "Not enough ammunition. Reload the weapon first.", "弹药不足；请先装填武器。" ) );
        return false;
    }
    if( !you.try_break_relax_gas( _( "Your eyes steel, and you raise your weapon!" ),
                                  _( "You can't fire your weapon, it's too heavy…" ) ) ) {
        return false;
    }

    const auto target = fp3d_compositor::firing_target( mode->gun_range() );
    if( !target ) {
        add_msg( m_info, fp3d_ui::text( "There is no clear firing path along the crosshair.", "准星方向没有可用的射击轨迹。" ) );
        return false;
    }
    const tripoint_bub_ms destination = here.get_bub( *target );
    if( !here.inbounds( destination ) || destination == you.pos_bub( here ) ) {
        return false;
    }

    // Reuse CDDA's physical firing path (gun/marksman skill dispersion, recoil,
    // projectiles, cover, burst mode, ammo/energy, sound, time and practice).
    // Only target acquisition and the aiming UI are replaced in first-person.
    // Record actual monsters before the shot, not only the one under the
    // reticle. Native dispersion, penetration and bursts may hit another
    // creature, and only the native post-shot HP difference is displayed.
    std::vector<std::pair<shared_ptr_fast<monster>, int>> before;
    for( const auto &mon : get_creature_tracker().get_monsters_list() ) {
        if( mon && mon->get_hp() > 0 && here.inbounds( here.get_bub( mon->pos_abs() ) ) ) {
            before.emplace_back( mon, mon->get_hp() );
        }
    }
    const bool fired = you.fire_gun( here, destination, mode.qty, *mode ) > 0;
    if( fired ) {
        for( const auto &entry : before ) {
            const auto &mon = entry.first;
            const int damage = std::max( 0, entry.second - mon->get_hp() );
            if( damage > 0 ) {
                fp3d_compositor::record_hit( mon->pos_abs(), damage );
            }
        }
    }
    return fired;
}

std::optional<request> resolve( const std::string &command,
                                const std::optional<fp3d_targeting::target> &selected_target, avatar &you, map &here )
{
    auto candidate = selected_target;
    if( ( command == "FP3D_INTERACT" || command == "FP3D_INTERACT_LONG" ) &&
        pending_direction_action ) {
        return confirm_direction_selection( candidate, you, here, false );
    }
    if( !fp3d_compositor::overhead() &&
        ( command == "FP3D_INTERACT" || command == "FP3D_INTERACT_LONG" ) ) {
        const auto standing = you.pos_bub( here );
        if( here.has_flag( ter_furn_flag::TFLAG_GOES_UP, standing ) ||
            here.has_flag( ter_furn_flag::TFLAG_GOES_DOWN, standing ) ||
            downspout_end( here, standing ) != pipe_end::none ) {
            const auto choices = candidate ? context_entries( *candidate, you, here ) :
                                 std::array<fp3d_quick_menu::entry, 8>{};
            const bool actionable = std::any_of( choices.begin(), choices.end(), []( const auto &choice ) {
                return choice.visible && choice.enabled && ( choice.action != ACTION_NULL || choice.command );
            } );
            if( !actionable ) {
                candidate = fp3d_targeting::target{ you.pos_abs(), you.pos_abs(),
                            fp3d_targeting::kind::terrain, here.ter( standing ).id().str() };
            }
        }
    }
    if( command == "FP3D_EMOTE_NOD" ) {
        if( fp3d_compositor::character_actions_available() ) {
            fp3d_compositor::player_activity_started( fp3d_player_model::activity_action::nod_yes );
        }
        return std::nullopt;
    }
    if( command == "FP3D_ACTIONS" ) {
        const auto choice = fp3d_quick_menu::show();
        if( !choice || !fp3d_compositor::survival_menu_available() ) {
            return std::nullopt;
        }
        if( choice->command ) {
            return resolve( choice->command, candidate, you, here );
        }
        return request{ choice->action, std::nullopt, false };
    }
    if( command.compare( 0, 10, "FP3D_SLOT_" ) == 0 ) {
        const int current = fp3d_inventory::active_slot();
        const int index = command == "FP3D_SLOT_NEXT" ? ( current + 1 ) % 8 : command == "FP3D_SLOT_PREV" ?
                          ( current + 7 ) % 8 : command.size() == 11 ? command.back() - '1' : -1;
        if( index < 0 || index >= 8 ) {
            return std::nullopt;
        }
        auto operation = fp3d_inventory::select_slot( index, you );
        if( g ) {
            g->invalidate_main_ui_adaptor();
        }
        if( !operation ) {
            return std::nullopt;
        }
        if( operation->kind == fp3d_inventory::operation_kind::completed ) {
            return std::nullopt;
        }
        fp3d_inventory::stage( std::move( *operation ) );
        return request{ ACTION_ITEMACTION, std::nullopt, false };
    }
    if( command == "FP3D_PANEL" || command == "FP3D_MAGIC_MENU" || command == "FP3D_COOK" || command == fp3d_input::inventory_panel ||
        command == "FP3D_PICKUP_LONG" || command == "FP3D_MAP" ) {
        // Match live hosts and peers. Inventory starts on page zero, while
        // the general panel shortcut restores the previously selected page.
        const int page = command == "FP3D_MAGIC_MENU" ? 13 : command == "FP3D_COOK" ? 2 : command == "FP3D_MAP" ? 4 : command == fp3d_input::inventory_panel ?
                         fp3d_modern_ui::backpack_page : -1;
        auto operation = fp3d_modern_ui::show( you, here, command == "FP3D_PICKUP_LONG",
                                               page, std::nullopt, std::nullopt,
                                               command == "FP3D_PANEL" || command == fp3d_input::inventory_panel );
        if( !operation ) {
            return std::nullopt;
        }
        if( operation->kind == fp3d_inventory::operation_kind::native ) {
            if( operation->tracking_mission ) {
                fp3d_journal::track( you, *operation->tracking_mission );
                return std::nullopt;
            }
            const auto native_action = operation->native_action;
            if( operation->talking_npc_id ) {
                const auto target = operation->destination_tile ?
                                    fp3d_journal::dialogue_target( you, here, *operation->talking_npc_id,
                                        *operation->destination_tile ) : std::nullopt;
                if( native_action != ACTION_CHAT || !target ) {
                    add_msg( m_info, fp3d_ui::text( "This person has moved or cannot talk right now. Refresh the Companions page.", "此人物已移动或当前无法交谈，请刷新队友页。" ) );
                    return std::nullopt;
                }
                fp3d_inventory::stage( std::move( *operation ) );
                return request{ ACTION_CHAT, *target, false };
            }
            if( ( native_action == ACTION_CRAFT && operation->crafting_recipe != recipe_id() ) ||
                ( native_action == ACTION_CONSTRUCT && operation->construction_group ) ) {
                fp3d_inventory::stage( std::move( *operation ) );
            }
            return request{ native_action, std::nullopt, false };
        }
        fp3d_inventory::stage( std::move( *operation ) );
        return request{ ACTION_ITEMACTION, std::nullopt, false };
    }
    if( command == "FP3D_AIM" ) {
        // In turn-based first- and third-person views, ACTION_FIRE starts reticle
        // aiming for a wielded gun. Once aiming, RMB steadies the aim, LMB fires,
        // and MMB opens the aiming method wheel.
        return request{ ACTION_FIRE, std::nullopt, false };
    }
    if( ( command == "FP3D_INTERACT" || command == "FP3D_INTERACT_LONG" ) && candidate &&
        candidate->type == fp3d_targeting::kind::creature &&
        square_dist( you.pos_abs(), candidate->position ) > 1 &&
        context_target_valid( *candidate, you, here ) ) {
        const auto *who = context_creature( *candidate );
        const npc *person = who ? who->as_npc() : nullptr;
        if( person && realtime::can_speak_to_npc( you, *person, here ) ) {
            const int id = person->getID().get_value();
            const fp3d_quick_menu::entry talk{ fp3d_ui::text( "Talk", "交谈" ), "", ACTION_CHAT, nullptr };
            if( command == "FP3D_INTERACT_LONG" &&
                !fp3d_quick_menu::show_context( { talk }, fp3d_ui::text( "Target Actions", "目标操作" ) ) ) {
                return std::nullopt;
            }
            const auto tile = fp3d_journal::dialogue_target( you, here, id, candidate->position );
            return tile ? resolve_2d_choice( talk, *tile, you, here, &*candidate ) : std::nullopt;
        }
    }
    if( ( command == "FP3D_INTERACT" || command == "FP3D_INTERACT_LONG" ) &&
        !fp3d_compositor::overhead() && !you.is_dead_state() && !you.is_mounted() &&
        ( !candidate || !valid( *candidate, you, here ) ) ) {
        // E still works if the steering wheel is below the reticle.
        const auto standing = you.pos_bub( here );
        const auto vp = here.veh_at( standing );
        if( vp && !vp->vehicle().is_appliance() &&
            ( vp.avail_part_with_feature( "CONTROLS" ) ||
              vp.avail_part_with_feature( "CTRL_ELECTRONIC" ) ) ) {
            if( command == "FP3D_INTERACT_LONG" ) {
                candidate = tile_target( standing, you, here );
            }
            if( !candidate || !valid( *candidate, you, here ) || command == "FP3D_INTERACT" ) {
                return request{ ACTION_EXAMINE, standing, false };
            }
        }
    }
    if( !candidate || !valid( *candidate, you, here ) ) {
        fp3d_input::world_gestures().cancel();
        add_msg( m_info, fp3d_ui::text( "The target is out of sight or reach. Move closer and stay on the same level.", "准星目标当前不可见或无法触及，请靠近并保持同层。" ) );
        return std::nullopt;
    }
    const auto p = here.get_bub( candidate->position );
    if( command == "FP3D_PIPE_UP" || command == "FP3D_PIPE_DOWN" ) {
        // The pipe must still be the exact same adjacent terrain after the menu.
        // Do not emulate a z-level teleport: native vertical actions enforce all
        // movement, support, encumbrance, slipping and ledge-safety rules.
        const pipe_end pipe = candidate->type == fp3d_targeting::kind::terrain ?
                              downspout_end( here, p ) : pipe_end::none;
        const bool up = command == "FP3D_PIPE_UP";
        if( fp3d_input::vehicle_controls() ||
            pipe != ( up ? pipe_end::bottom : pipe_end::roof ) ) {
            return std::nullopt;
        }
        return request{ up ? ACTION_MOVE_UP : ACTION_MOVE_DOWN, std::nullopt, false };
    }
    if( command == "FP3D_STAIRS_UP" || command == "FP3D_STAIRS_DOWN" ) {
        const bool up = command == "FP3D_STAIRS_UP";
        if( p != you.pos_bub( here ) || fp3d_input::vehicle_controls() ||
            !here.has_flag( up ? ter_furn_flag::TFLAG_GOES_UP : ter_furn_flag::TFLAG_GOES_DOWN, p ) ) {
            return std::nullopt;
        }
        return request{ up ? ACTION_MOVE_UP : ACTION_MOVE_DOWN, std::nullopt, false };
    }
    if( command == "FP3D_ATTACK" ) {
        if( fp3d_input::vehicle_controls() ) {
            fp3d_input::world_gestures().cancel();
            add_msg( m_info, fp3d_ui::text( "Stop driving before using a melee attack.", "驾驶时请先停止控制车辆再进行近战。" ) );
            return std::nullopt;
        }
        Creature *critter = get_creature_tracker().creature_at( p );
        if( critter && !critter->is_avatar() && !critter->is_dead_state() &&
            you.sees( here, *critter ) && p != you.pos_bub( here ) ) {
            return request{ get_movement_action_from_delta( p - you.pos_bub( here ), iso_rotate::yes ),
                            p, false, false, true };
        }
        if( candidate->type == fp3d_targeting::kind::creature ||
            ( critter && !critter->is_avatar() ) ) {
            fp3d_input::world_gestures().cancel();
            return std::nullopt;
        }
        return request{ ACTION_SMASH, p, false };
    }
    if( command == "FP3D_PICKUP" ) {
        const auto tile = here.maptile_at( p );
        const bool storage = has_pickup_storage( here, p );
        if( !here.could_see_items( p, you ) || ( tile.get_item_count() == 0 && !storage ) ) {
            add_msg( m_info, fp3d_ui::text( "There is nothing to pick up at the target.", "目标位置没有可拾取的物品。" ) );
            return std::nullopt;
        }
        const bool choose_source = storage || tile.get_item_count() > 1 ||
                                   tile.get_uppermost_item().is_container();
        return request{ ACTION_PICKUP, p, true, choose_source };
    }
    if( command == "FP3D_INTERACT" || command == "FP3D_INTERACT_LONG" ) {
        const bool opens = here.ter( p ).obj().open || here.furn( p ).obj().open;
        const bool closes = here.ter( p ).obj().close || here.furn( p ).obj().close;
        const bool items = here.accessible_items( p ) && here.could_see_items( p, you ) &&
                           !here.i_at( p ).empty();
        const auto *npc = get_creature_tracker().creature_at<::npc>( p );
        const bool can_chat = npc && you.sees( here, *npc );
        const int npc_id = can_chat ? npc->getID().get_value() : -1;
        action_id action = can_chat ? ACTION_CHAT :
                           opens ? ACTION_OPEN : items ? ACTION_PICKUP : closes ? ACTION_CLOSE : ACTION_EXAMINE_AND_PICKUP;
        // First/third-person long E shares the overhead context catalogue.
        // Keep the dedicated native stair/downspout wheel and adjacent reach.
        const bool vertical_target = candidate->type == fp3d_targeting::kind::terrain &&
                                     !can_chat &&
                                     ( here.has_flag( ter_furn_flag::TFLAG_GOES_UP, p ) ||
                                       here.has_flag( ter_furn_flag::TFLAG_GOES_DOWN, p ) ||
                                       downspout_end( here, p ) != pipe_end::none );
        if( command == "FP3D_INTERACT_LONG" && !fp3d_compositor::overhead() && !vertical_target ) {
            auto choices = context_2d_entries( p, you, here, &*candidate );
            choices.erase( std::remove_if( choices.begin(), choices.end(), []( const auto &entry ) {
                return entry.action == ACTION_FIRE ||
                       ( entry.command && std::string( entry.command ) == "MODERN_2D_TRAVEL" ) ||
                       entry.action == ACTION_MOVE_UP || entry.action == ACTION_MOVE_DOWN;
            } ), choices.end() );
            for( auto &entry : choices ) {
                if( p != you.pos_bub( here ) &&
                    ( entry.action == ACTION_SLEEP || entry.action == ACTION_CONTROL_VEHICLE ) ) {
                    entry.enabled = false;
                    entry.description = fp3d_ui::text( "Walk to the target location first.", "请先走到目标所在位置。" );
                }
            }
            const auto choice = fp3d_quick_menu::show_context( choices, fp3d_ui::text( "Target Actions", "目标操作" ) );
            if( !choice || !choice->enabled || !valid( *candidate, you, here ) ||
                !fp3d_compositor::turn_based() ) {
                return std::nullopt;
            }
            if( choice->action == ACTION_CHAT ) {
                if( !fp3d_journal::dialogue_target( you, here, npc_id, candidate->position ) ) {
                    return std::nullopt;
                }
                fp3d_inventory::operation operation;
                operation.kind = fp3d_inventory::operation_kind::native;
                operation.native_action = ACTION_CHAT;
                operation.talking_npc_id = npc_id;
                operation.destination_tile = candidate->position;
                fp3d_inventory::stage( std::move( operation ) );
            }
            return resolve_2d_choice( *choice, p, you, here, &*candidate );
        }
        if( candidate->type == fp3d_targeting::kind::vehicle ) {
            const auto vp = here.veh_at( p );
            const vehicle_part &part = vp->vehicle().part( candidate->vehicle_part );
            // One E press on the *selected* door opens/closes it using
            // native door rules. Other components open native examine UI.
            if( part.info().has_flag( VPFLAG_OPENABLE ) && !part.is_broken() ) {
                action = part.open ? ACTION_CLOSE : ACTION_OPEN;
            } else {
                action = ACTION_EXAMINE;
                if( !fp3d_compositor::overhead() && !can_chat &&
                    ( vp.avail_part_with_feature( "CONTROLS" ) ||
                      vp.avail_part_with_feature( "CTRL_ELECTRONIC" ) ) &&
                    !vp->vehicle().is_appliance() ) {
                    // Short and long E use the same paged vehicle wheel.
                    return request{ ACTION_EXAMINE, p, false };
                }
            }
        }
        const bool terrain_target = candidate->type == fp3d_targeting::kind::terrain && !can_chat;
        const bool stairs = terrain_target &&
                            ( here.has_flag( ter_furn_flag::TFLAG_GOES_UP, p ) ||
                              here.has_flag( ter_furn_flag::TFLAG_GOES_DOWN, p ) );
        const bool pipe = terrain_target && downspout_end( here, p ) != pipe_end::none;
        if( command == "FP3D_INTERACT_LONG" || stairs || pipe ) {
            const auto choice = fp3d_quick_menu::show( context_entries( *candidate, you, here ),
                                stairs ? fp3d_ui::text( "Stairs", "楼梯" ) : pipe ? fp3d_ui::text( "Climb Pipe", "水管攀爬" ) : fp3d_ui::text( "Target Actions", "目标操作" ) );
            if( !choice || !choice->enabled || !valid( *candidate, you, here ) ||
                !fp3d_compositor::turn_based() ) {
                return std::nullopt;
            }
            const auto current_choices = context_entries( *candidate, you, here );
            const std::string choice_command = choice->command ? choice->command : "";
            if( std::none_of( current_choices.begin(), current_choices.end(), [&]( const auto &entry ) {
                return entry.visible && entry.enabled && entry.action == choice->action &&
                       choice_command == ( entry.command ? entry.command : "" );
            } ) ) {
                return std::nullopt;
            }
            if( choice->command ) {
                if( choice_command == "FP3D_PULP_NEARBY" ) {
                    return resolve_2d_choice( *choice, p, you, here, &*candidate );
                }
                if( choice_command == "FP3D_STAIRS_UP" || choice_command == "FP3D_STAIRS_DOWN" ||
                    choice_command == "FP3D_PIPE_UP" || choice_command == "FP3D_PIPE_DOWN" ||
                    choice_command == "FP3D_ATTACK" ) {
                    return resolve( choice_command, candidate, you, here );
                }
                if( choice_command != "FP3D_GUARD" && choice_command != "FP3D_FOLLOW" ) {
                    return std::nullopt;
                }
                fp3d_inventory::operation operation;
                operation.kind = fp3d_inventory::operation_kind::follower_order;
                operation.talking_npc_id = npc_id;
                operation.destination_tile = candidate->position;
                operation.follower_command = choice_command == "FP3D_GUARD" ?
                                             npc_orders::kind::guard : npc_orders::kind::follow;
                fp3d_inventory::stage( std::move( operation ) );
                return request{ ACTION_ITEMACTION, std::nullopt, false };
            }
            action = choice->action;
            if( action == ACTION_NULL ) {
                return std::nullopt;
            }
        }
        if( action == ACTION_CHAT ) {
            if( !fp3d_journal::dialogue_target( you, here, npc_id, candidate->position ) ) {
                return std::nullopt;
            }
            fp3d_inventory::operation operation;
            operation.kind = fp3d_inventory::operation_kind::native;
            operation.native_action = ACTION_CHAT;
            operation.talking_npc_id = npc_id;
            operation.destination_tile = candidate->position;
            fp3d_inventory::stage( std::move( operation ) );
        }
        return request{ action, p, action == ACTION_PICKUP, action == ACTION_PICKUP };
    }
    return std::nullopt;
}
}
#endif
