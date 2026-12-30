# aul2box_core.mod2 — Unified C++20 / AVX2 Script2 Native Compute Core
file(GLOB AUL2_CORE_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")
file(GLOB AUL2_CORE_AVX2    CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*_avx2.cpp")

add_library(aul2box_core SHARED
    ${AUL2_CORE_SOURCES}
    src/exports.def
)

# Both translation units consume the same kernel definitions. Track these
# explicitly even when localized /showIncludes output is unavailable to Ninja.
set_property(SOURCE src/numeric.cpp src/numeric_avx2.cpp APPEND PROPERTY OBJECT_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/src/numeric_impl.inl;${CMAKE_CURRENT_SOURCE_DIR}/src/numeric_batches.hpp")

# Strictly isolate AVX2+FMA3 code generation to runtime-dispatched *_avx2.cpp TUs
if(AUL2_CORE_AVX2)
    aul2_mark_avx2_sources(${AUL2_CORE_AVX2})
endif()

aul2_configure_native_binary(aul2box_core ".mod2" "${CMAKE_SOURCE_DIR}/Script/aul2box_core.mod2")

target_link_libraries(aul2box_core PRIVATE
    kernel32
    user32
    gdi32
    ole32
    oleaut32
    bcrypt
)

if(AUL2_BUILD_TESTS AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/test_aul2box_core.cpp")
    aul2_add_native_test(test_aul2box_core aul2box_core test_aul2box_core.cpp
        LIBS kernel32 user32 gdi32 ole32 oleaut32
    )
    set_property(SOURCE test_aul2box_core.cpp APPEND PROPERTY OBJECT_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/core_properties.hpp")
    set_tests_properties(test_aul2box_core PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")

    # Optional benchmark transport for Tools/test_boids_vm.py --bench.
    add_library(boids_host SHARED EXCLUDE_FROM_ALL tests/boids_host.cpp)
    target_compile_features(boids_host PRIVATE cxx_std_20)
    target_include_directories(boids_host PRIVATE "${AVIUTL2_SDK_DIR}")
    set_target_properties(boids_host PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tests")
endif()
