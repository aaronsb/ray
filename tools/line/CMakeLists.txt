# Programs of their own, apart from Ray's build:
#   cmake -S tools/line -B build-line && cmake --build build-line && ctest --test-dir build-line
cmake_minimum_required(VERSION 3.16)
project(line CXX)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})
get_filename_component(ROOT ${CMAKE_CURRENT_SOURCE_DIR}/../.. ABSOLUTE)
find_package(Qt6 REQUIRED COMPONENTS Core Gui Network Widgets)
add_subdirectory(../system generator)

# These three files are Ray's. README.md says what else ties this folder to it.
set(SHARED ${ROOT}/src/apps/ray/commands.cpp ${ROOT}/src/apps/ray/terminal.cpp ${ROOT}/src/apps/ray/stats.cpp)
add_executable(ray_line main.cpp line.cpp filter.cpp ray.cpp screen.cpp ${SHARED})
target_compile_definitions(ray_line PRIVATE LINE_ROOT="${ROOT}" RAY_SCENE_DIR="${ROOT}/scenes")
target_link_libraries(ray_line PRIVATE Qt6::Gui Qt6::Network)
add_executable(ray_navigator window.cpp panes.cpp)
target_link_libraries(ray_navigator PRIVATE Qt6::Widgets Qt6::Network)
add_dependencies(ray_line system ray_navigator)

enable_testing()
find_package(Python3 COMPONENTS Interpreter)
if(Python3_FOUND)
    add_test(NAME line COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/test.py ${CMAKE_BINARY_DIR})
endif()
