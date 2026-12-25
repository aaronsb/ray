# The core. A module adds this folder and links graph, see tools/family.
cmake_minimum_required(VERSION 3.16)
project(graph CXX)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()
add_library(graph STATIC graph.cpp form.cpp program.cpp)
target_compile_features(graph PUBLIC cxx_std_17)
target_compile_options(graph PUBLIC -Wall -Wextra)
