// SDL3 world props and material patches from the UndeadPeople source tiles.
// A front patch is optional. All other faces use the plain material swatch,
// so the sprite silhouette and its painted shadow never get wrapped on the mesh.
const world_prop_definition *world_prop( const std::string &id )
{
    if( id == "t_fungus_colony" || id == "t_fungus_mound" || id == "f_fungal_clump" ||
        id == "f_fungal_mass" || id == "f_fungal_tangle" ) {
        return nullptr;
    }
    if( fp3d_models::family() ) {
        if( id == "t_afs_starcrane_control" || id == "t_afs_starcrane_control_deco" ) {
            static const world_prop_definition panel{ kind::prop_terminal, "t_intercom", {}, {}, -1, false, false, false };
            return &panel;
        }
        if( id == "t_nether_crystal_structure" ) {
            static const world_prop_definition crystal{ kind::prop_crystal, "f_boulder_large", {}, {}, -1, false, false, false };
            return &crystal;
        }
    }
    static const std::unordered_map<std::string, world_prop_definition> definitions{
        { "t_trunk", { kind::prop_fallen_log, "t_trunk", { 2, 10, 29, 21 }, {}, -1, false, false, false } },
        { "t_wall_wattle_half", { kind::prop_lattice_wall, "t_wall_wattle_half", { 11, 2, 20, 28 }, {}, -1, true, false, false } },
        { "t_rock_wall_half", { kind::prop_masonry, "t_rock_wall_half", { 2, 9, 29, 21 }, {}, -1, true, false, false } },
        { "t_wall_half", { kind::prop_stud_wall, "t_wall_log", { 2, 2, 29, 29 }, {}, -1, true, false, false } },
        { "t_brick_wall_halfway", { kind::prop_masonry, "t_brick_wall_halfway", { 1, 8, 30, 23 }, {}, -1, true, false, false } },
        { "t_adobe_brick_wall_halfway", { kind::prop_masonry, "t_adobe_brick_wall_halfway", { 2, 18, 29, 29 }, {}, -1, true, false, false } },
        { "t_wall_log_half", { kind::prop_log_wall, "t_wall_log_half", { 1, 1, 30, 30 }, {}, -1, true, false, false } },
        { "t_sconc_wall_halfway", { kind::prop_poured_wall, "t_sconc_wall_halfway", { 2, 21, 29, 29 }, {}, -1, true, false, false } },
        { "t_strconc_wall_halfway", { kind::prop_poured_wall, "t_strconc_wall_halfway", { 2, 21, 29, 29 }, {}, -1, true, false, false } },
        { "t_scrap_wall_halfway", { kind::prop_sheet_wall, "t_scrap_wall_halfway", { 4, 6, 27, 27 }, {}, -1, true, false, false } },
        { "t_rad_platform", { kind::prop_irradiator, "t_rad_platform", { 1, 1, 30, 7 }, { 0, 0, 31, 31 }, 0, false, false, false } },
        { "t_utility_light", { kind::prop_floodlight, "t_utility_light", { 15, 15, 16, 15 }, {}, -1, false, false, false } },
        { "t_LIXA_laser", { kind::prop_optics, "f_machinery_electronic", { 3, 22, 26, 26 }, { 2, 3, 29, 19 }, 1, false, false, false } },
        { "t_m_frame", { kind::prop_steel_frame, "t_m_frame", { 1, 2, 2, 29 }, {}, -1, true, false, false } },
        { "t_palisade_gate_o", { kind::prop_raised_gate, "t_palisade", { 2, 13, 6, 27 }, {}, -1, true, false, false } },
        { "t_rope_up", { kind::prop_climbing_line, "t_wall_log", { 2, 3, 6, 28 }, {}, -1, false, true, false } },
        { "t_sunkenhelicopter_windshield_n", { kind::prop_windshield, "t_window", { 3, 3, 27, 28 }, {}, -1, true, false, false } },
        { "t_rockyobstacle", { kind::prop_boulders, "t_rock", { 1, 1, 30, 30 }, {}, -1, false, false, false } },
        { "t_scaffolding_pipe_down", { kind::prop_scaffold_end, "t_metal_floor", { 3, 3, 28, 28 }, {}, -1, false, false, false } },
        { "t_scaffolding_pipe_up", { kind::prop_scaffold, "t_metal_floor", { 3, 3, 28, 28 }, {}, -1, false, false, false } },
        { "t_scaffolding_pipe_updown", { kind::prop_scaffold_through, "t_metal_floor", { 3, 3, 28, 28 }, {}, -1, false, false, false } },
        { "t_skylight_frame", { kind::prop_roof_frame, "t_wall_log", { 1, 1, 29, 29 }, {}, -1, false, false, false } },
        { "t_vitrified_fence_post", { kind::prop_fence_stake, "t_metal_floor", { 3, 3, 28, 28 }, {}, -1, false, false, true } },
        { "t_wattle_fence_posts", { kind::prop_wattle_posts, "t_fence_post", { 13, 7, 16, 25 }, {}, -1, true, false, false } },
        { "t_vitrified_fence_barbed", { kind::prop_barbed, "t_metal_floor", { 3, 3, 28, 28 }, {}, -1, true, false, true } },
        { "t_gutter", { kind::prop_gutter, "t_gutter", { 14, 5, 17, 24 }, {}, -1, true, false, false } },
        { "t_gutter_drop", { kind::prop_drain, "t_gutter_drop", { 14, 1, 17, 5 }, {}, -1, true, false, false } },
        { "t_vitrified_gutter_drop", { kind::prop_drain, "t_metal_floor", { 2, 2, 29, 29 }, {}, -1, true, false, true } },
        { "t_pit_shallow", { kind::prop_shallow, "t_dirt", { 1, 1, 30, 30 }, {}, -1, false, false, false } },
        { "t_pit_straw", { kind::prop_straw, "t_pit_straw", { 2, 2, 29, 29 }, {}, -1, false, false, false } },
        { "t_pit_BEM_human_sample", { kind::prop_cache_pit, "t_metal_floor", { 3, 3, 28, 28 }, {}, -1, false, false, false } },
        { "t_pit_spiked", { kind::prop_pit_points, "t_wall_log", { 1, 1, 29, 29 }, {}, -1, false, false, false } },
        { "t_pit_corpsed", { kind::prop_pit_heap, "t_pit_corpsed", { 2, 2, 29, 29 }, {}, -1, false, false, false } },
        { "t_pit_covered", { kind::prop_pit_bridge, "t_pit_covered", { 15, 13, 17, 17 }, {}, -1, false, false, false } },
        { "t_pit_glass_covered", { kind::prop_pit_bridge_glass, "t_pit_glass_covered", { 15, 13, 17, 17 }, {}, -1, false, false, false } },
        { "t_pit_spiked_covered", { kind::prop_pit_bridge_points, "t_pit_spiked_covered", { 15, 13, 17, 17 }, {}, -1, false, false, false } },
        { "t_slope_down", { kind::prop_slope_lip, "t_rock", { 1, 1, 30, 30 }, {}, -1, false, false, false } },
        { "t_slope_up", { kind::prop_earth_slope, "t_rock", { 1, 1, 30, 30 }, {}, -1, false, false, false } },
        { "t_triffid_slope_down", { kind::prop_slope_lip, "t_triffid_bark_wall", { 1, 1, 30, 30 }, {}, -1, false, false, false } },
        { "t_triffid_slope_up", { kind::prop_earth_slope, "t_triffid_bark_wall", { 1, 1, 30, 30 }, {}, -1, false, false, false } },
        { "t_dirtmoundfloor", { kind::prop_burrow_hill, "t_dirtmoundfloor", { 1, 1, 30, 30 }, {}, -1, false, false, false } },
        { "t_sandmound", { kind::prop_heap, "t_sandmound", { 10, 10, 19, 16 }, {}, -1, false, false, false } },
        { "t_claymound", { kind::prop_heap, "t_claymound", { 6, 9, 24, 22 }, {}, -1, false, false, false } },
        { "t_claymound_underground", { kind::prop_heap, "t_claymound_underground", { 1, 1, 30, 30 }, {}, -1, false, false, false } },
        { "t_vitrified_soil_talker", { kind::prop_heap, "t_metal_floor", { 3, 3, 28, 28 }, {}, -1, false, false, true } },
        { "t_fungus_colony", { kind::prop_mushrooms, "f_fungal_clump", { 8, 8, 14, 14 }, {}, -1, false, false, false } },
        { "t_fungus_mound", { kind::prop_mycelium, "t_fungus_mound", { 1, 1, 30, 30 }, {}, -1, false, false, false } },
        { "t_manhole", { kind::prop_manhole, "t_manhole_cover", { 9, 18, 22, 26 }, {}, -1, false, false, false } },
        { "t_den_large", { kind::prop_den, "t_dirt", { 2, 2, 29, 29 }, {}, -1, false, false, false } },
        { "t_den_small", { kind::prop_small_den, "t_dirt", { 2, 2, 29, 29 }, {}, -1, false, false, false } },
        { "t_dock_deep_frame", { kind::prop_dock_frame, "t_dock_deep_frame", { 10, 8, 21, 9 }, {}, -1, false, false, false } },
        { "t_metal_dock_deep_frame", { kind::prop_dock_frame, "t_metal_dock_deep_frame", { 10, 16, 21, 24 }, {}, -1, false, false, false } },
        { "t_resin_hole", { kind::prop_resin_arch, "t_wall_resin", { 2, 2, 29, 29 }, {}, -1, true, false, false } },
        { "t_support_l", { kind::prop_girder, "t_support_l", { 9, 13, 21, 29 }, {}, -1, false, false, false } },
        { "t_support_s", { kind::prop_beam, "t_support_l", { 9, 13, 21, 29 }, {}, -1, false, false, false } },
        { "t_nm_brain", { kind::prop_brain, "t_nm_brain", { 1, 1, 30, 30 }, {}, -1, false, false, false } },
        { "t_orifice", { kind::prop_maw, "t_nm_brain", { 1, 1, 30, 30 }, {}, -1, true, false, false } },
        { "t_vitrified_column", { kind::prop_crystal, "t_reinforced_glass", { 6, 5, 26, 26 }, {}, -1, false, false, true } },
        { "t_wall_lighthouse_lens", { kind::prop_fresnel, "t_reinforced_glass", { 6, 5, 26, 26 }, {}, -1, true, false, false } },
        { "f_roof_turbine_vent", { kind::udp_turbine_vent, "f_roof_turbine_vent", { 12, 19, 12, 20 }, { 12, 19, 12, 20 }, -1, false, false, false } },
        { "t_sai_box", { kind::prop_telecom_cabinet, "t_sai_box", { 6, 4, 25, 8 }, { 3, 11, 28, 29 }, 1, false, true, false } },
        { "t_sai_box_damaged", { kind::prop_telecom_cabinet_damaged, "t_sai_box_damaged", { 6, 4, 25, 8 }, { 3, 11, 28, 29 }, 1, false, true, false } },
        { "f_plane_wreckage", { kind::gap_wreck, "t_metal_floor", { 11, 1, 12, 2 }, { 11, 1, 12, 2 }, -1, false, false, false } },
        { "f_indoor_plant", { kind::gap_pot, "f_indoor_plant", { 15, 27, 16, 28 }, { 15, 27, 16, 28 }, -1, false, false, false } },
        { "f_indoor_plant_y", { kind::gap_pot, "f_indoor_plant_y", { 13, 26, 14, 27 }, { 13, 26, 14, 27 }, -1, false, false, false } },
        { "f_hedge_short", { kind::gap_hedge_low, "f_hedge_short", { 26, 8, 27, 9 }, { 26, 8, 27, 9 }, -1, false, false, false } },
        { "f_hedge_tall", { kind::gap_hedge_high, "f_hedge_tall", { 22, 7, 23, 8 }, { 22, 7, 23, 8 }, -1, false, false, false } },
        { "f_fungal_clump", { kind::gap_fungus, "f_fungal_clump", { 11, 16, 12, 17 }, { 11, 16, 12, 17 }, -1, false, false, false } },
        { "f_fungal_mass", { kind::gap_fungus, "f_fungal_mass", { 26, 14, 27, 15 }, { 26, 14, 27, 15 }, -1, false, false, false } },
        { "f_fungal_tangle", { kind::gap_fungus, "f_fungal_tangle", { 12, 8, 13, 9 }, { 12, 8, 13, 9 }, -1, false, false, false } },
        { "t_bollard", { kind::gap_bollard, "t_bollard", { 12, 23, 13, 24 }, { 12, 23, 13, 24 }, -1, false, false, false } },
        { "t_backboard", { kind::gap_backboard, "t_backboard", { 16, 10, 17, 11 }, { 16, 10, 17, 11 }, -1, false, false, false } },
        { "t_backboard_in", { kind::gap_backboard_wall, "t_backboard_in", { 16, 10, 17, 11 }, { 16, 10, 17, 11 }, -1, false, true, false } },
        { "t_sandbox", { kind::gap_sandbox, "t_sandbox", { 11, 8, 12, 9 }, { 11, 8, 12, 9 }, -1, false, false, false } },
        { "t_brick_oven_base", { kind::gap_oven_base, "t_brick_wall", { 23, 24, 24, 25 }, { 23, 24, 24, 25 }, -1, false, false, false } },
        { "t_conveyor", { kind::gap_conveyor, "t_conveyor", { 1, 1, 2, 2 }, { 1, 1, 2, 2 }, -1, true, false, false } },
        { "t_covered_well", { kind::gap_well, "t_covered_well", { 1, 24, 2, 25 }, { 1, 24, 2, 25 }, -1, false, false, false } },
        { "t_covered_salt_water_well", { kind::gap_well, "t_covered_well", { 1, 24, 2, 25 }, { 1, 24, 2, 25 }, -1, false, false, false } },
        { "t_wooden_well", { kind::gap_woodwell, "t_covered_well", { 1, 24, 2, 25 }, { 1, 24, 2, 25 }, -1, false, false, false } },
        { "t_cvdbody", { kind::gap_cvd, "t_cvdbody", { 17, 8, 18, 9 }, { 17, 8, 18, 9 }, -1, false, false, false } },
        { "t_metal_ventilation_shutter", { kind::gap_shutter, "t_metal_ventilation_shutter", { 2, 2, 3, 3 }, { 2, 2, 3, 3 }, -1, true, false, false } },
        { "t_milking_machine", { kind::gap_milker, "t_milking_machine", { 20, 13, 21, 14 }, { 20, 13, 21, 14 }, -1, false, false, false } },
        { "t_apiary", { kind::gap_apiary, "t_floor", { 5, 19, 6, 20 }, { 5, 19, 6, 20 }, -1, false, false, false } },
        { "t_apiary_empty", { kind::gap_apiary, "t_floor", { 5, 19, 6, 20 }, { 5, 19, 6, 20 }, -1, false, false, false } },
        { "t_ov_reb_cage", { kind::gap_rebar, "t_metal_floor", { 1, 1, 2, 2 }, { 1, 1, 2, 2 }, -1, false, false, false } },
        { "t_ov_smreb_cage", { kind::gap_rebar_small, "t_metal_floor", { 1, 1, 2, 2 }, { 1, 1, 2, 2 }, -1, false, false, false } },
        { "t_nl_obelisk_0", { kind::gap_obelisk, "t_metal_floor", { 27, 18, 28, 19 }, { 27, 18, 28, 19 }, -1, false, false, false } },
        { "t_nl_obelisk_1", { kind::gap_obelisk, "t_metal_floor", { 27, 18, 28, 19 }, { 27, 18, 28, 19 }, -1, false, false, false } },
        { "t_nl_obelisk_2", { kind::gap_obelisk, "t_metal_floor", { 27, 18, 28, 19 }, { 27, 18, 28, 19 }, -1, false, false, false } },
        { "t_nl_obelisk_3", { kind::gap_obelisk, "t_metal_floor", { 27, 18, 28, 19 }, { 27, 18, 28, 19 }, -1, false, false, false } },
        { "t_sunkenhelicopter_rotor", { kind::gap_rotor, "t_metal_floor", { 6, 28, 7, 29 }, { 6, 28, 7, 29 }, -1, false, false, false } },
        { "t_bullettrailer_swall_wheels", { kind::gap_trailerwheel, "t_metal_floor", { 6, 28, 7, 29 }, { 6, 28, 7, 29 }, -1, false, false, false } },
        { "t_railroad_tie", { kind::gap_tie_h, "t_railroad_tie", { 5, 14, 6, 15 }, { 5, 14, 6, 15 }, -1, true, false, false } },
        { "t_railroad_tie_d", { kind::gap_tie_diag, "t_railroad_tie_d", { 5, 14, 6, 15 }, { 5, 14, 6, 15 }, -1, false, false, false } },
        { "t_railroad_tie_d1", { kind::gap_tie_diag, "t_railroad_tie_d1", { 9, 14, 10, 15 }, { 9, 14, 10, 15 }, -1, false, false, false } },
        { "t_railroad_tie_d2", { kind::gap_tie_diag_reverse, "t_railroad_tie_d2", { 9, 14, 10, 15 }, { 9, 14, 10, 15 }, -1, false, false, false } },
        { "t_railroad_tie_h", { kind::gap_tie_h, "t_railroad_tie_h", { 5, 14, 6, 15 }, { 5, 14, 6, 15 }, -1, false, false, false } },
        { "t_railroad_tie_v", { kind::gap_tie_v, "t_railroad_tie_v", { 5, 14, 6, 15 }, { 5, 14, 6, 15 }, -1, false, false, false } },
        { "t_railroad_track", { kind::gap_track_h, "t_railroad_track", { 1, 14, 2, 15 }, { 1, 14, 2, 15 }, -1, true, false, false } },
        { "t_railroad_track_d", { kind::gap_track_diag, "t_railroad_track_d", { 1, 14, 2, 15 }, { 1, 14, 2, 15 }, -1, false, false, false } },
        { "t_railroad_track_d1", { kind::gap_track_diag, "t_railroad_track_d1", { 1, 14, 2, 15 }, { 1, 14, 2, 15 }, -1, false, false, false } },
        { "t_railroad_track_d2", { kind::gap_track_diag_reverse, "t_railroad_track_d2", { 1, 14, 2, 15 }, { 1, 14, 2, 15 }, -1, false, false, false } },
        { "t_railroad_track_d_on_tie", { kind::gap_track_diag, "t_railroad_track_d_on_tie", { 9, 14, 10, 15 }, { 9, 14, 10, 15 }, -1, false, false, false } },
        { "t_railroad_track_h", { kind::gap_track_h, "t_railroad_track_h", { 1, 14, 2, 15 }, { 1, 14, 2, 15 }, -1, false, false, false } },
        { "t_railroad_track_h_on_tie", { kind::gap_track_h, "t_railroad_track_h_on_tie", { 9, 14, 10, 15 }, { 9, 14, 10, 15 }, -1, false, false, false } },
        { "t_railroad_track_on_tie", { kind::gap_track_h, "t_railroad_track_on_tie", { 9, 14, 10, 15 }, { 9, 14, 10, 15 }, -1, true, false, false } },
        { "t_railroad_track_recessed", { kind::gap_track_h, "t_railroad_track", { 1, 14, 2, 15 }, { 1, 14, 2, 15 }, -1, true, false, false } },
        { "t_railroad_track_small", { kind::gap_track_h, "t_railroad_track_small", { 3, 4, 4, 5 }, { 3, 4, 4, 5 }, -1, true, false, false } },
        { "t_railroad_track_small_d", { kind::gap_track_diag, "t_railroad_track_small_d", { 3, 4, 4, 5 }, { 3, 4, 4, 5 }, -1, false, false, false } },
        { "t_railroad_track_v", { kind::gap_track_v, "t_railroad_track_v", { 1, 14, 2, 15 }, { 1, 14, 2, 15 }, -1, false, false, false } },
        { "t_railroad_track_v_on_tie", { kind::gap_track_v, "t_railroad_track_v_on_tie", { 9, 14, 10, 15 }, { 9, 14, 10, 15 }, -1, false, false, false } },
        { "f_dirtmound_pile_harvest", { kind::prop_mound_mid, "t_dirt", { 11, 5, 12, 6 }, { 11, 5, 12, 6 }, -1, false, false, false } },
        { "f_dirtmound_pile_mature", { kind::prop_mound_mid, "t_dirt", { 11, 5, 12, 6 }, { 11, 5, 12, 6 }, -1, false, false, false } },
        { "f_dirtmound_pile_seed", { kind::prop_mound_mid, "t_dirt", { 11, 5, 12, 6 }, { 11, 5, 12, 6 }, -1, false, false, false } },
        { "f_dirtmound_pile_seedling", { kind::prop_mound_mid, "t_dirt", { 11, 5, 12, 6 }, { 11, 5, 12, 6 }, -1, false, false, false } },
        { "f_dirtmound_shallow_harvest", { kind::prop_mound_short, "t_dirt", { 11, 5, 12, 6 }, { 11, 5, 12, 6 }, -1, false, false, false } },
        { "f_dirtmound_shallow_mature", { kind::prop_mound_short, "t_dirt", { 11, 5, 12, 6 }, { 11, 5, 12, 6 }, -1, false, false, false } },
        { "f_dirtmound_shallow_seed", { kind::prop_mound_short, "t_dirt", { 11, 5, 12, 6 }, { 11, 5, 12, 6 }, -1, false, false, false } },
        { "f_dirtmound_shallow_seedling", { kind::prop_mound_short, "t_dirt", { 11, 5, 12, 6 }, { 11, 5, 12, 6 }, -1, false, false, false } },
        { "f_LIXA_machinery_electronic", { kind::prop_rack, "t_machinery_electronic", { 15, 16, 17, 18 }, { 8, 9, 23, 21 }, 1, false, false, false } },
        { "f_LIXA_unfold_barrier", { kind::prop_barrier, "t_metal_floor", { 15, 3, 17, 5 }, { 15, 3, 17, 5 }, -1, false, false, false } },
        { "f_alien_anemone", { kind::prop_anemone, "f_alien_anemone", { 16, 24, 18, 26 }, { 16, 24, 18, 26 }, -1, false, false, false } },
        { "f_atm", { kind::prop_kiosk, "t_atm", { 14, 26, 16, 28 }, { 9, 10, 22, 19 }, 1, false, false, false } },
        { "f_atm_off", { kind::prop_kiosk, "t_atm", { 14, 26, 16, 28 }, { 9, 10, 22, 19 }, 1, false, false, false } },
        { "f_balthazar_server", { kind::prop_rack, "t_machinery_electronic", { 15, 16, 17, 18 }, { 8, 9, 23, 21 }, 1, false, false, false } },
        { "f_battlefield_cross", { kind::prop_memorial, "f_statue", { 14, 19, 15, 20 }, { 14, 19, 15, 20 }, -1, false, false, false } },
        { "f_beach_log", { kind::prop_log, "t_trunk", { 16, 14, 18, 16 }, { 16, 14, 18, 16 }, -1, false, false, false } },
        { "f_beanbag", { kind::prop_cushion, "f_armchair", { 15, 21, 17, 23 }, { 15, 21, 17, 23 }, -1, false, false, false } },
        { "f_beaver_dam", { kind::prop_dam, "t_trunk", { 16, 14, 18, 16 }, { 16, 14, 18, 16 }, -1, false, false, false } },
        { "f_bike_rack", { kind::prop_bike, "t_metal_floor", { 15, 3, 17, 5 }, { 15, 3, 17, 5 }, -1, false, false, false } },
        { "f_bullettrailer_toilet", { kind::toilet, "f_toilet", { 16, 18, 17, 19 }, { 16, 18, 17, 19 }, -1, false, false, false } },
        { "f_chest_minifreezer", { kind::chest_freezer, "f_glass_fridge", { 13, 23, 15, 25 }, { 13, 23, 15, 25 }, -1, false, false, false } },
        { "f_console_broken_table", { kind::prop_terminal, "t_console_broken", { 18, 19, 20, 21 }, { 7, 3, 24, 19 }, 1, false, false, false } },
        { "f_dirtmound_pile", { kind::prop_mound_mid, "t_dirtmound", { 16, 24, 18, 26 }, { 16, 24, 18, 26 }, -1, false, false, false } },
        { "f_dirtmound_shallow", { kind::prop_mound_short, "t_dirtmound", { 16, 24, 18, 26 }, { 16, 24, 18, 26 }, -1, false, false, false } },
        { "f_dirtmound_tall", { kind::prop_mound_tall, "t_dirtmound", { 16, 24, 18, 26 }, { 16, 24, 18, 26 }, -1, false, false, false } },
        { "f_exam_chair", { kind::prop_medical_chair, "f_autodoc", { 9, 7, 11, 9 }, { 9, 7, 11, 9 }, -1, false, false, false } },
        { "f_exodii_locator_antenna", { kind::prop_antenna, "f_TV_antenna", { 15, 20, 17, 22 }, { 15, 20, 17, 22 }, -1, false, false, false } },
        { "f_firefly_terrarium", { kind::udp_glass_cabinet, "f_glass_cabinet", { 16, 4, 18, 6 }, { 16, 4, 18, 6 }, -1, false, false, false } },
        { "f_hd_compressor_unit", { kind::prop_motor, "t_sewage_pump", { 15, 10, 17, 12 }, { 15, 10, 17, 12 }, -1, false, false, false } },
        { "f_hoist_chain", { kind::prop_pulley, "t_palisade_pulley", { 15, 3, 17, 5 }, { 15, 3, 17, 5 }, -1, false, false, false } },
        { "f_hoist_pulley", { kind::prop_pulley, "t_palisade_pulley", { 15, 3, 17, 5 }, { 15, 3, 17, 5 }, -1, false, false, false } },
        { "f_hoist_rope", { kind::prop_pulley, "t_palisade_pulley", { 15, 3, 17, 5 }, { 15, 3, 17, 5 }, -1, false, false, false } },
        { "f_lighthouse_light", { kind::prop_lantern, "f_floor_lamp", { 10, 7, 12, 9 }, { 10, 7, 12, 9 }, -1, false, false, false } },
        { "f_m224_mortar", { kind::prop_mortar, "t_metal_floor", { 15, 3, 17, 5 }, { 15, 3, 17, 5 }, -1, false, false, false } },
        { "f_makeshift_brazier", { kind::prop_bucket, "bucket", { 12, 12, 14, 14 }, { 12, 12, 14, 14 }, -1, false, false, false } },
        { "f_metal_detector", { kind::prop_detector, "t_metal_floor", { 15, 3, 17, 5 }, { 15, 3, 17, 5 }, -1, false, false, false } },
        { "f_minifreezer", { kind::mini_fridge, "f_fridge", { 12, 28, 13, 29 }, { 12, 28, 13, 29 }, -1, false, false, false } },
        { "f_nuclear_fuel_cell", { kind::prop_column_machine, "t_machinery_heavy", { 16, 13, 18, 15 }, { 16, 13, 18, 15 }, -1, false, false, false } },
        { "f_oxygen_concentrator", { kind::prop_motor, "t_sewage_pump", { 15, 10, 17, 12 }, { 15, 10, 17, 12 }, -1, false, false, false } },
        { "f_parkour_bars", { kind::prop_overheadbars, "t_monkey_bars", { 15, 16, 17, 18 }, { 15, 16, 17, 18 }, -1, false, false, false } },
        { "f_screw_press", { kind::prop_press, "f_hydraulic_press", { 15, 16, 17, 18 }, { 15, 16, 17, 18 }, -1, false, false, false } },
        { "f_sea_anemone", { kind::prop_anemone, "f_sea_anemone", { 15, 22, 17, 24 }, { 15, 22, 17, 24 }, -1, false, false, false } },
        { "f_sea_sponge", { kind::prop_sponge, "f_sea_sponge", { 18, 23, 20, 25 }, { 18, 23, 20, 25 }, -1, false, false, false } },
        { "f_stack_plank", { kind::udp_planks_short, "f_coffee_table", { 21, 14, 23, 16 }, { 21, 14, 23, 16 }, -1, false, false, false } },
        { "f_torah_ark", { kind::cabinet, "f_wardrobe", { 16, 3, 18, 5 }, { 16, 3, 18, 5 }, -1, false, false, false } },
        { "f_training_dummy_heavy", { kind::udp_stone_statue, "f_statue", { 14, 19, 15, 20 }, { 14, 19, 15, 20 }, -1, false, false, false } },
        { "f_training_dummy_light", { kind::udp_stone_statue, "f_statue", { 14, 19, 15, 20 }, { 14, 19, 15, 20 }, -1, false, false, false } },
        { "f_vent_cold_air2_blast", { kind::prop_vent_grate, "f_vent_cold_air2_blast", { 16, 11, 18, 13 }, { 16, 11, 18, 13 }, -1, false, false, false } },
        { "f_vent_cold_air2_stream", { kind::prop_vent_grate, "f_vent_cold_air2_stream", { 24, 16, 26, 18 }, { 24, 16, 26, 18 }, -1, false, false, false } },
        { "f_vent_hot_air2_blast", { kind::prop_vent_grate, "f_vent_hot_air2_blast", { 16, 11, 18, 13 }, { 16, 11, 18, 13 }, -1, false, false, false } },
        { "f_vent_hot_air2_stream", { kind::prop_vent_grate, "f_vent_hot_air2_stream", { 16, 20, 18, 22 }, { 16, 20, 18, 22 }, -1, false, false, false } },
        { "f_vent_rad_leak", { kind::prop_vent_grate, "f_vent_rad_leak", { 25, 6, 27, 8 }, { 25, 6, 27, 8 }, -1, false, false, false } },
        { "f_vent_toxic_belch", { kind::prop_vent_grate, "f_vent_toxic_belch", { 15, 17, 17, 19 }, { 15, 17, 17, 19 }, -1, false, false, false } },
        { "f_vent_toxic_leak", { kind::prop_vent_grate, "f_vent_toxic_leak", { 16, 17, 18, 19 }, { 16, 17, 18, 19 }, -1, false, false, false } },
        { "f_vitrified_armchair", { kind::armchair, "t_metal_floor", { 15, 3, 17, 5 }, { 15, 3, 17, 5 }, -1, false, false, true } },
        { "f_vitrified_bathtub", { kind::bathtub, "t_metal_floor", { 15, 3, 17, 5 }, { 15, 3, 17, 5 }, -1, false, false, true } },
        { "f_vitrified_bed", { kind::bed, "t_metal_floor", { 15, 3, 17, 5 }, { 15, 3, 17, 5 }, -1, false, false, true } },
        { "f_vitrified_bench", { kind::bench, "t_metal_floor", { 15, 3, 17, 5 }, { 15, 3, 17, 5 }, -1, false, false, true } },
        { "f_vitrified_birdbath", { kind::udp_birdbath, "t_metal_floor", { 15, 3, 17, 5 }, { 15, 3, 17, 5 }, -1, false, false, true } },
        { "f_vitrified_bookcase", { kind::rack, "t_metal_floor", { 15, 3, 17, 5 }, { 15, 3, 17, 5 }, -1, false, false, true } },
        { "f_vitrified_bookcase_talker", { kind::rack, "t_metal_floor", { 15, 3, 17, 5 }, { 15, 3, 17, 5 }, -1, false, false, true } },
        { "f_vitrified_box", { kind::crate, "t_metal_floor", { 15, 3, 17, 5 }, { 15, 3, 17, 5 }, -1, false, false, true } },
        { "f_vitrified_chair", { kind::chair, "t_metal_floor", { 15, 3, 17, 5 }, { 15, 3, 17, 5 }, -1, false, false, true } },
        { "f_vitrified_counter", { kind::counter, "t_metal_floor", { 15, 3, 17, 5 }, { 15, 3, 17, 5 }, -1, false, false, true } },
        { "f_vitrified_cupboard", { kind::cupboard, "t_metal_floor", { 15, 3, 17, 5 }, { 15, 3, 17, 5 }, -1, false, false, true } },
        { "f_vitrified_desk", { kind::desk, "t_metal_floor", { 15, 3, 17, 5 }, { 15, 3, 17, 5 }, -1, false, false, true } },
        { "f_vitrified_dishwasher", { kind::dishwasher, "t_metal_floor", { 15, 3, 17, 5 }, { 15, 3, 17, 5 }, -1, false, false, true } },
        { "f_vitrified_doll", { kind::udp_impaled, "t_metal_floor", { 15, 3, 17, 5 }, { 15, 3, 17, 5 }, -1, false, false, true } },
        { "f_vitrified_dresser", { kind::dresser, "t_metal_floor", { 15, 3, 17, 5 }, { 15, 3, 17, 5 }, -1, false, false, true } },
        { "f_vitrified_dryer", { kind::washer, "t_metal_floor", { 15, 3, 17, 5 }, { 15, 3, 17, 5 }, -1, false, false, true } },
        { "f_vitrified_fireplace", { kind::fireplace, "t_metal_floor", { 15, 3, 17, 5 }, { 15, 3, 17, 5 }, -1, false, false, true } },
        { "f_vitrified_firering", { kind::udp_fire_ring, "t_metal_floor", { 15, 3, 17, 5 }, { 15, 3, 17, 5 }, -1, false, false, true } },
        { "f_vitrified_floor_lamp", { kind::floor_lamp, "t_metal_floor", { 15, 3, 17, 5 }, { 15, 3, 17, 5 }, -1, false, false, true } },
        { "f_vitrified_fridge", { kind::fridge, "t_metal_floor", { 15, 3, 17, 5 }, { 15, 3, 17, 5 }, -1, false, false, true } },
        { "f_vitrified_locker", { kind::locker, "t_metal_floor", { 15, 3, 17, 5 }, { 15, 3, 17, 5 }, -1, false, false, true } },
        { "f_vitrified_oven", { kind::oven, "t_metal_floor", { 15, 3, 17, 5 }, { 15, 3, 17, 5 }, -1, false, false, true } },
        { "f_vitrified_planter", { kind::planter, "t_metal_floor", { 15, 3, 17, 5 }, { 15, 3, 17, 5 }, -1, false, false, true } },
        { "f_vitrified_rack", { kind::rack, "t_metal_floor", { 15, 3, 17, 5 }, { 15, 3, 17, 5 }, -1, false, false, true } },
        { "f_vitrified_shower", { kind::udp_shower, "t_metal_floor", { 15, 3, 17, 5 }, { 15, 3, 17, 5 }, -1, false, false, true } },
        { "f_vitrified_sink", { kind::sink, "t_metal_floor", { 15, 3, 17, 5 }, { 15, 3, 17, 5 }, -1, false, false, true } },
        { "f_vitrified_sofa", { kind::sofa, "t_metal_floor", { 15, 3, 17, 5 }, { 15, 3, 17, 5 }, -1, false, false, true } },
        { "f_vitrified_table", { kind::table, "t_metal_floor", { 15, 3, 17, 5 }, { 15, 3, 17, 5 }, -1, false, false, true } },
        { "f_vitrified_toilet", { kind::toilet, "t_metal_floor", { 15, 3, 17, 5 }, { 15, 3, 17, 5 }, -1, false, false, true } },
        { "f_vitrified_washer", { kind::washer, "t_metal_floor", { 15, 3, 17, 5 }, { 15, 3, 17, 5 }, -1, false, false, true } },
        { "f_vitrified_water_heater", { kind::udp_water_heater, "t_metal_floor", { 15, 3, 17, 5 }, { 15, 3, 17, 5 }, -1, false, false, true } },
        { "f_web_up", { kind::prop_pulley, "t_palisade_pulley", { 15, 3, 17, 5 }, { 15, 3, 17, 5 }, -1, false, false, false } },
        { "t_avgas_pump", { kind::prop_fuel, "t_diesel_pump", { 17, 27, 19, 29 }, { 8, 8, 21, 16 }, 5, false, false, false } },
        { "t_avgas_pump_smashed", { kind::prop_fuel_broken, "t_diesel_pump_smashed", { 12, 27, 14, 29 }, { 20, 7, 22, 9 }, -1, false, false, false } },
        { "t_bark_wall_broken", { kind::prop_ruinedwall, "t_bark_wall_broken", { 13, 12, 15, 14 }, { 13, 12, 15, 14 }, -1, true, false, false } },
        { "t_barndoor", { kind::prop_pulley, "t_barndoor", { 15, 3, 17, 5 }, { 15, 3, 17, 5 }, -1, false, false, false } },
        { "t_beehive_natural", { kind::prop_hive, "f_hay", { 7, 12, 9, 14 }, { 7, 12, 9, 14 }, -1, false, false, false } },
        { "t_boom_barrier_lowered", { kind::prop_boom, "t_metal_floor", { 15, 3, 17, 5 }, { 15, 3, 17, 5 }, -1, true, false, false } },
        { "t_brick_oven", { kind::prop_forge, "t_brick_wall", { 15, 23, 17, 25 }, { 15, 23, 17, 25 }, -1, false, false, false } },
        { "t_brick_oven_struct", { kind::prop_forge, "t_brick_wall", { 15, 23, 17, 25 }, { 15, 23, 17, 25 }, -1, false, false, false } },
        { "t_buffer_stop", { kind::prop_buffer, "t_buffer_stop", { 16, 12, 18, 14 }, { 16, 12, 18, 14 }, -1, true, false, false } },
        { "t_card_LIXA", { kind::prop_card, "t_card_industrial", { 13, 25, 15, 27 }, { 9, 10, 22, 22 }, 1, false, true, false } },
        { "t_card_LIXA_2", { kind::prop_card, "t_card_industrial", { 13, 25, 15, 27 }, { 9, 10, 22, 22 }, 1, false, true, false } },
        { "t_card_LIXA_3", { kind::prop_card, "t_card_industrial", { 13, 25, 15, 27 }, { 9, 10, 22, 22 }, 1, false, true, false } },
        { "t_card_LIXA_mil", { kind::prop_card, "t_card_industrial", { 13, 25, 15, 27 }, { 9, 10, 22, 22 }, 1, false, true, false } },
        { "t_card_artisans", { kind::prop_card, "t_card_industrial", { 13, 25, 15, 27 }, { 9, 10, 22, 22 }, 1, false, true, false } },
        { "t_card_fp", { kind::prop_card, "t_card_fp", { 16, 13, 18, 15 }, { 9, 10, 22, 22 }, 1, false, true, false } },
        { "t_card_industrial", { kind::prop_card, "t_card_industrial", { 13, 25, 15, 27 }, { 9, 10, 22, 22 }, 1, false, true, false } },
        { "t_card_military", { kind::prop_card, "t_card_military", { 13, 25, 15, 27 }, { 9, 10, 22, 22 }, 1, false, true, false } },
        { "t_card_reader_broken", { kind::prop_card, "t_card_reader_broken", { 13, 25, 15, 27 }, { 9, 10, 22, 22 }, 1, false, true, false } },
        { "t_card_robofac", { kind::prop_card, "t_card_robofac", { 14, 13, 16, 15 }, { 9, 10, 22, 22 }, 1, false, true, false } },
        { "t_card_science", { kind::prop_card, "t_card_science", { 13, 25, 15, 27 }, { 9, 10, 22, 22 }, 1, false, true, false } },
        { "t_card_science_maintenance_blue", { kind::prop_card, "t_card_industrial", { 13, 25, 15, 27 }, { 9, 10, 22, 22 }, 1, false, true, false } },
        { "t_card_science_maintenance_green", { kind::prop_card, "t_card_industrial", { 13, 25, 15, 27 }, { 9, 10, 22, 22 }, 1, false, true, false } },
        { "t_card_science_maintenance_yellow", { kind::prop_card, "t_card_industrial", { 13, 25, 15, 27 }, { 9, 10, 22, 22 }, 1, false, true, false } },
        { "t_card_science_medical_red", { kind::prop_card, "t_card_industrial", { 13, 25, 15, 27 }, { 9, 10, 22, 22 }, 1, false, true, false } },
        { "t_card_science_mu", { kind::prop_card, "t_card_industrial", { 13, 25, 15, 27 }, { 9, 10, 22, 22 }, 1, false, true, false } },
        { "t_card_science_mutagen_cyan", { kind::prop_card, "t_card_industrial", { 13, 25, 15, 27 }, { 9, 10, 22, 22 }, 1, false, true, false } },
        { "t_card_science_mutagen_green", { kind::prop_card, "t_card_industrial", { 13, 25, 15, 27 }, { 9, 10, 22, 22 }, 1, false, true, false } },
        { "t_card_science_mutagen_pink", { kind::prop_card, "t_card_industrial", { 13, 25, 15, 27 }, { 9, 10, 22, 22 }, 1, false, true, false } },
        { "t_card_science_security_black", { kind::prop_card, "t_card_industrial", { 13, 25, 15, 27 }, { 9, 10, 22, 22 }, 1, false, true, false } },
        { "t_card_science_security_magenta", { kind::prop_card, "t_card_industrial", { 13, 25, 15, 27 }, { 9, 10, 22, 22 }, 1, false, true, false } },
        { "t_card_science_security_yellow", { kind::prop_card, "t_card_industrial", { 13, 25, 15, 27 }, { 9, 10, 22, 22 }, 1, false, true, false } },
        { "t_card_science_transport_1", { kind::prop_card, "t_card_industrial", { 13, 25, 15, 27 }, { 9, 10, 22, 22 }, 1, false, true, false } },
        { "t_card_science_visitor", { kind::prop_card, "t_card_industrial", { 13, 25, 15, 27 }, { 9, 10, 22, 22 }, 1, false, true, false } },
        { "t_cattle_feeder", { kind::prop_basin, "t_metal_floor", { 15, 3, 17, 5 }, { 15, 3, 17, 5 }, -1, false, false, false } },
        { "t_crossbuck_metal", { kind::prop_crossbuck, "t_crossbuck_metal", { 16, 10, 18, 12 }, { 16, 10, 18, 12 }, -1, false, false, false } },
        { "t_crossbuck_wood", { kind::prop_crossbuck, "t_crossbuck_wood", { 15, 6, 17, 8 }, { 15, 6, 17, 8 }, -1, false, false, false } },
        { "t_cvdmachine", { kind::prop_rack, "t_cvdmachine", { 18, 3, 20, 5 }, { 18, 3, 20, 5 }, -1, false, false, false } },
        { "t_diesel_pump", { kind::prop_fuel, "t_diesel_pump", { 17, 27, 19, 29 }, { 8, 8, 21, 16 }, 5, false, false, false } },
        { "t_diesel_pump_a", { kind::prop_fuel, "t_diesel_pump_a", { 17, 27, 19, 29 }, { 8, 8, 21, 16 }, 5, false, false, false } },
        { "t_diesel_pump_smashed", { kind::prop_fuel_broken, "t_diesel_pump_smashed", { 12, 27, 14, 29 }, { 20, 7, 22, 9 }, -1, false, false, false } },
        { "t_drill_string", { kind::prop_pipe, "t_sewage_pipe", { 15, 16, 17, 18 }, { 15, 16, 17, 18 }, -1, false, false, false } },
        { "t_drystone_wall_half", { kind::prop_halfwall, "t_drystone_wall_half", { 13, 10, 15, 12 }, { 13, 10, 15, 12 }, -1, true, false, false } },
        { "t_elevator_control", { kind::prop_elev, "t_elevator_control", { 15, 18, 17, 20 }, { 12, 6, 19, 25 }, 1, false, true, false } },
        { "t_elevator_control_no_roof", { kind::prop_elev, "t_elevator_control", { 15, 18, 17, 20 }, { 12, 6, 19, 25 }, 1, false, true, false } },
        { "t_elevator_control_off", { kind::prop_elev, "t_elevator_control_off", { 15, 16, 17, 18 }, { 12, 6, 19, 25 }, 1, false, true, false } },
        { "t_elevator_control_off_no_roof", { kind::prop_elev, "t_elevator_control", { 15, 18, 17, 20 }, { 12, 6, 19, 25 }, 1, false, true, false } },
        { "t_elevator_control_robofac_down", { kind::prop_elev, "t_elevator_control_robofac_down", { 14, 13, 16, 15 }, { 12, 6, 19, 25 }, 1, false, true, false } },
        { "t_elevator_control_robofac_up", { kind::prop_elev, "t_elevator_control_robofac_up", { 14, 13, 16, 15 }, { 12, 6, 19, 25 }, 1, false, true, false } },
        { "t_fence_barbed", { kind::prop_barbed, "t_fence_barbed", { 5, 15, 7, 17 }, { 5, 15, 7, 17 }, -1, true, false, false } },
        { "t_fence_rope", { kind::prop_ropefence, "t_fence_rope", { 17, 15, 19, 17 }, { 17, 15, 19, 17 }, -1, true, false, false } },
        { "t_fence_wire", { kind::prop_wire, "t_fence_wire", { 14, 6, 16, 8 }, { 14, 6, 16, 8 }, -1, true, false, false } },
        { "t_gas_pump", { kind::prop_fuel, "t_gas_pump", { 17, 27, 19, 29 }, { 8, 8, 21, 16 }, 5, false, false, false } },
        { "t_gas_pump_a", { kind::prop_fuel, "t_gas_pump_a", { 17, 27, 19, 29 }, { 8, 8, 21, 16 }, 5, false, false, false } },
        { "t_gas_pump_smashed", { kind::prop_fuel_broken, "t_gas_pump_smashed", { 12, 27, 14, 29 }, { 20, 7, 22, 9 }, -1, false, false, false } },
        { "t_gates_boom_barrier", { kind::prop_lever, "t_gates_control_metal", { 10, 4, 12, 6 }, { 10, 4, 12, 6 }, -1, false, true, false } },
        { "t_gates_control_brick", { kind::prop_winch, "t_gates_control_brick", { 19, 23, 21, 25 }, { 19, 23, 21, 25 }, -1, false, true, false } },
        { "t_gates_control_brick_lab", { kind::prop_winch, "t_gates_control_brick_lab", { 16, 24, 18, 26 }, { 16, 24, 18, 26 }, -1, false, true, false } },
        { "t_gates_control_concrete", { kind::prop_lever, "t_gates_control_concrete", { 19, 3, 21, 5 }, { 19, 3, 21, 5 }, -1, false, true, false } },
        { "t_gates_control_concrete_lab", { kind::prop_lever, "t_gates_control_concrete_lab", { 15, 4, 17, 6 }, { 15, 4, 17, 6 }, -1, false, true, false } },
        { "t_gates_control_metal", { kind::prop_lever, "t_gates_control_metal", { 10, 4, 12, 6 }, { 10, 4, 12, 6 }, -1, false, true, false } },
        { "t_gates_control_metal_lab", { kind::prop_lever, "t_gates_control_metal_lab", { 10, 4, 12, 6 }, { 10, 4, 12, 6 }, -1, false, true, false } },
        { "t_gates_mech_control", { kind::prop_winch, "t_gates_mech_control", { 19, 23, 21, 25 }, { 19, 23, 21, 25 }, -1, false, true, false } },
        { "t_gates_mech_control_lab", { kind::prop_winch, "t_gates_mech_control_lab", { 17, 25, 19, 27 }, { 17, 25, 19, 27 }, -1, false, true, false } },
        { "t_improvised_shelter", { kind::prop_shelter, "t_improvised_shelter", { 14, 9, 16, 11 }, { 14, 9, 16, 11 }, -1, false, false, false } },
        { "t_intercom", { kind::prop_intercom, "t_intercom", { 12, 25, 14, 27 }, { 9, 7, 22, 24 }, 1, false, true, false } },
        { "t_intercom_balthazar", { kind::prop_intercom, "t_intercom", { 12, 25, 14, 27 }, { 9, 7, 22, 24 }, 1, false, true, false } },
        { "t_jp8_pump", { kind::prop_fuel, "t_jp8_pump", { 17, 27, 19, 29 }, { 8, 8, 21, 16 }, 5, false, false, false } },
        { "t_jp8_pump_smashed", { kind::prop_fuel_broken, "t_jp8_pump_smashed", { 12, 27, 14, 29 }, { 20, 7, 22, 9 }, -1, false, false, false } },
        { "t_leanto", { kind::prop_lean_to, "t_leanto", { 15, 19, 16, 20 }, { 15, 19, 16, 20 }, -1, false, false, false } },
        { "t_missile", { kind::prop_column_machine, "t_missile", { 18, 15, 20, 17 }, { 18, 15, 20, 17 }, -1, false, false, false } },
        { "t_missile_exploded", { kind::prop_scrap, "t_missile_exploded", { 16, 13, 18, 15 }, { 16, 13, 18, 15 }, -1, false, false, false } },
        { "t_monkey_bars", { kind::prop_overheadbars, "t_monkey_bars", { 15, 16, 17, 18 }, { 15, 16, 17, 18 }, -1, false, false, false } },
        { "t_nanofab_body", { kind::prop_rack, "t_nanofab_body", { 18, 24, 20, 26 }, { 8, 9, 23, 21 }, 1, false, false, false } },
        { "t_nm_cartilage", { kind::prop_cartilage, "t_nm_cartilage", { 9, 17, 11, 19 }, { 9, 17, 11, 19 }, -1, false, false, false } },
        { "t_nuclear_reactor", { kind::prop_column_machine, "t_machinery_heavy", { 16, 13, 18, 15 }, { 16, 13, 18, 15 }, -1, false, false, false } },
        { "t_palisade_pulley", { kind::prop_pulley, "t_palisade_pulley", { 15, 3, 17, 5 }, { 15, 3, 17, 5 }, -1, false, false, false } },
        { "t_palisade_pulley_wood", { kind::prop_pulley, "t_palisade_pulley", { 15, 3, 17, 5 }, { 15, 3, 17, 5 }, -1, false, false, false } },
        { "t_pedestal_temple", { kind::prop_pedestal, "t_pedestal_temple", { 15, 5, 18, 6 }, { 9, 11, 23, 22 }, 3, false, false, false } },
        { "t_pedestal_wyrm", { kind::prop_pedestal, "t_pedestal_wyrm", { 15, 5, 18, 6 }, { 9, 11, 23, 22 }, 3, false, false, false } },
        { "t_ponywall", { kind::prop_halfwall, "t_ponywall", { 13, 24, 15, 26 }, { 13, 24, 15, 26 }, -1, true, false, false } },
        { "t_portcullis", { kind::prop_portcullis, "t_portcullis", { 15, 13, 17, 15 }, { 15, 13, 17, 15 }, -1, true, false, false } },
        { "t_quietfarm_border_fence", { kind::prop_chainmesh, "t_bars", { 7, 13, 9, 15 }, { 7, 13, 9, 15 }, -1, true, false, false } },
        { "t_radio_controls", { kind::prop_terminal, "t_radio_controls", { 18, 19, 20, 21 }, { 7, 3, 24, 19 }, 1, false, false, false } },
        { "t_railroad_crossing_signal", { kind::prop_crossing, "t_railroad_crossing_signal", { 16, 10, 18, 12 }, { 16, 10, 18, 12 }, -1, false, false, false } },
        { "t_reb_cage", { kind::prop_cage, "t_reb_cage", { 18, 16, 20, 18 }, { 18, 16, 20, 18 }, -1, false, false, false } },
        { "t_recycler", { kind::prop_recycler, "t_recycler", { 22, 4, 24, 6 }, { 7, 10, 24, 24 }, 1, false, false, false } },
        { "t_retractable_gate_l", { kind::prop_chainmesh, "t_retractable_gate_l", { 10, 15, 12, 17 }, { 10, 15, 12, 17 }, -1, true, false, false } },
        { "t_rootcellar", { kind::prop_hatch, "t_rootcellar", { 16, 10, 18, 12 }, { 4, 4, 27, 27 }, 1, false, false, false } },
        { "t_sewage_pipe", { kind::prop_pipe, "t_sewage_pipe", { 15, 16, 17, 18 }, { 15, 16, 17, 18 }, -1, false, false, false } },
        { "t_sewage_pump", { kind::prop_motor, "t_sewage_pump", { 15, 10, 17, 12 }, { 15, 10, 17, 12 }, -1, false, false, false } },
        { "t_slide", { kind::prop_slide, "t_slide", { 13, 3, 15, 5 }, { 13, 3, 15, 5 }, -1, false, false, false } },
        { "t_slot_machine", { kind::prop_kiosk, "t_slot_machine", { 17, 19, 19, 21 }, { 9, 10, 22, 19 }, 1, false, false, false } },
        { "t_switchgear_s", { kind::prop_switchgear, "t_switchgear_s", { 8, 2, 23, 7 }, { 7, 2, 24, 30 }, 1, false, true, false } },
        { "t_splitrail_fence", { kind::prop_railfence, "t_splitrail_fence", { 20, 17, 22, 19 }, { 20, 17, 22, 19 }, -1, true, false, false } },
        { "t_stump", { kind::prop_stump, "t_stump", { 14, 26, 15, 28 }, { 14, 23, 16, 24 }, 0, false, false, false } },
        { "t_switch_even", { kind::prop_switch, "t_switch_even", { 16, 9, 18, 11 }, { 12, 11, 19, 21 }, 1, false, true, false } },
        { "t_switch_gb", { kind::prop_switch, "t_switch_gb", { 17, 9, 19, 11 }, { 12, 11, 19, 21 }, 1, false, true, false } },
        { "t_switch_rb", { kind::prop_switch, "t_switch_rb", { 16, 9, 18, 11 }, { 12, 11, 19, 21 }, 1, false, true, false } },
        { "t_switch_rg", { kind::prop_switch, "t_switch_rg", { 16, 9, 18, 11 }, { 12, 11, 19, 21 }, 1, false, true, false } },
        { "t_tarptent", { kind::prop_lean_to, "t_tarptent", { 14, 15, 16, 17 }, { 14, 15, 16, 17 }, -1, false, false, false } },
        { "t_ticket_machine", { kind::prop_kiosk, "t_ticket_machine", { 15, 23, 17, 25 }, { 9, 10, 22, 19 }, 1, false, false, false } },
        { "t_ticket_vendor", { kind::prop_kiosk, "t_ticket_vendor", { 15, 9, 17, 11 }, { 9, 10, 22, 19 }, 1, false, false, false } },
        { "t_truss_pillar", { kind::prop_cage, "t_reb_cage", { 18, 16, 20, 18 }, { 18, 16, 20, 18 }, -1, false, false, false } },
        { "t_underwater_drill_string", { kind::prop_pipe, "t_sewage_pipe", { 15, 16, 17, 18 }, { 15, 16, 17, 18 }, -1, false, false, false } },
        { "t_vitrified_bars", { kind::prop_portcullis, "t_metal_floor", { 15, 3, 17, 5 }, { 15, 3, 17, 5 }, -1, true, false, true } },
        { "t_vitrified_chickenwire_fence", { kind::prop_chainmesh, "t_metal_floor", { 15, 3, 17, 5 }, { 15, 3, 17, 5 }, -1, true, false, true } },
        { "t_vitrified_door", { kind::prop_glassgate, "t_metal_floor", { 15, 3, 17, 5 }, { 15, 3, 17, 5 }, -1, true, false, true } },
        { "t_wall_burnt", { kind::prop_ruinedwall, "t_wall_log_broken", { 25, 9, 27, 11 }, { 25, 9, 27, 11 }, -1, true, false, false } },
        { "t_wall_log_broken", { kind::prop_ruinedwall, "t_wall_log_broken", { 25, 9, 27, 11 }, { 25, 9, 27, 11 }, -1, true, false, false } },
        { "t_wall_wattle_broken", { kind::prop_ruinedwall, "t_wall_wattle_broken", { 16, 25, 18, 27 }, { 16, 25, 18, 27 }, -1, true, false, false } },
        { "t_wall_wood_broken", { kind::prop_ruinedwall, "t_wall_wood_broken", { 12, 4, 14, 6 }, { 12, 4, 14, 6 }, -1, true, false, false } },
        { "t_water_dispenser", { kind::prop_bottle_cooler, "t_water_dispenser", { 8, 26, 10, 28 }, { 9, 18, 22, 25 }, 1, false, false, false } },
        { "t_water_pump", { kind::prop_manual_pump, "t_water_pump", { 15, 15, 17, 17 }, { 15, 15, 17, 17 }, -1, false, false, false } },
        { "t_wattle_fence", { kind::prop_railfence, "t_splitrail_fence", { 20, 17, 22, 19 }, { 20, 17, 22, 19 }, -1, true, false, false } },
    };
    const auto it = definitions.find( id );
    return it == definitions.end() ? nullptr : &it->second;
}

std::array<int, 4> world_prop_shell( const world_prop_definition &prop, unsigned part )
{
    // Use the lit areas of the two lenses, never the halo or the cast shadow.
    if( prop.shape == kind::prop_floodlight && ( part == 6 || part == 8 ) ) {
        return { 10, 17, 11, 17 };
    }
    if( prop.shape == kind::prop_gutter && part < 4 ) {
        return { 7, 1, 8, 4 };
    }
    if( prop.shape == kind::prop_drain && part < 4 && !prop.black_glass ) {
        return { 7, 1, 8, 4 };
    }
    if( prop.shape == kind::prop_poured_wall && part >= 2 ) {
        return { 12, 4, 13, 6 };
    }
    if( prop.shape == kind::prop_windshield && part != 5 ) {
        return { 0, 2, 1, 27 };
    }
    if( prop.shape == kind::prop_fresnel && part < 4 ) {
        return { 3, 1, 6, 2 };
    }
    if( prop.shape == kind::gap_backboard_wall ) {
        if( part == 1 ) { return { 10, 10, 11, 11 }; }
        if( part == 2 ) { return { 21, 12, 22, 13 }; }
    }
    if( prop.shape == kind::gap_backboard ) {
        if( part == 2 ) { return { 10, 10, 11, 11 }; }
        if( part == 3 ) { return { 21, 12, 22, 13 }; }
    }
    if( prop.shape == kind::gap_conveyor && std::string( prop.art ) == "t_conveyor" && part >= 1 ) {
        return { 1, 1, 2, 2 };
    }
    if( prop.shape == kind::gap_cvd && std::string( prop.art ) == "t_cvdbody" && part >= 2 ) {
        return { 1, 4, 2, 5 };
    }
    if( prop.shape == kind::gap_pot ) {
        if( part == 0 ) { return { 14, 28, 18, 30 }; } // terracotta wall
        if( part == 1 ) { return { 14, 27, 15, 28 }; } // raised ceramic rim
        return { 14, 29, 15, 30 }; // dark earthy interior
    }
    if( prop.shape == kind::gap_sandbox && std::string( prop.art ) == "t_sandbox" && part >= 1 ) {
        return { 11, 24, 12, 25 };
    }
    if( ( prop.shape == kind::gap_track_diag || prop.shape == kind::gap_track_diag_reverse ) && std::string( prop.art ) == "t_railroad_track_d" && part >= 22 ) {
        return { 1, 15, 2, 16 };
    }
    if( ( prop.shape == kind::gap_track_diag || prop.shape == kind::gap_track_diag_reverse ) && std::string( prop.art ) == "t_railroad_track_d1" && part >= 22 ) {
        return { 1, 15, 2, 16 };
    }
    if( ( prop.shape == kind::gap_track_diag || prop.shape == kind::gap_track_diag_reverse ) && std::string( prop.art ) == "t_railroad_track_d2" && part >= 22 ) {
        return { 1, 15, 2, 16 };
    }
    if( ( prop.shape == kind::gap_track_diag || prop.shape == kind::gap_track_diag_reverse ) && std::string( prop.art ) == "t_railroad_track_d_on_tie" && part >= 22 ) {
        return { 1, 15, 2, 16 };
    }
    if( ( prop.shape == kind::gap_track_diag || prop.shape == kind::gap_track_diag_reverse ) && std::string( prop.art ) == "t_railroad_track_small_d" && part >= 22 ) {
        return { 1, 1, 2, 2 };
    }
    if( prop.shape == kind::gap_track_h && std::string( prop.art ) == "t_railroad_track" && part >= 2 ) {
        return { 1, 15, 2, 16 };
    }
    if( prop.shape == kind::gap_track_h && std::string( prop.art ) == "t_railroad_track_h" && part >= 2 ) {
        return { 1, 15, 2, 16 };
    }
    if( prop.shape == kind::gap_track_h && std::string( prop.art ) == "t_railroad_track_h_on_tie" && part >= 2 ) {
        return { 1, 15, 2, 16 };
    }
    if( prop.shape == kind::gap_track_h && std::string( prop.art ) == "t_railroad_track_on_tie" && part >= 2 ) {
        return { 1, 15, 2, 16 };
    }
    if( prop.shape == kind::gap_track_h && std::string( prop.art ) == "t_railroad_track_small" && part >= 2 ) {
        return { 1, 1, 2, 2 };
    }
    if( prop.shape == kind::gap_track_v && std::string( prop.art ) == "t_railroad_track_v" && part >= 2 ) {
        return { 1, 15, 2, 16 };
    }
    if( prop.shape == kind::gap_track_v && std::string( prop.art ) == "t_railroad_track_v_on_tie" && part >= 2 ) {
        return { 1, 15, 2, 16 };
    }
    if( prop.shape == kind::gap_trailerwheel && std::string( prop.art ) == "t_metal_floor" && part >= 1 ) {
        return { 1, 1, 2, 2 };
    }
    switch( prop.shape ) {
        case kind::udp_turbine_vent:
            if( part == 3 ) { return { 18, 20, 18, 21 }; } // recessed drum
            if( part == 4 || part == 5 ) { return { 13, 17, 15, 17 }; } // curved crown
            if( part >= 6 ) { return { 12, 20, 13, 21 }; } // bright louver face
            return { 13, 28, 15, 29 }; // galvanized duct
        case kind::prop_switchgear:
            return part == 2 ? std::array<int, 4>{ 8, 29, 25, 31 } : prop.shell;
        case kind::prop_telecom_cabinet:
        case kind::prop_telecom_cabinet_damaged:
            return part >= 5 ? std::array<int, 4>{ 3, 30, 5, 30 } : prop.shell;
        case kind::prop_fuel:
            return part == 2 ? std::array<int, 4>{ 16, 4, 18, 6 } : prop.shell;
        case kind::prop_fuel_broken:
            return part == 2 ? std::array<int, 4>{ 20, 7, 22, 9 } : prop.shell;
        case kind::prop_bottle_cooler:
            return part >= 2 ? std::array<int, 4>{ 19, 15, 21, 17 } : prop.shell;
        case kind::prop_crossbuck:
        case kind::prop_crossing:
            // The original sign strokes are one pixel wide. Only use the white paint.
            return part == 1 || part == 2 ? std::array<int, 4>{ 10, 1, 10, 1 } : prop.shell;
        default:
            return prop.shell;
    }
}

namespace
{
// Local coordinates are in tiles. These pieces also supply the picking bounds.
// Source sprites contain painted walls, ground shadows and direction arrows;
// only the material rectangles in the prop table are sampled.
static std::vector<part> terrain_kit( kind shape )
{
    std::vector<part> pieces;
    const auto box = [&]( float x, float z, float w, float d, float lo, float hi ) {
        pieces.push_back( { x, z, w, d, lo, hi } );
    };
    const auto post = [&]( float x, float z, float diameter, float lo, float hi ) {
        pieces.push_back( { x, z, diameter, diameter, lo, hi, true } );
    };
    const auto oval = [&]( float x, float z, float w, float d, float lo, float hi ) {
        box( x, z, w, d, lo, hi );
        pieces.back().sphere = true;
    };
    const auto rim = [&]( float size, float edge, float lo, float hi ) {
        for( float s : { -1.f, 1.f } ) {
            box( s * ( size - edge ) / 2, 0, edge, size, lo, hi );
            box( 0, s * ( size - edge ) / 2, size - 2 * edge, edge, lo, hi );
        }
    };
    const auto ring = [&]( float x, float z, float diameter, float lo, float hi ) {
        post( x, z, diameter, lo, hi );
        pieces.back().hollow = true;
        pieces.back().horizontal = true; // Opening faces the sky.
        pieces.back().inner = .78f;
    };
    switch( shape ) {
        case kind::prop_fallen_log:
            pieces.push_back( { 0, 0, .37f, .99f, 0, .37f, true, false, true } );
            post( .08f, -.18f, .095f, .29f, .45f );
            post( -.12f, .24f, .07f, .24f, .36f );
            break;
        case kind::prop_stud_wall:
        case kind::prop_lattice_wall:
            for( float x : { -.45f, 0.f, .45f } ) {
                box( x, 0, .09f, .15f, 0, x == 0 ? 1.18f : 1.04f );
            }
            box( 0, 0, 1, .16f, 0, .09f );
            if( shape == kind::prop_lattice_wall ) {
                for( int i = 0; i < 10; ++i ) {
                    box( 0, i % 2 ? -.085f : .085f, 1, .038f, .09f + .085f * i, .15f + .085f * i );
                }
                box( 0, 0, 1, .19f, .09f, .38f );
            } else {
                box( 0, 0, 1, .16f, .88f, .96f );
                box( 0, .09f, .07f, .04f, -.11f, 1.06f );
                pieces.back().roll = 45.f;
            }
            break;
        case kind::prop_masonry:
            box( 0, 0, 1, .23f, 0, .76f );
            box( -.205f, 0, .59f, .225f, .76f, .96f );
            box( .297f, 0, .395f, .225f, .76f, .91f );
            box( -.26f, 0, .33f, .22f, .96f, 1.15f );
            break;
        case kind::prop_log_wall:
            for( int i = 0; i < 5; ++i ) {
                const float y = i * .195f;
                box( 0, 0, 1, .23f, y, y + .166f );
                box( 0, 0, 1, .18f, y + .166f, y + .195f );
            }
            break;
        case kind::prop_poured_wall:
            box( 0, 0, 1, .27f, 0, .78f );
            box( -.28f, 0, .44f, .27f, .78f, .86f );
            for( float x : { -.42f, -.14f, .14f, .42f } ) {
                post( x, 0, .032f, .76f, 1.25f + x * .12f );
            }
            box( 0, .016f, .91f, .026f, 1, 1.03f );
            break;
        case kind::prop_sheet_wall:
            box( 0, 0, 1, .08f, 0, .89f );
            for( float x : { -.43f, .43f } ) {
                box( x, 0, .075f, .145f, 0, 1.16f );
            }
            for( int i = -3; i <= 3; ++i ) {
                box( .12f * i, .045f, .05f, .04f, .02f, .88f );
            }
            break;
        case kind::prop_irradiator:
            box( 0, 0, .80f, .80f, .21f, .28f );
            box( 0, 0, .95f, .95f, 0, .21f );
            rim( .96f, .072f, .21f, .38f );
            for( float x : { -.445f, .445f } ) {
                for( float z : { -.445f, .445f } ) {
                    post( x, z, .108f, .36f, .49f );
                }
            }
            break;
        case kind::prop_floodlight:
            post( 0, 0, .055f, .18f, 1.58f );
            for( float s : { -1.f, 1.f } ) {
                box( s * .152f, .07f, .045f, .058f, -.036f, .54f );
                pieces.back().roll = s * 32.f;
            }
            box( 0, -.16f, .05f, .37f, 0, .06f );
            box( 0, 0, .75f, .05f, 1.38f, 1.43f );
            for( float x : { -.225f, .225f } ) {
                box( x, 0, .34f, .16f, 1.43f, 1.69f );
                box( x, .087f, .28f, .022f, 1.46f, 1.66f );
            }
            break;
        case kind::prop_optics:
            box( 0, 0, .93f, .85f, 0, .87f );
            box( 0, .367f, .74f, .166f, .86f, 1.26f );
            box( 0, -.10f, .81f, .64f, .87f, 1.42f );
            ring( 0, -.1f, .58f, 1.42f, 1.54f );
            post( 0, -.1f, .38f, 1.42f, 1.5f );
            break;
        case kind::prop_steel_frame:
        case kind::prop_windshield:
            for( float x : { -.455f, .455f } ) {
                box( x, 0, .09f, .17f, 0, 2.2f );
            }
            box( 0, 0, .82f, .17f, 2.09f, 2.2f );
            box( 0, 0, .82f, .15f, 0, .73f );
            box( 0, 0, .88f, .23f, .73f, .8f );
            if( shape == kind::prop_windshield ) {
                box( 0, 0, .82f, .033f, .8f, 2.09f );
                box( 0, 0, .048f, .09f, .8f, 2.09f );
            }
            break;
        case kind::prop_raised_gate:
            for( int i = -2; i <= 2; ++i ) {
                post( .2f * i, 0, .196f, 1.88f, 2.2f );
            }
            box( 0, .09f, 1, .055f, 1.95f, 2.06f );
            break;
        case kind::prop_climbing_line:
            post( 0, -.29f, .043f, .13f, 2.2f );
            for( int i = 0; i < 6; ++i ) {
                oval( 0, -.29f, .087f, .083f, .10f + i * .35f, .20f + i * .35f );
            }
            break;
        case kind::prop_boulders:
            oval( -.21f, .14f, .57f, .66f, -.09f, .67f );
            oval( .23f, -.18f, .51f, .58f, -.05f, .84f );
            oval( .23f, .29f, .42f, .36f, -.06f, .33f );
            break;
        case kind::prop_scaffold_end:
        case kind::prop_scaffold:
        case kind::prop_scaffold_through: {
            const float height = shape == kind::prop_scaffold_end ? .94f : 2.2f;
            for( float x : { -.43f, .43f } ) {
                for( float z : { -.43f, .43f } ) {
                    post( x, z, .065f, 0, height );
                }
                box( x, 0, .047f, .87f, height - .11f, height - .06f );
            }
            if( shape != kind::prop_scaffold_end ) {
                for( int i = 0; i < 7; ++i ) {
                    box( 0, -.43f, .86f, .043f, .22f + i * .30f, .26f + i * .30f );
                }
                for( float angle : { -23.f, 23.f } ) {
                    box( 0, .43f, .036f, .04f, .01f, 2.19f );
                    pieces.back().roll = angle;
                }
            }
            if( shape != kind::prop_scaffold ) {
                box( 0, -.43f, .86f, .04f, .82f, .87f );
                rim( .96f, .115f, -.03f, .06f );
            }
            break;
        }
        case kind::prop_roof_frame:
            rim( 1.f, .086f, -.10f, .065f );
            rim( .84f, .035f, -.015f, .03f );
            break;
        case kind::prop_fence_stake:
            post( 0, 0, .105f, 0, 1.24f );
            break;
        case kind::prop_wattle_posts:
            for( int i = -2; i <= 2; ++i ) {
                post( .2f * i, 0, .062f, 0, 1.12f - .038f * std::abs( i ) );
            }
            break;
        case kind::prop_gutter:
        case kind::prop_drain:
            for( float z : { -.118f, .118f } ) {
                box( 0, z, 1, .025f, -.02f, .145f );
                box( 0, z, 1, .047f, .14f, .16f );
            }
            if( shape == kind::prop_drain ) {
                for( float x : { -.30f, .30f } ) {
                    box( x, 0, .40f, .22f, -.01f, .042f );
                }
                ring( 0, 0, .225f, -.07f, .065f );
            } else {
                box( 0, 0, 1, .22f, -.01f, .042f );
            }
            break;
        case kind::prop_shallow:
        case kind::prop_straw:
        case kind::prop_cache_pit:
            oval( 0, 0, .61f, .59f, -.31f, -.237f );
            if( shape == kind::prop_cache_pit ) {
                post( .12f, -.11f, .11f, -.25f, -.11f );
                post( .12f, -.11f, .125f, -.12f, -.09f );
            }
            break;
        case kind::prop_pit_heap:
            for( int i = -1; i <= 1; ++i ) {
                oval( i * .04f, .20f * i, .69f, .27f, -.32f, -.12f + .034f * i );
            }
            break;
        case kind::prop_pit_points:
        case kind::prop_pit_bridge:
        case kind::prop_pit_bridge_points:
        case kind::prop_pit_bridge_glass:
            if( shape != kind::prop_pit_points ) {
                for( float x : { -.091f, .091f } ) {
                    box( x, 0, .177f, 1, -.058f, .018f );
                }
            }
            if( shape != kind::prop_pit_bridge ) {
                for( int i = -1; i <= 1; ++i ) {
                    for( int j = -1; j <= 1; ++j ) {
                        post( .22f * i, .22f * j, .068f, -.88f, -.47f + i * .046f - j * .035f );
                    }
                }
            }
            break;
        case kind::prop_slope_lip:
            for( float x : { -.46f, .46f } ) {
                oval( x, 0, .08f, 1, -.13f, .067f );
            }
            break;
        case kind::prop_earth_slope:
            // GPU rendering and ray hits use a continuous incline.
            box( 0, 0, 1, 1, 0, 2.2f );
            break;
        case kind::prop_heap:
            oval( 0, 0, .98f, .94f, -.24f, .47f );
            oval( .07f, -.06f, .62f, .62f, .15f, .54f );
            break;
        case kind::prop_mushrooms:
        case kind::prop_mycelium:
            oval( 0, 0, .96f, .94f, -.24f, .34f );
            if( shape == kind::prop_mushrooms ) {
                for( int i = -1; i <= 1; ++i ) {
                    const float x = i * .235f;
                    const float z = i == 0 ? -.12f : .11f;
                    const float y = .64f - .16f * std::abs( i );
                    post( x, z, .09f, .17f, y );
                    oval( x, z, .34f, .31f, y - .037f, y + .12f );
                }
            } else {
                oval( -.15f, -.04f, .57f, .56f, .12f, .67f );
                oval( .18f, .12f, .41f, .42f, .15f, .49f );
            }
            break;
        case kind::prop_manhole:
            rim( 1.f, .112f, -.08f, 0 );
            for( float x : { -.34f, .34f } ) {
                for( float z : { -.34f, .34f } ) {
                    box( x, z, .14f, .14f, -.075f, -.001f );
                }
            }
            ring( 0, 0, .985f, -.13f, .034f );
            ring( 0, 0, .82f, -.34f, -.12f );
            for( float x : { -.16f, .16f } ) {
                post( x, -.27f, .033f, -.82f, 0 );
            }
            for( int i = 0; i < 3; ++i ) {
                box( 0, -.27f, .32f, .035f, -.16f - i * .27f, -.13f - i * .27f );
            }
            break;
        case kind::prop_burrow_hill:
        case kind::prop_den:
        case kind::prop_small_den:
        case kind::prop_resin_arch: {
            const float s = shape == kind::prop_small_den ? .48f : 1.f;
            const float h = shape == kind::prop_burrow_hill ? 1.18f :
                            shape == kind::prop_resin_arch ? 2.2f : .64f * s;
            for( float sign : { -1.f, 1.f } ) {
                oval( sign * .35f * s, 0, .30f * s, .91f * s, -.08f, h * .91f );
            }
            oval( 0, 0, .94f * s, .89f * s, h * .57f, h );
            if( shape != kind::prop_resin_arch ) {
                oval( 0, -.2f * s, .83f * s, .6f * s, -.06f, h * .81f );
            }
            break;
        }
        case kind::prop_dock_frame:
            rim( 1.f, .12f, 0, .14f );
            box( 0, 0, .10f, .76f, 0, .12f );
            break;
        case kind::prop_girder:
        case kind::prop_beam: {
            const float w = shape == kind::prop_girder ? .52f : .275f;
            for( float z : { -.32f * w, .32f * w } ) {
                box( 0, z, w, .046f, .075f, 2.125f );
            }
            box( 0, 0, .055f, .64f * w, .075f, 2.125f );
            for( float y : { 0.f, 2.125f } ) {
                box( 0, 0, w + .14f, w + .12f, y, y + .075f );
            }
            for( float x : { -.38f * w, .38f * w } ) {
                for( float z : { -.5f * w, .5f * w } ) {
                    post( x, z, .047f, .075f, .108f );
                }
            }
            break;
        }
        case kind::prop_brain:
            oval( 0, 0, .62f, .62f, -.06f, .73f );
            for( float x : { -.209f, .209f } ) {
                oval( x, 0, .54f, .91f, .29f, 1.09f );
                for( int i = -1; i <= 1; ++i ) {
                    oval( x, i * .25f, .45f, .36f, .71f, 1.18f - .09f * std::abs( i ) );
                }
            }
            break;
        case kind::prop_maw:
            box( 0, -.19f, 1, .24f, 0, 2.2f );
            for( int i = 0; i < 12; ++i ) {
                const float a = .52359878f * i;
                oval( .35f * std::sin( a ), .02f, .24f, .31f,
                      .93f + .46f * std::cos( a ), 1.27f + .46f * std::cos( a ) );
            }
            break;
        case kind::prop_crystal:
            post( 0, 0, .54f, 0, 2.2f );
            for( float x : { -.26f, .26f } ) {
                box( x, 0, .18f, .25f, 0, 1.28f + x );
                pieces.back().roll = x * -24.f;
            }
            break;
        case kind::prop_fresnel:
            box( 0, 0, 1, .28f, 0, .65f );
            box( 0, 0, 1, .28f, 1.85f, 2.2f );
            for( float x : { -.46f, .46f } ) {
                box( x, 0, .08f, .26f, .65f, 1.85f );
            }
            for( int i = -4; i <= 4; ++i ) {
                const float y = 1.25f + i * .133f;
                box( 0, 0, .84f, .42f - .05f * std::abs( i ), y - .066f, y + .066f );
            }
            break;
        default:
            break;
    }
    return pieces;
}

const std::vector<part> *world_prop_parts( kind shape )
{
    if( shape >= kind::prop_fallen_log && shape <= kind::prop_fresnel ) {
        static const auto kits = [] {
            std::array<std::vector<part>, static_cast<int>( kind::prop_fresnel ) -
                       static_cast<int>( kind::prop_fallen_log ) + 1> result;
            for( size_t i = 0; i < result.size(); ++i ) {
                result[i] = terrain_kit( static_cast<kind>( static_cast<int>( kind::prop_fallen_log ) + i ) );
            }
            return result;
        }();
        return &kits[static_cast<int>( shape ) - static_cast<int>( kind::prop_fallen_log )];
    }
    switch( shape ) {
        case kind::gap_pot: {
            static const std::vector<part> geometry{
                { 0, 0, .24f, .24f, 0, .297f, true }, // tapered ceramic body
                { 0, 0, .37f, .37f, .267f, .34f, true, false, false, true, .78f },
                { 0, 0, .287f, .287f, .296f, .315f, true } // recessed soil
            };
            return &geometry;
        }
        case kind::gap_hedge_low: {
            static const std::vector<part> geometry{
                { -0.25f, -0.12f, 0.53f, 0.58f, 0, 0.77f, false, false, false, false, 0.6f, 0, true },
                { -0.25f, 0.12f, 0.53f, 0.58f, 0, 0.77f, false, false, false, false, 0.6f, 0, true },
                { 0.25f, -0.12f, 0.53f, 0.58f, 0, 0.77f, false, false, false, false, 0.6f, 0, true },
                { 0.25f, 0.12f, 0.53f, 0.58f, 0, 0.77f, false, false, false, false, 0.6f, 0, true },
                { 0, 0, 0.94f, 0.58f, 0.15f, 0.57f }
            };
            return &geometry;
        }
        case kind::gap_hedge_high: {
            static const std::vector<part> geometry{
                { -0.24f, -0.12f, 0.58f, 0.68f, 0, 0.8f, false, false, false, false, 0.6f, 0, true },
                { -0.24f, -0.12f, 0.58f, 0.68f, 0.55f, 1.35f, false, false, false, false, 0.6f, 0, true },
                { -0.24f, -0.12f, 0.58f, 0.68f, 1.05f, 1.85f, false, false, false, false, 0.6f, 0, true },
                { -0.24f, 0.12f, 0.58f, 0.68f, 0, 0.8f, false, false, false, false, 0.6f, 0, true },
                { -0.24f, 0.12f, 0.58f, 0.68f, 0.55f, 1.35f, false, false, false, false, 0.6f, 0, true },
                { -0.24f, 0.12f, 0.58f, 0.68f, 1.05f, 1.85f, false, false, false, false, 0.6f, 0, true },
                { 0.24f, -0.12f, 0.58f, 0.68f, 0, 0.8f, false, false, false, false, 0.6f, 0, true },
                { 0.24f, -0.12f, 0.58f, 0.68f, 0.55f, 1.35f, false, false, false, false, 0.6f, 0, true },
                { 0.24f, -0.12f, 0.58f, 0.68f, 1.05f, 1.85f, false, false, false, false, 0.6f, 0, true },
                { 0.24f, 0.12f, 0.58f, 0.68f, 0, 0.8f, false, false, false, false, 0.6f, 0, true },
                { 0.24f, 0.12f, 0.58f, 0.68f, 0.55f, 1.35f, false, false, false, false, 0.6f, 0, true },
                { 0.24f, 0.12f, 0.58f, 0.68f, 1.05f, 1.85f, false, false, false, false, 0.6f, 0, true },
                { 0, 0, 0.9f, 0.56f, 0.2f, 1.55f }
            };
            return &geometry;
        }
        case kind::gap_fungus: {
            static const std::vector<part> geometry{
                { 0, 0, 0.72f, 0.72f, 0, 0.73f, false, false, false, false, 0.6f, 0, true },
                { -0.28f, -0.18f, 0.45f, 0.45f, 0, 0.48f, false, false, false, false, 0.6f, 0, true },
                { 0.25f, -0.18f, 0.43f, 0.43f, 0, 0.56f, false, false, false, false, 0.6f, 0, true },
                { 0.17f, 0.27f, 0.48f, 0.48f, 0, 0.39f, false, false, false, false, 0.6f, 0, true },
                { -0.25f, 0.24f, 0.43f, 0.43f, 0, 0.45f, false, false, false, false, 0.6f, 0, true }
            };
            return &geometry;
        }
        case kind::gap_wreck: {
            static const std::vector<part> geometry{
                { -0.19f, 0, 0.66f, 0.45f, 0.02f, 0.28f, false, false, false, false, 0.6f, 14.0f },
                { 0.18f, 0.12f, 0.47f, 0.27f, 0.08f, 0.47f, false, false, false, false, 0.6f, -34.0f },
                { 0, -0.27f, 0.83f, 0.1f, 0.06f, 0.3f, false, false, false, false, 0.6f, 8.0f },
                { 0.27f, -0.16f, 0.18f, 0.18f, 0.03f, 0.3f, true },
                { -0.27f, 0.25f, 0.39f, 0.18f, 0.06f, 0.17f, false, false, false, false, 0.6f, -13.0f }
            };
            return &geometry;
        }
        case kind::gap_bollard: {
            static const std::vector<part> geometry{
                { 0, 0, 0.25f, 0.25f, 0, 0.09f, true },
                { 0, 0, 0.14f, 0.14f, 0.09f, 0.97f, true },
                { 0, 0, 0.16f, 0.16f, 0.94f, 1.04f, true }
            };
            return &geometry;
        }
        case kind::gap_backboard: {
            static const std::vector<part> geometry{
                { 0, -0.32f, 0.11f, 0.11f, 0, 2.63f },
                { 0, -0.16f, 0.09f, 0.46f, 2.43f, 2.53f },
                { 0, 0.04f, 0.92f, 0.07f, 2.18f, 2.86f },
                { 0, 0.25f, 0.35f, 0.35f, 2.23f, 2.28f, true, false, false, true, 0.84f }
            };
            return &geometry;
        }
        case kind::gap_backboard_wall: {
            static const std::vector<part> geometry{
                { 0, -0.39f, 0.17f, 0.24f, 2.23f, 2.66f },
                { 0, -0.21f, 0.9f, 0.07f, 2.13f, 2.81f },
                { 0, 0.02f, 0.35f, 0.35f, 2.18f, 2.23f, true, false, false, true, 0.84f }
            };
            return &geometry;
        }
        case kind::gap_sandbox: {
            static const std::vector<part> geometry{
                { 0, 0, 0.83f, 0.83f, 0.015f, 0.105f },
                { -0.45f, 0, 0.1f, 0.98f, 0, 0.22f },
                { 0.45f, 0, 0.1f, 0.98f, 0, 0.22f },
                { 0, -0.45f, 0.8f, 0.1f, 0, 0.22f },
                { 0, 0.45f, 0.8f, 0.1f, 0, 0.22f }
            };
            return &geometry;
        }
        case kind::gap_oven_base: {
            static const std::vector<part> geometry{
                { 0, 0, 0.96f, 0.86f, 0, 0.15f },
                { -0.37f, 0, 0.22f, 0.86f, 0.15f, 0.68f },
                { 0.37f, 0, 0.22f, 0.86f, 0.15f, 0.68f },
                { 0, -0.32f, 0.56f, 0.22f, 0.15f, 0.68f },
                { 0, 0, 0.96f, 0.86f, 0.68f, 0.79f }
            };
            return &geometry;
        }
        case kind::gap_conveyor: {
            static const std::vector<part> geometry{
                { 0, 0, 1.0f, 0.72f, 0.65f, 0.74f },
                { 0, -0.39f, 1.0f, 0.06f, 0.61f, 0.8f },
                { 0, 0.39f, 1.0f, 0.06f, 0.61f, 0.8f },
                { -0.4f, -0.29f, 0.075f, 0.075f, 0, 0.65f },
                { -0.4f, 0.29f, 0.075f, 0.075f, 0, 0.65f },
                { 0.4f, -0.29f, 0.075f, 0.075f, 0, 0.65f },
                { 0.4f, 0.29f, 0.075f, 0.075f, 0, 0.65f },
                { -0.42f, 0, 0.08f, 0.7f, 0.7f, 0.78f, true, false, true },
                { -0.21f, 0, 0.08f, 0.7f, 0.7f, 0.78f, true, false, true },
                { 0, 0, 0.08f, 0.7f, 0.7f, 0.78f, true, false, true },
                { 0.21f, 0, 0.08f, 0.7f, 0.7f, 0.78f, true, false, true },
                { 0.42f, 0, 0.08f, 0.7f, 0.7f, 0.78f, true, false, true }
            };
            return &geometry;
        }
        case kind::gap_well: {
            static const std::vector<part> geometry{
                { 0, 0, 0.83f, 0.83f, 0, 0.54f, true, false, false, true, 0.73f },
                { 0, 0, 0.89f, 0.89f, 0.54f, 0.62f, true },
                { 0, 0, 0.61f, 0.06f, 0.62f, 0.67f }
            };
            return &geometry;
        }
        case kind::gap_woodwell: {
            static const std::vector<part> geometry{
                { 0, 0, 0.83f, 0.83f, 0, 0.6f, true, false, false, true, 0.73f },
                { -0.38f, 0, 0.1f, 0.1f, 0.57f, 1.78f },
                { 0.38f, 0, 0.1f, 0.1f, 0.57f, 1.78f },
                { 0, 0, 0.88f, 0.12f, 1.72f, 1.81f },
                { 0, 0, 0.47f, 0.14f, 1.18f, 1.35f, true, false, true }
            };
            return &geometry;
        }
        case kind::gap_cvd: {
            static const std::vector<part> geometry{
                { 0, 0, 0.92f, 0.84f, 0, 1.78f },
                { 0, 0, 0.97f, 0.89f, 1.78f, 1.88f },
                { 0, 0.43f, 0.64f, 0.06f, 0.8f, 1.54f },
                { 0, 0.47f, 0.47f, 0.04f, 0.94f, 1.38f },
                { 0.32f, 0.45f, 0.11f, 0.07f, 0.33f, 0.62f }
            };
            return &geometry;
        }
        case kind::gap_shutter: {
            static const std::vector<part> geometry{
                { 0, 0, 0.96f, 0.12f, 0, 0.13f },
                { 0, 0, 0.96f, 0.12f, 2.12f, 2.25f },
                { -0.45f, 0, 0.08f, 0.12f, 0.13f, 2.12f },
                { 0.45f, 0, 0.08f, 0.12f, 0.13f, 2.12f },
                { 0, 0, 0.86f, 0.16f, 0.15f, 0.24f },
                { 0, 0, 0.86f, 0.16f, 0.31f, 0.4f },
                { 0, 0, 0.86f, 0.16f, 0.47f, 0.56f },
                { 0, 0, 0.86f, 0.16f, 0.63f, 0.72f },
                { 0, 0, 0.86f, 0.16f, 0.79f, 0.88f },
                { 0, 0, 0.86f, 0.16f, 0.95f, 1.04f },
                { 0, 0, 0.86f, 0.16f, 1.11f, 1.2f },
                { 0, 0, 0.86f, 0.16f, 1.27f, 1.36f },
                { 0, 0, 0.86f, 0.16f, 1.43f, 1.52f },
                { 0, 0, 0.86f, 0.16f, 1.59f, 1.68f },
                { 0, 0, 0.86f, 0.16f, 1.75f, 1.84f },
                { 0, 0, 0.86f, 0.16f, 1.91f, 2.0f }
            };
            return &geometry;
        }
        case kind::gap_milker: {
            static const std::vector<part> geometry{
                { 0, 0, 0.65f, 0.58f, 0.12f, 0.69f, true },
                { 0, 0, 0.7f, 0.63f, 0.69f, 0.77f, true },
                { -0.31f, 0, 0.12f, 0.12f, 0.05f, 0.91f },
                { 0.3f, 0, 0.12f, 0.12f, 0.05f, 0.91f },
                { 0, 0, 0.41f, 0.38f, 0.78f, 1.15f },
                { 0.26f, 0.22f, 0.18f, 0.18f, 0.03f, 0.4f, true }
            };
            return &geometry;
        }
        case kind::gap_apiary: {
            static const std::vector<part> geometry{
                { 0, 0, 0.72f, 0.64f, 0.13f, 0.38f },
                { 0, 0, 0.72f, 0.64f, 0.4f, 0.66f },
                { 0, 0, 0.72f, 0.64f, 0.68f, 0.94f },
                { 0, 0, 0.8f, 0.71f, 0.94f, 1.04f },
                { 0, 0.33f, 0.43f, 0.06f, 0.13f, 0.19f },
                { -0.27f, 0, 0.09f, 0.55f, 0, 0.13f },
                { 0.27f, 0, 0.09f, 0.55f, 0, 0.13f }
            };
            return &geometry;
        }
        case kind::gap_rebar: {
            static const std::vector<part> geometry{
                { -0.42f, -0.42f, 0.035f, 0.035f, 0, 1.25f },
                { -0.42f, 0.42f, 0.035f, 0.035f, 0, 1.25f },
                { -0.14f, -0.42f, 0.035f, 0.035f, 0, 1.25f },
                { -0.14f, 0.42f, 0.035f, 0.035f, 0, 1.25f },
                { 0.14f, -0.42f, 0.035f, 0.035f, 0, 1.25f },
                { 0.14f, 0.42f, 0.035f, 0.035f, 0, 1.25f },
                { 0.42f, -0.42f, 0.035f, 0.035f, 0, 1.25f },
                { 0.42f, 0.42f, 0.035f, 0.035f, 0, 1.25f },
                { -0.42f, -0.14f, 0.035f, 0.035f, 0, 1.25f },
                { -0.42f, 0.14f, 0.035f, 0.035f, 0, 1.25f },
                { 0.42f, -0.14f, 0.035f, 0.035f, 0, 1.25f },
                { 0.42f, 0.14f, 0.035f, 0.035f, 0, 1.25f },
                { 0, -0.42f, 0.89f, 0.035f, 0.15f, 0.185f },
                { 0, -0.42f, 0.89f, 0.035f, 0.55f, 0.585f },
                { 0, -0.42f, 0.89f, 0.035f, 0.95f, 0.985f },
                { 0, -0.42f, 0.89f, 0.035f, 1.2f, 1.235f },
                { 0, 0.42f, 0.89f, 0.035f, 0.15f, 0.185f },
                { 0, 0.42f, 0.89f, 0.035f, 0.55f, 0.585f },
                { 0, 0.42f, 0.89f, 0.035f, 0.95f, 0.985f },
                { 0, 0.42f, 0.89f, 0.035f, 1.2f, 1.235f },
                { -0.42f, 0, 0.035f, 0.89f, 0.15f, 0.185f },
                { -0.42f, 0, 0.035f, 0.89f, 0.55f, 0.585f },
                { -0.42f, 0, 0.035f, 0.89f, 0.95f, 0.985f },
                { -0.42f, 0, 0.035f, 0.89f, 1.2f, 1.235f },
                { 0.42f, 0, 0.035f, 0.89f, 0.15f, 0.185f },
                { 0.42f, 0, 0.035f, 0.89f, 0.55f, 0.585f },
                { 0.42f, 0, 0.035f, 0.89f, 0.95f, 0.985f },
                { 0.42f, 0, 0.035f, 0.89f, 1.2f, 1.235f }
            };
            return &geometry;
        }
        case kind::gap_obelisk: {
            static const std::vector<part> geometry{
                { 0, 0, 0.82f, 0.82f, 0, 0.16f },
                { 0, 0, 0.62f, 0.62f, 0.16f, 1.55f },
                { 0, 0, 0.46f, 0.46f, 1.55f, 1.84f },
                { 0, 0, 0.27f, 0.27f, 1.84f, 2.05f }
            };
            return &geometry;
        }
        case kind::gap_rotor: {
            static const std::vector<part> geometry{
                { 0, 0, 0.26f, 0.26f, 0, 0.36f, true },
                { 0, 0, 0.37f, 0.37f, 0.35f, 0.45f, true },
                { 0, 0, 0.13f, 1.6f, 0.36f, 0.42f },
                { 0, 0, 1.6f, 0.13f, 0.36f, 0.42f }
            };
            return &geometry;
        }
        case kind::gap_trailerwheel: {
            static const std::vector<part> geometry{
                { 0, -0.3f, 0.89f, 0.26f, 0.03f, 0.92f, true, false, true },
                { 0, -0.46f, 0.45f, 0.07f, 0.25f, 0.7f, true, false, true },
                { 0, 0, 1.0f, .12f, 0, 1.0f },
                { 0, 0, 1.0f, .12f, 1.75f, 2.2f },
                { -.43f, 0, .14f, .12f, 1.0f, 1.75f },
                { .43f, 0, .14f, .12f, 1.0f, 1.75f }
            };
            return &geometry;
        }
        case kind::gap_track_h: {
            static const std::vector<part> geometry{
                { 0, -0.29f, 1.0f, 0.065f, 0.14f, 0.23f },
                { 0, 0.29f, 1.0f, 0.065f, 0.14f, 0.23f },
                { -0.4f, 0, 0.13f, 0.85f, 0.035f, 0.14f },
                { -0.13f, 0, 0.13f, 0.85f, 0.035f, 0.14f },
                { 0.13f, 0, 0.13f, 0.85f, 0.035f, 0.14f },
                { 0.4f, 0, 0.13f, 0.85f, 0.035f, 0.14f }
            };
            return &geometry;
        }
        case kind::gap_track_v: {
            static const std::vector<part> geometry{
                { -0.29f, 0, 0.065f, 1.0f, 0.14f, 0.23f },
                { 0.29f, 0, 0.065f, 1.0f, 0.14f, 0.23f },
                { 0, -0.4f, 0.85f, 0.13f, 0.035f, 0.14f },
                { 0, -0.13f, 0.85f, 0.13f, 0.035f, 0.14f },
                { 0, 0.13f, 0.85f, 0.13f, 0.035f, 0.14f },
                { 0, 0.4f, 0.85f, 0.13f, 0.035f, 0.14f }
            };
            return &geometry;
        }
        case kind::gap_tie_h: {
            static const std::vector<part> geometry{
                { -0.4f, 0, 0.13f, 0.85f, 0.035f, 0.14f },
                { -0.13f, 0, 0.13f, 0.85f, 0.035f, 0.14f },
                { 0.13f, 0, 0.13f, 0.85f, 0.035f, 0.14f },
                { 0.4f, 0, 0.13f, 0.85f, 0.035f, 0.14f }
            };
            return &geometry;
        }
        case kind::gap_tie_v: {
            static const std::vector<part> geometry{
                { 0, -0.4f, 0.85f, 0.13f, 0.035f, 0.14f },
                { 0, -0.13f, 0.85f, 0.13f, 0.035f, 0.14f },
                { 0, 0.13f, 0.85f, 0.13f, 0.035f, 0.14f },
                { 0, 0.4f, 0.85f, 0.13f, 0.035f, 0.14f }
            };
            return &geometry;
        }
        case kind::gap_rebar_small: {
            static const std::vector<part> geometry{
                { -0.294f, -0.294f, 0.035f, 0.035f, 0, 0.8125f },
                { -0.294f, 0.294f, 0.035f, 0.035f, 0, 0.8125f },
                { -0.098f, -0.294f, 0.035f, 0.035f, 0, 0.8125f },
                { -0.098f, 0.294f, 0.035f, 0.035f, 0, 0.8125f },
                { 0.098f, -0.294f, 0.035f, 0.035f, 0, 0.8125f },
                { 0.098f, 0.294f, 0.035f, 0.035f, 0, 0.8125f },
                { 0.294f, -0.294f, 0.035f, 0.035f, 0, 0.8125f },
                { 0.294f, 0.294f, 0.035f, 0.035f, 0, 0.8125f },
                { -0.294f, -0.098f, 0.035f, 0.035f, 0, 0.8125f },
                { -0.294f, 0.098f, 0.035f, 0.035f, 0, 0.8125f },
                { 0.294f, -0.098f, 0.035f, 0.035f, 0, 0.8125f },
                { 0.294f, 0.098f, 0.035f, 0.035f, 0, 0.8125f },
                { 0, -0.294f, 0.89f, 0.035f, 0.0975f, 0.12025f },
                { 0, -0.294f, 0.89f, 0.035f, 0.3575f, 0.38025f },
                { 0, -0.294f, 0.89f, 0.035f, 0.6175f, 0.64025f },
                { 0, -0.294f, 0.89f, 0.035f, 0.78f, 0.80275f },
                { 0, 0.294f, 0.89f, 0.035f, 0.0975f, 0.12025f },
                { 0, 0.294f, 0.89f, 0.035f, 0.3575f, 0.38025f },
                { 0, 0.294f, 0.89f, 0.035f, 0.6175f, 0.64025f },
                { 0, 0.294f, 0.89f, 0.035f, 0.78f, 0.80275f },
                { -0.294f, 0, 0.035f, 0.89f, 0.0975f, 0.12025f },
                { -0.294f, 0, 0.035f, 0.89f, 0.3575f, 0.38025f },
                { -0.294f, 0, 0.035f, 0.89f, 0.6175f, 0.64025f },
                { -0.294f, 0, 0.035f, 0.89f, 0.78f, 0.80275f },
                { 0.294f, 0, 0.035f, 0.89f, 0.0975f, 0.12025f },
                { 0.294f, 0, 0.035f, 0.89f, 0.3575f, 0.38025f },
                { 0.294f, 0, 0.035f, 0.89f, 0.6175f, 0.64025f },
                { 0.294f, 0, 0.035f, 0.89f, 0.78f, 0.80275f }
            };
            return &geometry;
        }
        case kind::gap_track_diag: {
            static const std::vector<part> geometry{
                { -0.195f, -0.475f, 0.11f, 0.11f, 0.14f, 0.23f },
                { -0.13f, -0.41f, 0.11f, 0.11f, 0.14f, 0.23f },
                { -0.065f, -0.345f, 0.11f, 0.11f, 0.14f, 0.23f },
                { 0, -0.28f, 0.11f, 0.11f, 0.14f, 0.23f },
                { 0.065f, -0.215f, 0.11f, 0.11f, 0.14f, 0.23f },
                { 0.13f, -0.15f, 0.11f, 0.11f, 0.14f, 0.23f },
                { 0.195f, -0.085f, 0.11f, 0.11f, 0.14f, 0.23f },
                { 0.26f, -0.02f, 0.11f, 0.11f, 0.14f, 0.23f },
                { 0.325f, 0.045f, 0.11f, 0.11f, 0.14f, 0.23f },
                { 0.39f, 0.11f, 0.11f, 0.11f, 0.14f, 0.23f },
                { 0.455f, 0.175f, 0.11f, 0.11f, 0.14f, 0.23f },
                { -0.455f, -0.175f, 0.11f, 0.11f, 0.14f, 0.23f },
                { -0.39f, -0.11f, 0.11f, 0.11f, 0.14f, 0.23f },
                { -0.325f, -0.045f, 0.11f, 0.11f, 0.14f, 0.23f },
                { -0.26f, 0.02f, 0.11f, 0.11f, 0.14f, 0.23f },
                { -0.195f, 0.085f, 0.11f, 0.11f, 0.14f, 0.23f },
                { -0.13f, 0.15f, 0.11f, 0.11f, 0.14f, 0.23f },
                { -0.065f, 0.215f, 0.11f, 0.11f, 0.14f, 0.23f },
                { 0, 0.28f, 0.11f, 0.11f, 0.14f, 0.23f },
                { 0.065f, 0.345f, 0.11f, 0.11f, 0.14f, 0.23f },
                { 0.13f, 0.41f, 0.11f, 0.11f, 0.14f, 0.23f },
                { 0.195f, 0.475f, 0.11f, 0.11f, 0.14f, 0.23f },
                { -0.35f, 0.35f, 0.14f, 0.14f, 0.035f, 0.14f },
                { -0.2f, 0.2f, 0.14f, 0.14f, 0.035f, 0.14f },
                { -0.05f, 0.05f, 0.14f, 0.14f, 0.035f, 0.14f },
                { 0.1f, -0.1f, 0.14f, 0.14f, 0.035f, 0.14f },
                { 0.25f, -0.25f, 0.14f, 0.14f, 0.035f, 0.14f },
                { 0.4f, -0.4f, 0.14f, 0.14f, 0.035f, 0.14f }
            };
            return &geometry;
        }
        case kind::gap_track_diag_reverse: {
            static const std::vector<part> geometry{
                { -0.195f, 0.475f, 0.11f, 0.11f, 0.14f, 0.23f },
                { -0.13f, 0.41f, 0.11f, 0.11f, 0.14f, 0.23f },
                { -0.065f, 0.345f, 0.11f, 0.11f, 0.14f, 0.23f },
                { 0, 0.28f, 0.11f, 0.11f, 0.14f, 0.23f },
                { 0.065f, 0.215f, 0.11f, 0.11f, 0.14f, 0.23f },
                { 0.13f, 0.15f, 0.11f, 0.11f, 0.14f, 0.23f },
                { 0.195f, 0.085f, 0.11f, 0.11f, 0.14f, 0.23f },
                { 0.26f, 0.02f, 0.11f, 0.11f, 0.14f, 0.23f },
                { 0.325f, -0.045f, 0.11f, 0.11f, 0.14f, 0.23f },
                { 0.39f, -0.11f, 0.11f, 0.11f, 0.14f, 0.23f },
                { 0.455f, -0.175f, 0.11f, 0.11f, 0.14f, 0.23f },
                { -0.455f, 0.175f, 0.11f, 0.11f, 0.14f, 0.23f },
                { -0.39f, 0.11f, 0.11f, 0.11f, 0.14f, 0.23f },
                { -0.325f, 0.045f, 0.11f, 0.11f, 0.14f, 0.23f },
                { -0.26f, -0.02f, 0.11f, 0.11f, 0.14f, 0.23f },
                { -0.195f, -0.085f, 0.11f, 0.11f, 0.14f, 0.23f },
                { -0.13f, -0.15f, 0.11f, 0.11f, 0.14f, 0.23f },
                { -0.065f, -0.215f, 0.11f, 0.11f, 0.14f, 0.23f },
                { 0, -0.28f, 0.11f, 0.11f, 0.14f, 0.23f },
                { 0.065f, -0.345f, 0.11f, 0.11f, 0.14f, 0.23f },
                { 0.13f, -0.41f, 0.11f, 0.11f, 0.14f, 0.23f },
                { 0.195f, -0.475f, 0.11f, 0.11f, 0.14f, 0.23f },
                { -0.35f, -0.35f, 0.14f, 0.14f, 0.035f, 0.14f },
                { -0.2f, -0.2f, 0.14f, 0.14f, 0.035f, 0.14f },
                { -0.05f, -0.05f, 0.14f, 0.14f, 0.035f, 0.14f },
                { 0.1f, 0.1f, 0.14f, 0.14f, 0.035f, 0.14f },
                { 0.25f, 0.25f, 0.14f, 0.14f, 0.035f, 0.14f },
                { 0.4f, 0.4f, 0.14f, 0.14f, 0.035f, 0.14f }
            };
            return &geometry;
        }
        case kind::gap_tie_diag: {
            static const std::vector<part> geometry{
                { -0.35f, 0.35f, 0.14f, 0.14f, 0.035f, 0.14f },
                { -0.2f, 0.2f, 0.14f, 0.14f, 0.035f, 0.14f },
                { -0.05f, 0.05f, 0.14f, 0.14f, 0.035f, 0.14f },
                { 0.1f, -0.1f, 0.14f, 0.14f, 0.035f, 0.14f },
                { 0.25f, -0.25f, 0.14f, 0.14f, 0.035f, 0.14f },
                { 0.4f, -0.4f, 0.14f, 0.14f, 0.035f, 0.14f }
            };
            return &geometry;
        }
        case kind::gap_tie_diag_reverse: {
            static const std::vector<part> geometry{
                { -0.35f, -0.35f, 0.14f, 0.14f, 0.035f, 0.14f },
                { -0.2f, -0.2f, 0.14f, 0.14f, 0.035f, 0.14f },
                { -0.05f, -0.05f, 0.14f, 0.14f, 0.035f, 0.14f },
                { 0.1f, 0.1f, 0.14f, 0.14f, 0.035f, 0.14f },
                { 0.25f, 0.25f, 0.14f, 0.14f, 0.035f, 0.14f },
                { 0.4f, 0.4f, 0.14f, 0.14f, 0.035f, 0.14f }
            };
            return &geometry;
        }
        case kind::prop_stump: {
            static const std::vector<part> geometry{
                { 0, 0, .57f, .54f, .004f, .37f, true },
                { -.25f, .03f, .26f, .16f, .004f, .105f, true },
                { .19f, -.11f, .23f, .15f, .004f, .115f, true },
                { .07f, .214f, .17f, .245f, .004f, .095f, true },
                { -.064f, -.22f, .16f, .23f, .004f, .105f, true }
            };
            return &geometry;
        }
        case kind::prop_card: {
            static const std::vector<part> geometry{
                { 0, 0, 0.3f, 0.12f, 0.91f, 1.44f },
                { 0, 0.07f, 0.26f, 0.025f, 0.97f, 1.38f },
                { 0.1f, 0.087f, 0.025f, 0.012f, 1.03f, 1.27f },
            };
            return &geometry;
        }
        case kind::prop_elev: {
            static const std::vector<part> geometry{
                { 0, 0, 0.26f, 0.12f, 0.82f, 1.53f },
                { 0, 0.069f, 0.17f, 0.018f, 0.87f, 1.48f },
                { 0, 0.082f, 0.044f, 0.018f, 1.21f, 1.26f },
                { 0, 0.082f, 0.044f, 0.018f, 1.06f, 1.11f },
            };
            return &geometry;
        }
        case kind::prop_intercom: {
            static const std::vector<part> geometry{
                { 0, 0, 0.34f, 0.13f, 0.97f, 1.54f },
                { 0, 0.072f, 0.28f, 0.02f, 1.04f, 1.48f },
            };
            return &geometry;
        }
        case kind::prop_switch: {
            static const std::vector<part> geometry{
                { 0, 0, 0.14f, 0.062f, 0.93f, 1.29f },
                { 0, 0.039f, 0.096f, 0.019f, 1, 1.22f },
            };
            return &geometry;
        }
        case kind::prop_winch: {
            static const std::vector<part> geometry{
                { 0, 0, 0.46f, 0.19f, 0.55f, 1.17f },
                { 0, 0.14f, 0.39f, 0.19f, 0.65f, 1.05f, true, false, true },
                { 0.24f, 0.23f, 0.38f, 0.08f, 0.79f, 0.84f },
                { 0.41f, 0.26f, 0.075f, 0.14f, 0.83f, 0.99f },
            };
            return &geometry;
        }
        case kind::prop_lever: {
            static const std::vector<part> geometry{
                { 0, 0, 0.34f, 0.21f, 0.23f, 0.75f },
                { 0, 0.117f, 0.25f, 0.025f, 0.3f, 0.68f },
                { 0.1f, 0.144f, 0.06f, 0.08f, 0.49f, 0.99f, false, false, false, false, 0.6f, -32 },
                { 0.22f, 0.145f, 0.085f, 0.09f, 0.91f, 1, true, false, true },
            };
            return &geometry;
        }
        case kind::prop_fuel: {
            static const std::vector<part> geometry{
                { 0, 0, 0.49f, 0.44f, 0, 0.18f },
                { 0, 0, 0.43f, 0.34f, 0.19f, 1.17f },
                { 0, 0, 0.49f, 0.37f, 1.16f, 1.34f },
                { 0.255f, 0.015f, 0.068f, 0.055f, 0.31f, 0.93f },
                { 0.18f, 0.2f, 0.083f, 0.041f, 0.62f, 0.88f },
                { 0, 0.185f, 0.35f, 0.038f, 0.72f, 1.07f },
            };
            return &geometry;
        }
        case kind::prop_fuel_broken: {
            static const std::vector<part> geometry{
                { 0, 0, 0.49f, 0.44f, 0, 0.18f },
                { 0, 0, 0.44f, 0.34f, 0.19f, 0.81f, false, false, false, false, 0.6f, -12 },
                { -0.06f, 0, 0.48f, 0.35f, 0.79f, 1.07f, false, false, false, false, 0.6f, -16 },
                { 0.24f, 0.04f, 0.068f, 0.05f, 0.17f, 0.57f, false, false, false, false, 0.6f, 12 },
            };
            return &geometry;
        }
        case kind::prop_crossbuck: {
            static const std::vector<part> geometry{
                { 0, 0, 0.095f, 0.095f, 0, 1.86f },
                { 0, 0.052f, 0.09f, 0.051f, 1.27f, 2.13f, false, false, false, false, 0.6f, 45 },
                { 0, 0.053f, 0.09f, 0.051f, 1.27f, 2.13f, false, false, false, false, 0.6f, -45 },
            };
            return &geometry;
        }
        case kind::prop_crossing: {
            static const std::vector<part> geometry{
                { 0, 0, 0.105f, 0.105f, 0, 2.04f },
                { 0, 0.055f, 0.08f, 0.047f, 1.54f, 2.32f, false, false, false, false, 0.6f, 45 },
                { 0, 0.057f, 0.08f, 0.047f, 1.54f, 2.32f, false, false, false, false, 0.6f, -45 },
                { 0, 0.026f, 0.58f, 0.08f, 1.44f, 1.52f },
                { -0.21f, 0.08f, 0.19f, 0.11f, 1.38f, 1.57f, true, false, true },
                { 0.21f, 0.08f, 0.19f, 0.11f, 1.38f, 1.57f, true, false, true },
            };
            return &geometry;
        }
        case kind::prop_hatch: {
            static const std::vector<part> geometry{
                { 0, 0, 0.86f, 0.75f, 0, 0.065f },
                { 0, 0, 0.79f, 0.68f, 0.066f, 0.092f },
                { 0.17f, 0.24f, 0.17f, 0.045f, 0.093f, 0.126f },
            };
            return &geometry;
        }
        case kind::prop_halfwall: {
            static const std::vector<part> geometry{
                { 0, 0, 1, 0.43f, 0, 0.16f },
                { 0, 0, 1, 0.35f, 0.16f, 0.69f },
                { 0, 0, 1, 0.41f, 0.69f, 0.77f },
            };
            return &geometry;
        }
        case kind::prop_ruinedwall: {
            static const std::vector<part> geometry{
                { 0, 0, 1, 0.35f, 0, 0.24f },
                { -0.33f, 0, 0.29f, 0.25f, 0.22f, 0.76f, false, false, false, false, 0.6f, 12 },
                { 0.19f, 0.025f, 0.23f, 0.25f, 0.2f, 0.51f, false, false, false, false, 0.6f, -19 },
                { 0.37f, -0.021f, 0.1f, 0.17f, 0.18f, 0.52f, false, false, false, false, 0.6f, 25 },
                { -0.06f, -0.08f, 0.16f, 0.12f, 0.12f, 0.48f, false, false, false, false, 0.6f, 56 },
            };
            return &geometry;
        }
        case kind::prop_overheadbars: {
            static const std::vector<part> geometry{
                { -0.37f, -0.38f, 0.062f, 0.065f, 0, 1.9f },
                { -0.37f, 0.38f, 0.062f, 0.065f, 0, 1.9f },
                { 0.37f, -0.38f, 0.062f, 0.065f, 0, 1.9f },
                { 0.37f, 0.38f, 0.062f, 0.065f, 0, 1.9f },
                { -0.37f, 0, 0.061f, 0.81f, 1.82f, 1.89f },
                { 0.37f, 0, 0.061f, 0.81f, 1.82f, 1.89f },
                { 0, -0.37f, 0.76f, 0.047f, 1.82f, 1.89f },
                { 0, -0.19f, 0.76f, 0.047f, 1.82f, 1.89f },
                { 0, 0, 0.76f, 0.047f, 1.82f, 1.89f },
                { 0, 0.19f, 0.76f, 0.047f, 1.82f, 1.89f },
                { 0, 0.37f, 0.76f, 0.047f, 1.82f, 1.89f },
            };
            return &geometry;
        }
        case kind::prop_slide: {
            static const std::vector<part> geometry{
                { -0.36f, -0.205f, 0.048f, 0.062f, 0, 1.25f },
                { -0.36f, 0.205f, 0.048f, 0.062f, 0, 1.25f },
                { -0.35f, 0, 0.24f, 0.45f, 1.15f, 1.22f },
                { 0.02f, 0, 1.19f, 0.43f, 0.64f, 0.71f, false, false, false, false, 0.6f, -53 },
                { 0.02f, -0.205f, 1.2f, 0.038f, 0.657f, 0.77f, false, false, false, false, 0.6f, -53 },
                { 0.02f, 0.205f, 1.2f, 0.038f, 0.657f, 0.77f, false, false, false, false, 0.6f, -53 },
                { -0.42f, 0, 0.068f, 0.4f, 0.19f, 0.235f },
                { -0.42f, 0, 0.068f, 0.4f, 0.42f, 0.465f },
                { -0.42f, 0, 0.068f, 0.4f, 0.65f, 0.695f },
                { -0.42f, 0, 0.068f, 0.4f, 0.88f, 0.925f },
                { -0.42f, 0, 0.068f, 0.4f, 1.1f, 1.145f },
            };
            return &geometry;
        }
        case kind::prop_manual_pump: {
            static const std::vector<part> geometry{
                { 0, 0, 0.33f, 0.27f, 0, 0.11f },
                { 0, 0, 0.142f, 0.14f, 0.11f, 1.06f, true },
                { 0, 0.135f, 0.1f, 0.24f, 0.82f, 0.91f },
                { -0.14f, 0.015f, 0.35f, 0.08f, 0.91f, 0.97f, false, false, false, false, 0.6f, 20 },
                { -0.32f, 0.015f, 0.125f, 0.078f, 0.94f, 1 },
            };
            return &geometry;
        }
        case kind::prop_bottle_cooler: {
            static const std::vector<part> geometry{
                { 0, -0.015f, 0.42f, 0.38f, 0, 0.8f },
                { 0, 0.188f, 0.3f, 0.035f, 0.49f, 0.71f },
                { 0, -0.017f, 0.34f, 0.34f, 0.77f, 1.15f, true },
                { 0, -0.017f, 0.32f, 0.32f, 1.1f, 1.24f, false, false, false, false, 0.6f, 0, true },
            };
            return &geometry;
        }
        case kind::prop_terminal: {
            static const std::vector<part> geometry{
                { 0, 0, 0.65f, 0.47f, 0, 0.75f },
                { 0, 0.081f, 0.6f, 0.18f, 0.79f, 1.28f },
                { 0, 0.075f, 0.65f, 0.4f, 0.71f, 0.83f },
                { 0, -0.13f, 0.58f, 0.12f, 0.75f, 1.32f },
                { 0, 0.209f, 0.47f, 0.14f, 0.828f, 0.855f },
            };
            return &geometry;
        }
        case kind::prop_kiosk: {
            static const std::vector<part> geometry{
                { 0, -0.02f, 0.58f, 0.46f, 0, 1.48f },
                { 0, 0.224f, 0.43f, 0.045f, 0.8f, 1.22f },
                { 0, 0.225f, 0.49f, 0.06f, 0.46f, 0.52f },
                { 0, 0.229f, 0.32f, 0.032f, 0.34f, 0.4f },
                { 0, 0.019f, 0.62f, 0.49f, 1.47f, 1.56f },
            };
            return &geometry;
        }
        case kind::prop_recycler: {
            static const std::vector<part> geometry{
                { 0, 0, 0.85f, 0.74f, 0, 1.18f },
                { 0, 0.38f, 0.58f, 0.035f, 0.33f, 0.85f },
                { 0, 0.017f, 0.88f, 0.75f, 1.04f, 1.22f },
                { 0, 0.414f, 0.46f, 0.048f, 0.83f, 0.99f },
            };
            return &geometry;
        }
        case kind::prop_pipe: {
            static const std::vector<part> geometry{
                { 0, 0, 0.46f, 0.46f, 0, 1.33f, true },
                { 0, 0, 0.54f, 0.53f, 0.06f, 0.18f, true },
                { 0, 0, 0.55f, 0.54f, 1.09f, 1.21f, true },
                { 0, 0, 0.5f, 0.49f, 1.31f, 1.4f, true },
            };
            return &geometry;
        }
        case kind::prop_motor: {
            static const std::vector<part> geometry{
                { 0, 0, 0.71f, 0.62f, 0, 0.14f },
                { 0, -0.07f, 0.49f, 0.51f, 0.12f, 0.73f, true, false, true },
                { 0, 0.23f, 0.3f, 0.15f, 0.24f, 0.67f, true, false, true },
                { 0, -0.03f, 0.37f, 0.18f, 0.69f, 0.83f },
                { 0.25f, -0.13f, 0.1f, 0.12f, 0.25f, 0.8f, true },
            };
            return &geometry;
        }
        case kind::prop_pulley: {
            static const std::vector<part> geometry{
                { 0, 0, 0.28f, 0.17f, 2.04f, 2.19f },
                { 0, 0.025f, 0.2f, 0.12f, 1.86f, 2.065f, true, false, true },
                { -0.073f, 0.063f, 0.028f, 0.027f, 0.61f, 1.99f, true },
                { 0.074f, 0.063f, 0.028f, 0.027f, 0.95f, 1.99f, true },
                { -0.067f, 0.063f, 0.1f, 0.085f, 0.56f, 0.7f, true, false, true },
            };
            return &geometry;
        }
        case kind::prop_pedestal: {
            static const std::vector<part> geometry{
                { 0, 0, 0.65f, 0.63f, 0, 0.16f, true },
                { 0, 0, 0.38f, 0.36f, 0.16f, 0.65f, true },
                { 0, 0, 0.63f, 0.6f, 0.65f, 0.79f, true },
                { 0, 0, 0.44f, 0.43f, 0.78f, 0.863f, true },
            };
            return &geometry;
        }
        case kind::prop_boom: {
            static const std::vector<part> geometry{
                { -0.42f, 0, 0.23f, 0.25f, 0, 1.1f },
                { -0.04f, 0, 0.96f, 0.076f, 0.85f, 0.975f },
                { 0.38f, 0, 0.07f, 0.071f, 0.04f, 0.89f },
            };
            return &geometry;
        }
        case kind::prop_buffer: {
            static const std::vector<part> geometry{
                { 0, 0, 0.88f, 0.67f, 0, 0.1f },
                { 0, 0.11f, 0.85f, 0.13f, 0.66f, 0.8f },
                { -0.3f, -0.045f, 0.12f, 0.15f, 0.1f, 0.73f, false, false, false, false, 0.6f, -15 },
                { 0.3f, -0.045f, 0.12f, 0.15f, 0.1f, 0.73f, false, false, false, false, 0.6f, 15 },
                { 0, 0.11f, 0.8f, 0.1f, 0.28f, 0.39f },
            };
            return &geometry;
        }
        case kind::prop_forge: {
            static const std::vector<part> geometry{
                { 0, 0, 0.93f, 0.83f, 0, 0.21f },
                { -0.39f, -0.06f, 0.16f, 0.69f, 0.21f, 1.18f },
                { 0.39f, -0.06f, 0.16f, 0.69f, 0.21f, 1.18f },
                { 0, -0.34f, 0.7f, 0.12f, 0.21f, 1.04f },
                { 0, -0.06f, 0.92f, 0.69f, 0.99f, 1.19f },
                { 0, -0.18f, 0.41f, 0.35f, 1.18f, 1.42f },
            };
            return &geometry;
        }
        case kind::prop_switchgear: {
            static const std::vector<part> geometry{
                { 0.f, -.04f, .69f, .47f, .07f, 1.24f },
                { 0.f, .202f, .61f, .03f, .13f, 1.18f },
                { 0.f, -.04f, .70f, .48f, 0.f, .085f },
                { 0.f, -.04f, .72f, .50f, 1.22f, 1.275f },
            };
            return &geometry;
        }
        case kind::prop_telecom_cabinet:
        case kind::prop_telecom_cabinet_damaged: {
            static const std::vector<part> intact{
                { 0.f, -.05f, .79f, .54f, .085f, 1.57f },           // weatherproof body
                { 0.f, .229f, .685f, .035f, .175f, 1.455f },        // textured access doors
                { 0.f, -.046f, .83f, .575f, 1.54f, 1.608f },        // drip cap
                { -.377f, .246f, .058f, .051f, .115f, 1.55f },     // face frame, left
                { .377f, .246f, .058f, .051f, .115f, 1.55f },       // face frame, right
                { 0.f, -.06f, .82f, .59f, .00f, .11f },            // anchor base
                { 0.f, .248f, .66f, .025f, 1.455f, 1.493f },       // upper vent
                { 0.f, .256f, .66f, .025f, .145f, .18f },          // lower vent
            };
            static const std::vector<part> damage = [] {
                auto geometry = intact;
                geometry[1].z = .226f; // front skin bent inwards
                geometry[4].z = .278f; // right jamb pushed out of frame
                geometry[4].roll = -4.f;
                geometry[6].z = .234f;
                geometry.push_back( { .27f, .276f, .073f, .038f, .38f, .81f,
                                      false, false, false, false, .6f, -14.f } );
                return geometry;
            }();
            return shape == kind::prop_telecom_cabinet ? &intact : &damage;
        }
        case kind::prop_rack: {
            static const std::vector<part> geometry{
                { 0, 0, 0.77f, 0.64f, 0, 1.53f },
                { 0, 0.33f, 0.59f, 0.048f, 0.47f, 1.3f },
                { 0, 0.333f, 0.6f, 0.048f, 0.28f, 0.34f },
                { 0, 0, 0.82f, 0.68f, 1.48f, 1.57f },
                { -0.345f, 0.33f, 0.065f, 0.057f, 0.15f, 1.47f },
                { 0.345f, 0.33f, 0.065f, 0.057f, 0.15f, 1.47f },
            };
            return &geometry;
        }
        case kind::prop_cage: {
            static const std::vector<part> geometry{
                { -0.32f, -0.32f, 0.07f, 0.07f, 0, 2.12f },
                { -0.32f, 0.32f, 0.07f, 0.07f, 0, 2.12f },
                { 0.32f, -0.32f, 0.07f, 0.07f, 0, 2.12f },
                { 0.32f, 0.32f, 0.07f, 0.07f, 0, 2.12f },
                { -0.32f, 0, 0.052f, 0.69f, 0.25f, 0.31f },
                { 0.32f, 0, 0.052f, 0.69f, 0.25f, 0.31f },
                { 0, -0.32f, 0.69f, 0.052f, 0.25f, 0.31f },
                { 0, 0.32f, 0.69f, 0.052f, 0.25f, 0.31f },
                { -0.32f, 0, 0.052f, 0.69f, 0.84f, 0.9f },
                { 0.32f, 0, 0.052f, 0.69f, 0.84f, 0.9f },
                { 0, -0.32f, 0.69f, 0.052f, 0.84f, 0.9f },
                { 0, 0.32f, 0.69f, 0.052f, 0.84f, 0.9f },
                { -0.32f, 0, 0.052f, 0.69f, 1.46f, 1.52f },
                { 0.32f, 0, 0.052f, 0.69f, 1.46f, 1.52f },
                { 0, -0.32f, 0.69f, 0.052f, 1.46f, 1.52f },
                { 0, 0.32f, 0.69f, 0.052f, 1.46f, 1.52f },
                { -0.32f, 0, 0.052f, 0.69f, 2.02f, 2.08f },
                { 0.32f, 0, 0.052f, 0.69f, 2.02f, 2.08f },
                { 0, -0.32f, 0.69f, 0.052f, 2.02f, 2.08f },
                { 0, 0.32f, 0.69f, 0.052f, 2.02f, 2.08f },
            };
            return &geometry;
        }
        case kind::prop_cartilage: {
            static const std::vector<part> geometry{
                { 0, 0, 0.88f, 0.8f, 0, 0.41f, false, false, false, false, 0.6f, 0, true },
                { -0.18f, 0, 0.46f, 0.52f, 0.26f, 0.71f, false, false, false, false, 0.6f, 0, true },
                { 0.2f, -0.14f, 0.54f, 0.51f, 0.07f, 0.48f, false, false, false, false, 0.6f, 0, true },
            };
            return &geometry;
        }
        case kind::prop_column_machine: {
            static const std::vector<part> geometry{
                { 0, 0, 0.73f, 0.64f, 0, 0.19f },
                { -0.19f, -0.15f, 0.27f, 0.26f, 0.18f, 1.39f, true },
                { 0.19f, -0.15f, 0.27f, 0.26f, 0.18f, 1.39f, true },
                { -0.19f, 0.15f, 0.27f, 0.26f, 0.18f, 1.39f, true },
                { 0.19f, 0.15f, 0.27f, 0.26f, 0.18f, 1.39f, true },
                { 0, 0, 0.7f, 0.62f, 1.38f, 1.49f },
            };
            return &geometry;
        }
        case kind::prop_scrap: {
            static const std::vector<part> geometry{
                { 0, 0, 0.64f, 0.58f, 0, 0.19f, false, false, false, false, 0.6f, 13 },
                { -0.18f, 0.12f, 0.43f, 0.34f, 0.125f, 0.38f, false, false, false, false, 0.6f, -17 },
                { 0.2f, -0.17f, 0.29f, 0.31f, 0.09f, 0.33f, false, false, false, false, 0.6f, 23 },
            };
            return &geometry;
        }
        case kind::prop_basin: {
            static const std::vector<part> geometry{
                { 0, 0, 0.85f, 0.5f, 0, 0.25f },
                { 0, 0, 0.83f, 0.48f, 0.25f, 0.65f, false, false, false, false, 0.6f, 0, false, part_form::basin },
            };
            return &geometry;
        }
        case kind::prop_hive: {
            static const std::vector<part> geometry{
                { 0, 0, 0.55f, 0.52f, 0, 0.2f, false, false, false, false, 0.6f, 0, true },
                { 0, 0, 0.62f, 0.6f, 0.02f, 0.8f, false, false, false, false, 0.6f, 0, true },
                { 0, 0.025f, 0.4f, 0.42f, 0.55f, 0.98f, false, false, false, false, 0.6f, 0, true },
            };
            return &geometry;
        }
        case kind::prop_barrier: {
            static const std::vector<part> geometry{
                { 0, 0, 0.9f, 0.065f, 0, 2.18f },
                { -0.442f, 0, 0.07f, 0.1f, 0, 2.2f },
                { 0.442f, 0, 0.07f, 0.1f, 0, 2.2f },
            };
            return &geometry;
        }
        case kind::prop_memorial: {
            static const std::vector<part> geometry{
                { 0, 0, 0.4f, 0.32f, 0, 0.12f },
                { 0, 0, 0.08f, 0.08f, 0.12f, 0.94f },
                { 0, 0, 0.53f, 0.08f, 0.55f, 0.63f },
                { 0, 0, 0.34f, 0.34f, 0.91f, 1.18f, false, false, false, false, 0.6f, 0, true },
            };
            return &geometry;
        }
        case kind::prop_log: {
            static const std::vector<part> geometry{
                { 0, 0, 0.39f, 0.89f, 0.02f, 0.43f, true, false, true },
                { 0.12f, 0.17f, 0.12f, 0.17f, 0.18f, 0.42f, false, false, false, false, 0.6f, -43 },
            };
            return &geometry;
        }
        case kind::prop_dam: {
            static const std::vector<part> geometry{
                { -0.2f, 0.04f, 0.39f, 0.89f, 0, 0.45f, true, false, true },
                { 0.18f, 0.01f, 0.39f, 0.8f, 0, 0.47f, true, false, true },
                { 0, -0.09f, 0.49f, 0.66f, 0.25f, 0.8f, false, false, false, false, 0.6f, 0, true },
            };
            return &geometry;
        }
        case kind::prop_cushion: {
            static const std::vector<part> geometry{
                { 0, 0, 0.81f, 0.81f, 0, 0.45f, false, false, false, false, 0.6f, 0, true },
                { 0, -0.14f, 0.67f, 0.55f, 0.13f, 0.69f, false, false, false, false, 0.6f, 0, true },
            };
            return &geometry;
        }
        case kind::prop_bike: {
            static const std::vector<part> geometry{
                { -0.34f, 0, 0.07f, 0.074f, 0, 0.72f },
                { 0.34f, 0, 0.07f, 0.074f, 0, 0.72f },
                { 0, 0, 0.73f, 0.075f, 0.68f, 0.76f },
            };
            return &geometry;
        }
        case kind::prop_medical_chair: {
            static const std::vector<part> geometry{
                { 0, 0, 0.5f, 0.45f, 0, 0.12f },
                { 0, 0, 0.18f, 0.19f, 0.12f, 0.49f, true },
                { 0, 0.11f, 0.51f, 0.54f, 0.49f, 0.61f },
                { 0, -0.205f, 0.48f, 0.14f, 0.58f, 1.13f },
                { 0.245f, -0.15f, 0.055f, 0.056f, 0.1f, 1.47f },
                { 0.13f, -0.15f, 0.31f, 0.06f, 1.43f, 1.49f },
                { 0.015f, -0.15f, 0.22f, 0.2f, 1.35f, 1.49f, true },
            };
            return &geometry;
        }
        case kind::prop_antenna: {
            static const std::vector<part> geometry{
                { 0, 0, 0.43f, 0.4f, 0, 0.16f },
                { 0, 0, 0.11f, 0.11f, 0.16f, 2.16f, true },
                { 0, 0, 0.56f, 0.07f, 1.79f, 1.87f },
                { 0, 0, 0.36f, 0.065f, 2.04f, 2.1f },
                { 0.22f, 0, 0.045f, 0.048f, 1.65f, 2.01f },
                { -0.22f, 0, 0.045f, 0.048f, 1.65f, 2.01f },
            };
            return &geometry;
        }
        case kind::prop_lantern: {
            static const std::vector<part> geometry{
                { 0, 0, 0.51f, 0.48f, 0, 0.18f, true },
                { 0, 0, 0.46f, 0.46f, 0.17f, 0.58f, true },
                { 0, 0.128f, 0.34f, 0.24f, 0.54f, 0.91f, true, false, true },
                { 0, -0.015f, 0.58f, 0.57f, 0.08f, 0.114f, true },
                { 0, -0.015f, 0.58f, 0.57f, 0.15f, 0.184f, true },
                { 0, -0.015f, 0.58f, 0.57f, 0.22f, 0.254f, true },
                { 0, -0.015f, 0.58f, 0.57f, 0.29f, 0.324f, true },
                { 0, -0.015f, 0.58f, 0.57f, 0.36f, 0.394f, true },
                { 0, -0.015f, 0.58f, 0.57f, 0.43f, 0.464f, true },
            };
            return &geometry;
        }
        case kind::prop_anemone: {
            static const std::vector<part> geometry{
                { 0, 0, 0.62f, 0.58f, 0, 0.28f, false, false, false, false, 0.6f, 0, true },
                { 0, 0, 0.32f, 0.3f, 0.18f, 0.47f, true },
                { 0.22f, 0, 0.064f, 0.069f, 0.3f, 0.64f, false, false, false, false, 0.6f, -20 },
                { 0.1685f, 0.135f, 0.064f, 0.069f, 0.3f, 0.68f, false, false, false, false, 0.6f, -15 },
                { 0.0382f, 0.2068f, 0.064f, 0.069f, 0.3f, 0.72f, false, false, false, false, 0.6f, -3 },
                { -0.11f, 0.1819f, 0.064f, 0.069f, 0.3f, 0.64f, false, false, false, false, 0.6f, 10 },
                { -0.2067f, 0.0718f, 0.064f, 0.069f, 0.3f, 0.68f, false, false, false, false, 0.6f, 19 },
                { -0.2067f, -0.0718f, 0.064f, 0.069f, 0.3f, 0.72f, false, false, false, false, 0.6f, 19 },
                { -0.11f, -0.1819f, 0.064f, 0.069f, 0.3f, 0.64f, false, false, false, false, 0.6f, 10 },
                { 0.0382f, -0.2068f, 0.064f, 0.069f, 0.3f, 0.68f, false, false, false, false, 0.6f, -3 },
                { 0.1685f, -0.135f, 0.064f, 0.069f, 0.3f, 0.72f, false, false, false, false, 0.6f, -15 },
            };
            return &geometry;
        }
        case kind::prop_sponge: {
            static const std::vector<part> geometry{
                { -0.18f, -0.025f, 0.18f, 0.15f, 0, 0.56f, false, false, false, false, 0.6f, 0, false, part_form::basin },
                { 0.04f, -0.08f, 0.24f, 0.2f, 0, 0.75f, false, false, false, false, 0.6f, 0, false, part_form::basin },
                { 0.17f, 0.085f, 0.18f, 0.19f, 0, 0.49f, false, false, false, false, 0.6f, 0, false, part_form::basin },
                { -0.07f, 0.15f, 0.16f, 0.17f, 0, 0.4f, false, false, false, false, 0.6f, 0, false, part_form::basin },
            };
            return &geometry;
        }
        case kind::prop_bucket: {
            static const std::vector<part> geometry{
                { 0, 0, 0.47f, 0.46f, 0, 0.47f, false, false, false, false, 0.6f, 0, false, part_form::basin },
                { 0, 0, 0.19f, 0.18f, 0.01f, 0.048f, true },
            };
            return &geometry;
        }
        case kind::prop_press: {
            static const std::vector<part> geometry{
                { 0, 0, 0.69f, 0.62f, 0, 0.17f },
                { -0.29f, 0, 0.095f, 0.14f, 0.17f, 1.66f },
                { 0.29f, 0, 0.095f, 0.14f, 0.17f, 1.66f },
                { 0, 0, 0.67f, 0.45f, 1.53f, 1.66f },
                { 0, 0, 0.11f, 0.1f, 0.65f, 1.63f, true },
                { 0, 0, 0.57f, 0.07f, 1.18f, 1.24f },
                { 0, 0, 0.47f, 0.44f, 0.25f, 0.58f, false, false, false, false, 0.6f, 0, false, part_form::basin },
            };
            return &geometry;
        }
        case kind::prop_mound_short: {
            static const std::vector<part> geometry{
                { 0, 0, 0.94f, 0.84f, 0, 0.26f, false, false, false, false, 0.6f, 0, false, part_form::rock },
            };
            return &geometry;
        }
        case kind::prop_mound_mid: {
            static const std::vector<part> geometry{
                { 0, 0, 0.95f, 0.91f, 0, 0.61f, false, false, false, false, 0.6f, 0, false, part_form::rock },
            };
            return &geometry;
        }
        case kind::prop_mound_tall: {
            static const std::vector<part> geometry{
                { 0, 0, 0.96f, 0.93f, 0, 1.1f, false, false, false, false, 0.6f, 0, false, part_form::rock },
            };
            return &geometry;
        }
        case kind::prop_vent_grate: {
            static const std::vector<part> geometry{
                { -0.34f, 0, 0.07f, 0.64f, 0, 0.043f },
                { 0.34f, 0, 0.07f, 0.64f, 0, 0.043f },
                { 0, -0.29f, 0.63f, 0.056f, 0, 0.043f },
                { 0, 0.29f, 0.63f, 0.056f, 0, 0.043f },
                { -0.24f, 0, 0.032f, 0.54f, 0.013f, 0.043f },
                { -0.12f, 0, 0.032f, 0.54f, 0.013f, 0.043f },
                { 0, 0, 0.032f, 0.54f, 0.013f, 0.043f },
                { 0.12f, 0, 0.032f, 0.54f, 0.013f, 0.043f },
                { 0.24f, 0, 0.032f, 0.54f, 0.013f, 0.043f },
            };
            return &geometry;
        }
        case kind::prop_glassgate: {
            static const std::vector<part> geometry{
                { -0.45f, 0, 0.075f, 0.085f, 0, 2.16f },
                { 0.45f, 0, 0.075f, 0.085f, 0, 2.16f },
                { 0, 0, 0.83f, 0.086f, 0, 0.085f },
                { 0, 0, 0.83f, 0.086f, 2.08f, 2.16f },
                { 0, 0, 0.82f, 0.043f, 0.08f, 2.08f },
            };
            return &geometry;
        }
        case kind::prop_wire: {
            static const std::vector<part> geometry{
                { -0.455f, 0, 0.076f, 0.08f, 0, 1.12f },
                { 0.455f, 0, 0.076f, 0.08f, 0, 1.12f },
                { 0, 0, 1, 0.027f, 0.32f, 0.347f },
                { 0, 0, 1, 0.027f, 0.59f, 0.617f },
                { 0, 0, 1, 0.027f, 0.89f, 0.917f },
            };
            return &geometry;
        }
        case kind::prop_barbed: {
            static const std::vector<part> geometry{
                { -0.455f, 0, 0.076f, 0.08f, 0, 1.12f },
                { 0.455f, 0, 0.076f, 0.08f, 0, 1.12f },
                { 0, 0, 1, 0.027f, 0.32f, 0.347f },
                { 0, 0, 1, 0.027f, 0.59f, 0.617f },
                { 0, 0, 1, 0.027f, 0.89f, 0.917f },
                { -0.35f, 0, 0.027f, 0.04f, 0.286f, 0.375f, false, false, false, false, 0.6f, -27 },
                { -0.35f, 0, 0.027f, 0.04f, 0.556f, 0.645f, false, false, false, false, 0.6f, -27 },
                { -0.35f, 0, 0.027f, 0.04f, 0.856f, 0.945f, false, false, false, false, 0.6f, -27 },
                { -0.15f, 0, 0.027f, 0.04f, 0.286f, 0.375f, false, false, false, false, 0.6f, -27 },
                { -0.15f, 0, 0.027f, 0.04f, 0.556f, 0.645f, false, false, false, false, 0.6f, -27 },
                { -0.15f, 0, 0.027f, 0.04f, 0.856f, 0.945f, false, false, false, false, 0.6f, -27 },
                { 0.05f, 0, 0.027f, 0.04f, 0.286f, 0.375f, false, false, false, false, 0.6f, -27 },
                { 0.05f, 0, 0.027f, 0.04f, 0.556f, 0.645f, false, false, false, false, 0.6f, -27 },
                { 0.05f, 0, 0.027f, 0.04f, 0.856f, 0.945f, false, false, false, false, 0.6f, -27 },
                { 0.25f, 0, 0.027f, 0.04f, 0.286f, 0.375f, false, false, false, false, 0.6f, -27 },
                { 0.25f, 0, 0.027f, 0.04f, 0.556f, 0.645f, false, false, false, false, 0.6f, -27 },
                { 0.25f, 0, 0.027f, 0.04f, 0.856f, 0.945f, false, false, false, false, 0.6f, -27 },
                { 0.42f, 0, 0.027f, 0.04f, 0.286f, 0.375f, false, false, false, false, 0.6f, -27 },
                { 0.42f, 0, 0.027f, 0.04f, 0.556f, 0.645f, false, false, false, false, 0.6f, -27 },
                { 0.42f, 0, 0.027f, 0.04f, 0.856f, 0.945f, false, false, false, false, 0.6f, -27 },
            };
            return &geometry;
        }
        case kind::prop_ropefence: {
            static const std::vector<part> geometry{
                { -0.455f, 0, 0.085f, 0.08f, 0, 0.92f },
                { 0.455f, 0, 0.085f, 0.08f, 0, 0.92f },
                { 0, 0, 1, 0.05f, 0.61f, 0.66f },
            };
            return &geometry;
        }
        case kind::prop_railfence: {
            static const std::vector<part> geometry{
                { -0.455f, 0, 0.115f, 0.08f, 0, 1.03f },
                { 0.455f, 0, 0.115f, 0.08f, 0, 1.03f },
                { 0, 0, 1, 0.105f, 0.31f, 0.415f },
                { 0, 0, 1, 0.105f, 0.77f, 0.875f },
            };
            return &geometry;
        }
        case kind::prop_portcullis: {
            static const std::vector<part> geometry{
                { -0.455f, 0, 0.076f, 0.08f, 0, 2.15f },
                { 0.455f, 0, 0.076f, 0.08f, 0, 2.15f },
                { 0, 0, 1, 0.052f, 0.57f, 0.622f },
                { 0, 0, 1, 0.052f, 1.25f, 1.302f },
                { 0, 0, 1, 0.052f, 1.96f, 2.012f },
                { -0.31f, 0, 0.053f, 0.055f, 0.11f, 2.13f },
                { -0.155f, 0, 0.053f, 0.055f, 0.11f, 2.13f },
                { 0, 0, 0.053f, 0.055f, 0.11f, 2.13f },
                { 0.155f, 0, 0.053f, 0.055f, 0.11f, 2.13f },
                { 0.31f, 0, 0.053f, 0.055f, 0.11f, 2.13f },
            };
            return &geometry;
        }
        case kind::prop_shelter: {
            static const std::vector<part> geometry{
                { -0.25f, 0, 0.99f, 0.85f, 0.73f, 0.78f, false, false, false, false, 0.6f, 57 },
                { 0.25f, 0, 0.99f, 0.85f, 0.73f, 0.78f, false, false, false, false, 0.6f, -57 },
                { 0, 0, 0.07f, 0.93f, 1.12f, 1.18f },
                { -0.43f, -0.39f, 0.055f, 0.065f, 0, 0.21f },
                { 0.43f, -0.39f, 0.055f, 0.065f, 0, 0.21f },
            };
            return &geometry;
        }
        case kind::prop_mortar: {
            static const std::vector<part> geometry{
                { 0, 0, 0.46f, 0.42f, 0, 0.068f },
                { 0, -0.042f, 0.114f, 0.12f, 0.06f, 0.7f, false, false, false, false, 0.6f, -23 },
                { -0.2f, -0.06f, 0.042f, 0.046f, 0.03f, 0.35f, false, false, false, false, 0.6f, -28 },
                { 0.21f, -0.06f, 0.042f, 0.046f, 0.03f, 0.35f, false, false, false, false, 0.6f, 29 },
            };
            return &geometry;
        }
        case kind::prop_lean_to: {
            // The source side view shows a single sloping tarp with an open front.
            static const std::vector<part> geometry{
                { 0, 0, 1.16f, .90f, .60f, .65f, false, false, false, false, .6f, 43 },
                { .405f, -.38f, .055f, .055f, 0, 1.00f },
                { .405f, .38f, .055f, .055f, 0, 1.00f },
                { -.405f, -.38f, .055f, .055f, 0, .29f },
                { -.405f, .38f, .055f, .055f, 0, .29f }
            };
            return &geometry;
        }
        case kind::prop_chainmesh: {
            static const std::vector<part> geometry = [] {
                std::vector<part> pieces{
                    { -.46f, 0, .07f, .07f, 0, 1.97f },
                    { .46f, 0, .07f, .07f, 0, 1.97f },
                    { 0, 0, 1.f, .053f, 1.91f, 1.97f },
                    { 0, 0, 1.f, .053f, .09f, .145f }
                };
                for( int i = -1; i <= 12; ++i ) {
                    const float offset = i * .20f;
                    const float left = std::max( -.46f, .12f - offset );
                    const float right = std::min( .46f, 1.93f - offset );
                    if( left >= right ) {
                        continue;
                    }
                    const float x = ( left + right ) * .5f;
                    const float y = x + offset;
                    const float half = ( right - left ) * .70710678f;
                    for( const float direction : { -1.f, 1.f } ) {
                        pieces.push_back( { direction * x, 0, .015f, .022f, y - half, y + half,
                                           false, false, false, false, .6f, -45.f * direction } );
                    }
                }
                return pieces;
            }();
            return &geometry;
        }
        case kind::prop_detector: {
            static const std::vector<part> geometry{
                { -0.37f, 0, 0.14f, 0.25f, 0, 1.97f },
                { 0.37f, 0, 0.14f, 0.25f, 0, 1.97f },
                { 0, 0, 0.88f, 0.26f, 1.83f, 2.04f },
                { 0.371f, 0.136f, 0.1f, 0.04f, 1.35f, 1.69f },
            };
            return &geometry;
        }
        default:
            return nullptr;
    }
}
} // namespace
