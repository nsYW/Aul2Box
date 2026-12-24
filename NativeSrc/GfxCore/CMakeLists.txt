# GfxCore.aux2 — 2D Radiance Cascades GI, JFA SDF, Cinematic Post, STBN, Fluid & Kuwahara
file(GLOB GFXCORE_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")
file(GLOB GFXCORE_AVX2    CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*_avx2.cpp")

add_library(GfxCore SHARED
    ${GFXCORE_SOURCES}
    GfxCore.def
)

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
)
    aul2_compile_hlsl(GfxCore "shaders/${_sh}.hlsl" cs_5_0 csmain "g_${_sh}_cs_dxbc" "${_sh}_dxbc.hpp")
endforeach()

aul2_compile_hlsl(GfxCore "shaders/kuwahara_aniso.hlsl" cs_5_0 cs_tensor_h "g_kuwahara_tensor_h_cs_dxbc" "kuwahara_tensor_h_dxbc.hpp")
aul2_compile_hlsl(GfxCore "shaders/kuwahara_aniso.hlsl" cs_5_0 cs_tensor_v "g_kuwahara_tensor_v_cs_dxbc" "kuwahara_tensor_v_dxbc.hpp")

aul2_configure_native_binary(GfxCore ".aux2" "${CMAKE_SOURCE_DIR}/Plugin/GfxCore/GfxCore.aux2")

target_link_libraries(GfxCore PRIVATE kernel32)

aul2_add_native_test(test_gfxcore_d3d11 GfxCore tests/test_gfxcore_d3d11.cpp
    LIBS d3d11 dxgi
)
