add_library(looks STATIC ${CMAKE_CURRENT_LIST_DIR}/looks.cpp)
target_include_directories(looks PUBLIC ${CMAKE_CURRENT_LIST_DIR})
target_link_libraries(looks PUBLIC Qt6::Core)

add_executable(looks_test ${CMAKE_CURRENT_LIST_DIR}/test.cpp)
target_link_libraries(looks_test PRIVATE looks)
add_test(NAME looks COMMAND looks_test ${CMAKE_CURRENT_LIST_DIR}/../../scenes)
