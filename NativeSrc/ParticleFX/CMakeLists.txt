# ParticleFX.aux2 — GPU 1M Particles (Layer RGB + Depth Collision + 4-Pass Radix Sort), Half-Res Bilateral Clouds, Fire/Fog & 256^2 RGB 2D MLS-MPM
file(GLOB PARTICLEFX_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")
file(GLOB PARTICLEFX_AVX2    CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*_avx2.cpp")

add_library(ParticleFX SHARED
    ${PARTICLEFX_SOURCES}
    ParticleFX.def
)

if(PARTICLEFX_AVX2)
    aul2_mark_avx2_sources(${PARTICLEFX_AVX2})
endif()

aul2_compile_hlsl(ParticleFX shaders/pt_field.hlsl       cs_5_0 field_hash g_pt_field_hash_dxbc pt_field_hash_dxbc.hpp)
aul2_compile_hlsl(ParticleFX shaders/pt_field.hlsl       cs_5_0 field_ranges g_pt_field_ranges_dxbc pt_field_ranges_dxbc.hpp)
aul2_compile_hlsl(ParticleFX shaders/pt_field.hlsl       cs_5_0 field_spread g_pt_field_spread_dxbc pt_field_spread_dxbc.hpp)
aul2_compile_hlsl(ParticleFX shaders/pt_field.hlsl       cs_5_0 field_contact g_pt_field_contact_dxbc pt_field_contact_dxbc.hpp)
aul2_compile_hlsl(ParticleFX shaders/pt_field.hlsl       cs_5_0 field_continue g_pt_field_continue_dxbc pt_field_continue_dxbc.hpp)
aul2_compile_hlsl(ParticleFX shaders/pt_field.hlsl       cs_5_0 field_schedule g_pt_field_schedule_dxbc pt_field_schedule_dxbc.hpp)
aul2_compile_hlsl(ParticleFX shaders/pt_field_tail.hlsl  cs_5_0 field_tail g_pt_field_tail_dxbc pt_field_tail_dxbc.hpp)
add_custom_command(OUTPUT "${_build_out}" APPEND DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/shaders/pt_field.hlsl")
aul2_compile_hlsl(ParticleFX shaders/pt_field.hlsl       cs_5_0 field_advance g_pt_field_advance_dxbc pt_field_advance_dxbc.hpp)
aul2_compile_hlsl(ParticleFX shaders/pt_field.hlsl       cs_5_0 field_cs              g_pt_field_cs_dxbc           pt_field_cs_dxbc.hpp)
aul2_compile_hlsl(ParticleFX shaders/pt_field.hlsl       vs_5_0 field_vs              g_pt_field_vs_dxbc           pt_field_vs_dxbc.hpp)
aul2_compile_hlsl(ParticleFX shaders/pt_field.hlsl       ps_5_0 field_ps              g_pt_field_ps_dxbc           pt_field_ps_dxbc.hpp)
aul2_compile_hlsl(ParticleFX shaders/pt_field.hlsl       vs_5_0 grid_vs               g_pt_grid_vs_dxbc            pt_grid_vs_dxbc.hpp)
aul2_compile_hlsl(ParticleFX shaders/pt_field.hlsl       ps_5_0 grid_ps               g_pt_grid_ps_dxbc            pt_grid_ps_dxbc.hpp)
aul2_compile_hlsl(ParticleFX shaders/pt_field.hlsl       ps_5_0 field_overlay_ps      g_pt_field_overlay_dxbc      pt_field_overlay_dxbc.hpp)
aul2_compile_hlsl(ParticleFX shaders/pt_field.hlsl       vs_5_0 field_scene_vs        g_pt_field_scene_vs_dxbc     pt_field_scene_vs_dxbc.hpp)
aul2_compile_hlsl(ParticleFX shaders/pt_field.hlsl       ps_5_0 field_scene_ps        g_pt_field_scene_ps_dxbc     pt_field_scene_ps_dxbc.hpp)
aul2_compile_hlsl(ParticleFX shaders/pt_init.hlsl        cs_5_0 csmain                g_pt_init_cs_dxbc            pt_init_dxbc.hpp)
aul2_compile_hlsl(ParticleFX shaders/pt_init.hlsl        cs_5_0 cs_layer_collect      g_pt_layer_collect_cs_dxbc   pt_layer_collect_dxbc.hpp)
aul2_compile_hlsl(ParticleFX shaders/pt_init.hlsl        cs_5_0 cs_emit_layer_rgb     g_pt_emit_layer_rgb_cs_dxbc  pt_emit_layer_rgb_dxbc.hpp)

aul2_compile_hlsl(ParticleFX shaders/pt_step.hlsl        cs_5_0 csmain                g_pt_step_cs_dxbc            pt_step_dxbc.hpp)
aul2_compile_hlsl(ParticleFX shaders/pt_step.hlsl        cs_5_0 cs_pt_snap_pack       g_pt_snap_pack_cs_dxbc       pt_snap_pack_dxbc.hpp)
aul2_compile_hlsl(ParticleFX shaders/pt_step.hlsl        cs_5_0 cs_pt_snap_unpack     g_pt_snap_unpack_cs_dxbc     pt_snap_unpack_dxbc.hpp)

aul2_compile_hlsl(ParticleFX shaders/pt_sort.hlsl        cs_5_0 cs_radix_hist         g_pt_radix_hist_cs_dxbc      pt_radix_hist_dxbc.hpp)
aul2_compile_hlsl(ParticleFX shaders/pt_sort.hlsl        cs_5_0 cs_radix_scan_blocks  g_pt_radix_scan_blk_cs_dxbc  pt_radix_scan_blk_dxbc.hpp)
aul2_compile_hlsl(ParticleFX shaders/pt_sort.hlsl        cs_5_0 cs_radix_scan_spine   g_pt_radix_scan_spn_cs_dxbc  pt_radix_scan_spn_dxbc.hpp)
aul2_compile_hlsl(ParticleFX shaders/pt_sort.hlsl        cs_5_0 cs_radix_scatter      g_pt_radix_scatter_cs_dxbc   pt_radix_scatter_dxbc.hpp)

aul2_compile_hlsl(ParticleFX shaders/pt_draw_vs.hlsl     vs_5_0 vsmain                g_pt_draw_vs_dxbc            pt_draw_vs_dxbc.hpp)
aul2_compile_hlsl(ParticleFX shaders/pt_draw_ps.hlsl     ps_5_0 psmain                g_pt_draw_ps_dxbc            pt_draw_ps_dxbc.hpp)

aul2_compile_hlsl(ParticleFX shaders/vol_clouds.hlsl     cs_5_0 cs_vol_clouds_half     g_vol_clouds_half_cs_dxbc    vol_clouds_half_dxbc.hpp)
aul2_compile_hlsl(ParticleFX shaders/vol_clouds.hlsl     cs_5_0 cs_vol_clouds_upsample g_vol_clouds_up_cs_dxbc      vol_clouds_up_dxbc.hpp)

aul2_compile_hlsl(ParticleFX shaders/vol_fire_smoke.hlsl cs_5_0 csmain                g_vol_fire_smoke_cs_dxbc     vol_fire_smoke_dxbc.hpp)
aul2_compile_hlsl(ParticleFX shaders/vol_fog_rays.hlsl   cs_5_0 csmain                g_vol_fog_rays_cs_dxbc       vol_fog_rays_dxbc.hpp)

aul2_compile_hlsl(ParticleFX shaders/mpm_2d.hlsl         cs_5_0 cs_mpm_init           g_mpm_2d_init_cs_dxbc        mpm_2d_init_dxbc.hpp)
aul2_compile_hlsl(ParticleFX shaders/mpm_2d.hlsl         cs_5_0 cs_mpm_p2g            g_mpm_2d_p2g_cs_dxbc         mpm_2d_p2g_dxbc.hpp)
aul2_compile_hlsl(ParticleFX shaders/mpm_2d.hlsl         cs_5_0 cs_mpm_grid           g_mpm_2d_grid_cs_dxbc        mpm_2d_grid_dxbc.hpp)
aul2_compile_hlsl(ParticleFX shaders/mpm_2d.hlsl         cs_5_0 cs_mpm_g2p            g_mpm_2d_g2p_cs_dxbc         mpm_2d_g2p_dxbc.hpp)
aul2_compile_hlsl(ParticleFX shaders/mpm_2d.hlsl         cs_5_0 cs_mpm_splat          g_mpm_2d_splat_cs_dxbc       mpm_2d_splat_dxbc.hpp)
aul2_compile_hlsl(ParticleFX shaders/mpm_2d.hlsl         cs_5_0 cs_mpm_resolve        g_mpm_2d_resolve_cs_dxbc     mpm_2d_resolve_dxbc.hpp)

# Mirror umbrella header into build-dir generated folder for clean out-of-tree builds
configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/shaders/generated/mpm_2d_dxbc.hpp"
    "${CMAKE_CURRENT_BINARY_DIR}/shaders/generated/mpm_2d_dxbc.hpp"
    COPYONLY
)

aul2_configure_native_binary(ParticleFX ".aux2" "${CMAKE_SOURCE_DIR}/Plugin/ParticleFX/ParticleFX.aux2")

target_link_libraries(ParticleFX PRIVATE kernel32 shell32)

aul2_add_native_test(test_particlefx_d3d11 ParticleFX tests/test_particlefx_d3d11.cpp
    LIBS d3d11 dxgi
)

if(AUL2_BUILD_TESTS)
    add_library(particlefx_depth_test_bridge SHARED
        tests/test_depth_bridge.cpp
        tests/test_depth_bridge.def
    )
    set_target_properties(particlefx_depth_test_bridge PROPERTIES
        CXX_STANDARD 20
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
        PREFIX ""
        OUTPUT_NAME "SmartFX"
        SUFFIX ".aux2"
        RUNTIME_OUTPUT_DIRECTORY "$<TARGET_FILE_DIR:test_particlefx_d3d11>/depth_bridge"
        LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tests/depth_bridge"
        ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tests/depth_bridge"
    )
    target_link_libraries(particlefx_depth_test_bridge PRIVATE aul2box_sdk kernel32)
    target_compile_definitions(particlefx_depth_test_bridge PRIVATE ${AUL2_COMMON_COMPILE_DEFS})
    target_compile_options(particlefx_depth_test_bridge PRIVATE /nologo /std:c++20 $<$<NOT:$<CONFIG:Debug>>:/O2> /EHsc /utf-8 /GS /guard:cf /W4 /WX /wd4100 /wd4828)
    target_link_options(particlefx_depth_test_bridge PRIVATE /CETCOMPAT /DYNAMICBASE /HIGHENTROPYVA /NXCOMPAT /GUARD:CF /OPT:REF /OPT:ICF /INCREMENTAL:NO)
    add_dependencies(test_particlefx_d3d11 particlefx_depth_test_bridge)
endif()
