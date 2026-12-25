add_library(looks STATIC ${CMAKE_CURRENT_LIST_DIR}/looks.cpp ${CMAKE_CURRENT_LIST_DIR}/sky.cpp)
target_include_directories(looks PUBLIC ${CMAKE_CURRENT_LIST_DIR})
target_link_libraries(looks PUBLIC Qt6::Core)

add_executable(looks_test ${CMAKE_CURRENT_LIST_DIR}/test.cpp)
target_link_libraries(looks_test PRIVATE looks)
set(KEPT ${CMAKE_CURRENT_LIST_DIR}/../system/kept-190.jsonl)
add_test(NAME looks COMMAND sh -c "$<TARGET_FILE:system> - --with climate < ${KEPT} > kept.jsonl && $<TARGET_FILE:looks_test> ${CMAKE_CURRENT_LIST_DIR}/../../scenes kept.jsonl")
