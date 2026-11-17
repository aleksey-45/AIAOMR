add_library(aiaomr_writers STATIC api.cpp)
target_include_directories(aiaomr_writers PUBLIC "${PROJECT_SOURCE_DIR}/include")
target_link_libraries(aiaomr_writers PUBLIC aiaomr_common)
