"""UndeadPeople-only surface crops. Rebuild with generate_fp3d_surfaces.py PATH_TO_UDP.

Coordinates refer to source pixels, before aspect fitting. Leave decals, plants,
terrain props and models with existing custom materials on their own paths.
"""
# For irregular silhouettes do not guess the split from the sprite midpoint.
# Start with a continuous opaque patch, then add the known panels below.
objects = {"f_" + name for name in """
12000_gasoline_generator 30gal_firebarrel 432gal_drum_rubber GC HPLC IV_pole MS NMR TV_antenna
active_backup_generator adobe_stack_mid adobe_stack_short adobe_stack_tall air_filter alien_gasper
alien_pod alien_pod_organ alien_pod_resin alien_table anesthetic archery_target_box aut_gas_console
aut_gas_console_o autoclave autoclave_full autodoc_couch barber_chair bathtub
beverly_shear bigmirror bigmirror_b birdbath bitts boulder_large boulder_medium brick_stack_mid
brick_stack_short brick_stack_tall broken_boat bulletin bunkbed butcher_rack butter_churn capacitor
cardboard_box cardboard_wall cellphone_booster centrifuge chest clay_mound_mid
clay_mound_short clay_mound_tall cleat coffin_c coffin_o compact_ASRG_containment control_station
counter_gate_c counter_gate_o curtain_open dancing_pole deckchair dialysis diesel_tank
diesel_tank_smashed displaycase_o dive_block drill_press drophammer earthbag_half earthbag_wall
egg_sackbw egg_sackcs egg_sacke egg_sackws electrical_conduit electron_microscope empty_spike
ergometer ergometer_mechanical exercise exodii_botrack exodii_charger exodii_charger_cheap
exodii_generator_1 exodii_generator_2 exodii_generator_3 exodii_generator_4 exodii_lamp
exodii_portal_enclosure exodii_portal_tower exodii_printer_large exodii_printer_small exodii_pump
exodii_scanner eyewash fireman_cabinet fireman_cabinet_b fireman_cabinet_o flagpole foot_locker
forge_rock fume_hood fvat_empty fvat_full gas_tank gas_tank_smashed gazing_ball generator_broken
glass_cabinet glass_mound_mid glass_mound_short glass_mound_tall grave_head grave_monument
grave_stone grave_stone_old gravel_mound_mid gravel_mound_short gravel_mound_tall
ground_crafting_spot gun_safe_el gunsafe_c gunsafe_mj gunsafe_ml gunsafe_o hanging_meathook hay
hobo_stove home_furnace hydraulic_press impaled_officer impaled_soldier indoor_flagpole jointer
lab_bench ladder lane log_stack_mid log_stack_short log_stack_tall logstool machinery_electronic
machinery_heavy machinery_light machinery_old metal_bench metal_butcher_rack metal_crate_c
metal_crate_o metal_crate_r metal_smoking_rack metal_smoking_rack_active metal_table
military_generator mitresaw nm_tube nm_tube_emitter pallet_belted pallet_belted_open pillow_fort
pinball_machine pipe_stack_mid pipe_stack_short pipe_stack_tall planer plank_stack_mid
plank_stack_short plank_stack_tall portable_generator rack_coat reactor_meltdown
rebar_stack_mid rebar_stack_short rebar_stack_tall robotic_arm rock_large_mound_mid
rock_large_mound_short rock_large_mound_tall rock_mound_mid rock_mound_short rock_mound_tall
roof_turbine_vent rope_up rotary_clothesline roulette_table router safe_c safe_l safe_o
sample_freezer sand_castle sand_mound_mid sand_mound_short sand_mound_tall satellite scan_bed
seat_airplane server shackle shaker shower shredder smoking_rack smoking_rack_active
speaker_cabinet spinwheel spinwheel_cordage spinwheel_leather standing_tank stick_long_stack_mid
stick_long_stack_short stick_long_stack_tall stick_stack_mid stick_stack_short stick_stack_tall
still stook_empty stook_full street_light styling_station target traffic_light utility_pole
vent_pipe ventilator warehouse_shelf water_heater water_mill water_mill_active wind_vane
winter_wreath wood_keg woodchips wooden_flagpole wreckage xedra_antenna
""".split()}

fire_case = ((4, 3, 24, 9), (
    (1, "front", (3, 12, 28, 17)), (2, "front", (3, 18, 28, 24))))
metal_crate = ((8, 18, 22, 23), (
    (1, "top", (5, 3, 26, 12)), (2, "front", (6, 16, 25, 27))))
panels = {
    # Carved sections in fp3d_wooden_mannequin.h. Keep the brow on the face
    # and the lighter crown on top. Avoid the black silhouette and floor.
    "f_mannequin": ((13, 2, 15, 7), (
        (0, "front", (13, 2, 19, 8)), (0, "top", (14, 1, 18, 1)),
        (2, "front", (13, 12, 20, 15)),
        (3, "all", (13, 16, 19, 18)), (4, "all", (13, 19, 18, 20)),
        (5, "all", (9, 12, 11, 13)), (6, "all", (7, 14, 8, 18)),
        ((7, 8), "all", (7, 19, 9, 20)), (9, "all", (22, 11, 22, 15)),
        ((10, 12), "all", (22, 19, 24, 20)),
        (13, "all", (11, 22, 13, 25)), (14, "all", (10, 26, 11, 28)),
        (15, "all", (8, 30, 10, 30)), (16, "all", (18, 22, 19, 25)),
        (17, "all", (17, 26, 18, 28)), (18, "all", (17, 29, 19, 30)))),
    # The existing articulated silhouettes are accurate. Sample the casing,
    # instruments and moving parts separately instead of hard-coded colours.
    "f_arcade_machine": ((10, 2, 21, 3), (
        (1, "front", (11, 22, 21, 28)), ((2, 4), "all", (9, 7, 10, 15)),
        (5, "front", (12, 8, 20, 14)), (6, "top", (11, 17, 21, 20)),
        (7, "all", (12, 18, 13, 20)), (8, "all", (12, 17, 13, 18)),
        (9, "all", (18, 18, 18, 18)), (10, "all", (19, 19, 20, 19)),
        (12, "front", (11, 5, 21, 6)), (13, "front", (15, 23, 17, 26)))),
    "f_mailbox": ((16, 18, 17, 26), (
        ((2, 5), "all", (21, 9, 24, 12)), (3, "top", (20, 8, 27, 9)),
        ((7, 8), "all", (26, 9, 27, 11)), (9, "all", (19, 9, 20, 10)))),
    "f_air_compressor": ((6, 17, 26, 22), (
        ((3, 4), "all", (6, 27, 23, 28)), ((5, 11), "all", (10, 3, 12, 7)),
        (7, "front", (5, 6, 14, 14)), (8, "front", (19, 5, 24, 14)),
        (12, "all", (3, 19, 9, 25)), (13, "all", (4, 20, 8, 21)))),
    "f_autodoc": ((4, 2, 14, 4), (
        (0, "front", (1, 27, 29, 29)), (2, "all", (5, 6, 5, 14)),
        (3, "front", (7, 6, 16, 14)), (4, "front", (2, 18, 17, 25)),
        ((5, 6), "all", (5, 20, 6, 21)), (7, "front", (21, 18, 28, 25)),
        ((8, 13), "all", (21, 10, 23, 12)))),
    "f_CTscan": ((2, 20, 4, 27), (
        (1, "all", (13, 3, 18, 6)), (2, "all", (8, 10, 9, 12)),
        (4, "all", (11, 26, 18, 28)), (5, "all", (12, 7, 18, 8)))),
    "f_bandsaw": ((7, 2, 20, 5), (
        (2, "all", (1, 2, 3, 18)), (3, "front", (5, 1, 22, 9)),
        (4, "top", (6, 10, 20, 10)), ((5, 6), "all", (24, 2, 29, 5)),
        (7, "front", (11, 6, 16, 9)), (9, "all", (2, 15, 2, 16)))),
    "f_ball_mach": ((3, 16, 9, 27), (((3, 7), "all", (12, 19, 24, 20)),)),
    "f_bellows": ((19, 8, 24, 18), (
        (1, "all", (16, 5, 17, 13)), (2, "all", (19, 21, 26, 23)),
        ((3, 4), "all", (2, 17, 6, 19)), (5, "all", (16, 4, 17, 21)))),
    "f_diesel_generator": ((4, 18, 26, 22), (
        (3, "front", (5, 23, 26, 26)), ((4, 5), "all", (9, 2, 21, 13)),
        (5, "top", (8, 2, 23, 14)), ((6, 11), "all", (4, 1, 5, 13)),
        (12, "front", (6, 23, 26, 26)), (13, "all", (6, 24, 10, 27)),
        (14, "all", (19, 25, 23, 27)), (15, "all", (13, 6, 18, 8)))),
    "f_chemical_mixer": ((25, 4, 29, 12), (
        (0, "all", (4, 29, 28, 30)), (3, "front", (7, 1, 29, 5)),
        (4, "all", (4, 19, 13, 26)), ((5, 6), "all", (8, 12, 14, 16)),
        (7, "front", (25, 14, 29, 22)), ((8, 9), "all", (27, 16, 27, 18)))),
    "f_treadmill": ((9, 6, 10, 16), (
        (1, "all", (12, 23, 18, 28)), ((2, 3), "all", (7, 25, 8, 27)),
        (9, "front", (11, 2, 19, 4)), (10, "top", (12, 2, 18, 4)))),
    "f_forge": ((8, 19, 20, 21), (((5, 10), "all", (12, 11, 19, 16)),)),
    "f_wood_keg": ((9, 5, 14, 16), (
        (0, "front", (20, 10, 27, 20)), ((1, 2), "all", (15, 13, 16, 17)),
        ((3, 4), "all", (9, 25, 16, 25)))),
    "f_water_purifier": ((23, 3, 28, 14), (
        (2, "front", (1, 24, 29, 29)), ((5, 19), "all", (3, 11, 6, 21)),
        (9, "front", (2, 25, 5, 28)), (14, "front", (9, 25, 12, 28)),
        (19, "front", (16, 25, 19, 28)), (1, "front", (22, 4, 29, 22)))),
    "f_machinery_electronic": ((7, 20, 25, 25), (
        (0, "front", (2, 1, 29, 29)), (1, "front", (2, 1, 16, 15)),
        (2, "front", (3, 3, 14, 13)), ((4, 5), "front", (19, 11, 27, 17)))),
    "f_chimney": ((11, 16, 19, 23), (
        (1, "all", (10, 24, 19, 26)), ((2, 5), "all", (10, 6, 16, 11)))),
    "f_punching_bag": ((38, 48, 39, 66), (
        ((3, 4), "all", (25, 46, 34, 69)),)),
    "f_machinery_light": ((4, 18, 24, 22), (
        (1, "front", (2, 2, 28, 16)), (2, "front", (15, 3, 27, 13)),
        (4, "front", (2, 25, 27, 29)))),
    "f_machinery_heavy": ((1, 4, 4, 27), (
        (1, "front", (5, 5, 26, 26)), (2, "front", (8, 8, 23, 23)))),
    "f_machinery_old": ((3, 3, 16, 8), (
        (1, "front", (4, 13, 19, 22)), (5, "front", (20, 3, 28, 10)))),
    "f_aut_gas_console": ((2, 26, 27, 29), (
        (1, "front", (2, 2, 29, 14)), (2, "front", (3, 3, 28, 13)),
        (4, "front", (3, 18, 27, 23)))),
    "f_portable_generator": ((10, 10, 12, 17), (
        (1, "top", (10, 8, 21, 18)), (0, "front", (7, 22, 24, 27)),
        ((2, 3), "all", (7, 21, 12, 23)), ((4, 8), "all", (4, 18, 6, 21)))),
    "f_active_backup_generator": ((7, 9, 11, 14), (
        (1, "top", (7, 2, 24, 14)), (0, "front", (6, 17, 25, 27)),
        ((2, 3), "all", (4, 17, 8, 20)), ((4, 8), "all", (4, 18, 6, 21)))),
    "f_12000_gasoline_generator": ((8, 10, 12, 14), (
        (1, "top", (7, 2, 24, 14)), (0, "front", (6, 17, 25, 27)),
        ((2, 3), "all", (4, 17, 8, 20)), ((4, 8), "all", (4, 18, 6, 21)))),
    "f_fireman_cabinet": fire_case, "f_fireman_cabinet_b": fire_case,
    "f_fireman_cabinet_o": fire_case,
    "f_metal_crate_c": metal_crate,
    "f_metal_crate_o": ((6, 19, 12, 27), (
        (0, "top", (7, 5, 24, 12)), (4, "front", (4, 18, 28, 28)))),
    "f_bunkbed": ((25, 71, 39, 75), (
        (1, "all", (24, 46, 39, 63)), (2, "all", (24, 58, 39, 63)),
        (3, "all", (24, 45, 39, 49)))),
    "f_bathtub": ((6, 13, 22, 22), (
        (0, "top", (4, 4, 26, 22)), ((5, 6), "all", (12, 1, 18, 2)))),
    "f_shower": ((26, 51, 33, 60), (
        (0, "front", (25, 47, 33, 65)), (2, "front", (38, 43, 44, 74)),
        (3, "top", (19, 69, 34, 75)), ((4, 6), "all", (20, 41, 21, 43)))),
    "f_street_light": ((31, 26, 32, 54), (
        (0, "all", (26, 60, 36, 65)), (3, "all", (25, 18, 37, 20)),
        (4, "all", (26, 21, 36, 22)))),
    "f_traffic_light": ((31, 41, 34, 56), (
        (0, "all", (30, 61, 35, 63)), (2, "all", (29, 12, 35, 14)),
        (3, "front", (29, 18, 35, 36)))),
    "f_utility_pole": ((29, 26, 34, 45), (
        ((1, 2), "all", (12, 6, 24, 8)), ((3, 4), "all", (11, 5, 12, 7)))),
    "f_pinball_machine": ((6, 20, 9, 23), (
        (0, "top", (8, 13, 22, 21)), (0, "front", (6, 22, 24, 24)),
        (1, "front", (10, 5, 20, 10)), ((3, 6), "all", (9, 19, 13, 22)))),
    "f_warehouse_shelf": ((17, 44, 18, 52), (
        ((4, 6), "top", (20, 42, 43, 46)), ((4, 6), "front", (19, 49, 44, 50)))),
    "f_displaycase_o": ((18, 52, 28, 57), (
        (6, "top", (18, 36, 45, 45)), (4, "front", (18, 71, 45, 77)),
        (5, "front", (18, 63, 45, 68)))),
    "f_control_station": ((20, 51, 41, 53), (
        (1, "front", (19, 39, 44, 51)), (3, "top", (22, 50, 41, 51)),
        (2, "front", (20, 39, 43, 49)), (4, "front", (19, 53, 44, 60)))),
    "f_scan_bed": ((8, 8, 10, 22), (
        (1, "all", (12, 5, 20, 23)), (2, "all", (11, 20, 21, 24)), (3, "all", (12, 4, 20, 8)),)),
    "f_autodoc_couch": ((5, 14, 10, 25), (
        (2, "top", (5, 11, 26, 27)), (1, "front", (5, 4, 26, 9)))),
    "f_deckchair": ((2, 8, 3, 19), (
        (0, "top", (5, 16, 25, 27)), (1, "front", (5, 3, 25, 13)))),
    "f_lab_bench": ((4, 13, 18, 21), ((0, "top", (2, 2, 27, 26)),)),
    "f_logstool": ((11, 20, 20, 25), ((0, "top", (12, 12, 21, 16)),)),
    "f_speaker_cabinet": ((7, 9, 10, 20), (
        (1, "front", (7, 8, 24, 28)), (0, "top", (8, 3, 23, 5)))),
    "f_bigmirror": ((5, 6, 6, 18), ((1, "front", (9, 6, 21, 23)),)),
    "f_dialysis": ((6, 2, 14, 5), (
        (0, "top", (3, 1, 17, 5)), (2, "front", (2, 8, 17, 15)),
        (3, "front", (23, 8, 25, 16)), (4, "front", (2, 23, 17, 27)),
        (5, "all", (23, 6, 25, 8)), ((7, 8), "all", (3, 29, 17, 30)))),
    "f_anesthetic": ((19, 2, 26, 5), (
        (1, "front", (2, 18, 29, 28)), (3, "top", (16, 1, 29, 5)),
        (5, "front", (15, 8, 23, 15)), (6, "all", (2, 5, 4, 10)),
        (7, "all", (6, 2, 11, 7)))),
    "f_ventilator": ((19, 2, 27, 5), (
        (1, "front", (14, 21, 30, 27)), (2, "front", (22, 18, 28, 24)),
        (4, "top", (16, 1, 28, 5)), (5, "front", (15, 7, 28, 15)),
        (6, "all", (4, 11, 7, 18)), (7, "all", (4, 11, 5, 15)),
        ((8, 9), "all", (4, 29, 24, 30)))),
    "f_home_furnace": ((20, 18, 23, 25), (
        (1, "top", (17, 1, 29, 6)), (2, "front", (9, 20, 28, 29)),
        (3, "front", (9, 8, 28, 15)), (4, "all", (1, 3, 5, 22)))),
    "t_sai_box": ((6, 4, 25, 8), (
        (1, "front", (3, 11, 28, 29)), (2, "top", (4, 2, 27, 8)),
        ((5, 7), "all", (4, 29, 24, 30)))),
    "t_sai_box_damaged": ((6, 4, 25, 8), (
        (1, "front", (3, 11, 28, 29)), (2, "top", (4, 2, 27, 8)),
        ((5, 7), "all", (4, 29, 24, 30)))),
    "t_recycler": ((3, 10, 6, 26), (
        (1, "front", (7, 15, 24, 26)), (2, "top", (1, 1, 30, 7)),
        (3, "front", (9, 11, 22, 14)))),
    "t_ticket_machine": ((7, 22, 23, 28), (
        (1, "front", (6, 9, 25, 20)), (2, "all", (7, 20, 24, 21)),
        (4, "top", (1, 1, 30, 3)))),
    "t_covered_well": ((2, 23, 27, 27), (
        (0, "front", (2, 4, 29, 8)), (1, "top", (1, 1, 30, 30)),
        (2, "all", (2, 23, 28, 26)))),
    "t_support_l": ((10, 12, 20, 29), (
        ((0, 6), "top", (10, 2, 20, 8)), ((0, 6), "front", (9, 11, 21, 29)))),
    "t_sewage_pump": ((7, 9, 23, 19), (
        (0, "all", (8, 25, 23, 28)), (1, "front", (5, 6, 26, 25)),
        (2, "front", (9, 10, 22, 21)), (3, "top", (9, 1, 22, 4)))),
    "t_metal_ventilation_shutter": ((1, 1, 2, 30), (
        ((0, 15), "front", (3, 3, 28, 28)), ((0, 15), "top", (1, 1, 30, 2)))),
}


def collect(art, interior, atlas_safe):
    from fp3d_undead_models import surfaces
    recipes = panels | surfaces()
    result = {}
    for name, im in art:
        key = name.split("_season_")[0]
        if key not in objects and key not in recipes:
            continue
        swatch, details = recipes.get(key, (None, ()))
        if not swatch:
            patches = interior(im)
            if not patches:
                continue
            swatch = patches[0]
        try:
            base = atlas_safe(swatch, im)
            faces = tuple((i, face, atlas_safe(bounds, im)) for i, face, bounds in details)
        except AssertionError as error:
            raise ValueError((name, im.size, error.args)) from error
        # Unmarked pieces are made of the same material. Run its grain
        # across the lid and down the front without borrowing a neighbouring
        # label, handle, shadow or the perspective bevel.
        x, y, right, bottom = base
        if bottom - y >= 3:
            cut = y + (bottom - y) // 3
            lid, front = (x, y, right, cut), (x, cut + 1, right, bottom)
        elif right - x >= 3:
            cut = x + (right - x) // 3
            lid, front = (x, y, cut, bottom), (cut + 1, y, right, bottom)
        else:
            lid = front = base
        result[name] = (im.width, im.height, (lid, front, base), faces)
    if not recipes.keys() <= result.keys():
        raise ValueError(recipes.keys() - result.keys())
    return result
