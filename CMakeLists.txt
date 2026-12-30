cmake_minimum_required(VERSION 3.25)
project(DivinityPort LANGUAGES C)
enable_testing()

set(DIV_ARCH x86_64 CACHE STRING "Target architecture")
set_property(CACHE DIV_ARCH PROPERTY STRINGS x86_64 aarch64 win64 macos_arm64)
set(DIV_BUILD_MODE Verification CACHE STRING "Ada build mode")
set_property(CACHE DIV_BUILD_MODE PROPERTY STRINGS Verification Release)
option(DIV_SANITIZERS "Enable address and undefined behavior checks" OFF)
option(DIV_HEADLESS_ONLY "Build without SDL" OFF)
option(DIV_ENABLE_SDL "Enable SDL support in the app shell" OFF)
option(DIV_PORTABLE_LINUX_DLOPEN "Load Linux SDL2/X11/ALSA via dlopen without DT_NEEDED" OFF)
if(WIN32)
    set(default_sdl 3)
else()
    set(default_sdl 2)
endif()
set(DIV_SDL_MAJOR ${default_sdl} CACHE STRING "SDL major version")
if(NOT DIV_ARCH MATCHES "^(x86_64|aarch64|win64|macos_arm64)$" OR
   NOT DIV_BUILD_MODE MATCHES "^(Verification|Release)$" OR NOT DIV_SDL_MAJOR MATCHES "^[23]$")
    message(FATAL_ERROR "Invalid architecture, build mode or SDL version")
endif()
set(c_flags -std=c23 -Wall -Wextra -Werror)
add_compile_options(${c_flags})
if(DIV_SANITIZERS)
    set(san_flags -fsanitize=address,undefined -fno-omit-frame-pointer)
    add_compile_options(${san_flags})
    add_link_options(${san_flags})
endif()

find_program(GPRBUILD gprbuild REQUIRED)
string(TOLOWER "${DIV_BUILD_MODE}" ada_mode)
set(ada_root "${CMAKE_BINARY_DIR}/ada/${DIV_ARCH}/${ada_mode}")
set(ada_lib "${ada_root}/lib/libdivinity_core.a")
add_custom_target(divinity_ada
    COMMAND "${GPRBUILD}" -p -P divinity.gpr -XARCH=${DIV_ARCH} -XMODE=${ada_mode} "-XADA_OUT=${ada_root}"
    COMMAND "${CMAKE_COMMAND}" "-DADA_LIB=${ada_lib}" "-DADA_OBJ_DIR=${ada_root}/obj"
            "-DNM_TOOL=${CMAKE_NM}" -P cmake/check_ada_symbols.cmake
    BYPRODUCTS "${ada_lib}"
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" VERBATIM)

get_filename_component(gnat_bin "${GPRBUILD}" DIRECTORY)
set(ada_drivers "${CMAKE_C_COMPILER}")
if(DIV_ARCH STREQUAL "macos_arm64")
    if(DEFINED ENV{GNAT_ROOT} AND EXISTS "$ENV{GNAT_ROOT}/bin/gcc")
        list(APPEND ada_drivers "$ENV{GNAT_ROOT}/bin/gcc")
    endif()
    if(DEFINED ENV{HOME} AND EXISTS "$ENV{HOME}/tools/gnat-arm64/gnat/bin/gcc")
        list(APPEND ada_drivers "$ENV{HOME}/tools/gnat-arm64/gnat/bin/gcc")
    endif()
endif()
if(NOT CMAKE_CROSSCOMPILING OR DIV_ARCH STREQUAL "macos_arm64")
    list(APPEND ada_drivers "${gnat_bin}/gcc")
elseif(DIV_ARCH STREQUAL "win64")
    list(APPEND ada_drivers "${gnat_bin}/x86_64-w64-mingw32-gcc")
else()
    list(APPEND ada_drivers "${gnat_bin}/aarch64-linux-gnu-gcc")
endif()
foreach(driver IN LISTS ada_drivers)
    execute_process(COMMAND "${driver}" -print-file-name=adalib
        OUTPUT_VARIABLE adalib OUTPUT_STRIP_TRAILING_WHITESPACE)
    if(IS_ABSOLUTE "${adalib}" AND EXISTS "${adalib}/libgnat.a")
        set(gnat "${adalib}/libgnat.a")
        break()
    endif()
endforeach()
if(NOT gnat)
    message(FATAL_ERROR "Cannot locate target libgnat.a for ${DIV_ARCH}")
endif()
if(WIN32)
    add_link_options(-Wl,--stack,8388608)
    set(platform_libs ws2_32 bcrypt m pthread)
elseif(APPLE)
    set(platform_libs m pthread)
else()
    set(platform_libs m pthread ${CMAKE_DL_LIBS})
endif()

add_library(div_formats STATIC
    src_c/formats/div_bd_gr2.c
    src_c/formats/div_bd_gr2_load.c
    src_c/formats/div_cmp_audio.c
    src_c/formats/div_imagelist.c
    src_c/formats/div_lmk_museum.c
    src_c/formats/div_text_dialog.c
    src_c/formats/div_world.c
    src_c/formats/div_world_scene.c
    src_c/formats/div_tga_lzb.c
    src_c/formats/div_story000.c
    src_c/formats/div_retail_data.c
    src_c/formats/div_retail_gfx.c
    src_c/formats/div_save_world_data.c)
add_library(div_audio STATIC
    src_c/audio/div_live_audio.c
    src_c/audio/div_eax_dsp.c
    src_c/audio/div_occlusion.c
    src_c/audio/div_openal_bridge.c
    src_c/audio/div_soundtrack.c)
add_library(div_media STATIC
    src_c/media/div_bink1.c
    src_c/media/div_bink1_codec.c
    src_c/media/div_mpeg1.c
    src_c/media/div_mpeg1_video.c
    src_c/media/div_mpeg1_audio.c)
if(UNIX)
    target_link_libraries(div_media PUBLIC m)
endif()
add_library(div_platform STATIC src_c/platform/platform_sdl.c)
if(DIV_HEADLESS_ONLY OR NOT DIV_ENABLE_SDL)
    target_compile_definitions(div_platform PRIVATE DIV_HEADLESS_ONLY=1)
elseif(UNIX AND NOT APPLE AND DIV_PORTABLE_LINUX_DLOPEN)
    target_compile_definitions(div_platform PUBLIC DIV_PORTABLE_LINUX_DLOPEN=1 DIV_SDL_MAJOR=2)
    target_link_libraries(div_platform PUBLIC ${CMAKE_DL_LIBS})
else()
    if(DIV_WIN64_SDL3_ROOT)
        list(PREPEND CMAKE_PREFIX_PATH "${DIV_WIN64_SDL3_ROOT}")
    endif()
    find_package(SDL${DIV_SDL_MAJOR} CONFIG REQUIRED)
    target_link_libraries(div_platform PUBLIC SDL${DIV_SDL_MAJOR}::SDL${DIV_SDL_MAJOR})
    target_compile_definitions(div_platform PUBLIC DIV_SDL_MAJOR=${DIV_SDL_MAJOR})
endif()
add_library(div_render STATIC
    src_c/render/render_bd3d.c
    src_c/render/render_gl.c
    src_c/render/render_hd2d.c
    src_c/render/render_water.c
    src_c/render/render_upscale.c
    src_c/render/render_screenshot.c)
add_library(div_net STATIC src_c/net/div_net.c)
if(WIN32)
    target_link_libraries(div_net PUBLIC ws2_32)
endif()
foreach(lib IN ITEMS div_formats div_audio div_media div_platform div_render div_net)
    target_include_directories(${lib} PUBLIC include)
endforeach()
target_link_libraries(div_render PUBLIC div_formats)
target_link_libraries(div_audio PUBLIC div_formats)
if(UNIX)
    target_link_libraries(div_audio PUBLIC m ${CMAKE_DL_LIBS})
endif()

add_library(div_common INTERFACE)
target_include_directories(div_common INTERFACE include src_c/setup)
target_link_libraries(div_common INTERFACE "${ada_lib}" "${gnat}" ${platform_libs})
add_dependencies(div_common divinity_ada)
file(GLOB l0 CONFIGURE_DEPENDS src_c/vfs/div_vfs.c src_c/setup/div_sha256.c src_c/setup/div_setup.c)
if(l0)
    add_library(div_support STATIC ${l0})
    target_include_directories(div_support PRIVATE include src_c/setup)
    target_link_libraries(div_common INTERFACE div_support)
endif()

add_library(div_ui STATIC src_c/ui/div_ui_hud.c src_c/ui/div_i18n_lore.c src_c/ui/div_side_borders.c src_c/ui/div_retail_ui.c)
target_include_directories(div_ui PUBLIC include PRIVATE src_c/setup)
target_link_libraries(div_ui PUBLIC div_render div_formats div_support)
if(UNIX)
    target_link_libraries(div_ui PUBLIC m)
endif()
add_library(div_editor STATIC src_c/editor/div_editor.c)
target_include_directories(div_editor PUBLIC include)

function(div_program name source)
    if(NOT EXISTS "${CMAKE_SOURCE_DIR}/${source}")
        message(STATUS "${source} pending, building diagnostic entry point")
        set(source "${CMAKE_CURRENT_BINARY_DIR}/${name}_pending.c")
        file(GENERATE OUTPUT "${source}" CONTENT
            "#include <stdio.h>\nint main(void) { fputs(\"${name} source pending\\n\", stderr); return 77; }\n")
    endif()
    add_executable(${name} "${source}")
    target_link_libraries(${name} PRIVATE div_common)
endfunction()
div_program(divinity-port src_c/app/main.c)
target_sources(divinity-port PRIVATE src_c/app/div_play_loop.c src_c/app/div_story_runtime.c src_c/app/div_osiris_runtime.c src_c/app/div_world_sim.c)
target_link_libraries(divinity-port PRIVATE div_audio div_media div_render div_platform div_net div_ui div_editor)
if(DIV_HEADLESS_ONLY OR NOT DIV_ENABLE_SDL)
    target_compile_definitions(divinity-port PRIVATE DIV_HEADLESS_ONLY=1)
endif()
add_executable(divinity-setup src_c/installer/divinity_setup_main.c)
target_include_directories(divinity-setup PRIVATE include src_c/setup)
target_link_libraries(divinity-setup PRIVATE div_support ${platform_libs})
foreach(test IN ITEMS test_abi_layout test_zero_alloc_tick test_vfs_setup)
    div_program(${test} "tests/${test}.c")
    add_test(NAME ${test} COMMAND ${test})
    if(NOT EXISTS "${CMAKE_SOURCE_DIR}/tests/${test}.c")
        set_tests_properties(${test} PROPERTIES SKIP_RETURN_CODE 77)
    endif()
endforeach()
add_executable(test_formats_dd1 tests/test_formats_dd1.c)
target_link_libraries(test_formats_dd1 PRIVATE div_formats m)
add_test(NAME test_formats_dd1 COMMAND test_formats_dd1)

add_executable(test_osiris_vm tests/test_osiris_vm.c)
target_link_libraries(test_osiris_vm PRIVATE div_formats div_common)
add_test(NAME test_osiris_vm COMMAND test_osiris_vm)

add_executable(test_audio_media tests/test_audio_media.c)
target_link_libraries(test_audio_media PRIVATE div_audio div_media m ${CMAKE_DL_LIBS})
add_test(NAME test_audio_media COMMAND test_audio_media)

add_executable(test_gameplay_m2 tests/test_gameplay_m2.c src_c/app/div_story_runtime.c src_c/app/div_osiris_runtime.c src_c/app/div_world_sim.c)
target_include_directories(test_gameplay_m2 PRIVATE include src_c/app src_c/setup)
target_link_libraries(test_gameplay_m2 PRIVATE div_formats div_media div_common)
if(UNIX)
    target_link_libraries(test_gameplay_m2 PRIVATE m)
endif()
add_test(NAME test_gameplay_m2 COMMAND test_gameplay_m2)

add_executable(test_l3_world_creatures tests/test_l3_world_creatures.c src_c/app/div_story_runtime.c src_c/app/div_osiris_runtime.c src_c/app/div_world_sim.c)
target_include_directories(test_l3_world_creatures PRIVATE include src_c/app src_c/setup)
target_link_libraries(test_l3_world_creatures PRIVATE div_render div_formats div_render div_common)
if(UNIX)
    target_link_libraries(test_l3_world_creatures PRIVATE m)
endif()
add_test(NAME test_l3_world_creatures COMMAND test_l3_world_creatures)

add_executable(test_l3_story_dialogs tests/test_l3_story_dialogs.c src_c/app/div_story_runtime.c src_c/app/div_osiris_runtime.c)
target_include_directories(test_l3_story_dialogs PRIVATE include src_c/app src_c/setup)
target_link_libraries(test_l3_story_dialogs PRIVATE div_formats div_common)
if(UNIX)
    target_link_libraries(test_l3_story_dialogs PRIVATE m)
endif()
add_test(NAME test_l3_story_dialogs COMMAND test_l3_story_dialogs)

add_executable(test_osiris_rete_vm tests/test_osiris_rete_vm.c src_c/app/div_story_runtime.c src_c/app/div_osiris_runtime.c)
target_include_directories(test_osiris_rete_vm PRIVATE include src_c/app src_c/setup)
target_link_libraries(test_osiris_rete_vm PRIVATE div_formats div_common)
if(UNIX)
    target_link_libraries(test_osiris_rete_vm PRIVATE m)
endif()
add_test(NAME test_osiris_rete_vm COMMAND test_osiris_rete_vm)

add_executable(test_retail_world_data tests/test_retail_world_data.c)
target_include_directories(test_retail_world_data PRIVATE include)
target_link_libraries(test_retail_world_data PRIVATE div_formats div_common)
if(UNIX)
    target_link_libraries(test_retail_world_data PRIVATE m)
endif()
add_test(NAME test_retail_world_data COMMAND test_retail_world_data)

add_executable(test_retail_world_pop tests/test_retail_world_pop.c src_c/app/div_story_runtime.c src_c/app/div_osiris_runtime.c src_c/app/div_world_sim.c)
target_include_directories(test_retail_world_pop PRIVATE include src_c/app src_c/setup)
target_link_libraries(test_retail_world_pop PRIVATE div_formats div_common)
if(UNIX)
    target_link_libraries(test_retail_world_pop PRIVATE m)
endif()
add_test(NAME test_retail_world_pop COMMAND test_retail_world_pop)

add_executable(test_retail_rpg_systems tests/test_retail_rpg_systems.c src_c/app/div_story_runtime.c src_c/app/div_osiris_runtime.c src_c/app/div_world_sim.c)
target_include_directories(test_retail_rpg_systems PRIVATE include src_c/app src_c/setup)
target_link_libraries(test_retail_rpg_systems PRIVATE div_formats div_common)
if(UNIX)
    target_link_libraries(test_retail_rpg_systems PRIVATE m)
endif()
add_test(NAME test_retail_rpg_systems COMMAND test_retail_rpg_systems)

add_executable(test_retail_gfx_ui tests/test_retail_gfx_ui.c)
target_include_directories(test_retail_gfx_ui PRIVATE include)
target_link_libraries(test_retail_gfx_ui PRIVATE div_formats div_common)
if(UNIX)
    target_link_libraries(test_retail_gfx_ui PRIVATE m)
endif()
add_test(NAME test_retail_gfx_ui COMMAND test_retail_gfx_ui)

add_executable(test_l3_ui_rpg tests/test_l3_ui_rpg.c src_c/app/div_story_runtime.c src_c/app/div_osiris_runtime.c src_c/app/div_world_sim.c)
target_include_directories(test_l3_ui_rpg PRIVATE include src_c/app src_c/setup)
target_link_libraries(test_l3_ui_rpg PRIVATE div_ui div_render div_formats div_render div_common div_platform)
if(UNIX)
    target_link_libraries(test_l3_ui_rpg PRIVATE m)
endif()
add_test(NAME test_l3_ui_rpg COMMAND test_l3_ui_rpg)
add_executable(test_retail_skills_and_dk tests/test_retail_skills_and_dk.c src_c/app/div_story_runtime.c src_c/app/div_osiris_runtime.c src_c/app/div_world_sim.c)
target_include_directories(test_retail_skills_and_dk PRIVATE include src_c/app src_c/setup)
target_link_libraries(test_retail_skills_and_dk PRIVATE div_formats div_common div_ui div_render div_platform)
if(UNIX)
    target_link_libraries(test_retail_skills_and_dk PRIVATE m)
endif()
add_test(NAME test_retail_skills_and_dk COMMAND test_retail_skills_and_dk)
add_executable(test_retail_parity_v5 tests/test_retail_parity_v5.c src_c/app/div_story_runtime.c src_c/app/div_osiris_runtime.c src_c/app/div_world_sim.c)
target_include_directories(test_retail_parity_v5 PRIVATE include src_c/app src_c/setup)
target_link_libraries(test_retail_parity_v5 PRIVATE div_audio div_media div_formats div_render div_ui div_platform div_common)
if(UNIX)
    target_link_libraries(test_retail_parity_v5 PRIVATE m ${CMAKE_DL_LIBS})
endif()
add_test(NAME test_retail_parity_v5 COMMAND test_retail_parity_v5)

add_executable(test_l3_media_audio tests/test_l3_media_audio.c)
target_include_directories(test_l3_media_audio PRIVATE include)
target_link_libraries(test_l3_media_audio PRIVATE div_audio div_media div_formats m ${CMAKE_DL_LIBS})
add_test(NAME test_l3_media_audio COMMAND test_l3_media_audio)

add_executable(test_l3_net_script_portable tests/test_l3_net_script_portable.c)
target_include_directories(test_l3_net_script_portable PRIVATE include)
target_link_libraries(test_l3_net_script_portable PRIVATE div_net div_platform div_common m ${CMAKE_DL_LIBS})
add_test(NAME test_l3_net_script_portable COMMAND test_l3_net_script_portable)

add_executable(test_render_hd2d tests/test_render_hd2d.c)
target_link_libraries(test_render_hd2d PRIVATE div_render div_platform m)
add_test(NAME test_render_hd2d COMMAND test_render_hd2d)

add_executable(test_combat_barrelmancy tests/test_combat_barrelmancy.c)
target_link_libraries(test_combat_barrelmancy PRIVATE div_common)
add_test(NAME test_combat_barrelmancy COMMAND test_combat_barrelmancy)

add_executable(test_coop_lockstep tests/test_coop_lockstep.c)
target_link_libraries(test_coop_lockstep PRIVATE div_net div_common)
add_test(NAME test_coop_lockstep COMMAND test_coop_lockstep)

add_executable(test_bd_acts_3d tests/test_bd_acts_3d.c)
target_link_libraries(test_bd_acts_3d PRIVATE div_render m)
add_test(NAME test_bd_acts_3d COMMAND test_bd_acts_3d)

add_executable(test_editor_ui_i18n tests/test_editor_ui_i18n.c)
target_link_libraries(test_editor_ui_i18n PRIVATE div_ui div_editor div_formats div_render div_support)
if(UNIX)
    target_link_libraries(test_editor_ui_i18n PRIVATE m)
endif()
add_test(NAME test_editor_ui_i18n COMMAND test_editor_ui_i18n)

add_executable(test_borders_qol_ui tests/test_borders_qol_ui.c)
target_link_libraries(test_borders_qol_ui PRIVATE div_ui div_render div_platform)
if(UNIX)
    target_link_libraries(test_borders_qol_ui PRIVATE m)
endif()
add_test(NAME test_borders_qol_ui COMMAND test_borders_qol_ui)

add_executable(test_legacy_soulforge tests/test_legacy_soulforge.c)
target_link_libraries(test_legacy_soulforge PRIVATE div_common)
add_test(NAME test_legacy_soulforge COMMAND test_legacy_soulforge)

add_executable(test_rifts_divinity_plus tests/test_rifts_divinity_plus.c)
target_link_libraries(test_rifts_divinity_plus PRIVATE div_common)
add_test(NAME test_rifts_divinity_plus COMMAND test_rifts_divinity_plus)

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_options(test_zero_alloc_tick PRIVATE -Wl,--wrap=malloc,--wrap=calloc,--wrap=realloc,--wrap=free,--wrap=aligned_alloc,--wrap=posix_memalign)
endif()

if(CMAKE_CROSSCOMPILING)
    find_program(HOST_CC NAMES cc gcc clang NO_CMAKE_FIND_ROOT_PATH REQUIRED)
    set(embed "${CMAKE_CURRENT_BINARY_DIR}/host-tools/div_embed")
    add_custom_command(OUTPUT "${embed}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/host-tools"
        COMMAND "${HOST_CC}" ${c_flags} "${CMAKE_SOURCE_DIR}/tools/div_embed.c" -o "${embed}"
        DEPENDS tools/div_embed.c VERBATIM)
    add_custom_target(div_embed DEPENDS "${embed}")
else()
    add_executable(div_embed tools/div_embed.c)
    set(embed div_embed)
endif()
set(shaders shaders/hd2d.vert shaders/hd2d.frag shaders/water.frag shaders/bloom.frag
    shaders/bd_skin.vert shaders/bd_skin.frag)
target_include_directories(div_render PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
if(TARGET div_embed)
foreach(shader IN LISTS shaders)
    set(shader "${CMAKE_SOURCE_DIR}/${shader}")
    get_filename_component(filename "${shader}" NAME)
    string(MAKE_C_IDENTIFIER "${filename}" symbol)
    set(header "${CMAKE_CURRENT_BINARY_DIR}/${filename}.h")
    add_custom_command(OUTPUT "${header}"
        COMMAND "${embed}" "${shader}" "${header}" "${symbol}"
        DEPENDS div_embed "${shader}" VERBATIM)
    target_sources(div_render PRIVATE "${header}")
endforeach()
endif()
