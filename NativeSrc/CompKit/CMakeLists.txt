# CompKit.aux2 — Multi-Scale TileMax RSMB, Bidir Flow Retime, IBK Clean-Plate/Light-Wrap, Multi-Spline Roto, 4-Pt Planar Tracker, Depth-Peel Z-Defocus & Async 6-DOF Stabilizer
file(GLOB COMPKIT_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")
file(GLOB COMPKIT_AVX2    CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*_avx2.cpp")

add_library(CompKit SHARED
    ${COMPKIT_SOURCES}
    CompKit.def
)

if(COMPKIT_AVX2)
    aul2_mark_avx2_sources(${COMPKIT_AVX2})
endif()

aul2_compile_hlsl(CompKit shaders/flow_pyramid_down.hlsl cs_5_0 cs_luma_extract         g_cs_luma_extract_dxbc         cs_luma_extract_dxbc.hpp)
aul2_compile_hlsl(CompKit shaders/flow_pyramid_down.hlsl cs_5_0 cs_pyramid_down         g_cs_pyramid_down_dxbc         cs_pyramid_down_dxbc.hpp)
aul2_compile_hlsl(CompKit shaders/flow_lk_refine.hlsl    cs_5_0 cs_flow_lk_refine       g_cs_flow_lk_refine_dxbc       cs_flow_lk_refine_dxbc.hpp)
aul2_compile_hlsl(CompKit shaders/flow_lk_refine.hlsl    cs_5_0 cs_flow_smooth          g_cs_flow_smooth_dxbc          cs_flow_smooth_dxbc.hpp)
aul2_compile_hlsl(CompKit shaders/flow_lk_refine.hlsl    cs_5_0 cs_flow_reduce          g_cs_flow_reduce_dxbc          cs_flow_reduce_dxbc.hpp)
aul2_compile_hlsl(CompKit shaders/flow_lk_refine.hlsl    cs_5_0 cs_planar_track_sample  g_cs_planar_track_sample_dxbc  cs_planar_track_sample_dxbc.hpp)
aul2_compile_hlsl(CompKit shaders/rsmb_blur.hlsl         cs_5_0 cs_rsmb_tile_max        g_cs_rsmb_tile_max_dxbc        cs_rsmb_tile_max_dxbc.hpp)
aul2_compile_hlsl(CompKit shaders/rsmb_blur.hlsl         cs_5_0 cs_rsmb_neighbor_max    g_cs_rsmb_neighbor_max_dxbc    cs_rsmb_neighbor_max_dxbc.hpp)
aul2_compile_hlsl(CompKit shaders/rsmb_blur.hlsl         cs_5_0 cs_rsmb_blur            g_cs_rsmb_blur_dxbc            cs_rsmb_blur_dxbc.hpp)
aul2_compile_hlsl(CompKit shaders/flow_retime_mosh.hlsl  cs_5_0 cs_flow_retime_mosh     g_cs_flow_retime_mosh_dxbc     cs_flow_retime_mosh_dxbc.hpp)
aul2_compile_hlsl(CompKit shaders/planar_warp.hlsl       cs_5_0 cs_planar_warp          g_cs_planar_warp_dxbc          cs_planar_warp_dxbc.hpp)
aul2_compile_hlsl(CompKit shaders/svgf_denoise.hlsl      cs_5_0 cs_svgf_temporal        g_cs_svgf_temporal_dxbc        cs_svgf_temporal_dxbc.hpp)
aul2_compile_hlsl(CompKit shaders/svgf_denoise.hlsl      cs_5_0 cs_svgf_atrous          g_cs_svgf_atrous_dxbc          cs_svgf_atrous_dxbc.hpp)
aul2_compile_hlsl(CompKit shaders/ibk_keyer.hlsl         cs_5_0 cs_ibk_cleanplate_init  g_cs_ibk_cleanplate_init_dxbc  cs_ibk_cleanplate_init_dxbc.hpp)
aul2_compile_hlsl(CompKit shaders/ibk_keyer.hlsl         cs_5_0 cs_ibk_cleanplate_stack g_cs_ibk_cleanplate_stack_dxbc cs_ibk_cleanplate_stack_dxbc.hpp)
aul2_compile_hlsl(CompKit shaders/ibk_keyer.hlsl         cs_5_0 cs_ibk_matte            g_cs_ibk_matte_dxbc            cs_ibk_matte_dxbc.hpp)
aul2_compile_hlsl(CompKit shaders/ibk_keyer.hlsl         cs_5_0 cs_ibk_edge_extend      g_cs_ibk_edge_extend_dxbc      cs_ibk_edge_extend_dxbc.hpp)
aul2_compile_hlsl(CompKit shaders/ibk_keyer.hlsl         cs_5_0 cs_ibk_gauss_h          g_cs_ibk_gauss_h_dxbc          cs_ibk_gauss_h_dxbc.hpp)
aul2_compile_hlsl(CompKit shaders/ibk_keyer.hlsl         cs_5_0 cs_ibk_gauss_v          g_cs_ibk_gauss_v_dxbc          cs_ibk_gauss_v_dxbc.hpp)
aul2_compile_hlsl(CompKit shaders/ibk_keyer.hlsl         cs_5_0 cs_ibk_refine_wrap      g_cs_ibk_refine_wrap_dxbc      cs_ibk_refine_wrap_dxbc.hpp)
aul2_compile_hlsl(CompKit shaders/bezier_roto.hlsl       cs_5_0 cs_bezier_roto          g_cs_bezier_roto_dxbc          cs_bezier_roto_dxbc.hpp)
aul2_compile_hlsl(CompKit shaders/optical_flares.hlsl    cs_5_0 cs_optical_flares       g_cs_optical_flares_dxbc       cs_optical_flares_dxbc.hpp)
aul2_compile_hlsl(CompKit shaders/z_defocus.hlsl         cs_5_0 cs_zdefocus_coc         g_cs_zdefocus_coc_dxbc         cs_zdefocus_coc_dxbc.hpp)
aul2_compile_hlsl(CompKit shaders/z_defocus.hlsl         cs_5_0 cs_zdefocus_tile_coc    g_cs_zdefocus_tile_coc_dxbc    cs_zdefocus_tile_coc_dxbc.hpp)
aul2_compile_hlsl(CompKit shaders/z_defocus.hlsl         cs_5_0 cs_zdefocus_dilate_coc  g_cs_zdefocus_dilate_coc_dxbc  cs_zdefocus_dilate_coc_dxbc.hpp)
aul2_compile_hlsl(CompKit shaders/z_defocus.hlsl         cs_5_0 cs_zdefocus_bokeh       g_cs_zdefocus_bokeh_dxbc       cs_zdefocus_bokeh_dxbc.hpp)
aul2_compile_hlsl(CompKit shaders/smartvector_uv.hlsl    cs_5_0 cs_smartvector_init     g_cs_smartvector_init_dxbc     cs_smartvector_init_dxbc.hpp)
aul2_compile_hlsl(CompKit shaders/smartvector_uv.hlsl    cs_5_0 cs_smartvector_advect   g_cs_smartvector_advect_dxbc   cs_smartvector_advect_dxbc.hpp)
aul2_compile_hlsl(CompKit shaders/smartvector_uv.hlsl    cs_5_0 cs_smartvector_resolve  g_cs_smartvector_resolve_dxbc  cs_smartvector_resolve_dxbc.hpp)
aul2_compile_hlsl(CompKit shaders/laplacian_blend.hlsl   cs_5_0 cs_lap_prep_inputs      g_cs_lap_prep_inputs_dxbc      cs_lap_prep_inputs_dxbc.hpp)
aul2_compile_hlsl(CompKit shaders/laplacian_blend.hlsl   cs_5_0 cs_lap_reduce_h         g_cs_lap_reduce_h_dxbc         cs_lap_reduce_h_dxbc.hpp)
aul2_compile_hlsl(CompKit shaders/laplacian_blend.hlsl   cs_5_0 cs_lap_reduce_v         g_cs_lap_reduce_v_dxbc         cs_lap_reduce_v_dxbc.hpp)
aul2_compile_hlsl(CompKit shaders/laplacian_blend.hlsl   cs_5_0 cs_lap_blend_band       g_cs_lap_blend_band_dxbc       cs_lap_blend_band_dxbc.hpp)
aul2_compile_hlsl(CompKit shaders/laplacian_blend.hlsl   cs_5_0 cs_lap_reconstruct      g_cs_lap_reconstruct_dxbc      cs_lap_reconstruct_dxbc.hpp)

aul2_configure_native_binary(CompKit ".aux2" "${CMAKE_SOURCE_DIR}/Plugin/CompKit/CompKit.aux2")

target_link_libraries(CompKit PRIVATE kernel32 shell32)

aul2_add_native_test(test_compkit_d3d11 CompKit tests/test_compkit_d3d11.cpp
    LIBS d3d11 dxgi
)
