add_library(aiaomr_measure STATIC api.cpp)
target_include_directories(aiaomr_measure PUBLIC "${PROJECT_SOURCE_DIR}/include")
target_link_libraries(aiaomr_measure PUBLIC aiaomr_skeleton)
