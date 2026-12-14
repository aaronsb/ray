cmake_minimum_required(VERSION 3.20)
project(ray LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Release with debug info by default for profiling
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

# Aggressive optimization flags for release builds
set(CMAKE_CXX_FLAGS_RELEASE "-O3 -march=native -DNDEBUG")
set(CMAKE_CXX_FLAGS_RELWITHDEBINFO "-O3 -march=native -g -DNDEBUG")

find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets)
find_package(Vulkan REQUIRED)

qt_standard_project_setup()

# Shader compilation
find_program(GLSLC glslc HINTS $ENV{VULKAN_SDK}/bin)
if(NOT GLSLC)
    message(FATAL_ERROR "glslc not found. Install Vulkan SDK or mesa-vulkan-tools")
endif()

set(SHADER_SOURCE_DIR ${CMAKE_SOURCE_DIR}/shaders)
set(SHADER_BINARY_DIR ${CMAKE_BINARY_DIR}/shaders)
file(MAKE_DIRECTORY ${SHADER_BINARY_DIR})

set(SHADERS
    ray.comp
    caustics.comp
)

foreach(SHADER ${SHADERS})
    get_filename_component(SHADER_NAME ${SHADER} NAME_WE)
    set(SHADER_SRC ${SHADER_SOURCE_DIR}/${SHADER})
    set(SHADER_SPV ${SHADER_BINARY_DIR}/${SHADER_NAME}.spv)
    # Collect all include files as dependencies
    file(GLOB_RECURSE SHADER_INCLUDES CONFIGURE_DEPENDS ${SHADER_SOURCE_DIR}/includes/*.glsl)
    add_custom_command(
        OUTPUT ${SHADER_SPV}
        COMMAND ${GLSLC} -O --target-env=vulkan1.2 -I${SHADER_SOURCE_DIR}/includes ${SHADER_SRC} -o ${SHADER_SPV}
        DEPENDS ${SHADER_SRC} ${SHADER_INCLUDES}
        COMMENT "Compiling ${SHADER}"
    )
    list(APPEND SHADER_SPV_FILES ${SHADER_SPV})
endforeach()

add_custom_target(shaders DEPENDS ${SHADER_SPV_FILES})

# ============ CORE LIBRARY (header-only) ============

add_library(raycore INTERFACE)

target_include_directories(raycore INTERFACE
    ${CMAKE_SOURCE_DIR}/src/core
    ${CMAKE_SOURCE_DIR}/src/parametric
    ${Vulkan_INCLUDE_DIRS}
)

target_link_libraries(raycore INTERFACE
    Qt6::Core
    Qt6::Gui
    Vulkan::Vulkan
)

# Enable LTO for release builds
include(CheckIPOSupported)
check_ipo_supported(RESULT IPO_SUPPORTED)

# ============ DEMO HELPER FUNCTION ============

function(add_demo name dir)
    qt_add_executable(${name} ${ARGN})

    add_dependencies(${name} shaders)

    target_include_directories(${name} PRIVATE ${dir})

    target_link_libraries(${name} PRIVATE
        raycore
        Qt6::Widgets
    )

    # Copy shaders to build directory
    add_custom_command(TARGET ${name} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory
        ${SHADER_BINARY_DIR} $<TARGET_FILE_DIR:${name}>/shaders
    )

    if(IPO_SUPPORTED)
        set_property(TARGET ${name} PROPERTY INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE)
        set_property(TARGET ${name} PROPERTY INTERPROCEDURAL_OPTIMIZATION_RELWITHDEBINFO TRUE)
    endif()
endfunction()

# ============ APPS ============

add_demo(ray ${CMAKE_SOURCE_DIR}/src/apps/ray
    src/apps/ray/main.cpp
    src/apps/ray/scene_session.cpp
    src/apps/ray/scene_editor.cpp
    src/apps/ray/workspace.cpp
    src/apps/ray/ray_renderer.cpp
    src/parametric/gi/gi_gaussian.cpp
)

# ============ CLI TOOLS ============

# scenecheck - scene file parser/validator (no Qt GUI needed)
add_executable(scenecheck
    src/apps/scenecheck/main.cpp
)

target_link_libraries(scenecheck PRIVATE Qt6::Core)
target_include_directories(scenecheck PRIVATE
    ${CMAKE_SOURCE_DIR}/src/parametric
)

option(RAY_DISPENSER "Include the interactive WebGL physics sandbox" ON)
if(RAY_DISPENSER)
    find_package(Qt6 6.6 REQUIRED COMPONENTS WebEngineWidgets)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    set(web_src ${CMAKE_SOURCE_DIR}/src/apps/dispenser)
    set(web_dir ${CMAKE_BINARY_DIR}/dispenser)
    file(MAKE_DIRECTORY ${web_dir}/vendor)
    foreach(file index.html demo.js vendor/rapier.mjs vendor/LICENSE)
        configure_file(${web_src}/${file} ${web_dir}/${file} COPYONLY)
    endforeach()
    add_custom_command(
        OUTPUT ${web_dir}/meshes.bin ${web_dir}/meshes.json
        COMMAND Python3::Interpreter ${web_src}/build_meshes.py
        WORKING_DIRECTORY ${web_dir}
        DEPENDS ${web_src}/build_meshes.py scenes/assets/teapot-patches.scene scenes/assets/xyzrgb_dragon.obj
        VERBATIM)
    add_custom_target(dispenser_assets DEPENDS ${web_dir}/meshes.bin ${web_dir}/meshes.json)
    add_dependencies(ray dispenser_assets)
    target_sources(ray PRIVATE ${web_src}/dispenser.cpp)
    target_link_libraries(ray PRIVATE Qt6::WebEngineWidgets)
    target_compile_definitions(ray PRIVATE RAY_DISPENSER)
endif()

include(CTest)
if(BUILD_TESTING)
    add_test(NAME version COMMAND ray --version)
    set_tests_properties(version PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
        PASS_REGULAR_EXPRESSION "ray 2[.]0")
    file(GLOB scenes CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/scenes/*.scene")
    foreach(scene IN LISTS scenes)
        get_filename_component(name "${scene}" NAME_WE)
        add_test(NAME scene-${name} COMMAND scenecheck "${scene}")
    endforeach()
    find_program(SPIRV_VAL spirv-val)
    if(SPIRV_VAL)
        foreach(shader IN LISTS SHADER_SPV_FILES)
            get_filename_component(name "${shader}" NAME_WE)
            add_test(NAME shader-${name} COMMAND ${SPIRV_VAL} --target-env vulkan1.2 "${shader}")
        endforeach()
    endif()
endif()

if(BUILD_TESTING AND RAY_DISPENSER)
    find_program(NODE_EXECUTABLE node)
    if(NODE_EXECUTABLE)
        add_test(NAME dispenser-physics COMMAND ${NODE_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/dispenser.mjs)
        set_tests_properties(dispenser-physics PROPERTIES WORKING_DIRECTORY ${web_dir})
        foreach(example gumballs collision)
            add_test(NAME hooks-${example} COMMAND ${CMAKE_COMMAND}
                -DCHECK=$<TARGET_FILE:scenecheck> -DNODE=${NODE_EXECUTABLE}
                -DSCENE=${CMAKE_SOURCE_DIR}/scenes/${example}.scene
                -DCONFIG=${CMAKE_BINARY_DIR}/${example}.json -P ${CMAKE_SOURCE_DIR}/tests/hooks.cmake)
            set_tests_properties(hooks-${example} PROPERTIES WORKING_DIRECTORY ${web_dir})
        endforeach()
    endif()
endif()

if(BUILD_TESTING)
    add_executable(scene_runtime_test tests/scene_runtime.cpp src/apps/ray/scene_session.cpp
        src/apps/ray/scene_editor.cpp src/apps/ray/workspace.cpp)
    target_link_libraries(scene_runtime_test PRIVATE raycore Qt6::Widgets)
    if(RAY_DISPENSER)
        target_compile_definitions(scene_runtime_test PRIVATE RAY_DISPENSER)
    endif()
    add_test(NAME scene-runtime COMMAND scene_runtime_test)
    set_tests_properties(scene-runtime PROPERTIES WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif()
