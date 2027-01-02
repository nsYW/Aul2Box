# AudioKit.aux2 — Studio Audio DSP, LUFS/Limiter, FFT Convolution Reverb, Spectral De-Noise & Live MIR Bus
file(GLOB AUDIOKIT_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")
file(GLOB AUDIOKIT_AVX2    CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*_avx2.cpp")

add_library(AudioKit SHARED
    ${AUDIOKIT_SOURCES}
    AudioKit.def
)

# Strictly isolate AVX2+FMA3 code generation to runtime-dispatched *_avx2.cpp TUs
if(AUDIOKIT_AVX2)
    aul2_mark_avx2_sources(${AUDIOKIT_AVX2})
endif()

aul2_compile_hlsl(AudioKit "shaders/spectrum_hdr.hlsl" cs_5_0 csmain "g_spectrum_hdr_cs_dxbc" "spectrum_hdr_dxbc.hpp")
aul2_configure_native_binary(AudioKit ".aux2" "${CMAKE_SOURCE_DIR}/Plugin/AudioKit/AudioKit.aux2")

target_link_libraries(AudioKit PRIVATE
    kernel32
    user32
    gdi32
    shell32
)

aul2_add_native_test(test_audiokit AudioKit tests/test_audiokit.cpp
    LIBS kernel32 user32 gdi32
)

if(AUL2_BUILD_TESTS)
    aul2_add_native_test(test_audio_mir AudioKit tests/test_audio_mir.cpp PASS_DLL_ARG FALSE)
    target_sources(test_audio_mir PRIVATE src/audio_mir.cpp src/audio_simd_avx2.cpp)

    aul2_add_native_test(test_audio_timeline AudioKit tests/test_audio_timeline.cpp PASS_DLL_ARG FALSE LIBS user32)
    target_sources(test_audio_timeline PRIVATE src/timeline_automator.cpp)

    aul2_add_native_test(test_audio_stream AudioKit tests/test_audio_stream.cpp PASS_DLL_ARG FALSE)
    target_sources(test_audio_stream PRIVATE
        src/dsp_dynamics.cpp
        src/dsp_pitch_vocal.cpp
        src/dsp_denoise.cpp
        src/dsp_eq.cpp
        src/dsp_reverb.cpp
        src/live_bus.cpp
        src/audio_simd_avx2.cpp)
    target_include_directories(test_audio_stream PRIVATE src)
endif()
