cmake_minimum_required(VERSION 3.16)
project(cloud_engine_c VERSION 1.1.5 LANGUAGES C)

include(GNUInstallDirs)

add_library(cloud_engine STATIC
    src/cloud_engine.c
    src/cloud_gif.c
    src/cloud_density.c
    src/cloud_density_scene.c
    src/cloud_density_flow.c
    src/cloud_density_export.c
    src/cloud_legacy_relief.c)
add_library(CloudEngine::cloud_engine ALIAS cloud_engine)
set_target_properties(cloud_engine PROPERTIES
    C_STANDARD 99 C_STANDARD_REQUIRED YES C_EXTENSIONS NO
    POSITION_INDEPENDENT_CODE YES)
target_compile_features(cloud_engine PUBLIC c_std_99)
target_include_directories(cloud_engine PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
if(MSVC)
    target_compile_options(cloud_engine PRIVATE /W4)
else()
    target_compile_options(cloud_engine PRIVATE -Wall -Wextra -Wpedantic)
    target_link_libraries(cloud_engine PUBLIC m)
endif()

install(TARGETS cloud_engine EXPORT CloudEngineTargets
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})
install(DIRECTORY include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(EXPORT CloudEngineTargets FILE CloudEngineConfig.cmake
    NAMESPACE CloudEngine:: DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/CloudEngine)
install(FILES LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/cloud-engine-c)
