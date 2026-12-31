# ColorIO.aux2 — HDR Color Science, GPU Video Scopes & Native EXR/HDR/PFM I/O
file(GLOB COLORIO_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")
file(GLOB COLORIO_AVX2    CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*_avx2.cpp")

add_library(ColorIO SHARED
    ${COLORIO_SOURCES}
    ColorIO.def
)

if(COLORIO_AVX2)
    aul2_mark_avx2_sources(${COLORIO_AVX2})
endif()

aul2_compile_hlsl(ColorIO shaders/aces_log_grade.hlsl      cs_5_0 cs_aces_log_grade      g_aces_log_grade_dxbc      aces_log_grade_dxbc.hpp)
aul2_compile_hlsl(ColorIO shaders/gpu_scopes.hlsl          cs_5_0 cs_scopes_clear        g_scopes_clear_dxbc        scopes_clear_dxbc.hpp)
aul2_compile_hlsl(ColorIO shaders/gpu_scopes.hlsl          cs_5_0 cs_gpu_scopes          g_gpu_scopes_dxbc          gpu_scopes_dxbc.hpp)
aul2_compile_hlsl(ColorIO shaders/curves_wheels_grade.hlsl cs_5_0 cs_curves_wheels_grade g_curves_wheels_grade_dxbc curves_wheels_grade_dxbc.hpp)

aul2_configure_native_binary(ColorIO ".aux2" "${CMAKE_SOURCE_DIR}/Plugin/ColorIO/ColorIO.aux2")

target_link_libraries(ColorIO PRIVATE
    kernel32
    user32
    gdi32
    comdlg32
    shell32
)

aul2_add_native_test(test_colorio_d3d11 ColorIO tests/test_colorio_d3d11.cpp
    LIBS d3d11 dxgi user32 gdi32
)
