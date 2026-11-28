# purify 层 target。团队只增删本目录源码，不改顶层 CMake。
# 目录约定：normalize/ crop/ deskew/ mask/ stitch/ evidence/ tests/。

file(GLOB_RECURSE AIAOMR_PURIFY_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/normalize/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/crop/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/deskew/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/mask/*.cpp"
    ${CMAKE_CURRENT_SOURCE_DIR}/system/*.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/stitch/*.cpp
    "${CMAKE_CURRENT_SOURCE_DIR}/evidence/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/internal/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/*.cpp"
)
list(FILTER AIAOMR_PURIFY_SOURCES EXCLUDE REGEX "/tests/")
if(NOT AIAOMR_PURIFY_SOURCES)
    message(STATUS "purify: no sources yet, using placeholder TU")
    set(AIAOMR_PURIFY_SOURCES "${CMAKE_CURRENT_BINARY_DIR}/empty.cpp")
    file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/empty.cpp" "// placeholder for empty layer\n")
endif()

add_library(aiaomr_purify STATIC ${AIAOMR_PURIFY_SOURCES})
target_include_directories(aiaomr_purify PUBLIC "${PROJECT_SOURCE_DIR}/include")
target_link_libraries(aiaomr_purify
    PUBLIC aiaomr_recognition_api
    PRIVATE aiaomr_opencv
)

if(BUILD_TESTING)
    file(GLOB_RECURSE AIAOMR_PURIFY_TEST_SOURCES CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/*.cpp")
    list(FILTER AIAOMR_PURIFY_TEST_SOURCES EXCLUDE REGEX "/fixtures/")
    if(AIAOMR_PURIFY_TEST_SOURCES)
        aiaomr_add_test(aiaomr_purify_tests
            SOURCES ${AIAOMR_PURIFY_TEST_SOURCES}
            LABELS purify
        )
        target_link_libraries(aiaomr_purify_tests PRIVATE aiaomr_purify)
        target_compile_definitions(aiaomr_purify_tests PRIVATE
            AIAOMR_TEST_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures"
        )
    endif()
endif()
