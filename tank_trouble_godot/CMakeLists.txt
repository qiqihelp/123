cmake_minimum_required(VERSION 3.16)
project(tank_trouble_godot VERSION 2.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

# 1. Pure C++ Simulation & Synth Core Library (0 engine dependencies, 100% deterministic & testable)
add_library(tank_trouble_sim STATIC
    src/sim/maze.cpp
    src/sim/battle_world.cpp
    src/sim/synth_audio.cpp
)
target_include_directories(tank_trouble_sim PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
if(MSVC)
    target_compile_options(tank_trouble_sim PRIVATE /W4)
else()
    target_compile_options(tank_trouble_sim PRIVATE -Wall -Wextra)
endif()

# 2. Optional Godot 4 GDExtension Shared Library (.so / .dll / .dylib)
option(TANK_TROUBLE_BUILD_GDEXTENSION "Build the Godot 4 GDExtension .so shared library" ON)
set(GODOT_CPP_DIR "" CACHE PATH "Path to godot-cpp checkout (branch godot-4.3-stable or newer)")

if(TANK_TROUBLE_BUILD_GDEXTENSION)
    set(_GCPP_CANDIDATES
        "${GODOT_CPP_DIR}"
        "$ENV{GODOT_CPP_DIR}"
        "${CMAKE_CURRENT_SOURCE_DIR}/godot-cpp"
        "$ENV{HOME}/.cache/godot-tools/godot-cpp"
    )
    set(_FOUND_GCPP "")
    foreach(_cand IN LISTS _GCPP_CANDIDATES)
        if(_cand AND EXISTS "${_cand}/gdextension/gdextension_interface.h")
            set(_FOUND_GCPP "${_cand}")
            break()
        endif()
    endforeach()

    if(_FOUND_GCPP)
        message(STATUS "Found godot-cpp at: ${_FOUND_GCPP}")
        # Determine target suffix matching tank_trouble.gdextension
        if(CMAKE_BUILD_TYPE STREQUAL "Debug")
            set(_GD_TARGET "template_debug")
        else()
            set(_GD_TARGET "template_release")
        endif()

        # Check if prebuilt static libgodot-cpp exists in ${_FOUND_GCPP}/bin (built by SCons with build_profile.json)
        set(_PREBUILT_LIB "${_FOUND_GCPP}/bin/libgodot-cpp.linux.${_GD_TARGET}.x86_64.a")
        if(UNIX AND NOT APPLE AND EXISTS "${_PREBUILT_LIB}" AND EXISTS "${_FOUND_GCPP}/gen/include/godot_cpp/godot.hpp")
            message(STATUS "Linking prebuilt godot-cpp static archive: ${_PREBUILT_LIB}")
            add_library(tank_trouble_gdext SHARED
                src/gdext/register_types.cpp
                src/gdext/tank_trouble_node.cpp
            )
            target_include_directories(tank_trouble_gdext PRIVATE
                ${CMAKE_CURRENT_SOURCE_DIR}/src
                ${_FOUND_GCPP}/include
                ${_FOUND_GCPP}/gen/include
                ${_FOUND_GCPP}/gdextension
            )
            target_compile_options(tank_trouble_gdext PRIVATE -fno-exceptions -fvisibility=hidden -Wall -Wextra)
            target_compile_definitions(tank_trouble_gdext PRIVATE
                LINUX_ENABLED UNIX_ENABLED THREADS_ENABLED GDEXTENSION
                $<$<STREQUAL:${_GD_TARGET},template_debug>:DEBUG_ENABLED DEBUG_METHODS_ENABLED HOT_RELOAD_ENABLED>
                $<$<STREQUAL:${_GD_TARGET},template_release>:NDEBUG>
            )
            target_link_libraries(tank_trouble_gdext PRIVATE
                tank_trouble_sim
                "${_PREBUILT_LIB}"
            )
            set_target_properties(tank_trouble_gdext PROPERTIES
                PREFIX "lib"
                OUTPUT_NAME "tank_trouble.linux.${_GD_TARGET}.x86_64"
                LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/project/bin"
            )
        else()
            message(STATUS "Adding godot-cpp subdirectory via CMake...")
            add_subdirectory("${_FOUND_GCPP}" "${CMAKE_CURRENT_BINARY_DIR}/godot-cpp-build" EXCLUDE_FROM_ALL)
            add_library(tank_trouble_gdext SHARED
                src/gdext/register_types.cpp
                src/gdext/tank_trouble_node.cpp
            )
            target_include_directories(tank_trouble_gdext PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
            target_link_libraries(tank_trouble_gdext PRIVATE tank_trouble_sim godot::cpp)
            set_target_properties(tank_trouble_gdext PROPERTIES
                PREFIX "lib"
                OUTPUT_NAME "tank_trouble.linux.${_GD_TARGET}.x86_64"
                LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/project/bin"
            )
        endif()
    else()
        message(STATUS "godot-cpp not found locally; building simulation library & unit tests only.")
    endif()
endif()

# 3. Comprehensive C++ Unit & Dlopen ABI Verification Tests
option(TANK_TROUBLE_BUILD_TESTS "Build C++ unit & .so ABI verification tests" ON)
if(TANK_TROUBLE_BUILD_TESTS)
    enable_testing()
    add_executable(tank_trouble_tests tests/test_tank_trouble.cpp)
    target_link_libraries(tank_trouble_tests PRIVATE tank_trouble_sim ${CMAKE_DL_LIBS})
    if(TARGET tank_trouble_gdext)
        add_dependencies(tank_trouble_tests tank_trouble_gdext)
        target_compile_definitions(tank_trouble_tests PRIVATE
            TANK_TROUBLE_SO_PATH="$<TARGET_FILE:tank_trouble_gdext>"
        )
    endif()
    add_test(NAME tank_trouble_tests COMMAND tank_trouble_tests)
endif()
