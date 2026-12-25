# A program of its own, apart from Ray's build:
#   cmake -S tools/system -B build-system && cmake --build build-system && ctest --test-dir build-system
cmake_minimum_required(VERSION 3.16)
project(system CXX)
add_subdirectory(../graph graph)
add_library(stars STATIC stars.cpp rules.cpp ../climate/rows.cpp)
target_link_libraries(stars graph)
add_executable(system main.cpp)
target_link_libraries(system stars)
add_executable(system_test test.cpp)
target_link_libraries(system_test stars)
enable_testing()
add_test(NAME system COMMAND system_test 10000 ${CMAKE_CURRENT_SOURCE_DIR})
