file(GLOB_RECURSE AIAOMR_CLI_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/*.cpp")
list(FILTER AIAOMR_CLI_SOURCES EXCLUDE REGEX "/tests/")

add_executable(aiaomr ${AIAOMR_CLI_SOURCES})
target_link_libraries(aiaomr PRIVATE
    aiaomr_recognition
    aiaomr_purify
    aiaomr_skeleton
    aiaomr_measure
    aiaomr_writers
    aiaomr_cli11
)
aiaomr_enable_pch(aiaomr)

aiaomr_copy_runtime_dlls(aiaomr)

if(BUILD_TESTING)
    file(GLOB_RECURSE AIAOMR_CLI_TEST_SOURCES CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/*.cpp")
    list(FILTER AIAOMR_CLI_TEST_SOURCES EXCLUDE REGEX "/fixtures/")
    if(AIAOMR_CLI_TEST_SOURCES)
        # 测 CLI 编排辅助（timing / --input 顺序 / write 阶段装配->GP7）与跨层配置 parity。
        aiaomr_add_test(aiaomr_cli_tests
            SOURCES ${AIAOMR_CLI_TEST_SOURCES} "${CMAKE_CURRENT_SOURCE_DIR}/core/timing.cpp"
                    "${CMAKE_CURRENT_SOURCE_DIR}/core/paths.cpp"
                    "${CMAKE_CURRENT_SOURCE_DIR}/core/config.cpp"
                    "${CMAKE_CURRENT_SOURCE_DIR}/core/io.cpp"
                    "${CMAKE_CURRENT_SOURCE_DIR}/core/options.cpp"
                    "${CMAKE_CURRENT_SOURCE_DIR}/core/rows.cpp"
                    "${CMAKE_CURRENT_SOURCE_DIR}/pipeline/write_stage.cpp"
                    "${CMAKE_CURRENT_SOURCE_DIR}/pipeline/write_command.cpp"
                    "${CMAKE_CURRENT_SOURCE_DIR}/pipeline/pipeline.cpp"
                    "${CMAKE_CURRENT_SOURCE_DIR}/pipeline/pipeline_stages.cpp"
                    "${CMAKE_CURRENT_SOURCE_DIR}/pipeline/pipeline_measure_stages.cpp"
                    "${CMAKE_CURRENT_SOURCE_DIR}/pipeline/window_review.cpp"
                    "${CMAKE_CURRENT_SOURCE_DIR}/pipeline/staff_stage.cpp"
                    "${CMAKE_CURRENT_SOURCE_DIR}/pipeline/measure_cells.cpp"
                    "${CMAKE_CURRENT_SOURCE_DIR}/review/review_index.cpp"
                    "${CMAKE_CURRENT_SOURCE_DIR}/review/review_items.cpp"
                    "${CMAKE_CURRENT_SOURCE_DIR}/review/review_page.cpp"
                    "${CMAKE_CURRENT_SOURCE_DIR}/review/review_page_build.cpp"
                    "${CMAKE_CURRENT_SOURCE_DIR}/review/review_relayout.cpp"
                    "${CMAKE_CURRENT_SOURCE_DIR}/review/review_relayout_writer.cpp"
                    "${CMAKE_CURRENT_SOURCE_DIR}/core/events.cpp"
            LABELS cli
        )
        target_link_libraries(aiaomr_cli_tests PRIVATE
            aiaomr_common
            aiaomr_recognition
            aiaomr_purify
            aiaomr_skeleton
            aiaomr_measure
            aiaomr_writers
        )
        target_compile_definitions(aiaomr_cli_tests PRIVATE
            AIAOMR_CONFIGS_DIR="${PROJECT_SOURCE_DIR}/configs")
        target_include_directories(aiaomr_cli_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    endif()
endif()
