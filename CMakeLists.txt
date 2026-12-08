cmake_minimum_required(VERSION 3.24)
project(ai_slop LANGUAGES C CXX)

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

include(FetchContent)
FetchContent_Declare(picosat_source
    URL "${CMAKE_CURRENT_SOURCE_DIR}/third_party/picosat-965.tar.gz"
    URL_HASH SHA256=15169b4f28ba8f628f353f6f75a100845cdef4a2244f101a02b6e5a26e46a754
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_MakeAvailable(picosat_source)
add_library(picosat STATIC "${picosat_source_SOURCE_DIR}/picosat.c")
target_include_directories(picosat SYSTEM PUBLIC "${picosat_source_SOURCE_DIR}")

add_library(vfy_core
    src/ast.cpp src/lexer.cpp src/parser.cpp src/semantic.cpp
    src/substitution.cpp src/verification.cpp src/solver.cpp src/arithmetic_proof.cpp src/propositional.cpp
    src/result_processor.cpp src/verifier.cpp)
target_include_directories(vfy_core PUBLIC include)
target_link_libraries(vfy_core PRIVATE z3::libz3 picosat)
if(MSVC)
    target_compile_options(vfy_core PRIVATE /W4 /utf-8)
else()
    target_compile_options(vfy_core PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(EMSCRIPTEN)
    target_compile_options(vfy_core PRIVATE -fexceptions)
    add_executable(vfy_web web/bridge.cpp)
    target_compile_options(vfy_web PRIVATE -fexceptions)
    target_link_libraries(vfy_web PRIVATE vfy_core)
    target_link_options(vfy_web PRIVATE
        -fexceptions --bind --no-entry
        -sMODULARIZE=1 -sEXPORT_ES6=1 -sENVIRONMENT=web,worker,node
        -sALLOW_MEMORY_GROWTH=1 -sMAXIMUM_MEMORY=536870912
        -sSTACK_SIZE=8388608)
    set_target_properties(vfy_web PROPERTIES OUTPUT_NAME vfy SUFFIX ".mjs")
else()
    add_executable(vfy src/main.cpp)
    target_link_libraries(vfy PRIVATE vfy_core)
    if(MSVC)
        target_compile_options(vfy PRIVATE /utf-8)
    endif()

    include(CTest)
    if(BUILD_TESTING)
        add_subdirectory(tests)
    endif()
endif()
