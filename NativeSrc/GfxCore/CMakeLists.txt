# GfxCore.aux2 — 2D Radiance Cascades GI, JFA SDF, Cinematic Post, STBN, Fluid & Kuwahara
file(GLOB GFXCORE_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")
file(GLOB GFXCORE_AVX2    CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*_avx2.cpp")

add_library(GfxCore SHARED
    ${GFXCORE_SOURCES}
    GfxCore.def
)

# Compile the same script sources for the native path and the built-in fallback.
find_package(Python3 3.9 REQUIRED COMPONENTS Interpreter)
file(GLOB_RECURSE SCRIPT_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_SOURCE_DIR}/Script/*.anm2" "${CMAKE_SOURCE_DIR}/Script/*.obj2"
    "${CMAKE_SOURCE_DIR}/Script/*.scn2" "${CMAKE_SOURCE_DIR}/Script/*.cam2"
    "${CMAKE_SOURCE_DIR}/Script/*.tra2")
set(SCRIPT_PACK "${CMAKE_CURRENT_BINARY_DIR}/shaders/generated/script_shaders.inc")
add_custom_command(OUTPUT "${SCRIPT_PACK}"
    COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_SOURCE_DIR}/Tools/compile_script_shaders.py"
            --fxc "${FXC_EXECUTABLE}" --out "${SCRIPT_PACK}"
    DEPENDS "${CMAKE_SOURCE_DIR}/Tools/compile_script_shaders.py" ${SCRIPT_SOURCES}
    VERBATIM)
target_sources(GfxCore PRIVATE "${SCRIPT_PACK}")

if(GFXCORE_AVX2)
    aul2_mark_avx2_sources(${GFXCORE_AVX2})
endif()

foreach(_sh
    jfa_seed
    jfa_step
    jfa_sdf
    rc_2d_cascade
    rc_2d_resolve
    kawase_down
    kawase_up
    kuwahara_aniso
    fluid_maccormack
    fluid_vorticity_proj
    agx_lut3d_spectral
    builtin_blur
)
    aul2_compile_hlsl(GfxCore "shaders/${_sh}.hlsl" cs_5_0 csmain "g_${_sh}_cs_dxbc" "${_sh}_dxbc.hpp")
endforeach()

aul2_compile_hlsl(GfxCore "shaders/kuwahara_aniso.hlsl" cs_5_0 cs_tensor_h "g_kuwahara_tensor_h_cs_dxbc" "kuwahara_tensor_h_dxbc.hpp")
aul2_compile_hlsl(GfxCore "shaders/kuwahara_aniso.hlsl" cs_5_0 cs_tensor_v "g_kuwahara_tensor_v_cs_dxbc" "kuwahara_tensor_v_dxbc.hpp")
aul2_compile_hlsl(GfxCore "shaders/sprite_batch.hlsl" vs_5_0 sprite_vs "g_sprite_vs_dxbc" "sprite_vs_dxbc.hpp")
aul2_compile_hlsl(GfxCore "shaders/sprite_batch.hlsl" ps_5_0 sprite_ps "g_sprite_ps_dxbc" "sprite_ps_dxbc.hpp")
aul2_compile_hlsl(GfxCore "shaders/sprite_batch.hlsl" ps_5_0 sprite_color_ps "g_sprite_color_ps_dxbc" "sprite_color_ps_dxbc.hpp")
aul2_compile_hlsl(GfxCore "shaders/lens_stack_cinema.hlsl" ps_5_0 aul2_lens_stack "g_lens_stack_cinema_ps_dxbc" "lens_stack_cinema_dxbc.hpp")

aul2_configure_native_binary(GfxCore ".aux2" "${CMAKE_SOURCE_DIR}/Plugin/GfxCore/GfxCore.aux2")

target_link_libraries(GfxCore PRIVATE kernel32 d3d11 user32 gdi32 comdlg32 shell32 ole32 windowscodecs)
aul2_add_native_test(test_lens_preset GfxCore tests/test_lens_preset.cpp PASS_DLL_ARG FALSE LIBS d3d11 shell32 ole32 windowscodecs)
if(TARGET test_lens_preset)
    target_compile_definitions(test_lens_preset PRIVATE LENS_GPU_TEST)
endif()

aul2_add_native_test(test_gfxcore_d3d11 GfxCore tests/test_gfxcore_d3d11.cpp
    LIBS d3d11 dxgi
)
