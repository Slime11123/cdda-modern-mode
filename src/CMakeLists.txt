add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/third-party)

set(MAIN_CPP ${CMAKE_CURRENT_SOURCE_DIR}/main.cpp)
set(MESSAGES_CPP ${CMAKE_CURRENT_SOURCE_DIR}/messages.cpp)
set(RESOURCE_RC ${CMAKE_CURRENT_SOURCE_DIR}/resource.rc)

if (WIN32)
    set(RSRC_RC_DEP "${CMAKE_SOURCE_DIR}/data/cataicon.ico")
    set(RSRC_RC_DEP "${RSRC_RC_DEP};${CMAKE_SOURCE_DIR}/data/application_manifest.xml")
    set_source_files_properties(
            ${RESOURCE_RC}
            PROPERTIES
            OBJECT_DEPENDS "${RSRC_RC_DEP}")
endif ()

file(GLOB CATACLYSM_DDA_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp)

file(GLOB FP3D_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/fp3d_*.cpp)
if (ENABLE_FP3D)
    set_source_files_properties(main.cpp animation.cpp veh_interact.cpp veh_utils.cpp activity_actor.cpp activity_handlers.cpp character_body.cpp consumption.cpp handle_liquid.cpp melee.cpp ranged.cpp avatar_action.cpp gates.cpp map.cpp ballistics.cpp PROPERTIES COMPILE_DEFINITIONS ENABLE_FP3D)
    # Updated JSON may invalidate a cached parse during lobby or world loading.
    set_source_files_properties(flexbuffer_cache.cpp PROPERTIES COMPILE_DEFINITIONS ENABLE_FP3D)
    # Vehicle submenus, the action wheel and map driving restrictions use
    # the same camera and live menu services as handle_action.cpp.
    set_source_files_properties(vehicle_use.cpp realtime_vehicle.cpp action.cpp overmap_ui.cpp
        PROPERTIES COMPILE_DEFINITIONS ENABLE_FP3D)
    # Route remote action messages and spatial events through the hosting session.
    set_source_files_properties(realtime_player_simulation.cpp timed_event.cpp mission.cpp
        PROPERTIES COMPILE_DEFINITIONS ENABLE_FP3D)
    # Only opt the native attack actors into the creature animation event.
    set_property(SOURCE monattack.cpp mattack_actors.cpp APPEND PROPERTY
        COMPILE_DEFINITIONS ENABLE_FP3D_CREATURE_ATTACK)
    # Enable equipment hooks without opting the base character simulation into unrelated 3D logic.
    set_source_files_properties(character.cpp character_attire.cpp
        PROPERTIES COMPILE_DEFINITIONS ENABLE_FP3D_ITEM_ANIMATIONS)
    set_property(SOURCE character.cpp monster.cpp npc.cpp melee.cpp creature.cpp APPEND PROPERTY
        COMPILE_DEFINITIONS ENABLE_FP3D_PEER_IMPACTS)
    # Keep this definition local: unrelated game sources retain their baseline build.
    set_source_files_properties(sdltiles.cpp input.cpp input_context.cpp construction.cpp do_turn.cpp game.cpp handle_action.cpp cata_tiles.cpp main_menu.cpp newcharacter.cpp realtime_door_activity.cpp help.cpp npctalk.cpp npcmove.cpp trade_ui.cpp savegame_json.cpp iexamine.cpp options.cpp cata_imgui.cpp uilist.cpp popup.cpp input_popup.cpp morale.cpp bionics_ui.cpp mutation_ui.cpp inventory_ui.cpp ui_iteminfo.cpp ${FP3D_SOURCES}
        PROPERTIES COMPILE_DEFINITIONS ENABLE_FP3D)
    # Enable modern ImGui mod manager in both mod_manager_ui.cpp and worldfactory.cpp
    set_property(SOURCE mod_manager_ui.cpp worldfactory.cpp APPEND PROPERTY
        COMPILE_DEFINITIONS ENABLE_FP3D)
    # The minimap uses the same simulation generation as the realtime tile renderer.
    set_property(SOURCE pixel_minimap.cpp APPEND PROPERTY COMPILE_DEFINITIONS ENABLE_FP3D)
    # Keep the small-memory MinGW release build for the rest of the game, but
    # allow inlining and vectorization in the measured frame-critical loops.
    if(MINGW AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND CMAKE_CXX_FLAGS_RELEASE MATCHES "(^| )-O1( |$)")
        set_property(SOURCE lightmap.cpp map.cpp cata_tiles.cpp pixel_minimap.cpp
            fp3d_snapshot.cpp fp3d_compositor.cpp fp3d_iris_block_light.cpp
            fp3d_peer_view.cpp fp3d_peer_scene.cpp fp3d_admission.cpp sdltiles.cpp
            APPEND PROPERTY COMPILE_OPTIONS "$<$<CONFIG:Release>:-O3>")
    endif()
    # The native screens only need the optional menu adapter, not the 3D simulation.
    set_property(SOURCE advanced_inv.cpp armor_layers.cpp auto_note.cpp auto_pickup.cpp
        bodygraph.cpp character.cpp color.cpp computer_session.cpp diary_ui.cpp
        distraction_manager.cpp faction.cpp faction_camp.cpp mission_companion.cpp
        panels.cpp proficiency_ui.cpp safemode_ui.cpp smart_controller_ui.cpp
        game_inventory.cpp output.cpp worldfactory.cpp APPEND PROPERTY COMPILE_DEFINITIONS CDDA_MODERN_MENUS)
    set(FP3D_EOS_INCLUDE "" CACHE PATH "Official Epic Online Services SDK Include folder")
    set(FP3D_EOS_RUNTIME "" CACHE FILEPATH "Official signed Windows x64 EOS runtime library")
    set(FP3D_EOS_CLIENT_SETTINGS "" CACHE FILEPATH "Local JSON for a restricted EOS player client")
    if (WIN32 AND FP3D_EOS_CLIENT_SETTINGS AND NOT FP3D_EOS_INCLUDE)
        message(FATAL_ERROR "EOS player settings require FP3D_EOS_INCLUDE")
    endif()
    if (WIN32 AND FP3D_EOS_INCLUDE)
        if (NOT EXISTS "${FP3D_EOS_INCLUDE}/eos_sdk.h")
            message(FATAL_ERROR "FP3D_EOS_INCLUDE must point to the official EOS SDK Include folder")
        endif()
        set_property(SOURCE fp3d_eos_lobby.cpp APPEND PROPERTY COMPILE_DEFINITIONS FP3D_EOS_SDK)
        set_property(SOURCE fp3d_eos_lobby.cpp APPEND PROPERTY INCLUDE_DIRECTORIES "${FP3D_EOS_INCLUDE}")
        if (FP3D_EOS_CLIENT_SETTINGS)
            if (NOT EXISTS "${FP3D_EOS_RUNTIME}" OR NOT EXISTS "${FP3D_EOS_CLIENT_SETTINGS}")
                message(FATAL_ERROR "A packaged EOS build requires the signed runtime and private player-client JSON")
            endif()
            file(READ "${FP3D_EOS_CLIENT_SETTINGS}" eos_settings_json)
            set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${FP3D_EOS_CLIENT_SETTINGS}")
            foreach(field IN ITEMS product_id sandbox_id deployment_id client_id client_secret)
                string(JSON eos_${field} ERROR_VARIABLE json_error GET "${eos_settings_json}" "${field}")
                if (json_error OR NOT eos_${field} MATCHES "^[A-Za-z0-9_.=+/-]+$")
                    message(FATAL_ERROR "Missing or invalid EOS player-client setting: ${field}")
                endif()
            endforeach()
            configure_file(fp3d_eos_settings.h.in "${CMAKE_CURRENT_BINARY_DIR}/eos/fp3d_eos_settings.h" @ONLY)
            set_property(SOURCE fp3d_eos_lobby.cpp APPEND PROPERTY
                INCLUDE_DIRECTORIES "${CMAKE_CURRENT_BINARY_DIR}/eos")
            set_property(SOURCE fp3d_eos_lobby.cpp APPEND PROPERTY
                COMPILE_DEFINITIONS FP3D_EOS_BUNDLED_SETTINGS)
        endif()
    endif()
else()
    list(REMOVE_ITEM CATACLYSM_DDA_SOURCES ${FP3D_SOURCES})
endif()

list(REMOVE_ITEM CATACLYSM_DDA_SOURCES ${MAIN_CPP} ${MESSAGES_CPP})

file(GLOB CATACLYSM_DDA_HEADERS ${CMAKE_CURRENT_SOURCE_DIR}/*.h)

# Get GIT version strings
add_custom_target(
        get_version
        DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/version.h
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})

add_custom_command(
        OUTPUT ${CMAKE_CURRENT_SOURCE_DIR}/version.h
        COMMAND ${CMAKE_COMMAND} -P ${CMAKE_CURRENT_SOURCE_DIR}/version.cmake
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})

# Build tiles version if requested
if (TILES)
    add_library(
            cataclysm-tiles-common OBJECT
            ${CATACLYSM_DDA_SOURCES}
            ${CATACLYSM_DDA_HEADERS})
    target_include_directories(cataclysm-tiles-common INTERFACE ${CMAKE_CURRENT_SOURCE_DIR})

    target_link_libraries(cataclysm-tiles-common PUBLIC third-party)
    if (ENABLE_FP3D)
        # The cache serializes libmmd's character tracks. Its headers require C++20.
        set_source_files_properties(fp3d_vrm_cache.cpp PROPERTIES
            INCLUDE_DIRECTORIES "${CMAKE_CURRENT_SOURCE_DIR}/third-party/libmmd/include"
            SKIP_PRECOMPILE_HEADERS ON
            COMPILE_OPTIONS "$<IF:$<CXX_COMPILER_ID:MSVC>,/std:c++20,-std=c++20>")
        add_subdirectory(third-party/bullet)
        add_library(fp3d-mmd STATIC
            player_mmd/pmx_bridge.cpp
            player_mmd/pmx_rig.cpp
            third-party/libmmd/src/animation/animation.cpp
            third-party/libmmd/src/formats/pmx_reader.cpp
            third-party/libmmd/src/formats/vmd.cpp
            third-party/libmmd/src/internal/mapped_file.cpp
            third-party/libmmd/src/physics/physics.cpp)
        target_compile_features(fp3d-mmd PRIVATE cxx_std_20)
        target_compile_definitions(fp3d-mmd PRIVATE LIBMMD_MAX_DECODED_BYTES=134217728 LIBMMD_ENABLE_PHYSICS=1 LIBMMD_HAS_BULLET=1)
        target_include_directories(fp3d-mmd PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}
            third-party/libmmd/include
            third-party/libmmd/src/internal)
        target_link_libraries(fp3d-mmd PRIVATE BulletSoftBody)
        target_link_libraries(cataclysm-tiles-common PUBLIC fp3d-mmd)
        add_library(fp3d-mesh-simplifier STATIC
            third-party/meshoptimizer/allocator.cpp
            third-party/meshoptimizer/simplifier.cpp)
        target_link_libraries(cataclysm-tiles-common PUBLIC fp3d-mesh-simplifier)
        # Optional AMD SDK inputs. A plain SDL3 build has no AMD dependency.
        if (WIN32)
            set(FP3D_FSR2_SDK "" CACHE PATH "AMD FidelityFX-FSR2 v2.2.1 source root")
            set(FP3D_FSR2_DXC "" CACHE FILEPATH "DXC for the optional FP3D FSR 2 SDL GPU backend")
            set(FP3D_FSR3_INCLUDE "" CACHE PATH "AMD FidelityFX SDK 1.1.4 ffx-api/include")
            if (FP3D_FSR2_SDK)
                set(fsr2_src "${FP3D_FSR2_SDK}/src/ffx-fsr2-api")
                if (NOT EXISTS "${fsr2_src}/ffx_fsr2.cpp" OR NOT EXISTS "${FP3D_FSR2_DXC}")
                    message(FATAL_ERROR "FP3D FSR 2 requires the official v2.2.1 source and DXC executable")
                endif()
                find_package(Python3 REQUIRED COMPONENTS Interpreter)
                set(fsr2_inc "${CMAKE_CURRENT_BINARY_DIR}/fsr2-generated")
                set(fsr2_bytecode "${fsr2_inc}/fp3d_fsr2_dxil.inc")
                file(GLOB fsr2_shader_sources CONFIGURE_DEPENDS "${fsr2_src}/shaders/*")
                add_custom_command(OUTPUT "${fsr2_bytecode}"
                    COMMAND "${CMAKE_COMMAND}" -E make_directory "${fsr2_inc}"
                    COMMAND "${Python3_EXECUTABLE}"
                        "${CMAKE_SOURCE_DIR}/tools/fp3d_fsr2_compile.py"
                        "${FP3D_FSR2_DXC}" "${FP3D_FSR2_SDK}" "${fsr2_bytecode}"
                    DEPENDS "${CMAKE_SOURCE_DIR}/tools/fp3d_fsr2_compile.py" ${fsr2_shader_sources}
                    VERBATIM)
                add_library(fp3d-fsr2-vendor STATIC "${fsr2_src}/ffx_fsr2.cpp"
                    "${fsr2_src}/ffx_assert.cpp")
                target_compile_features(fp3d-fsr2-vendor PRIVATE cxx_std_17)
                set_property(SOURCE fp3d_fsr2_sdl.cpp fp3d_upscale_backend.cpp
                    APPEND PROPERTY COMPILE_DEFINITIONS CDDA_FSR2_SDL_ENABLED)
                set_source_files_properties(fp3d_fsr2_sdl.cpp PROPERTIES
                    SKIP_PRECOMPILE_HEADERS ON
                    COMPILE_OPTIONS "$<IF:$<CXX_COMPILER_ID:MSVC>,/std:c++20,-std=c++20>")
                set_property(SOURCE fp3d_fsr2_sdl.cpp
                    APPEND PROPERTY INCLUDE_DIRECTORIES "${fsr2_src}" "${fsr2_inc}")
                set_property(SOURCE fp3d_fsr2_sdl.cpp APPEND PROPERTY OBJECT_DEPENDS "${fsr2_bytecode}")
                target_link_libraries(cataclysm-tiles-common PUBLIC fp3d-fsr2-vendor)
            endif()
            if (FP3D_FSR3_INCLUDE)
                if (NOT EXISTS "${FP3D_FSR3_INCLUDE}/ffx_api/ffx_upscale.h")
                    message(FATAL_ERROR "FP3D FSR 3.1 requires AMD FidelityFX SDK 1.1.4 API headers")
                endif()
                set_property(SOURCE fp3d_upscale_backend.cpp
                    APPEND PROPERTY COMPILE_DEFINITIONS CDDA_FSR3_D3D12_ENABLED)
                set_property(SOURCE fp3d_upscale_backend.cpp
                    APPEND PROPERTY INCLUDE_DIRECTORIES "${FP3D_FSR3_INCLUDE}")
            endif()
        endif()
        if (WIN32)
            target_link_libraries(cataclysm-tiles-common PUBLIC shell32 winhttp crypt32 bcrypt ws2_32 iphlpapi)
        endif()
    endif()

    if (WIN32)
        add_definitions(-DUSE_WINMAIN)
        add_executable(
                cataclysm-tiles WIN32
                ${MAIN_CPP}
                ${MESSAGES_CPP}
                ${RESOURCE_RC})
        if (ENABLE_FP3D AND FP3D_EOS_INCLUDE)
            target_link_libraries(cataclysm-tiles-common PUBLIC dbghelp)
            if (FP3D_EOS_RUNTIME)
                set_property(TARGET cataclysm-tiles APPEND PROPERTY LINK_DEPENDS "${FP3D_EOS_RUNTIME}")
                add_custom_command(TARGET cataclysm-tiles POST_BUILD
                    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${FP3D_EOS_RUNTIME}"
                            "$<TARGET_FILE_DIR:cataclysm-tiles>/EOSSDK-Win64-Shipping.dll"
                    VERBATIM)
            endif()
        endif()
        if(MSYS2)
            set(_KEEP $<$<CONFIG:RelWithDebInfo,Debug>:objcopy
            --only-keep-debug
            $<TARGET_FILE:cataclysm-tiles>
            $<TARGET_FILE:cataclysm-tiles>.debug
            >)
            set(_STRIP $<$<CONFIG:RelWithDebInfo,Debug>:objcopy
            --strip-unneeded
            --add-gnu-debuglink=$<TARGET_FILE:cataclysm-tiles>.debug
            $<TARGET_FILE:cataclysm-tiles>
            >)
            add_custom_command(TARGET cataclysm-tiles POST_BUILD
                COMMAND "${_KEEP}"
                COMMAND "${_STRIP}"
                COMMAND_EXPAND_LISTS
            )
        else()
            # Use only our RT_MANIFEST from resource.rc
            target_link_options(cataclysm-tiles PRIVATE
                "LINKER:/MANIFEST:NO"
            )
        endif()
    else ()
        add_executable(cataclysm-tiles
                ${MAIN_CPP}
                ${MESSAGES_CPP})
    endif ()

    add_dependencies(cataclysm-tiles-common get_version)

    target_link_libraries(cataclysm-tiles PRIVATE cataclysm-tiles-common)
    target_compile_definitions(cataclysm-tiles-common PUBLIC TILES )
    if(NOT "${CMAKE_EXPORT_COMPILE_COMMANDS}")
        target_precompile_headers(cataclysm-tiles-common PUBLIC
            ${CMAKE_SOURCE_DIR}/pch/main-pch.hpp)
    endif ()
    if (LOCALIZE)
        target_include_directories(cataclysm-tiles-common PUBLIC
                ${LIBINTL_INCLUDE_DIR}
                ${ICONV_INCLUDE_DIR})
        target_link_libraries(cataclysm-tiles-common PUBLIC
                ${LIBINTL_LIBRARIES}
                ${ICONV_LIBRARIES})
    endif ()

    if (CMAKE_USE_PTHREADS_INIT)
        target_compile_options(cataclysm-tiles-common PUBLIC "-pthread")
    endif ()

    if (CMAKE_THREAD_LIBS_INIT)
        target_link_libraries(cataclysm-tiles-common PUBLIC ${CMAKE_THREAD_LIBS_INIT})
    endif ()

    target_link_libraries(cataclysm-tiles-common PUBLIC
        SDL3::SDL3 SDL3_image::SDL3_image SDL3_ttf::SDL3_ttf
    )
    if (SOUND)
        target_link_libraries(cataclysm-tiles-common PUBLIC SDL3_mixer::SDL3_mixer)
        add_definitions(-DSDL_SOUND)
    endif ()

    if (WIN32)
        # Global settings for Windows targets (at end)
        target_link_libraries(cataclysm-tiles-common PUBLIC gdi32.lib)
        target_link_libraries(cataclysm-tiles-common PUBLIC winmm.lib)
        target_link_libraries(cataclysm-tiles-common PUBLIC imm32.lib)
        target_link_libraries(cataclysm-tiles-common PUBLIC ole32.lib)
        target_link_libraries(cataclysm-tiles-common PUBLIC oleaut32.lib)
        target_link_libraries(cataclysm-tiles-common PUBLIC version.lib)
        target_link_libraries(cataclysm-tiles-common PUBLIC setupapi.lib)
        if (SOUND)
            target_link_libraries(cataclysm-tiles-common PUBLIC shlwapi.lib)
        endif()
        if (BACKTRACE)
            target_link_libraries(cataclysm-tiles-common PUBLIC dbghelp.lib)
            if (LIBBACKTRACE)
                target_link_libraries(cataclysm-tiles-common PUBLIC backtrace)
            endif ()
        endif ()
    elseif (APPLE)
        target_link_libraries(cataclysm-tiles-common PUBLIC "-framework CoreFoundation")
    endif ()

    if (LIBBACKTRACE)
        target_link_libraries(cataclysm-tiles-common PUBLIC backtrace)
    endif ()

    if (RELEASE)
        install(TARGETS cataclysm-tiles RUNTIME)
        if (WIN32 AND ENABLE_FP3D AND FP3D_EOS_INCLUDE AND FP3D_EOS_RUNTIME)
            install(FILES "${FP3D_EOS_RUNTIME}" DESTINATION "${CMAKE_INSTALL_BINDIR}"
                    RENAME EOSSDK-Win64-Shipping.dll)
        endif()
        if (ENABLE_FP3D)
            install(DIRECTORY ${CMAKE_SOURCE_DIR}/data/playeranimations
                    DESTINATION ${CMAKE_INSTALL_BINDIR}
                    COMPONENT playeranimations)
            # This third-party asset has its own noncommercial license notice.
            install(DIRECTORY "${CMAKE_SOURCE_DIR}/data/playermodels/DeepSeek"
                    DESTINATION "${CMAKE_INSTALL_BINDIR}/playermodels"
                    COMPONENT playermodels
                    FILES_MATCHING PATTERN "DeepSeek.vrm" PATTERN "LICENSE.txt")
        endif ()
    endif ()

    if (TARGET ZLIB::ZLIB)
        target_link_libraries(cataclysm-tiles-common PUBLIC ZLIB::ZLIB)
    else()
        target_link_libraries(cataclysm-tiles-common PUBLIC ${ZLIB_LIBRARIES})
    endif()

endif ()

# Build curses version if requested
if (CURSES)
    add_library(cataclysm-common OBJECT
            ${CATACLYSM_DDA_SOURCES}
            ${CATACLYSM_DDA_HEADERS})
    target_include_directories(cataclysm-common INTERFACE ${CMAKE_CURRENT_SOURCE_DIR})

    target_link_libraries(cataclysm-common PUBLIC third-party)

    if (WIN32)
        add_executable(cataclysm
                ${MAIN_CPP}
                ${MESSAGES_CPP}
                ${RESOURCE_RC})
        if(NOT MINGW)
            # Use only our RT_MANIFEST from resource.rc
            target_link_options(cataclysm PRIVATE
                "LINKER:/MANIFEST:NO"
            )
        endif()
    else ()
        add_executable(cataclysm
                ${MAIN_CPP}
                ${MESSAGES_CPP})
    endif ()

    add_dependencies(cataclysm-common get_version)
    target_link_libraries(cataclysm PRIVATE cataclysm-common)

    if (LOCALIZE)
        target_include_directories(cataclysm-common PUBLIC
                ${LIBINTL_INCLUDE_DIR}
                ${ICONV_INCLUDE_DIR})
        target_link_libraries(cataclysm-common PUBLIC
                ${LIBINTL_LIBRARIES}
                ${ICONV_LIBRARIES})
    endif ()

    target_include_directories(cataclysm-common PUBLIC
        ${CURSES_INCLUDE_DIR} ${NCURSES_INCLUDE_DIRS}
    )
    target_link_libraries(cataclysm-common PUBLIC ${CURSES_LIBRARIES})

    if (CMAKE_USE_PTHREADS_INIT)
        target_compile_options(cataclysm-common PUBLIC "-pthread")
    endif ()

    if (CMAKE_THREAD_LIBS_INIT)
        target_link_libraries(cataclysm-common PUBLIC ${CMAKE_THREAD_LIBS_INIT})
    endif ()

    if (WIN32)
        # Global settings for Windows targets (at end)
        if(USE_PDCURSES)
            target_compile_definitions(cataclysm-common PUBLIC USE_PDCURSES)
        endif()
        target_link_libraries(cataclysm-common PUBLIC gdi32.lib)
        target_link_libraries(cataclysm-common PUBLIC winmm.lib)
        target_link_libraries(cataclysm-common PUBLIC imm32.lib)
        target_link_libraries(cataclysm-common PUBLIC ole32.lib)
        target_link_libraries(cataclysm-common PUBLIC oleaut32.lib)
        target_link_libraries(cataclysm-common PUBLIC version.lib)
        if (BACKTRACE)
            target_link_libraries(cataclysm-common PUBLIC dbghelp.lib)
        endif ()
    elseif (APPLE)
        target_link_libraries(cataclysm-common PUBLIC "-framework CoreFoundation")
    endif ()

    if (LIBBACKTRACE)
        target_link_libraries(cataclysm-common PUBLIC backtrace)
    endif ()

    if (RELEASE)
        install(TARGETS cataclysm RUNTIME)
    endif ()

    if (TARGET ZLIB::ZLIB)
        target_link_libraries(cataclysm-common PUBLIC ZLIB::ZLIB)
    else()
        target_link_libraries(cataclysm-common PUBLIC ${ZLIB_LIBRARIES})
    endif()
endif ()

if (MINGW AND NOT RELEASE)
    # Try to Install shared libraries for dev builds
    # Note: It is specific to MSYS2 and uses hardcoded versions so
    # probably it will fail if you run it :)

    # GCC-specific libraries and zlib
    find_library(RuntimeLib_GCC_S_DW2_1  "gcc_s_dw2-1")
    find_library(RuntimeLib_STDC_PP_6    "stdc++-6")
    find_library(RuntimeLib_WINPTHREAD_1 "winpthread-1")
    find_library(RuntimeLib_zlib  "zlib1")

    set(RuntimeLib_GCC_ALL
            ${RuntimeLib_GCC_S_DW2_1}
            ${RuntimeLib_STDC_PP_6}
            ${RuntimeLib_WINPTHREAD_1}
            ${RuntimeLib_zlib})
    if (TILES)
        # SDL3 can have a varius deps. Here you are the MSYS2 ones...
        find_library(RuntimeLib_SDL3  "SDL3")
        find_library(RuntimeLib_SDL3_IMG  "SDL3_image")
        find_library(RuntimeLib_png  "libpng16-16")
        find_library(RuntimeLib_jpeg  "libjpeg-8")
        find_library(RuntimeLib_jbig  "libjbig-0")
        find_library(RuntimeLib_tiff  "libtiff-5")
        find_library(RuntimeLib_webp  "libwebp-5")
        find_library(RuntimeLib_lzma  "liblzma-5")
        find_library(RuntimeLib_bz2  "libbz2-1")
        find_library(RuntimeLib_hb  "libharfbuzz-0")
        find_library(RuntimeLib_SDL3_TTF  "SDL3_ttf")
        find_library(RuntimeLib_ft  "libfreetype-6")
        find_library(RuntimeLib_glib  "libglib-2.0-0")
        set(RuntimeLib_SDL
                ${RuntimeLib_SDL3}
                ${RuntimeLib_SDL3_IMG}
                ${RuntimeLib_png}
                ${RuntimeLib_jpeg}
                ${RuntimeLib_jbig}
                ${RuntimeLib_tiff}
                ${RuntimeLib_webp}
                ${RuntimeLib_lzma}
                ${RuntimeLib_bz2}
                ${RuntimeLib_hb}
                ${RuntimeLib_SDL3_TTF}
                ${RuntimeLib_ft}
                ${RuntimeLib_glib})
        if (SOUND)
            find_library(RuntimeLib_SDL_SND  "SDL3_mixer")
            find_library(RuntimeLib_flac  "libFLAC-8")
            find_library(RuntimeLib_ogg  "libogg-0")
            find_library(RuntimeLib_flu  "libfluidsynth-1")
            find_library(RuntimeLib_port  "libportaudio-2")
            find_library(RuntimeLib_snd  "libsndfile-1")
            find_library(RuntimeLib_vorb  "libvorbis-0")
            find_library(RuntimeLib_vorb_enc  "libvorbisenc-2")
            find_library(RuntimeLib_vorb_f  "libvorbisfile-3")
            find_library(RuntimeLib_mod  "libmodplug-1")
            find_library(RuntimeLib_mpeg  "smpeg2")
            set(RuntimeLib_SDL_SOUND
                    ${RuntimeLib_SDL_SND}
                    ${RuntimeLib_flac}
                    ${RuntimeLib_ogg}
                    ${RuntimeLib_flu}
                    ${RuntimeLib_port}
                    ${RuntimeLib_snd}
                    ${RuntimeLib_vorb}
                    ${RuntimeLib_vorb_enc}
                    ${RuntimeLib_vorb_f}
                    ${RuntimeLib_mod}
                    ${RuntimeLib_mpeg})
        endif ()
    endif ()
    install(FILES ${RuntimeLib_GCC_ALL}
            ${RuntimeLib_LOCALIZE}
            ${RuntimeLib_SDL}
            ${RuntimeLib_SDL_SOUND}
            TYPE BIN)
endif ()
