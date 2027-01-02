# SmartFX.aux2 — Zero-Copy D3D11/D3D12 DirectML / ONNX Neural Video VFX Hub (v1.0.0)
file(GLOB SMARTFX_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")
file(GLOB SMARTFX_AVX2    CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*_avx2.cpp")

add_library(SmartFX SHARED
    ${SMARTFX_SOURCES}
    SmartFX.def
)

if(SMARTFX_AVX2)
    aul2_mark_avx2_sources(${SMARTFX_AVX2})
endif()

# 21 Precompiled DXBC cs_5_0 Compute Shaders
aul2_compile_hlsl(SmartFX shaders/anime4k_cnn_feat.hlsl        cs_5_0 cs_anime4k_feat          g_sai_anime4k_feat_dxbc     cs_anime4k_feat_dxbc.hpp)
aul2_compile_hlsl(SmartFX shaders/anime4k_cnn_reconstruct.hlsl cs_5_0 cs_anime4k_reconstruct   g_sai_anime4k_recon_dxbc    cs_anime4k_reconstruct_dxbc.hpp)
aul2_compile_hlsl(SmartFX shaders/depth_cue_pyramid.hlsl       cs_5_0 cs_depth_cues            g_sai_depth_cues_dxbc       cs_depth_cues_dxbc.hpp)
aul2_compile_hlsl(SmartFX shaders/depth_cue_pyramid.hlsl       cs_5_0 cs_depth_blur_h          g_sai_depth_blur_h_dxbc     cs_depth_blur_h_dxbc.hpp)
aul2_compile_hlsl(SmartFX shaders/depth_cue_pyramid.hlsl       cs_5_0 cs_depth_blur_v          g_sai_depth_blur_v_dxbc     cs_depth_blur_v_dxbc.hpp)
aul2_compile_hlsl(SmartFX shaders/depth_normal_relight.hlsl    cs_5_0 cs_depth_guided_refine   g_sai_depth_refine_dxbc     cs_depth_guided_refine_dxbc.hpp)
aul2_compile_hlsl(SmartFX shaders/depth_normal_relight.hlsl    cs_5_0 cs_depth_relight         g_sai_depth_relight_dxbc    cs_depth_relight_dxbc.hpp)
aul2_compile_hlsl(SmartFX shaders/matting_salience.hlsl        cs_5_0 cs_matte_border_stats    g_sai_matte_border_dxbc     cs_matte_border_stats_dxbc.hpp)
aul2_compile_hlsl(SmartFX shaders/matting_salience.hlsl        cs_5_0 cs_matte_salience        g_sai_matte_salience_dxbc   cs_matte_salience_dxbc.hpp)
aul2_compile_hlsl(SmartFX shaders/matting_guided_filter.hlsl   cs_5_0 cs_guided_ab             g_sai_guided_ab_dxbc        cs_guided_ab_dxbc.hpp)
aul2_compile_hlsl(SmartFX shaders/matting_guided_filter.hlsl   cs_5_0 cs_guided_apply          g_sai_guided_apply_dxbc     cs_guided_apply_dxbc.hpp)
aul2_compile_hlsl(SmartFX shaders/joint_denoise.hlsl           cs_5_0 cs_denoise_guide         g_sai_denoise_guide_dxbc    cs_denoise_guide_dxbc.hpp)
aul2_compile_hlsl(SmartFX shaders/joint_denoise.hlsl           cs_5_0 cs_joint_nlm             g_sai_joint_nlm_dxbc        cs_joint_nlm_dxbc.hpp)
aul2_compile_hlsl(SmartFX shaders/ort_tensor_bridge.hlsl       cs_5_0 cs_pack_nchw             g_sai_pack_nchw_dxbc        cs_pack_nchw_dxbc.hpp)
aul2_compile_hlsl(SmartFX shaders/ort_tensor_bridge.hlsl       cs_5_0 cs_unpack_nchw           g_sai_unpack_nchw_dxbc      cs_unpack_nchw_dxbc.hpp)
aul2_compile_hlsl(SmartFX shaders/ort_tensor_bridge.hlsl       cs_5_0 cs_depth_ema_range       g_sai_depth_ema_range_dxbc  cs_depth_ema_range_dxbc.hpp)
aul2_compile_hlsl(SmartFX shaders/ort_tensor_bridge.hlsl       cs_5_0 cs_tile_clear            g_sai_tile_clear_dxbc       cs_tile_clear_dxbc.hpp)
aul2_compile_hlsl(SmartFX shaders/ort_tensor_bridge.hlsl       cs_5_0 cs_tile_finalize         g_sai_tile_finalize_dxbc    cs_tile_finalize_dxbc.hpp)
aul2_compile_hlsl(SmartFX shaders/temporal_stab.hlsl           cs_5_0 cs_temporal_stab         g_sai_temporal_stab_dxbc    cs_temporal_stab_dxbc.hpp)
aul2_compile_hlsl(SmartFX shaders/temporal_stab.hlsl           cs_5_0 cs_frame_interp_fallback g_sai_frame_interp_fb_dxbc  cs_frame_interp_fallback_dxbc.hpp)
aul2_compile_hlsl(SmartFX shaders/temporal_stab.hlsl           cs_5_0 cs_inpaint_fallback      g_sai_inpaint_fb_dxbc       cs_inpaint_fallback_dxbc.hpp)

aul2_configure_native_binary(SmartFX ".aux2" "${CMAKE_SOURCE_DIR}/Plugin/SmartFX/SmartFX.aux2")

# Strictly kernel32/shell32 in PE IAT; d3d12.dll, DirectML.dll, dxgi.dll, onnxruntime.dll are dynamically loaded!
target_link_libraries(SmartFX PRIVATE kernel32 shell32)

aul2_add_native_test(test_smartfx_d3d11 SmartFX tests/test_smartfx_d3d11.cpp
    LIBS d3d11 dxgi
)
if(TARGET test_smartfx_d3d11)
    target_sources(test_smartfx_d3d11 PRIVATE src/tensor_simd_avx2.cpp)
endif()
