// Object IDs and kind values are semantic (shared by placement, picking and networking).
// Native geometry does not call the UndeadPeople parts, terrain kit or UV catalog.
// Coordinates are in map squares, with local +Z at the front.
namespace
{
std::optional<kind> native_extra( const std::string &id )
{
    static const std::unordered_map<std::string, kind> extra{
        { "f_30gal_firebarrel_fd_fire", kind::udp_firebarrel },
        { "f_55gal_firebarrel_fd_fire", kind::udp_firebarrel },
        { "f_alembic", kind::udp_distiller }, { "f_gas_pump", kind::prop_fuel },
        { "f_glow_boulder", kind::udp_boulder_medium }, { "f_hanging_meathook", kind::udp_shackle },
        { "f_intermodal_crate_open", kind::open_crate }, { "f_magic_bench", kind::workbench },
        { "f_magic_circle", kind::udp_mat }, { "f_magiclysm_translocator_gate", kind::prop_resin_arch },
        { "f_screenmirror", kind::udp_mirror }, { "f_sealed_intermodal_crate", kind::crate },
        { "f_small_satelitte_dish", kind::udp_dish }, { "f_smoking_rack_active", kind::rack },
        { "f_water_pump", kind::prop_manual_pump },
        { "f_bullettrailer_bed_foot", kind::bed }, { "f_bullettrailer_bed_head", kind::bed },
        { "f_bullettrailer_cabinet", kind::cabinet }, { "f_bullettrailer_desk", kind::desk },
        { "f_bullettrailer_minisofa", kind::sofa }, { "f_bullettrailer_sink", kind::sink },
        { "f_bullettrailer_sign_danabakery", kind::signpost },
        { "f_bullettrailer_table_bottom", kind::table }, { "f_bullettrailer_table_middle", kind::table },
        { "f_bullettrailer_table_top", kind::table },
        { "f_cryo_pod", kind::udp_alien_pod }, { "f_genetech_mannequin", kind::udp_mannequin },
        { "f_elemental_altar", kind::prop_pedestal }, { "f_golden_monolith", kind::gap_obelisk },
        { "f_broken_golden_monolith", kind::prop_ruinedwall },
        { "f_landing_hydraulic", kind::prop_press }, { "f_landing_skid", kind::prop_buffer },
        { "f_huge_mana_crystal", kind::prop_crystal }, { "f_orrery", kind::udp_gazing_ball },
        { "f_homullus_translocator_location", kind::prop_hatch },
        { "f_ierde_translocator_location", kind::prop_hatch },
        { "f_sylph_translocator_location", kind::prop_hatch }
    };
    const auto found = extra.find( id );
    return found == extra.end() ? std::nullopt : std::optional<kind>( found->second );
}

bool native_has_front( kind k )
{
    return k >= kind::udp_alien && k <= kind::udp_clothing_rail && k != kind::udp_mat &&
           k != kind::udp_pile && k != kind::udp_stack && k != kind::udp_rubble;
}

using pieces = std::vector<part>;
pieces native_geometry( kind k )
{
    pieces out;
    const auto box = [&]( float x, float z, float w, float d, float y, float top ) -> part & {
        out.push_back( { x, z, w, d, y, top } );
        return out.back();
    };
    const auto drum = [&]( float x, float z, float w, float d, float y, float top ) -> part & {
        auto &p = box( x, z, w, d, y, top );
        p.round = true;
        return p;
    };
    const auto legs = [&]( float x, float z, float size, float h ) {
        for( float a : { -x, x } ) {
            for( float b : { -z, z } ) { box( a, b, size, size, 0, h ); }
        }
    };
    const auto rim = [&]( float w, float d, float y, float top, float t ) {
        for( float s : { -1.f, 1.f } ) {
            box( 0, s * ( d - t ) / 2, w, t, y, top );
            box( s * ( w - t ) / 2, 0, t, d - 2 * t, y, top );
        }
    };
    const auto panel = [&]( float w, float d, float h, int drawers ) {
        box( 0, 0, w, d, .07f, h );
        box( 0, 0, w * .91f, d * .91f, 0, .07f );
        const float step = ( h - .11f ) / drawers;
        for( int i = 0; i < drawers; ++i ) {
            const float y = .08f + i * step;
            box( 0, d / 2, w - .06f, .05f, y, y + step - .018f );
            // The fan and keypad are a single painted panel without a drawer pull.
            if( k != kind::udp_air_conditioner ) {
                box( 0, d / 2 + .043f, w * .33f, .038f, y + .72f * step, y + .72f * step + .03f );
            }
        }
    };
    switch( k ) {
        case kind::gap_pot:
            // Flared ceramic wall, rolled lip and inset soil. Slot 2 anchors the stem.
            drum( 0, 0, .30f, .30f, .018f, .34f );
            drum( 0, 0, .46f, .46f, .32f, .39f ).hollow = true;
            drum( 0, 0, .38f, .38f, .327f, .365f );
            drum( 0, 0, .32f, .32f, 0, .035f );
            break;
        case kind::planter:
            box( 0, 0, .89f, .79f, .03f, .11f );
            box( 0, 0, .80f, .70f, .11f, .39f );
            for( float y : { .10f, .205f, .31f } ) { rim( .92f, .82f, y, y + .102f, .065f ); }
            legs( .43f, .38f, .09f, .43f );
            rim( .97f, .87f, .412f, .455f, .085f );
            break;
        case kind::table: case kind::coffee_table: case kind::tourist_table: case kind::desk:
        case kind::workbench: case kind::pool_table: case kind::table_saw:
        case kind::udp_table: case kind::udp_metal_table: case kind::udp_weight_bench:
        case kind::udp_styling_station: case kind::udp_roulette: case kind::udp_pinball: {
            const float h = k == kind::coffee_table || k == kind::udp_weight_bench ? .45f :
                            k == kind::tourist_table ? .70f : k == kind::pool_table || k == kind::table_saw ?
                            .83f : k == kind::workbench ? .89f : .78f;
            const float d = k == kind::coffee_table ? .55f : k == kind::udp_weight_bench ? .37f :
                            k == kind::table ? .95f : .74f;
            box( 0, 0, .98f, d, h - .075f, h );
            legs( .415f, d / 2 - .075f, .085f, h - .075f );
            if( k != kind::table && k != kind::coffee_table ) {
                rim( .90f, d - .08f, h - .16f, h - .075f, .04f );
            }
            if( k == kind::desk || k == kind::workbench ) {
                box( -.27f, 0, .36f, d - .09f, .1f, h - .14f );
                for( float y : { .12f, .29f, .46f } ) { box( -.27f, d / 2, .33f, .04f, y, y + .155f ); }
            } else if( k == kind::pool_table ) {
                rim( .99f, d, h, h + .052f, .065f );
            } else if( k == kind::table_saw ) {
                drum( 0, 0, .32f, .025f, h - .15f, h + .17f ).horizontal = true;
            }
            break;
        }
        case kind::stool:
            drum( 0, 0, .59f, .59f, .46f, .53f );
            drum( 0, 0, .09f, .09f, .055f, .46f );
            drum( 0, 0, .45f, .45f, 0, .055f );
            break;
        case kind::chair: case kind::udp_chair: case kind::camp_chair:
        case kind::bench: case kind::park_bench: case kind::prop_medical_chair: {
            const bool wide = k == kind::bench || k == kind::park_bench;
            const float w = wide ? 1.f : .55f;
            const float h = wide ? .47f : k == kind::camp_chair ? .40f : k == kind::stool ? .53f : .48f;
            box( 0, 0, w, .49f, h - .07f, h );
            legs( w / 2 - .055f, .19f, .068f, h - .07f );
            if( k != kind::stool && k != kind::bench ) {
                for( float s : { -1.f, 1.f } ) { box( s * ( w / 2 - .055f ), -.21f, .068f, .06f, h, 1.f ); }
                box( 0, -.21f, w, .067f, h, .74f );
                for( float y : { .77f, .91f } ) { box( 0, -.21f, w, .067f, y, y + .116f ); }
            }
            break;
        }
        case kind::prop_cushion:
            drum( 0, 0, .86f, .84f, 0, .46f ).sphere = true;
            drum( 0, -.20f, .78f, .51f, .16f, .69f ).sphere = true;
            break;
        case kind::armchair:
            legs( .34f, .32f, .08f, .11f );
            box( 0, 0, .81f, .77f, .11f, .29f );
            box( 0, .075f, .61f, .62f, .29f, .46f );
            box( 0, -.32f, .83f, .19f, .29f, 1.04f );
            box( 0, -.205f, .61f, .07f, .46f, .96f );
            for( float x : { -.37f, .37f } ) {
                box( x, .07f, .13f, .60f, .29f, .62f );
                drum( x, .07f, .16f, .66f, .56f, .70f ).horizontal = true;
            }
            break;
        case kind::sofa:
            box( 0, -.02f, .98f, .82f, .07f, .31f );
            box( 0, .075f, .79f, .66f, .31f, .46f );
            box( 0, -.33f, .99f, .23f, .31f, .92f );
            for( float s : { -.44f, .44f } ) { box( s, .075f, .11f, .70f, .31f, .63f ); }
            legs( .4f, .32f, .094f, .07f );
            break;
        case kind::udp_mattress:
            // Connected mattresses share a single base, head pillow and foot fold.
            box( 0, 0, .96f, .96f, 0, .16f );
            box( 0, -.32f, .64f, .23f, .16f, .24f );
            box( 0, .33f, .96f, .25f, .16f, .19f );
            break;
        case kind::bed: case kind::udp_medical_bed:
            box( 0, 0, .98f, .98f, .24f, .34f );
            box( 0, 0, .96f, .96f, .34f, .451f );
            box( 0, .33f, .96f, .25f, .451f, .484f );
            box( 0, -.33f, .64f, .235f, .451f, .545f );
            {
                // Part order is also consumed by bed_segment_part for neighbouring cells.
                for( float z : { -.47f, .47f } ) { box( 0, z, 1.f, .06f, .16f, .32f ); }
                for( float x : { -.47f, .47f } ) { box( x, 0, .06f, .88f, .16f, .32f ); }
                legs( .445f, .445f, .085f, .22f );
            }
            break;
        case kind::bed_frame:
            for( float s : { -.46f, .46f } ) { box( 0, s, 1.f, .08f, 0, .25f ); }
            for( float s : { -.46f, .46f } ) { box( s, 0, .08f, .84f, .12f, .25f ); }
            for( int i = -3; i <= 3; ++i ) { box( 0, .113f * i, .86f, .075f, .18f, .25f ); }
            break;
        case kind::crate: case kind::open_crate: case kind::udp_crate: case kind::udp_dumpster:
        case kind::chest_freezer: case kind::gap_sandbox: case kind::udp_open_coffin:
        case kind::udp_coffin: case kind::udp_closed_coffin: case kind::cardboard_fort: {
            const float h = k == kind::gap_sandbox ? .24f : k == kind::udp_dumpster ? 1.1f : .72f;
            box( 0, 0, .94f, .84f, 0, .1f );
            rim( .94f, .84f, .10f, h - .05f, .07f );
            rim( .98f, .88f, h - .08f, h, .085f );
            if( k == kind::crate || k == kind::udp_closed_coffin || k == kind::udp_crate ) {
                box( 0, 0, .84f, .74f, h - .05f, h );
            }
            if( k == kind::chest_freezer ) {
                box( 0, 0, .83f, .73f, .38f, .42f );
                box( 0, -.39f, .89f, .06f, h, 1.f );
            }
            break;
        }
        case kind::locker:
            for( float x : { -.33f, .33f } ) { box( x, 0, .04f, .62f, 0, 1.87f ); }
            box( 0, -.29f, .62f, .04f, 0, 1.87f );
            for( float y : { .12f, 1.f, 1.87f } ) {
                box( 0, 0, .62f, .56f, y - .045f, y + ( y < 1.87f ? .01f : 0.f ) );
            }
            // Cover the centre ray while leaving the right-hand bay open.
            box( -.145f, .312f, .38f, .034f, .12f, 1.82f );
            box( .005f, .34f, .035f, .036f, .85f, 1.06f );
            for( float y : { 1.49f, 1.56f, 1.63f } ) { box( -.145f, .34f, .25f, .025f, y, y + .024f ); }
            break;
        case kind::rack:
            legs( .432f, .37f, .056f, 1.63f );
            for( float y : { .16f, .84f, 1.52f } ) { box( 0, 0, .92f, .79f, y - .065f, y ); }
            break;
        case kind::entertainment_center:
            box( 0, -.28f, .96f, .05f, 0, 1.66f );
            for( float x : { -.45f, .45f } ) {
                box( x, 0, .064f, .57f, 0, 1.66f );
                box( x * .5f, 0, .40f, .55f, .08f, .41f );
            }
            box( 0, 0, .91f, .57f, .41f, .49f );
            box( 0, 0, .91f, .57f, 1.28f, 1.34f );
            box( 0, 0, .91f, .57f, 1.61f, 1.66f );
            box( 0, 0, .045f, .56f, 1.34f, 1.61f );
            for( float x : { -.22f, .22f } ) {
                box( x, .29f, .395f, .044f, .095f, .39f );
                box( x, .32f, .13f, .026f, .24f, .27f );
            }
            break;
        case kind::cabinet: case kind::cupboard: case kind::fridge:
        case kind::mini_fridge: case kind::udp_rack: case kind::udp_cabinet:
        case kind::udp_glass_cabinet: case kind::display_case:
        case kind::udp_open_gunsafe: case kind::udp_open_safe: case kind::prop_rack:
        case kind::udp_clothing_rail: {
            const bool rack = k == kind::udp_rack || k == kind::udp_clothing_rail;
            const float h = k == kind::mini_fridge ? .90f : k == kind::display_case ? 1.16f : 1.96f;
            const float d = k == kind::cabinet ? .38f : .70f;
            for( float s : { -.43f, .43f } ) {
                box( s, rack ? -.31f : 0.f, .065f, rack ? .07f : d, 0, h );
                if( rack ) { box( s, .31f, .065f, .07f, 0, h ); }
            }
            if( !rack ) { box( 0, -.5f * d, .86f, .05f, .04f, h ); }
            const float first = k == kind::mini_fridge ? .19f : .15f;
            const float middle = rack ? .84f : k == kind::fridge ? .74f : k == kind::display_case ? .79f :
                                 k == kind::udp_glass_cabinet ? .96f : 1.f;
            for( float y : { first, middle, middle + .43f, h } ) {
                if( y <= h ) { box( 0, 0, .86f, d, y - .052f, y + ( shows_contents( k ) && y < h ? .01f : 0.f ) ); }
            }
            if( k == kind::cabinet ) { box( 0, 0, .86f, d, .53f, .58f ); }
            if( k == kind::display_case || k == kind::udp_glass_cabinet ) {
                box( 0, d / 2, .83f, .02f, first, h ).glass = true;
            }
            break;
        }
        case kind::udp_water_purifier:
            box( 0, 0, .89f, .54f, 0, .41f );
            box( .265f, 0, .35f, .55f, .41f, 1.32f );
            box( -.165f, -.22f, .51f, .09f, .41f, 1.27f );
            for( float x : { -.32f, -.165f, -.01f } ) { drum( x, 0, .128f, .14f, .47f, 1.17f ); }
            box( -.165f, .25f, .51f, .028f, .41f, 1.24f ).glass = true;
            box( -.165f, 0, .51f, .528f, 1.24f, 1.27f ).glass = true;
            break;
        // The leading parts carry the per-panel artwork in generate_fp3d_surfaces.py.
        case kind::oven: case kind::washer: case kind::dishwasher: {
            const float h = k == kind::oven ? .89f : .88f;
            box( 0, -.025f, .86f, .72f, .07f, h - .055f );
            box( 0, 0, .89f, .80f, h - .055f, h );
            box( 0, .365f, .81f, .06f, .105f, h - .145f );
            if( k == kind::dishwasher ) {
                box( 0, .365f, .83f, .06f, h - .14f, h - .056f );
            } else {
                box( 0, -.35f, .87f, .1f, h, h + .12f );
            }
            box( 0, -.03f, .78f, .65f, 0, .07f );
            if( k != kind::washer ) {
                for( float x : { -.28f, .28f } ) { box( x, .42f, .035f, .055f, h - .22f, h - .18f ); }
                box( 0, .46f, .64f, .037f, h - .22f, h - .18f );
            }
            break;
        }
        case kind::vending_machine:
            box( 0, -.025f, .94f, .78f, .06f, 1.98f );
            box( -.095f, .381f, .657f, .032f, .76f, 1.81f );
            box( .338f, .39f, .184f, .05f, .76f, 1.81f );
            box( 0, .39f, .86f, .05f, .13f, .74f );
            box( 0, .395f, .91f, .06f, 1.82f, 1.96f );
            box( 0, 0, .85f, .70f, 0, .06f );
            for( float x : { -.447f, .447f } ) { box( x, .4f, .045f, .07f, .08f, 1.98f ); }
            box( -.095f, .418f, .66f, .035f, .74f, .78f );
            break;
        case kind::udp_arcade:
            box( 0, -.11f, .79f, .55f, 0, 1.82f );
            box( 0, .18f, .65f, .035f, 1.10f, 1.61f );
            box( 0, .05f, .82f, .68f, 1.63f, 1.88f );
            box( 0, .255f, .81f, .41f, .91f, 1.01f );
            box( 0, .225f, .70f, .12f, .075f, .91f );
            for( float x : { -.38f, .38f } ) { box( x, .18f, .065f, .29f, 0, 1.63f ); }
            drum( -.19f, .29f, .024f, .024f, 1.01f, 1.13f );
            drum( -.19f, .29f, .074f, .074f, 1.10f, 1.174f ).sphere = true;
            for( float x : { .075f, .17f, .265f } ) { drum( x, .29f, .063f, .063f, 1.01f, 1.035f ); }
            break;
        case kind::piano:
            box( 0, -.21f, .955f, .39f, .055f, 1.27f );
            box( 0, .13f, .86f, .26f, .727f, .775f );
            box( 0, -.21f, .99f, .43f, 1.27f, 1.30f );
            box( 0, .11f, .97f, .35f, .655f, .727f );
            box( 0, -.21f, .98f, .42f, 0, .055f );
            for( float x : { -.458f, .458f } ) {
                box( x, .11f, .055f, .35f, .727f, .81f );
                box( x, .21f, .055f, .07f, 0, .655f );
            }
            for( float x : { -.065f, 0.f, .065f } ) { box( x, .047f, .035f, .17f, .037f, .062f ); }
            break;
        case kind::dresser:
            box( 0, -.315f, .92f, .05f, 0, .86f );
            for( float x : { -.435f, .435f } ) { box( x, 0, .05f, .62f, 0, .86f ); }
            for( float y : { .25f, .54f, .83f } ) {
                box( 0, 0, .82f, .60f, y - .045f, y + .01f );
                box( 0, .317f, .805f, .035f, y - .194f, y - .035f );
                box( 0, .35f, .28f, .045f, y - .119f, y - .085f );
            }
            box( 0, 0, .97f, .72f, .86f, .91f );
            break;
        case kind::counter: case kind::wood_stove: case kind::file_cabinet:
        case kind::udp_safe: case kind::udp_gunsafe: case kind::prop_telecom_cabinet:
        case kind::prop_telecom_cabinet_damaged: case kind::prop_switchgear: case kind::udp_home_furnace:
        case kind::udp_air_conditioner: {
            const float h = k == kind::file_cabinet ? 1.82f :
                            k == kind::udp_gunsafe || k == kind::prop_switchgear ||
                            k == kind::prop_telecom_cabinet ? 1.84f :
                            k == kind::wood_stove ? .84f : k == kind::counter ? .89f : .88f;
            panel( k == kind::file_cabinet ? .56f : .91f, .72f, h,
                   k == kind::file_cabinet ? 5 : k == kind::counter ? 2 : 1 );
            break;
        }
        case kind::udp_shower:
            box( 0, 0, .94f, .94f, 0, .07f );
            rim( .96f, .96f, .07f, .12f, .05f );
            box( 0, -.455f, .96f, .05f, .12f, 2.12f );
            for( float x : { -.46f, .46f } ) {
                box( x, 0, .025f, .86f, .12f, 2.05f ).glass = true;
                box( x, .43f, .04f, .04f, .12f, 2.12f );
            }
            rim( .96f, .96f, 2.05f, 2.12f, .045f );
            drum( 0, -.39f, .045f, .045f, .95f, 2.f );
            box( 0, -.275f, .045f, .25f, 1.96f, 2.f );
            drum( 0, -.15f, .19f, .19f, 1.91f, 1.96f );
            box( 0, -.38f, .29f, .078f, .91f, .99f );
            break;
        case kind::sink:
            // Part 0 carries one pair of doors. The exposed area of its top is
            // the bowl floor. Keep these groups in sync with the sink swatches.
            box( 0, 0, .88f, .74f, .055f, .74f );
            // 1-4: countertop, including the wider strip behind the bowl.
            box( 0, -.305f, .94f, .19f, .74f, .88f );
            box( 0, .35f, .94f, .10f, .74f, .88f );
            for( float x : { -.395f, .395f } ) {
                box( x, .045f, .15f, .51f, .74f, .88f );
            }
            // 5-8: inset stainless lip and basin walls.
            for( float z : { -.205f, .295f } ) {
                box( 0, z, .66f, .035f, .74f, .892f );
            }
            for( float x : { -.313f, .313f } ) {
                box( x, .045f, .035f, .465f, .74f, .892f );
            }
            // 9-15: spout, neck and two taps. Leave the drain unobstructed.
            drum( 0, -.302f, .065f, .065f, .88f, 1.116f );
            box( 0, -.206f, .05f, .206f, 1.076f, 1.12f );
            drum( 0, -.124f, .05f, .05f, 1.02f, 1.079f );
            for( float x : { -.135f, .135f } ) {
                drum( x, -.302f, .05f, .05f, .88f, .945f );
                box( x, -.302f, .094f, .045f, .939f, .965f );
            }
            // 16-17: a narrow collar around the drain, independent of bowl size.
            drum( 0, .062f, .101f, .101f, .74f, .743f );
            drum( 0, .062f, .072f, .072f, .743f, .745f );
            box( 0, -.018f, .82f, .65f, 0, .055f );
            break;
        case kind::bathtub: case kind::prop_basin: case kind::toilet:
        case kind::udp_birdbath: {
            const float h = k == kind::bathtub ? .16f : k == kind::toilet ? .39f : .74f;
            if( k == kind::toilet ) {
                drum( 0, .05f, .32f, .54f, 0, .28f );
                drum( 0, .05f, .48f, .64f, .27f, h );
                for( float x : { -.19f, .19f } ) { box( x, .055f, .09f, .40f, h, .48f ); }
                for( float z : { -.16f, .275f } ) { box( 0, z, .37f, .08f, h, .48f ); }
                box( 0, -.31f, .49f, .2f, .24f, .83f );
            } else {
                box( 0, 0, .85f, .75f, 0, h );
                rim( .91f, .81f, h, h + ( k == kind::bathtub ? .35f : .13f ), .09f );
                const float neck = h + .45f;
                drum( 0, -.35f, .056f, .056f, h, neck );
                box( 0, -.24f, .058f, .24f, neck - .06f, neck );
            }
            break;
        }
        case kind::street_light: {
            drum( 0, 0, .21f, .21f, 0, .37f );
            drum( 0, 0, .095f, .095f, .35f, 2.61f );
            box( 0, .19f, .075f, .46f, 2.56f, 2.63f );
            box( 0, .39f, .28f, .46f, 2.49f, 2.61f );
            box( 0, .39f, .23f, .40f, 2.46f, 2.49f );
            break;
        }
        case kind::floor_lamp:
        case kind::udp_lamp:
        case kind::prop_lantern:
        case kind::udp_iv: {
            drum( 0, 0, .38f, .38f, 0, .055f );
            drum( 0, 0, .048f, .048f, .055f, 1.56f );
            drum( 0, 0, .1f, .1f, 1.45f, 1.62f );
            drum( 0, 0, .47f, .47f, 1.52f, 1.84f );
            break;
        }
        case kind::utility_pole:
        case kind::udp_pole:
        case kind::udp_antenna:
        case kind::udp_cell_booster:
        case kind::udp_climbing_rope:
        case kind::udp_flagpole:
        case kind::udp_tall_antenna:
        case kind::udp_tv_aerial:
        case kind::udp_wind_vane:
        case kind::udp_windmill:
        case kind::udp_windmill_real:
        case kind::prop_antenna:
        case kind::prop_climbing_line:
        case kind::udp_clothesline:
        case kind::udp_coat_rack: {
            const bool line = k == kind::prop_climbing_line || k == kind::udp_climbing_rope;
            const float h = k == kind::udp_coat_rack ? 1.7f : 2.92f;
            const float w = line ? .04f : .115f;
            drum( 0, 0, w, w, 0, h );
            if( !line ) {
                drum( 0, 0, .24f, .24f, 0, .18f );
                for( float y : { h - .42f, h - .16f } ) { box( 0, 0, .92f, .08f, y, y + .068f ); }
            }
            if( k == kind::udp_windmill_real || k == kind::udp_windmill ) {
                for( float a : { 0.f, 60.f, 120.f } ) { box( 0, .11f, .09f, .04f, 2.f, 3.f ).roll = a; }
            }
            break;
        }
        case kind::mailbox:
        case kind::signpost:
        case kind::udp_sign:
        case kind::udp_target_board:
        case kind::udp_stop_sign:
        case kind::udp_target:
        case kind::prop_crossbuck:
        case kind::prop_crossing:
        case kind::traffic_light:
        case kind::gap_backboard:
        case kind::gap_backboard_wall:
        case kind::prop_floodlight: {
            const bool light = k == kind::traffic_light || k == kind::prop_floodlight;
            const float h = k == kind::mailbox ? 1.06f : light ? 2.04f : 1.53f;
            drum( 0, 0, .095f, .095f, 0, h );
            if( k == kind::mailbox ) {
                box( 0, 0, .36f, .56f, h, 1.37f );
            } else if( light ) {
                box( 0, .08f, .35f, .19f, h - .12f, h + .62f );
                for( float y : { h, h + .22f, h + .44f } ) {
                    drum( 0, .18f, .18f, .085f, y, y + .18f ).horizontal = true;
                }
            } else {
                box( 0, .07f, .72f, .06f, h - .15f, h + .38f );
            }
            break;
        }
        case kind::gap_well:
        case kind::gap_woodwell:
        case kind::prop_bucket:
        case kind::udp_trash:
        case kind::udp_small_vessel:
        case kind::udp_keg:
        case kind::udp_tank:
        case kind::udp_fuel_tank:
        case kind::udp_water_heater:
        case kind::udp_butter_churn:
        case kind::udp_firebarrel:
        case kind::udp_brazier:
        case kind::udp_hobo_stove:
        case kind::udp_anesthetic:
        case kind::kiln:
        case kind::metal_kiln:
        case kind::prop_stump:
        case kind::prop_pipe:
        case kind::udp_vent_pipe:
        case kind::udp_turbine_vent:
        case kind::udp_chimney: {
            const float h = k == kind::kiln ? .934f : k == kind::metal_kiln ? 1.01f :
                            k == kind::prop_bucket || k == kind::prop_stump || k == kind::udp_small_vessel ? .40f :
                            k == kind::udp_water_heater || k == kind::udp_fuel_tank ? 1.72f : .86f;
            const bool well = k == kind::gap_well || k == kind::gap_woodwell;
            const float w = well || k == kind::kiln ? .91f : k == kind::prop_pipe ? .24f : .57f;
            drum( 0, 0, w, w, 0, h - .055f ).hollow = well || k == kind::prop_bucket;
            for( float y : { .03f, h * .66f, h - .055f } ) {
                drum( 0, 0, w + .055f, w + .055f, y, y + .055f ).hollow = well || k == kind::prop_bucket;
            }
            if( well ) {
                for( float x : { -.39f, .39f } ) { box( x, 0, .09f, .09f, h, 1.83f ); }
                box( 0, 0, .99f, .83f, 1.82f, 1.95f );
            }
            break;
        }
        case kind::udp_sand_castle: {
            box( 0, 0, .76f, .60f, 0, .19f );
            for( float x : { -.31f, .31f } ) {
                for( float z : { -.23f, .23f } ) { drum( x, z, .21f, .21f, 0, .33f ); }
            }
            box( 0, 0, .35f, .32f, .19f, .43f );
            break;
        }
        case kind::gap_hedge_low:
        case kind::gap_hedge_high: {
            const float h = k == kind::gap_hedge_high ? 1.83f : .75f;
            box( 0, 0, 1.f, .67f, .02f, h - .12f );
            box( 0, 0, 1.f, .54f, h - .12f, h );
            break;
        }
        case kind::prop_chainmesh:
        case kind::prop_wire:
        case kind::prop_railfence:
        case kind::prop_ropefence:
        case kind::prop_barbed:
        case kind::road_barricade:
            for( float x : { -.38f, .38f } ) {
                box( x, 0, .072f, .082f, 0, .90f );
                box( x, 0, .13f, .49f, 0, .07f );
            }
            for( float y : { .34f, .67f } ) { box( 0, .06f, .99f, .06f, y, y + .17f ); }
            break;
        case kind::udp_barricade:
        case kind::prop_barrier:
        case kind::prop_boom:
        case kind::prop_buffer:
        case kind::prop_wattle_posts:
        case kind::prop_lattice_wall:
        case kind::prop_stud_wall:
        case kind::udp_gate:
        case kind::prop_fence_stake: {
            const bool mesh = k == kind::prop_chainmesh;
            const float h = mesh ? 2.04f : k == kind::prop_boom ? .88f : 1.12f;
            for( float x : { -.45f, .45f } ) { box( x, 0, .087f, .10f, 0, h ); }
            const float t = k == kind::prop_wire || k == kind::prop_barbed || k == kind::prop_ropefence ? .018f : .085f;
            for( float y : { mesh ? .095f : .29f, h - .14f } ) { box( 0, 0, 1.f, t, y, y + t ); }
            break;
        }
        case kind::prop_log_wall:
        case kind::prop_masonry:
        case kind::prop_poured_wall:
        case kind::prop_sheet_wall:
        case kind::prop_halfwall:
        case kind::prop_ruinedwall:
        case kind::prop_dam:
        case kind::udp_sandbag_low:
        case kind::udp_wall:
        case kind::prop_cartilage: {
            const int rows = k == kind::udp_wall ? 10 : k == kind::prop_ruinedwall ? 2 : 4;
            for( int i = 0; i < rows; ++i ) {
                const float w = i % 2 ? .48f : .44f;
                box( 0, 0, 1.f, w, i * .255f, i * .255f + .254f );
            }
            break;
        }
        case kind::prop_scaffold:
        case kind::prop_scaffold_end:
        case kind::prop_scaffold_through:
        case kind::prop_steel_frame:
        case kind::prop_raised_gate:
        case kind::prop_roof_frame:
        case kind::prop_dock_frame:
        case kind::prop_resin_arch:
        case kind::prop_girder:
        case kind::prop_beam:
        case kind::prop_glassgate:
        case kind::prop_portcullis:
        case kind::prop_detector:
        case kind::prop_cage:
        case kind::prop_shelter:
        case kind::prop_lean_to:
        case kind::udp_ladder:
        case kind::udp_diving_platform:
        case kind::prop_overheadbars:
        case kind::gap_shutter:
        case kind::prop_windshield: {
            const bool frame = k == kind::prop_dock_frame || k == kind::prop_roof_frame;
            const float h = frame ? .22f : 2.54f;
            if( k == kind::prop_scaffold || k == kind::prop_scaffold_through || k == kind::prop_shelter ) {
                legs( .42f, .42f, .08f, h );
                for( float y : { .09f, 1.24f, 2.46f } ) { rim( .95f, .95f, y, y + .08f, .075f ); }
            } else {
                for( float x : { -.45f, .45f } ) { box( x, 0, .095f, .16f, 0, h ); }
                box( 0, 0, 1.f, .17f, h - .125f, h );
                if( k == kind::udp_ladder || k == kind::gap_shutter ) {
                    for( float y = .2f; y < h; y += .25f ) { box( 0, 0, .85f, .08f, y, y + .06f ); }
                }
                if( k == kind::prop_windshield || k == kind::prop_glassgate ) { box( 0, 0, .84f, .035f, .16f, h - .12f ); }
            }
            break;
        }
        case kind::prop_gutter:
        case kind::prop_drain:
        case kind::udp_ground_cable:
        case kind::udp_electrical_conduit:
        case kind::gap_rebar:
        case kind::gap_rebar_small: {
            // Gutter tiles already sit on the roof level. Seat both sections in the roof surface.
            const float y = k == kind::prop_gutter ? -.01f : .015f;
            box( 0, 0, 1.f, .14f, y, y + .032f );
            for( float z : { -.07f, .07f } ) { box( 0, z, 1.f, .02f, y, y + .105f ); }
            break;
        }
        case kind::gap_track_h:
        case kind::gap_track_v:
        case kind::gap_tie_h:
        case kind::gap_tie_v:
        case kind::gap_track_diag:
        case kind::gap_track_diag_reverse:
        case kind::gap_tie_diag:
        case kind::gap_tie_diag_reverse: {
            const bool vertical = k == kind::gap_track_v || k == kind::gap_tie_v;
            const bool diagonal = k == kind::gap_track_diag || k == kind::gap_track_diag_reverse ||
                                  k == kind::gap_tie_diag || k == kind::gap_tie_diag_reverse;
            if( diagonal ) {
                const float sign = k == kind::gap_track_diag || k == kind::gap_tie_diag ? 1.f : -1.f;
                for( int i = 0; i < 12; ++i ) {
                    const float x = ( i + .5f ) / 12.f - .5f;
                    for( float offset : { -.23f, .23f } ) {
                        if( x + offset > -.5f && x + offset < .5f ) { box( x, sign * ( x + offset ), .095f, .12f, 0, .1f ); }
                    }
                }
            } else {
                for( float s : { -.29f, .29f } ) {
                    box( vertical ? s : 0.f, vertical ? 0.f : s, vertical ? .075f : 1.f, vertical ? 1.f : .075f, 0, .1f );
                }
            }
            break;
        }
        case kind::prop_pit_points:
        case kind::prop_pit_bridge:
        case kind::prop_pit_bridge_glass:
        case kind::prop_pit_bridge_points:
        case kind::prop_shallow:
        case kind::prop_cache_pit:
        case kind::prop_pit_heap:
        case kind::prop_straw:
        case kind::prop_slope_lip:
        case kind::prop_earth_slope:
        case kind::prop_burrow_hill:
        case kind::prop_den:
        case kind::prop_small_den: {
            const bool bridge = k == kind::prop_pit_bridge || k == kind::prop_pit_bridge_glass ||
                                k == kind::prop_pit_bridge_points;
            box( 0, 0, .94f, .94f, -.39f, -.32f );
            if( bridge ) {
                for( int i = -2; i <= 2; ++i ) { box( 0, i * .19f, 1.f, .17f, -.055f, .018f ); }
            } else if( k == kind::prop_cache_pit || k == kind::prop_straw ) {
                box( 0, 0, .85f, .81f, -.12f, .04f );
            } else { rim( .99f, .99f, -.32f, .045f, .1f ); }
            if( k == kind::prop_pit_points || k == kind::prop_pit_bridge_points || k == kind::prop_pit_bridge_glass ) {
                for( float x : { -.26f, 0.f, .26f } ) {
                    for( float z : { -.26f, 0.f, .26f } ) { drum( x, z, .09f, .09f, -.32f, -.045f ); }
                }
            }
            break;
        }
        case kind::udp_mat:
        case kind::udp_ash_decal:
        case kind::udp_leaf_litter:
        case kind::udp_bridge_flat:
        case kind::stone_slab:
        case kind::prop_vent_grate:
        case kind::prop_manhole:
        case kind::prop_hatch:
        case kind::udp_grave:
        case kind::udp_solar:
        case kind::udp_vent:
        case kind::udp_wreath: {
            if( k == kind::prop_manhole || k == kind::prop_hatch || k == kind::udp_wreath ) {
                drum( 0, 0, .82f, .82f, 0, .048f );
                drum( 0, 0, .74f, .74f, .048f, .068f ).hollow = true;
            } else {
                box( 0, 0, .95f, .9f, 0, k == kind::stone_slab ? .18f : .034f );
            }
            break;
        }
        case kind::prop_fallen_log:
        case kind::prop_log:
        case kind::udp_logs_short:
        case kind::udp_logs_mid:
        case kind::udp_logs_tall:
        case kind::udp_tubes_short:
        case kind::udp_tubes_mid:
        case kind::udp_tubes_tall:
        case kind::udp_twigs_short:
        case kind::udp_twigs_mid:
        case kind::udp_twigs_tall:
        case kind::udp_twig_bundle: {
            const int n = k == kind::prop_fallen_log || k == kind::prop_log ? 1 :
                          k == kind::udp_logs_tall || k == kind::udp_tubes_tall || k == kind::udp_twigs_tall ? 4 :
                          k == kind::udp_logs_mid || k == kind::udp_tubes_mid || k == kind::udp_twigs_mid ? 3 : 2;
            const float r = .42f / n;
            for( int row = 0; row < n; ++row ) {
                for( int i = 0; i < n - row; ++i ) {
                    const float y = row * r * 1.74f;
                    drum( ( 2 * i - n + row + 1 ) * r, 0, r * 2, .92f, y, y + 2 * r ).horizontal = true;
                }
            }
            break;
        }
        case kind::udp_stack:
        case kind::udp_stack_short:
        case kind::udp_stack_mid:
        case kind::udp_stack_tall:
        case kind::udp_brick_short:
        case kind::udp_brick_mid:
        case kind::udp_brick_tall:
        case kind::udp_planks_short:
        case kind::udp_planks_mid:
        case kind::udp_planks_tall:
        case kind::udp_loaded_pallet:
        case kind::udp_hay_bale:
        case kind::udp_archery_box:
        case kind::udp_archery_bale:
        case kind::udp_pillow_fort:
        case kind::gap_apiary:
        case kind::prop_hive: {
            const int n = k == kind::udp_stack_short || k == kind::udp_brick_short || k == kind::udp_planks_short ?
                          2 : k == kind::udp_stack_tall || k == kind::udp_brick_tall || k == kind::udp_planks_tall ? 7 : 4;
            for( int i = 0; i < n; ++i ) {
                for( float z : { -.21f, 0.f, .21f } ) { box( 0, z, .93f, .204f, i * .155f, i * .155f + .15f ); }
            }
            break;
        }
        case kind::udp_pile:
        case kind::udp_mound_short:
        case kind::udp_mound_mid:
        case kind::udp_mound_tall:
        case kind::prop_mound_short:
        case kind::prop_mound_mid:
        case kind::prop_mound_tall:
        case kind::udp_boulder_small:
        case kind::udp_boulder_medium:
        case kind::udp_boulder_large:
        case kind::udp_woodchips:
        case kind::udp_scrap_heap:
        case kind::udp_rubble:
        case kind::udp_midden:
        case kind::gap_wreck:
        case kind::building_rubble:
        case kind::prop_scrap:
        case kind::prop_boulders:
        case kind::prop_heap:
        case kind::prop_mycelium: {
            const float h = k == kind::udp_boulder_large || k == kind::udp_mound_tall || k == kind::prop_mound_tall ?
                            .96f : k == kind::udp_boulder_small || k == kind::udp_mound_short || k == kind::prop_mound_short ?
                            .26f : .52f;
            box( 0, 0, .87f, .83f, -.07f, h ).sphere = true;
            for( float s : { -.31f, .31f } ) { box( s, .19f, .36f, .44f, -.04f, h * .58f ).sphere = true; }
            break;
        }
        case kind::udp_alien:
        case kind::udp_alien_pod:
        case kind::udp_alien_scar:
        case kind::udp_egg_cluster:
        case kind::udp_gazing_ball:
        case kind::prop_anemone:
        case kind::prop_sponge:
        case kind::gap_fungus:
        case kind::prop_mushrooms:
        case kind::prop_brain:
        case kind::prop_maw:
        case kind::udp_ball_machine: {
            const float h = k == kind::udp_alien_pod ? 1.89f : .81f;
            drum( 0, 0, .65f, .65f, 0, .14f );
            box( 0, 0, .74f, .69f, .09f, h ).sphere = true;
            break;
        }
        case kind::udp_mannequin:
        case kind::udp_stone_statue:
        case kind::udp_impaled: {
            drum( 0, 0, .46f, .46f, 0, .09f );
            for( float x : { -.108f, .108f } ) { drum( x, 0, .14f, .18f, .09f, .87f ); }
            box( 0, 0, .43f, .24f, .8f, 1.43f ).sphere = true;
            box( 0, 0, .22f, .23f, 1.41f, 1.73f ).sphere = true;
            break;
        }
        case kind::udp_curtain:
        case kind::open_beaded_curtain:
        case kind::beaded_curtain:
        case kind::udp_mirror:
        case kind::prop_card:
        case kind::prop_switch:
        case kind::prop_elev:
        case kind::prop_intercom:
        case kind::prop_lever: {
            if( k == kind::udp_curtain || k == kind::beaded_curtain || k == kind::open_beaded_curtain ) {
                box( 0, 0, 1.f, .062f, 2.24f, 2.32f );
                for( int i = 0; i < 15; ++i ) {
                    if( k != kind::open_beaded_curtain || i < 2 || i > 12 ) {
                        drum( ( i - 7 ) * .065f, 0, .052f, .052f, .17f, 2.24f );
                    }
                }
            } else {
                box( 0, -.43f, .39f, .14f, 1.04f, 1.53f );
                box( 0, -.347f, .29f, .035f, 1.24f, 1.46f );
            }
            break;
        }
        case kind::gap_bollard:
        case kind::udp_bollard:
        case kind::udp_mooring:
        case kind::udp_cleat:
        case kind::udp_shackle:
        case kind::udp_punching_bag:
        case kind::udp_spike:
        case kind::udp_obelisk:
        case kind::gap_obelisk:
        case kind::prop_memorial:
        case kind::prop_pedestal:
        case kind::prop_crystal:
        case kind::prop_mortar: {
            const bool tall = k == kind::udp_obelisk || k == kind::gap_obelisk || k == kind::prop_crystal;
            box( 0, 0, .55f, .55f, 0, .13f );
            if( tall ) {
                box( 0, 0, .41f, .41f, .13f, 1.98f );
                box( 0, 0, .26f, .26f, 1.98f, 2.19f );
            } else {
                drum( 0, 0, .23f, .23f, .13f, .82f );
                drum( 0, 0, k == kind::prop_pedestal ? .73f : .28f, .35f, .82f, .92f );
            }
            break;
        }
        case kind::fireplace:
        case kind::udp_fire_ring:
        case kind::udp_fire:
        case kind::udp_coal_forge:
        case kind::udp_arc_furnace:
        case kind::udp_forge:
        case kind::prop_forge:
        case kind::gap_oven_base: {
            box( 0, 0, .93f, .84f, 0, .14f );
            if( k == kind::udp_fire_ring || k == kind::udp_fire ) {
                drum( 0, 0, .91f, .91f, .14f, .24f ).hollow = true;
            } else {
                for( float x : { -.37f, .37f } ) { box( x, 0, .19f, .78f, .14f, .82f ); }
                box( 0, -.35f, .78f, .14f, .14f, .84f );
                box( 0, 0, .99f, .88f, .82f, .95f );
            }
            break;
        }
        case kind::udp_dish:
        case kind::udp_waterwheel:
        case kind::gap_trailerwheel:
        case kind::gap_rotor:
        case kind::udp_ct:
        case kind::udp_mri:
        case kind::prop_pulley:
        case kind::prop_fresnel:
        case kind::prop_optics:
        case kind::prop_winch: {
            box( 0, 0, .84f, .48f, 0, .25f );
            drum( 0, 0, .14f, .14f, .25f, .55f );
            auto &ring = drum( 0, 0, .93f, .35f, .21f, 1.14f );
            ring.horizontal = true;
            ring.hollow = k != kind::udp_dish && k != kind::prop_fresnel;
            break;
        }
        case kind::udp_hammock:
        case kind::udp_treadmill:
        case kind::udp_boat:
        case kind::udp_ergometer:
        case kind::prop_slide:
        case kind::prop_bike:
        case kind::gap_conveyor: {
            box( 0, 0, .58f, .99f, .12f, .29f );
            for( float x : { -.28f, .28f } ) { box( x, -.36f, .05f, .09f, 0, .99f ); }
            box( 0, -.36f, .69f, .17f, .94f, 1.02f );
            break;
        }
        case kind::prop_terminal:
        case kind::prop_kiosk:
        case kind::udp_terminal:
        case kind::prop_fuel:
        case kind::prop_fuel_broken:
        case kind::prop_bottle_cooler:
        case kind::prop_manual_pump:
        case kind::prop_column_machine: {
            const float h = k == kind::prop_fuel_broken ? .56f : 1.48f;
            box( 0, 0, .72f, .58f, 0, .115f );
            box( 0, 0, .52f, .42f, .115f, h * .62f );
            box( 0, 0, .67f, .52f, h * .62f, h );
            box( 0, .28f, .55f, .04f, h * .72f, h * .94f );
            break;
        }
        case kind::udp_bandsaw:
        case kind::udp_vertical_bandsaw:
        case kind::udp_drill:
        case kind::udp_press:
        case kind::prop_press:
        case kind::anvil:
        case kind::udp_lathe:
        case kind::udp_heavy_lathe: {
            panel( .89f, .62f, .68f, 1 );
            box( 0, -.22f, .21f, .19f, .68f, 1.42f );
            box( 0, 0, .44f, .62f, 1.34f, 1.51f );
            drum( 0, .18f, .095f, .095f, .91f, 1.35f );
            break;
        }
        case kind::battery_unit:
        case kind::udp_analyzer:
        case kind::udp_autodoc:
        case kind::udp_compressor:
        case kind::udp_decor:
        case kind::udp_generator:
        case kind::udp_machine:
        case kind::udp_mixer:
        case kind::udp_prop:
        case kind::udp_robotic:
        case kind::udp_capacitor:
        case kind::udp_air_filter:
        case kind::udp_bellows:
        case kind::udp_distiller:
        case kind::udp_speaker:
        case kind::udp_dialysis:
        case kind::udp_ventilator:
        case kind::udp_diesel_unit:
        case kind::prop_recycler:
        case kind::prop_motor:
        case kind::gap_cvd:
        case kind::gap_milker:
        case kind::prop_irradiator: {
            const bool compact = k == kind::battery_unit || k == kind::udp_prop || k == kind::udp_decor ||
                                 k == kind::udp_speaker || k == kind::prop_motor;
            const float w = compact ? .48f : .94f;
            const float h = compact ? .38f : .84f;
            box( 0, 0, w, w * .74f, .04f, h );
            legs( w * .39f, w * .29f, .075f, .06f );
            box( -.12f * w, w * .38f, w * .55f, .04f, .52f * h, h * .92f );
            if( !compact ) {
                if( k == kind::udp_generator || k == kind::udp_diesel_unit || k == kind::udp_compressor ) {
                    drum( 0, 0, .44f, .61f, h, h + .44f ).horizontal = true;
                } else {
                    box( 0, -.18f, .71f, .27f, h, h + .39f );
                    box( 0, -.035f, .56f, .04f, h + .06f, h + .32f );
                }
            }
            break;
        }
    }
    return out;
}

const pieces &native_parts( kind k )
{
    if( k == kind::udp_sand_castle && fp3d_models::current() == fp3d_models::pack::chibi ) {
        static const pieces chibi_castle{
            { 0, 0, .59f, .48f, 0, .11f }, { 0, -.06f, .33f, .29f, .11f, .25f },
            { -.23f, .13f, .16f, .16f, .11f, .21f, true },
            { .23f, .13f, .16f, .16f, .11f, .21f, true }
        };
        return chibi_castle;
    }
    static const auto models = [] {
        std::array<pieces, static_cast<size_t>( kind::prop_fresnel ) + 1> table;
        for( size_t i = 0; i < table.size(); ++i ) {
            table[i] = native_geometry( static_cast<kind>( i ) );
        }
        return table;
    }();
    return models[static_cast<size_t>( k )];
}
} // namespace
