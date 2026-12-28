cmake_minimum_required(VERSION 3.19)
project(psdfile)

set(PSDPARSE_BUILD_PYTHON OFF CACHE BOOL "" FORCE)
set(PSDPARSE_BUILD_CLI OFF CACHE BOOL "" FORCE)
set(PSDPARSE_SOURCE_DIR "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/share/psdparse-source")
if(NOT EXISTS "${PSDPARSE_SOURCE_DIR}/psdparse/psdparse.h")
    message(FATAL_ERROR "Install the psdparse-source overlay port for ${VCPKG_TARGET_TRIPLET}.")
endif()
add_subdirectory("${PSDPARSE_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/psdparse")
include("${CMAKE_CURRENT_LIST_DIR}/PreparePsdparse.cmake")
krkr2_prepare_psdparse("${PSDPARSE_SOURCE_DIR}")

add_library(${PROJECT_NAME} STATIC)

# windows.h (pulled in via psdclass.h/psdparse.h) defines min/max macros that
# mangle std::min and std::numeric_limits<...>::max() in psdclass_loadstream.
# Define NOMINMAX before any header include on this MSVC target.
if(MSVC)
    target_compile_definitions(${PROJECT_NAME} PRIVATE NOMINMAX)
endif()

target_sources(${PROJECT_NAME} PRIVATE
    main.cpp
    psdclass.cpp
    psdclass_loadstream.cpp
)

target_link_libraries(${PROJECT_NAME} PRIVATE krkr2plugin psdparse)

# PSD metadata/layer decoding is used by stand-image updates. Keep Debug
# symbols while optimizing both the adapter and the pure C++ parser; no pixel
# format or compositing path is changed.
if(CMAKE_BUILD_TYPE STREQUAL "Debug" AND NOT MSVC)
    target_compile_options(${PROJECT_NAME} PRIVATE -O2)
    if(TARGET psdparse)
        target_compile_options(psdparse PRIVATE -O2)
    endif()
endif()
