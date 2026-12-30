file(GLOB_RECURSE AIAOMR_SKELETON_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/*.cpp")
list(FILTER AIAOMR_SKELETON_SOURCES EXCLUDE REGEX "/tests/")
add_library(aiaomr_skeleton STATIC ${AIAOMR_SKELETON_SOURCES})
target_include_directories(aiaomr_skeleton PUBLIC "${PROJECT_SOURCE_DIR}/include")
target_link_libraries(aiaomr_skeleton PUBLIC aiaomr_purify PRIVATE aiaomr_opencv)
aiaomr_enable_pch(aiaomr_skeleton OPENCV)

if(BUILD_TESTING)
    file(GLOB_RECURSE AIAOMR_SKELETON_TEST_SOURCES CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/*.cpp")
    list(FILTER AIAOMR_SKELETON_TEST_SOURCES EXCLUDE REGEX "/fixtures/")
    if(AIAOMR_SKELETON_TEST_SOURCES)
        aiaomr_add_test(aiaomr_skeleton_tests
            SOURCES ${AIAOMR_SKELETON_TEST_SOURCES}
            LABELS skeleton
        )
        target_link_libraries(aiaomr_skeleton_tests PRIVATE aiaomr_skeleton aiaomr_opencv)
    endif()
endif()