# For projects that consume speiz with add_subdirectory() or FetchContent.
# Day-to-day development (tests, size check, formatting) uses the Makefile.
cmake_minimum_required(VERSION 3.16)
project(speiz VERSION 0.0.0 LANGUAGES C)

file(GLOB_RECURSE SPEIZ_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.c")

add_library(speiz STATIC ${SPEIZ_SOURCES})
add_library(speiz::speiz ALIAS speiz)
target_include_directories(speiz PUBLIC include PRIVATE src)
set_target_properties(speiz PROPERTIES C_STANDARD 99 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
