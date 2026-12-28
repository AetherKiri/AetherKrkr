cmake_minimum_required(VERSION 3.19)
project(psdfile LANGUAGES CXX)

set(PSDPARSE_BUILD_PYTHON OFF CACHE BOOL "" FORCE)
set(PSDPARSE_BUILD_CLI OFF CACHE BOOL "" FORCE)
find_package(psdfile-source CONFIG REQUIRED)
find_package(psdparse-source CONFIG REQUIRED)
add_subdirectory("${PSDPARSE_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/psdparse")

# Keep the archive names and paths consumed by the iOS packager.
add_library(psdfile STATIC
    plugin.cpp
    psdclass_loadstream.cpp
    "${PSDFILE_SOURCE_DIR}/psdclass.cpp"
    "${PSDFILE_SOURCE_DIR}/psdclass_meta.cpp"
    "${PSDFILE_SOURCE_DIR}/psdclass_render.cpp"
    "${PSDFILE_SOURCE_DIR}/LicensesGen.cpp")
target_include_directories(psdfile PRIVATE "${PSDFILE_SOURCE_DIR}")
target_link_libraries(psdfile PRIVATE krkr2plugin psdparse)

# Scope the standalone plugin's ABI aliases to these translation units.
if(MSVC)
    target_compile_definitions(psdfile PRIVATE NOMINMAX)
    target_compile_options(psdfile PRIVATE "/FI${CMAKE_CURRENT_SOURCE_DIR}/compat.h" /utf-8)
else()
    target_compile_options(psdfile PRIVATE -include "${CMAKE_CURRENT_SOURCE_DIR}/compat.h")
endif()

if(CMAKE_BUILD_TYPE STREQUAL "Debug" AND NOT MSVC)
    target_compile_options(psdfile PRIVATE -O2)
    target_compile_options(psdparse PRIVATE -O2)
endif()
