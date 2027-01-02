# QuickFX.aux2 — AE FX Console-style Quick Effect & Native .object Preset Launcher
set(QUICKFX_SOURCES
    src/pinyin_fuzzy.cpp
    src/indexer.cpp
    src/popup_ui.cpp
    src/control_center.cpp
    src/plugin_main.cpp
)

add_library(QuickFX SHARED
    ${QUICKFX_SOURCES}
    QuickFX.def
)

aul2_configure_native_binary(QuickFX ".aux2" "${CMAKE_SOURCE_DIR}/Plugin/QuickFX/QuickFX.aux2")

target_link_libraries(QuickFX PRIVATE
    kernel32
    user32
    gdi32
    shell32
)

if(AUL2_BUILD_TESTS)
    add_executable(test_quickfx
        tests/test_quickfx.cpp
        src/pinyin_fuzzy.cpp
        src/indexer.cpp
    )
    set_target_properties(test_quickfx PROPERTIES
        CXX_STANDARD 20
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tests"
    )
    target_link_libraries(test_quickfx PRIVATE aul2box_sdk kernel32 user32 gdi32 shell32)
    target_include_directories(test_quickfx PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_compile_definitions(test_quickfx PRIVATE ${AUL2_COMMON_COMPILE_DEFS})
    target_compile_options(test_quickfx PRIVATE
        /UNDEBUG /nologo /std:c++20 $<$<NOT:$<CONFIG:Debug>>:/O2> /EHsc /utf-8 /GS /guard:cf /W4 /WX /wd4100 /wd4828
    )
    target_link_options(test_quickfx PRIVATE
        /CETCOMPAT /DYNAMICBASE /HIGHENTROPYVA /NXCOMPAT /GUARD:CF /OPT:REF /OPT:ICF /INCREMENTAL:NO
    )
    add_dependencies(test_quickfx QuickFX)
    add_test(NAME test_quickfx
        COMMAND test_quickfx "$<TARGET_FILE:QuickFX>" "${CMAKE_SOURCE_DIR}"
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
endif()
