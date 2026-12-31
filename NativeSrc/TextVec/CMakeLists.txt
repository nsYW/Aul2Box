# TextVec.aux2 — GPU Analytical MTSDF Typography, SVG & Lottie Vector Engine
file(GLOB TEXTVEC_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")
list(APPEND TEXTVEC_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/src/stroke_split.cpp")
list(REMOVE_DUPLICATES TEXTVEC_SOURCES)
file(GLOB TEXTVEC_AVX2    CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*_avx2.cpp")

add_library(TextVec SHARED
    ${TEXTVEC_SOURCES}
    TextVec.def
)

if(TEXTVEC_AVX2)
    aul2_mark_avx2_sources(${TEXTVEC_AVX2})
endif()

aul2_compile_hlsl(TextVec shaders/vec_tri_vs.hlsl      vs_5_0 vsmain g_vec_tri_vs_dxbc      vec_tri_vs_dxbc.hpp)
aul2_compile_hlsl(TextVec shaders/vec_tri_ps.hlsl      ps_5_0 psmain g_vec_tri_ps_dxbc      vec_tri_ps_dxbc.hpp)
aul2_compile_hlsl(TextVec shaders/mtsdf_gen.hlsl       cs_5_0 csmain g_mtsdf_gen_cs_dxbc    mtsdf_gen_dxbc.hpp)
aul2_compile_hlsl(TextVec shaders/mtsdf_correct.hlsl   cs_5_0 csmain g_mtsdf_correct_cs_dxbc mtsdf_correct_dxbc.hpp)
aul2_compile_hlsl(TextVec shaders/mtsdf_render_vs.hlsl vs_5_0 vsmain g_mtsdf_render_vs_dxbc mtsdf_render_vs_dxbc.hpp)
aul2_compile_hlsl(TextVec shaders/mtsdf_render_ps.hlsl ps_5_0 psmain g_mtsdf_render_ps_dxbc mtsdf_render_ps_dxbc.hpp)
aul2_compile_hlsl(TextVec shaders/fullscreen_vs.hlsl   vs_5_0 vsmain g_fullscreen_vs_dxbc   fullscreen_vs_dxbc.hpp)
aul2_compile_hlsl(TextVec shaders/blit_ps.hlsl         ps_5_0 psmain g_blit_ps_dxbc         blit_ps_dxbc.hpp)

aul2_configure_native_binary(TextVec ".aux2" "${CMAKE_SOURCE_DIR}/Plugin/TextVec/TextVec.aux2")

# Minimal KERNEL32/SHELL32 IAT (DWrite / D3D11 resolved dynamically at runtime)
target_link_libraries(TextVec PRIVATE kernel32 shell32)

aul2_add_native_test(test_textvec_d3d11 TextVec tests/test_textvec_d3d11.cpp
    LIBS d3d11 dxgi
)
if(TARGET test_textvec_d3d11)
    aul2_add_native_test(test_winding TextVec tests/test_winding.cpp PASS_DLL_ARG FALSE)
    target_sources(test_winding PRIVATE src/vector_tess.cpp)
    target_include_directories(test_winding PRIVATE src)
    target_include_directories(test_textvec_d3d11 PRIVATE
        "${CMAKE_CURRENT_BINARY_DIR}/shaders/generated"
        "${CMAKE_CURRENT_BINARY_DIR}/src"
    )
endif()
