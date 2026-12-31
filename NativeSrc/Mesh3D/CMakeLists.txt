# Mesh3D.aux2 — Hardware D3D11 4xMSAA PBR, HDRI IBL, PCSS Shadows, XeGTAO, 512-Bone Skinning, VMD & Morphs
file(GLOB MESH3D_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")
file(GLOB MESH3D_AVX2    CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*_avx2.cpp")

add_library(Mesh3D SHARED
    ${MESH3D_SOURCES}
    Mesh3D.def
)

if(MESH3D_AVX2)
    aul2_mark_avx2_sources(${MESH3D_AVX2})
endif()

aul2_compile_hlsl(Mesh3D shaders/pbr_shadow_vs.hlsl   vs_5_0 vsmain                     g_pbr_shadow_vs_dxbc    pbr_shadow_vs_dxbc.hpp)
aul2_compile_hlsl(Mesh3D shaders/pbr_shadow_ps.hlsl   ps_5_0 psmain                     g_pbr_shadow_ps_dxbc    pbr_shadow_ps_dxbc.hpp)
aul2_compile_hlsl(Mesh3D shaders/scene_pbr.hlsl       ps_5_0 psmain                     g_scene_ps_dxbc          scene_ps_dxbc.hpp)
aul2_compile_hlsl(Mesh3D shaders/scene_pbr.hlsl       ps_5_0 ps_collect                 g_scene_collect_dxbc     scene_collect_dxbc.hpp)
aul2_compile_hlsl(Mesh3D shaders/pbr_main_ps.hlsl     ps_5_0 ps_collect                 g_oit_collect_dxbc      oit_collect_dxbc.hpp)
aul2_compile_hlsl(Mesh3D shaders/oit_rewind.hlsl      cs_5_0 rewind_lists              g_oit_rewind_dxbc       oit_rewind_dxbc.hpp)
aul2_compile_hlsl(Mesh3D shaders/oit_deep.hlsl        cs_5_0 measure                   g_oit_measure_dxbc oit_measure_dxbc.hpp)
aul2_compile_hlsl(Mesh3D shaders/oit_deep.hlsl        cs_5_0 flatten                   g_oit_flatten_dxbc oit_flatten_dxbc.hpp)
aul2_compile_hlsl(Mesh3D shaders/oit_deep.hlsl        cs_5_0 seed_runs                 g_oit_seed_runs_dxbc oit_seed_runs_dxbc.hpp)
aul2_compile_hlsl(Mesh3D shaders/oit_deep.hlsl        cs_5_0 merge_runs                g_oit_merge_runs_dxbc oit_merge_runs_dxbc.hpp)
aul2_compile_hlsl(Mesh3D shaders/oit_deep.hlsl        cs_5_0 compose_runs              g_oit_compose_runs_dxbc oit_compose_runs_dxbc.hpp)
aul2_compile_hlsl(Mesh3D shaders/oit_deep.hlsl        cs_5_0 restore                   g_oit_restore_dxbc oit_restore_dxbc.hpp)
aul2_compile_hlsl(Mesh3D shaders/oit_sorted.hlsl      ps_5_0 ps_sorted                  g_oit_sorted_dxbc       oit_sorted_dxbc.hpp)
aul2_compile_hlsl(Mesh3D shaders/pbr_main_ps.hlsl     ps_5_0 ps_weighted                g_oit_weighted_dxbc     oit_weighted_dxbc.hpp)
aul2_compile_hlsl(Mesh3D shaders/oit_resolve.hlsl     ps_5_0 ps_resolve                 g_oit_resolve_dxbc      oit_resolve_dxbc.hpp)
aul2_compile_hlsl(Mesh3D shaders/oit_resolve.hlsl     ps_5_0 ps_resolve_ms              g_oit_resolve_ms_dxbc   oit_resolve_ms_dxbc.hpp)
aul2_compile_hlsl(Mesh3D shaders/pbr_main_vs.hlsl     vs_5_0 vsmain                     g_pbr_main_vs_dxbc      pbr_main_vs_dxbc.hpp)
aul2_compile_hlsl(Mesh3D shaders/pbr_main_ps.hlsl     ps_5_0 psmain                     g_pbr_main_ps_dxbc      pbr_main_ps_dxbc.hpp)
aul2_compile_hlsl(Mesh3D shaders/wireframe_ps.hlsl    ps_5_0 psmain                     g_wireframe_ps_dxbc     wireframe_ps_dxbc.hpp)
aul2_compile_hlsl(Mesh3D shaders/fullscreen_vs.hlsl   vs_5_0 vsmain                     g_fullscreen_vs_dxbc    fullscreen_vs_dxbc.hpp)
aul2_compile_hlsl(Mesh3D shaders/view_probe.hlsl      gs_5_0 gsmain                     g_view_probe_dxbc       view_probe_dxbc.hpp)
aul2_compile_hlsl(Mesh3D shaders/editor_edges.hlsl    ps_5_0 psmain                     g_editor_edges_dxbc     editor_edges_dxbc.hpp)
aul2_compile_hlsl(Mesh3D shaders/blit_ps.hlsl         ps_5_0 psmain                     g_blit_ps_dxbc          blit_ps_dxbc.hpp)
aul2_compile_hlsl(Mesh3D shaders/blit_ps.hlsl         ps_5_0 ps_scene_blit              g_scene_blit_dxbc       scene_blit_dxbc.hpp)
aul2_compile_hlsl(Mesh3D shaders/blit_ps.hlsl         ps_5_0 ps_scene_resolve           g_scene_resolve_dxbc    scene_resolve_dxbc.hpp)
aul2_compile_hlsl(Mesh3D shaders/blit_ps.hlsl         ps_5_0 ps_particle_overlay        g_particle_overlay_dxbc particle_overlay_dxbc.hpp)
aul2_compile_hlsl(Mesh3D shaders/ibl_prefilter_cs.hlsl cs_5_0 cs_equirect_to_cube       g_ibl_equirect_cs_dxbc  ibl_equirect_cs_dxbc.hpp)
aul2_compile_hlsl(Mesh3D shaders/ibl_prefilter_cs.hlsl cs_5_0 cs_irradiance_cube        g_ibl_irrad_cs_dxbc     ibl_irrad_cs_dxbc.hpp)
aul2_compile_hlsl(Mesh3D shaders/ibl_prefilter_cs.hlsl cs_5_0 cs_prefilter_specular     g_ibl_prefilter_cs_dxbc ibl_prefilter_cs_dxbc.hpp)
aul2_compile_hlsl(Mesh3D shaders/ibl_prefilter_cs.hlsl cs_5_0 cs_brdf_lut               g_ibl_brdf_lut_cs_dxbc  ibl_brdf_lut_cs_dxbc.hpp)
aul2_compile_hlsl(Mesh3D shaders/msaa_resolve_cs.hlsl cs_5_0 cs_resolve_min_depth_normal g_msaa_resolve_cs_dxbc msaa_resolve_cs_dxbc.hpp)
aul2_compile_hlsl(Mesh3D shaders/xegtao_cs.hlsl       cs_5_0 cs_xegtao_main             g_xegtao_main_cs_dxbc   xegtao_main_cs_dxbc.hpp)
aul2_compile_hlsl(Mesh3D shaders/xegtao_cs.hlsl       cs_5_0 cs_xegtao_apply            g_xegtao_apply_cs_dxbc  xegtao_apply_cs_dxbc.hpp)

aul2_compile_hlsl(Mesh3D shaders/oit_sorted.hlsl     ps_5_0 ps_script_resolve g_script_resolve_dxbc script_resolve_dxbc.hpp)
aul2_compile_hlsl(Mesh3D shaders/oit_sorted.hlsl     ps_5_0 ps_planes g_oit_planes_dxbc oit_planes_dxbc.hpp)
aul2_compile_hlsl(Mesh3D shaders/oit_sorted.hlsl     ps_5_0 ps_plane_pair g_oit_plane_pair_dxbc oit_plane_pair_dxbc.hpp)
aul2_compile_hlsl(Mesh3D shaders/layer.hlsl          ps_5_0 layer_direct g_layer_direct_dxbc layer_direct_dxbc.hpp)
aul2_compile_hlsl(Mesh3D shaders/layer.hlsl          vs_5_0 script_camera_vs g_script_camera_vs_dxbc script_camera_vs_dxbc.hpp)
aul2_compile_hlsl(Mesh3D shaders/layer.hlsl          ps_5_0 script_camera_blend g_script_camera_blend_dxbc script_camera_blend_dxbc.hpp)
aul2_compile_hlsl(Mesh3D shaders/layer.hlsl          ps_5_0 script_camera_collect g_script_camera_collect_dxbc script_camera_collect_dxbc.hpp)
aul2_compile_hlsl(Mesh3D shaders/layer.hlsl          vs_5_0 layer_vs g_layer_vs_dxbc layer_vs_dxbc.hpp)
aul2_compile_hlsl(Mesh3D shaders/layer.hlsl          ps_5_0 layer_ps g_layer_ps_dxbc layer_ps_dxbc.hpp)
aul2_compile_hlsl(Mesh3D shaders/layer.hlsl          ps_5_0 layer_collect g_layer_collect_dxbc layer_collect_dxbc.hpp)
aul2_compile_hlsl(Mesh3D shaders/volumetric_light_ps.hlsl ps_5_0 psmain g_volumetric_light_ps_dxbc volumetric_light_ps_dxbc.hpp)

aul2_configure_native_binary(Mesh3D ".aux2" "${CMAKE_SOURCE_DIR}/Plugin/Mesh3D/Mesh3D.aux2")

target_link_libraries(Mesh3D PRIVATE
    kernel32
    user32
    ole32
    shell32
)

aul2_add_native_test(test_mesh3d_d3d11 Mesh3D tests/test_mesh3d_d3d11.cpp
    LIBS d3d11 dxgi user32
)

aul2_add_native_test(test_layer_clip Mesh3D tests/test_layer_clip.cpp PASS_DLL_ARG FALSE)
aul2_add_native_test(test_layer_blend Mesh3D tests/test_layer_blend.cpp
    PASS_DLL_ARG FALSE LIBS d3d11 dxgi d3dcompiler)
if(AUL2_BUILD_TESTS)
    set_tests_properties(test_layer_blend PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
endif()

aul2_add_native_test(test_scene_output Mesh3D tests/test_scene_output.cpp PASS_DLL_ARG FALSE)
