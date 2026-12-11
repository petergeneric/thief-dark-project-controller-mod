cmake_minimum_required(VERSION 3.30)
project(thief_gamepad VERSION 0.2.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 26)
set(CMAKE_CXX_STANDARD_REQUIRED YES)
set(CMAKE_CXX_EXTENSIONS NO)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)

option(CMAKE_COMPILE_WARNING_AS_ERROR "Treat compiler warnings as errors" ON)
option(BUILD_TESTING "Build the regression tests" OFF)

add_library(gamepad_core STATIC
    src/gamepad_chords.cpp
    src/inventory_tracking.cpp
    src/pixel_art.cpp
    src/preview_geometry.cpp
    src/wheel.cpp
    src/wheel_layout.cpp
)
target_include_directories(gamepad_core PUBLIC src)
target_compile_options(gamepad_core PRIVATE -Wall -Wextra -Wpedantic
    "-ffile-prefix-map=${CMAKE_CURRENT_SOURCE_DIR}=."
)

if(WIN32)
    if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8 OR
       NOT CMAKE_SYSTEM_PROCESSOR MATCHES "^(AMD64|amd64|x86_64)$" OR
       NOT CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        message(FATAL_ERROR "Build with x86_64-w64-mingw32-g++ using cmake/windows-x64-mingw.cmake")
    endif()

    # The MinGW Makefile linker rule needs an LTO-aware archiver for its temporary DLL archive.
    if(CMAKE_GENERATOR MATCHES "Makefiles")
        set(CMAKE_AR "${CMAKE_CXX_COMPILER_AR}")
    endif()

    set(gamepad_sources
        src/active_wheel.cpp
        src/controller_events.cpp
        src/inventory.cpp
        src/kex_dark.cpp
        src/kex_hook.cpp
        src/kex_preview.cpp
        src/kex_preview_capture.cpp
        src/kex_preview_target.cpp
        src/kex_render.cpp
        src/kex_texture.cpp
        src/native_inventory.cpp
        src/script_module.cpp
        src/wheel_bindings.cpp
        src/wheel_effects.cpp
        src/wheel_hook.cpp
        src/wheel_input.cpp
        src/wheel_sampling.cpp
        src/wheel_ui.cpp
    )
    add_library(gamepad MODULE ${gamepad_sources})
    set_target_properties(gamepad PROPERTIES PREFIX "" OUTPUT_NAME "gamepad-windows-x86_64")
    set_property(TARGET gamepad gamepad_core PROPERTY INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE)
    target_link_libraries(gamepad PRIVATE gamepad_core)
    target_compile_definitions(gamepad PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_compile_options(gamepad PRIVATE -Wall -Wextra -Wpedantic
        "-ffile-prefix-map=${CMAKE_CURRENT_SOURCE_DIR}=."
    )
    target_link_options(gamepad PRIVATE
        -static -static-libgcc -static-libstdc++
        "$<$<CONFIG:Release>:-Wl,--strip-all,--no-insert-timestamp>"
    )
    install(TARGETS gamepad LIBRARY DESTINATION .)
elseif(NOT BUILD_TESTING)
    message(FATAL_ERROR "Use the Windows toolchain to build the DLL or set BUILD_TESTING=ON for host tests")
endif()

if(BUILD_TESTING)
    enable_testing()
    add_executable(wheel_tests tests/wheel_tests.cpp)
    add_executable(wheel_input_tests tests/wheel_input_tests.cpp)
    add_executable(preview_tests tests/preview_tests.cpp)
    target_link_libraries(wheel_tests PRIVATE gamepad_core)
    target_link_libraries(preview_tests PRIVATE gamepad_core)
    set(gamepad_tests wheel_tests wheel_input_tests preview_tests)

    if(WIN32)
        add_executable(slot_tests tests/slot_tests.cpp src/kex_hook.cpp src/kex_dark.cpp)

        # Supply a small engine and inventory fixture for the real loader and HUD hooks.
        set(hud_hook_sources ${gamepad_sources})
        list(REMOVE_ITEM hud_hook_sources src/inventory.cpp src/kex_dark.cpp)
        add_executable(hud_hook_tests tests/hud_hook_tests.cpp ${hud_hook_sources})
        target_link_libraries(hud_hook_tests PRIVATE gamepad_core)

        add_library(hud_test_sdl MODULE tests/hud_test_sdl.cpp)
        set_target_properties(hud_test_sdl PROPERTIES PREFIX "" OUTPUT_NAME SDL3
            LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/hud-test-fixtures")
        target_compile_options(hud_test_sdl PRIVATE -Wall -Wextra -Wpedantic)
        target_link_options(hud_test_sdl PRIVATE -static)
        add_dependencies(hud_hook_tests hud_test_sdl)
        list(APPEND gamepad_tests slot_tests hud_hook_tests)
    endif()

    foreach(test IN LISTS gamepad_tests)
        target_include_directories(${test} PRIVATE src)
        target_compile_options(${test} PRIVATE -Wall -Wextra -Wpedantic -UNDEBUG)
        if(WIN32)
            target_compile_definitions(${test} PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
            target_link_options(${test} PRIVATE -static)
        endif()
        add_test(NAME ${test} COMMAND ${test})
    endforeach()
    if(WIN32)
        set_tests_properties(hud_hook_tests PROPERTIES
            WORKING_DIRECTORY "$<TARGET_FILE_DIR:hud_test_sdl>" TIMEOUT 45)
    endif()
endif()

include(private-tests/tests.cmake OPTIONAL)
