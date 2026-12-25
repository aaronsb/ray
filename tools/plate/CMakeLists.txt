# A program of its own, apart from Ray's build:
#   cmake -S tools/plate -B build-plate && cmake --build build-plate
cmake_minimum_required(VERSION 3.16)
project(plate CXX)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
add_executable(plate plate.cpp)
target_compile_options(plate PRIVATE -Wall -Wextra)
