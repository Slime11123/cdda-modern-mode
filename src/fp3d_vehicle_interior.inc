// Local +X is forward and +Y is up. All details below use native mounts,
// the normal scene lighting, and the same rigid body as the outer shell.
namespace cabin
{
using interior::fitting;
using fp3d_models::pack;

struct finish {
    pack style;
    color3 lining;
    color3 metal;
    color3 accent;
    int ribs;
};

finish current_finish()
{
    const auto style = fp3d_models::current();
    switch( style ) {
        case pack::undead:
            return { style, { .32f, .31f, .28f }, { .57f, .56f, .49f }, { .81f, .56f, .25f }, 5 };
        case pack::altica:
            return { style, { .36f, .40f, .31f }, { .58f, .61f, .54f }, { .77f, .69f, .45f }, 4 };
        case pack::chibi:
            return { style, { .31f, .42f, .51f }, { .72f, .79f, .82f }, { .98f, .59f, .22f }, 2 };
        case pack::ultica:
        default:
            return { style, { .31f, .36f, .41f }, { .60f, .66f, .70f }, { .31f, .72f, .76f }, 3 };
    }
}

color3 textile( const part_view &p, const color3 &base )
{
    const color3 swatch = part_paint( &p, base );
    return worn_coating( { .55f * base[0] + .45f * swatch[0],
                           .55f * base[1] + .45f * swatch[1],
                           .55f * base[2] + .45f * swatch[2] }, &p );
}

template<typename Box, typename Beam>
void emit_bay( fitting kind, float x, float z, float top, const part_view &p,
               const finish &f, const color3 &paint, const Box &box, const Beam &beam )
{
    const bool wood = kind == fitting::wooden_box;
    const color3 liner = shade_paint( paint, .48f );
    const color3 lip = wood ? shade_paint( paint, 1.32f ) : f.metal;
    // Empty recessed well. Never derive the contents from the inventory or
    // draw the overhead sprite over the entire volume.
    box( x, z, .75f, .75f, .34f, .385f, liner );
    for( float s : { -1.f, 1.f } ) {
        box( x, z + s * .35f, .75f, .05f, .38f, top - .018f, paint );
        box( x + s * .35f, z, .05f, .65f, .38f, top - .018f, paint );
        if( !p.broken ) {
            box( x, z + s * .345f, .75f, .06f, top - .018f, top, lip );
            box( x + s * .345f, z, .06f, .63f, top - .018f, top, lip );
        }
    }
    if( p.broken ) {
        box( x, z - .35f, .46f, .05f, top - .018f, top, lip );
        return;
    }
    const bool chunky = f.style == pack::chibi;
    const int ribs = wood ? 5 : f.ribs;
    const float pitch = .62f / ribs;
    for( int i = 0; i < ribs; ++i ) {
        const float dz = pitch * ( i + .5f ) - .31f;
        box( x, z + dz, .635f, pitch - .014f, .384f, .403f,
             shade_paint( paint, i % 2 ? .94f : 1.08f ) );
    }
    for( float s : { -1.f, 1.f } ) {
        // Recess and grab bar on each short end.
        box( x + s * .319f, z, .014f, .235f, top - .094f, top - .036f, liner );
        box( x + s * .308f, z, .025f, .19f, top - .061f, top - .039f, lip );
        for( float t : { -1.f, 1.f } ) {
            box( x + s * .30f, z + t * .30f, .052f, .052f, .38f, top - .01f, lip );
        }
        if( wood || kind == fitting::trunk ) {
            box( x + s * .23f, z, .035f, .65f, .402f, .417f, lip );
        } else if( f.style == pack::altica ) {
            beam( { x - .29f, .423f, z - s * .29f }, { x + .29f, .423f, z + s * .29f },
                  .035f, f.accent );
        } else if( f.style == pack::undead || chunky ) {
            // Ratchet straps lie slack in the well, below the handles.
            const float dx = s * .204f;
            const float strap = chunky ? .084f : .044f;
            box( x + dx, z, strap, .65f, .402f, .416f, f.accent );
            for( float t : { -1.f, 1.f } ) {
                box( x + dx, z + t * .32f, strap, .024f, .403f, top - .026f, f.accent );
            }
            box( x + dx, z - .095f, strap + .034f, .09f, .416f, .444f, lip );
            box( x + dx, z - .095f, strap, .042f, .444f, .45f, liner );
        } else {
            // UltiCa's recessed guide rails with sliding tie-down cleats.
            box( x, z + s * .242f, .64f, .042f, .403f, .413f, lip );
            for( float t : { -1.f, 1.f } ) {
                box( x + t * .21f, z + s * .242f, .08f, .067f, .413f, .439f, f.accent );
            }
        }
    }
    if( f.style == pack::altica && !wood && kind == fitting::tray ) {
        box( x, z, .108f, .108f, .434f, .46f, lip );
        box( x, z, .061f, .061f, .459f, .466f, liner );
    }
}

template<typename Box, typename Beam>
void emit_fitting( const vehicle_view &v, const part_view &part, fitting kind,
                   const finish &f, const Box &box, const Beam &beam )
{
    const float x = part.mount_x - v.pivot_x;
    const float z = part.mount_y - v.pivot_y;
    const auto size = interior::dimensions( kind, part.id, part.broken );
    const bool timber = kind == fitting::planks || kind == fitting::wooden_box ||
                        part.id == "veh_table_wood";
    const color3 paint = textile( part, timber ? color3{ .55f, .36f, .19f } : f.lining );
    const color3 trim = shade_paint( paint, .46f );
    const color3 light = shade_paint( paint, 1.25f );
    const float top = size.top;
    if( kind == fitting::tray || kind == fitting::trunk || kind == fitting::wooden_box ) {
        emit_bay( kind, x, z, top, part, f, paint, box, beam );
        return;
    }
    if( kind == fitting::aisle || kind == fitting::planks || kind == fitting::hatch ) {
        box( x, z, size.width, size.depth, .34f, .36f, trim );
        if( part.broken ) {
            return;
        }
        if( kind == fitting::hatch ) {
            box( x, z, .88f, .76f, .36f, .372f, paint );
            for( float dz : { -.23f, .23f } ) {
                box( x - .43f, z + dz, .07f, .14f, .36f, top, f.metal );
            }
            box( x + .31f, z, .095f, .25f, .372f, .375f, trim );
            box( x + .31f, z, .036f, .21f, .375f, top, f.metal );
        } else {
            const int n = timber ? 5 : f.ribs;
            const float step = .705f / n;
            for( int i = 0; i < n; ++i ) {
                box( x, z + step * ( i + .5f ) - .3525f, .972f, step - .012f, .36f, .372f,
                     i % 2 ? paint : shade_paint( paint, .90f ) );
            }
            for( float dz : { -.39f, .39f } ) {
                box( x, z + dz, .986f, .051f, .36f, .375f, timber ? light : f.metal );
                box( x - .37f, z + dz, .125f, .041f, .375f, top, timber ? trim : f.accent );
            }
        }
        return;
    }

    if( kind == fitting::bed ) {
        box( x, z, .88f, .77f, .34f, .46f, trim );
        box( x, z, size.width, size.depth, .46f, part.broken ? top : .58f, f.metal );
        if( !part.broken ) {
            box( x + .14f, z, .66f, .81f, .58f, .623f, paint );
            box( x - .14f, z, .12f, .82f, .623f, .642f, light );
            box( x - .335f, z, .25f, .62f, .58f, top, { .82f, .81f, .73f } );
            for( float side : { -.38f, .38f } ) {
                box( x + .14f, z + side, .65f, .024f, .623f, .63f, f.accent );
            }
        }
        return;
    }

    // Orient cupboard doors, bench backs and sinks towards the aisle.
    const auto panel = panel_at( v, part );
    const auto local = [&]( float u, float d, float w, float depth, float low, float high,
    const color3 &c ) {
        box( x + ( panel.along_x ? u : panel.nx * d ), z + ( panel.along_x ? panel.nz * d : u ),
             panel.along_x ? w : depth, panel.along_x ? depth : w, low, high, c );
    };
    if( kind == fitting::bench ) {
        for( float u : { -.32f, .32f } ) {
            local( u, 0, .065f, .72f, .34f, .455f, trim );
        }
        local( 0, 0, .94f, .83f, .455f, part.broken ? top : cabin_seat_surface, f.metal );
        if( !part.broken ) {
            local( 0, .35f, .91f, .09f, .59f, top, paint );
            for( int i = -2; i <= 2; ++i ) {
                local( i * .16f, .295f, .042f, .02f, .63f, .90f, f.metal );
            }
        }
        return;
    }
    if( kind == fitting::locker ) {
        // The shell already supplies the outer skin. Keep the recessed door,
        // grab handle and vents wholly on the inside of the side wall.
        local( 0, .20f, size.width, .30f, .34f, top, trim );
        if( !part.broken ) {
            local( 0, .032f, .80f, .046f, .40f, top - .045f, paint );
            for( float u : { -.34f, .34f } ) {
                local( u, .003f, .026f, .016f, .45f, 1.13f, light );
            }
            for( int i = 0; i < f.ribs; ++i ) {
                local( 0, 0, .42f, .022f, .95f + i * .037f, .969f + i * .037f, trim );
            }
            local( .24f, 0, .10f, .045f, .66f, .88f, trim );
            local( .24f, -.026f, .038f, .038f, .7f, .85f, f.metal );
            local( -.18f, 0, .21f, .023f, .805f, .856f, f.accent );
        }
        return;
    }
    if( kind == fitting::table || kind == fitting::workbench ) {
        for( float u : { -.32f, .32f } ) {
            local( u, 0, .075f, .60f, .34f, top - .065f, timber ? trim : f.metal );
        }
        local( 0, 0, size.width, size.depth, top - .065f, top, paint );
        if( !part.broken && kind == fitting::workbench ) {
            local( 0, -.34f, .84f, .06f, .71f, .79f, trim );
            local( 0, -.37f, .26f, .04f, .735f, .76f, f.metal );
        }
        return;
    }
    const bool kitchen = kind == fitting::kitchen;
    const float counter = kitchen && !part.broken ? .94f : top;
    const float lid = kind == fitting::washer && !part.broken ? top - .02f : counter;
    local( 0, 0, .82f, .72f, .34f, counter - .054f, paint );
    local( 0, 0, .86f, .80f, counter - .054f, lid, f.metal );
    if( part.broken ) {
        return;
    }
    const int drawers = kitchen || kind == fitting::workshop ? 3 : 1;
    const float h = ( counter - .48f ) / drawers;
    for( int i = 0; i < drawers; ++i ) {
        const float y = counter - .07f - i * h;
        local( 0, -.367f, .76f, .03f, y - h + .012f, y, light );
        local( 0, -.39f, .28f, .035f, y - .074f, y - .038f, trim );
    }
    if( kitchen ) {
        local( -.14f, 0, .44f, .47f, counter, .949f, trim );
        local( -.14f, 0, .36f, .39f, .949f, .952f, paint );
        local( -.14f, .27f, .045f, .05f, counter, top, f.metal );
        local( -.14f, .18f, .045f, .19f, top - .031f, top, f.metal );
        for( int i = 0; i < 4; ++i ) {
            local( .15f + i * .07f, 0, .03f, .47f, counter, .954f, light );
        }
    } else if( kind == fitting::washer ) {
        local( 0, 0, .64f, .57f, counter - .02f, counter - .008f, trim );
        local( 0, 0, .55f, .48f, counter - .008f, counter, paint );
    } else {
        local( .25f, -.395f, .10f, .016f, counter - .144f, counter - .095f, f.accent );
    }
}

template<typename Box, typename Beam>
void emit_controls( float x, float z, bool flying, bool broken, const finish &f,
                    const Box &box, const Beam &beam )
{
    const color3 grip{ .095f, .11f, .12f };
    if( flying ) {
        // Cyclic, left-hand collective and anti-torque pedals. Short grips
        // stay below the pilot's forward sight line at every yaw.
        box( x + .42f, z, .13f, .15f, .345f, .44f, grip );
        if( broken ) {
            return;
        }
        beam( { x + .42f, .43f, z }, { x + .32f, .73f, z }, .035f, f.metal );
        box( x + .32f, z, .062f, .055f, .716f, .845f, grip );
        box( x + .325f, z, .072f, .09f, .814f, .861f, grip );
        box( x + .325f, z + .018f, .036f, .026f, .861f, .873f, f.accent );
        box( x - .07f, z - .345f, .25f, .082f, .35f, .525f, grip );
        beam( { x - .06f, .51f, z - .345f }, { x + .15f, .68f, z - .345f }, .03f, f.metal );
        box( x + .205f, z - .345f, .15f, .055f, .66f, .718f, grip );
        for( float s : { -.14f, .14f } ) {
            beam( { x + .61f, .36f, z + s }, { x + .53f, .49f, z + s }, .034f, f.metal );
            box( x + .53f, z + s, .072f, .15f, .47f, .513f, grip );
        }
    } else {
        // Rail master controller and brake stand.
        box( x + .48f, z, .24f, .52f, .345f, broken ? .49f : .707f, f.lining );
        if( broken ) {
            return;
        }
        for( float dz : { -.16f, .16f } ) {
            box( x + .48f, z + dz, .21f, .061f, .707f, .72f, grip );
            beam( { x + .44f, .715f, z + dz }, { x + .36f, .83f, z + dz }, .036f, f.metal );
            box( x + .36f, z + dz, .067f, .135f, .811f, .874f, dz < 0 ? grip : f.accent );
        }
    }
}

template<typename Box>
void emit_console( float x, float z, const finish &f, bool flight, const Box &box )
{
    const color3 rubber{ .085f, .096f, .107f };
    box( x + .068f, z, .13f, .59f, .34f, .689f, rubber );
    box( x, z, .25f, .70f, .66f, .773f, f.lining );
    box( x - .14f, z, .06f, .65f, .705f, .776f, rubber );
    for( int i = 0; i < f.ribs + 1; ++i ) {
        const float dz = -.155f + i * .31f / f.ribs;
        box( x - .178f, z + dz, .02f, .039f, .724f, .752f,
             i == 0 ? f.accent : f.metal );
    }
    if( flight ) {
        // Two vertical instrument bezels flank the working speed dial.
        for( float s : { -1.f, 1.f } ) {
            box( x - .174f, z + s * .28f, .045f, .124f, .779f, .953f, rubber );
            box( x - .20f, z + s * .28f, .012f, .105f, .80f, .934f, f.lining );
            for( int k = 0; k < 3; ++k ) {
                box( x - .21f, z + s * ( .25f + k * .03f ), .011f, .014f, .815f,
                     .861f + k * .024f, k == 1 ? f.accent : f.metal );
            }
        }
    }
}
} // namespace cabin
