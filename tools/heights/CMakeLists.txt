# A program of its own, apart from Ray's build. It takes the shape of Ray's planet from Ray's sources:
#   cmake -S tools/heights -B build-heights && cmake --build build-heights
#   build-heights/heights ground.heights $(git rev-parse HEAD)
cmake_minimum_required(VERSION 3.16)
project(heights CXX)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
find_package(Qt6 REQUIRED COMPONENTS Core)
find_package(Threads REQUIRED)
get_filename_component(RAY ${CMAKE_CURRENT_LIST_DIR}/../../src/parametric ABSOLUTE)
add_executable(heights heights.cpp ${RAY}/land/land.cpp ${RAY}/land/planet.cpp ${RAY}/land/plates.cpp)
# As in Ray's build: neighbors must agree on every bit of their edge.
target_compile_options(heights PRIVATE -ffp-contract=off -Wno-psabi)
target_include_directories(heights PRIVATE ${RAY})
target_link_libraries(heights PRIVATE Qt6::Core Threads::Threads)
