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

find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets Network)
find_package(Vulkan REQUIRED)

qt_standard_project_setup()

# Shader compilation
find_program(GLSLC glslc HINTS $ENV{VULKAN_SDK}/bin)
if(NOT GLSLC)
    message(FATAL_ERROR "glslc not found. Install Vulkan SDK or mesa-vulkan-tools")
endif()

# The steps of glslc -O never use a number twice, and the main shader needs more
# of them than SPIR-V has, which crashes glslc. These are the same steps with
# new numbers in between. On the way they may go beyond the limit of SPIR-V,
# since the last new numbers bring the shader far below it.
find_program(SPIRV_OPT spirv-opt HINTS $ENV{VULKAN_SDK}/bin)
if(NOT SPIRV_OPT)
    message(WARNING "spirv-opt not found. It comes with the Vulkan SDK or spirv-tools. glslc alone may crash on ray.comp")
endif()
set(OPTIMIZE
    --wrap-opkill --eliminate-dead-branches --merge-return --inline-entry-points-exhaustive
    --eliminate-dead-functions --eliminate-dead-code-aggressive --compact-ids --private-to-local
    --eliminate-local-single-block --eliminate-local-single-store --eliminate-dead-code-aggressive
    --scalar-replacement=0 --convert-local-access-chains --eliminate-local-single-block
    --eliminate-local-single-store --eliminate-dead-code-aggressive --compact-ids --ssa-rewrite
    --eliminate-dead-code-aggressive --ccp --eliminate-dead-code-aggressive --loop-unroll
    --eliminate-dead-branches --redundancy-elimination --combine-access-chains --simplify-instructions
    --compact-ids --scalar-replacement=0 --convert-local-access-chains --eliminate-local-single-block
    --eliminate-local-single-store --eliminate-dead-code-aggressive --ssa-rewrite
    --eliminate-dead-code-aggressive --vector-dce --eliminate-dead-inserts --eliminate-dead-branches
    --simplify-instructions --if-conversion --copy-propagate-arrays --reduce-load-size
    --eliminate-dead-code-aggressive --merge-blocks --redundancy-elimination --eliminate-dead-branches
    --merge-blocks --simplify-instructions --compact-ids --strip-debug)

set(SHADER_SOURCE_DIR ${CMAKE_SOURCE_DIR}/shaders)
set(SHADER_BINARY_DIR ${CMAKE_BINARY_DIR}/shaders)
file(MAKE_DIRECTORY ${SHADER_BINARY_DIR})

set(SHADERS
    ray.comp
    splat_sort.comp
    splat_vertex.vert
    splat_color.frag
    splat_resolve.comp
    smooth.comp
    mirror.comp
    room.comp
    caustics.comp
    present_vertex.vert
    present_color.frag
    plate_color.frag
    guide_vertex.vert
    guide_color.frag
    traced_depth_vertex.vert
    traced_depth_color.frag
    blend_probe_color.frag
)

# Sets COMPILE to the commands that make `to` from ray.comp, with more options for glslc.
function(compile_ray to)
    set(RAY ${SHADER_SOURCE_DIR}/ray.comp)
    if("-DPLAIN_TERRAIN" IN_LIST ARGN OR "-DMIXED_TERRAIN" IN_LIST ARGN)
        list(PREPEND OPTIMIZE --eliminate-dead-branches --eliminate-dead-functions --eliminate-dead-code-aggressive --compact-ids)
    endif()
    set(COMMON ${ARGN} --target-env=vulkan1.2 -I${SHADER_SOURCE_DIR}/includes)
    if(SPIRV_OPT)
        set(COMPILE COMMAND ${GLSLC} -O0 ${COMMON} ${RAY} -o ${to}.raw
            COMMAND ${SPIRV_OPT} --target-env=vulkan1.2 --max-id-bound=1000000000 ${OPTIMIZE} ${to}.raw -o ${to} PARENT_SCOPE)
    else()
        set(COMPILE COMMAND ${GLSLC} -O ${COMMON} ${RAY} -o ${to} PARENT_SCOPE)
    endif()
endfunction()

foreach(SHADER ${SHADERS})
    get_filename_component(SHADER_NAME ${SHADER} NAME_WE)
    set(SHADER_SRC ${SHADER_SOURCE_DIR}/${SHADER})
    set(SHADER_SPV ${SHADER_BINARY_DIR}/${SHADER_NAME}.spv)
    # Only the two LAKES variants include the sea surface pass.
    file(GLOB_RECURSE SHADER_INCLUDES CONFIGURE_DEPENDS ${SHADER_SOURCE_DIR}/includes/*.glsl)
    set(SEA_INCLUDE ${SHADER_SOURCE_DIR}/includes/field/sea.glsl)
    list(REMOVE_ITEM SHADER_INCLUDES ${SEA_INCLUDE})
    if(SHADER MATCHES "^(splat|traced_depth)_")
        list(APPEND SHADER_INCLUDES ${SHADER_SOURCE_DIR}/splat.glsl)
    endif()
    set(COMPILE COMMAND ${GLSLC} -O --target-env=vulkan1.2 -I${SHADER_SOURCE_DIR}/includes ${SHADER_SRC} -o ${SHADER_SPV})
    if(SHADER STREQUAL "ray.comp")
        compile_ray(${SHADER_SPV})
    endif()
    add_custom_command(
        OUTPUT ${SHADER_SPV}
        ${COMPILE}
        DEPENDS ${SHADER_SRC} ${SHADER_INCLUDES}
        COMMENT "Compiling ${SHADER}"
    )
    list(APPEND SHADER_SPV_FILES ${SHADER_SPV})
endforeach()
# The passes that see bodies on a land, each in a file of its own. The first ones
# take the driver longest. tests/body_passes.py finds out whether one is missing.
set(BODY_PASSES 0 6 25 5 7 11)
foreach(PASS ${BODY_PASSES})
    set(SHADER_SPV ${SHADER_BINARY_DIR}/bodies-${PASS}.spv)
    set(COMPILE COMMAND ${GLSLC} -O --target-env=vulkan1.2 -DBODY_PASS=${PASS}u -I${SHADER_SOURCE_DIR}/includes ${SHADER_SOURCE_DIR}/ray.comp -o ${SHADER_SPV})
    if(SPIRV_OPT)
        set(COMPILE COMMAND ${GLSLC} -O0 --target-env=vulkan1.2 -DBODY_PASS=${PASS}u -I${SHADER_SOURCE_DIR}/includes ${SHADER_SOURCE_DIR}/ray.comp -o ${SHADER_SPV}.raw
            COMMAND ${SPIRV_OPT} --target-env=vulkan1.2 --max-id-bound=1000000000 ${OPTIMIZE} ${SHADER_SPV}.raw -o ${SHADER_SPV})
    endif()
    add_custom_command(OUTPUT ${SHADER_SPV} ${COMPILE} DEPENDS ${SHADER_SOURCE_DIR}/ray.comp ${SHADER_INCLUDES} COMMENT "Compiling ray.comp for bodies, pass ${PASS}")
    list(APPEND SHADER_SPV_FILES ${SHADER_SPV})
endforeach()

# The worker pool uses one small module per terrain pass and a dynamic
# version for all remaining work. Fold constant branches *before* the
# optimizer inlines the general ray tracer into every module.
foreach(PASS full 0 2 6 9 25 26 29 30 31 35 36 37)
    set(SHADER_SPV ${SHADER_BINARY_DIR}/terrain-${PASS}.spv)
    set(FLAGS -DPLAIN_TERRAIN)
    if(NOT PASS STREQUAL "full")
        list(APPEND FLAGS -DTERRAIN_PASS=${PASS})
    endif()
    set(TERRAIN_INCLUDES ${SHADER_INCLUDES})
    if(PASS STREQUAL "37")
        list(APPEND FLAGS -DLAKES)
        list(APPEND TERRAIN_INCLUDES ${SEA_INCLUDE})
    endif()
    compile_ray(${SHADER_SPV} ${FLAGS})
    add_custom_command(OUTPUT ${SHADER_SPV} ${COMPILE}
        DEPENDS ${SHADER_SOURCE_DIR}/ray.comp ${TERRAIN_INCLUDES}
        COMMENT "Compiling ray.comp for terrain, pass ${PASS}")
    list(APPEND SHADER_SPV_FILES ${SHADER_SPV})
endforeach()

# Static geometry on terrain reuses the distant and sea modules above.
# A single primary module accepts the existing bare/matte/general choices.
foreach(PASS full 0 2 6 9 13)
    set(SHADER_SPV ${SHADER_BINARY_DIR}/mixed-${PASS}.spv)
    set(FLAGS -DMIXED_TERRAIN)
    if(NOT PASS STREQUAL "full")
        list(APPEND FLAGS -DTERRAIN_PASS=${PASS})
    endif()
    compile_ray(${SHADER_SPV} ${FLAGS})
    add_custom_command(OUTPUT ${SHADER_SPV} ${COMPILE}
        DEPENDS ${SHADER_SOURCE_DIR}/ray.comp ${SHADER_INCLUDES}
        COMMENT "Compiling ray.comp for terrain with static geometry, pass ${PASS}")
    list(APPEND SHADER_SPV_FILES ${SHADER_SPV})
endforeach()

# The same shader with lakes. Scenes without any keep the one they had.
set(LAKE_SPV ${SHADER_BINARY_DIR}/lake.spv)
file(GLOB_RECURSE SHADER_INCLUDES CONFIGURE_DEPENDS ${SHADER_SOURCE_DIR}/includes/*.glsl)
compile_ray(${LAKE_SPV} -DLAKES)
add_custom_command(
    OUTPUT ${LAKE_SPV}
    ${COMPILE}
    DEPENDS ${SHADER_SOURCE_DIR}/ray.comp ${SHADER_INCLUDES}
    COMMENT "Compiling ray.comp with lakes"
)
list(APPEND SHADER_SPV_FILES ${LAKE_SPV})

add_custom_target(shaders DEPENDS ${SHADER_SPV_FILES})

# ============ CORE LIBRARY ============

find_package(Threads REQUIRED)
add_library(ray_scene STATIC src/parametric/scene/scatter.cpp src/parametric/scene/height_source.cpp)
target_link_libraries(ray_scene PUBLIC ray_land PRIVATE Qt6::Core)
# Standalone compatibility for authored weather/cover forms. Use the
# same checked Atmos snapshots as explicit cloud-field scenes.
qt_add_resources(ray_scene standalone_skies
    PREFIX "/ray/skies"
    BASE "scenes/planet/sky"
    FILES scenes/planet/sky/fair.cloud scenes/planet/sky/overcast.cloud
          scenes/planet/sky/wisps.cloud scenes/planet/sky/warm-front.cloud
          scenes/planet/sky/tropical.cloud scenes/planet/sky/squall.cloud)
add_library(raycore INTERFACE)
target_link_libraries(raycore INTERFACE ray_scene)

# Landscape tiles. The compiler may fuse a multiply and an add in one copy of a
# loop and not in another. That rounds differently, and neighbors must agree on
# every bit of their edge.
add_library(ray_land src/parametric/land/land.cpp src/parametric/land/planet.cpp src/parametric/land/weather.cpp src/parametric/land/climate.cpp src/parametric/land/standpoint.cpp src/parametric/land/navigator.cpp src/parametric/land/panel.cpp
    src/parametric/land/high_clouds.cpp
    src/parametric/land/storms.cpp
    src/parametric/land/world_map.cpp
    src/parametric/land/plates.cpp)
target_include_directories(ray_land PUBLIC ${CMAKE_SOURCE_DIR}/src/parametric)
target_link_libraries(ray_land PUBLIC Threads::Threads)
target_compile_options(ray_land PRIVATE -ffp-contract=off)

target_include_directories(raycore INTERFACE
    ${CMAKE_SOURCE_DIR}/src/core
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

# ============ RAY ============

# All of Ray but its program, for programs of its own and of others. They need
# one header, include/rbc/rbc.h.
add_library(rbc STATIC include/rbc/rbc.h
    src/apps/ray/commands.cpp
    src/apps/ray/scene_session.cpp
    src/apps/ray/scene_editor.cpp
    src/apps/ray/scene_graph.cpp
    src/apps/ray/workspace.cpp
    src/apps/ray/panel_dock.cpp
    src/apps/ray/ray_renderer.cpp
    src/apps/ray/presentation.cpp
    src/apps/ray/image_textures.cpp
    src/apps/ray/splat.cpp
    src/apps/ray/blend_rounding.cpp
    src/apps/ray/light_memory.cpp
    src/apps/ray/shadow_cache.cpp
    src/apps/ray/world_tree.cpp
    src/apps/ray/live_land.cpp
    src/apps/ray/region_worker.cpp
    src/apps/ray/region_cache.cpp
    src/apps/ray/live_fall.cpp
    src/apps/ray/residency.cpp
    src/apps/ray/tile_store.cpp
    src/apps/ray/walk.cpp
    src/apps/ray/lamps.cpp
    src/apps/ray/smooth.cpp
    src/apps/ray/distant.cpp
    src/apps/ray/mirror.cpp
    src/apps/ray/stats.cpp
    src/apps/ray/terminal.cpp
    src/apps/ray/console.cpp
    src/apps/ray/frame_stats.cpp
    src/apps/ray/pipeline_file.cpp
    src/apps/ray/shader_cache.cpp
    src/apps/ray/stats_plate.cpp
    src/apps/ray/picture_stats.cpp
    src/apps/ray/view_sample.cpp
    src/apps/ray/viewer.cpp
    src/apps/ray/command_palette.cpp
    src/apps/ray/viewer_link.cpp
    src/apps/ray/movie.cpp
    src/apps/ray/viewer_menu.cpp
    src/apps/ray/view.cpp
)
add_dependencies(rbc shaders)
target_include_directories(rbc PUBLIC ${CMAKE_SOURCE_DIR}/include PRIVATE ${CMAKE_SOURCE_DIR}/src/apps/ray)
# Invalidate on pipeline layout or specialization code changes too.
set(pipeline_abi "Ray-cache-v2")
foreach(source ray_renderer.cpp ray_renderer.h splat.cpp smooth.cpp mirror.cpp picture_stats.cpp body_groups.h world_tree.h distant.h)
    set(path "${CMAKE_CURRENT_SOURCE_DIR}/src/apps/ray/${source}")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${path}")
    file(SHA256 "${path}" digest)
    string(APPEND pipeline_abi "${digest}")
endforeach()
string(SHA256 pipeline_abi "${pipeline_abi}")
set_source_files_properties(src/apps/ray/shader_cache.cpp PROPERTIES COMPILE_DEFINITIONS "RAY_PIPELINE_ABI=\"${pipeline_abi}\"")
target_compile_definitions(rbc PRIVATE RAY_SHADER_DIR="${SHADER_BINARY_DIR}")
target_link_libraries(rbc PUBLIC Qt6::Widgets PRIVATE Qt6::Network raycore ray_physics ray_fall ray_solids ray_land)

# Only the optional audio sink requires Multimedia. The observer and
# deterministic synth also build on silent and headless hosts.
option(RAY_AUDIO "Build windscreen audio when Qt Multimedia is available" ON)
if(RAY_AUDIO)
    find_package(Qt6Multimedia QUIET)
    if(TARGET Qt6::Multimedia)
        target_sources(rbc PRIVATE src/apps/ray/sonus/sonus.cpp)
        target_compile_definitions(rbc PUBLIC RAY_SONUS=1)
        target_link_libraries(rbc PRIVATE Qt6::Multimedia)
    endif()
endif()

# The optional probe needs Qt's matching private native-window interface.
# Ordinary builds have no dependency on the Wayland SDK or its scanner.
option(RAY_WAYLAND_FEEDBACK "Build the Wayland presentation feedback diagnostic" OFF)
if(RAY_WAYLAND_FEEDBACK)
    find_package(Qt6GuiPrivate QUIET)
    find_package(PkgConfig QUIET)
    find_program(WAYLAND_SCANNER wayland-scanner)
    if(PkgConfig_FOUND)
        pkg_check_modules(WAYLAND_CLIENT QUIET IMPORTED_TARGET wayland-client)
        pkg_get_variable(WAYLAND_PROTOCOLS wayland-protocols pkgdatadir)
    endif()
    set(feedback_xml "${WAYLAND_PROTOCOLS}/stable/presentation-time/presentation-time.xml")
    if(TARGET Qt6::GuiPrivate AND TARGET PkgConfig::WAYLAND_CLIENT AND WAYLAND_SCANNER AND EXISTS "${feedback_xml}")
        enable_language(C)
        set(protocol "${CMAKE_CURRENT_BINARY_DIR}/ray-presentation")
        add_custom_command(OUTPUT "${protocol}.h" "${protocol}.c"
            COMMAND ${WAYLAND_SCANNER} client-header "${feedback_xml}" "${protocol}.h"
            COMMAND ${WAYLAND_SCANNER} private-code "${feedback_xml}" "${protocol}.c"
            DEPENDS "${feedback_xml}" VERBATIM)
        target_sources(rbc PRIVATE "${protocol}.h" "${protocol}.c")
        target_include_directories(rbc PRIVATE ${CMAKE_CURRENT_BINARY_DIR})
        target_link_libraries(rbc PRIVATE Qt6::GuiPrivate PkgConfig::WAYLAND_CLIENT)
        set_source_files_properties(src/apps/ray/presentation.cpp PROPERTIES COMPILE_DEFINITIONS RAY_WAYLAND_FEEDBACK)
    else()
        message(WARNING "Presentation feedback disabled. Install Qt Gui private headers and Wayland client, scanner and protocols.")
    endif()
endif()

# The program reads its command line and uses more of the library than others can.
qt_add_executable(ray src/apps/ray/main.cpp)
add_custom_target(ray_revision
    COMMAND ${CMAKE_COMMAND} -DSOURCE=${CMAKE_SOURCE_DIR} -DOUTPUT=${CMAKE_CURRENT_BINARY_DIR}/ray_revision.h
            -P ${CMAKE_SOURCE_DIR}/cmake/revision.cmake
    BYPRODUCTS ${CMAKE_CURRENT_BINARY_DIR}/ray_revision.h VERBATIM)
add_dependencies(ray ray_revision)
target_include_directories(ray PRIVATE ${CMAKE_CURRENT_BINARY_DIR})
target_include_directories(ray PRIVATE ${CMAKE_SOURCE_DIR}/src/apps/ray)
target_link_libraries(ray PRIVATE Qt6::Network rbc raycore ray_physics ray_land)
add_custom_command(TARGET ray POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${SHADER_BINARY_DIR} $<TARGET_FILE_DIR:ray>/shaders)

# The smallest program around the library.
add_executable(rbc_window tools/rbc_window/main.cpp)
target_compile_definitions(rbc_window PRIVATE RBC_FIRST_SCENE="${CMAKE_SOURCE_DIR}/scenes/planet/continents.scene")
target_link_libraries(rbc_window PRIVATE rbc)

if(IPO_SUPPORTED)
    set_target_properties(rbc ray rbc_window PROPERTIES INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE INTERPROCEDURAL_OPTIMIZATION_RELWITHDEBINFO TRUE)
endif()

# ============ CLI TOOLS ============

# scenecheck - scene file parser/validator (no Qt GUI needed)
add_executable(scenecheck
    src/apps/scenecheck/main.cpp
)

target_link_libraries(scenecheck PRIVATE ray_scene Qt6::Core)

# Numerical sampler for tools/liquid/fetch.py. No display or GPU required.
add_executable(wind_fetch tools/liquid/fetch.cpp)
target_link_libraries(wind_fetch PRIVATE ray_land Qt6::Gui Threads::Threads)

# worldmap - the standpoint classification map of a planet, as a picture
add_executable(worldmap tools/worldmap/worldmap.cpp)
target_link_libraries(worldmap PRIVATE ray_scene Qt6::Gui Threads::Threads)
target_compile_definitions(worldmap PRIVATE RAY_CLASSES="${CMAKE_SOURCE_DIR}/tools/worldmap/koppen.txt")

if(POLICY CMP0144)
    cmake_policy(SET CMP0144 NEW)
endif()
find_package(Bullet REQUIRED)

# Jolt simulates the bodies on a land, with positions in doubles. Packages of it
# usually have floats, so it is built here, from a file with a fixed checksum
# that is fetched once. JOLT_SOURCE names a folder with the same version instead.
set(JOLT_SOURCE "" CACHE PATH "Sources of Jolt Physics 5.7.0, or empty to fetch them")
include(FetchContent)
if(JOLT_SOURCE)
    set(core ${JOLT_SOURCE}/Jolt/Core/Core.h)
    set(found "nothing")
    if(EXISTS ${core})
        file(STRINGS ${core} numbers REGEX "define JPH_VERSION_(MAJOR|MINOR|PATCH) ")
        string(REGEX REPLACE "[^0-9;]" "" found "${numbers}")
        string(REPLACE ";" "." found "${found}")
    endif()
    if(NOT found STREQUAL "5.7.0")
        message(FATAL_ERROR "JOLT_SOURCE has to hold Jolt Physics 5.7.0. In ${JOLT_SOURCE} there is ${found}.")
    endif()
    set(FETCHCONTENT_SOURCE_DIR_JOLT ${JOLT_SOURCE})
endif()
if(POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW) # times of files, from CMake 3.24 on
endif()
foreach(off GENERATE_DEBUG_SYMBOLS OVERRIDE_CXX_FLAGS INTERPROCEDURAL_OPTIMIZATION FLOATING_POINT_EXCEPTIONS_ENABLED ENABLE_ALL_WARNINGS
        DEBUG_RENDERER_IN_DEBUG_AND_RELEASE PROFILER_IN_DEBUG_AND_RELEASE ENABLE_OBJECT_STREAM ENABLE_INSTALL JPH_BUILD_SHARED_LIBS JPH_USE_DX12 JPH_USE_VK JPH_USE_MTL JPH_USE_CPU_COMPUTE)
    set(${off} OFF CACHE INTERNAL "")
endforeach()
foreach(on DOUBLE_PRECISION CPP_RTTI_ENABLED CPP_EXCEPTIONS_ENABLED)
    set(${on} ON CACHE INTERNAL "")
endforeach()
FetchContent_Declare(jolt URL https://github.com/jrouwe/JoltPhysics/archive/refs/tags/v5.7.0.tar.gz
    URL_HASH SHA256=9a0a405f2375dc4bd9f72486c56e1cbc7794c6a62e42fc48fadea45dfc93dacc
    DOWNLOAD_NO_PROGRESS ON SOURCE_SUBDIR Build)
FetchContent_MakeAvailable(jolt)
add_library(ray_fall src/apps/ray/fall.cpp src/apps/ray/jolt_contact.cpp)
target_link_libraries(ray_fall PRIVATE Jolt)

add_library(ray_physics src/apps/ray/physics.cpp src/apps/ray/walker.cpp)
target_include_directories(ray_physics PRIVATE ${BULLET_INCLUDE_DIRS})
target_link_libraries(ray_physics PUBLIC ray_scene PRIVATE ${BULLET_LIBRARIES})
add_library(ray_solids src/apps/ray/land_solids.cpp src/apps/ray/fragments.cpp)
target_link_libraries(ray_solids PUBLIC ray_land Qt6::Gui)
list(JOIN BODY_PASSES "," PASSES)
target_compile_definitions(rbc PRIVATE RAY_BODY_PASSES=${PASSES})
target_compile_definitions(ray_physics PUBLIC RAY_SCENE_DIR="${CMAKE_SOURCE_DIR}/scenes")

# The plants of scenes/planet take 90 MB, so a script grows them here.
find_package(Python3 COMPONENTS Interpreter)
if(Python3_FOUND)
    execute_process(COMMAND ${Python3_EXECUTABLE} -c "import numpy" RESULT_VARIABLE NO_NUMPY ERROR_QUIET)
endif()
set(PLANTS ${CMAKE_SOURCE_DIR}/scenes/planet/models)
execute_process(COMMAND ${CMAKE_COMMAND} -E touch ${CMAKE_SOURCE_DIR}/scenes/planet/.writable RESULT_VARIABLE NO_ROOM ERROR_QUIET OUTPUT_QUIET)
file(REMOVE ${CMAKE_SOURCE_DIR}/scenes/planet/.writable)
if(Python3_FOUND AND NO_NUMPY EQUAL 0 AND NO_ROOM EQUAL 0)
    file(GLOB GROWERS CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/tools/landscape/*.py)
    set(PLANT_OUTPUTS ${PLANTS}/covers.obj)
    foreach(group sward meadow tall-grass)
        foreach(i RANGE 0 2)
            list(APPEND PLANT_OUTPUTS ${PLANTS}/${group}${i}.obj)
        endforeach()
    endforeach()
    add_custom_command(OUTPUT ${PLANT_OUTPUTS}
        COMMAND ${CMAKE_COMMAND} -E env PYTHONDONTWRITEBYTECODE=1
            ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tools/landscape/generate.py ${PLANTS} --models
        DEPENDS ${GROWERS} COMMENT "Growing the plants of scenes/planet" VERBATIM)
    add_custom_target(plant_meshes DEPENDS ${PLANT_OUTPUTS})
    add_dependencies(ray plant_meshes)
    # The houses of its town take 28 MB more. The files that say where they
    # stand lie beside them. The streets follow the ground, whose heights come
    # from a small program.
    set(TOWN ${PLANTS}/town)
    add_executable(town_ground tools/town/ground.cpp)
    target_link_libraries(town_ground PRIVATE ray_land)
    file(GLOB MASONS CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/tools/town/*.py)
    list(FILTER MASONS EXCLUDE REGEX "/(check|pictures)[.]py$")
    add_custom_command(OUTPUT ${TOWN}/town-hall.obj ${TOWN}/town-built.inc ${TOWN}/town-land.inc ${TOWN}/town-rooms.inc ${TOWN}/town-glass.inc ${TOWN}/town-views.inc ${TOWN}/town-glass-views.inc
        COMMAND ${CMAKE_COMMAND} -E env PYTHONDONTWRITEBYTECODE=1
            ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tools/town/generate.py ${TOWN} --ground $<TARGET_FILE:town_ground>
        DEPENDS ${MASONS} town_ground ${CMAKE_SOURCE_DIR}/scenes/planet/town-streets.inc ${CMAKE_SOURCE_DIR}/scenes/planet/town-floods.inc
        COMMENT "Building the houses of scenes/planet" VERBATIM)
    add_custom_target(planet_models ALL DEPENDS ${TOWN}/town-built.inc)
    add_dependencies(planet_models plant_meshes)
else()
    message(WARNING "The build leaves out all scenes in scenes/planet, since it cannot grow their plants or build their town. That takes Python 3 with NumPy, and a source folder that can be written to.")
endif()

include(CTest)
if(BUILD_TESTING)
    # An explicit test target only. No replay controls in the application.
    add_executable(motion_probe EXCLUDE_FROM_ALL tests/motion_probe.cpp)
    target_link_libraries(motion_probe PRIVATE Qt6::Network rbc raycore ray_physics ray_land)
    # The tests that take longest come first and in a row. GitHub gives every third
    # test to one of three machines, so each gets two of them, whatever is added below.
    if(Python3_FOUND)
        add_test(NAME presentation COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/presentation.py)
        add_test(NAME worldmap COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/worldmap.py $<TARGET_FILE:worldmap>)
    endif()
    add_test(NAME weather COMMAND weather_test)
    add_test(NAME kinds COMMAND kinds_test WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
    add_test(NAME planet COMMAND planet_test)
    add_test(NAME high_clouds COMMAND high_clouds_test)
    add_test(NAME sea COMMAND sea_test)
    add_test(NAME version COMMAND ray --version)
    set_tests_properties(version PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
        PASS_REGULAR_EXPRESSION "ray 2[.]0")
    file(GLOB scenes CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/scenes/*.scene"
        "${CMAKE_SOURCE_DIR}/scenes/*/*.scene")
    list(FILTER scenes EXCLUDE REGEX "/scenes/(assets|lib)/")
    if(NOT TARGET planet_models)
        list(FILTER scenes EXCLUDE REGEX "/scenes/planet/")
    endif()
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

    find_program(SPIRV_DIS spirv-dis)
    if(SPIRV_DIS AND Python3_FOUND)
        add_test(NAME nonuniform COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/nonuniform.py ${SPIRV_DIS} ${SHADER_BINARY_DIR}/ray.spv)
        if(SPIRV_OPT)
            add_test(NAME body_passes COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/body_passes.py ${SPIRV_OPT} ${SHADER_BINARY_DIR}/ray.spv ${SHADER_SOURCE_DIR}/ray.comp ${BODY_PASSES})
            set_tests_properties(body_passes PROPERTIES PROCESSORS 4)
        endif()
    endif()

    add_executable(scene_runtime_test tests/scene_runtime.cpp src/apps/ray/scene_session.cpp
        src/apps/ray/scene_editor.cpp src/apps/ray/scene_graph.cpp src/apps/ray/workspace.cpp src/apps/ray/panel_dock.cpp src/apps/ray/commands.cpp)
    target_link_libraries(scene_runtime_test PRIVATE raycore Qt6::Widgets ray_physics ray_land)
    add_test(NAME scene-runtime COMMAND scene_runtime_test)
    if(Python3_FOUND)
        add_test(NAME play COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/play.py)
    endif()
    add_executable(library_test tests/library.cpp)
    target_link_libraries(library_test PRIVATE rbc)
    add_test(NAME library COMMAND library_test)
    set_tests_properties(library PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    add_executable(walker_test tests/walker.cpp)
    target_link_libraries(walker_test PRIVATE ray_physics)
    add_test(NAME walker COMMAND walker_test)
    add_executable(pendulum_test tests/pendulum.cpp)
    target_link_libraries(pendulum_test PRIVATE ray_physics)
    add_test(NAME pendulum COMMAND pendulum_test)
    add_executable(fall_test tests/fall.cpp)
    target_link_libraries(fall_test PRIVATE ray_fall)
    add_test(NAME fall COMMAND fall_test)
    add_executable(body_history_test tests/body_history.cpp)
    add_test(NAME body_history COMMAND body_history_test)
    add_executable(land_solids_test tests/land_solids.cpp)
    target_link_libraries(land_solids_test PRIVATE ray_fall ray_solids ray_physics)
    add_test(NAME land_solids COMMAND land_solids_test)
    add_executable(land_frame_test tests/land_frame.cpp)
    target_link_libraries(land_frame_test PRIVATE ray_land Qt6::Gui)
    add_test(NAME land_frame COMMAND land_frame_test)
    add_executable(ray_camera_test tests/ray_camera.cpp)
    target_link_libraries(ray_camera_test PRIVATE ray_land Qt6::Gui)
    add_test(NAME ray_camera COMMAND ray_camera_test)
    add_executable(input_replay_test tests/input_replay.cpp)
    target_link_libraries(input_replay_test PRIVATE ray_physics ray_land Qt6::Gui)
    add_test(NAME input_replay COMMAND input_replay_test)
    add_executable(place_test tests/place.cpp)
    target_link_libraries(place_test PRIVATE ray_land Qt6::Gui)
    add_test(NAME place COMMAND place_test)
    add_executable(light_memory_test tests/light_memory.cpp)
    target_link_libraries(light_memory_test PRIVATE ray_scene)
    add_test(NAME light_memory COMMAND light_memory_test)
    find_package(Threads REQUIRED)
    add_executable(lamps_test tests/lamps.cpp)
    target_link_libraries(lamps_test PRIVATE ray_scene)
    add_test(NAME lamps COMMAND lamps_test)
    # Once with a rounding after each step and once with fused ones, as a driver may do it.
    include(CheckCXXCompilerFlag)
    check_cxx_compiler_flag("-ffp-contract=off" RAY_HAS_CONTRACT)
    check_cxx_compiler_flag("-mfma" RAY_HAS_FMA)
    add_executable(axis_rays_test tests/axis_rays.cpp)
    target_compile_options(axis_rays_test PRIVATE $<$<BOOL:${RAY_HAS_CONTRACT}>:-ffp-contract=off>)
    add_test(NAME axis_rays COMMAND axis_rays_test)
    if(RAY_HAS_CONTRACT AND RAY_HAS_FMA)
        add_executable(axis_rays_fused_test tests/axis_rays.cpp)
        target_compile_options(axis_rays_fused_test PRIVATE -mfma -ffp-contract=fast)
        add_test(NAME axis_rays_fused COMMAND axis_rays_fused_test)
        set_tests_properties(axis_rays_fused PROPERTIES SKIP_RETURN_CODE 77)
    endif()
    add_executable(ground_split_test tests/ground_split.cpp)
    target_include_directories(ground_split_test PRIVATE src/apps/ray)
    target_link_libraries(ground_split_test PRIVATE ray_land Qt6::Gui Threads::Threads)
    add_test(NAME ground_split COMMAND ground_split_test)
    add_executable(canopy_survey_test tests/canopy_survey.cpp)
    target_include_directories(canopy_survey_test PRIVATE src/apps/ray)
    target_link_libraries(canopy_survey_test PRIVATE ray_land Qt6::Gui Threads::Threads)
    add_test(NAME canopy_survey COMMAND canopy_survey_test)
    add_executable(forest_density_test tests/forest_density.cpp)
    target_include_directories(forest_density_test PRIVATE src/apps/ray)
    target_link_libraries(forest_density_test PRIVATE Qt6::Gui)
    add_test(NAME forest_density COMMAND forest_density_test)
    add_executable(focus_test tests/focus.cpp)
    target_link_libraries(focus_test PRIVATE Qt6::Gui)
    add_test(NAME focus COMMAND focus_test)
    add_executable(optical_pieces_test tests/optical_pieces.cpp)
    target_link_libraries(optical_pieces_test PRIVATE Qt6::Gui)
    add_test(NAME optical_pieces COMMAND optical_pieces_test)
    add_executable(splat_room_test tests/splat_room.cpp)
    add_test(NAME splat_room COMMAND splat_room_test)
    add_executable(traced_depth_test tests/traced_depth.cpp)
    add_test(NAME traced_depth COMMAND traced_depth_test)
    add_executable(splat_lean_test tests/splat_lean.cpp)
    add_test(NAME splat_lean COMMAND splat_lean_test)
    add_executable(lamp_rays_test tests/lamp_rays.cpp)
    add_test(NAME lamp_rays COMMAND lamp_rays_test)
    add_executable(texture_test tests/texture.cpp)
    target_link_libraries(texture_test PRIVATE Threads::Threads)
    add_test(NAME texture COMMAND texture_test)
    add_executable(sonus_test tests/sonus.cpp)
    add_test(NAME sonus COMMAND sonus_test)

    add_executable(shader_budget_test tests/shader_budget.cpp)
    add_test(NAME shader_budget COMMAND shader_budget_test)
    add_executable(pipeline_file_test tests/pipeline_file.cpp src/apps/ray/pipeline_file.cpp)
    target_link_libraries(pipeline_file_test PRIVATE Qt6::Core Threads::Threads)
    add_test(NAME pipeline_file COMMAND pipeline_file_test)
    add_executable(splat_precision_test tests/splat_precision.cpp)
    target_link_libraries(splat_precision_test PRIVATE Qt6::Core)
    add_test(NAME splat_precision COMMAND splat_precision_test)
    add_executable(show_test tests/show.cpp)
    target_link_libraries(show_test PRIVATE Qt6::Core)
    add_test(NAME show COMMAND show_test ${CMAKE_SOURCE_DIR}/shaders/includes/show.glsl)
    add_executable(projected_area_test tests/projected_area.cpp)
    target_link_libraries(projected_area_test PRIVATE Qt6::Gui)
    add_test(NAME projected_area COMMAND projected_area_test)
    add_executable(shafts_test tests/shafts.cpp)
    add_test(NAME shafts COMMAND shafts_test)
    add_executable(sun_disc_test tests/sun_disc.cpp)
    add_test(NAME sun_disc COMMAND sun_disc_test)
    add_executable(region_worker_test tests/region_worker.cpp src/apps/ray/region_worker.cpp)
    target_link_libraries(region_worker_test PRIVATE Qt6::Core Threads::Threads)
    add_test(NAME region_worker COMMAND region_worker_test)
    add_executable(region_cache_test tests/region_cache.cpp src/apps/ray/region_worker.cpp src/apps/ray/region_cache.cpp)
    target_link_libraries(region_cache_test PRIVATE ray_land Qt6::Core Threads::Threads)
    add_test(NAME region_cache COMMAND region_cache_test)
    add_executable(scatter_test tests/scatter.cpp)
    target_link_libraries(scatter_test PRIVATE ray_scene Qt6::Core)
    add_test(NAME scatter COMMAND scatter_test)
    add_executable(fragments_test tests/fragments.cpp)
    target_link_libraries(fragments_test PRIVATE ray_scene ray_solids)
    add_test(NAME fragments COMMAND fragments_test)

    add_executable(distant_test tests/distant.cpp)
    target_link_libraries(distant_test PRIVATE ray_scene Qt6::Gui)
    add_test(NAME distant COMMAND distant_test ${CMAKE_SOURCE_DIR}/src/parametric/scene/scene_loader.h ${CMAKE_SOURCE_DIR}/scenes)
    add_executable(facet_mask_test tests/facet_mask.cpp)
    add_test(NAME facet-mask COMMAND facet_mask_test)
    add_executable(air_day_test tests/air_day.cpp)
    add_test(NAME air_day COMMAND air_day_test)
    add_executable(air_way_test tests/air_way.cpp)
    add_test(NAME air_way COMMAND air_way_test)
    add_executable(ozone_test tests/ozone.cpp)
    add_test(NAME ozone COMMAND ozone_test)
    add_executable(cloud_shade_test tests/cloud_shade.cpp)
    target_link_libraries(cloud_shade_test PRIVATE ray_land Qt6::Gui)
    add_test(NAME cloud_shade COMMAND cloud_shade_test)
    add_executable(exposure_test tests/exposure.cpp)
    add_test(NAME exposure COMMAND exposure_test)
    add_executable(cloud_near_test tests/cloud_near.cpp)
    target_link_libraries(cloud_near_test PRIVATE ray_land Qt6::Gui)
    add_test(NAME cloud_near COMMAND cloud_near_test)
    add_executable(cloud_between_test tests/cloud_between.cpp)
    target_link_libraries(cloud_between_test PRIVATE ray_land Qt6::Gui)
    add_test(NAME cloud_between COMMAND cloud_between_test)
    add_executable(stats_test tests/stats.cpp src/apps/ray/stats.cpp src/apps/ray/stats_plate.cpp)
    add_test(NAME stats COMMAND stats_test)
    add_executable(frame_log_test tests/frame_log.cpp)
    target_link_libraries(frame_log_test PRIVATE Threads::Threads)
    add_test(NAME frame_log COMMAND frame_log_test)
    add_executable(commands_test tests/commands.cpp src/apps/ray/commands.cpp)
    target_link_libraries(commands_test PRIVATE Qt6::Gui)
    target_compile_definitions(commands_test PRIVATE RAY_SCENE_DIR="${CMAKE_SOURCE_DIR}/scenes")
    add_test(NAME commands COMMAND commands_test ${CMAKE_SOURCE_DIR}/docs/scene-controls.md)
    add_executable(command_controls_test tests/command_controls.cpp src/apps/ray/scene_session.cpp
        src/apps/ray/scene_editor.cpp src/apps/ray/scene_graph.cpp src/apps/ray/workspace.cpp src/apps/ray/panel_dock.cpp src/apps/ray/commands.cpp)
    target_link_libraries(command_controls_test PRIVATE raycore Qt6::Widgets ray_physics ray_land)
    add_test(NAME command_controls COMMAND command_controls_test)
    set_tests_properties(command_controls PROPERTIES WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        add_executable(terminal_test tests/terminal.cpp src/apps/ray/console.cpp src/apps/ray/terminal.cpp src/apps/ray/stats.cpp src/apps/ray/commands.cpp)
        target_link_libraries(terminal_test PRIVATE Qt6::Gui util)
        target_compile_definitions(terminal_test PRIVATE RAY_SCENE_DIR="${CMAKE_SOURCE_DIR}/scenes")
        add_test(NAME terminal COMMAND terminal_test)
    endif()
    add_executable(land_test tests/land.cpp)
    target_link_libraries(land_test PRIVATE ray_land Threads::Threads)
    add_test(NAME land COMMAND land_test)
    add_executable(planet_test tests/planet.cpp)
    target_link_libraries(planet_test PRIVATE ray_land Threads::Threads)
    foreach(NAME standpoint navigator)
        add_executable(${NAME}_test tests/${NAME}.cpp)
        target_link_libraries(${NAME}_test PRIVATE ray_land Threads::Threads)
        target_compile_definitions(${NAME}_test PRIVATE RAY_LAND="${CMAKE_SOURCE_DIR}/src/parametric/land")
        add_test(NAME ${NAME} COMMAND ${NAME}_test)
    endforeach()
    add_executable(panel_dock_test tests/panel_dock.cpp src/apps/ray/panel_dock.cpp)
    target_include_directories(panel_dock_test PRIVATE src)
    target_link_libraries(panel_dock_test PRIVATE raycore Qt6::Widgets ray_land)
    add_test(NAME panel_dock COMMAND panel_dock_test)
    set_tests_properties(panel_dock PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    add_executable(residency_test tests/residency.cpp src/apps/ray/residency.cpp)
    target_include_directories(residency_test PRIVATE src/apps/ray)
    target_link_libraries(residency_test PRIVATE ray_land Qt6::Gui Threads::Threads)
    add_test(NAME residency COMMAND residency_test)
    add_executable(tile_store_test tests/tile_store.cpp src/apps/ray/residency.cpp src/apps/ray/tile_store.cpp)
    target_include_directories(tile_store_test PRIVATE src/apps/ray)
    target_link_libraries(tile_store_test PRIVATE ray_land Qt6::Gui Threads::Threads)
    add_test(NAME tile_store COMMAND tile_store_test)
    add_executable(same_tiles_test tests/same_tiles.cpp src/apps/ray/residency.cpp src/apps/ray/tile_store.cpp)
    target_include_directories(same_tiles_test PRIVATE src/apps/ray)
    target_link_libraries(same_tiles_test PRIVATE ray_scene Qt6::Gui Threads::Threads)
    add_test(NAME same_tiles_plains COMMAND same_tiles_test plains)
    add_test(NAME same_tiles_sea COMMAND same_tiles_test sea)
    add_executable(residency_time tests/residency_time.cpp src/apps/ray/residency.cpp)
    add_executable(tile_pages_test tests/tile_pages.cpp src/apps/ray/residency.cpp src/apps/ray/tile_store.cpp)
    target_link_libraries(tile_pages_test PRIVATE Qt6::Gui Threads::Threads)
    add_test(NAME tile_pages COMMAND tile_pages_test)
    add_executable(clearing_test tests/clearing.cpp)
    target_link_libraries(clearing_test PRIVATE ray_scene)
    add_test(NAME clearing COMMAND clearing_test)
    add_executable(weather_test tests/weather.cpp)
    target_link_libraries(weather_test PRIVATE ray_scene Threads::Threads)
    if(TARGET planet_models)
        add_test(NAME town COMMAND ${CMAKE_COMMAND} -E env PYTHONDONTWRITEBYTECODE=1
            ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tools/town/check.py --ground $<TARGET_FILE:town_ground> --faults)
    endif()
    add_executable(climate_test tests/climate.cpp)
    target_link_libraries(climate_test PRIVATE ray_land Threads::Threads)
    add_test(NAME climate COMMAND climate_test)
    add_executable(sea_test tests/sea.cpp)
    target_link_libraries(sea_test PRIVATE ray_land Threads::Threads)
    add_executable(reference_test tests/reference.cpp)
    target_link_libraries(reference_test PRIVATE ray_scene Threads::Threads)
    add_test(NAME reference COMMAND reference_test)
    add_executable(landforms_test tests/landforms.cpp)
    target_link_libraries(landforms_test PRIVATE ray_land Threads::Threads)
    add_test(NAME landforms COMMAND landforms_test)
    add_executable(snow_test tests/snow.cpp)
    target_link_libraries(snow_test PRIVATE ray_land Threads::Threads)
    add_test(NAME snow COMMAND snow_test ${CMAKE_SOURCE_DIR}/scenes/planet/earth.snow)
    add_executable(kinds_test tests/kinds.cpp)
    target_link_libraries(kinds_test PRIVATE ray_scene Threads::Threads)
    add_executable(high_clouds_test tests/high_clouds.cpp)
    target_link_libraries(high_clouds_test PRIVATE ray_scene Threads::Threads)
    set_tests_properties(scene-runtime PROPERTIES WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif()
