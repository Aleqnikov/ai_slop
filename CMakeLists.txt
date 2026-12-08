cmake_minimum_required(VERSION 3.24)
project(ai_slop LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(VFY_SANITIZERS "Включить ASan и UBSan для GCC или Clang" OFF)
if(VFY_SANITIZERS)
    if(NOT CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang" OR MSVC)
        message(FATAL_ERROR "VFY_SANITIZERS требует GCC или Clang с флагами -fsanitize")
    endif()
    add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer)
    add_link_options(-fsanitize=address,undefined)
endif()

find_package(Z3 CONFIG QUIET)
if(NOT TARGET z3::libz3)
    find_path(Z3_INCLUDE_DIR z3++.h REQUIRED)
    find_library(Z3_LIBRARY NAMES z3 libz3 REQUIRED)
    add_library(z3::libz3 UNKNOWN IMPORTED)
    set_target_properties(z3::libz3 PROPERTIES
        IMPORTED_LOCATION "${Z3_LIBRARY}"
        INTERFACE_INCLUDE_DIRECTORIES "${Z3_INCLUDE_DIR}")
endif()

add_library(vfy_core
    src/ast.cpp src/lexer.cpp src/parser.cpp src/semantic.cpp
    src/substitution.cpp src/verification.cpp src/solver.cpp
    src/result_processor.cpp src/verifier.cpp)
target_include_directories(vfy_core PUBLIC include)
target_link_libraries(vfy_core PRIVATE z3::libz3)
if(MSVC)
    target_compile_options(vfy_core PRIVATE /W4 /utf-8)
else()
    target_compile_options(vfy_core PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_executable(vfy src/main.cpp)
target_link_libraries(vfy PRIVATE vfy_core)
if(MSVC)
    target_compile_options(vfy PRIVATE /utf-8)
endif()

include(CTest)
if(BUILD_TESTING)
    add_subdirectory(tests)
endif()
