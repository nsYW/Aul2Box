# PerfOpt.aux2 — GPU Telemetry Hub, Cooperative VRAM Governor, Prewarmer & Dock Profiler
file(GLOB PERFOPT_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")
file(GLOB PERFOPT_AVX2    CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*_avx2.cpp")

add_library(PerfOpt SHARED
    ${PERFOPT_SOURCES}
    PerfOpt.def
)

if(PERFOPT_AVX2)
    aul2_mark_avx2_sources(${PERFOPT_AVX2})
endif()

aul2_compile_hlsl(PerfOpt shaders/sopt_blur_h.hlsl         cs_5_0 cs_gauss_h        g_sopt_blur_h_dxbc        sopt_blur_h_dxbc.hpp)
aul2_compile_hlsl(PerfOpt shaders/sopt_blur_h.hlsl         cs_5_0 cs_kawase_down    g_sopt_kawase_down_dxbc   sopt_kawase_down_dxbc.hpp)
aul2_compile_hlsl(PerfOpt shaders/sopt_blur_v.hlsl         cs_5_0 cs_gauss_v        g_sopt_blur_v_dxbc        sopt_blur_v_dxbc.hpp)
aul2_compile_hlsl(PerfOpt shaders/sopt_blur_v.hlsl         cs_5_0 cs_kawase_up      g_sopt_kawase_up_dxbc     sopt_kawase_up_dxbc.hpp)
aul2_compile_hlsl(PerfOpt shaders/sopt_glow.hlsl           cs_5_0 cs_glow_extract   g_sopt_glow_extract_dxbc  sopt_glow_extract_dxbc.hpp)
aul2_compile_hlsl(PerfOpt shaders/sopt_glow.hlsl           cs_5_0 cs_glow_compose   g_sopt_glow_compose_dxbc  sopt_glow_compose_dxbc.hpp)
aul2_compile_hlsl(PerfOpt shaders/sopt_jfa_outline.hlsl    cs_5_0 cs_jfa_seed       g_sopt_jfa_seed_dxbc      sopt_jfa_seed_dxbc.hpp)
aul2_compile_hlsl(PerfOpt shaders/sopt_jfa_outline.hlsl    cs_5_0 cs_jfa_step       g_sopt_jfa_step_dxbc      sopt_jfa_step_dxbc.hpp)
aul2_compile_hlsl(PerfOpt shaders/sopt_jfa_outline.hlsl    cs_5_0 cs_jfa_compose    g_sopt_jfa_compose_dxbc   sopt_jfa_compose_dxbc.hpp)
aul2_compile_hlsl(PerfOpt shaders/sopt_resize_anime4k.hlsl cs_5_0 cs_resize         g_sopt_resize_dxbc        sopt_resize_dxbc.hpp)
aul2_compile_hlsl(PerfOpt shaders/sopt_resize_anime4k.hlsl cs_5_0 cs_anime4k        g_sopt_anime4k_dxbc       sopt_anime4k_dxbc.hpp)
aul2_compile_hlsl(PerfOpt shaders/sopt_resize_anime4k.hlsl cs_5_0 cs_fidelityfx_cas g_sopt_cas_dxbc           sopt_cas_dxbc.hpp)
aul2_compile_hlsl(PerfOpt shaders/sopt_oklab_key.hlsl      cs_5_0 cs_oklab_key      g_sopt_oklab_key_dxbc     sopt_oklab_key_dxbc.hpp)
aul2_compile_hlsl(PerfOpt shaders/sopt_oklab_key.hlsl      cs_5_0 cs_matte_refine   g_sopt_matte_refine_dxbc  sopt_matte_refine_dxbc.hpp)
aul2_compile_hlsl(PerfOpt shaders/sopt_noise_grain.hlsl    cs_5_0 cs_noise_grain    g_sopt_noise_grain_dxbc   sopt_noise_grain_dxbc.hpp)
aul2_compile_hlsl(PerfOpt shaders/sopt_reduce_stats.hlsl   cs_5_0 cs_reduce_stats   g_sopt_reduce_stats_dxbc  sopt_reduce_stats_dxbc.hpp)

aul2_configure_native_binary(PerfOpt ".aux2" "${CMAKE_SOURCE_DIR}/Plugin/PerfOpt/PerfOpt.aux2")

target_link_libraries(PerfOpt PRIVATE
    kernel32
    user32
    gdi32
    shell32
)

aul2_add_native_test(test_perfopt_d3d11 PerfOpt tests/test_perfopt_d3d11.cpp
    LIBS d3d11 dxgi user32 gdi32
)
