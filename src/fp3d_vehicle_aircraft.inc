// Included in fp3d_vehicle_renderer.cpp. Local axes are forward, up, right.
// Infer the airframe from surviving mounts. Player names and prototype IDs
// are deliberately unavailable in the guest's vehicle snapshot.
namespace aircraft
{
using section = std::array<std::array<point3, 2>, 5>;

point3 mix( const point3 &a, const point3 &b, float t )
{
    return { a.x + ( b.x - a.x ) * t, a.y + ( b.y - a.y ) * t, a.z + ( b.z - a.z ) * t };
}

struct row {
    int lo, hi;
    bool windshield = false;
    bool nose = false;
    bool boom = false;
    bool deck = false;
    bool ramp = false;
    bool rear_doors = false;
    bool contains( int z ) const {
        return z >= lo && z <= hi;
    }
};

struct airframe {
    const vehicle_view &v;
    const shell_profile &profile;
    std::map<int, row> rows;
    int aft = 0;
    float axis = 0;
    bool tilt = false;
    bool gunship = false;
    bool military = false;
    bool rescue = false;
    const part_view *rotor = nullptr;
    color3 paint;
    color3 stripe;

    const shell_cell &cell( int x, int z ) const {
        static const shell_cell empty;
        const auto it = profile.cells.find( {x, z} );
        return it == profile.cells.end() ? empty : it->second;
    }

    airframe( const vehicle_view &car, const shell_profile &shell ) : v( car ), profile( shell ) {
        bool steel = false;
        int min_seat = std::numeric_limits<int>::max(), max_seat = std::numeric_limits<int>::min();
        int aft_seat = std::numeric_limits<int>::max();
        int last_wall = std::numeric_limits<int>::max();
        int first_glass = std::numeric_limits<int>::min();
        for( const auto &p : v.parts ) {
            if( p.kind == role::seat ) {
                aft_seat = std::min( aft_seat, p.mount_x );
                min_seat = std::min( min_seat, p.mount_y );
                max_seat = std::max( max_seat, p.mount_y );
            }
            if( rotor_radius( p ) > 0.f ) {
                rotor = &p;
            }
            tilt |= p.id == "heavy_duty_military_osprey_rotors" || p.id == "engine_turbine_large";
            gunship |= p.id == "heavy_duty_military_rotor" || p.id == "turret_mount";
            military |= p.id == "black_box" || p.id == "plating_military";
            steel |= p.id == "plating_steel";
            rescue |= p.id == "bed";
            if( p.kind == role::window && p.variant.find( "vertical" ) == std::string::npos &&
                p.variant != "horizontal_rear" ) {
                first_glass = std::max( first_glass, p.mount_x );
            }
            if( p.kind == role::door || p.kind == role::seat || p.id == "board" ||
                p.id == "stowboard" ) {
                last_wall = std::min( last_wall, p.mount_x );
            }
        }
        // An unpowered tiltrotor wreck can retain just the recorder and armor.
        tilt |= military && steel && !gunship;
        if( min_seat <= max_seat ) {
            axis = ( min_seat + max_seat ) * .5f;
        } else if( rotor ) {
            axis = rotor->mount_y;
        }
        if( gunship && rotor ) {
            axis = rotor->mount_y;
        }
        if( tilt ) {
            for( const auto &p : v.parts ) {
                if( p.id == "black_box" ) {
                    axis = p.mount_y;
                }
            }
        }
        const color3 base = tilt ? color3{ .39f, .46f, .49f } :
                            military ? color3{ .23f, .285f, .225f } :
                            rescue ? color3{ .84f, .84f, .78f } : color3{ .72f, .76f, .77f };
        paint = { .82f * base[0] + .18f * shell.paint[0], .82f * base[1] + .18f * shell.paint[1],
                  .82f * base[2] + .18f * shell.paint[2] };
        stripe = military ? shade_paint( paint, .54f ) :
                 rescue ? color3{ .80f, .17f, .085f } : color3{ .075f, .32f, .46f };

        for( const auto &[pos, c] : profile.cells ) {
            if( !c.frame || c.broken_frame ) {
                continue;
            }
            const auto [x, z] = pos;
            const bool boom = last_wall != std::numeric_limits<int>::max() && x < last_wall;
            // Clip the central section before collecting the wings. A gap
            // in an outboard pod must never invalidate the whole cabin row.
            const float reach = std::abs( z - axis );
            if( ( boom && reach > ( tilt ? 1.f : .55f ) ) ||
                ( gunship && reach > 1.f ) ||
                ( tilt && ( reach > 3.f || ( reach > 2.f && !c.roof && !c.door ) ) ) ) {
                continue;
            }
            auto &r = rows.try_emplace( x, row{ z, z } ).first->second;
            r.lo = std::min( r.lo, z );
            r.hi = std::max( r.hi, z );
            r.boom = boom;
            r.ramp = boom && tilt && x == last_wall - 1;
            r.windshield = x == first_glass;
            r.nose = first_glass != std::numeric_limits<int>::min() && x > first_glass;
            r.rear_doors |= x == last_wall && c.door && c.door_art->variant == "rear";
        }
        for( auto it = rows.begin(); it != rows.end(); ) {
            auto &r = it->second;
            const int x = it->first;
            bool intact = true;
            bool has_roof = false;
            for( int z = r.lo; z <= r.hi; ++z ) {
                const auto &c = cell( x, z );
                intact &= c.frame && !c.broken_frame;
                has_roof |= c.roof;
            }
            // The Apache power deck uses boards, with no cabin roof over it.
            r.deck = gunship && !has_roof && !r.boom && x < aft_seat;
            if( !intact ) {
                it = rows.erase( it );
            } else {
                ++it;
            }
        }
        if( !rows.empty() ) {
            aft = rows.begin()->first;
        }
    }

    bool wing( int x, int z ) const {
        const auto &c = cell( x, z );
        if( !c.frame || c.broken_frame ) {
            return false;
        }
        const auto it = rows.find( x );
        if( it != rows.end() ) {
            return !it->second.contains( z );
        }
        return !rows.empty() && ( ( gunship && x < aft && std::abs( z - axis ) >= 1.f ) ||
                                  ( ( gunship || tilt ) && std::abs( z - axis ) > ( tilt ? 2.f : 1.f ) ) );
    }

    bool covers( const part_view &p ) const {
        const auto it = rows.find( p.mount_x );
        const int z = p.mount_y;
        if( it == rows.end() && !wing( p.mount_x, z ) ) {
            return false;
        }
        switch( p.kind ) {
            case role::frame:
            case role::body:
            case role::roof:
                return !p.broken;
            case role::armor:
                return p.id == "plating_military" || p.id == "plating_steel";
            case role::door:
                if( it != rows.end() && it->second.rear_doors && p.open ) {
                    return false;
                }
                [[fallthrough]];
            case role::window:
                return it != rows.end() && ( it->second.windshield || it->second.rear_doors ||
                                             z == it->second.lo || z == it->second.hi );
            default:
                return false;
        }
    }

    // One shared ring at each joint. From keel to crown the five pairs
    // describe the flat floor, chine, window sill, eave and roof.
    section joint( int boundary ) const {
        const auto before = rows.find( boundary - 1 );
        const auto after = rows.find( boundary );
        const row &a = ( before == rows.end() ? after : before )->second;
        const row &b = ( after == rows.end() ? before : after )->second;
        const float x = boundary - .5f - v.pivot_x;
        const float center = ( a.lo + a.hi + b.lo + b.hi ) * .25f - v.pivot_y;
        float width = ( a.hi - a.lo + b.hi - b.lo + 2 ) * .25f - .045f;
        float floor = .14f, chine = .35f, sill = .78f, eave = 1.46f, crown = 1.62f;
        if( a.boom && b.boom ) {
            const float rise = std::min( .36f, ( boundary - aft ) * .07f );
            width *= tilt ? .92f : .75f;
            floor = .99f - rise;
            chine = floor + .10f;
            sill = floor + .22f;
            eave = floor + .33f;
            crown = floor + .40f;
        } else if( a.boom || b.boom ) {
            width = std::max( .46f, width * .76f );
            // The last passenger row may contain a cargo well. Begin
            // the upsweep behind it, leaving the entire deck level.
            sill = .81f;
            eave = 1.22f;
            crown = 1.34f;
        } else if( a.windshield || a.nose ) {
            const bool tip = a.nose && after == rows.end();
            width *= tip ? .52f : .80f;
            floor = tip ? .40f : .23f;
            chine = tip ? .48f : .37f;
            sill = tip ? .58f : .74f;
            eave = sill + .045f;
            crown = eave + .045f;
        } else if( b.windshield ) {
            width *= .96f;
        }
        if( a.rear_doors || b.rear_doors ) {
            width = .5f * ( ( a.rear_doors ? a.hi - a.lo : b.hi - b.lo ) + 1 ) - .04f;
            floor = .14f;
            chine = .35f;
            sill = .78f;
            eave = 1.46f;
            crown = 1.62f;
        }
        section s;
        for( int side = 0; side < 2; ++side ) {
            const float w = side ? width : -width;
            s[0][side] = { x, floor, center + w * .66f };
            s[1][side] = { x, chine, center + w * .91f };
            s[2][side] = { x, sill, center + w };
            s[3][side] = { x, eave, center + w * .89f };
            s[4][side] = { x, crown, center + w * .74f };
        }
        return s;
    }
};


point3 door_point( point3 p, const part_view *door, const section &front, int side )
{
    if( door && door->open ) {
        const float t = door->visual_open_fraction >= 0.f ? door->visual_open_fraction : 1.f;
        const float sign = side ? 1.f : -1.f;
        if( door->id == "door_sliding" ) {
            p.x -= .86f * t;
            p.z += .12f * t * sign;
        } else {
            const auto &h = front[2][side];
            const float angle = sign * 1.34f * t;
            const float dx = p.x - h.x, dz = p.z - h.z;
            p.x = h.x + dx * std::cos( angle ) + dz * std::sin( angle );
            p.z = h.z - dx * std::sin( angle ) + dz * std::cos( angle );
        }
    }
    return p;
}

// Both passes use the same moving door, windshield and roof edges. The
// transparent pass only consumes panes, so it needs no independent fit.
template<bool glass_only, typename Quad, typename Beam, typename Pane, typename Roof>
void emit_shell( const airframe &body, const Quad &quad, const Beam &beam, const Pane &pane,
                 const Roof &mask )
{
    const auto &paint = body.paint;
    const auto finish = cabin::current_finish();
    const color3 trim{ .089f, .115f, .136f };
    const color3 lower = shade_paint( paint, .69f );
    const auto panel = [&]( glass_quad face, const color3 &color, const part_view *glass,
                            bool door = false ) {
        if( glass && glass->broken ) {
            return;
        }
        if constexpr( glass_only ) {
            if( glass ) {
                pane( face );
            }
        } else {
            if( !glass ) {
                quad( face[0], face[1], face[2], face[3], color );
            }
            if( glass || door ) {
                for( int i = 0; i < 4; ++i ) {
                    beam( face[i], face[( i + 1 ) % 4], glass ? .047f : .024f, trim );
                }
            }
            if( glass && glass->health < .55f ) {
                const point3 center = mix( face[0], face[2], .42f );
                for( const auto &p : face ) {
                    beam( center, mix( center, p, .67f ), .009f, { .64f, .69f, .72f } );
                }
            }
        }
    };
    for( const auto &entry : body.rows ) {
        const int x = entry.first;
        const row &r = entry.second;
        const auto a = body.joint( x );
        const auto b = body.joint( x + 1 );
        const auto at = []( const section &s, int level, float t ) {
            return mix( s[level][0], s[level][1], t );
        };
        const float count = r.hi - r.lo + 1;
        const auto &edge = body.cell( x, r.lo );
        const bool tail_skin = r.boom && edge.body && !edge.body_broken;
        if constexpr( !glass_only ) {
            quad( a[0][0], b[0][0], b[0][1], a[0][1], lower );
            // The installed aft boards form a bulkhead where the tail
            // narrows. Leave missing, destroyed and open mounts clear.
            const auto aft = body.rows.find( x - 1 );
            if( !r.boom && !r.rear_doors && aft != body.rows.end() && aft->second.boom ) {
                for( int z = r.lo; z <= r.hi; ++z ) {
                    const auto &wall = body.cell( x, z );
                    if( !wall.body || wall.body_broken || wall.door || wall.window ) {
                        continue;
                    }
                    const float l = ( z - r.lo ) / count;
                    const float h = ( z + 1 - r.lo ) / count;
                    for( int k = 1; k < 4; ++k ) {
                        quad( at( a, k, l ), at( a, k + 1, l ), at( a, k + 1, h ), at( a, k, h ),
                              k == 2 ? finish.lining : lower );
                    }
                }
            }
            // Raised tail beams have no passenger floor.
            if( !r.boom && !r.nose ) {
                quad( a[1][0], a[1][1], b[1][1], b[1][0], shade_paint( lower, .72f ) );
            }
        }
        for( int side = 0; side < 2; ++side ) {
            const int z = side ? r.hi : r.lo;
            const auto &c = body.cell( x, z );
            const auto *door = r.rear_doors ? nullptr : c.door_art;
            const auto *skin = door ? door : c.body_art;
            const auto coating = worn_coating( paint, skin );
            const bool present = r.ramp || ( c.body && !c.body_broken ) || c.window || ( c.door && !c.door_broken );
            const auto move = [&]( point3 p ) {
                return door_point( p, door, b, side );
            };
            for( int k = 0; k < 4; ++k ) {
                const bool leaf = door && ( k == 1 || k == 2 );
                if( k > 0 && ( !present || ( leaf && door->broken ) ) ) {
                    continue;
                }
                const auto *glass = k == 2 ? ( c.window_art ? c.window_art :
                                               c.glazing ? door : nullptr ) : nullptr;
                glass_quad face{ a[k][side], b[k][side], b[k + 1][side], a[k + 1][side] };
                if( leaf ) {
                    for( auto &p : face ) {
                        p = move( p );
                    }
                }
                if( !side ) {
                    std::reverse( face.begin(), face.end() );
                }
                if constexpr( !glass_only ) {
                    if( k == 1 && !r.boom ) {
                        // Split the curved panel at the two paint boundaries.
                        // An overlaid stripe clips into twisted tail sections.
                        const auto stripe = [&]( const section &s, float t ) {
                            return move( mix( s[1][side], s[2][side], t ) );
                        };
                        const float top = body.rescue ? .86f : .80f;
                        const float base = body.rescue ? .42f : .62f;
                        const auto &l = side ? a : b;
                        const auto &h = side ? b : a;
                        quad( stripe( l, 0 ), stripe( h, 0 ), stripe( h, base ), stripe( l, base ), coating );
                        quad( stripe( l, base ), stripe( h, base ), stripe( h, top ), stripe( l, top ),
                              body.stripe );
                        quad( stripe( l, top ), stripe( h, top ), stripe( h, 1 ), stripe( l, 1 ), coating );
                        if( door ) {
                            for( int i = 0; i < 4; ++i ) {
                                beam( face[i], face[( i + 1 ) % 4], .024f, trim );
                            }
                            beam( mix( stripe( a, .93f ), stripe( b, .93f ), .15f ),
                                  mix( stripe( a, .93f ), stripe( b, .93f ), .38f ), .042f, trim );
                        }
                        continue;
                    }
                }
                if constexpr( !glass_only ) {
                    if( k == 2 && !glass && !r.boom && !r.nose && !r.windshield && !r.deck &&
                        ( door || ( c.body && !c.body_broken && !c.halfboard ) ) ) {
                        // Inner padded insert and a recessed pull move with
                        // the leaf. Offset in leaf space, before rotation.
                        const auto inset = [&]( float u, float t, float d ) {
                            auto p = mix( mix( a[2][side], a[3][side], t ),
                                          mix( b[2][side], b[3][side], t ), u );
                            p.z += side ? -d : d;
                            return move( p );
                        };
                        quad( inset( .06f, .06f, .033f ), inset( .94f, .06f, .033f ),
                              inset( .94f, .94f, .033f ), inset( .06f, .94f, .033f ), finish.lining );
                        for( float u : { .09f, .91f } ) {
                            beam( inset( u, .07f, .044f ), inset( u, .94f, .044f ), .034f, trim );
                        }
                        if( door ) {
                            beam( inset( .23f, .29f, .067f ), inset( .53f, .29f, .067f ), .044f, finish.metal );
                            beam( inset( .23f, .29f, .067f ), inset( .30f, .29f, .067f ), .048f, finish.accent );
                        }
                    }
                }
                panel( face, k == 0 ? lower : coating, glass, leaf );
            }
        }

        // Partition the crown by actual mount, including the curved front
        // glazing. Never span a broken pane or a removed roof panel.
        if constexpr( !glass_only ) {
            mask( !r.windshield && !r.boom && !r.nose );
        }
        // The sloped crown is narrower than the native mount grid.
        // Give flanking halfboards only the corner returns so the outer
        // pilots can also see directly ahead. Share seams in both passes.
        const bool corners = r.windshield && count >= 4 && edge.halfboard &&
                             body.cell( x, r.hi ).halfboard;
        const auto roof_edge = [&]( int edge_z ) {
            const float index = edge_z - r.lo;
            if( !corners || index == 0.f || index == count ) {
                return index / count;
            }
            return .045f + .91f * ( index - 1.f ) / ( count - 2.f );
        };
        for( int z = r.lo; z <= r.hi; ++z ) {
            const auto &c = body.cell( x, z );
            if( r.windshield && c.door_open ) {
                continue;
            }
            const auto *glass = r.windshield ? c.window_art : nullptr;
            const float l = roof_edge( z );
            // One clear pane per uninterrupted run, including the opaque
            // surround. No intermediate braces across the pilot's view.
            if( glass && !glass->broken ) {
                while( z < r.hi ) {
                    const auto &next = body.cell( x, z + 1 );
                    if( !next.window || next.window_broken || next.door_open ) {
                        break;
                    }
                    ++z;
                }
            }
            const float h = roof_edge( z + 1 );
            // The inner roof overhangs the side windows. Interior holes
            // still depend on that exact roof mount.
            const bool eave = ( z == r.lo || z == r.hi ) && !c.roof &&
                              ( c.window || c.door || c.body ) &&
                              body.cell( x, z == r.lo ? z + 1 : z - 1 ).roof &&
                              !body.cell( x, z == r.lo ? z + 1 : z - 1 ).broken_roof;
            if( !c.broken_roof && ( glass || c.roof || eave || r.ramp ||
                                    ( ( r.deck || r.nose || r.windshield || tail_skin ) &&
                                      c.body && !c.body_broken ) ) ) {
                panel( { at( a, 4, l ), at( a, 4, h ), at( b, 4, h ), at( b, 4, l ) },
                       worn_coating( paint, c.roof_art ), glass );
                if constexpr( !glass_only ) {
                    if( c.roof && !r.windshield && !r.nose && !r.boom && !r.deck ) {
                        auto left = mix( at( a, 4, l ), at( b, 4, l ), .10f );
                        auto right = mix( at( a, 4, h ), at( b, 4, h ), .10f );
                        left.y -= .032f;
                        right.y -= .032f;
                        beam( left, right, .044f, finish.lining );
                    }
                }
            }
        }
        if constexpr( !glass_only ) {
            mask( false );
            for( int dir : { -1, 1 } ) {
                const bool rear = dir < 0;
                if( body.rows.count( x + dir ) && !( rear && r.rear_doors ) ) {
                    continue;
                }
                const section &end = rear ? a : b;
                for( int z = r.lo; z <= r.hi; ++z ) {
                    const auto &c = body.cell( x, z );
                    const auto *door = rear && r.rear_doors ? c.door_art : nullptr;
                    const float l = ( z - r.lo ) / count, h = ( z + 1 - r.lo ) / count;
                    for( int k = 0; k < 4; ++k ) {
                        if( k > 0 && ( ( door && ( door->broken || door->open ) ) ||
                                       ( !door && !c.window && ( !c.body || c.body_broken ) ) ) ) {
                            continue;
                        }
                        panel( { at( end, k, rear ? h : l ), at( end, k + 1, rear ? h : l ),
                                 at( end, k + 1, rear ? l : h ), at( end, k, rear ? l : h ) },
                               k == 0 ? lower : paint, nullptr, door != nullptr );
                    }
                }
            }
        }
    }
}


// Outboard plates share corner coordinates even where the leading and
// trailing edges step inwards. Only exposed edges need a closing face.
template<typename Quad, typename Beam>
void emit_surfaces( const airframe &body, const Quad &quad, const Beam &beam, float phase )
{
    const auto &v = body.v;
    const auto &paint = body.paint;
    const color3 edge = shade_paint( paint, .62f );
    const color3 steel{ .19f, .22f, .235f };
    const color3 marking{ .94f, .63f, .105f };
    for( const auto &[pos, c] : body.profile.cells ) {
        const int x = pos.first, z = pos.second;
        if( !body.wing( x, z ) ) {
            continue;
        }
        const bool tail = x <= body.aft + 1 && body.rows.at( body.aft ).boom;
        const auto corner = [&]( int dx, int dz, float sign ) -> point3 {
            float lateral = z + dz * .5f;
            const auto adjacent = body.rows.find( x );
            if( adjacent != body.rows.end() && adjacent->second.contains( z + dz ) ) {
                // Bury the root inside the tapered side of the fuselage.
                lateral += dz * ( tail ? .32f : body.tilt ? .64f : .24f );
            }
            const float distance = std::abs( lateral - body.axis );
            const float h = tail ? 1.13f : body.tilt ? 1.37f : .92f;
            const float t = tail ? .065f : std::max( .055f, .14f - .008f * distance );
            return { x - v.pivot_x + dx * .5f, h + sign * t,
                     lateral - v.pivot_y };
        };
        const std::array<point3, 4> top{ corner( -1, -1, 1 ), corner( -1, 1, 1 ),
                                         corner( 1, 1, 1 ), corner( 1, -1, 1 ) };
        const std::array<point3, 4> low{ corner( -1, -1, -1 ), corner( -1, 1, -1 ),
                                         corner( 1, 1, -1 ), corner( 1, -1, -1 ) };
        if( !c.body_broken ) {
            quad( top[0], top[1], top[2], top[3], worn_coating( paint, c.body_art ) );
        }
        quad( low[3], low[2], low[1], low[0], edge );
        constexpr int dx[] = { -1, 0, 1, 0 }, dz[] = { 0, 1, 0, -1 };
        for( int i = 0; i < 4; ++i ) {
            if( !body.wing( x + dx[i], z + dz[i] ) ) {
                const int j = ( i + 1 ) % 4;
                quad( low[i], low[j], top[j], top[i], i == 2 ? paint : edge );
            }
        }
        if( tail && x < body.aft && c.body && !c.body_broken ) {
            // Split stabilizer on the two outboard rear mounts.
            const float xx = x - v.pivot_x, zz = z - v.pivot_y;
            for( const float d : { -.06f, .06f } ) {
                quad( {xx - .48f, 1.17f, zz + d}, {xx + .49f, 1.17f, zz + d},
                      {xx, 1.87f, zz + d}, {xx - .48f, 1.87f, zz + d}, paint );
            }
            beam( {xx - .43f, 1.19f, zz}, {xx - .43f, 1.86f, zz}, .12f, edge );
            beam( {xx - .44f, 1.86f, zz}, {xx, 1.86f, zz}, .12f, body.stripe );
            beam( {xx, 1.86f, zz}, {xx + .45f, 1.17f, zz}, .12f, edge );
        }
    }

    // Skids follow contiguous floor runs. Keep the struts on the cabin
    // rather than following the span of the wings or the tail plane.
    for( const auto &entry : body.rows ) {
        const int x = entry.first;
        const auto support = [&]( int ix ) {
            const auto it = body.rows.find( ix );
            if( it == body.rows.end() ) {
                return false;
            }
            const row &r = it->second;
            return !r.boom && !r.nose && !r.windshield && !r.rear_doors && r.lo < r.hi;
        };
        if( !support( x ) ) {
            continue;
        }
        const float xx = x - v.pivot_x;
        const bool first = !support( x - 1 ), last = !support( x + 1 );
        for( float sign : { -1.f, 1.f } ) {
            const float center = body.axis - v.pivot_y;
            const float z = center + sign * ( body.tilt ? 2.15f : body.rescue || ( body.military &&
                            !body.gunship ) ? 1.72f : ( std::floor( body.axis ) == body.axis ? 1.12f : 1.50f ) );
            beam( {xx - .5f, .055f, z}, {xx + .5f, .055f, z}, .095f, steel );
            if( last ) {
                beam( {xx + .48f, .055f, z}, {xx + .82f, .175f, z}, .093f, steel );
            }
            if( first || last || ( x - body.aft ) % 3 == 0 ) {
                beam( {xx, .055f, z}, {xx, .31f, z - sign * .45f}, .082f, steel );
            }
        }
    }
    if( body.rows.empty() ) {
        return;
    }
    const auto &tail = body.rows.begin()->second;
    if( !tail.boom || tail.ramp || body.wing( body.aft - 1, tail.lo - 1 ) ) {
        return;
    }
    const float x = body.aft - v.pivot_x;
    const float z = body.axis - v.pivot_y;
    // Sweep the fin back from the actual tail, below the main rotor disc.
    for( int side : { -1, 1 } ) {
        if( !body.tilt && side < 0 ) {
            continue;
        }
        const int column = body.tilt ? ( side < 0 ? tail.lo - 1 : tail.hi + 1 ) : tail.lo;
        const auto &c = body.cell( body.aft, column );
        if( !c.frame || c.broken_frame || !c.body || c.body_broken ) {
            continue;
        }
        const float fz = body.tilt ? float( column - v.pivot_y ) : z;
        const auto fin = [&]( float d ) {
            return glass_quad{ { {x - .45f, 1.13f, fz + d}, {x + .40f, 1.13f, fz + d},
                                 {x - .24f, 1.92f, fz + d}, {x - .61f, 1.92f, fz + d} } };
        };
        const auto l = fin( -.076f ), r = fin( .076f );
        quad( l[3], l[2], l[1], l[0], paint );
        quad( r[0], r[1], r[2], r[3], paint );
        for( int i = 0; i < 4; ++i ) {
            const int j = ( i + 1 ) % 4;
            quad( l[i], l[j], r[j], r[i], i == 2 ? body.stripe : edge );
        }
        if( !body.tilt && body.rotor && !body.rotor->broken &&
            body.wing( body.aft, tail.lo - 1 ) && body.wing( body.aft, tail.hi + 1 ) ) {
            const point3 hub{ x - .32f, 1.72f, z + .19f };
            beam( {hub.x, hub.y, z}, hub, .13f, steel );
            for( int i = 0; i < 4; ++i ) {
                const float angle = phase * 3.f + .74f + i * pi * .5f;
                const point3 tip{ hub.x + .37f * std::cos( angle ),
                                  hub.y + .37f * std::sin( angle ), hub.z };
                const auto band = mix( hub, tip, .83f );
                beam( hub, band, .075f, steel );
                beam( band, tip, .076f, marking );
            }
        }
    }
}

// Elliptical intake, recessed grille and exhaust collar. A broken engine
// leaves a low casing at its original mount.
template<typename Quad, typename Box>
void emit_turbine( const airframe &body, const part_view &p, const Quad &quad, const Box &box )
{
    const float x = p.mount_x - body.v.pivot_x, z = p.mount_y - body.v.pivot_y;
    const bool pod = body.wing( p.mount_x, p.mount_y );
    const float y = pod ? 1.48f : body.cell( p.mount_x, p.mount_y ).roof || body.gunship ?
                    1.64f : 1.18f;
    const color3 metal = shade_paint( body.paint, .73f );
    const color3 intake{ .064f, .082f, .089f };
    if( p.broken ) {
        box( x, z, .78f, .55f, y - .16f, y + .035f, metal );
        return;
    }
    const float len = pod ? .92f : .52f;
    const auto point = [&]( int i, float dx, float scale ) -> point3 {
        const float a = i * pi / 5.f;
        return { x + dx * len, y + std::cos( a ) * scale * .195f,
                 z + std::sin( a ) * scale * ( pod ? .53f : .36f ) };
    };
    for( int i = 0; i < 10; ++i ) {
        for( float dir : { -1.f, 1.f } ) {
            const int j = i + ( dir < 0 ? -1 : 1 );
            const point3 a = point( i, dir, .83f ), b = point( j, dir, .83f );
            const point3 c = point( i, dir, .66f ), d = point( j, dir, .66f );
            quad( point( i, 0, 1 ), point( j, 0, 1 ), b, a, dir > 0 ? body.paint : metal );
            quad( a, b, d, c, metal );
            quad( c, d, point( i, dir, 0 ), point( i, dir, 0 ), intake );
        }
    }
    for( int i = -2; i <= 2; ++i ) {
        box( x + len, z, .018f, ( pod ? .57f : .39f ) - std::abs( i ) * .04f,
             y + i * .043f, y + i * .043f + .011f, metal );
    }
}
} // namespace aircraft
