include(FetchContent)
find_package(GTest CONFIG QUIET)
if(NOT TARGET GTest::gtest_main)
    set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
    if(MSVC)
        set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
    endif()
    FetchContent_Declare(googletest
        GIT_REPOSITORY https://github.com/google/googletest.git
        GIT_TAG 52eb8108c5bdec04579160ae17225d66034bd723)
    FetchContent_MakeAvailable(googletest)
endif()

add_executable(vfy_tests frontend_test.cpp verification_test.cpp integration_test.cpp)
target_link_libraries(vfy_tests PRIVATE vfy_core GTest::gtest_main)
target_compile_definitions(vfy_tests PRIVATE VFY_EXAMPLES_DIR="${PROJECT_SOURCE_DIR}/examples")
add_test(NAME vfy_tests COMMAND vfy_tests)

option(VFY_LEGACY_TESTS "Проверять исходники предыдущего коллоквиума" ON)
if(VFY_LEGACY_TESTS)
    FetchContent_Declare(legacy_cas
        GIT_REPOSITORY https://github.com/MetelAA/Computer_algebra_system.git
        GIT_TAG 6d257dadebf25340f1d330d17af106d6ea28d12a
        SOURCE_SUBDIR unused)
    FetchContent_MakeAvailable(legacy_cas)
    add_library(legacy_cas_source STATIC
        "${legacy_cas_SOURCE_DIR}/NaturalNumber.cpp"
        "${legacy_cas_SOURCE_DIR}/IntegerNumber.cpp"
        "${legacy_cas_SOURCE_DIR}/RationalNumber.cpp"
        "${legacy_cas_SOURCE_DIR}/Polynomial.cpp")
    target_include_directories(legacy_cas_source PUBLIC "${legacy_cas_SOURCE_DIR}")
    add_executable(legacy_tests legacy_test.cpp)
    target_link_libraries(legacy_tests PRIVATE legacy_cas_source GTest::gtest_main)
    add_test(NAME legacy_tests COMMAND legacy_tests)
endif()

if(MSVC)
    target_compile_options(vfy_tests PRIVATE /utf-8)
    if(VFY_LEGACY_TESTS)
        target_compile_options(legacy_tests PRIVATE /utf-8)
    endif()
endif()
