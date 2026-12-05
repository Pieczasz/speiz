cmake_minimum_required(VERSION 3.24)

project(fromage VERSION 0.1.0 LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Strict C11 hides POSIX functions (pread, fdatasync, clock_gettime, strdup) on glibc and musl.
add_compile_definitions(_POSIX_C_SOURCE=200809L)

option(FROMAGE_ENABLE_SANITIZERS "Enable ASan + UBSan in Debug builds" ON)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Debug)
endif()

add_compile_options(-Wall -Wextra -Wpedantic -Wconversion -Wshadow -Werror=return-type)

if(FROMAGE_ENABLE_SANITIZERS AND CMAKE_BUILD_TYPE STREQUAL "Debug")
  add_compile_options(-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer)
  add_link_options(-fsanitize=address,undefined)
endif()

add_library(fromage src/fromage.c)
target_include_directories(fromage PUBLIC include)

add_executable(fromage-cli src/main.c)
target_link_libraries(fromage-cli PRIVATE fromage)

find_library(CRITERION_LIB criterion REQUIRED)
find_path(CRITERION_INCLUDE criterion/criterion.h REQUIRED)

enable_testing()
add_executable(test_fromage tests/test_fromage.c)
target_include_directories(test_fromage PRIVATE ${CRITERION_INCLUDE})
target_link_libraries(test_fromage PRIVATE fromage ${CRITERION_LIB})
add_test(NAME test_fromage COMMAND test_fromage)
