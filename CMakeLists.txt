cmake_minimum_required(VERSION 3.21)
project(Aetos VERSION 0.2.0 LANGUAGES CXX)

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

add_library(aetos STATIC src/aetos.cpp src/edit.cpp src/layout.cpp)
add_library(Aetos::aetos ALIAS aetos)
target_include_directories(aetos PUBLIC
    "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>"
    "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>")
target_compile_features(aetos PUBLIC cxx_std_20)
if(MSVC)
    target_compile_options(aetos PRIVATE /utf-8)
endif()

set(aetos_install_targets aetos)
option(AETOS_BUILD_EXAMPLES "Build the Aetos Windows quickstart" ${PROJECT_IS_TOP_LEVEL})
if(WIN32)
    add_library(aetos_win32 STATIC platform/win32.cpp)
    add_library(Aetos::aetos_win32 ALIAS aetos_win32)
    target_link_libraries(aetos_win32 PUBLIC aetos PRIVATE d3d11 dxgi d2d1 dwrite user32 gdi32 imm32)
    list(APPEND aetos_install_targets aetos_win32)

    if(AETOS_BUILD_EXAMPLES)
        add_executable(aetos_quickstart examples/quickstart.cpp)
        target_link_libraries(aetos_quickstart PRIVATE aetos_win32)
    endif()
endif()

install(TARGETS ${aetos_install_targets} EXPORT AetosTargets
    ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}")
install(DIRECTORY include/aetos DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")
set(aetos_package_dir "${CMAKE_INSTALL_LIBDIR}/cmake/Aetos")
configure_package_config_file(cmake/AetosConfig.cmake.in
    "${CMAKE_CURRENT_BINARY_DIR}/AetosConfig.cmake"
    INSTALL_DESTINATION "${aetos_package_dir}")
write_basic_package_version_file("${CMAKE_CURRENT_BINARY_DIR}/AetosConfigVersion.cmake"
    COMPATIBILITY SameMinorVersion)
install(EXPORT AetosTargets NAMESPACE Aetos:: DESTINATION "${aetos_package_dir}")
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/AetosConfig.cmake"
    "${CMAKE_CURRENT_BINARY_DIR}/AetosConfigVersion.cmake" DESTINATION "${aetos_package_dir}")
install(FILES LICENSE DESTINATION "${CMAKE_INSTALL_DATADIR}/Aetos")

if(PROJECT_IS_TOP_LEVEL)
    include(CTest)
endif()
if(PROJECT_IS_TOP_LEVEL AND BUILD_TESTING)
    foreach(test_name IN ITEMS smoke edit layout)
        add_executable(aetos_${test_name}_test tests/${test_name}.cpp)
        target_link_libraries(aetos_${test_name}_test PRIVATE aetos)
        add_test(NAME aetos.${test_name} COMMAND aetos_${test_name}_test)
    endforeach()
endif()

if((WIN32 AND AETOS_BUILD_EXAMPLES) OR (PROJECT_IS_TOP_LEVEL AND BUILD_TESTING))
    add_subdirectory(examples/process_monitor)
endif()
