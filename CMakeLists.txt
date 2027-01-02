cmake_minimum_required(VERSION 3.22)
cmake_policy(SET CMP0091 NEW)
if(POLICY CMP0141)
    cmake_policy(SET CMP0141 NEW)
    # Embed debug info (/Z7) for Debug/RelWithDebInfo so sccache and parallel Ninja builds never contend on shared PDBs
    set(CMAKE_MSVC_DEBUG_INFORMATION_FORMAT "$<$<CONFIG:Debug,RelWithDebInfo>:Embedded>")
endif()

project(Aul2Box
    VERSION 1.0.0
    DESCRIPTION "Aul2Box Native C++20 / D3D11 / Audio / Vector Suite for AviUtl2"
    LANGUAGES CXX
)

# ---------------------------------------------------------------------------
# Platform & Toolchain Guards (Windows x64 MSVC)
# ---------------------------------------------------------------------------
if(NOT WIN32 OR NOT MSVC)
    message(FATAL_ERROR "Aul2Box native targets require Windows x64 MSVC (cl.exe).")
endif()
if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "Aul2Box requires an x64 (64-bit) MSVC toolchain. Run from an x64 Native Tools environment (vcvars64.bat).")
endif()

if(NOT CMAKE_CONFIGURATION_TYPES AND NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE "Release" CACHE STRING "Build configuration (Release, RelWithDebInfo, Debug)" FORCE)
endif()

# Enforce static CRT (/MT in non-Debug, /MTd in Debug) across all binaries for zero VC++ redistributable coupling
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# Strip CMake's default /W3 so MSVC never emits D9025 when targets enforce /W4 /WX
string(REGEX REPLACE "(^|[ \t])/W[0-4]($|[ \t])" " " CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS}")
string(REGEX REPLACE "(^|[ \t])/GR-?($|[ \t])" " " CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS}")

# Keep default system library list minimal so each plugin declares its exact IAT surface
set(CMAKE_CXX_STANDARD_LIBRARIES "kernel32.lib")

# ---------------------------------------------------------------------------
# User-Configurable Build Options
# ---------------------------------------------------------------------------
set(AVIUTL2_SDK_DIR "${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/aviutl2_sdk"
    CACHE PATH "Path to vendored MIT aviutl2_sdk headers (contains plugin2.h)")
option(AUL2_STAGE_OUTPUTS
    "Stage built .mod2/.aux2 binaries into Script/ and Plugin/<Name>/ directories" ON)
option(AUL2_UPDATE_IN_TREE_DXBC
    "Also update in-tree NativeSrc/<Plugin>/shaders/generated/*_dxbc.hpp headers during HLSL compilation" OFF)
option(AUL2_BUILD_TESTS
    "Build native verification test suites and register with CTest" ON)

if(NOT EXISTS "${AVIUTL2_SDK_DIR}/plugin2.h")
    message(FATAL_ERROR
        "aviutl2_sdk header 'plugin2.h' not found in AVIUTL2_SDK_DIR='${AVIUTL2_SDK_DIR}'.\n"
        "Verify ThirdParty/aviutl2_sdk is present or pass -DAVIUTL2_SDK_DIR=<path>.")
endif()
message(STATUS "Aul2Box: Using aviutl2_sdk at ${AVIUTL2_SDK_DIR}")

# ---------------------------------------------------------------------------
# Auto-Discover Windows SDK fxc.exe (Zero Hardcoded Machine Paths)
# ---------------------------------------------------------------------------
set(FXC_EXECUTABLE "" CACHE FILEPATH "Path to Windows SDK HLSL compiler (fxc.exe)")
if(NOT FXC_EXECUTABLE OR NOT EXISTS "${FXC_EXECUTABLE}")
    set(_fxc_candidates "")
    if(DEFINED ENV{WindowsSdkDir} AND DEFINED ENV{WindowsSDKVersion})
        file(TO_CMAKE_PATH "$ENV{WindowsSdkDir}" _wsdk_dir)
        string(REGEX REPLACE "[/\\]+$" "" _wsdk_dir "${_wsdk_dir}")
        string(REGEX REPLACE "[/\\]+$" "" _wsdk_ver "$ENV{WindowsSDKVersion}")
        list(APPEND _fxc_candidates
            "${_wsdk_dir}/bin/${_wsdk_ver}/x64/fxc.exe"
            "${_wsdk_dir}/bin/${_wsdk_ver}/x86/fxc.exe"
        )
    endif()

    set(_kit_roots "")
    if(DEFINED ENV{ProgramFiles\(x86\)})
        file(TO_CMAKE_PATH "$ENV{ProgramFiles\(x86\)}" _pf86)
        list(APPEND _kit_roots "${_pf86}/Windows Kits/10/bin")
    endif()
    list(APPEND _kit_roots "C:/Program Files (x86)/Windows Kits/10/bin")
    list(REMOVE_DUPLICATES _kit_roots)

    foreach(_root IN LISTS _kit_roots)
        if(EXISTS "${_root}")
            file(GLOB _x64_fxcs "${_root}/*/x64/fxc.exe")
            list(SORT _x64_fxcs ORDER DESCENDING)
            list(APPEND _fxc_candidates ${_x64_fxcs})
            file(GLOB _x86_fxcs "${_root}/*/x86/fxc.exe")
            list(SORT _x86_fxcs ORDER DESCENDING)
            list(APPEND _fxc_candidates ${_x86_fxcs})
        endif()
    endforeach()

    foreach(_cand IN LISTS _fxc_candidates)
        if(EXISTS "${_cand}")
            set(FXC_EXECUTABLE "${_cand}" CACHE FILEPATH "Path to Windows SDK HLSL compiler (fxc.exe)" FORCE)
            break()
        endif()
    endforeach()

    if(NOT FXC_EXECUTABLE OR NOT EXISTS "${FXC_EXECUTABLE}")
        find_program(FXC_EXECUTABLE NAMES fxc fxc.exe)
    endif()
endif()

if(NOT FXC_EXECUTABLE OR NOT EXISTS "${FXC_EXECUTABLE}")
    message(FATAL_ERROR
        "Windows SDK HLSL compiler (fxc.exe) not found.\n"
        "Install the Windows 10/11 SDK or pass -DFXC_EXECUTABLE=<path-to-fxc.exe>.")
endif()
message(STATUS "Aul2Box: Using fxc.exe at ${FXC_EXECUTABLE}")

# ---------------------------------------------------------------------------
# Generate Build-Time HLSL -> *_dxbc.hpp Wrapper Script (Zero Python Required)
# ---------------------------------------------------------------------------
set(AUL2_FXC_EMBED_SCRIPT "${CMAKE_BINARY_DIR}/aul2_fxc_embed.cmake")
set(_aul2_fxc_embed_content [===[
# Generated by Aul2Box root CMakeLists.txt
# Compiles an HLSL 5.0 shader with strict /WX /Ges /O3 and emits a C++20
# inline constexpr unsigned char[] header compatible with D3D11 Create*Shader.

get_filename_component(_out_dir "${OUT}" DIRECTORY)
file(MAKE_DIRECTORY "${_out_dir}")

set(_tmp_hdr "${OUT}.fxc.tmp")
execute_process(
    COMMAND "${FXC}"
        /nologo
        /T "${PROFILE}"
        /E "${ENTRY}"
        /WX /Ges /O3
        /I "${INC1}"
        /I "${INC2}"
        /Vn "${VAR}"
        /Fh "${_tmp_hdr}"
        "${SRC}"
    RESULT_VARIABLE _rc
    OUTPUT_VARIABLE _stdout
    ERROR_VARIABLE  _stderr
)

if(NOT _rc EQUAL 0)
    file(REMOVE "${_tmp_hdr}")
    message(FATAL_ERROR
        "HLSL compile failed (exit ${_rc}): ${SRC} [${PROFILE} : ${ENTRY}]\n"
        "${_stdout}\n${_stderr}")
endif()

file(READ "${_tmp_hdr}" _raw)
file(REMOVE "${_tmp_hdr}")

set(_needle "const BYTE ${VAR}[]")
string(FIND "${_raw}" "${_needle}" _pos)
if(_pos EQUAL -1)
    message(FATAL_ERROR "Unexpected fxc /Fh output: '${_needle}' not found for ${SRC}")
endif()

string(SUBSTRING "${_raw}" ${_pos} -1 _decl)
string(REPLACE "${_needle}" "inline constexpr unsigned char ${VAR}[]" _decl "${_decl}")
string(STRIP "${_decl}" _decl)
string(REGEX REPLACE "[ \t]+\n" "\n" _decl "${_decl}")

get_filename_component(_src_name "${SRC}" NAME)
set(_content
"#pragma once\n// Auto-generated by Aul2Box CMake aul2_compile_hlsl (fxc /WX /Ges /O3)\n// Source: ${_src_name} | Profile: ${PROFILE} | Entry: ${ENTRY}\n// NOTE: AviUtl2 caches exec_*shader_data by pointer address; keep this array inline constexpr.\n#include <cstdint>\n\n${_decl}\n")

set(_write_out TRUE)
if(EXISTS "${OUT}")
    file(READ "${OUT}" _old)
    if(_old STREQUAL _content)
        set(_write_out FALSE)
    endif()
endif()
if(_write_out)
    file(WRITE "${OUT}" "${_content}")
endif()

if(NOT "${IN_TREE_OUT}" STREQUAL "")
    get_filename_component(_it_dir "${IN_TREE_OUT}" DIRECTORY)
    file(MAKE_DIRECTORY "${_it_dir}")
    set(_write_it TRUE)
    if(EXISTS "${IN_TREE_OUT}")
        file(READ "${IN_TREE_OUT}" _it_old)
        if(_it_old STREQUAL _content)
            set(_write_it FALSE)
        endif()
    endif()
    if(_write_it)
        file(WRITE "${IN_TREE_OUT}" "${_content}")
    endif()
endif()
]===])
set(_write_embed_script TRUE)
if(EXISTS "${AUL2_FXC_EMBED_SCRIPT}")
    file(READ "${AUL2_FXC_EMBED_SCRIPT}" _old_embed_script)
    if(_old_embed_script STREQUAL _aul2_fxc_embed_content)
        set(_write_embed_script FALSE)
    endif()
endif()
if(_write_embed_script)
    file(WRITE "${AUL2_FXC_EMBED_SCRIPT}" "${_aul2_fxc_embed_content}")
endif()

# ---------------------------------------------------------------------------
# Shared Interface Target: vendored aviutl2_sdk + PublicSDK
# ---------------------------------------------------------------------------
add_library(aul2box_sdk INTERFACE)
target_include_directories(aul2box_sdk INTERFACE
    "${CMAKE_CURRENT_SOURCE_DIR}/NativeSrc/PublicSDK"
    "${CMAKE_CURRENT_SOURCE_DIR}/NativeSrc"
)
# Treat third-party aviutl2_sdk headers as external (/external:I /external:W0) so /W4 /WX stays clean
target_compile_options(aul2box_sdk INTERFACE
    "/external:I${AVIUTL2_SDK_DIR}"
    "/external:W0"
)

# ---------------------------------------------------------------------------
# Common Compiler / Linker Hardening Helpers (ALL 11 Native Binaries: 1 Script2 .mod2 + 10 AviUtl2 .aux2 Plugins)
# ---------------------------------------------------------------------------
set(AUL2_COMMON_COMPILE_OPTIONS
    /nologo
    /std:c++20
    $<$<NOT:$<CONFIG:Debug>>:/O2>
    $<$<NOT:$<CONFIG:Debug>>:/Oi>
    $<$<NOT:$<CONFIG:Debug>>:/Ot>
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
)

set(AUL2_COMMON_COMPILE_DEFS
    UNICODE
    _UNICODE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
)

set(AUL2_COMMON_LINK_OPTIONS
    /CETCOMPAT
    /DYNAMICBASE
    /HIGHENTROPYVA
    /NXCOMPAT
    /GUARD:CF
    /OPT:REF
    /OPT:ICF
    /INCREMENTAL:NO
)

# Macro: aul2_compile_hlsl(<target> <hlsl_rel_path> <profile> <entry> <var_name> <out_hpp_name>)
# Compiles an HLSL 5.0 shader with strict /WX /Ges /O3 into build-dir generated headers
# (and optionally updates in-tree shaders/generated/ when -DAUL2_UPDATE_IN_TREE_DXBC=ON).
macro(aul2_compile_hlsl _target _hlsl_rel _profile _entry _var_name _out_hpp_name)
    set(_src_abs "${CMAKE_CURRENT_SOURCE_DIR}/${_hlsl_rel}")
    set(_gen_dir "${CMAKE_CURRENT_BINARY_DIR}/shaders/generated")
    file(MAKE_DIRECTORY "${_gen_dir}")

    set(_build_out "${_gen_dir}/${_out_hpp_name}")
    if(AUL2_UPDATE_IN_TREE_DXBC)
        set(_in_tree_out "${CMAKE_CURRENT_SOURCE_DIR}/shaders/generated/${_out_hpp_name}")
    else()
        set(_in_tree_out "")
    endif()

    file(GLOB _local_hlsli CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/shaders/*.hlsli")
    set(_shader_deps
        "${_src_abs}"
        ${_local_hlsli}
        "${CMAKE_SOURCE_DIR}/NativeSrc/PublicSDK/aul2_frontier_common.hlsli"
        "${AUL2_FXC_EMBED_SCRIPT}"
    )

    if("${_target}" STREQUAL "GfxCore" AND "${_hlsl_rel}" STREQUAL "shaders/sprite_batch.hlsl")
        list(APPEND _shader_deps "${CMAKE_SOURCE_DIR}/NativeSrc/Mesh3D/shaders/layer_blend.hlsli")
    endif()
    add_custom_command(
        OUTPUT "${_build_out}"
        COMMAND "${CMAKE_COMMAND}"
            "-DFXC=${FXC_EXECUTABLE}"
            "-DSRC=${_src_abs}"
            "-DPROFILE=${_profile}"
            "-DENTRY=${_entry}"
            "-DVAR=${_var_name}"
            "-DOUT=${_build_out}"
            "-DIN_TREE_OUT=${_in_tree_out}"
            "-DINC1=${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "-DINC2=${CMAKE_SOURCE_DIR}/NativeSrc/PublicSDK"
            -P "${AUL2_FXC_EMBED_SCRIPT}"
        DEPENDS ${_shader_deps}
        COMMENT "[FXC ${_profile}] ${_target}: ${_hlsl_rel} (${_entry}) -> ${_out_hpp_name}"
        VERBATIM
    )

    target_sources(${_target} PRIVATE "${_build_out}")
    target_include_directories(${_target} PRIVATE
        "${_gen_dir}"
    )
endmacro()

# Localized MSVC /showIncludes can be unreadable to Ninja when the terminal
# and compiler use different code pages. Keep project inputs explicit even then.
function(aul2_project_dependencies target plugin)
    if(NOT CMAKE_GENERATOR MATCHES "Ninja")
        return()
    endif()
    file(GLOB headers CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/src/*.hpp" "${CMAKE_CURRENT_SOURCE_DIR}/src/*.h"
        "${CMAKE_SOURCE_DIR}/NativeSrc/PublicSDK/*.hpp" "${AVIUTL2_SDK_DIR}/*.h")
    get_target_property(inputs ${plugin} SOURCES)
    list(FILTER inputs INCLUDE REGEX "(_dxbc[.]hpp|script_shaders[.]inc)$")
    get_target_property(sources ${target} SOURCES)
    foreach(source IN LISTS sources)
        if(source MATCHES "[.]cpp$")
            set_property(SOURCE "${source}" APPEND PROPERTY OBJECT_DEPENDS "${headers}")
            if(source MATCHES "(gpu_.*|test_.*|layer_renderer|editor_view)[.]cpp$")
                set_property(SOURCE "${source}" APPEND PROPERTY OBJECT_DEPENDS "${inputs}")
            endif()
        endif()
    endforeach()
endfunction()

function(aul2_configure_native_binary _target _suffix _stage_dest)
    aul2_project_dependencies(${_target} ${_target})
    set_target_properties(${_target} PROPERTIES
        CXX_STANDARD 20
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
        PREFIX ""
        OUTPUT_NAME "${_target}"
        SUFFIX "${_suffix}"
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
        LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
        ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
    )
    target_link_libraries(${_target} PRIVATE aul2box_sdk)
    target_compile_definitions(${_target} PRIVATE ${AUL2_COMMON_COMPILE_DEFS})
    target_compile_options(${_target} PRIVATE ${AUL2_COMMON_COMPILE_OPTIONS})
    target_link_options(${_target} PRIVATE ${AUL2_COMMON_LINK_OPTIONS})

    if(AUL2_STAGE_OUTPUTS AND NOT "${_stage_dest}" STREQUAL "")
        get_filename_component(_stage_dir "${_stage_dest}" DIRECTORY)
        add_custom_command(TARGET ${_target} POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E make_directory "${_stage_dir}"
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different "$<TARGET_FILE:${_target}>" "${_stage_dest}"
            COMMENT "[STAGE] $<TARGET_FILE_NAME:${_target}> -> ${_stage_dest}"
        )
    endif()
endfunction()

# Isolate /arch:AVX2 strictly to dedicated *_avx2.cpp translation units
function(aul2_mark_avx2_sources)
    foreach(_src IN LISTS ARGN)
        set_source_files_properties("${_src}" PROPERTIES COMPILE_OPTIONS "/arch:AVX2")
    endforeach()
endfunction()

function(aul2_add_native_test _test_name _plugin_target _src_file)
    if(NOT AUL2_BUILD_TESTS)
        return()
    endif()
    cmake_parse_arguments(_T "" "PASS_DLL_ARG" "LIBS" ${ARGN})
    add_executable(${_test_name} "${_src_file}")
    set_target_properties(${_test_name} PROPERTIES
        CXX_STANDARD 20
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tests"
    )
    target_link_libraries(${_test_name} PRIVATE aul2box_sdk ${_T_LIBS})
    target_compile_definitions(${_test_name} PRIVATE ${AUL2_COMMON_COMPILE_DEFS})
    # Keep assert-based regressions active even with Release binaries.
    target_compile_options(${_test_name} PRIVATE
        /UNDEBUG /nologo /std:c++20 $<$<NOT:$<CONFIG:Debug>>:/O2> /EHsc /utf-8 /GS /guard:cf /W4 /WX /wd4100 /wd4828
    )
    target_link_options(${_test_name} PRIVATE
        /CETCOMPAT /DYNAMICBASE /HIGHENTROPYVA /NXCOMPAT /GUARD:CF /OPT:REF /OPT:ICF /INCREMENTAL:NO
    )
    add_dependencies(${_test_name} ${_plugin_target})
    aul2_project_dependencies(${_test_name} ${_plugin_target})
    target_include_directories(${_test_name} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/shaders/generated")

    if(_T_PASS_DLL_ARG STREQUAL "FALSE")
        add_test(NAME ${_test_name}
            COMMAND ${_test_name}
            WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
    else()
        add_test(NAME ${_test_name}
            COMMAND ${_test_name} "$<TARGET_FILE:${_plugin_target}>"
            WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
    endif()
endfunction()

if(AUL2_BUILD_TESTS)
    enable_testing()
endif()

# ---------------------------------------------------------------------------
# All 11 Native Binaries (1 Script2 .mod2 + 10 AviUtl2 .aux2 Plugins)
# ---------------------------------------------------------------------------
add_subdirectory(NativeSrc/aul2box_core)
add_subdirectory(NativeSrc/AudioKit)
add_subdirectory(NativeSrc/ColorIO)
add_subdirectory(NativeSrc/CompKit)
add_subdirectory(NativeSrc/GfxCore)
add_subdirectory(NativeSrc/Mesh3D)
add_subdirectory(NativeSrc/ParticleFX)
add_subdirectory(NativeSrc/PerfOpt)
add_subdirectory(NativeSrc/QuickFX)
add_subdirectory(NativeSrc/SmartFX)
add_subdirectory(NativeSrc/TextVec)

if(AUL2_BUILD_TESTS)
    add_dependencies(test_mesh3d_d3d11 TextVec GfxCore)
    add_test(NAME test_automatic_output
        COMMAND test_mesh3d_d3d11 "$<TARGET_FILE:Mesh3D>" --textvec "$<TARGET_FILE:TextVec>" --gfxcore "$<TARGET_FILE:GfxCore>"
        WORKING_DIRECTORY "$<TARGET_FILE_DIR:Mesh3D>")
    aul2_add_native_test(test_params GfxCore NativeSrc/PublicSDK/tests/test_params.cpp PASS_DLL_ARG FALSE)
    aul2_add_native_test(test_state_guard GfxCore NativeSrc/PublicSDK/tests/test_state_guard.cpp
        PASS_DLL_ARG FALSE LIBS d3d11)
endif()
