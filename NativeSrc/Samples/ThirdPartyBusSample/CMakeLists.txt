cmake_minimum_required(VERSION 3.22)
cmake_policy(SET CMP0091 NEW)

project(ThirdPartyBusSample
    VERSION 1.0.0
    DESCRIPTION "Minimal C++20 AviUtl2 .aux2 sample plugin consuming Aul2Box Bus SDK v2.0"
    LANGUAGES CXX
)

if(NOT WIN32 OR NOT MSVC)
    message(FATAL_ERROR "ThirdPartyBusSample requires Windows x64 MSVC.")
endif()
if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "ThirdPartyBusSample requires an x64 MSVC environment (vcvars64.bat).")
endif()

# Enforce static CRT (/MT) for clean AviUtl2 plugin deployment
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded")
string(REGEX REPLACE "(^|[ \t])/W[0-4]($|[ \t])" " " CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS}")

# Auto-discover Aul2Box repository root when built in-tree, or override via -DAUL2BOX_ROOT=...
get_filename_component(_default_repo_root "${CMAKE_CURRENT_SOURCE_DIR}/../../.." ABSOLUTE)
set(AUL2BOX_ROOT "${_default_repo_root}"
    CACHE PATH "Path to Aul2Box repository root (contains ThirdParty/aviutl2_sdk and NativeSrc/PublicSDK)")
set(AVIUTL2_SDK_DIR "${AUL2BOX_ROOT}/ThirdParty/aviutl2_sdk"
    CACHE PATH "Path to aviutl2_sdk headers (contains plugin2.h)")
set(AUL2BOX_PUBLIC_SDK_DIR "${AUL2BOX_ROOT}/NativeSrc/PublicSDK"
    CACHE PATH "Path to Aul2Box PublicSDK headers (contains aul2box_bus.hpp)")

if(NOT EXISTS "${AVIUTL2_SDK_DIR}/plugin2.h")
    message(FATAL_ERROR "aviutl2_sdk header plugin2.h not found at '${AVIUTL2_SDK_DIR}'. Pass -DAVIUTL2_SDK_DIR=<path>.")
endif()
if(NOT EXISTS "${AUL2BOX_PUBLIC_SDK_DIR}/aul2box_bus.hpp")
    message(FATAL_ERROR "aul2box_bus.hpp not found at '${AUL2BOX_PUBLIC_SDK_DIR}'. Pass -DAUL2BOX_PUBLIC_SDK_DIR=<path>.")
endif()

add_library(ThirdPartyBusSample SHARED
    sample_bus_consumer.cpp
)

set_target_properties(ThirdPartyBusSample PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
    PREFIX ""
    OUTPUT_NAME "ThirdPartyBusSample"
    SUFFIX ".aux2"
)

target_include_directories(ThirdPartyBusSample PRIVATE
    "${AUL2BOX_PUBLIC_SDK_DIR}"
)

target_compile_definitions(ThirdPartyBusSample PRIVATE
    UNICODE
    _UNICODE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
)

target_compile_options(ThirdPartyBusSample PRIVATE
    /nologo
    /std:c++20
    /O2
    /Oi
    /Ot
    /EHsc
    /utf-8
    /GS
    /sdl
    /guard:cf
    /Gw
    /Zc:inline
    /W4
    /WX
    /wd4100
    /wd4828
    "/external:I${AVIUTL2_SDK_DIR}"
    "/external:W0"
)

target_link_options(ThirdPartyBusSample PRIVATE
    /CETCOMPAT
    /DYNAMICBASE
    /HIGHENTROPYVA
    /NXCOMPAT
    /GUARD:CF
    /OPT:REF
    /OPT:ICF
    /INCREMENTAL:NO
)

target_link_libraries(ThirdPartyBusSample PRIVATE kernel32)
