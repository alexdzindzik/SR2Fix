cmake_minimum_required(VERSION 3.20)
project(SR2Fix VERSION 0.1.0 LANGUAGES CXX RC)

if(NOT CMAKE_SIZEOF_VOID_P EQUAL 4)
    message(FATAL_ERROR "SR2_pc.exe e 32-bit: configure com -A Win32 (x86).")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# CRT estatico: a DLL nao depende de nenhum runtime instalado na maquina.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

add_compile_definitions(UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX
                        SR2FIX_VERSION="${PROJECT_VERSION}")
add_compile_options(/W4 /permissive- /utf-8 /EHsc)

# Shaders: compilados com o fxc do Windows SDK e embutidos como bytes
file(GLOB _fxc_candidates "C:/Program Files (x86)/Windows Kits/10/bin/*/x86/fxc.exe")
list(SORT _fxc_candidates)
list(REVERSE _fxc_candidates)
find_program(FXC_EXE fxc HINTS ${_fxc_candidates})
if(NOT FXC_EXE AND _fxc_candidates)
    list(GET _fxc_candidates 0 FXC_EXE)
endif()
if(NOT FXC_EXE)
    message(FATAL_ERROR "fxc.exe (Windows SDK) nao encontrado")
endif()
set(SHADER_OUT ${CMAKE_BINARY_DIR}/generated/shaders)
file(MAKE_DIRECTORY ${SHADER_OUT})
add_custom_command(
    OUTPUT ${SHADER_OUT}/color_grade_ps.h
    COMMAND ${FXC_EXE} /nologo /T ps_2_a /E main /O3 /Vn g_colorGradePs /Fh ${SHADER_OUT}/color_grade_ps.h
            ${CMAKE_SOURCE_DIR}/src/shaders/color_grade.hlsl
    DEPENDS ${CMAKE_SOURCE_DIR}/src/shaders/color_grade.hlsl
    COMMENT "Compilando color_grade.hlsl")
foreach(_sh vs_main:vs_3_0:g_ssaoVs ps_ao:ps_3_0:g_ssaoPsAo ps_blur:ps_3_0:g_ssaoPsBlur)
    string(REPLACE ":" ";" _p ${_sh})
    list(GET _p 0 _entry)
    list(GET _p 1 _prof)
    list(GET _p 2 _var)
    add_custom_command(
        OUTPUT ${SHADER_OUT}/ssao_${_entry}.h
        COMMAND ${FXC_EXE} /nologo /T ${_prof} /E ${_entry} /O3 /Vn ${_var} /Fh ${SHADER_OUT}/ssao_${_entry}.h
                ${CMAKE_SOURCE_DIR}/src/shaders/ssao.hlsl
        DEPENDS ${CMAKE_SOURCE_DIR}/src/shaders/ssao.hlsl
        COMMENT "Compilando ssao.hlsl (${_entry})")
endforeach()

foreach(_taps 8 12 16)
    add_custom_command(
        OUTPUT ${SHADER_OUT}/shadow_soft_${_taps}.h
        COMMAND ${FXC_EXE} /nologo /T ps_3_0 /E main /O3 /DTAPS=${_taps} /Vn g_shadowSoft${_taps} /Fh ${SHADER_OUT}/shadow_soft_${_taps}.h
                ${CMAKE_SOURCE_DIR}/src/shaders/shadow_soft.hlsl
        DEPENDS ${CMAKE_SOURCE_DIR}/src/shaders/shadow_soft.hlsl
        COMMENT "Compilando shadow_soft.hlsl (${_taps} leituras)")
endforeach()

add_custom_command(
    OUTPUT ${SHADER_OUT}/bloom_composite.h
    COMMAND ${FXC_EXE} /nologo /T ps_3_0 /E main /O3 /Vn g_bloomComposite /Fh ${SHADER_OUT}/bloom_composite.h
            ${CMAKE_SOURCE_DIR}/src/shaders/bloom_composite.hlsl
    DEPENDS ${CMAKE_SOURCE_DIR}/src/shaders/bloom_composite.hlsl
    COMMENT "Compilando bloom_composite.hlsl")

# Codigo comum (testavel sem o jogo)
add_library(sr2fix_core STATIC
    src/core/config.cpp
    src/core/log.cpp
    src/core/crash.cpp
    src/core/patch.cpp
    src/hooks/iat.cpp
    src/util/sysinfo.cpp
    src/fixes/timing_probe.cpp
    src/fixes/d3d_probe.cpp
    src/fixes/window_fix.cpp
    src/fixes/frame_limiter.cpp
    src/fixes/resolution_fix.cpp
    src/fixes/mem_diag.cpp
    src/fixes/mem_track.cpp
    src/fixes/sim_stats.cpp
    src/fixes/anim_guard.cpp
    src/fixes/io_fix.cpp
    src/fixes/color_grade.cpp
    src/fixes/draw_dist.cpp
    src/fixes/prompt_fix.cpp
    src/fixes/camera_fix.cpp
    src/fixes/car_recenter.cpp
    src/fixes/car_slide.cpp
    src/fixes/pad_shortcuts.cpp
    src/fixes/kbm_watch.cpp
    src/fixes/screenshot.cpp
    src/fixes/intro_skip.cpp
    src/fixes/perf_fix.cpp
    src/fixes/lod_force.cpp
    src/fixes/preload.cpp
    src/fixes/loose_files.cpp
    src/fixes/shadow_fix.cpp
    src/fixes/post_fx.cpp
    src/fixes/frame_trace.cpp
    src/fixes/ssao.cpp
    src/fixes/font_hd.cpp
    src/fixes/overlay.cpp
    src/fixes/overlay_draw.cpp
    src/fixes/game_clock.cpp
    src/fixes/pool_diag.cpp
    ${SHADER_OUT}/color_grade_ps.h
    ${SHADER_OUT}/ssao_vs_main.h
    ${SHADER_OUT}/ssao_ps_ao.h
    ${SHADER_OUT}/shadow_soft_8.h
    ${SHADER_OUT}/shadow_soft_12.h
    ${SHADER_OUT}/shadow_soft_16.h
    ${SHADER_OUT}/ssao_ps_blur.h
    ${SHADER_OUT}/bloom_composite.h
)
target_include_directories(sr2fix_core PUBLIC src ${CMAKE_BINARY_DIR}/generated)
target_link_libraries(sr2fix_core PUBLIC bcrypt gdiplus)

# A DLL proxy que vai para a pasta do jogo
add_library(dinput8 SHARED
    src/proxy/proxy.cpp
    src/proxy/dinput8.def
    src/proxy/version.rc
    src/core/init.cpp
)
target_link_libraries(dinput8 PRIVATE sr2fix_core)
set_target_properties(dinput8 PROPERTIES OUTPUT_NAME dinput8)
# GDI+ (desenho do overlay) so e carregado quando o painel desenha pela primeira vez.
target_link_libraries(dinput8 PRIVATE delayimp)
target_link_options(dinput8 PRIVATE /DELAYLOAD:gdiplus.dll)

# Previa do visual do overlay fora do jogo (PNG): tools/overlay_preview.cpp
add_executable(overlay_preview tools/overlay_preview.cpp)
target_link_libraries(overlay_preview PRIVATE sr2fix_core)

# Testes
enable_testing()
add_executable(unit_tests tests/unit_tests.cpp)
target_link_libraries(unit_tests PRIVATE sr2fix_core)
add_test(NAME unit_tests COMMAND unit_tests)

add_executable(proxy_host tests/proxy_host.cpp)
add_dependencies(proxy_host dinput8)
add_test(NAME proxy_load
         COMMAND proxy_host load $<TARGET_FILE:dinput8> ${CMAKE_SOURCE_DIR}/config/sr2fix.ini $<CONFIG>)
add_test(NAME proxy_crash_dump
         COMMAND proxy_host crash $<TARGET_FILE:dinput8> ${CMAKE_SOURCE_DIR}/config/sr2fix.ini $<CONFIG>)
