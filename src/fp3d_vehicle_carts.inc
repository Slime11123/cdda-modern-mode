// Included by the vehicle renderer. Positions are relative to native part mounts.
bool has_cart_part( const vehicle_view &v, std::string_view id )
{
    return std::any_of( v.parts.begin(), v.parts.end(), [&]( const part_view &part ) {
        return part.id == id;
    } );
}

bool is_caster_set( const part_view &part )
{
    return part.id == "wheel_caster" || part.id == "wheel_caster_large" || part.id == "wheel_10";
}

bool uses_compact_cart_parts( const vehicle_view &v )
{
    if( v.parts.empty() ) {
        return false;
    }
    const auto &anchor = v.parts.front();
    return std::all_of( v.parts.begin(), v.parts.end(), [&]( const part_view &part ) {
        return part.mount_y == anchor.mount_y && std::abs( part.mount_x - anchor.mount_x ) <= 1 &&
               part.kind != role::roof && part.kind != role::door && part.kind != role::window;
    } ) && std::any_of( v.parts.begin(), v.parts.end(), []( const part_view &part ) {
        return is_caster_set( part ) || part.id == "wheel_barrow" || part.id == "wheel_wheelchair" ||
               part.id == "wheel_skateboard" || part.id == "frame_wood_deck" ||
               part.id == "wheel_mount_skateboard" || part.variant == "swivel_chair_front" ||
               part.id == "folding_seat" || part.id == "crane_small" || part.id == "cart_handle" ||
               part.id == "bed" || part.id == "metal_tray" || part.id == "chest_minifreezer" ||
               part.id == "big_portable_fridge" || ( part.id == "box" && part.variant == "wheelbarrow" ) ||
               ( part.id == "basketsm" && part.variant == "wheelchair" ) ||
               ( part.id == "basketlg" && part.variant == "cart" );
    } );
}

template<typename Beam, typename Box, typename Quad>
bool emit_compact_cart_part( const vehicle_view &v, const part_view &part, const Beam &beam,
                             const Box &box, const Quad &quad )
{
    const float x = part.mount_x - v.pivot_x;
    const float z = part.mount_y - v.pivot_y;
    const float condition = part.broken ? .62f : .65f + .35f * std::clamp( part.health, 0.f, 1.f );
    const color3 steel = shade_paint( { .52f, .54f, .55f }, condition );
    const color3 rubber{ .16f, .16f, .17f };
    const color3 paint = part_paint( &part, steel );
    const auto bar = [&]( float x0, float y0, float z0, float x1, float y1, float z1,
                          float width, const color3 &color ) {
        beam( { x + x0, y0, z + z0 }, { x + x1, y1, z + z1 }, width, color );
    };
    const bool bed = has_cart_part( v, "bed" );
    const bool crane = has_cart_part( v, "crane_small" );
    const bool barrow = has_cart_part( v, "wheel_barrow" ) ||
                        std::any_of( v.parts.begin(), v.parts.end(), []( const part_view &p ) {
        return p.id == "box" && p.variant == "wheelbarrow";
    } );
    const bool wheelchair = has_cart_part( v, "wheel_wheelchair" ) || has_cart_part( v, "folding_seat" );
    if( part.id == "frame_wood_deck" ) {
        box( x, z, part.broken ? .42f : .89f, .28f, .133f, .165f, paint );
        if( !part.broken ) {
            for( const float side : { -1.f, 1.f } ) {
                bar( side * .41f, .15f, 0, side * .51f, .19f, 0, .030f, paint );
                box( x + side * .48f, z, .092f, .25f, .158f, .192f, paint );
            }
            box( x, z, .82f, .268f, .164f, .171f, rubber );
        }
    } else if( part.id == "wheel_mount_skateboard" ) {
        for( const float dx : { -.31f, .31f } ) {
            box( x + dx, z, .078f, .19f, .062f, .139f, steel );
        }
    } else if( part.id == "cart_handle" ) {
        // The handle has its own native mount. Reach the adjoining frame rail
        // when installed in front of or behind a compact cart.
        const bool ahead = cycle_frame_at( v, part.mount_x + 1, part.mount_y );
        const bool behind = cycle_frame_at( v, part.mount_x - 1, part.mount_y );
        const float facing = behind && !ahead ? -1.f : 1.f;
        const float foot = ahead || behind ? .65f : .32f;
        for( const float dz : { -.27f, .27f } ) {
            bar( facing * foot, .245f, dz, facing * .04f, part.broken ? .40f : .97f, dz,
                 .036f, steel );
        }
        if( !part.broken ) {
            bar( facing * .04f, .97f, -.29f, facing * .04f, .97f, .29f, .055f, paint );
        }
    } else if( part.kind == role::frame ) {
        if( part.broken ) {
            bar( -.35f, .20f, -.21f, .25f, .26f, .13f, .046f, paint );
            return true;
        }
        const float y = barrow ? .37f : wheelchair ? .36f : .245f;
        const float side = wheelchair ? .23f : barrow ? .23f : .27f;
        for( float dz : { -side, side } ) {
            if( part.id == "frame_handle" ) {
                bar( crane ? .36f : .27f, y, dz, -.54f, barrow ? .59f : .75f, dz, .045f, paint );
                bar( -.42f, barrow ? .55f : .69f, dz, -.57f, barrow ? .60f : .78f, dz, .056f, rubber );
                if( barrow ) {
                    bar( -.24f, y, dz, -.29f, .05f, dz, .035f, steel );
                }
            } else {
                bar( bed ? -.50f : -.38f, y, dz, bed ? .50f : .38f, y, dz, .055f, paint );
                if( wheelchair ) {
                    bar( -.30f, y, dz, -.32f, .89f, dz, .045f, paint );
                    bar( -.31f, .88f, dz, -.49f, .88f, dz, .049f, rubber );
                    bar( .13f, .47f, dz, .31f, .13f, dz, .038f, steel );
                    box( x + .37f, z + dz, .20f, .15f, .10f, .14f, rubber );
                    bar( -.24f, .64f, dz, .12f, .64f, dz, .055f, rubber );
                    bar( .12f, .64f, dz, .12f, y, dz, .032f, steel );
                }
            }
        }
        bar( 0, y, -side, 0, y, side, .05f, steel );
    } else if( part.id == "basketlg" || part.id == "basketsm" ) {
        const bool large = part.id == "basketlg";
        const float cx = wheelchair ? -.37f : large ? .055f : -.25f;
        const float length = large ? .45f : .20f;
        const float width = large ? .31f : .20f;
        const float bottom = large ? .49f : wheelchair ? .31f : .27f;
        const float top = bottom + ( part.broken ? .09f : large ? .39f : .22f );
        // Tapered wire basket. Open sides and floor let the load and frame show through.
        for( const float side : { -1.f, 1.f } ) {
            bar( cx - length, top, side * width, cx + length, top, side * width, .035f, steel );
            bar( cx + side * length, top, -width, cx + side * length, top, width, .035f, steel );
            bar( cx - length * .83f, bottom, side * width * .83f,
                 cx + length * .83f, bottom, side * width * .83f, .022f, steel );
            for( int i = -3; i <= 3; ++i ) {
                const float t = i / 3.f;
                bar( cx + t * length * .83f, bottom, side * width * .83f,
                     cx + t * length, top, side * width, .016f, steel );
                bar( cx + side * length * .83f, bottom, t * width * .83f,
                     cx + side * length, top, t * width, .016f, steel );
                if( side < 0 ) {
                    bar( cx + t * length * .83f, bottom, -.83f * width,
                         cx + t * length * .83f, bottom, .83f * width, .015f, steel );
                }
            }
            if( large ) {
                bar( cx + side * .25f, .23f, 0, cx + side * .25f, bottom, 0, .065f, steel );
            }
            bar( cx - length * .92f, ( bottom + top ) / 2, side * width * .92f,
                 cx + length * .92f, ( bottom + top ) / 2, side * width * .92f, .018f, steel );
        }
        if( large && !part.broken ) {
            const color3 grip = part_paint( &part, rubber );
            bar( cx - length, top, -.22f, cx - length, top, .22f, .043f, grip );
        }
    } else if( part.id == "box" && part.variant == "wheelbarrow" ) {
        const float top = part.broken ? .50f : .68f;
        box( x + .06f, z, .62f, .46f, .37f, .43f, paint );
        const std::array<point3, 4> lip{ {
                { x - .36f, top, z - .32f }, { x + .49f, top, z - .32f },
                { x + .49f, top, z + .32f }, { x - .36f, top, z + .32f }
            } };
        const std::array<point3, 4> base{ {
                { x - .25f, .42f, z - .23f }, { x + .37f, .42f, z - .23f },
                { x + .37f, .42f, z + .23f }, { x - .25f, .42f, z + .23f }
            } };
        constexpr std::array<float, 4> corner_x{ 1, -1, -1, 1 };
        constexpr std::array<float, 4> corner_z{ 1, 1, -1, -1 };
        const auto inset = [&]( const point3 &p, std::size_t i ) {
            return point3{ p.x + .012f * corner_x[i], p.y, p.z + .012f * corner_z[i] };
        };
        for( std::size_t i = 0; i < lip.size(); ++i ) {
            const std::size_t j = ( i + 1 ) % lip.size();
            quad( base[i], lip[i], lip[j], base[j], paint );
            quad( inset( base[j], j ), inset( lip[j], j ), inset( lip[i], i ), inset( base[i], i ),
                  shade_paint( paint, .85f ) );
            beam( lip[i], lip[j], .030f, paint );
        }
    } else if( part.id == "folding_seat" || part.variant == "swivel_chair_front" ) {
        const bool swivel = part.id != "folding_seat";
        if( swivel ) {
            box( x, z, .093f, .093f, .23f, .60f, steel );
        }
        const float y = swivel ? .59f : .49f;
        const color3 cloth = part_paint( &part, rubber );
        box( x, z, .46f, .44f, y - .045f, y, cloth );
        if( !part.broken ) {
            box( x - .23f, z, .065f, .43f, y, y + .34f, cloth );
        }
    } else if( part.id == "hand_rims" ) {
        if( !part.broken ) {
            for( const float dz : { -.386f, .386f } ) {
                for( int i = 0; i < 24; ++i ) {
                    const float a = i * ( 2 * pi / 24 );
                    const float b = ( i + 1 ) * ( 2 * pi / 24 );
                    bar( -.16f + .265f * std::cos( a ), .342f + .265f * std::sin( a ), dz,
                         -.16f + .265f * std::cos( b ), .342f + .265f * std::sin( b ), dz, .020f, steel );
                }
                box( x - .16f, z + dz * .95f, .063f, .10f, .32f, .36f, steel );
            }
        }
    } else if( part.id == "bed" ) {
        for( const float dz : { -.28f, .28f } ) {
            bar( -.34f, .25f, dz, .34f, .65f, dz, .038f, steel );
            bar( .34f, .25f, dz, -.34f, .65f, dz, .038f, steel );
        }
        box( x, z, 1.f, .62f, .62f, .67f, steel );
        box( x, z, .995f, .60f, .67f, part.broken ? .72f : .80f, paint );
        if( !part.broken && !std::any_of( v.parts.begin(), v.parts.end(), [&]( const part_view &p ) {
            return p.id == "bed" && p.mount_x == part.mount_x - 1;
        } ) ) {
            box( x - .47f, z, .062f, .65f, .66f, .96f, steel );
        }
    } else if( part.id == "crane_small" ) {
        const bool jack = has_cart_part( v, "frame_handle" );
        const float y = part.broken ? .51f : jack ? .78f : 1.17f;
        bar( -.30f, .25f, 0, -.26f, y, 0, .101f, paint );
        bar( -.26f, y, 0, .43f, y + .12f, 0, .074f, paint );
        bar( -.27f, .44f, 0, .11f, y + .053f, 0, .056f, steel );
        if( !part.broken ) {
            bar( .43f, y + .12f, 0, .43f, y - .11f, 0, .023f, steel );
            bar( .43f, y - .11f, 0, .48f, y - .085f, 0, .026f, steel );
        }
    } else if( part.id == "metal_tray" || part.id == "trunk" ) {
        const bool tray = part.id == "metal_tray";
        const float y = part.broken ? .43f : tray ? .84f : .29f;
        for( const float dx : { -.33f, .33f } ) {
            for( const float dz : { -.25f, .25f } ) {
                bar( dx, .23f, dz, dx, tray ? y : .89f, dz, .038f, steel );
            }
            if( !tray ) {
                bar( dx, .89f, -.25f, dx, .89f, .25f, .043f, steel );
            }
        }
        box( x, z, .77f, .58f, y, y + .05f, paint );
        if( tray ) {
            box( x, z, .73f, .54f, .33f, .37f, steel );
            for( const float dz : { -.28f, .28f } ) {
                box( x, z + dz, .77f, .025f, y + .05f, y + .09f, steel );
            }
        }
    } else if( part.id == "chest_minifreezer" || part.id == "big_portable_fridge" ||
               part.id == "tank_small" || part.id == "veh_tools_workshop" ) {
        const bool freezer = part.id == "chest_minifreezer" || part.id == "big_portable_fridge";
        const bool tank = part.id == "tank_small";
        const float y = part.broken ? .54f : freezer ? .98f : .71f;
        box( x, z, .74f, .57f, .265f, y, paint );
        if( freezer ) {
            if( part.open && !part.broken ) {
                box( x - .35f, z, .075f, .60f, y, y + .49f, steel );
            } else {
                box( x, z, .79f, .60f, y, y + .058f, steel );
            }
        } else if( tank ) {
            box( x + .14f, z, .12f, .12f, y, y + .048f, steel );
        } else {
            box( x + .08f, z, .23f, .34f, y, y + .08f, steel );
        }
    } else if( part.id == "water_faucet" ) {
        bar( .33f, .60f, 0, .45f, .60f, 0, .052f, steel );
        bar( .45f, .60f, 0, .45f, .53f, 0, .040f, steel );
    } else if( part.id == "wheel_mount_light" ) {
        if( !part.broken ) {
            const float axle = wheelchair ? -.16f : .29f;
            bar( axle, wheelchair ? .34f : .19f, wheelchair ? -.36f : -.16f,
                 axle, wheelchair ? .34f : .19f, wheelchair ? .36f : .16f, .046f, steel );
        }
    } else if( part.id == "small_storage_battery" || part.id == "controls_electronic" ||
               part.id == "veh_tools_kitchen" ) {
        if( part.id == "small_storage_battery" ) {
            box( x - .22f, z, .27f, .29f, .235f, .35f, rubber );
        } else if( part.id == "controls_electronic" ) {
            box( x - .29f, z, .12f, .28f, .73f, .81f, rubber );
        } else {
            box( x, z, .72f, .58f, .245f, .80f, paint );
            box( x, z, .71f, .57f, .80f, .85f, steel );
            for( const float dz : { -.15f, .15f } ) {
                box( x, z + dz, .26f, .20f, .85f, .875f, rubber );
            }
        }
    } else {
        return false;
    }
    return true;
}

template<typename Wheel, typename SpokedWheel, typename Beam>
unsigned emit_compact_cart_wheels( const vehicle_view &v, const part_view &part,
                                  const Wheel &wheel, const SpokedWheel &spoked, const Beam &beam )
{
    const float x = part.mount_x - v.pivot_x;
    const float z = part.mount_y - v.pivot_y;
    if( part.id == "wheel_wheelchair" ) {
        for( const float dz : { -.335f, .335f } ) {
            spoked( x - .16f, z + dz, .33f, .026f, part.broken );
        }
        return 2;
    }
    if( part.id == "wheel_barrow" ) {
        wheel( x + .29f, z, part.broken, .55f );
        return 1;
    }
    const bool deck = part.id == "wheel_skateboard";
    if( !deck && !is_caster_set( part ) ) {
        return 0;
    }
    const float scale = deck ? .20f : part.id == "wheel_caster" ? .25f :
                        part.id == "wheel_caster_large" ? .32f : .36f;
    for( const float dx : { -.31f, .31f } ) {
        for( const float dz : { -1.f, 1.f } ) {
            const float wz = z + dz * ( deck ? .148f : .275f );
            wheel( x + dx, wz, part.broken, scale );
            if( !deck && !part.broken ) {
                beam( { x + dx, .088f, wz + dz * .043f }, { x + dx, .25f, wz },
                      .045f, { .48f, .50f, .52f } );
            }
        }
    }
    return 4;
}

bool uses_open_utility_cart_parts( const vehicle_view &v )
{
    if( v.parts.empty() ) {
        return false;
    }
    const auto [left, right] = std::minmax_element( v.parts.begin(), v.parts.end(),
    []( const part_view &a, const part_view &b ) {
        return a.mount_y < b.mount_y;
    } );
    const auto [rear, front] = std::minmax_element( v.parts.begin(), v.parts.end(),
    []( const part_view &a, const part_view &b ) {
        return a.mount_x < b.mount_x;
    } );
    return right->mount_y - left->mount_y == 1 && front->mount_x - rear->mount_x <= 2 &&
           std::any_of( v.parts.begin(), v.parts.end(), []( const part_view &p ) {
        return p.kind == role::frame && ( p.variant == "vertical_left" || p.variant == "vertical_right" ||
                                         p.variant == "vertical_T_left" || p.variant == "vertical_T_right" );
    } ) &&
    std::count_if( v.parts.begin(), v.parts.end(), []( const part_view &p ) {
        return p.kind == role::frame &&
               ( p.variant == "nw" || p.variant == "ne" || p.variant == "sw" || p.variant == "se" );
    } ) >= 2 &&
    std::none_of( v.parts.begin(), v.parts.end(), []( const part_view &p ) {
        return p.kind == role::door || p.kind == role::window ||
               ( p.kind == role::wheel && p.id != "wheel_small" );
    } );
}

template<typename Beam, typename Box>
bool emit_open_utility_cart_part( const vehicle_view &v, const part_view &part,
                                  const Beam &beam, const Box &box )
{
    const float x = part.mount_x - v.pivot_x;
    const float z = part.mount_y - v.pivot_y;
    const float condition = part.broken ? .57f : .65f + .35f * std::clamp( part.health, 0.f, 1.f );
    const color3 steel = shade_paint( { .48f, .50f, .52f }, condition );
    const color3 rubber{ .17f, .17f, .17f };
    const color3 paint = part_paint( &part, steel );
    const bool left = std::any_of( v.parts.begin(), v.parts.end(), [&]( const part_view &p ) {
        return p.mount_y > part.mount_y;
    } );
    if( part.kind == role::frame ) {
        const bool wheel_mount = std::any_of( v.parts.begin(), v.parts.end(), [&]( const part_view &p ) {
            return p.kind == role::wheel && p.mount_x == part.mount_x && p.mount_y == part.mount_y;
        } );
        const float inset = wheel_mount ? .081f : 0.f;
        const float sign = left ? -1.f : 1.f;
        box( x, z - sign * inset, 1.f, part.broken ? .13f : 1.f - 2 * inset,
             .24f, .32f, paint );
        if( !part.broken ) {
            // Folded flange and two shallow stiffening ribs per deck plate.
            box( x, z + sign * ( .47f - 2 * inset ), 1.f, .06f, .23f, .355f, steel );
            for( const float dx : { -.25f, .25f } ) {
                box( x + dx, z - sign * inset, .047f, .82f - 2 * inset, .32f, .334f, steel );
            }
        }
    } else if( part.kind == role::roof ) {
        const float side = left ? -.44f : .44f;
        const bool supported = cycle_frame_at( v, part.mount_x, part.mount_y );
        if( supported ) {
            for( const float dx : { -.44f, .44f } ) {
                beam( { x + dx, .32f, z + side }, { x + dx, part.broken ? .69f : 1.43f, z + side },
                      .044f, steel );
            }
        }
        if( !part.broken ) {
            box( x, z, .998f, .998f, 1.42f, 1.49f, paint );
        }
    } else if( part.id == "halfboard" ) {
        box( x, z + ( left ? .08f : -.08f ), .97f, .81f, .32f, part.broken ? .45f : .61f, paint );
    } else if( part.kind == role::seat ) {
        const color3 upholstery = part_paint( &part, rubber );
        box( x - .04f, z, .61f, .78f, .32f, .59f, paint );
        box( x - .04f, z, .66f, .79f, .59f, .67f, upholstery );
        if( !part.broken ) {
            box( x - .33f, z, .12f, .77f, .64f, 1.03f, upholstery );
        }
    } else if( part.id == "controls" ) {
        beam( { x + .46f, .31f, z }, { x + .30f, .96f, z }, .054f, steel );
        box( x + .31f, z, .16f, .24f, .90f, .99f, rubber );
    } else if( part.id == "wheel_mount_light" || part.id == "wheel_mount_light_steerable" ) {
        box( x, z, .16f, .96f, .22f, .32f, steel );
    } else if( part.kind == role::engine || part.id == "storage_battery" ) {
        box( x - .19f, z, .34f, .49f, .13f, .26f, steel );
    } else if( part.id == "livestock_stall" || part.id == "animal_compartment" ) {
        const float top = part.broken ? .50f : .98f;
        const bool solid = part.id == "animal_compartment";
        box( x, z, .975f, .97f, .33f, .40f, paint );
        for( const float side : { -.46f, .46f } ) {
            box( x + side, z, .045f, .97f, solid ? .39f : top - .05f, top, paint );
            box( x, z + side, .97f, .045f, solid ? .39f : top - .05f, top, paint );
            for( const float dx : { -.46f, .46f } ) {
                beam( { x + dx, .38f, z + side }, { x + dx, top, z + side }, .046f, steel );
            }
        }
    } else {
        return false;
    }
    return true;
}
